#include "logger.h"

#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <pthread.h>

static pthread_mutex_t logLock = PTHREAD_MUTEX_INITIALIZER;
static char currentTag[64] = "SYSTEM";

void setLogTag(const char *tag) {
    pthread_mutex_lock(&logLock);
    if (tag && tag[0] != '\0') {
        snprintf(currentTag, sizeof(currentTag), "%s", tag);
    }
    pthread_mutex_unlock(&logLock);
}

void setWorkerLogId(int workerId) {
    pthread_mutex_lock(&logLock);
    if (workerId > 0) {
        snprintf(currentTag, sizeof(currentTag), "WORKER %d", workerId);
    } else {
        snprintf(currentTag, sizeof(currentTag), "WORKER");
    }
    pthread_mutex_unlock(&logLock);
}

void log_line(const char *fmt, ...) {
    time_t rawTime = time(NULL);
    struct tm localTime;
    localtime_r(&rawTime, &localTime);

    char clockStr[16];
    strftime(clockStr, sizeof(clockStr), "%H:%M:%S", &localTime);

    pthread_mutex_lock(&logLock);

    printf("[%s] [%s] ", clockStr, currentTag);

    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);

    printf("\n");
    fflush(stdout);

    pthread_mutex_unlock(&logLock);
}