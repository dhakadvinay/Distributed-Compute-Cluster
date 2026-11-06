#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/select.h>

#include "cli.h"
#include "state.h"
#include "handlers.h"
#include "../common/logger.h"
#include "../common/discovery.h"
#include "../common/net.h"

static volatile sig_atomic_t g_running = 1;

static void handle_sigint(int sig)
{
    (void)sig;
    g_running = 0;
}

int main(int argc, char **argv)
{
    SchedulerConfig config;
    if (parseSchedulerArgs(argc, argv, &config) != 0)
        return EXIT_FAILURE;

    signal(SIGINT, handle_sigint);
    signal(SIGPIPE, SIG_IGN);
    setLogTag("SCHEDULER");
    sched_state_init(config.algorithm);

    int tcp_fd = tcp_bind_listener(config.tcpPort, 64);
    if (tcp_fd < 0)
        return EXIT_FAILURE;

    log_line("Started on port %u. Algorithm: %s",
             config.tcpPort, (config.algorithm == ALGO_FIFO) ? "FIFO" : "PRIORITY");

    int udp_fd = discovery_bind_socket(config.discoveryPort);
    if (udp_fd < 0)
    {
        close(tcp_fd);
        return EXIT_FAILURE;
    }
    log_line("Discovery responder listening on UDP port %u.", config.discoveryPort);
    log_line("Listening for incoming connections...");

    while (g_running)
    {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(udp_fd, &rfds);
        FD_SET(tcp_fd, &rfds);
        int max_fd = (udp_fd > tcp_fd) ? udp_fd : tcp_fd;

        for (int i = 0; i < MAX_CONNS; i++)
        {
            if (g_conns[i].active)
            {
                FD_SET(g_conns[i].fd, &rfds);
                if (g_conns[i].fd > max_fd)
                    max_fd = g_conns[i].fd;
            }
        }

        struct timeval tv = {.tv_sec = 1, .tv_usec = 0};
        int rc = select(max_fd + 1, &rfds, NULL, NULL, &tv);
        if (rc < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        
        sched_run_pass();
        sched_cron_tick();

        if (rc == 0)
        {
            /* 1-second periodic tick required by Section 4A ("at least once per second") */
            sched_run_pass();
            continue;
        }

        if (FD_ISSET(udp_fd, &rfds))
        {
            discovery_handle_packet(udp_fd, config.tcpPort);
        }

        if (FD_ISSET(tcp_fd, &rfds))
        {
            int conn_fd = accept(tcp_fd, NULL, NULL);
            if (conn_fd >= 0)
                sched_accept_conn(conn_fd);
        }

        for (int i = 0; i < MAX_CONNS; i++)
        {
            if (g_conns[i].active && FD_ISSET(g_conns[i].fd, &rfds))
            {
                uint16_t mtype = 0;
                uint32_t mlen = 0;
                if (recv_header(g_conns[i].fd, &mtype, &mlen) < 0)
                {
                    sched_drop_conn(i);
                    continue;
                }
                sched_handle_packet(i, mtype, mlen);
            }
        }
    }

    for (int i = 0; i < MAX_CONNS; i++)
    {
        if (g_conns[i].active)
            close(g_conns[i].fd);
    }
    close(udp_fd);
    close(tcp_fd);
    return EXIT_SUCCESS;
}