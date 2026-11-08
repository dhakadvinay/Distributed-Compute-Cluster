#include "state.h"
#include "../common/net.h"
#include "../common/logger.h"

#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <arpa/inet.h>

PeerConn g_conns[MAX_CONNS];
JobEntry g_jobs[MAX_JOBS];

static SchedulingAlgorithm g_algo = ALGO_FIFO;
static int32_t g_next_worker_id = 1001;
static int32_t g_next_job_id    = 1;

void sched_state_init(SchedulingAlgorithm algo) {
    memset(g_conns, 0, sizeof(g_conns));
    memset(g_jobs, 0, sizeof(g_jobs));
    g_algo = algo;
}

int32_t sched_alloc_worker_id(void) {
    return g_next_worker_id++;
}

int sched_accept_conn(int conn_fd) {
    for (int i = 0; i < MAX_CONNS; i++) {
        if (!g_conns[i].active) {
            memset(&g_conns[i], 0, sizeof(PeerConn));
            g_conns[i].active = true;
            g_conns[i].fd = conn_fd;
            return i;
        }
    }
    close(conn_fd);
    return -1;
}

JobEntry *sched_find_job(int32_t job_id) {
    for (int i = 0; i < MAX_JOBS; i++) {
        if (g_jobs[i].in_use && g_jobs[i].job_id == job_id) return &g_jobs[i];
    }
    return NULL;
}

JobEntry *sched_create_job(const char *owner, const MsgSubmitJob *spec) {
    for (int i = 0; i < MAX_JOBS; i++) {
        if (!g_jobs[i].in_use) {
            JobEntry *j = &g_jobs[i];
            memset(j, 0, sizeof(*j));
            j->in_use = true;
            j->job_id = g_next_job_id++;
            snprintf(j->owner, sizeof(j->owner), "%s", owner);
            j->spec = *spec;
            j->state = JOB_QUEUED;
            log_ring_init(&j->logs);
            return j;
        }
    }
    return NULL;
}

PeerConn *sched_find_worker(int32_t worker_id) {
    for (int i = 0; i < MAX_CONNS; i++) {
        if (g_conns[i].active && g_conns[i].kind == CONN_WORKER &&
            g_conns[i].worker_id == worker_id) {
            return &g_conns[i];
        }
    }
    return NULL;
}

void sched_send_text(int fd, uint16_t type, const char *fmt, ...) {
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof(buf)) n = (int)sizeof(buf) - 1;
    send_packet(fd, type, buf, (uint32_t)n);
}

void sched_push_user_event(const char *owner, const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof(msg)) n = (int)sizeof(msg) - 1;

    for (int i = 0; i < MAX_CONNS; i++) {
        if (g_conns[i].active && g_conns[i].kind == CONN_CLIENT &&
            strcmp(g_conns[i].username, owner) == 0) {
            send_packet(g_conns[i].fd, MSG_ASYNC_EVENT, msg, (uint32_t)n);
        }
    }
}

void sched_stream_job_log(JobEntry *job, const char *chunk, uint32_t len) {
    if (len == 0) return;
    log_ring_append(&job->logs, chunk, len);

    for (int i = 0; i < MAX_CONNS; i++) {
        if (g_conns[i].active && g_conns[i].kind == CONN_CLIENT &&
            g_conns[i].following_job_id == job->job_id) {
            send_packet(g_conns[i].fd, MSG_LOG_STREAM_DATA, chunk, len);
        }
    }
}

void sched_close_log_followers(JobEntry *job) {
    char footer[128];
    int n = snprintf(footer, sizeof(footer),
                     "\n--- [Job %d %s] ---", job->job_id, job_state_name(job->state));
    for (int i = 0; i < MAX_CONNS; i++) {
        if (g_conns[i].active && g_conns[i].kind == CONN_CLIENT &&
            g_conns[i].following_job_id == job->job_id) {
            send_packet(g_conns[i].fd, MSG_LOG_STREAM_END, footer, (uint32_t)n);
            g_conns[i].following_job_id = 0;
        }
    }
}

void sched_drop_conn(int idx) {
    if (!g_conns[idx].active) return;

    if (g_conns[idx].kind == CONN_CLIENT) {
        log_line("Client '%s' disconnected (fd=%d)", g_conns[idx].username, g_conns[idx].fd);
    } else if (g_conns[idx].kind == CONN_WORKER) {
        int32_t wid = g_conns[idx].worker_id;
        log_line("Worker %d disconnected.", wid);
        for (int j = 0; j < MAX_JOBS; j++) {
            if (g_jobs[j].in_use && g_jobs[j].state == JOB_RUNNING &&
                g_jobs[j].assigned_worker_id == wid) {
                g_jobs[j].state = JOB_QUEUED;
                g_jobs[j].assigned_worker_id = 0;
                sched_push_user_event(g_jobs[j].owner,
                                      "[Event] WARNING: Worker %d disconnected; Job %d moved back to QUEUED.",
                                      wid, g_jobs[j].job_id);
            }
        }
    }
    close(g_conns[idx].fd);
    memset(&g_conns[idx], 0, sizeof(PeerConn));
    sched_run_pass();
}

void sched_run_pass(void) {
    (void)g_algo; /* Teammate 2 plugs PRIORITY / aging / tiebreakers here */
    for (int j = 0; j < MAX_JOBS; j++) {
        if (!g_jobs[j].in_use || g_jobs[j].state != JOB_QUEUED) continue;

        JobEntry *job = &g_jobs[j];
        bool matched = false;

        for (int w = 0; w < MAX_CONNS; w++) {
            PeerConn *wk = &g_conns[w];
            if (!wk->active || wk->kind != CONN_WORKER || wk->wstate != WORKER_ALIVE) continue;

            if (wk->free_cores >= job->spec.cores &&
                wk->free_ram >= job->spec.ram_mb &&
                wk->free_gpu >= job->spec.gpu) {

                MsgSchedRunJob run = {0};
                run.job_id = htonl((uint32_t)job->job_id);
                run.cores = htonl((uint32_t)job->spec.cores);
                run.ram_mb = htonl((uint32_t)job->spec.ram_mb);
                run.time_sec = htonl((uint32_t)job->spec.time_sec);
                run.gpu = htonl((uint32_t)job->spec.gpu);
                snprintf(run.binary, sizeof(run.binary), "%s", job->spec.binary);

                if (send_packet(wk->fd, MSG_SCHED_RUN_JOB, &run, sizeof(run)) == 0) {
                    wk->free_cores -= job->spec.cores;
                    wk->free_ram -= job->spec.ram_mb;
                    wk->free_gpu -= job->spec.gpu;
                    wk->running_jobs++;

                    job->state = JOB_RUNNING;
                    job->assigned_worker_id = wk->worker_id;

                    log_line("Job %d -> Worker %d", job->job_id, wk->worker_id);
                    sched_push_user_event(job->owner, "[Event] Job %d RUNNING on Worker %d.",
                                          job->job_id, wk->worker_id);
                    matched = true;
                    break;
                }
            }
        }

        if (!matched && g_algo == ALGO_FIFO) {
            break; /* FIFO head-of-line blocking per Section 4B */
        }
    }
}
void sched_stream_job_log(JobEntry *job, const char *chunk, uint32_t len) {
    if (len == 0 || chunk == NULL) return;

    /* 1. Append into the job's 64 KB ring buffer */
    log_ring_append(&job->logs, chunk, len);

    /* 2. Broadcast live chunk to all active 'logs -f' followers */
    log_ring_broadcast(&job->logs, chunk, len);
}

void sched_close_log_followers(JobEntry *job) {
    char footer[128];
    snprintf(footer, sizeof(footer),
             "\n--- [Job %d %s] ---", job->job_id, job_state_name(job->state));

    /* Flushes end packet to all followers and resets subscriber list */
    log_ring_notify_end(&job->logs, footer);
}

void sched_handle_cache_report(int idx, const char *hash) {
    PeerConn *wk = &g_conns[idx];
    for (int i = 0; i < wk->cache_count; i++) {
        if (strcmp(wk->cached_hashes[i], hash) == 0) return;
    }
    if (wk->cache_count < 32) {
        snprintf(wk->cached_hashes[wk->cache_count++], MAX_HASH_LEN, "%s", hash);
    }
}

static bool worker_has_hash(PeerConn *wk, const char *hash) {
    for (int i = 0; i < wk->cache_count; i++) {
        if (strcmp(wk->cached_hashes[i], hash) == 0) return true;
    }
    return false;
}

static bool is_better_worker(PeerConn *cand, bool cand_cached, PeerConn *best, bool best_cached) {
    if (!best) return true;
    
    bool cand_idle = (cand->running_jobs == 0);
    bool best_idle = (best->running_jobs == 0);
    
    /* 1. Idle workers first */
    if (cand_idle != best_idle) return cand_idle;
    /* 2. Binary already cached */
    if (cand_cached != best_cached) return cand_cached;
    /* 3. Lowest CPU% (Section 4D placeholder) */
    /* 4. Fewest running jobs */
    if (cand->running_jobs != best->running_jobs) {
        return cand->running_jobs < best->running_jobs;
    }
    return false; /* Not better */
}

void sched_run_pass(void) {
    for (int j = 0; j < MAX_JOBS; j++) {
        if (!g_jobs[j].in_use || g_jobs[j].state != JOB_QUEUED) continue;
        JobEntry *job = &g_jobs[j];

        uint32_t file_size = 0;
        char file_hash[MAX_HASH_LEN] = {0};
        bool is_file = (get_file_info(job->spec.binary, &file_size, file_hash, sizeof(file_hash)) == 0);

        PeerConn *best_wk = NULL;
        bool best_cached = false;

        for (int w = 0; w < MAX_CONNS; w++) {
            PeerConn *wk = &g_conns[w];
            if (!wk->active || wk->kind != CONN_WORKER || wk->wstate != WORKER_ALIVE) continue;

            if (wk->free_cores >= job->spec.cores &&
                wk->free_ram >= job->spec.ram_mb &&
                wk->free_gpu >= job->spec.gpu) {
                
                bool cand_cached = is_file && worker_has_hash(wk, file_hash);
                if (is_better_worker(wk, cand_cached, best_wk, best_cached)) {
                    best_wk = wk;
                    best_cached = cand_cached;
                }
            }
        }

        if (best_wk) {
            MsgSchedRunJob run = {0};
            run.job_id = htonl((uint32_t)job->job_id);
            run.cores = htonl((uint32_t)job->spec.cores);
            run.ram_mb = htonl((uint32_t)job->spec.ram_mb);
            run.time_sec = htonl((uint32_t)job->spec.time_sec);
            run.gpu = htonl((uint32_t)job->spec.gpu);
            snprintf(run.binary, sizeof(run.binary), "%s", job->spec.binary);

            if (is_file) {
                run.is_file = 1;
                run.file_size = htonl(file_size);
                snprintf(run.file_hash, sizeof(run.file_hash), "%s", file_hash);
                run.requires_transfer = best_cached ? 0 : 1;
            }

            if (send_packet(best_wk->fd, MSG_SCHED_RUN_JOB, &run, sizeof(run)) == 0) {
                if (run.requires_transfer) {
                    /* Stream file raw bytes immediately after Run packet */
                    FILE *f = fopen(job->spec.binary, "rb");
                    if (f) {
                        char chunk[4096];
                        size_t n;
                        while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0) {
                            send_all(best_wk->fd, chunk, n);
                        }
                        fclose(f);
                        log_line("Job %d: sent %s (%u bytes, sha256 %s...) -> Worker %d", 
                                 job->job_id, job->spec.binary, file_size, file_hash, best_wk->worker_id);
                        
                        /* Remember worker now has this cached */
                        sched_handle_cache_report(best_wk - g_conns, file_hash);
                    }
                } else if (is_file) {
                    log_line("Job %d: %s already cached (sha256 %s...) on Worker %d, not sending", 
                             job->job_id, job->spec.binary, file_hash, best_wk->worker_id);
                }

                best_wk->free_cores -= job->spec.cores;
                best_wk->free_ram -= job->spec.ram_mb;
                best_wk->free_gpu -= job->spec.gpu;
                best_wk->running_jobs++;

                job->state = JOB_RUNNING;
                job->assigned_worker_id = best_wk->worker_id;

                sched_push_user_event(job->owner, "[Event] Job %d RUNNING on Worker %d.",
                                      job->job_id, best_wk->worker_id);
            }
        } else if (g_algo == ALGO_FIFO) {
            break; /* FIFO head-of-line blocking */
        }
    }
}

void sched_drop_conn(int idx) {
    if (!g_conns[idx].active) return;

    int fd = g_conns[idx].fd;

    if (g_conns[idx].kind == CONN_CLIENT) {
        log_line("Client '%s' disconnected (fd=%d)", g_conns[idx].username, fd);
        /* Clean up any log ring subscriptions held by this client */
        for (int j = 0; j < MAX_JOBS; j++) {
            if (g_jobs[j].in_use) {
                log_ring_remove_subscriber(&g_jobs[j].logs, fd);
            }
        }
    } else if (g_conns[idx].kind == CONN_WORKER) {
        int32_t wid = g_conns[idx].worker_id;
        log_line("Worker %d disconnected.", wid);
        for (int j = 0; j < MAX_JOBS; j++) {
            if (g_jobs[j].in_use && g_jobs[j].state == JOB_RUNNING &&
                g_jobs[j].assigned_worker_id == wid) {
                g_jobs[j].state = JOB_QUEUED;
                g_jobs[j].assigned_worker_id = 0;
                sched_push_user_event(g_jobs[j].owner,
                                      "[Event] WARNING: Worker %d disconnected; Job %d moved back to QUEUED.",
                                      wid, g_jobs[j].job_id);
            }
        }
    }

    close(fd);
    memset(&g_conns[idx], 0, sizeof(PeerConn));
    sched_run_pass();
}