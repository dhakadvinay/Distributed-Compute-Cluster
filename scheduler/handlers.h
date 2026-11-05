#ifndef SCHED_HANDLERS_H
#define SCHED_HANDLERS_H

#include <stdint.h>

void sched_handle_packet(int conn_idx, uint16_t type, uint32_t len);

#endif /* SCHED_HANDLERS_H */