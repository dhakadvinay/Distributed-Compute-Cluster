#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include "states.h"

#define OSN_WIRE_MAGIC 0x4F53 /* "OS" */
#define MAX_USERNAME_LEN 31
#define MAX_BINARY_PATH 256
#define MAX_DEPS_STR 128
#define LOG_CHUNK_MAX 4096
#define MAX_HASH_LEN 65

typedef enum
{
    /* Handshake */
    MSG_CLIENT_LOGIN = 1,
    MSG_LOGIN_ACK = 2,

    /* Client -> Scheduler Commands */
    MSG_CMD_NODES = 10,
    MSG_CMD_SUBMIT = 11,
    MSG_CMD_STATUS = 12,
    MSG_CMD_LOGS = 13,
    MSG_CMD_LOGS_STOP = 14,
    MSG_CMD_CANCEL = 15,
    MSG_CMD_MIGRATE = 16,
    MSG_CMD_CRONS = 17,
    MSG_CMD_CANCEL_CRON = 18,

    /* Scheduler -> Client Replies & Pushes */
    MSG_CMD_RESPONSE = 30,
    MSG_ASYNC_EVENT = 31,
    MSG_LOG_STREAM_DATA = 32,
    MSG_LOG_STREAM_END = 33,

    /* Worker <-> Scheduler */
    MSG_WORKER_REGISTER = 50,
    MSG_WORKER_REG_ACK = 51,
    MSG_WORKER_HEARTBEAT = 52,
    MSG_SCHED_RUN_JOB = 53,
    MSG_SCHED_KILL_JOB = 54,
    MSG_WORKER_LOG_CHUNK = 55,
    MSG_WORKER_JOB_DONE = 56,
    MSG_WORKER_DRAINING = 57,
    MSG_WORKER_CACHE_STATE = 58,
    MSG_WORKER_CACHE_EVICT = 59,
    MSG_WORKER_CACHE_MISS = 60
} WireMsgType;

typedef struct __attribute__((packed))
{
    uint16_t magic;
    uint16_t type;
    uint32_t payload_len;
} WireHeader;

typedef struct __attribute__((packed))
{
    char username[MAX_USERNAME_LEN + 1];
} MsgClientLogin;

typedef struct __attribute__((packed))
{
    char binary[MAX_BINARY_PATH];
    int32_t cores;
    int32_t ram_mb;
    int32_t time_sec;
    int32_t prio;
    int32_t gpu;
    int32_t group_id;
    uint8_t preemptible;
    int32_t every_sec;
    char depends_on[MAX_DEPS_STR];
} MsgSubmitJob;

typedef struct __attribute__((packed))
{
    int32_t id;
    uint8_t follow;
} MsgJobIdReq;

typedef struct __attribute__((packed))
{
    int32_t cores;
    int32_t ram_mb;
    int32_t gpu;
} MsgWorkerRegister;

typedef struct __attribute__((packed))
{
    int32_t worker_id;
} MsgWorkerRegAck;

typedef struct __attribute__((packed))
{
    int32_t job_id;
    int32_t cores;
    int32_t ram_mb;
    int32_t time_sec;
    int32_t gpu;
    char binary[MAX_BINARY_PATH];

    /* New Part 9 Caching Fields */
    char file_hash[MAX_HASH_LEN];
    uint32_t file_size;
    uint8_t is_file;           /* 1 if real file, 0 if bare PATH command */
    uint8_t requires_transfer; /* 1 if scheduler is about to stream it */
} MsgSchedRunJob;

typedef struct __attribute__((packed))
{
    char hash[MAX_HASH_LEN];
} MsgWorkerCacheState;

typedef struct __attribute__((packed))
{
    int32_t job_id;
    uint32_t data_len;
} MsgWorkerLogHdr;

typedef struct __attribute__((packed))
{
    int32_t job_id;
    int32_t exit_code;
    int32_t term_signal;
    uint8_t timed_out;
    char reason[128];
} MsgWorkerJobDone;

typedef struct __attribute__((packed)) {
    int32_t job_id;
    char hash[MAX_HASH_LEN];
} MsgWorkerCacheMiss;

#endif /* PROTOCOL_H */