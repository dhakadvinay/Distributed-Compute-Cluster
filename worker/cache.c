#include "cache.h"
#include "../common/net.h"
#include "../common/logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <dirent.h>
#include <utime.h>
#include <time.h>

static char g_cache_dir[256];
static size_t g_cache_limit_bytes = 512 * 1024 * 1024; /* 512 MB default */

void worker_cache_init(void) {
    const char *dir_env = getenv("OSN_CACHE_DIR");
    snprintf(g_cache_dir, sizeof(g_cache_dir), "%s", dir_env ? dir_env : "cache");
    mkdir(g_cache_dir, 0755);

    const char *size_env = getenv("OSN_CACHE_SIZE_MB");
    if (size_env) {
        long mb = strtol(size_env, NULL, 10);
        if (mb > 0) g_cache_limit_bytes = (size_t)mb * 1024 * 1024;
    }
}

static const char *get_basename(const char *path) {
    const char *base = strrchr(path, '/');
    return base ? base + 1 : path;
}

typedef struct {
    char filepath[512];
    char hash[MAX_HASH_LEN];
    time_t last_used;
    size_t size;
} CacheEntry;

static int compare_lru(const void *a, const void *b) {
    time_t ta = ((const CacheEntry *)a)->last_used;
    time_t tb = ((const CacheEntry *)b)->last_used;
    return (ta < tb) ? -1 : (ta > tb ? 1 : 0);
}

int worker_cache_enforce_limit(int sockfd, uint32_t incoming_size, const char *protected_hash) {
    DIR *d = opendir(g_cache_dir);
    if (!d) return 0;

    CacheEntry entries[128];
    int count = 0;
    size_t total_size = 0;

    struct dirent *dir;
    while ((dir = readdir(d)) != NULL && count < 128) {
        if (dir->d_name[0] == '.') continue;
        
        char *hash_ptr = strrchr(dir->d_name, '_');
        if (!hash_ptr) continue;
        
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", g_cache_dir, dir->d_name);
        
        struct stat st;
        if (stat(path, &st) == 0) {
            snprintf(entries[count].filepath, sizeof(entries[count].filepath), "%s", path);
            snprintf(entries[count].hash, sizeof(entries[count].hash), "%s", hash_ptr + 1);
            entries[count].last_used = st.st_mtime;
            entries[count].size = st.st_size;
            total_size += st.st_size;
            count++;
        }
    }
    closedir(d);

    if (total_size + incoming_size <= g_cache_limit_bytes) return 0;

    qsort(entries, count, sizeof(CacheEntry), compare_lru);

    for (int i = 0; i < count; i++) {
        if (total_size + incoming_size <= g_cache_limit_bytes) break;
        if (protected_hash && strcmp(entries[i].hash, protected_hash) == 0) continue;

        /* Evict */
        if (unlink(entries[i].filepath) == 0) {
            total_size -= entries[i].size;
            log_line("Evicted %s from cache to free space.", entries[i].hash);
            
            MsgWorkerCacheState msg = {0};
            snprintf(msg.hash, sizeof(msg.hash), "%s", entries[i].hash);
            send_packet(sockfd, MSG_WORKER_CACHE_EVICT, &msg, sizeof(msg));
        }
    }
    return 0;
}

int worker_cache_receive_file(int sockfd, const char *filename, const char *hash, uint32_t size) {
    worker_cache_enforce_limit(sockfd, size, hash);

    char target[512];
    snprintf(target, sizeof(target), "%s/%s_%s", g_cache_dir, get_basename(filename), hash);

    int fd = open(target, O_CREAT | O_WRONLY | O_TRUNC, 0755);
    if (fd < 0) return -1;

    char buf[4096];
    uint32_t left = size;
    while (left > 0) {
        uint32_t chunk = (left < sizeof(buf)) ? left : (uint32_t)sizeof(buf);
        if (recv_all(sockfd, buf, chunk) < 0) {
            close(fd);
            unlink(target);
            return -1;
        }
        if (write(fd, buf, chunk) != (ssize_t)chunk) {
            close(fd);
            unlink(target);
            return -1;
        }
        left -= chunk;
    }
    close(fd);
    return 0;
}

int worker_cache_copy_to_job(const char *filename, const char *hash, const char *job_dir) {
    char src[512], dst[512];
    snprintf(src, sizeof(src), "%s/%s_%s", g_cache_dir, get_basename(filename), hash);
    snprintf(dst, sizeof(dst), "%s/%s", job_dir, get_basename(filename));

    int fd_in = open(src, O_RDONLY);
    if (fd_in < 0) return -1; /* Cache disappeared */

    /* Update LRU timestamp */
    utime(src, NULL);

    int fd_out = open(dst, O_CREAT | O_WRONLY | O_TRUNC, 0755);
    if (fd_out < 0) { close(fd_in); return -1; }

    char buf[4096];
    ssize_t n;
    while ((n = read(fd_in, buf, sizeof(buf))) > 0) {
        if (write(fd_out, buf, n) != n) break;
    }
    close(fd_in);
    close(fd_out);
    return 0;
}

void worker_cache_report_existing(int sockfd) {
    DIR *d = opendir(g_cache_dir);
    if (!d) return;

    struct dirent *dir;
    while ((dir = readdir(d)) != NULL) {
        if (dir->d_name[0] == '.') continue;
        char *hash_ptr = strrchr(dir->d_name, '_');
        if (hash_ptr && strlen(hash_ptr + 1) >= 40) {
            MsgWorkerCacheState msg = {0};
            snprintf(msg.hash, sizeof(msg.hash), "%s", hash_ptr + 1);
            send_packet(sockfd, MSG_WORKER_CACHE_STATE, &msg, sizeof(msg));
        }
    }
    closedir(d);
}