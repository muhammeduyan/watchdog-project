#ifndef WATCHDOG_TYPES_H
#define WATCHDOG_TYPES_H

#include <stddef.h>
#include <sys/types.h>

#define MAX_CHILDREN          8
#define MAX_RESTARTS          3
#define DEFAULT_CHECK_SEC     5
#define DEFAULT_SHUTDOWN_SEC  4
#define DEFAULT_LOG_PATH      "watchdog.log"
#define DEFAULT_WORKER_PATH   "./worker"

typedef enum {
    PROC_NOT_STARTED = 0,
    PROC_RUNNING,
    PROC_EXITED_NORMAL,
    PROC_FAILED_MAX_RESTARTS,
    PROC_TERMINATED
} ProcessState;

typedef struct {
    int id;
    char name[32];
    char mode[32];
    char arg[32];
    pid_t pid;
    ProcessState state;
    int restart_count;
    int max_restarts;
    int last_exit_code;
    int last_term_signal;
} ProcessInfo;

#endif /* WATCHDOG_TYPES_H */
