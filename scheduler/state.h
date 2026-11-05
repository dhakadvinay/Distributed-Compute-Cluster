#ifndef SCHED_STATE_H
#define SCHED_STATE_H

#include <stdbool.h>
#include <stdint.h>
#include "../common/protocol.h"
#include "log_buffer.h"
#include "cli.h"

#define MAX_CONNS 128
#define MAX_JOBS  256

typedef enum {
    CONN_UNKNOWN = 0,
    CONN_CLIENT,
    CONN_WORKER
} ConnKind;

typedef struct {
    bool active;
    int fd;
    ConnKind kind;
    /* Client fields */
    char username[MAX_USERNAME_LEN + 1];
    int32_t following_job_id;
    /* Worker fields */
    int32_t worker_id;
    WorkerState wstate;
    int32_t total_cores, free_cores;
    int32_t total_ram, free_ram;
    int32_t total_gpu, free_gpu;
    int32_t running_jobs;
} PeerConn;

typedef struct {
    bool in_use;
    int32_t job_id;
    char owner[MAX_USERNAME_LEN + 1];
    MsgSubmitJob spec;
    JobState state;
    int32_t assigned_worker_id;
    char fail_reason[128];
    JobLogRing logs;
} JobEntry;

extern PeerConn g_conns[MAX_CONNS];
extern JobEntry g_jobs[MAX_JOBS];

void sched_state_init(SchedulingAlgorithm algo);
int  sched_accept_conn(int conn_fd);
void sched_drop_conn(int idx);

JobEntry *sched_find_job(int32_t job_id);
JobEntry *sched_create_job(const char *owner, const MsgSubmitJob *spec);
PeerConn *sched_find_worker(int32_t worker_id);
int32_t   sched_alloc_worker_id(void);

void sched_send_text(int fd, uint16_t type, const char *fmt, ...);
void sched_push_user_event(const char *owner, const char *fmt, ...);
void sched_stream_job_log(JobEntry *job, const char *chunk, uint32_t len);
void sched_close_log_followers(JobEntry *job);

void sched_run_pass(void);

#endif /* SCHED_STATE_H */