#ifndef STATES_H
#define STATES_H

typedef enum {
    ALGO_FIFO = 0,
    ALGO_PRIORITY
} SchedAlgo;

typedef SchedAlgo SchedulingAlgorithm;

typedef enum {
    WORKER_ALIVE = 0,
    WORKER_SUSPECTED,
    WORKER_DEAD,
    WORKER_DRAINING
} WorkerState;

typedef enum {
    JOB_WAITING = 0,
    JOB_QUEUED,
    JOB_RUNNING,
    JOB_COMPLETED,
    JOB_FAILED,
    JOB_CANCELLED,
    JOB_LOST,
    JOB_FAILED_PERMANENT
} JobState;

static inline const char *worker_state_name(WorkerState s) {
    switch (s) {
        case WORKER_ALIVE:     return "ALIVE";
        case WORKER_SUSPECTED: return "SUSPECTED";
        case WORKER_DEAD:      return "DEAD";
        case WORKER_DRAINING:  return "DRAINING";
        default:               return "UNKNOWN";
    }
}

static inline const char *job_state_name(JobState s) {
    switch (s) {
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

#endif /* STATES_H */