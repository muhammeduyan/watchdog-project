#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "logger.h"
#include "process_manager.h"
#include "signal_manager.h"
#include "types.h"

static void print_usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [options]\n"
            "Options:\n"
            "  --log <path>        Log file path (default: %s)\n"
            "  --profile <name>    Worker profile: default | normal-exit | crash-test | stubborn\n"
            "  --interval <sec>    Periodic SIGALRM check interval in seconds (default: %d)\n"
            "  --timeout <sec>     Graceful shutdown timeout before SIGKILL (default: %d)\n"
            "  -h, --help          Show this help message\n",
            prog, DEFAULT_LOG_PATH, DEFAULT_CHECK_SEC, DEFAULT_SHUTDOWN_SEC);
}

static int parse_positive_uint(const char *str, unsigned int *out) {
    char *end = NULL;
    errno = 0;
    long val = strtol(str, &end, 10);
    if (errno != 0 || end == str || *end != '\0' || val <= 0 || val > 3600) {
        return -1;
    }
    *out = (unsigned int)val;
    return 0;
}

static void resolve_worker_path(const char *argv0, char *out, size_t out_size) {
    if (access(DEFAULT_WORKER_PATH, X_OK) == 0) {
        snprintf(out, out_size, "%s", DEFAULT_WORKER_PATH);
        return;
    }

    const char *slash = (argv0 != NULL) ? strrchr(argv0, '/') : NULL;
    if (slash != NULL) {
        size_t dir_len = (size_t)(slash - argv0);
        if (dir_len + strlen("/worker") + 1 < out_size) {
            snprintf(out, out_size, "%.*s/worker", (int)dir_len, argv0);
            return;
        }
    }

    snprintf(out, out_size, "%s", DEFAULT_WORKER_PATH);
}

int main(int argc, char *argv[]) {
    const char *log_path = DEFAULT_LOG_PATH;
    const char *profile = "default";
    unsigned int check_interval = DEFAULT_CHECK_SEC;
    unsigned int shutdown_timeout = DEFAULT_SHUTDOWN_SEC;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return EXIT_SUCCESS;
        } else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) {
            log_path = argv[++i];
        } else if (strcmp(argv[i], "--profile") == 0 && i + 1 < argc) {
            profile = argv[++i];
        } else if (strcmp(argv[i], "--interval") == 0 && i + 1 < argc) {
            if (parse_positive_uint(argv[++i], &check_interval) < 0) {
                fprintf(stderr, "Invalid --interval value\n");
                return EXIT_FAILURE;
            }
        } else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) {
            if (parse_positive_uint(argv[++i], &shutdown_timeout) < 0) {
                fprintf(stderr, "Invalid --timeout value\n");
                return EXIT_FAILURE;
            }
        } else {
            fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[i]);
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

    char worker_path[256];
    resolve_worker_path(argv[0], worker_path, sizeof(worker_path));
    if (access(worker_path, X_OK) != 0) {
        fprintf(stderr, "Worker executable not found or not executable: %s\n", worker_path);
        return EXIT_FAILURE;
    }

    if (logger_init(log_path) < 0) {
        return EXIT_FAILURE;
    }

    logger_log("INFO", "Watchdog starting (pid=%ld, profile=%s, log=%s)",
               (long)getpid(), profile, log_path);

    sigset_t unblock_mask;
    if (signal_manager_init(&unblock_mask) < 0) {
        logger_log("ERROR", "Failed to initialize POSIX signal handlers");
        logger_close();
        return EXIT_FAILURE;
    }

    ProcessManager pm;
    if (process_manager_init(&pm, profile, worker_path) < 0) {
        logger_log("ERROR", "Failed to initialize process manager for profile '%s'", profile);
        logger_close();
        return EXIT_FAILURE;
    }

    int started = process_manager_start_all(&pm);
    if (started <= 0) {
        logger_log("ERROR", "No child processes could be started; aborting");
        logger_close();
        return EXIT_FAILURE;
    }

    if (process_manager_start_timer(check_interval) < 0) {
        logger_log("WARN", "Continuing without periodic SIGALRM timer");
    }

    printf("Watchdog running (PID: %ld, profile: %s, log: %s)\n",
           (long)getpid(), profile, log_path);
    printf("Send SIGUSR1 for status report: kill -SIGUSR1 %ld\n", (long)getpid());
    printf("Send SIGTERM or press Ctrl+C for graceful shutdown: kill -SIGTERM %ld\n",
           (long)getpid());
    fflush(stdout);

    /* Main event loop: managed signals stay blocked except atomically inside sigsuspend() */
    while (g_shutdown_signal == 0) {
        if (g_sigchld_flag) {
            g_sigchld_flag = 0;
            (void)process_manager_handle_sigchld(&pm, 0);
        }

        if (g_sigusr1_flag) {
            g_sigusr1_flag = 0;
            logger_report_status(pm.children, pm.count);
        }

        if (g_sigalrm_flag) {
            g_sigalrm_flag = 0;
            process_manager_periodic_check(&pm);
        }

        if (g_shutdown_signal == 0 &&
            !g_sigchld_flag &&
            !g_sigusr1_flag &&
            !g_sigalrm_flag) {
            (void)sigsuspend(&unblock_mask);
        }
    }

    int sig = (int)g_shutdown_signal;
    logger_log("INFO", "Shutdown signal received (%d / %s); initiating graceful shutdown",
               sig, signal_manager_signal_name(sig));

    process_manager_shutdown_all(&pm, shutdown_timeout);

    logger_log("INFO", "All child processes reaped. Watchdog (pid=%ld) shutting down cleanly.",
               (long)getpid());
    logger_close();

    printf("\nWatchdog (PID: %ld) shut down cleanly after %s.\n",
           (long)getpid(), signal_manager_signal_name(sig));
    fflush(stdout);
    return EXIT_SUCCESS;
}
