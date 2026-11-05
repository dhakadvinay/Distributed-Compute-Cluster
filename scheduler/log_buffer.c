#include "log_buffer.h"
#include "../common/net.h"

#include <string.h>
#include <stdio.h>

void log_ring_init(JobLogRing *ring) {
    ring->head = 0;
    ring->len = 0;
    ring->subscriber_count = 0;
    for (int i = 0; i < MAX_LOG_SUBSCRIBERS; i++) {
        ring->subscriber_fds[i] = -1;
    }
}

void log_ring_append(JobLogRing *ring, const char *src, size_t n) {
    if (n == 0 || src == NULL) return;

    /* If chunk is larger than 64 KB, only keep the tail */
    if (n >= JOB_RING_CAP) {
        memcpy(ring->data, src + (n - JOB_RING_CAP), JOB_RING_CAP);
        ring->head = 0;
        ring->len = JOB_RING_CAP;
        return;
    }

    size_t write_pos = (ring->head + ring->len) % JOB_RING_CAP;
    size_t first_chunk = JOB_RING_CAP - write_pos;
    if (first_chunk > n) {
        first_chunk = n;
    }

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
    if (to_copy == 0 || out_buf == NULL) return 0;

    size_t first_chunk = JOB_RING_CAP - ring->head;
    if (first_chunk > to_copy) {
        first_chunk = to_copy;
    }

    memcpy(out_buf, ring->data + ring->head, first_chunk);
    if (to_copy > first_chunk) {
        memcpy(out_buf + first_chunk, ring->data, to_copy - first_chunk);
    }
    return to_copy;
}

bool log_ring_add_subscriber(JobLogRing *ring, int fd) {
    /* Avoid duplicate subscription */
    for (int i = 0; i < ring->subscriber_count; i++) {
        if (ring->subscriber_fds[i] == fd) {
            return true;
        }
    }
    if (ring->subscriber_count >= MAX_LOG_SUBSCRIBERS) {
        return false;
    }
    ring->subscriber_fds[ring->subscriber_count++] = fd;
    return true;
}

void log_ring_remove_subscriber(JobLogRing *ring, int fd) {
    for (int i = 0; i < ring->subscriber_count; i++) {
        if (ring->subscriber_fds[i] == fd) {
            ring->subscriber_fds[i] = ring->subscriber_fds[ring->subscriber_count - 1];
            ring->subscriber_fds[ring->subscriber_count - 1] = -1;
            ring->subscriber_count--;
            break;
        }
    }
}

void log_ring_broadcast(JobLogRing *ring, const void *payload, uint32_t len) {
    if (ring->subscriber_count == 0 || len == 0) return;

    for (int i = 0; i < ring->subscriber_count; i++) {
        int fd = ring->subscriber_fds[i];
        if (fd >= 0) {
            /* If sending fails, client dropped; remove from subscriber list */
            if (send_packet(fd, MSG_LOG_STREAM_DATA, payload, len) < 0) {
                ring->subscriber_fds[i] = ring->subscriber_fds[ring->subscriber_count - 1];
                ring->subscriber_fds[ring->subscriber_count - 1] = -1;
                ring->subscriber_count--;
                i--;
            }
        }
    }
}

void log_ring_notify_end(JobLogRing *ring, const char *footer) {
    if (ring->subscriber_count == 0) return;

    uint32_t len = footer ? (uint32_t)strlen(footer) : 0;
    for (int i = 0; i < ring->subscriber_count; i++) {
        int fd = ring->subscriber_fds[i];
        if (fd >= 0) {
            send_packet(fd, MSG_LOG_STREAM_END, footer, len);
        }
    }
    ring->subscriber_count = 0;
}