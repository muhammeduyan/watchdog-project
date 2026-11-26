#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void handle_terminate(int signo) {
    (void)signo;
    g_stop = 1;
}

static int install_signal(int signo, void (*handler)(int)) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    return sigaction(signo, &sa, NULL);
}

static void sleep_interruptible(unsigned int seconds) {
    struct timespec req;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0;

    while (!g_stop) {
        struct timespec rem = {0, 0};
        if (nanosleep(&req, &rem) == 0) {
            break;
        }
        if (errno == EINTR) {
            if (g_stop) {
                break;
            }
            req = rem;
            continue;
        }
        break;
    }
}

int main(int argc, char *argv[]) {
    const char *mode = (argc >= 3) ? argv[2] : "daemon";
    unsigned int duration = 2;

    if (argc >= 4) {
        long parsed = strtol(argv[3], NULL, 10);
        if (parsed > 0 && parsed <= 3600) {
            duration = (unsigned int)parsed;
        }
    }

    if (strcmp(mode, "stubborn") == 0) {
        /* Ignore SIGTERM and SIGINT so watchdog must escalate to SIGKILL */
        (void)install_signal(SIGTERM, SIG_IGN);
        (void)install_signal(SIGINT, SIG_IGN);

        for (;;) {
            struct timespec ts = {1, 0};
            (void)nanosleep(&ts, NULL);
        }
    }

    /* Normal modes handle SIGTERM and SIGINT gracefully */
    (void)install_signal(SIGTERM, handle_terminate);
    (void)install_signal(SIGINT, handle_terminate);

    if (strcmp(mode, "short") == 0) {
        sleep_interruptible(duration);
        return EXIT_SUCCESS;
    }

    if (strcmp(mode, "crash") == 0) {
        sleep_interruptible(duration);
        if (g_stop) {
            return EXIT_SUCCESS;
        }
        return EXIT_FAILURE;
    }

    /* Default: "daemon" mode runs until SIGTERM or SIGINT */
    while (!g_stop) {
        struct timespec ts = {1, 0};
        (void)nanosleep(&ts, NULL);
    }

    return EXIT_SUCCESS;
}
