#include "cron.h"
#include "state.h"
#include "../common/logger.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define MAX_CRONS 64

typedef struct {
    bool active;
    int32_t template_id;
    char owner[MAX_USERNAME_LEN + 1];
    MsgSubmitJob spec;
    int32_t interval_sec;
    int32_t run_count;
    double next_run_time;
} CronTemplate;

static CronTemplate g_crons[MAX_CRONS];
static int32_t g_next_cron_id = 1;

static double get_time_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

void sched_cron_init(void) {
    memset(g_crons, 0, sizeof(g_crons));
}

int32_t sched_cron_add(const char *owner, const MsgSubmitJob *spec) {
    for (int i = 0; i < MAX_CRONS; i++) {
        if (!g_crons[i].active) {
            g_crons[i].active = true;
            g_crons[i].template_id = g_next_cron_id++;
            snprintf(g_crons[i].owner, sizeof(g_crons[i].owner), "%s", owner);
            g_crons[i].spec = *spec;
            g_crons[i].interval_sec = spec->every_sec;
            g_crons[i].run_count = 0;
            g_crons[i].next_run_time = get_time_sec(); /* First copy goes in immediately */
            return g_crons[i].template_id;
        }
    }
    return -1;
}

int sched_cron_cancel(int32_t template_id) {
    for (int i = 0; i < MAX_CRONS; i++) {
        if (g_crons[i].active && g_crons[i].template_id == template_id) {
            g_crons[i].active = false;
            return 0;
        }
    }
    return -1;
}

void sched_cron_list(char *out_buf, size_t out_sz) {
    int off = snprintf(out_buf, out_sz,
                       "%-4s %-8s %-6s %-12s %s\n",
                       "ID", "Interval", "Runs", "User", "Command");
    int count = 0;
    for (int i = 0; i < MAX_CRONS; i++) {
        if (g_crons[i].active) {
            off += snprintf(out_buf + off, out_sz - (size_t)off,
                            "%-4d %-8d %-6d %-12s %s\n",
                            g_crons[i].template_id, g_crons[i].interval_sec,
                            g_crons[i].run_count, g_crons[i].owner,
                            g_crons[i].spec.binary);
            count++;
        }
    }
    if (count == 0) {
        snprintf(out_buf + off, out_sz - (size_t)off, "(no active crons)\n");
    }
}

void sched_cron_tick(void) {
    double now = get_time_sec();
    bool jobs_added = false;

    for (int i = 0; i < MAX_CRONS; i++) {
        if (g_crons[i].active && now >= g_crons[i].next_run_time) {
            g_crons[i].run_count++;
            g_crons[i].next_run_time = now + (double)g_crons[i].interval_sec;

            /* Spawns a fresh copy using the same command and resources */
            JobEntry *job = sched_create_job(g_crons[i].owner, &g_crons[i].spec);
            if (job) {
                log_line("Cron %d injected Job %d (run #%d)",
                         g_crons[i].template_id, job->job_id, g_crons[i].run_count);
                sched_push_user_event(g_crons[i].owner,
                                      "[Event] Cron %d injected Job %d (run #%d).",
                                      g_crons[i].template_id, job->job_id, g_crons[i].run_count);
                jobs_added = true;
            } else {
                log_line("Cron %d failed to inject (job table full)", g_crons[i].template_id);
            }
        }
    }

    if (jobs_added) {
        sched_run_pass();
    }
}