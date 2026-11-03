#ifndef NET_H
#define NET_H

#include <stddef.h>
#include <stdint.h>

/* Align these with your common/protocol.h if already defined there */
#ifndef OSN_WIRE_MAGIC
#define OSN_WIRE_MAGIC 0x4F53 /* "OS" */
#endif

#ifndef MAX_USERNAME_LEN
#define MAX_USERNAME_LEN 31
#endif

typedef enum {
    MSG_CLIENT_LOGIN = 1,
    MSG_LOGIN_ACK    = 2
    /* Add / merge with your Part 1 protocol.h opcodes */
} WireMsgType;

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint16_t type;
    uint32_t payload_len;
} WireHeader;

typedef struct __attribute__((packed)) {
    char username[MAX_USERNAME_LEN + 1];
} MsgClientLogin;

int tcp_connect_to(const char *ip, uint16_t port);
int send_all(int fd, const void *buf, size_t len);
int recv_all(int fd, void *buf, size_t len);

int send_packet(int fd, uint16_t type, const void *payload, uint32_t len);
int recv_header(int fd, uint16_t *out_type, uint32_t *out_len);

#endif /* NET_H */