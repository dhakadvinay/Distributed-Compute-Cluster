#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>

#include "cli.h"
#include "repl.h"
#include "../common/logger.h"
#include "../common/discovery.h"
#include "../common/net.h"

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

    MsgClientLogin loginMsg = {0};
    snprintf(loginMsg.username, sizeof(loginMsg.username), "%s", cfg->username);

    uint16_t respType = 0;
    uint32_t respLen = 0;
    if (send_packet(sockfd, MSG_CLIENT_LOGIN, &loginMsg, sizeof(loginMsg)) < 0 ||
        recv_header(sockfd, &respType, &respLen) < 0 || respType != MSG_LOGIN_ACK) {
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

    client_repl_install_signals();
    setLogTag("Client");

    bool authenticated_once = false;
    bool quit_requested = false;

    while (!quit_requested) {
        int sockfd = connect_and_login(&cfg, &authenticated_once);
        if (sockfd < 0) return EXIT_FAILURE;

        int rc = client_run_repl(sockfd, &quit_requested);
        close(sockfd);

        if (rc < 0 && !quit_requested) {
            sleep(1);
        }
    }

    return EXIT_SUCCESS;
}