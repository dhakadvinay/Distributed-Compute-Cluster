#include "repl.h"
#include "commands.h"
#include "../common/net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>

static volatile sig_atomic_t g_sigint_received = 0;
static volatile sig_atomic_t g_in_follow_mode  = 0;

static void client_sigint_handler(int sig) {
    (void)sig;
    if (g_in_follow_mode) {
        g_sigint_received = 1;
    } else {
        const char *msg = "\nclient> ";
        ssize_t unused = write(STDOUT_FILENO, msg, strlen(msg));
        (void)unused;
    }
}

void client_repl_install_signals(void) {
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = client_sigint_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* Interrupt poll() immediately on Ctrl+C */
    sigaction(SIGINT, &sa, NULL);
}

static void print_prompt(void) {
    printf("client> ");
    fflush(stdout);
}

static char *recv_text_payload(int sockfd, uint32_t len) {
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) return NULL;
    if (len > 0 && recv_all(sockfd, buf, len) < 0) {
        free(buf);
        return NULL;
    }
    buf[len] = '\0';
    return buf;
}

static int handle_scheduler_packet(int sockfd,
                                   bool prompt_visible,
                                   bool *got_sync_reply,
                                   bool *follow_ended) {
    uint16_t type = 0;
    uint32_t len = 0;
    if (recv_header(sockfd, &type, &len) < 0) return -1;

    char *text = recv_text_payload(sockfd, len);
    if (!text) return -1;

    switch (type) {
        case MSG_ASYNC_EVENT:
            if (prompt_visible) {
                printf("\r\033[K%s\n", text);
                print_prompt();
            } else {
                printf("%s\n", text);
                fflush(stdout);
            }
            break;

        case MSG_CMD_RESPONSE:
            if (len > 0) {
                printf("%s", text);
                if (text[len - 1] != '\n') printf("\n");
                fflush(stdout);
            }
            if (got_sync_reply) *got_sync_reply = true;
            break;

        case MSG_LOG_STREAM_DATA:
            if (len > 0) {
                fwrite(text, 1, len, stdout);
                fflush(stdout);
            }
            break;

        case MSG_LOG_STREAM_END:
            if (len > 0) {
                printf("%s\n", text);
                fflush(stdout);
            }
            if (follow_ended) *follow_ended = true;
            break;

        default:
            break;
    }

    free(text);
    return 0;
}

static int wait_for_sync_response(int sockfd) {
    bool got_reply = false;
    while (!got_reply) {
        if (handle_scheduler_packet(sockfd, false, &got_reply, NULL) < 0) {
            return -1;
        }
    }
    return 0;
}

static int run_follow_logs_loop(int sockfd, int job_id) {
    g_sigint_received = 0;
    g_in_follow_mode = 1;
    bool ended = false;

    while (!ended) {
        if (g_sigint_received) {
            MsgJobIdReq stopReq = { .id = job_id, .follow = 0 };
            if (send_packet(sockfd, MSG_CMD_LOGS_STOP, &stopReq, sizeof(stopReq)) < 0) {
                g_in_follow_mode = 0;
                return -1;
            }
            printf("\n[Client] Stopped following Job %d logs.\n", job_id);
            break;
        }

        struct pollfd pfd = { .fd = sockfd, .events = POLLIN, .revents = 0 };
        int rc = poll(&pfd, 1, 200);
        if (rc < 0) {
            if (errno == EINTR) continue;
            g_in_follow_mode = 0;
            return -1;
        }
        if (rc > 0 && (pfd.revents & (POLLIN | POLLHUP | POLLERR))) {
            if (handle_scheduler_packet(sockfd, false, NULL, &ended) < 0) {
                g_in_follow_mode = 0;
                return -1;
            }
        }
    }

    g_in_follow_mode = 0;
    g_sigint_received = 0;
    return 0;
}

int client_run_repl(int sockfd, bool *out_quit) {
    *out_quit = false;
    print_prompt();

    while (1) {
        struct pollfd pfds[2] = {
            { .fd = STDIN_FILENO, .events = POLLIN, .revents = 0 },
            { .fd = sockfd,       .events = POLLIN, .revents = 0 }
        };

        int rc = poll(pfds, 2, -1);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return -1;
        }

        if (pfds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            if (handle_scheduler_packet(sockfd, true, NULL, NULL) < 0) {
                printf("\r\033[K[Client] Connection to Scheduler lost. Reconnecting...\n");
                return -1;
            }
        }

        if (pfds[0].revents & (POLLIN | POLLHUP)) {
            char line[1024];
            if (fgets(line, sizeof(line), stdin) == NULL) {
                printf("\n");
                *out_quit = true;
                return 0;
            }

            line[strcspn(line, "\r\n")] = '\0';
            int follow_job_id = 0;
            CmdAction act = parse_and_send_command(sockfd, line, &follow_job_id);

            if (act == PARSE_QUIT) {
                *out_quit = true;
                return 0;
            } else if (act == PARSE_SEND_ERR) {
                printf("[Client] Connection lost while sending command. Reconnecting...\n");
                return -1;
            } else if (act == PARSE_OK_SENT) {
                if (wait_for_sync_response(sockfd) < 0) {
                    printf("[Client] Connection lost waiting for response. Reconnecting...\n");
                    return -1;
                }
                print_prompt();
            } else if (act == PARSE_OK_FOLLOW_LOGS) {
                if (run_follow_logs_loop(sockfd, follow_job_id) < 0) {
                    printf("[Client] Connection lost during log stream. Reconnecting...\n");
                    return -1;
                }
                print_prompt();
            } else {
                print_prompt();
            }
        }
    }
}