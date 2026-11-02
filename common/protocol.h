#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include "states.h"

#define DEFAULT_DISCOVERY_PORT 9999
#define QUEUE_CAPACITY         1024
#define MAX_RETRIES            3
#define LOG_BUFFER_BYTES       (64 * 1024)
#define DEFAULT_CACHE_MB       512

#define USERNAME_MAX           32
#define PATH_MAX_LEN           256
#define DEPS_MAX_LEN           128
#define HASH_HEX_LEN           65
#define DISCOVERY_MAGIC        0x4F534E31

typedef enum {
    MSG_DISCOVER_REQ = 1,
    MSG_DISCOVER_RESP,

    MSG_LOGIN,
    MSG_LOGIN_ACK,
    MSG_SUBMIT,
    MSG_SUBMIT_RESP,
    MSG_NODES_REQ,
    MSG_NODES_RESP,
    MSG_STATUS_REQ,
    MSG_STATUS_RESP,
    MSG_LOGS_REQ,
    MSG_LOGS_DATA,
    MSG_LOGS_STOP,
    MSG_CANCEL_REQ,
    MSG_MIGRATE_REQ,
    MSG_CRONS_REQ,
    MSG_CRONS_RESP,
    MSG_CANCEL_CRON_REQ,
    MSG_ASYNC_EVENT,

    MSG_WORKER_REG,
    MSG_WORKER_REG_ACK,
    MSG_HEARTBEAT,
    MSG_DRAIN,
    MSG_CACHE_SYNC,
    MSG_CACHE_MISS,
    MSG_ASSIGN_JOB,
    MSG_BINARY_DATA,
    MSG_CHECKPOINT_IN,
    MSG_KILL_JOB,
    MSG_JOB_OUTPUT,
    MSG_CHECKPOINT_OUT,
    MSG_JOB_DONE
} MsgType;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t length;
} MsgHeader;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t type;
    uint16_t tcpPort;
} DiscoveryPacket;

typedef struct __attribute__((packed)) {
    char    binaryPath[PATH_MAX_LEN];
    int32_t cores;
    int32_t ramMb;
    int32_t timeSec;
    int32_t priority;
    int32_t gpus;
    int32_t groupId;
    int32_t everySec;
    uint8_t preemptible;
    char    depsList[DEPS_MAX_LEN];
} SubmitRequest;

#endif