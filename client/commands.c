#include "commands.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static bool parse_pos_int(const char *s, int32_t *out) {
    if (!s || *s == '\0') return false;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (*end != '\0' || v <= 0 || v > 2147483647L) return false;
    *out = (int32_t)v;
    return true;
}

static bool parse_nonneg_int(const char *s, int32_t *out) {
    if (!s || *s == '\0') return false;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (*end != '\0' || v < 0 || v > 2147483647L) return false;
    *out = (int32_t)v;
    return true;
}

static int tokenize_line(char *line, char **tokens, int max_tokens) {
    int count = 0;
    char *p = line;

    while (*p != '\0' && count < max_tokens) {
        while (*p != '\0' && isspace((unsigned char)*p)) p++;
        if (*p == '\0') break;

        if (*p == '"' || *p == '\'') {
            char quote = *p++;
            tokens[count++] = p;
            while (*p != '\0' && *p != quote) p++;
            if (*p == quote) *p++ = '\0';
        } else {
            tokens[count++] = p;
            while (*p != '\0' && !isspace((unsigned char)*p)) p++;
            if (*p != '\0') *p++ = '\0';
        }
    }
    return count;
}

static CmdAction handle_submit(int sockfd, int argc, char **argv) {
    if (argc < 2 || argv[1][0] == '-') {
        printf("Usage: submit <binary> -cores <n> -ram <MB> -time <sec> -prio <1-3> "
               "[-gpu <n>] [-depends-on <ids>] [-group <id>] [-preemptible] [-every <sec>]\n");
        return PARSE_EMPTY_OR_LOCAL;
    }

    MsgSubmitJob req;
    memset(&req, 0, sizeof(req));
    snprintf(req.binary, sizeof(req.binary), "%s", argv[1]);

    bool has_cores = false, has_ram = false, has_time = false, has_prio = false;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-cores") == 0 && i + 1 < argc) {
            if (!parse_pos_int(argv[++i], &req.cores)) {
                printf("[Client] Error: -cores requires a positive integer.\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
            has_cores = true;
        } else if (strcmp(argv[i], "-ram") == 0 && i + 1 < argc) {
            if (!parse_pos_int(argv[++i], &req.ram_mb)) {
                printf("[Client] Error: -ram requires a positive integer (MB).\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
            has_ram = true;
        } else if (strcmp(argv[i], "-time") == 0 && i + 1 < argc) {
            if (!parse_pos_int(argv[++i], &req.time_sec)) {
                printf("[Client] Error: -time requires a positive integer (seconds).\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
            has_time = true;
        } else if (strcmp(argv[i], "-prio") == 0 && i + 1 < argc) {
            if (!parse_pos_int(argv[++i], &req.prio) || req.prio < 1 || req.prio > 3) {
                printf("[Client] Error: -prio must be 1 (highest), 2, or 3 (lowest).\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
            has_prio = true;
        } else if (strcmp(argv[i], "-gpu") == 0 && i + 1 < argc) {
            if (!parse_nonneg_int(argv[++i], &req.gpu)) {
                printf("[Client] Error: -gpu requires a non-negative integer.\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
        } else if (strcmp(argv[i], "-depends-on") == 0 && i + 1 < argc) {
            snprintf(req.depends_on, sizeof(req.depends_on), "%s", argv[++i]);
        } else if (strcmp(argv[i], "-group") == 0 && i + 1 < argc) {
            if (!parse_pos_int(argv[++i], &req.group_id)) {
                printf("[Client] Error: -group requires a positive integer ID.\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
        } else if (strcmp(argv[i], "-preemptible") == 0) {
            req.preemptible = 1;
        } else if (strcmp(argv[i], "-every") == 0 && i + 1 < argc) {
            if (!parse_pos_int(argv[++i], &req.every_sec)) {
                printf("[Client] Error: -every requires a positive interval in seconds.\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
        } else {
            printf("[Client] Unknown or incomplete submit flag: '%s'\n", argv[i]);
            return PARSE_EMPTY_OR_LOCAL;
        }
    }

    if (!has_cores || !has_ram || !has_time || !has_prio) {
        printf("[Client] Error: Missing required flags. Must specify -cores, -ram, -time, and -prio.\n");
        return PARSE_EMPTY_OR_LOCAL;
    }

    if (req.every_sec > 0 && req.depends_on[0] != '\0') {
        printf("[Client] Error: Cannot combine -every with -depends-on.\n");
        return PARSE_EMPTY_OR_LOCAL;
    }

    if (send_packet(sockfd, MSG_CMD_SUBMIT, &req, sizeof(req)) < 0) {
        return PARSE_SEND_ERR;
    }
    return PARSE_OK_SENT;
}

CmdAction parse_and_send_command(int sockfd, char *line, int *out_follow_job_id) {
    char *argv[64];
    int argc = tokenize_line(line, argv, 64);
    if (argc == 0) {
        return PARSE_EMPTY_OR_LOCAL;
    }

    const char *cmd = argv[0];

    if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "quit") == 0) {
        return PARSE_QUIT;
    }

    if (strcmp(cmd, "help") == 0) {
        printf("Commands:\n"
               "  nodes\n"
               "  submit <binary> -cores <n> -ram <MB> -time <s> -prio <1-3> "
               "[-gpu <n>] [-depends-on <list>] [-group <id>] [-preemptible] [-every <s>]\n"
               "  status <job_id>\n"
               "  logs <job_id> [-f]\n"
               "  cancel <job_id>\n"
               "  migrate <job_id>\n"
               "  crons\n"
               "  cancel-cron <template_id>\n"
               "  exit\n");
        return PARSE_EMPTY_OR_LOCAL;
    }

    if (strcmp(cmd, "nodes") == 0) {
        if (argc != 1) {
            printf("Usage: nodes\n");
            return PARSE_EMPTY_OR_LOCAL;
        }
        return (send_packet(sockfd, MSG_CMD_NODES, NULL, 0) < 0) ? PARSE_SEND_ERR : PARSE_OK_SENT;
    }

    if (strcmp(cmd, "crons") == 0) {
        if (argc != 1) {
            printf("Usage: crons\n");
            return PARSE_EMPTY_OR_LOCAL;
        }
        return (send_packet(sockfd, MSG_CMD_CRONS, NULL, 0) < 0) ? PARSE_SEND_ERR : PARSE_OK_SENT;
    }

    if (strcmp(cmd, "submit") == 0) {
        return handle_submit(sockfd, argc, argv);
    }

    if (strcmp(cmd, "status") == 0 || strcmp(cmd, "cancel") == 0 ||
        strcmp(cmd, "migrate") == 0 || strcmp(cmd, "cancel-cron") == 0) {
        if (argc != 2) {
            printf("Usage: %s <id>\n", cmd);
            return PARSE_EMPTY_OR_LOCAL;
        }
        MsgJobIdReq req = {0};
        if (!parse_pos_int(argv[1], &req.id)) {
            printf("[Client] Error: ID must be a positive integer.\n");
            return PARSE_EMPTY_OR_LOCAL;
        }
        uint16_t opcode = MSG_CMD_STATUS;
        if (strcmp(cmd, "cancel") == 0) opcode = MSG_CMD_CANCEL;
        else if (strcmp(cmd, "migrate") == 0) opcode = MSG_CMD_MIGRATE;
        else if (strcmp(cmd, "cancel-cron") == 0) opcode = MSG_CMD_CANCEL_CRON;

        return (send_packet(sockfd, opcode, &req, sizeof(req)) < 0) ? PARSE_SEND_ERR : PARSE_OK_SENT;
    }

    if (strcmp(cmd, "logs") == 0) {
        if (argc < 2 || argc > 3) {
            printf("Usage: logs <job_id> [-f]\n");
            return PARSE_EMPTY_OR_LOCAL;
        }
        MsgJobIdReq req = {0};
        int id_idx = 1;
        if (argc == 3) {
            if (strcmp(argv[2], "-f") == 0) {
                req.follow = 1;
            } else if (strcmp(argv[1], "-f") == 0) {
                req.follow = 1;
                id_idx = 2;
            } else {
                printf("Usage: logs <job_id> [-f]\n");
                return PARSE_EMPTY_OR_LOCAL;
            }
        }
        if (!parse_pos_int(argv[id_idx], &req.id)) {
            printf("[Client] Error: job_id must be a positive integer.\n");
            return PARSE_EMPTY_OR_LOCAL;
        }
        if (send_packet(sockfd, MSG_CMD_LOGS, &req, sizeof(req)) < 0) {
            return PARSE_SEND_ERR;
        }
        if (req.follow) {
            if (out_follow_job_id) *out_follow_job_id = req.id;
            return PARSE_OK_FOLLOW_LOGS;
        }
        return PARSE_OK_SENT;
    }

    printf("[Client] Unknown command '%s'. Type 'help' for available commands.\n", cmd);
    return PARSE_EMPTY_OR_LOCAL;
}






























