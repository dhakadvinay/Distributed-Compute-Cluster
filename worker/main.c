#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <arpa/inet.h>
#include "drain.h"
#include "cli.h"
#include "output_capture.h"
#include "runner.h"
#include "../common/logger.h"
#include "../common/discovery.h"
#include "../common/net.h"

static ActiveWorkerJob g_jobs[MAX_ACTIVE_WORKER_JOBS];

static int register_with_scheduler(int sockfd, const WorkerConfig *cfg, int32_t *out_wid)
{
    MsgWorkerRegister reg = {
        .cores = htonl((uint32_t)cfg->cores),
        .ram_mb = htonl((uint32_t)cfg->ram_mb),
        .gpu = htonl((uint32_t)cfg->gpu)};
    if (send_packet(sockfd, MSG_WORKER_REGISTER, &reg, sizeof(reg)) < 0)
        return -1;

    uint16_t rtype = 0;
    uint32_t rlen = 0;
    MsgWorkerRegAck ack;
    if (recv_header(sockfd, &rtype, &rlen) < 0 ||
        rtype != MSG_WORKER_REG_ACK || rlen != sizeof(ack) ||
        recv_all(sockfd, &ack, sizeof(ack)) < 0)
    {
        return -1;
    }
    *out_wid = (int32_t)ntohl((uint32_t)ack.worker_id);
    return 0;
}

static int handle_scheduler_msg(int sockfd)
{
    uint16_t mtype = 0;
    uint32_t mlen = 0;
    if (recv_header(sockfd, &mtype, &mlen) < 0)
        return -1;

    if (mtype == MSG_SCHED_RUN_JOB && mlen == sizeof(MsgSchedRunJob))
    {
        MsgSchedRunJob runReq;
        if (recv_all(sockfd, &runReq, sizeof(runReq)) < 0)
            return -1;
        worker_runner_launch(sockfd, g_jobs, MAX_ACTIVE_WORKER_JOBS, &runReq);
        return 0;
    }

    if (mtype == MSG_SCHED_RUN_JOB && mlen == sizeof(MsgSchedRunJob))
    {
        MsgSchedRunJob runReq;
        if (recv_all(sockfd, &runReq, sizeof(runReq)) < 0)
            return -1;

        if (runReq.requires_transfer)
        {
            if (worker_cache_receive_file(sockfd, runReq.binary, runReq.file_hash, ntohl(runReq.file_size)) < 0)
            {
                return -1; /* Transfer broke */
            }
        }
        worker_runner_launch(sockfd, g_jobs, MAX_ACTIVE_WORKER_JOBS, &runReq);
        return 0;
    }

    return discard_payload(sockfd, mlen);
}

int main(int argc, char **argv)
{
    WorkerConfig cfg;
    if (parseWorkerArgs(argc, argv, &cfg) != 0)
        return EXIT_FAILURE;

    signal(SIGPIPE, SIG_IGN);
    worker_drain_init();

    if (geteuid() != 0)
    {
        fprintf(stderr, "[WORKER] Warning: Not running as root (sudo); jobs will run without privilege-dropping.\n");
    }

    while (1)
    {
        setLogTag("WORKER");
        worker_runner_reset(g_jobs, MAX_ACTIVE_WORKER_JOBS);

        char schedIp[INET_ADDRSTRLEN];
        uint16_t schedPort = 0;
        if (discover_or_fallback(cfg.discoveryPort,
                                 cfg.hasFallback ? cfg.fallbackIp : NULL,
                                 cfg.hasFallback ? cfg.fallbackPort : 0,
                                 schedIp, sizeof(schedIp), &schedPort) < 0)
        {
            return EXIT_FAILURE;
        }

        log_line("Connecting to scheduler at %s:%u...", schedIp, schedPort);
        int sockfd = tcp_connect_to(schedIp, schedPort);
        int32_t worker_id = 0;
        if (sockfd < 0 || register_with_scheduler(sockfd, &cfg, &worker_id) < 0)
        {
            if (sockfd >= 0)
                close(sockfd);
            sleep(2);
            continue;
        }

        char tag_buf[32];
        snprintf(tag_buf, sizeof(tag_buf), "WORKER %d", worker_id);
        setLogTag(tag_buf);

        log_line("Registered successfully. ID: %d. Capacity: %d Cores, %dMB RAM, %d GPU.",
                 worker_id, cfg.cores, cfg.ram_mb, cfg.gpu);
        log_line("Heartbeat active. Waiting for jobs...");

        double last_log_poll = worker_monotonic_sec();
        double last_hb = last_log_poll;
        bool connected = true;
        bool is_draining = false;

        while (connected)
        {
            /* Now we poll both STDIN and the Scheduler TCP socket */
            struct pollfd pfds[2] = {
                {.fd = STDIN_FILENO, .events = POLLIN, .revents = 0},
                {.fd = sockfd, .events = POLLIN, .revents = 0}};

            int rc = poll(pfds, 2, 100);
            if (rc < 0 && errno != EINTR)
                break;

            if (pfds[0].revents & (POLLIN | POLLHUP))
            {
                worker_drain_check_stdin();
            }

            if (pfds[1].revents & (POLLIN | POLLHUP | POLLERR))
            {
                if (handle_scheduler_msg(sockfd) < 0)
                    break;
            }

            /* 1. Check if user typed 'drain' or hit Ctrl+C */
            if (!is_draining && worker_drain_requested())
            {
                log_line("Draining initiated locally.");
                send_packet(sockfd, MSG_WORKER_DRAINING, NULL, 0);
                is_draining = true;
            }

            double now = worker_monotonic_sec();
            if (worker_runner_reap_and_check_timeouts(sockfd, g_jobs, MAX_ACTIVE_WORKER_JOBS, now) < 0)
                break;

            if ((now - last_log_poll) * 1000.0 >= LOG_POLL_INTERVAL_MS)
            {
                if (worker_poll_all_job_logs(sockfd, g_jobs, MAX_ACTIVE_WORKER_JOBS) < 0)
                    break;
                last_log_poll = now;
            }

            /* 2. If draining and all jobs are finished, exit cleanly! */
            if (is_draining && worker_runner_active_count(g_jobs, MAX_ACTIVE_WORKER_JOBS) == 0)
            {
                log_line("Drain complete (0 active jobs). Exiting gracefully.");
                connected = false;
                close(sockfd);
                return EXIT_SUCCESS; /* Clean exit, breaks out of auto-reconnect loop */
            }

            if ((now - last_hb) >= 2.0)
            {
                if (send_packet(sockfd, MSG_WORKER_HEARTBEAT, NULL, 0) < 0)
                    break;
                last_hb = now;
            }
        }

        /* If we get here, it wasn't a clean drain, so we reconnect */
        log_line("Lost connection to scheduler. Killing active jobs and re-discovering...");
        worker_runner_kill_all(g_jobs, MAX_ACTIVE_WORKER_JOBS);
        if (sockfd >= 0)
            close(sockfd);
        sleep(1);
    }