#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <stddef.h>
#include <stdint.h>

#define DISCOVERY_DEFAULT_PORT   9999
#define DISCOVERY_TIMEOUT_SEC    2
#define DISCOVERY_MAX_RETRIES    3

#define DISCOVERY_REQ_MAGIC      "OSN_DISC_REQ_V1"
#define DISCOVERY_RESP_PREFIX    "OSN_DISC_ACK_V1:"

typedef struct {
    uint16_t discoveryPort;
    uint16_t schedulerTcpPort;
    volatile int *running;
} DiscoveryResponderArgs;

int discovery_bind_socket(uint16_t discoveryPort);
int discovery_handle_packet(int sockfd, uint16_t schedulerTcpPort);
void *discovery_responder_thread(void *arg);

int discover_or_fallback(uint16_t discoveryPort,
                         const char *fallbackIp,
                         uint16_t fallbackPort,
                         char *outIp,
                         size_t outIpLen,
                         uint16_t *outPort);

#endif /* DISCOVERY_H */