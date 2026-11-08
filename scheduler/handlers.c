#include "handlers.h"
#include "state.h"
#include "../common/net.h"
#include "../common/logger.h"
#include "cron.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>

static void handle_nodes(PeerConn *c, uint32_t len)
{
    discard_payload(c->fd, len);
    char out[4096];
    int off = snprintf(out, sizeof(out),
                       "--- Cluster Status ---\n"
                       "%-6s %-10s %-18s %-18s %-16s %s\n",
                       "ID", "Status", "Cores (Free/Tot)", "RAM (Free/Tot)", "GPU (Free/Tot)", "Jobs");
    int count = 0;
    for (int i = 0; i < MAX_CONNS; i++)
    {
        if (g_conns[i].active && g_conns[i].kind == CONN_WORKER)
        {
            char cores_s[32], ram_s[32], gpu_s[32];
            snprintf(cores_s, sizeof(cores_s), "%d / %d", g_conns[i].free_cores, g_conns[i].total_cores);
            snprintf(ram_s, sizeof(ram_s), "%d / %d", g_conns[i].free_ram, g_conns[i].total_ram);
            snprintf(gpu_s, sizeof(gpu_s), "%d / %d", g_conns[i].free_gpu, g_conns[i].total_gpu);
            off += snprintf(out + off, sizeof(out) - (size_t)off,
                            "%-6d %-10s %-18s %-18s %-16s %d\n",
                            g_conns[i].worker_id, worker_state_name(g_conns[i].wstate),
                            cores_s, ram_s, gpu_s, g_conns[i].running_jobs);
            count++;
        }
    }
    if (count == 0)
    {
        off += snprintf(out + off, sizeof(out) - (size_t)off, "(no workers connected)\n");
    }
    off += snprintf(out + off, sizeof(out) - (size_t)off, "----------------------");
    sched_send_text(c->fd, MSG_CMD_RESPONSE, "%s", out);
}

static void handle_logs_req(PeerConn *c, const MsgJobIdReq *req)
{
    JobEntry *job = sched_find_job(req->id);
    if (!job)
    {
        sched_send_text(c->fd, req->follow ? MSG_LOG_STREAM_END : MSG_CMD_RESPONSE,
                        "[Scheduler] Job %d not found.", req->id);
        return;
    }

    char *linear = NULL;
    size_t stored = job->logs.len;
    if (stored > 0)
    {
        linear = (char *)malloc(stored);
        if (linear)
            stored = log_ring_read_all(&job->logs, linear, stored);
    }

    if (!req->follow)
    {
        if (!linear || stored == 0)
        {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "(no output yet for Job %d)", job->job_id);
        }
        else
        {
            send_packet(c->fd, MSG_CMD_RESPONSE, linear, (uint32_t)stored);
        }
    }
    else
    {
        log_line("Client '%s' following Job %d logs", c->username, job->job_id);
        if (linear && stored > 0)
        {
            send_packet(c->fd, MSG_LOG_STREAM_DATA, linear, (uint32_t)stored);
        }
        if (job->state == JOB_COMPLETED || job->state == JOB_FAILED ||
            job->state == JOB_CANCELLED || job->state == JOB_FAILED_PERMANENT)
        {
            sched_send_text(c->fd, MSG_LOG_STREAM_END, "--- [Job %d already %s] ---",
                            job->job_id, job_state_name(job->state));
        }
        else
        {
            c->following_job_id = job->job_id;
        }
    }

    free(linear);
}

void sched_handle_packet(int idx, uint16_t type, uint32_t len)
{
    PeerConn *c = &g_conns[idx];

    if (type == MSG_CLIENT_LOGIN && len == sizeof(MsgClientLogin))
    {
        MsgClientLogin login;
        if (recv_all(c->fd, &login, sizeof(login)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        login.username[MAX_USERNAME_LEN] = '\0';
        c->kind = CONN_CLIENT;
        snprintf(c->username, sizeof(c->username), "%s", login.username);
        log_line("Client '%s' logged in (fd=%d)", c->username, c->fd);
        send_packet(c->fd, MSG_LOGIN_ACK, NULL, 0);
        return;
    }

    if (type == MSG_WORKER_REGISTER && len == sizeof(MsgWorkerRegister))
    {
        MsgWorkerRegister reg;
        if (recv_all(c->fd, &reg, sizeof(reg)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        c->kind = CONN_WORKER;
        c->wstate = WORKER_ALIVE;
        c->worker_id = sched_alloc_worker_id();
        c->total_cores = c->free_cores = (int32_t)ntohl((uint32_t)reg.cores);
        c->total_ram = c->free_ram = (int32_t)ntohl((uint32_t)reg.ram_mb);
        c->total_gpu = c->free_gpu = (int32_t)ntohl((uint32_t)reg.gpu);
        log_line("Worker %d registered (%d Cores, %dMB RAM, %d GPU)",
                 c->worker_id, c->total_cores, c->total_ram, c->total_gpu);
        MsgWorkerRegAck ack = {.worker_id = htonl((uint32_t)c->worker_id)};
        send_packet(c->fd, MSG_WORKER_REG_ACK, &ack, sizeof(ack));
        sched_run_pass();
        return;
    }

    if (type == MSG_WORKER_HEARTBEAT)
    {
        if (discard_payload(c->fd, len) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        sched_run_pass();
        return;
    }

    if (type == MSG_WORKER_LOG_CHUNK && len >= sizeof(MsgWorkerLogHdr))
    {
        MsgWorkerLogHdr lhdr;
        if (recv_all(c->fd, &lhdr, sizeof(lhdr)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        int32_t jid = (int32_t)ntohl((uint32_t)lhdr.job_id);
        uint32_t dlen = ntohl(lhdr.data_len);
        if (sizeof(lhdr) + dlen != len)
        {
            sched_drop_conn(idx);
            return;
        }

        char *chunk = (char *)malloc((size_t)dlen + 1);
        if (!chunk)
        {
            sched_drop_conn(idx);
            return;
        }
        if (dlen > 0 && recv_all(c->fd, chunk, dlen) < 0)
        {
            free(chunk);
            sched_drop_conn(idx);
            return;
        }
        JobEntry *job = sched_find_job(jid);
        if (job)
            sched_stream_job_log(job, chunk, dlen);
        free(chunk);
        return;
    }

    if (type == MSG_WORKER_JOB_DONE && len == sizeof(MsgWorkerJobDone))
    {
        MsgWorkerJobDone done;
        if (recv_all(c->fd, &done, sizeof(done)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        int32_t jid = (int32_t)ntohl((uint32_t)done.job_id);
        int32_t exit_code = (int32_t)ntohl((uint32_t)done.exit_code);
        int32_t term_sig = (int32_t)ntohl((uint32_t)done.term_signal);

        JobEntry *job = sched_find_job(jid);
        if (job && job->state == JOB_RUNNING)
        {
            c->free_cores += job->spec.cores;
            c->free_ram += job->spec.ram_mb;
            c->free_gpu += job->spec.gpu;
            if (c->running_jobs > 0)
                c->running_jobs--;

            if (!done.timed_out && term_sig == 0 && exit_code == 0)
            {
                job->state = JOB_COMPLETED;
                log_line("Job %d COMPLETED on Worker %d", jid, c->worker_id);
                sched_push_user_event(job->owner, "[Event] Job %d COMPLETED successfully.", jid);
            }
            else
            {
                job->state = JOB_FAILED;
                snprintf(job->fail_reason, sizeof(job->fail_reason), "%s", done.reason);
                log_line("Job %d FAILED on Worker %d (%s)", jid, c->worker_id, done.reason);
                sched_push_user_event(job->owner, "[Event] Job %d FAILED. Reason: %s.", jid, done.reason);
            }
            sched_close_log_followers(job);
            sched_run_pass();
        }
        return;
    }

    if (type == MSG_CMD_NODES)
    {
        handle_nodes(c, len);
        return;
    }

    if (type == MSG_CMD_SUBMIT && len == sizeof(MsgSubmitJob))
    {
        MsgSubmitJob sub;
        if (recv_all(c->fd, &sub, sizeof(sub)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        JobEntry *job = sched_create_job(c->username, &sub);
        if (!job)
        {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Scheduler] Error: Job table full.");
            return;
        }
        log_line("Job %d SUBMITTED by %s (%s)", job->job_id, c->username, sub.binary);
        sched_send_text(c->fd, MSG_CMD_RESPONSE,
                        "[Client] Job submitted.\n[Client] Job ID assigned: %d", job->job_id);
        sched_run_pass();
        return;
    }

    if (type == MSG_CMD_STATUS && len == sizeof(MsgJobIdReq))
    {
        MsgJobIdReq req;
        if (recv_all(c->fd, &req, sizeof(req)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        JobEntry *job = sched_find_job(req.id);
        if (!job)
        {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Scheduler] Job %d not found.", req.id);
            return;
        }
        char wbuf[32];
        if (job->assigned_worker_id > 0)
            snprintf(wbuf, sizeof(wbuf), "Worker %d", job->assigned_worker_id);
        else
            snprintf(wbuf, sizeof(wbuf), "None");

        sched_send_text(c->fd, MSG_CMD_RESPONSE,
                        "[Job %d] User: %s\n[Job %d] Status: %s%s%s%s\n[Job %d] Assigned to: %s",
                        job->job_id, job->owner,
                        job->job_id, job_state_name(job->state),
                        job->fail_reason[0] ? " (" : "",
                        job->fail_reason[0] ? job->fail_reason : "",
                        job->fail_reason[0] ? ")" : "",
                        job->job_id, wbuf);
        return;
    }

    if (type == MSG_CMD_LOGS && len == sizeof(MsgJobIdReq))
    {
        MsgJobIdReq req;
        if (recv_all(c->fd, &req, sizeof(req)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        handle_logs_req(c, &req);
        return;
    }

    if (type == MSG_CMD_LOGS_STOP && len == sizeof(MsgJobIdReq))
    {
        MsgJobIdReq stopReq;
        if (recv_all(c->fd, &stopReq, sizeof(stopReq)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        JobEntry *job = sched_find_job(stopReq.id);
        if (job)
        {
            log_ring_remove_subscriber(&job->logs, c->fd);
        }
        c->following_job_id = 0;
        return;
    }

    if (type == MSG_CMD_CANCEL && len == sizeof(MsgJobIdReq))
    {
        MsgJobIdReq req;
        if (recv_all(c->fd, &req, sizeof(req)) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        JobEntry *job = sched_find_job(req.id);
        if (!job)
        {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Scheduler] Job %d not found.", req.id);
            return;
        }
        if (job->state == JOB_COMPLETED || job->state == JOB_FAILED ||
            job->state == JOB_CANCELLED || job->state == JOB_FAILED_PERMANENT)
        {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Scheduler] Job %d is already %s.",
                            job->job_id, job_state_name(job->state));
            return;
        }

        const char *prev = job_state_name(job->state);
        if (job->state == JOB_RUNNING)
        {
            PeerConn *wk = sched_find_worker(job->assigned_worker_id);
            if (wk)
            {
                MsgJobIdReq kreq = {.id = htonl((uint32_t)job->job_id), .follow = 0};
                send_packet(wk->fd, MSG_SCHED_KILL_JOB, &kreq, sizeof(kreq));
                wk->free_cores += job->spec.cores;
                wk->free_ram += job->spec.ram_mb;
                wk->free_gpu += job->spec.gpu;
                if (wk->running_jobs > 0)
                    wk->running_jobs--;
            }
        }
        job->state = JOB_CANCELLED;
        log_line("Job %d %s -> CANCELLED (requested by %s)", job->job_id, prev, c->username);
        sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Client] Cancel requested for Job %d.", job->job_id);
        sched_push_user_event(job->owner, "[Event] Job %d %s -> CANCELLED (requested by %s).",
                              job->job_id, prev, c->username);
        sched_close_log_followers(job);
        sched_run_pass();
        return;
    }

    if (type == MSG_CMD_CRONS || type == MSG_CMD_CANCEL_CRON || type == MSG_CMD_MIGRATE)
    {
        if (discard_payload(c->fd, len) < 0)
        {
            sched_drop_conn(idx);
            return;
        }
        sched_send_text(c->fd, MSG_CMD_RESPONSE,
                        "[Scheduler] Command parsed; handler scheduled for Milestone 3/4.");
        return;
    }

    if (type == MSG_WORKER_DRAINING) {
        if (discard_payload(c->fd, len) < 0) { sched_drop_conn(idx); return; }
        if (c->wstate != WORKER_DRAINING) {
            c->wstate = WORKER_DRAINING;
            log_line("Worker %d state -> DRAINING", c->worker_id);
        }
        return;
    }

    if (discard_payload(c->fd, len) < 0)
    {
        sched_drop_conn(idx);
    }
    if (type == MSG_CMD_SUBMIT && len == sizeof(MsgSubmitJob)) {
        MsgSubmitJob sub;
        if (recv_all(c->fd, &sub, sizeof(sub)) < 0) { sched_drop_conn(idx); return; }
        
        if (sub.every_sec > 0) {
            int32_t tid = sched_cron_add(c->username, &sub);
            if (tid < 0) {
                sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Scheduler] Error: Cron template table full.");
            } else {
                log_line("Cron %d REGISTERED by %s (%s, every %ds)", 
                         tid, c->username, sub.binary, sub.every_sec);
                sched_send_text(c->fd, MSG_CMD_RESPONSE,
                                "[Client] Cron template registered.\n[Client] Template ID assigned: %d", tid);
            }
            return;
        }

        /* Normal one-off job */
        JobEntry *job = sched_create_job(c->username, &sub);
        if (!job) {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Scheduler] Error: Job table full.");
            return;
        }
        log_line("Job %d SUBMITTED by %s (%s)", job->job_id, c->username, sub.binary);
        sched_send_text(c->fd, MSG_CMD_RESPONSE,
                        "[Client] Job submitted.\n[Client] Job ID assigned: %d", job->job_id);
        sched_run_pass();
        return;
    }

    if (type == MSG_CMD_CRONS) {
        discard_payload(c->fd, len);
        char out[4096];
        sched_cron_list(out, sizeof(out));
        sched_send_text(c->fd, MSG_CMD_RESPONSE, "%s", out);
        return;
    }

    if (type == MSG_CMD_CANCEL_CRON && len == sizeof(MsgJobIdReq)) {
        MsgJobIdReq req;
        if (recv_all(c->fd, &req, sizeof(req)) < 0) { sched_drop_conn(idx); return; }
        if (sched_cron_cancel(req.id) == 0) {
            log_line("Cron %d CANCELLED by %s", req.id, c->username);
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "[Scheduler] Cancelled cron template %d.", req.id);
        } else {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, 
                            "[Scheduler] Error: Unknown or already cancelled cron ID %d.", req.id);
        }
        return;
    }
    if (type == MSG_WORKER_CACHE_STATE && len == sizeof(MsgWorkerCacheState)) {
        MsgWorkerCacheState msg;
        if (recv_all(c->fd, &msg, sizeof(msg)) < 0) { sched_drop_conn(idx); return; }
        /* Reuse your sched_handle_cache_report logic from Part 9 */
        bool found = false;
        for (int i = 0; i < c->cache_count; i++) {
            if (strcmp(c->cached_hashes[i], msg.hash) == 0) found = true;
        }
        if (!found && c->cache_count < 32) {
            snprintf(c->cached_hashes[c->cache_count++], MAX_HASH_LEN, "%s", msg.hash);
        }
        return;
    }

    if (type == MSG_WORKER_CACHE_EVICT && len == sizeof(MsgWorkerCacheState)) {
        MsgWorkerCacheState msg;
        if (recv_all(c->fd, &msg, sizeof(msg)) < 0) { sched_drop_conn(idx); return; }
        for (int i = 0; i < c->cache_count; i++) {
            if (strcmp(c->cached_hashes[i], msg.hash) == 0) {
                c->cached_hashes[i][0] = '\0'; /* Mark empty */
            }
        }
        return;
    }

    if (type == MSG_WORKER_CACHE_MISS && len == sizeof(MsgWorkerCacheMiss)) {
        MsgWorkerCacheMiss msg;
        if (recv_all(c->fd, &msg, sizeof(msg)) < 0) { sched_drop_conn(idx); return; }
        
        int32_t jid = (int32_t)ntohl((uint32_t)msg.job_id);
        JobEntry *job = sched_find_job(jid);
        
        /* Drop the hash for this worker */
        for (int i = 0; i < c->cache_count; i++) {
            if (strcmp(c->cached_hashes[i], msg.hash) == 0) c->cached_hashes[i][0] = '\0';
        }

        /* Put job back to QUEUED safely */
        if (job && job->state == JOB_RUNNING) {
            c->free_cores += job->spec.cores;
            c->free_ram   += job->spec.ram_mb;
            c->free_gpu   += job->spec.gpu;
            if (c->running_jobs > 0) c->running_jobs--;
            job->state = JOB_QUEUED;
            job->assigned_worker_id = 0;
            log_line("Job %d missing cache on Worker %d. Rescheduling.", jid, c->worker_id);
        }
        sched_run_pass();
        return;
    }

}
static void handle_logs_req(PeerConn *c, const MsgJobIdReq *req)
{
    JobEntry *job = sched_find_job(req->id);
    if (!job)
    {
        sched_send_text(c->fd, req->follow ? MSG_LOG_STREAM_END : MSG_CMD_RESPONSE,
                        "[Scheduler] Job %d not found.", req->id);
        return;
    }

    /* 1. Extract linear copy of the current 64 KB ring buffer */
    char *linear = NULL;
    size_t stored = job->logs.len;
    if (stored > 0)
    {
        linear = (char *)malloc(stored);
        if (linear)
        {
            stored = log_ring_read_all(&job->logs, linear, stored);
        }
    }

    if (!req->follow)
    {
        /* One-shot logs <job_id>: return snapshot */
        if (!linear || stored == 0)
        {
            sched_send_text(c->fd, MSG_CMD_RESPONSE, "(no output yet for Job %d)", job->job_id);
        }
        else
        {
            send_packet(c->fd, MSG_CMD_RESPONSE, linear, (uint32_t)stored);
        }
    }
    else
    {
        /* Follow mode: logs <job_id> -f */
        log_line("Client '%s' following Job %d logs", c->username, job->job_id);

        /* Send historical buffered backlog first */
        if (linear && stored > 0)
        {
            send_packet(c->fd, MSG_LOG_STREAM_DATA, linear, (uint32_t)stored);
        }

        /* If job is already terminal, send footer immediately and stop */
        if (job->state == JOB_COMPLETED || job->state == JOB_FAILED ||
            job->state == JOB_CANCELLED || job->state == JOB_FAILED_PERMANENT)
        {
            char footer[128];
            snprintf(footer, sizeof(footer),
                     "\n--- [Job %d already %s] ---", job->job_id, job_state_name(job->state));
            send_packet(c->fd, MSG_LOG_STREAM_END, footer, (uint32_t)strlen(footer));
        }
        else
        {
            /* Subscribe client socket for future live log broadcasts */
            log_ring_add_subscriber(&job->logs, c->fd);
            c->following_job_id = job->job_id;
        }
    }

    free(linear);
}