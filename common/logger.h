#ifndef LOGGER_H
#define LOGGER_H

void setLogTag(const char *tag);
void setWorkerLogId(int workerId);

/* Exact function name required by Section 7 */
void log_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif