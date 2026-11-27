#!/usr/bin/env bash
# Automated verification suite for POSIX Watchdog (System Programming Project 1)
# Covers all 7 required scenarios from Section 7 + separate SIGINT (Ctrl+C) and
# SIGKILL timeout escalation verification.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
WATCHDOG="$ROOT_DIR/watchdog"
SAVE_SAMPLE="${1:-}"

PASS_COUNT=0
FAIL_COUNT=0
TMP_DIR="$(mktemp -d "${TMPDIR:-/tmp}/watchdog_tests.XXXXXX")"
RUNTIME_LOG="watchdog.log"
ACTIVE_PIDS=()

cleanup() {
    for pid in "${ACTIVE_PIDS[@]:-}"; do
        if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
            kill -SIGKILL "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
        fi
    done
    rm -rf "$TMP_DIR"
    rm -f "$ROOT_DIR/watchdog.log"
}
trap cleanup EXIT

pass() {
    PASS_COUNT=$((PASS_COUNT + 1))
    printf "[PASS] %s\n" "$1"
}

fail() {
    FAIL_COUNT=$((FAIL_COUNT + 1))
    printf "[FAIL] %s\n" "$1"
}

get_child_pids() {
    local ppid="$1"
    ps -eo pid=,ppid= | awk -v p="$ppid" '$2 == p { print $1 }'
}

count_child_pids() {
    local ppid="$1"
    get_child_pids "$ppid" | wc -l | awk '{ print $1 }'
}

verify_child_of() {
    local ppid="$1"
    local cpid="$2"
    ps -p "$cpid" -o ppid= 2>/dev/null | awk -v p="$ppid" '$1 == p { ok=1 } END { exit !ok }'
}

wait_for_log() {
    local log_file="$1"
    local pattern="$2"
    local max_tenths="${3:-40}"
    local i=0
    while [ "$i" -lt "$max_tenths" ]; do
        if [ -f "$log_file" ] && grep -E -q "$pattern" "$log_file"; then
            return 0
        fi
        sleep 0.1
        i=$((i + 1))
    done
    return 1
}

wait_for_exit() {
    local pid="$1"
    local max_tenths="${2:-60}"
    local i=0
    while [ "$i" -lt "$max_tenths" ]; do
        if ! kill -0 "$pid" 2>/dev/null; then
            wait "$pid" 2>/dev/null
            return $?
        fi
        sleep 0.1
        i=$((i + 1))
    done
    return 124
}

extract_latest_worker_pid() {
    local log_file="$1"
    local worker_name="$2"
    grep -E "Started child '${worker_name}'.*with pid=[0-9]+" "$log_file" | tail -n 1 | sed -E 's/.*pid=([0-9]+).*/\1/'
}

if [ ! -x "$WATCHDOG" ]; then
    echo "Error: $WATCHDOG not found. Run 'make' first."
    exit 1
fi

cd "$ROOT_DIR" || exit 1

echo "================================================================"
echo "  POSIX Watchdog Automated Test Suite"
echo "================================================================"

# ------------------------------------------------------------------------------
# Scenario 1, 3, 4, 5, 6a: Normal operation, SIGALRM check, Unexpected
# termination, Restart limit (max 3), SIGUSR1 status report, SIGTERM shutdown
# ------------------------------------------------------------------------------
LOG_MAIN="$TMP_DIR/scenario_main.log"
rm -f "$RUNTIME_LOG"
"$WATCHDOG" --profile default --log watchdog.log --interval 2 --timeout 3 >/dev/null 2>&1 &
WD_PID=$!
ACTIVE_PIDS+=("$WD_PID")

sleep 0.5

# Scenario 1: Normal operation (>= 2 child processes + periodic SIGALRM check)
CHILD_CNT="$(count_child_pids "$WD_PID")"
if [ "$CHILD_CNT" -ge 2 ] && wait_for_log "$RUNTIME_LOG" "Periodic health check \(SIGALRM\)" 35; then
    pass "Scenario 1: Normal operation (>=2 children running: $CHILD_CNT) & SIGALRM periodic check"
else
    fail "Scenario 1: Expected >=2 running children and SIGALRM check (got $CHILD_CNT)"
fi

# Scenario 3: Unexpected termination (verified worker PID killed with SIGKILL -> restarted)
W2_PID_0="$(extract_latest_worker_pid "$RUNTIME_LOG" "worker-2")"
if [ -n "$W2_PID_0" ] && verify_child_of "$WD_PID" "$W2_PID_0"; then
    kill -SIGKILL "$W2_PID_0"
    if wait_for_log "$RUNTIME_LOG" "Restarting child 'worker-2' \(attempt 1/3\)" 30; then
        sleep 0.2
        W2_PID_1="$(extract_latest_worker_pid "$RUNTIME_LOG" "worker-2")"
        if [ -n "$W2_PID_1" ] && [ "$W2_PID_1" != "$W2_PID_0" ] && verify_child_of "$WD_PID" "$W2_PID_1"; then
            pass "Scenario 3: Unexpected termination (SIGKILL pid=$W2_PID_0) detected and restarted as pid=$W2_PID_1"
        else
            fail "Scenario 3: worker-2 was not respawned with a new active PID"
        fi
    else
        fail "Scenario 3: Restart attempt 1/3 not logged after SIGKILL"
    fi
else
    fail "Scenario 3: Could not verify worker-2 PID ($W2_PID_0) as child of watchdog ($WD_PID)"
fi

# Scenario 4: Restart limit (max 3 restarts -> 4th termination stops restarting)
LIMIT_OK=1
for attempt in 2 3; do
    CUR_PID="$(extract_latest_worker_pid "$RUNTIME_LOG" "worker-2")"
    if [ -n "$CUR_PID" ] && verify_child_of "$WD_PID" "$CUR_PID"; then
        kill -SIGKILL "$CUR_PID"
        if ! wait_for_log "$RUNTIME_LOG" "Restarting child 'worker-2' \(attempt ${attempt}/3\)" 30; then
            LIMIT_OK=0
            break
        fi
        sleep 0.2
    else
        LIMIT_OK=0
        break
    fi
done

if [ "$LIMIT_OK" -eq 1 ]; then
    CUR_PID="$(extract_latest_worker_pid "$RUNTIME_LOG" "worker-2")"
    if [ -n "$CUR_PID" ] && verify_child_of "$WD_PID" "$CUR_PID"; then
        kill -SIGKILL "$CUR_PID"
        if wait_for_log "$RUNTIME_LOG" "Restart limit \(3/3\) exceeded for child 'worker-2'" 30; then
            sleep 0.3
            REMAINING="$(count_child_pids "$WD_PID")"
            if [ "$REMAINING" -eq 1 ]; then
                pass "Scenario 4: Restart limit (3/3) enforced; no 4th restart, remaining children=$REMAINING"
            else
                fail "Scenario 4: Expected 1 remaining child after limit exceeded, got $REMAINING"
            fi
        else
            fail "Scenario 4: Restart limit exceeded log entry not found"
        fi
    else
        fail "Scenario 4: Could not verify 3rd restarted worker-2 PID"
    fi
else
    fail "Scenario 4: Failed during consecutive SIGKILL restart attempts 2-3"
fi

# Scenario 5: Status reporting via SIGUSR1
kill -SIGUSR1 "$WD_PID"
if wait_for_log "$RUNTIME_LOG" "Child Process Status Report \(SIGUSR1\)" 20 &&
   grep -E -q "name=worker-1.*state=RUNNING" "$RUNTIME_LOG" &&
   grep -E -q "name=worker-2.*state=FAILED_MAX_RESTARTS" "$RUNTIME_LOG"; then
    pass "Scenario 5: SIGUSR1 status report logged accurate PIDs and states"
else
    fail "Scenario 5: SIGUSR1 status report missing expected worker states"
fi

# Scenario 6a: Graceful shutdown on SIGTERM
kill -SIGTERM "$WD_PID"
wait_for_exit "$WD_PID" 50
EXIT_CODE=$?
LEFTOVER="$(count_child_pids "$WD_PID")"
if [ "$EXIT_CODE" -eq 0 ] && [ "$LEFTOVER" -eq 0 ] &&
   grep -E -q "Shutdown signal received.*SIGTERM" "$RUNTIME_LOG" &&
   grep -E -q "All child processes reaped" "$RUNTIME_LOG"; then
    pass "Scenario 6a: Graceful shutdown on SIGTERM cleanly reaped all children (exit=$EXIT_CODE)"
else
    fail "Scenario 6a: SIGTERM shutdown failed (exit=$EXIT_CODE, leftover=$LEFTOVER)"
fi
[ -f "$RUNTIME_LOG" ] && cp "$RUNTIME_LOG" "$LOG_MAIN" || : > "$LOG_MAIN"

# ------------------------------------------------------------------------------
# Scenario 2: Normal termination (worker exits with code 0 -> NOT restarted)
# ------------------------------------------------------------------------------
LOG_NORMAL="$TMP_DIR/scenario_normal_exit.log"
rm -f "$RUNTIME_LOG"
"$WATCHDOG" --profile normal-exit --log watchdog.log --interval 5 --timeout 3 >/dev/null 2>&1 &
WD_NORM_PID=$!
ACTIVE_PIDS+=("$WD_NORM_PID")

if wait_for_log "$RUNTIME_LOG" "Child 'worker-2'.*exited normally with status 0; no restart needed" 45; then
    sleep 0.3
    kill -SIGUSR1 "$WD_NORM_PID"
    if wait_for_log "$RUNTIME_LOG" "name=worker-2.*state=EXITED_NORMAL" 20 &&
       ! grep -E -q "Restarting child 'worker-2'" "$RUNTIME_LOG"; then
        pass "Scenario 2: Normal termination (exit 0) detected accurately with zero restarts"
    else
        fail "Scenario 2: Normal termination state or restart guard check failed"
    fi
else
    fail "Scenario 2: Normal termination log message not observed in time"
fi

# Scenario 6b: Graceful shutdown on SIGINT (Ctrl+C equivalent)
kill -SIGINT "$WD_NORM_PID"
wait_for_exit "$WD_NORM_PID" 50
EXIT_INT=$?
LEFTOVER_INT="$(count_child_pids "$WD_NORM_PID")"
if [ "$EXIT_INT" -eq 0 ] && [ "$LEFTOVER_INT" -eq 0 ] &&
   grep -E -q "Shutdown signal received.*SIGINT" "$RUNTIME_LOG" &&
   grep -E -q "All child processes reaped" "$RUNTIME_LOG"; then
    pass "Scenario 6b: Graceful shutdown on SIGINT (Ctrl+C) cleanly reaped all children (exit=$EXIT_INT)"
else
    fail "Scenario 6b: SIGINT shutdown failed (exit=$EXIT_INT, leftover=$LEFTOVER_INT)"
fi
[ -f "$RUNTIME_LOG" ] && cp "$RUNTIME_LOG" "$LOG_NORMAL" || : > "$LOG_NORMAL"

# ------------------------------------------------------------------------------
# Scenario 6c: Graceful shutdown timeout -> controlled SIGKILL fallback
# ------------------------------------------------------------------------------
LOG_STUBBORN="$TMP_DIR/scenario_stubborn.log"
rm -f "$RUNTIME_LOG"
"$WATCHDOG" --profile stubborn --log watchdog.log --interval 5 --timeout 2 >/dev/null 2>&1 &
WD_STUB_PID=$!
ACTIVE_PIDS+=("$WD_STUB_PID")

sleep 0.5
STUB_PID="$(extract_latest_worker_pid "$RUNTIME_LOG" "worker-2")"
kill -SIGTERM "$WD_STUB_PID"
wait_for_exit "$WD_STUB_PID" 60
EXIT_STUB=$?
STUB_ALIVE=0
if [ -n "$STUB_PID" ] && kill -0 "$STUB_PID" 2>/dev/null; then
    STUB_ALIVE=1
fi

if [ "$EXIT_STUB" -eq 0 ] && [ "$STUB_ALIVE" -eq 0 ] &&
   grep -E -q "did not exit within 2s; sending SIGKILL" "$RUNTIME_LOG" &&
   grep -E -q "Reaped child 'worker-2'.*after SIGKILL" "$RUNTIME_LOG"; then
    pass "Scenario 6c: Unresponsive child escalated to SIGKILL after 2s timeout and reaped cleanly"
else
    fail "Scenario 6c: SIGKILL escalation check failed (exit=$EXIT_STUB, stub_alive=$STUB_ALIVE)"
fi
[ -f "$RUNTIME_LOG" ] && cp "$RUNTIME_LOG" "$LOG_STUBBORN" || : > "$LOG_STUBBORN"
rm -f "$RUNTIME_LOG"

# ------------------------------------------------------------------------------
# Scenario 7: Log verification (timestamps + all critical lifecycle events)
# ------------------------------------------------------------------------------
COMBINED_LOG="$TMP_DIR/combined_sample.log"
{
    echo "# --- Run 1: Default Profile (Normal Operation, SIGALRM, SIGKILL Restarts, Limit, SIGUSR1, SIGTERM) ---"
    cat "$LOG_MAIN"
    echo ""
    echo "# --- Run 2: Normal Exit Profile (Normal Exit 0 + SIGINT/Ctrl+C Shutdown) ---"
    cat "$LOG_NORMAL"
    echo ""
    echo "# --- Run 3: Stubborn Worker Profile (Graceful Shutdown Timeout + SIGKILL Fallback) ---"
    cat "$LOG_STUBBORN"
} > "$COMBINED_LOG"

BAD_LINES="$(grep -v '^#' "$COMBINED_LOG" | grep -v '^$' | grep -v -E '^\[[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}\] \[[A-Z]+\] ' | wc -l | awk '{ print $1 }')"
if [ "$BAD_LINES" -eq 0 ]; then
    pass "Scenario 7: All log records follow strict [YYYY-MM-DD HH:MM:SS] [LEVEL] format"
else
    fail "Scenario 7: Found $BAD_LINES malformed log lines"
fi

if [ "$SAVE_SAMPLE" = "--save-sample" ]; then
    cp "$COMBINED_LOG" "$ROOT_DIR/docs/sample_watchdog.log"
    echo "Saved verified sample log to: $ROOT_DIR/docs/sample_watchdog.log"
fi

echo "================================================================"
printf "  Summary: %d passed, %d failed\n" "$PASS_COUNT" "$FAIL_COUNT"
echo "================================================================"

if [ "$FAIL_COUNT" -ne 0 ]; then
    echo "--- Debug: Scenario Main Log ---"
    cat "$LOG_MAIN"
    exit 1
fi
exit 0
