#ifndef WATCHDOG_LOGGER_H
#define WATCHDOG_LOGGER_H

#include <stddef.h>
#include "types.h"

/**
 * Initialize the event logger by opening the target log file with
 * O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC.
 *
 * Returns 0 on success, -1 on failure.
 */
int logger_init(const char *log_path);

/**
 * Close the open log file descriptor safely.
 */
void logger_close(void);

/**
 * Convert a ProcessState enum value into a human-readable string.
 */
const char *logger_state_to_string(ProcessState state);

/**
 * Write a timestamped event record to the log file.
 * Must only be called from normal program flow (never inside a signal handler).
 */
void logger_log(const char *level, const char *fmt, ...);

/**
 * Write a detailed status report of all managed child processes to the log file.
 * Triggered from the main control loop in response to SIGUSR1.
 */
void logger_report_status(const ProcessInfo *children, size_t count);

#endif /* WATCHDOG_LOGGER_H */
