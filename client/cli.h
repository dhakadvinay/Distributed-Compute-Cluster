#ifndef CLIENT_CLI_H
#define CLIENT_CLI_H

#include <stdint.h>
#include <stdbool.h>
#include <netinet/in.h>
#include "../common/net.h"

typedef struct {
    bool hasFallback;
    char fallbackIp[INET_ADDRSTRLEN];
    uint16_t fallbackPort;
    uint16_t discoveryPort;
    bool hasUsername;
    char username[MAX_USERNAME_LEN + 1];
} ClientConfig;

bool is_valid_username(const char *name);
int parseClientArgs(int argc, char **argv, ClientConfig *cfg);
int prompt_for_username(char *out_buf, size_t out_size);

#endif /* CLIENT_CLI_H */