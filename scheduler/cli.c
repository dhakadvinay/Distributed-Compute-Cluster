#include "cli.h"
#include "../common/protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static void showUsage(const char *progName) {
    fprintf(stderr, "Usage: %s <port> <FIFO|PRIORITY> [-discovery-port <port>]\n", progName);
}

static int readPort(const char *text, uint16_t *portOut) {
    char *end = NULL;
    errno = 0;
    long val = strtol(text, &end, 10);

    if (errno != 0 || end == text || *end != '\0' || val < 1 || val > 65535) {
        return -1;
    }
    *portOut = (uint16_t)val;
    return 0;
}

int parseSchedulerArgs(int argc, char **argv, SchedulerConfig *config) {
    if (argc != 3 && argc != 5) {
        showUsage(argv[0]);
        return -1;
    }

    if (readPort(argv[1], &config->tcpPort) != 0) {
        fprintf(stderr, "Invalid port '%s'. Expected 1-65535.\n", argv[1]);
        return -1;
    }

    if (strcmp(argv[2], "FIFO") == 0) {
        config->algorithm = ALGO_FIFO;
    } else if (strcmp(argv[2], "PRIORITY") == 0) {
        config->algorithm = ALGO_PRIORITY;
    } else {
        fprintf(stderr, "Invalid algorithm '%s'. Use FIFO or PRIORITY.\n", argv[2]);
        return -1;
    }

    config->discoveryPort = DEFAULT_DISCOVERY_PORT;

    if (argc == 5) {
        if (strcmp(argv[3], "-discovery-port") != 0) {
            showUsage(argv[0]);
            return -1;
        }
        if (readPort(argv[4], &config->discoveryPort) != 0) {
            fprintf(stderr, "Invalid discovery port '%s'. Expected 1-65535.\n", argv[4]);
            return -1;
        }
    }

    return 0;
}