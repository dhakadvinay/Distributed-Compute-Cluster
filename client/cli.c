#include "cli.h"
#include "../common/discovery.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <arpa/inet.h>

bool is_valid_username(const char *name) {
    if (name == NULL) return false;

    size_t len = strlen(name);
    if (len < 1 || len > MAX_USERNAME_LEN) {
        return false;
    }

    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.')) {
            return false;
        }
    }
    return true;
}

static bool parse_port(const char *s, uint16_t *out) {
    if (!s || *s == '\0') return false;
    char *end = NULL;
    unsigned long val = strtoul(s, &end, 10);
    if (*end != '\0' || val == 0 || val > 65535) return false;
    *out = (uint16_t)val;
    return true;
}

static void print_usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [<scheduler_ip> <scheduler_port>] [-user <username>] [-discovery-port <port>]\n",
            prog);
}

int parseClientArgs(int argc, char **argv, ClientConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->discoveryPort = DISCOVERY_DEFAULT_PORT;

    int pos_count = 0;
    const char *pos_args[2] = { NULL, NULL };

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-user") == 0) {
            if (i + 1 >= argc) {
                print_usage(argv[0]);
                return -1;
            }
            const char *u = argv[++i];
            if (!is_valid_username(u)) {
                fprintf(stderr,
                        "Invalid username '%s': must be 1-31 chars (letters, digits, _, -, .)\n",
                        u);
                return -1;
            }
            snprintf(cfg->username, sizeof(cfg->username), "%s", u);
            cfg->hasUsername = true;
        } else if (strcmp(argv[i], "-discovery-port") == 0) {
            if (i + 1 >= argc || !parse_port(argv[++i], &cfg->discoveryPort)) {
                print_usage(argv[0]);
                return -1;
            }
        } else if (argv[i][0] == '-') {
            print_usage(argv[0]);
            return -1;
        } else {
            if (pos_count >= 2) {
                print_usage(argv[0]);
                return -1;
            }
            pos_args[pos_count++] = argv[i];
        }
    }

    if (pos_count == 1) {
        /* Must provide both <scheduler_ip> and <scheduler_port> or neither */
        print_usage(argv[0]);
        return -1;
    }

    if (pos_count == 2) {
        struct in_addr tmp;
        if (inet_pton(AF_INET, pos_args[0], &tmp) != 1 ||
            !parse_port(pos_args[1], &cfg->fallbackPort)) {
            fprintf(stderr, "Invalid fallback scheduler IP or port.\n");
            return -1;
        }
        snprintf(cfg->fallbackIp, sizeof(cfg->fallbackIp), "%s", pos_args[0]);
        cfg->hasFallback = true;
    }

    return 0;
}

int prompt_for_username(char *out_buf, size_t out_size) {
    char line[256];

    while (1) {
        printf("Username: ");
        fflush(stdout);

        if (fgets(line, sizeof(line), stdin) == NULL) {
            return -1; /* EOF on stdin */
        }

        /* Strip trailing \r\n */
        line[strcspn(line, "\r\n")] = '\0';

        if (is_valid_username(line)) {
            snprintf(out_buf, out_size, "%s", line);
            return 0;
        }

        printf("Invalid username. Use 1-31 characters from letters, digits, _, -, and .\n");
    }
}