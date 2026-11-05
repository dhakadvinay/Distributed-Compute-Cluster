#ifndef WORKER_CLI_H
#define WORKER_CLI_H

#include <stdint.h>
#include <stdbool.h>
#include <netinet/in.h>

typedef struct {
    bool hasFallback;
    char fallbackIp[INET_ADDRSTRLEN];
    uint16_t fallbackPort;
    uint16_t discoveryPort;
    int32_t cores;
    int32_t ram_mb;
    int32_t gpu;
} WorkerConfig;

int parseWorkerArgs(int argc, char **argv, WorkerConfig *cfg);

#endif /* WORKER_CLI_H */