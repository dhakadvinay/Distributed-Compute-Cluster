#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>

#include "cli.h"
#include "../common/logger.h"
#include "../common/discovery.h"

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

int main(int argc, char **argv) {
    SchedulerConfig config;
    if (parseSchedulerArgs(argc, argv, &config) != 0) {
        return EXIT_FAILURE;
    }

    signal(SIGINT, handle_sigint);
    signal(SIGPIPE, SIG_IGN);
    setLogTag("SCHEDULER");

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

    /* 3. Serve UDP discovery (and accept TCP connections for Part 3) */
    while (g_running) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(udp_fd, &rfds);
        FD_SET(tcp_fd, &rfds);

        int max_fd = (udp_fd > tcp_fd) ? udp_fd : tcp_fd;
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };

        int rc = select(max_fd + 1, &rfds, NULL, NULL, &tv);
        if (rc < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }

        if (rc > 0 && FD_ISSET(udp_fd, &rfds)) {
            discovery_handle_packet(udp_fd, config.tcpPort);
        }

        if (rc > 0 && FD_ISSET(tcp_fd, &rfds)) {
            struct sockaddr_in peer;
            socklen_t peer_len = sizeof(peer);
            int conn_fd = accept(tcp_fd, (struct sockaddr *)&peer, &peer_len);
            if (conn_fd >= 0) {
                /* Part 3/4A will dispatch conn_fd to your client/worker handler */
                close(conn_fd);
            }
        }
    }

    close(udp_fd);
    close(tcp_fd);
    return EXIT_SUCCESS;
}