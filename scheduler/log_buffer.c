#include "log_buffer.h"
#include <string.h>

void log_ring_init(JobLogRing *ring) {
    ring->head = 0;
    ring->len = 0;
}

void log_ring_append(JobLogRing *ring, const char *src, size_t n) {
    if (n == 0) return;

    if (n >= JOB_RING_CAP) {
        memcpy(ring->data, src + (n - JOB_RING_CAP), JOB_RING_CAP);
        ring->head = 0;
        ring->len = JOB_RING_CAP;
        return;
    }

    size_t write_pos = (ring->head + ring->len) % JOB_RING_CAP;
    size_t first_chunk = JOB_RING_CAP - write_pos;
    if (first_chunk > n) first_chunk = n;

    memcpy(ring->data + write_pos, src, first_chunk);
    if (n > first_chunk) {
        memcpy(ring->data, src + first_chunk, n - first_chunk);
    }

    if (ring->len + n > JOB_RING_CAP) {
        size_t overflow = (ring->len + n) - JOB_RING_CAP;
        ring->head = (ring->head + overflow) % JOB_RING_CAP;
        ring->len = JOB_RING_CAP;
    } else {
        ring->len += n;
    }
}

size_t log_ring_read_all(const JobLogRing *ring, char *out_buf, size_t max_out) {
    size_t to_copy = (ring->len < max_out) ? ring->len : max_out;
    if (to_copy == 0) return 0;

    size_t first_chunk = JOB_RING_CAP - ring->head;
    if (first_chunk > to_copy) first_chunk = to_copy;

    memcpy(out_buf, ring->data + ring->head, first_chunk);
    if (to_copy > first_chunk) {
        memcpy(out_buf + first_chunk, ring->data, to_copy - first_chunk);
    }
    return to_copy;
}