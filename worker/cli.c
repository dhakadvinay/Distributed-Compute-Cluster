#include "cli.h"
#include "../common/discovery.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int parseWorkerArgs(int argc, char **argv, WorkerConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->discoveryPort = DISCOVERY_DEFAULT_PORT;
    bool has_cores = false, has_ram = false;
    const char *pos[2] = { NULL, NULL };
    int pos_cnt = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-cores") == 0 && i + 1 < argc) {
            cfg->cores = atoi(argv[++i]);
            has_cores = (cfg->cores > 0);
        } else if (strcmp(argv[i], "-ram") == 0 && i + 1 < argc) {
            cfg->ram_mb = atoi(argv[++i]);
            has_ram = (cfg->ram_mb > 0);
        } else if (strcmp(argv[i], "-gpu") == 0 && i + 1 < argc) {
            cfg->gpu = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-discovery-port") == 0 && i + 1 < argc) {
            cfg->discoveryPort = (uint16_t)atoi(argv[++i]);
        } else if (argv[i][0] != '-' && pos_cnt < 2) {
            pos[pos_cnt++] = argv[i];
        } else {
            fprintf(stderr, "Usage: %s [<ip> <port>] -cores <n> -ram <MB> [-gpu <n>] [-discovery-port <p>]\n", argv[0]);
            return -1;
        }
    }

    if (!has_cores || !has_ram || pos_cnt == 1) {
        fprintf(stderr, "Usage: %s [<ip> <port>] -cores <n> -ram <MB> [-gpu <n>] [-discovery-port <p>]\n", argv[0]);
        return -1;
    }

    if (pos_cnt == 2) {
        snprintf(cfg->fallbackIp, sizeof(cfg->fallbackIp), "%s", pos[0]);
        cfg->fallbackPort = (uint16_t)atoi(pos[1]);
        cfg->hasFallback = true;
    }

    long real_cores = sysconf(_SC_NPROCESSORS_ONLN);
    if (real_cores > 0 && cfg->cores > real_cores) {
        fprintf(stderr, "[WORKER] Warning: Clamping cores from %d to hardware max %ld\n",
                cfg->cores, real_cores);
        cfg->cores = (int32_t)real_cores;
    }

    long pages = sysconf(_SC_PHYS_PAGES);
    long page_sz = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_sz > 0) {
        long real_ram_mb = (long)(((unsigned long long)pages * (unsigned long long)page_sz) / (1024ULL * 1024ULL));
        if (real_ram_mb > 0 && cfg->ram_mb > real_ram_mb) {
            fprintf(stderr, "[WORKER] Warning: Clamping RAM from %dMB to hardware max %ldMB\n",
                    cfg->ram_mb, real_ram_mb);
            cfg->ram_mb = (int32_t)real_ram_mb;
        }
    }

    return 0;
}