#include "drain.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>

static volatile sig_atomic_t g_draining = 0;

static void drain_sigint_handler(int sig) {
    (void)sig;
    g_draining = 1;
}

void worker_drain_init(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = drain_sigint_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* Interrupt poll() immediately */
    sigaction(SIGINT, &sa, NULL);
}

bool worker_drain_requested(void) {
    return (g_draining != 0);
}

bool worker_drain_check_stdin(void) {
    char line[256];
    if (fgets(line, sizeof(line), stdin) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strcmp(line, "drain") == 0) {
            g_draining = 1;
            return true;
        }
    }
    return false;
}