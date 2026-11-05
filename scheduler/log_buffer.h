#ifndef SCHED_LOG_BUFFER_H
#define SCHED_LOG_BUFFER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define JOB_RING_CAP        (64 * 1024) /* 64 KB circular ring buffer per job */
#define MAX_LOG_SUBSCRIBERS 16          /* Max concurrent 'logs -f' clients per job */

typedef struct {
    char data[JOB_RING_CAP];
    size_t head;            /* Index of the oldest valid byte */
    size_t len;             /* Number of stored bytes (0 .. JOB_RING_CAP) */
    int subscriber_fds[MAX_LOG_SUBSCRIBERS];
    int subscriber_count;
} JobLogRing;

/* Lifecycle & Buffer Operations */
void log_ring_init(JobLogRing *ring);
void log_ring_append(JobLogRing *ring, const char *src, size_t n);
size_t log_ring_read_all(const JobLogRing *ring, char *out_buf, size_t max_out);

/* Follower Management */
bool log_ring_add_subscriber(JobLogRing *ring, int fd);
void log_ring_remove_subscriber(JobLogRing *ring, int fd);
void log_ring_broadcast(JobLogRing *ring, const void *payload, uint32_t len);
void log_ring_notify_end(JobLogRing *ring, const char *footer);

#endif /* SCHED_LOG_BUFFER_H */