#ifndef SCHED_CLI_H
#define SCHED_CLI_H

#include <stdint.h>
#include "../common/states.h"

typedef struct {
    uint16_t  tcpPort;
    uint16_t  discoveryPort;
    SchedAlgo algorithm;
} SchedulerConfig;

int parseSchedulerArgs(int argc, char **argv, SchedulerConfig *config);

#endif