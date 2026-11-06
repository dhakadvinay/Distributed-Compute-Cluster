#ifndef SCHED_CRON_H
#define SCHED_CRON_H

#include <stdint.h>
#include <stddef.h>
#include "../common/protocol.h"

void sched_cron_init(void);

/* Registers a new template; returns template_id or -1 if full */
int32_t sched_cron_add(const char *owner, const MsgSubmitJob *spec);

/* Stops future spawns (queued/running copies are untouched) */
int sched_cron_cancel(int32_t template_id);

/* Populates buffer with the list of active templates */
void sched_cron_list(char *out_buf, size_t out_sz);

/* Evaluates timers and injects jobs into the queue if due */
void sched_cron_tick(void);

#endif /* SCHED_CRON_H */