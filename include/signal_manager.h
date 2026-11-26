#ifndef WATCHDOG_SIGNAL_MANAGER_H
#define WATCHDOG_SIGNAL_MANAGER_H

#include <signal.h>

/* Async-signal-safe flags updated exclusively inside signal handlers */
extern volatile sig_atomic_t g_sigchld_flag;
extern volatile sig_atomic_t g_sigusr1_flag;
extern volatile sig_atomic_t g_sigalrm_flag;
extern volatile sig_atomic_t g_shutdown_signal;

/**
 * Install async-signal-safe signal handlers for SIGCHLD, SIGUSR1, SIGALRM,
 * SIGINT, and SIGTERM using sigaction(), and block these signals so the main
 * loop can atomically wait for them with sigsuspend(unblock_mask).
 *
 * Returns 0 on success, -1 on failure.
 */
int signal_manager_init(sigset_t *unblock_mask);

/**
 * Reset managed signal dispositions to SIG_DFL and unblock all signals.
 * Must be called in the child process immediately after fork() and before exec().
 */
void signal_manager_reset_child(void);

/**
 * Return a short human-readable name for common POSIX signals.
 */
const char *signal_manager_signal_name(int signo);

#endif /* WATCHDOG_SIGNAL_MANAGER_H */
