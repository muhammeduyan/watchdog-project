# POSIX Signal-Based Process Monitoring and Management System (`watchdog`)

**Sakarya University — Software Engineering Department**  
**2026–2027 System Programming Term Project 1**  
**Author:** Muhammed Uyan (`B231202376`) — *Individual implementation with instructor permission*  
**Repository:** [https://github.com/muhammeduyan/watchdog-project](https://github.com/muhammeduyan/watchdog-project)

---

## 1. Overview

`watchdog` is a modular C process supervisor built exclusively with POSIX.1-2008 system calls (`fork`, `execv`, `sigaction`, `sigprocmask`, `sigsuspend`, `waitpid`, `kill`, `setitimer`, `open`, `write`, `clock_gettime`, `nanosleep`).

It launches and supervises child worker processes, tracks their lifecycle via `SIGCHLD` + `waitpid()`, distinguishes normal exits from unexpected crashes or signal terminations, automatically restarts unexpectedly terminated children up to a strict limit of **3 restarts**, performs periodic `SIGALRM` liveness checks via `setitimer(ITIMER_REAL)`, writes detailed `SIGUSR1` status reports to a timestamped log file, and performs controlled graceful shutdown on `SIGINT` (Ctrl+C) or `SIGTERM` (with `SIGKILL` escalation after timeout).

---

## 2. Project Structure

```text
watchdog-project/
├── Makefile
├── README.md
├── include/
│   ├── types.h
│   ├── signal_manager.h
│   ├── process_manager.h
│   └── logger.h
├── src/
│   ├── main.c
│   ├── signal_manager.c
│   ├── process_manager.c
│   └── logger.c
├── workers/
│   └── worker.c
├── tests/
│   └── test_scenarios.sh
└── docs/
    ├── sample_watchdog.log
    └── REPORT.pdf
```

---

## 3. Build Instructions

The project compiles cleanly with strict warnings enabled (`-std=c11 -D_XOPEN_SOURCE=700 -Wall -Wextra -Werror -pedantic`) on POSIX systems (Linux and macOS):

```bash
make
```

This produces two executables in the project root:
- `./watchdog` — Main supervisor program
- `./worker` — Managed worker binary executed via `fork()` + `execv()`

To clean build artifacts:

```bash
make clean
```

---

## 4. Usage

### Default Mode
Starts `watchdog` with 2 continuous worker processes (`worker-1`, `worker-2`), logging to `watchdog.log`, running periodic `SIGALRM` health checks every 5 seconds, and using a 4-second graceful shutdown timeout:

```bash
./watchdog
```

### Command-Line Options

```text
Usage: ./watchdog [options]
Options:
  --log <path>        Log file path (default: watchdog.log)
  --profile <name>    Worker profile: default | normal-exit | crash-test | stubborn
  --interval <sec>    Periodic SIGALRM check interval in seconds (default: 5)
  --timeout <sec>     Graceful shutdown timeout before SIGKILL (default: 4)
  -h, --help          Show this help message
```

---

## 5. Testing

### Automated Verification Suite (All 7 Scenarios)

Run the full automated verification script via `make test` or directly:

```bash
make test
```

The script (`tests/test_scenarios.sh`) verifies:
1. **Normal operation:** Launches >= 2 children and confirms periodic `SIGALRM` health checks.
2. **Normal termination:** Verifies clean `exit(0)` is detected and does **not** trigger a restart.
3. **Unexpected termination:** Verifies the target worker PID, sends `SIGKILL`, and confirms automatic respawn.
4. **Restart limit (max 3):** Confirms restarts `1/3`, `2/3`, `3/3` occur and a 4th termination stops further restarts.
5. **Status reporting (`SIGUSR1`):** Sends `SIGUSR1` and verifies accurate PID/state reporting in the log file.
6. **Graceful shutdown (`SIGTERM`, `SIGINT`/Ctrl+C, and `SIGKILL` fallback):** Confirms clean shutdown, timeout-based `SIGKILL` escalation for unresponsive workers, and zero zombie/orphan processes.
7. **Log verification:** Confirms every log record carries a valid `[YYYY-MM-DD HH:MM:SS] [LEVEL]` timestamp.

### Manual Interactive Testing (Including Ctrl+C)

Terminal 1:
```bash
make
./watchdog
```

Terminal 2 (replace `<WATCHDOG_PID>` and `<WORKER_PID>` with the verified PIDs from `watchdog.log` or `ps`):
```bash
# Trigger status report in watchdog.log
kill -SIGUSR1 <WATCHDOG_PID>

# Simulate unexpected worker termination (verify worker PID first!)
ps -o pid,ppid,comm | grep worker
kill -SIGKILL <WORKER_PID>

# Inspect live log output
cat watchdog.log

# Graceful shutdown via SIGTERM
kill -SIGTERM <WATCHDOG_PID>
```

For separate **Ctrl+C (`SIGINT`)** verification, run `./watchdog` in Terminal 1 and press `Ctrl+C`; verify in `watchdog.log` that `SIGINT` was handled gracefully and all children were reaped.

---

## 6. Design Highlights

- **Async-Signal-Safety:** Signal handlers in `src/signal_manager.c` exclusively update `volatile sig_atomic_t` flags. No I/O, memory allocation, `fork()`, or `waitpid()` occurs inside any signal handler.
- **Race-Free Signal Handling:** Managed signals (`SIGCHLD`, `SIGUSR1`, `SIGALRM`, `SIGINT`, `SIGTERM`) are blocked with `sigprocmask()` and atomically unblocked inside `sigsuspend()` in `src/main.c`, eliminating lost-wakeup race conditions.
- **No Resource Leaks or Zombies:** Log descriptors use `O_CLOEXEC`; `waitpid(-1, &status, WNOHANG)` loops drain all pending exited children; shutdown escalates to `SIGKILL` + blocking `waitpid()` if a child fails to exit within the timeout.
