#ifndef COMMON_HASH_H
#define COMMON_HASH_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define MAX_HASH_LEN 65

/* Returns 0 if filepath is a regular readable file; sets out_size and out_hash.
 * Returns -1 if it's a bare PATH command (like 'ls') or unreadable. */
int get_file_info(const char *filepath, uint32_t *out_size, char *out_hash, size_t hash_sz);

#endif /* COMMON_HASH_H */