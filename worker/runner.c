#include "runner.h"
#include "../common/net.h"
#include "../common/logger.h"
#include "cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <pwd.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <sys/resource.h>

double worker_monotonic_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

void worker_runner_reset(ActiveWorkerJob *jobs, int max_jobs) {
    memset(jobs, 0, sizeof(ActiveWorkerJob) * (size_t)max_jobs);
}

void worker_runner_kill_all(ActiveWorkerJob *jobs, int max_jobs) {
    for (int i = 0; i < max_jobs; i++) {
        if (jobs[i].active) {
            kill(jobs[i].pid, SIGKILL);
            waitpid(jobs[i].pid, NULL, 0);
            worker_remove_job_dir(jobs[i].job_dir);
            jobs[i].active = false;
        }
    }
}

int worker_runner_active_count(const ActiveWorkerJob *jobs, int max_jobs) {
    int cnt = 0;
    for (int i = 0; i < max_jobs; i++) {
        if (jobs[i].active) cnt++;
    }
    return cnt;
}

void worker_runner_cancel(ActiveWorkerJob *jobs, int max_jobs, int32_t job_id) {
    for (int i = 0; i < max_jobs; i++) {
        if (jobs[i].active && jobs[i].job_id == job_id) {
            kill(jobs[i].pid, SIGKILL);
            waitpid(jobs[i].pid, NULL, 0);
            worker_remove_job_dir(jobs[i].job_dir);
            jobs[i].active = false;
            log_line("Cancelled Job %d via SIGKILL", job_id);
        }
    }
}

void worker_runner_launch(int sockfd, ActiveWorkerJob *jobs, int max_jobs, const MsgSchedRunJob *req) {
    int slot = -1;
    for (int i = 0; i < max_jobs; i++) {
        if (!jobs[i].active) { slot = i; break; }
    }
    if (slot < 0) return;

    ActiveWorkerJob *job = &jobs[slot];
    memset(job, 0, sizeof(*job));
    job->job_id = (int32_t)ntohl((uint32_t)req->job_id);
    job->cores = (int32_t)ntohl((uint32_t)req->cores);
    job->ram_mb = (int32_t)ntohl((uint32_t)req->ram_mb);
    job->time_limit_sec = (int32_t)ntohl((uint32_t)req->time_sec);
    job->gpu = (int32_t)ntohl((uint32_t)req->gpu);

    if (worker_prepare_job_dir(job->job_id, job->job_dir, sizeof(job->job_dir),
                               job->log_path, sizeof(job->log_path)) < 0) {
        MsgWorkerJobDone fail = {0};
        fail.job_id = htonl((uint32_t)job->job_id);
        fail.exit_code = htonl((uint32_t)-1);
        snprintf(fail.reason, sizeof(fail.reason), "Failed to create job workspace");
        send_packet(sockfd, MSG_WORKER_JOB_DONE, &fail, sizeof(fail));
        return;
    }

    char exec_target[512];
    
    /* --- PART 9: Cache Copy Logic --- */
    if (req->is_file) {
        if (worker_cache_copy_to_job(req->binary, req->file_hash, job->job_dir) < 0) {
            MsgWorkerCacheMiss miss = {0};
            miss.job_id = htonl((uint32_t)job->job_id);
            snprintf(miss.hash, sizeof(miss.hash), "%s", req->file_hash);
            send_packet(sockfd, MSG_WORKER_CACHE_MISS, &miss, sizeof(miss));
            worker_remove_job_dir(job->job_dir);
            return;
        }
        /* Copy the binary from the worker's cache into /tmp/osn_job_<id>/ */
        if (worker_cache_copy_to_job(req->binary, req->file_hash, job->job_dir) < 0) {
            MsgWorkerJobDone fail = {0};
            fail.job_id = htonl((uint32_t)job->job_id);
            fail.exit_code = htonl((uint32_t)-1);
            snprintf(fail.reason, sizeof(fail.reason), "Cached binary missing");
            send_packet(sockfd, MSG_WORKER_JOB_DONE, &fail, sizeof(fail));
            worker_remove_job_dir(job->job_dir);
            return;
        }
        /* Point execvp to the newly copied binary inside the workspace */
        const char *base = strrchr(req->binary, '/');
        base = base ? base + 1 : req->binary;
        snprintf(exec_target, sizeof(exec_target), "%s/%s", job->job_dir, base);
    } else {
        /* Bare PATH command (like 'ls'), run it directly */
        snprintf(exec_target, sizeof(exec_target), "%s", req->binary);
    }
    /* -------------------------------- */

    struct passwd *nobody_pw = (geteuid() == 0) ? getpwnam("nobody") : NULL;
    if (nobody_pw != NULL) {
        int r1 = chown(job->job_dir, nobody_pw->pw_uid, nobody_pw->pw_gid);
        int r2 = chown(job->log_path, nobody_pw->pw_uid, nobody_pw->pw_gid);
        if (req->is_file) chown(exec_target, nobody_pw->pw_uid, nobody_pw->pw_gid);
        (void)r1; (void)r2;
    }

    pid_t pid = fork();
    if (pid < 0) {
        worker_remove_job_dir(job->job_dir);
        return;
    }

    if (pid == 0) {
        if (chdir(job->job_dir) < 0) _exit(127);
        if (worker_redirect_child_io(job->log_path) < 0) _exit(127);

        if (nobody_pw != NULL) {
            if (setgid(nobody_pw->pw_gid) != 0 || setuid(nobody_pw->pw_uid) != 0) {
                fprintf(stderr, "Privilege drop to nobody failed.\n");
                _exit(126);
            }
        }

        struct rlimit rl_cpu = { .rlim_cur = (rlim_t)job->time_limit_sec,
                                 .rlim_max = (rlim_t)job->time_limit_sec };
        setrlimit(RLIMIT_CPU, &rl_cpu);

        rlim_t ram_bytes = (rlim_t)job->ram_mb * 1024ULL * 1024ULL;
        struct rlimit rl_as = { .rlim_cur = ram_bytes, .rlim_max = ram_bytes };
        setrlimit(RLIMIT_AS, &rl_as);

        struct rlimit rl_nproc = { .rlim_cur = 64, .rlim_max = 64 };
        setrlimit(RLIMIT_NPROC, &rl_nproc);

        char *exec_argv[] = { exec_target, NULL };
        execvp(exec_target, exec_argv);
        perror("execvp");
        _exit(127);
    }

    job->pid = pid;
    job->start_monotonic_sec = worker_monotonic_sec();
    job->read_offset = 0;
    job->active = true;
    log_line("Started Job %d (pid=%d, cmd='%s')", job->job_id, (int)pid, req->binary);
}

int worker_runner_reap_and_check_timeouts(int sockfd, ActiveWorkerJob *jobs, int max_jobs, double now) {
    for (int i = 0; i < max_jobs; i++) {
        if (!jobs[i].active) continue;

        bool timed_out = (now - jobs[i].start_monotonic_sec) >= (double)jobs[i].time_limit_sec;
        if (timed_out) {
            kill(jobs[i].pid, SIGKILL);
        }

        int wstatus = 0;
        pid_t w = waitpid(jobs[i].pid, &wstatus, timed_out ? 0 : WNOHANG);
        if (w == jobs[i].pid) {
            log_line("Job %d finished; flushing final logs and cleaning workspace.", jobs[i].job_id);
            if (worker_finalize_and_cleanup_job(sockfd, &jobs[i], wstatus, timed_out) < 0) {
                return -1;
            }
        }
    }
    return 0;
}