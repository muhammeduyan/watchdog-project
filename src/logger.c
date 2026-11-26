#include "logger.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define LOG_LINE_MAX 1024

static int g_log_fd = -1;

static int write_all(int fd, const char *buf, size_t len) {
    size_t written = 0;

    while (written < len) {
        ssize_t n = write(fd, buf + written, len - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        written += (size_t)n;
    }
    return 0;
}

static void format_timestamp(char *buf, size_t size) {
    time_t now = time(NULL);
    struct tm tm_buf;

    if (now == (time_t)-1 || localtime_r(&now, &tm_buf) == NULL) {
        snprintf(buf, size, "0000-00-00 00:00:00");
        return;
    }
    if (strftime(buf, size, "%Y-%m-%d %H:%M:%S", &tm_buf) == 0) {
        snprintf(buf, size, "0000-00-00 00:00:00");
    }
}

int logger_init(const char *log_path) {
    const char *path = (log_path != NULL && log_path[0] != '\0')
                           ? log_path
                           : DEFAULT_LOG_PATH;

    if (g_log_fd >= 0) {
        logger_close();
    }

    g_log_fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (g_log_fd < 0) {
        perror("logger_init: open");
        return -1;
    }
    return 0;
}

void logger_close(void) {
    if (g_log_fd >= 0) {
        while (close(g_log_fd) < 0 && errno == EINTR) {
            /* Retry close on EINTR */
        }
        g_log_fd = -1;
    }
}

const char *logger_state_to_string(ProcessState state) {
    switch (state) {
        case PROC_NOT_STARTED:
            return "NOT_STARTED";
        case PROC_RUNNING:
            return "RUNNING";
        case PROC_EXITED_NORMAL:
            return "EXITED_NORMAL";
        case PROC_FAILED_MAX_RESTARTS:
            return "FAILED_MAX_RESTARTS";
        case PROC_TERMINATED:
            return "TERMINATED";
        default:
            return "UNKNOWN";
    }
}

void logger_log(const char *level, const char *fmt, ...) {
    char timestamp[32];
    char message[LOG_LINE_MAX];
    char line[LOG_LINE_MAX + 64];
    va_list args;
    int msg_len;
    int line_len;

    if (g_log_fd < 0) {
        return;
    }

    format_timestamp(timestamp, sizeof(timestamp));

    va_start(args, fmt);
    msg_len = vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    if (msg_len < 0) {
        return;
    }

    line_len = snprintf(line, sizeof(line), "[%s] [%s] %s\n",
                        timestamp,
                        (level != NULL) ? level : "INFO",
                        message);
    if (line_len < 0) {
        return;
    }
    if ((size_t)line_len >= sizeof(line)) {
        line_len = (int)(sizeof(line) - 1);
        line[line_len - 1] = '\n';
    }

    (void)write_all(g_log_fd, line, (size_t)line_len);
}

void logger_report_status(const ProcessInfo *children, size_t count) {
    size_t running_count = 0;

    if (g_log_fd < 0 || children == NULL) {
        return;
    }

    for (size_t i = 0; i < count; ++i) {
        if (children[i].state == PROC_RUNNING) {
            ++running_count;
        }
    }

    logger_log("STATUS", "=== Child Process Status Report (SIGUSR1) | running=%zu total=%zu ===",
               running_count, count);

    for (size_t i = 0; i < count; ++i) {
        const ProcessInfo *p = &children[i];
        logger_log("STATUS",
                   "  child[%d] name=%s mode=%s pid=%ld state=%s restarts=%d/%d last_exit=%d last_sig=%d",
                   p->id,
                   p->name,
                   p->mode,
                   (long)p->pid,
                   logger_state_to_string(p->state),
                   p->restart_count,
                   p->max_restarts,
                   p->last_exit_code,
                   p->last_term_signal);
    }

    logger_log("STATUS", "=== End of Status Report ===");
}
