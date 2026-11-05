#ifndef NET_H
#define NET_H

#include <stddef.h>
#include <stdint.h>
#include "protocol.h"

int tcp_bind_listener(uint16_t port, int backlog);
int tcp_connect_to(const char *ip, uint16_t port);
int send_all(int fd, const void *buf, size_t len);
int recv_all(int fd, void *buf, size_t len);
int discard_payload(int fd, uint32_t len);

int send_packet(int fd, uint16_t type, const void *payload, uint32_t len);
int recv_header(int fd, uint16_t *out_type, uint32_t *out_len);

#endif /* NET_H */