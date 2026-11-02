#include <stdlib.h>
#include "cli.h"
#include "../common/logger.h"

int main(int argc, char **argv) {
    SchedulerConfig config;
    if (parseSchedulerArgs(argc, argv, &config) != 0) {
        return EXIT_FAILURE;
    }

    setLogTag("SCHEDULER");

    const char *algoName = (config.algorithm == ALGO_FIFO) ? "FIFO" : "PRIORITY";
    log_line("Started on port %u. Algorithm: %s", config.tcpPort, algoName);
    log_line("Discovery responder listening on UDP port %u.", config.discoveryPort);
    log_line("Listening for incoming connections...");

    return EXIT_SUCCESS;
}