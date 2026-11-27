#include "process_manager.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "logger.h"
#include "signal_manager.h"

static void add_child_spec(ProcessManager *pm, const char *name,
                           const char *mode, const char *arg) {
    if (pm->count >= MAX_CHILDREN) {
        return;
    }

    ProcessInfo *p = &pm->children[pm->count];
    memset(p, 0, sizeof(*p));
    p->id = (int)pm->count + 1;
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->mode, sizeof(p->mode), "%s", mode);
    if (arg != NULL && arg[0] != '\0') {
        snprintf(p->arg, sizeof(p->arg), "%s", arg);
    }
    p->pid = -1;
    p->state = PROC_NOT_STARTED;
    p->restart_count = 0;
    p->max_restarts = MAX_RESTARTS;
    p->last_exit_code = -1;
    p->last_term_signal = 0;
    pm->count++;
}

static long long elapsed_ms_since(const struct timespec *start) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) {
        return 0;
    }
    long long sec_diff = (long long)(now.tv_sec - start->tv_sec);
    long long nsec_diff = (long long)(now.tv_nsec - start->tv_nsec);
    return sec_diff * 1000LL + nsec_diff / 1000000LL;
}

static ProcessInfo *find_child_by_pid(ProcessManager *pm, pid_t pid, size_t *out_index) {
    for (size_t i = 0; i < pm->count; ++i) {
        if (pm->children[i].pid == pid) {
            if (out_index != NULL) {
                *out_index = i;
            }
            return &pm->children[i];
        }
    }
    return NULL;
}

int process_manager_init(ProcessManager *pm, const char *profile, const char *worker_path) {
    const char *selected_profile = (profile != NULL && profile[0] != '\0') ? profile : "default";
    const char *selected_worker = (worker_path != NULL && worker_path[0] != '\0')
                                      ? worker_path
                                      : DEFAULT_WORKER_PATH;

    if (pm == NULL) {
        return -1;
    }

    memset(pm, 0, sizeof(*pm));
    snprintf(pm->worker_path, sizeof(pm->worker_path), "%s", selected_worker);

    if (strcmp(selected_profile, "default") == 0) {
        add_child_spec(pm, "worker-1", "daemon", "");
        add_child_spec(pm, "worker-2", "daemon", "");
    } else if (strcmp(selected_profile, "normal-exit") == 0) {
        add_child_spec(pm, "worker-1", "daemon", "");
        add_child_spec(pm, "worker-2", "short", "2");
    } else if (strcmp(selected_profile, "stubborn") == 0) {
        add_child_spec(pm, "worker-1", "daemon", "");
        add_child_spec(pm, "worker-2", "stubborn", "");
    } else {
        fprintf(stderr, "Unknown profile: %s\n", selected_profile);
        return -1;
    }

    return 0;
}

int process_manager_spawn(ProcessManager *pm, size_t index) {
    if (pm == NULL || index >= pm->count) {
        return -1;
    }

    ProcessInfo *p = &pm->children[index];
    pid_t pid = fork();

    if (pid < 0) {
        logger_log("ERROR", "Failed to fork child '%s': %s", p->name, strerror(errno));
        return -1;
    }

    if (pid == 0) {
        /* Child process: restore default signals and unmask before execv() */
        signal_manager_reset_child();

        char *argv[5];
        argv[0] = pm->worker_path;
        argv[1] = p->name;
        argv[2] = p->mode;
        if (p->arg[0] != '\0') {
            argv[3] = p->arg;
            argv[4] = NULL;
        } else {
            argv[3] = NULL;
            argv[4] = NULL;
        }

        execv(pm->worker_path, argv);
        perror("process_manager_spawn: execv");
        _exit(127);
    }

    /* Parent process */
    p->pid = pid;
    p->state = PROC_RUNNING;
    logger_log("INFO", "Started child '%s' (mode=%s) with pid=%ld (restarts=%d/%d)",
               p->name, p->mode, (long)p->pid, p->restart_count, p->max_restarts);
    return 0;
}

int process_manager_start_all(ProcessManager *pm) {
    int started = 0;

    if (pm == NULL) {
        return -1;
    }

    for (size_t i = 0; i < pm->count; ++i) {
        if (process_manager_spawn(pm, i) == 0) {
            started++;
        }
    }
    return started;
}

int process_manager_handle_sigchld(ProcessManager *pm, int shutting_down) {
    int reaped = 0;

    if (pm == NULL) {
        return 0;
    }

    for (;;) {
        int status = 0;
        pid_t pid = waitpid(-1, &status, WNOHANG);

        if (pid < 0) {
            if (errno == EINTR) {
                continue;
            }
            /* ECHILD or unexpected error */
            break;
        }
        if (pid == 0) {
            break;
        }

        reaped++;
        size_t idx = 0;
        ProcessInfo *p = find_child_by_pid(pm, pid, &idx);
        if (p == NULL) {
            logger_log("WARN", "Reaped untracked child pid=%ld", (long)pid);
            continue;
        }

        int normal_exit = 0;
        if (WIFEXITED(status)) {
            p->last_exit_code = WEXITSTATUS(status);
            p->last_term_signal = 0;
            normal_exit = (p->last_exit_code == 0);
        } else if (WIFSIGNALED(status)) {
            p->last_exit_code = -1;
            p->last_term_signal = WTERMSIG(status);
            normal_exit = 0;
        }

        p->pid = -1;

        if (shutting_down) {
            p->state = PROC_TERMINATED;
            if (WIFEXITED(status)) {
                logger_log("INFO", "Reaped child '%s' (pid=%ld) during shutdown (exit_code=%d)",
                           p->name, (long)pid, p->last_exit_code);
            } else if (WIFSIGNALED(status)) {
                logger_log("INFO", "Reaped child '%s' (pid=%ld) during shutdown (signal=%d/%s)",
                           p->name, (long)pid, p->last_term_signal,
                           signal_manager_signal_name(p->last_term_signal));
            }
            continue;
        }

        if (normal_exit) {
            p->state = PROC_EXITED_NORMAL;
            logger_log("INFO", "Child '%s' (pid=%ld) exited normally with status 0; no restart needed",
                       p->name, (long)pid);
            continue;
        }

        /* Unexpected termination: non-zero exit code or terminated by signal */
        if (WIFEXITED(status)) {
            logger_log("WARN", "Child '%s' (pid=%ld) terminated unexpectedly with exit_code=%d",
                       p->name, (long)pid, p->last_exit_code);
        } else if (WIFSIGNALED(status)) {
            logger_log("WARN", "Child '%s' (pid=%ld) terminated unexpectedly by signal=%d (%s)",
                       p->name, (long)pid, p->last_term_signal,
                       signal_manager_signal_name(p->last_term_signal));
        }

        if (p->restart_count < p->max_restarts) {
            p->restart_count++;
            logger_log("INFO", "Restarting child '%s' (attempt %d/%d)",
                       p->name, p->restart_count, p->max_restarts);
            if (process_manager_spawn(pm, idx) < 0) {
                p->state = PROC_FAILED_MAX_RESTARTS;
                logger_log("ERROR", "Failed to restart child '%s'", p->name);
            }
        } else {
            p->state = PROC_FAILED_MAX_RESTARTS;
            logger_log("ERROR", "Restart limit (%d/%d) exceeded for child '%s'; will not restart",
                       p->restart_count, p->max_restarts, p->name);
        }
    }

    return reaped;
}

int process_manager_start_timer(unsigned int interval_sec) {
    struct itimerval itv;
    memset(&itv, 0, sizeof(itv));
    itv.it_value.tv_sec = (time_t)interval_sec;
    itv.it_interval.tv_sec = (time_t)interval_sec;

    if (setitimer(ITIMER_REAL, &itv, NULL) < 0) {
        logger_log("ERROR", "setitimer failed: %s", strerror(errno));
        return -1;
    }

    logger_log("INFO", "Periodic health check timer enabled (interval=%us, SIGALRM)", interval_sec);
    return 0;
}

void process_manager_stop_timer(void) {
    struct itimerval itv;
    memset(&itv, 0, sizeof(itv));
    (void)setitimer(ITIMER_REAL, &itv, NULL);
}

void process_manager_periodic_check(ProcessManager *pm) {
    size_t alive = 0;

    if (pm == NULL) {
        return;
    }

    /* Reap any pending exited/zombie child before liveness checks */
    (void)process_manager_handle_sigchld(pm, 0);

    for (size_t i = 0; i < pm->count; ++i) {
        ProcessInfo *p = &pm->children[i];
        if (p->state == PROC_RUNNING && p->pid > 0) {
            if (kill(p->pid, 0) == 0 || errno == EPERM) {
                alive++;
            } else if (errno == ESRCH) {
                logger_log("WARN",
                           "Periodic check detected missing child '%s' (pid=%ld); marking terminated",
                           p->name, (long)p->pid);
                p->pid = -1;
                p->state = PROC_TERMINATED;
            }
        }
    }

    logger_log("CHECK", "Periodic health check (SIGALRM): running=%zu/%zu", alive, pm->count);
}

size_t process_manager_running_count(const ProcessManager *pm) {
    size_t running = 0;

    if (pm == NULL) {
        return 0;
    }

    for (size_t i = 0; i < pm->count; ++i) {
        if (pm->children[i].state == PROC_RUNNING && pm->children[i].pid > 0) {
            running++;
        }
    }
    return running;
}

void process_manager_shutdown_all(ProcessManager *pm, unsigned int timeout_sec) {
    if (pm == NULL) {
        return;
    }

    process_manager_stop_timer();

    /* Reap any children that already exited right before shutdown began */
    (void)process_manager_handle_sigchld(pm, 1);

    /* Send SIGTERM to all still-running children */
    for (size_t i = 0; i < pm->count; ++i) {
        ProcessInfo *p = &pm->children[i];
        if (p->state == PROC_RUNNING && p->pid > 0) {
            logger_log("INFO", "Sending SIGTERM to child '%s' (pid=%ld)", p->name, (long)p->pid);
            if (kill(p->pid, SIGTERM) < 0 && errno != ESRCH) {
                logger_log("ERROR", "kill(SIGTERM) failed for child '%s' (pid=%ld): %s",
                           p->name, (long)p->pid, strerror(errno));
            }
        }
    }

    /* Wait up to timeout_sec for graceful termination */
    struct timespec start;
    (void)clock_gettime(CLOCK_MONOTONIC, &start);
    const long long timeout_ms = (long long)timeout_sec * 1000LL;

    while (process_manager_running_count(pm) > 0) {
        (void)process_manager_handle_sigchld(pm, 1);
        if (process_manager_running_count(pm) == 0) {
            break;
        }
        if (elapsed_ms_since(&start) >= timeout_ms) {
            break;
        }

        struct timespec step = {0, 50000000L}; /* 50 ms */
        (void)nanosleep(&step, NULL);
    }

    /* Escalate to SIGKILL for any child still running after timeout */
    for (size_t i = 0; i < pm->count; ++i) {
        ProcessInfo *p = &pm->children[i];
        if (p->state == PROC_RUNNING && p->pid > 0) {
            pid_t target = p->pid;
            logger_log("WARN",
                       "Child '%s' (pid=%ld) did not exit within %us; sending SIGKILL",
                       p->name, (long)target, timeout_sec);
            if (kill(target, SIGKILL) < 0 && errno != ESRCH) {
                logger_log("ERROR", "kill(SIGKILL) failed for child '%s' (pid=%ld): %s",
                           p->name, (long)target, strerror(errno));
            }

            int status = 0;
            pid_t wret;
            do {
                wret = waitpid(target, &status, 0);
            } while (wret < 0 && errno == EINTR);

            if (wret > 0) {
                if (WIFSIGNALED(status)) {
                    p->last_term_signal = WTERMSIG(status);
                    p->last_exit_code = -1;
                } else if (WIFEXITED(status)) {
                    p->last_exit_code = WEXITSTATUS(status);
                    p->last_term_signal = 0;
                }
            } else {
                p->last_exit_code = -1;
                p->last_term_signal = 0;
            }
            p->pid = -1;
            p->state = PROC_TERMINATED;
            logger_log("INFO", "Reaped child '%s' (pid=%ld) after SIGKILL", p->name, (long)target);
        }
    }

    /* Final sweep to guarantee no zombie children remain */
    (void)process_manager_handle_sigchld(pm, 1);
}
