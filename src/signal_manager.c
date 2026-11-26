#include "signal_manager.h"

#include <stdio.h>
#include <string.h>

volatile sig_atomic_t g_sigchld_flag = 0;
volatile sig_atomic_t g_sigusr1_flag = 0;
volatile sig_atomic_t g_sigalrm_flag = 0;
volatile sig_atomic_t g_shutdown_signal = 0;

static void handle_sigchld(int signo) {
    (void)signo;
    g_sigchld_flag = 1;
}

static void handle_sigusr1(int signo) {
    (void)signo;
    g_sigusr1_flag = 1;
}

static void handle_sigalrm(int signo) {
    (void)signo;
    g_sigalrm_flag = 1;
}

static void handle_shutdown(int signo) {
    if (g_shutdown_signal == 0) {
        g_shutdown_signal = signo;
    }
}

static int install_handler(int signo, void (*handler)(int), int flags) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = flags;

    if (sigaction(signo, &sa, NULL) < 0) {
        perror("signal_manager: sigaction");
        return -1;
    }
    return 0;
}

static void build_managed_set(sigset_t *set) {
    sigemptyset(set);
    sigaddset(set, SIGCHLD);
    sigaddset(set, SIGUSR1);
    sigaddset(set, SIGALRM);
    sigaddset(set, SIGINT);
    sigaddset(set, SIGTERM);
}

int signal_manager_init(sigset_t *unblock_mask) {
    sigset_t managed_set;
    sigset_t old_mask;

    if (unblock_mask == NULL) {
        return -1;
    }

    g_sigchld_flag = 0;
    g_sigusr1_flag = 0;
    g_sigalrm_flag = 0;
    g_shutdown_signal = 0;

    build_managed_set(&managed_set);

    /* Block managed signals before installing handlers to prevent early races */
    if (sigprocmask(SIG_BLOCK, &managed_set, &old_mask) < 0) {
        perror("signal_manager_init: sigprocmask");
        return -1;
    }

    if (install_handler(SIGCHLD, handle_sigchld, SA_NOCLDSTOP) < 0 ||
        install_handler(SIGUSR1, handle_sigusr1, 0) < 0 ||
        install_handler(SIGALRM, handle_sigalrm, 0) < 0 ||
        install_handler(SIGINT, handle_shutdown, 0) < 0 ||
        install_handler(SIGTERM, handle_shutdown, 0) < 0) {
        return -1;
    }

    *unblock_mask = old_mask;
    sigdelset(unblock_mask, SIGCHLD);
    sigdelset(unblock_mask, SIGUSR1);
    sigdelset(unblock_mask, SIGALRM);
    sigdelset(unblock_mask, SIGINT);
    sigdelset(unblock_mask, SIGTERM);

    return 0;
}

void signal_manager_reset_child(void) {
    static const int managed[] = {SIGCHLD, SIGUSR1, SIGALRM, SIGINT, SIGTERM};
    struct sigaction sa;
    sigset_t empty_set;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    for (size_t i = 0; i < sizeof(managed) / sizeof(managed[0]); ++i) {
        (void)sigaction(managed[i], &sa, NULL);
    }

    sigemptyset(&empty_set);
    (void)sigprocmask(SIG_SETMASK, &empty_set, NULL);
}

const char *signal_manager_signal_name(int signo) {
    switch (signo) {
        case SIGINT:  return "SIGINT";
        case SIGTERM: return "SIGTERM";
        case SIGKILL: return "SIGKILL";
        case SIGCHLD: return "SIGCHLD";
        case SIGUSR1: return "SIGUSR1";
        case SIGALRM: return "SIGALRM";
        case SIGSEGV: return "SIGSEGV";
        case SIGABRT: return "SIGABRT";
        case SIGHUP:  return "SIGHUP";
        default:      return "SIGNAL";
    }
}
