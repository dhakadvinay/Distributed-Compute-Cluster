#ifndef CLIENT_COMMANDS_H
#define CLIENT_COMMANDS_H

#include <stdbool.h>
#include "../common/net.h"

typedef enum {
    PARSE_OK_SENT = 0,       /* Command sent to scheduler; await MSG_CMD_RESPONSE */
    PARSE_OK_FOLLOW_LOGS,    /* Sent logs -f; enter live streaming mode */
    PARSE_EMPTY_OR_LOCAL,    /* Blank line, 'help', or parse error handled locally */
    PARSE_QUIT,              /* 'exit' or 'quit' */
    PARSE_SEND_ERR           /* Socket write failed -> reconnect */
} CmdAction;

CmdAction parse_and_send_command(int sockfd, char *line, int *out_follow_job_id);

#endif /* CLIENT_COMMANDS_H */





































