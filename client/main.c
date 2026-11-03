#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <stdbool.h>

#include "cli.h"
#include "../common/logger.h"
#include "../common/discovery.h"
#include "../common/net.h"

/* Connects via discovery/fallback and performs the login handshake.
 * Prompts for username ONLY if *authenticated_once is false and -user wasn't given. */
static int connect_and_login(ClientConfig *cfg, bool *authenticated_once) {
    char schedIp[INET_ADDRSTRLEN];
    uint16_t schedPort = 0;

    if (discover_or_fallback(cfg->discoveryPort,
                             cfg->hasFallback ? cfg->fallbackIp : NULL,
                             cfg->hasFallback ? cfg->fallbackPort : 0,
                             schedIp, sizeof(schedIp), &schedPort) < 0) {
        return -1;
    }

    int sockfd = tcp_connect_to(schedIp, schedPort);
    if (sockfd < 0) {
        fprintf(stderr, "[Client] Failed to connect to Scheduler at %s:%u.\n",
                schedIp, schedPort);
        return -1;
    }

    printf("[Client] Connected to Scheduler.\n");
    fflush(stdout);

    if (!cfg->hasUsername && !(*authenticated_once)) {
        if (prompt_for_username(cfg->username, sizeof(cfg->username)) < 0) {
            close(sockfd);
            return -1;
        }
        cfg->hasUsername = true;
    }

    MsgClientLogin loginMsg;
    memset(&loginMsg, 0, sizeof(loginMsg));
    snprintf(loginMsg.username, sizeof(loginMsg.username), "%s", cfg->username);

    if (send_packet(sockfd, MSG_CLIENT_LOGIN, &loginMsg, sizeof(loginMsg)) < 0) {
        close(sockfd);
        return -1;
    }

    uint16_t respType = 0;
    uint32_t respLen = 0;
    if (recv_header(sockfd, &respType, &respLen) < 0 || respType != MSG_LOGIN_ACK) {
        fprintf(stderr, "[Client] Login handshake failed.\n");
        close(sockfd);
        return -1;
    }

    if (!(*authenticated_once)) {
        printf("Logged in as %s.\n", cfg->username);
        *authenticated_once = true;
    } else {
        printf("[Client] Reconnected and logged in as %s.\n", cfg->username);
    }
    fflush(stdout);

    return sockfd;
}

int main(int argc, char **argv) {
    ClientConfig cfg;
    if (parseClientArgs(argc, argv, &cfg) != 0) {
        return EXIT_FAILURE;
    }

    signal(SIGPIPE, SIG_IGN);
    setLogTag("Client");

    bool authenticated_once = false;

    while (1) {
        int sockfd = connect_and_login(&cfg, &authenticated_once);
        if (sockfd < 0) {
            return EXIT_FAILURE;
        }

        /*
         * Part 4 REPL + async event loop plugs in right here!
         * For Part 3 testing, block reading stdin/socket until EOF or disconnect:
         */
        printf("client> ");
        fflush(stdout);

        char line[512];
        if (fgets(line, sizeof(line), stdin) == NULL) {
            /* User hit Ctrl+D (EOF) — clean exit */
            close(sockfd);
            printf("\n");
            break;
        }

        /* Check if scheduler closed the TCP connection while we waited */
        char probe;
        ssize_t peek = recv(sockfd, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
        if (peek == 0) {
            printf("[Client] Connection to Scheduler lost. Reconnecting...\n");
            close(sockfd);
            sleep(1);
            continue; /* Re-runs discovery + silent auto-login! */
        }

        close(sockfd);
        break;
    }

    return EXIT_SUCCESS;
}