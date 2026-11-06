#ifndef WORKER_DRAIN_H
#define WORKER_DRAIN_H

#include <stdbool.h>

void worker_drain_init(void);
bool worker_drain_requested(void);
bool worker_drain_check_stdin(void);

#endif /* WORKER_DRAIN_H */