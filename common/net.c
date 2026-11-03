#include "net.h"

#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <arpa/inet.h>
#include <sys/socket.h>

int tcp_connect_to(const char *ip, uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }

    return fd;
}

int send_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;

    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

int recv_all(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;

    while (got < len) {
        ssize_t n = recv(fd, p + got, len - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1; /* Peer closed connection */
        got += (size_t)n;
    }
    return 0;
}

int send_packet(int fd, uint16_t type, const void *payload, uint32_t len) {
    WireHeader hdr;
    hdr.magic = htons(OSN_WIRE_MAGIC);
    hdr.type = htons(type);
    hdr.payload_len = htonl(len);

    if (send_all(fd, &hdr, sizeof(hdr)) < 0) {
        return -1;
    }
    if (len > 0 && payload != NULL) {
        if (send_all(fd, payload, len) < 0) {
            return -1;
        }
    }
    return 0;
}

int recv_header(int fd, uint16_t *out_type, uint32_t *out_len) {
    WireHeader hdr;
    if (recv_all(fd, &hdr, sizeof(hdr)) < 0) {
        return -1;
    }
    if (ntohs(hdr.magic) != OSN_WIRE_MAGIC) {
        return -1;
    }
    *out_type = ntohs(hdr.type);
    *out_len = ntohl(hdr.payload_len);
    return 0;
}