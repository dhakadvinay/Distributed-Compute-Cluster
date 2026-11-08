#ifndef WORKER_CACHE_H
#define WORKER_CACHE_H

#include <stdint.h>
#include <stdbool.h>

void worker_cache_init(void);

/* Checks if adding 'size' bytes exceeds limit. Evicts LRU if needed. */
int worker_cache_enforce_limit(int sockfd, uint32_t incoming_size, const char *protected_hash);

/* Reads size bytes from sockfd into cache */
int worker_cache_receive_file(int sockfd, const char *filename, const char *hash, uint32_t size);

/* Copies to job dir and updates LRU timestamp */
int worker_cache_copy_to_job(const char *filename, const char *hash, const char *job_dir);

/* Reports existing hashes on startup */
void worker_cache_report_existing(int sockfd);

#endif /* WORKER_CACHE_H */