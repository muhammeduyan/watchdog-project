#ifndef WATCHDOG_PROCESS_MANAGER_H
#define WATCHDOG_PROCESS_MANAGER_H

#include <stddef.h>
#include "types.h"

typedef struct {
    ProcessInfo children[MAX_CHILDREN];
    size_t count;
    char worker_path[256];
} ProcessManager;

/**
 * Initialize the ProcessManager table according to the selected profile:
 *   - "default"     : 2 daemon workers (continuous operation)
 *   - "normal-exit" : 1 daemon worker + 1 short worker that exits with code 0
 *   - "crash-test"  : 1 daemon worker + 1 worker that crashes with code 1
 *   - "stubborn"    : 1 daemon worker + 1 worker that ignores SIGTERM
 *
 * Returns 0 on success, -1 on invalid profile or error.
 */
int process_manager_init(ProcessManager *pm, const char *profile, const char *worker_path);

/**
 * Start all configured child processes using fork() and execv().
 * Returns the number of successfully launched processes, or -1 on error.
 */
int process_manager_start_all(ProcessManager *pm);

/**
 * Spawn (or respawn) a single child process at slot `index`.
 * Returns 0 on success, -1 on failure.
 */
int process_manager_spawn(ProcessManager *pm, size_t index);

/**
 * Reap all terminated child processes via waitpid(-1, &status, WNOHANG).
 * Distinguishes normal exit from unexpected termination and performs bounded
 * automatic restarts (up to MAX_RESTARTS) unless `shutting_down` is non-zero.
 *
 * Returns the number of reaped children.
 */
int process_manager_handle_sigchld(ProcessManager *pm, int shutting_down);

/**
 * Configure a periodic real-time timer using setitimer(ITIMER_REAL) to
 * deliver SIGALRM every `interval_sec` seconds.
 */
int process_manager_start_timer(unsigned int interval_sec);

/**
 * Disable the periodic SIGALRM timer.
 */
void process_manager_stop_timer(void);

/**
 * Perform periodic liveness verification of tracked children on SIGALRM.
 */
void process_manager_periodic_check(ProcessManager *pm);

/**
 * Return the number of children currently in PROC_RUNNING state.
 */
size_t process_manager_running_count(const ProcessManager *pm);

/**
 * Perform graceful shutdown: stop periodic checks, send SIGTERM to all running
 * children, wait up to `timeout_sec` seconds, and escalate to SIGKILL for any
 * unresponsive children, ensuring all children are reaped without zombies.
 */
void process_manager_shutdown_all(ProcessManager *pm, unsigned int timeout_sec);

#endif /* WATCHDOG_PROCESS_MANAGER_H */
