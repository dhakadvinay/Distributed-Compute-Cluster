#ifndef SCHED_LOG_BUFFER_H
#define SCHED_LOG_BUFFER_H

#include <stddef.h>
#include <stdint.h>

#define JOB_RING_CAP (64 * 1024) /* 64 KB circular buffer per job */

typedef struct {
    char data[JOB_RING_CAP];
    size_t head; /* Index of oldest byte when full, or 0 */
    size_t len;  /* Number of valid bytes stored (0 .. JOB_RING_CAP) */
} JobLogRing;

void log_ring_init(JobLogRing *ring);
void log_ring_append(JobLogRing *ring, const char *src, size_t n);

/* Linearizes the circular buffer into out_buf (must be >= ring->len bytes)
 * and returns the number of bytes copied. */
size_t log_ring_read_all(const JobLogRing *ring, char *out_buf, size_t max_out);

#endif /* SCHED_LOG_BUFFER_H */