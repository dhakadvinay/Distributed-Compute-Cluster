#ifndef WORKER_RUNNER_H
#define WORKER_RUNNER_H

#include "output_capture.h"
#include "../common/protocol.h"

double worker_monotonic_sec(void);
void worker_runner_reset(ActiveWorkerJob *jobs, int max_jobs);
void worker_runner_kill_all(ActiveWorkerJob *jobs, int max_jobs);
void worker_runner_launch(int sockfd, ActiveWorkerJob *jobs, int max_jobs, const MsgSchedRunJob *req);
void worker_runner_cancel(ActiveWorkerJob *jobs, int max_jobs, int32_t job_id);
int  worker_runner_reap_and_check_timeouts(int sockfd, ActiveWorkerJob *jobs, int max_jobs, double now);
int  worker_runner_active_count(const ActiveWorkerJob *jobs, int max_jobs);

#endif /* WORKER_RUNNER_H */