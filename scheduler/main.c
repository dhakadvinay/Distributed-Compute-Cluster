#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>

#include "cli.h"
#include "../common/logger.h"
#include "../common/discovery.h"
#include "../common/net.h"

#define MAX_CLIENTS 64

typedef struct {
    bool active;
    int fd;
    bool logged_in;
    char username[MAX_USERNAME_LEN + 1];
} ClientSession;

static ClientSession g_clients[MAX_CLIENTS];
static volatile sig_atomic_t g_running = 1;

static void handle_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

static int bind_tcp_listener(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket(TCP)");
        return -1;
    }

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind(TCP)");
        close(fd);
        return -1;
    }

    if (listen(fd, 64) < 0) {
        perror("listen(TCP)");
        close(fd);
        return -1;
    }
    return fd;
}

static void drop_client(int idx) {
    if (!g_clients[idx].active) {
        return;
    }
    if (g_clients[idx].logged_in) {
        log_line("Client '%s' disconnected (fd=%d)",
                 g_clients[idx].username, g_clients[idx].fd);
    }
    close(g_clients[idx].fd);
    memset(&g_clients[idx], 0, sizeof(ClientSession));
}

static int discard_payload(int fd, uint32_t len) {
    char discard[256];
    uint32_t left = len;
    while (left > 0) {
        uint32_t chunk = (left < sizeof(discard)) ? left : (uint32_t)sizeof(discard);
        if (recv_all(fd, discard, chunk) < 0) {
            return -1;
        }
        left -= chunk;
    }
    return 0;
}

int main(int argc, char **argv) {
    SchedulerConfig config;
    if (parseSchedulerArgs(argc, argv, &config) != 0) {
        return EXIT_FAILURE;
    }

    signal(SIGINT, handle_sigint);
    signal(SIGPIPE, SIG_IGN);
    setLogTag("SCHEDULER");

    memset(g_clients, 0, sizeof(g_clients));

    /* 1. Bind TCP server socket */
    int tcp_fd = bind_tcp_listener(config.tcpPort);
    if (tcp_fd < 0) {
        return EXIT_FAILURE;
    }

    const char *algoName = (config.algorithm == ALGO_FIFO) ? "FIFO" : "PRIORITY";
    log_line("Started on port %u. Algorithm: %s", config.tcpPort, algoName);

    /* 2. Bind UDP discovery socket (with SO_REUSEADDR + SO_REUSEPORT) */
    int udp_fd = discovery_bind_socket(config.discoveryPort);
    if (udp_fd < 0) {
        close(tcp_fd);
        return EXIT_FAILURE;
    }
    log_line("Discovery responder listening on UDP port %u.", config.discoveryPort);
    log_line("Listening for incoming connections...");

    /* 3. Event loop: UDP discovery + TCP accept + Client login/messages */
    while (g_running) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(udp_fd, &rfds);
        FD_SET(tcp_fd, &rfds);

        int max_fd = (udp_fd > tcp_fd) ? udp_fd : tcp_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_clients[i].active) {
                FD_SET(g_clients[i].fd, &rfds);
                if (g_clients[i].fd > max_fd) {
                    max_fd = g_clients[i].fd;
                }
            }
        }

        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int rc = select(max_fd + 1, &rfds, NULL, NULL, &tv);
        if (rc < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }

        /* Handle UDP broadcast discovery requests */
        if (rc > 0 && FD_ISSET(udp_fd, &rfds)) {
            discovery_handle_packet(udp_fd, config.tcpPort);
        }

        /* Accept new incoming TCP connections */
        if (rc > 0 && FD_ISSET(tcp_fd, &rfds)) {
            struct sockaddr_in peer;
            socklen_t peer_len = sizeof(peer);
            int conn_fd = accept(tcp_fd, (struct sockaddr *)&peer, &peer_len);
            if (conn_fd >= 0) {
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (!g_clients[i].active) {
                        slot = i;
                        break;
                    }
                }
                if (slot >= 0) {
                    memset(&g_clients[slot], 0, sizeof(ClientSession));
                    g_clients[slot].active = true;
                    g_clients[slot].fd = conn_fd;
                } else {
                    log_line("Max clients reached; rejecting connection.");
                    close(conn_fd);
                }
            }
        }

        /* Handle packets from connected clients */
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (!g_clients[i].active || rc <= 0 || !FD_ISSET(g_clients[i].fd, &rfds)) {
                continue;
            }

            uint16_t msgType = 0;
            uint32_t msgLen = 0;
            if (recv_header(g_clients[i].fd, &msgType, &msgLen) < 0) {
                drop_client(i);
                continue;
            }

            if (msgType == MSG_CLIENT_LOGIN && msgLen == sizeof(MsgClientLogin)) {
                MsgClientLogin login;
                if (recv_all(g_clients[i].fd, &login, sizeof(login)) < 0) {
                    drop_client(i);
                    continue;
                }
                login.username[MAX_USERNAME_LEN] = '\0';

                snprintf(g_clients[i].username, sizeof(g_clients[i].username),
                         "%s", login.username);
                g_clients[i].logged_in = true;

                log_line("Client '%s' logged in (fd=%d)",
                         g_clients[i].username, g_clients[i].fd);

                if (send_packet(g_clients[i].fd, MSG_LOGIN_ACK, NULL, 0) < 0) {
                    drop_client(i);
                }
            } else {
                /* Drain unhandled payload bytes until Part 4 command handlers are added */
                if (discard_payload(g_clients[i].fd, msgLen) < 0) {
                    drop_client(i);
                }
            }
        }
    }

    /* Clean shutdown on Ctrl+C */
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_clients[i].active) {
            close(g_clients[i].fd);
        }
    }
    close(udp_fd);
    close(tcp_fd);
    return EXIT_SUCCESS;
}