#ifndef WORKER_OUTPUT_CAPTURE_H
#define WORKER_OUTPUT_CAPTURE_H

#include <sys/types.h>
#include <stdbool.h>
#include <stdint.h>

#define MAX_ACTIVE_WORKER_JOBS 64
#define LOG_POLL_INTERVAL_MS   500

typedef struct {
    bool active;
    int32_t job_id;
    pid_t pid;
    int32_t cores;
    int32_t ram_mb;
    int32_t gpu;
    int32_t time_limit_sec;
    double start_monotonic_sec;
    off_t read_offset;          /* Tracks bytes already streamed to scheduler */
    char job_dir[256];          /* /tmp/osn_job_<JobID> */
    char log_path[300];         /* /tmp/osn_job_<JobID>/output.log */
} ActiveWorkerJob;

/* Parent calls before fork(): creates /tmp/osn_job_<JobID> cleanly */
int worker_prepare_job_dir(int32_t job_id, char *out_dir, size_t dir_sz,
                           char *out_log_path, size_t log_sz);

/* Child calls after chdir() & before execvp(): redirects stdout & stderr into output.log */
int worker_redirect_child_io(const char *log_path);

/* Streams newly appended bytes since job->read_offset over sockfd to scheduler */
int worker_stream_new_log_bytes(int sockfd, ActiveWorkerJob *job);

/* Called every ~500 ms in the worker event loop across all active jobs */
int worker_poll_all_job_logs(int sockfd, ActiveWorkerJob *jobs, int max_jobs);

/* Called immediately upon waitpid() exit: flushes remaining unread bytes, sends
 * MSG_WORKER_JOB_DONE, and recursively deletes /tmp/osn_job_<JobID> */
int worker_finalize_and_cleanup_job(int sockfd, ActiveWorkerJob *job,
                                    int wait_status, bool wall_timeout);

/* Recursively removes /tmp/osn_job_<JobID> */
void worker_remove_job_dir(const char *dir_path);

#endif /* WORKER_OUTPUT_CAPTURE_H */