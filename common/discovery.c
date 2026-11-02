#include "discovery.h"
#include "logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <net/if.h>
#include <ifaddrs.h>

static double monotonic_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int discovery_bind_socket(uint16_t discoveryPort) {
    int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0) {
        perror("socket(UDP discovery)");
        return -1;
    }

    int opt = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt(SO_REUSEADDR)");
        close(sockfd);
        return -1;
    }

#ifdef SO_REUSEPORT
    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt)) < 0) {
        perror("setsockopt(SO_REUSEPORT)");
        close(sockfd);
        return -1;
    }
#endif

    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    bind_addr.sin_port = htons(discoveryPort);

    if (bind(sockfd, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) < 0) {
        perror("bind(UDP discovery)");
        close(sockfd);
        return -1;
    }

    return sockfd;
}

int discovery_handle_packet(int sockfd, uint16_t schedulerTcpPort) {
    char buf[128];
    struct sockaddr_in peer_addr;
    socklen_t peer_len = sizeof(peer_addr);

    ssize_t n = recvfrom(sockfd, buf, sizeof(buf) - 1, 0,
                         (struct sockaddr *)&peer_addr, &peer_len);
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }
    buf[n] = '\0';

    if (strncmp(buf, DISCOVERY_REQ_MAGIC, strlen(DISCOVERY_REQ_MAGIC)) == 0) {
        char reply[64];
        int len = snprintf(reply, sizeof(reply), "%s%u",
                           DISCOVERY_RESP_PREFIX, (unsigned)schedulerTcpPort);

        sendto(sockfd, reply, (size_t)len, 0,
               (struct sockaddr *)&peer_addr, peer_len);
    }
    return 0;
}

void *discovery_responder_thread(void *arg) {
    DiscoveryResponderArgs *cfg = (DiscoveryResponderArgs *)arg;

    int sockfd = discovery_bind_socket(cfg->discoveryPort);
    if (sockfd < 0) {
        log_line("Failed to bind UDP discovery responder on port %u", cfg->discoveryPort);
        return NULL;
    }

    log_line("Discovery responder listening on UDP port %u.", cfg->discoveryPort);

    while (cfg->running == NULL || *(cfg->running)) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(sockfd, &rfds);

        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int rc = select(sockfd + 1, &rfds, NULL, NULL, &tv);
        if (rc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (rc > 0 && FD_ISSET(sockfd, &rfds)) {
            discovery_handle_packet(sockfd, cfg->schedulerTcpPort);
        }
    }

    close(sockfd);
    return NULL;
}

static int send_broadcast_probes(int sockfd, uint16_t discoveryPort) {
    const char *req = DISCOVERY_REQ_MAGIC;
    size_t req_len = strlen(req);
    int sent_count = 0;

    struct sockaddr_in bcast;
    memset(&bcast, 0, sizeof(bcast));
    bcast.sin_family = AF_INET;
    bcast.sin_port = htons(discoveryPort);
    bcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);

    if (sendto(sockfd, req, req_len, 0,
               (struct sockaddr *)&bcast, sizeof(bcast)) >= 0) {
        sent_count++;
    }

    struct ifaddrs *ifap = NULL;
    if (getifaddrs(&ifap) == 0) {
        for (struct ifaddrs *ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            if (!(ifa->ifa_flags & IFF_UP)) continue;

            struct sockaddr_in dst;
            memset(&dst, 0, sizeof(dst));
            dst.sin_family = AF_INET;
            dst.sin_port = htons(discoveryPort);

            if ((ifa->ifa_flags & IFF_BROADCAST) && ifa->ifa_broadaddr) {
                dst.sin_addr = ((struct sockaddr_in *)ifa->ifa_broadaddr)->sin_addr;
            } else if (ifa->ifa_flags & IFF_LOOPBACK) {
                dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            } else if (ifa->ifa_netmask) {
                uint32_t ip = ((struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr;
                uint32_t mask = ((struct sockaddr_in *)ifa->ifa_netmask)->sin_addr.s_addr;
                dst.sin_addr.s_addr = ip | ~mask;
            } else {
                continue;
            }

            if (dst.sin_addr.s_addr == htonl(INADDR_BROADCAST)) continue;

            if (sendto(sockfd, req, req_len, 0,
                       (struct sockaddr *)&dst, sizeof(dst)) >= 0) {
                sent_count++;
            }
        }
        freeifaddrs(ifap);
    }

    return sent_count > 0 ? 0 : -1;
}

static int run_udp_discovery(uint16_t discoveryPort,
                             char *outIp,
                             size_t outIpLen,
                             uint16_t *outPort) {
    int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0) return -1;

    int bcast_enable = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_BROADCAST,
                   &bcast_enable, sizeof(bcast_enable)) < 0) {
        close(sockfd);
        return -1;
    }

    size_t prefix_len = strlen(DISCOVERY_RESP_PREFIX);

    for (int attempt = 1; attempt <= DISCOVERY_MAX_RETRIES; attempt++) {
        send_broadcast_probes(sockfd, discoveryPort);
        double deadline = monotonic_sec() + DISCOVERY_TIMEOUT_SEC;

        while (1) {
            double remaining = deadline - monotonic_sec();
            if (remaining <= 0.0) break;

            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(sockfd, &rfds);

            struct timeval tv;
            tv.tv_sec = (time_t)remaining;
            tv.tv_usec = (suseconds_t)((remaining - (double)tv.tv_sec) * 1e6);

            int rc = select(sockfd + 1, &rfds, NULL, NULL, &tv);
            if (rc < 0) {
                if (errno == EINTR) continue;
                close(sockfd);
                return -1;
            }
            if (rc == 0) break;

            char buf[128];
            struct sockaddr_in responder_addr;
            socklen_t addr_len = sizeof(responder_addr);

            ssize_t n = recvfrom(sockfd, buf, sizeof(buf) - 1, 0,
                                 (struct sockaddr *)&responder_addr, &addr_len);
            if (n <= 0) continue;
            buf[n] = '\0';

            if (strncmp(buf, DISCOVERY_RESP_PREFIX, prefix_len) == 0) {
                char *endptr = NULL;
                unsigned long tcp_port = strtoul(buf + prefix_len, &endptr, 10);
                if (endptr == buf + prefix_len || tcp_port == 0 || tcp_port > 65535) {
                    continue;
                }
                if (inet_ntop(AF_INET, &responder_addr.sin_addr,
                              outIp, (socklen_t)outIpLen) == NULL) {
                    continue;
                }
                *outPort = (uint16_t)tcp_port;
                close(sockfd);
                return 0;
            }
        }
    }

    close(sockfd);
    return -1;
}

int discover_or_fallback(uint16_t discoveryPort,
                         const char *fallbackIp,
                         uint16_t fallbackPort,
                         char *outIp,
                         size_t outIpLen,
                         uint16_t *outPort) {
    log_line("Looking for scheduler via UDP discovery (port %u)...",
             (unsigned)discoveryPort);

    if (run_udp_discovery(discoveryPort, outIp, outIpLen, outPort) == 0) {
        log_line("Scheduler found at %s:%u.", outIp, (unsigned)*outPort);
        return 0;
    }

    if (fallbackIp != NULL && fallbackIp[0] != '\0' && fallbackPort > 0) {
        snprintf(outIp, outIpLen, "%s", fallbackIp);
        *outPort = fallbackPort;
        log_line("No discovery reply, using fallback %s:%u.",
                 outIp, (unsigned)*outPort);
        return 0;
    }

    log_line("Error: UDP discovery failed after %d attempts and no fallback IP:port provided.",
             DISCOVERY_MAX_RETRIES);
    return -1;
}