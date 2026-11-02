#ifndef STATES_H
#define STATES_H

typedef enum {
    ALGO_FIFO = 0,
    ALGO_PRIORITY = 1
} SchedAlgo;

typedef enum {
    WORKER_ALIVE = 0,
    WORKER_SUSPECTED = 1,
    WORKER_DEAD = 2,
    WORKER_DRAINING = 3
} WorkerState;

typedef enum {
    JOB_WAITING = 0,
    JOB_QUEUED = 1,
    JOB_RUNNING = 2,
    JOB_COMPLETED = 3,
    JOB_FAILED = 4,
    JOB_CANCELLED = 5,
    JOB_LOST = 6,
    JOB_FAILED_PERMANENT = 7
} JobState;

static inline const char *jobStateName(JobState state) {
    switch (state) {
        case JOB_WAITING:          return "WAITING";
        case JOB_QUEUED:           return "QUEUED";
        case JOB_RUNNING:          return "RUNNING";
        case JOB_COMPLETED:        return "COMPLETED";
        case JOB_FAILED:           return "FAILED";
        case JOB_CANCELLED:        return "CANCELLED";
        case JOB_LOST:             return "LOST";
        case JOB_FAILED_PERMANENT: return "FAILED_PERMANENT";
        default:                   return "UNKNOWN";
    }
}

static inline const char *workerStateName(WorkerState state) {
    switch (state) {
        case WORKER_ALIVE:     return "ALIVE";
        case WORKER_SUSPECTED: return "SUSPECTED";
        case WORKER_DEAD:      return "DEAD";
        case WORKER_DRAINING:  return "DRAINING";
        default:               return "UNKNOWN";
    }
}

#endif