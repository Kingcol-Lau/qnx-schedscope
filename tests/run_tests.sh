#!/bin/sh
# Smoke + regression tests for qnx-schedscope.
# Usage: tests/run_tests.sh [path-to-qnx-schedscope-binary]
set -u
BIN="${1:-./qnx-schedscope}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
fail=0

check() { # name expected_exit actual_exit
    if [ "$2" -ne "$3" ]; then
        echo "FAIL: $1 (expected exit $2, got $3)"; fail=1
    else
        echo "ok: $1"
    fi
}
grep_check() { # name pattern file
    if grep -q "$2" "$3"; then echo "ok: $1"; else echo "FAIL: $1 (missing '$2')"; fail=1; fi
}

# 1. Schedulable example: exit 0, 50% utilization, known response times.
"$BIN" "$ROOT/examples/robot-arm.csv" >"$TMP/robot.out"; check "robot-arm exit" 0 $?
grep_check "robot-arm verdict" "verdict: SCHEDULABLE" "$TMP/robot.out"
grep_check "robot-arm utilization" "total utilization: 50.0%" "$TMP/robot.out"
grep_check "telemetry response 18ms" "telemetry.*18.00.*OK" "$TMP/robot.out"

# 2. Overloaded example: exit 2 (CI gate), deadline miss predicted.
"$BIN" "$ROOT/examples/overloaded.csv" >"$TMP/over.out"; check "overloaded exit" 2 $?
grep_check "overloaded verdict" "verdict: NOT SCHEDULABLE" "$TMP/over.out"
grep_check "slow_loop miss 27ms" "slow_loop.*27.00.*MISS" "$TMP/over.out"

# 3. Generated skeleton keeps fractional periods exactly (2.5 ms = 2500000 ns,
#    regression: it used to be truncated to 2 ms).
printf 'name,period_ms,wcet_ms,deadline_ms,priority\nfast_loop,2.5,1,2.5,30\n' >"$TMP/frac.csv"
"$BIN" "$TMP/frac.csv" --emit-qnx "$TMP/frac.cpp" >"$TMP/frac.out"; check "fractional period exit" 0 $?
grep_check "fractional period in ns" "sleep_until_period(next, 2500000LL)" "$TMP/frac.cpp"
grep_check "generated _QNX_SOURCE" "#define _QNX_SOURCE" "$TMP/frac.cpp"
grep_check "generated SCHED_FIFO" "SCHED_FIFO" "$TMP/frac.cpp"

# 4. Generated robot-arm skeleton matches the checked-in example and
#    syntax-checks with the host compiler (QNX qcc check is documented in
#    docs/QEMU-VERIFICATION.md).
"$BIN" "$ROOT/examples/robot-arm.csv" --emit-qnx "$TMP/robot-arm-qnx.cpp" >/dev/null
if diff -q "$TMP/robot-arm-qnx.cpp" "$ROOT/examples/robot-arm-qnx.cpp" >/dev/null; then
    echo "ok: generated example in sync"
else
    echo "FAIL: examples/robot-arm-qnx.cpp is stale; regenerate it"; fail=1
fi
if command -v g++ >/dev/null 2>&1; then
    g++ -std=c++17 -Wall -Wextra -fsyntax-only "$TMP/robot-arm-qnx.cpp"
    check "generated skeleton syntax" 0 $?
    g++ -std=c++17 -Wall -Wextra -DSCHEDSCOPE_DEMO_CYCLES=2 -fsyntax-only "$TMP/robot-arm-qnx.cpp"
    check "generated demo-mode syntax" 0 $?
fi

# 5. Invalid inputs are rejected with exit 1, never silently accepted.
printf 'name,period_ms,wcet_ms,deadline_ms,priority\nmy-task,10,1,10,30\n' >"$TMP/bad-name.csv"
"$BIN" "$TMP/bad-name.csv" >/dev/null 2>&1; check "hyphenated task name rejected" 1 $?
printf 'name,period_ms,wcet_ms,deadline_ms,priority\na,10,1,10,30\na,20,1,20,20\n' >"$TMP/dup.csv"
"$BIN" "$TMP/dup.csv" >/dev/null 2>&1; check "duplicate task name rejected" 1 $?
printf 'name,period_ms,wcet_ms,deadline_ms,priority\na,10abc,1,10,30\n' >"$TMP/bad-num.csv"
"$BIN" "$TMP/bad-num.csv" >/dev/null 2>&1; check "partial number rejected" 1 $?
printf 'name,period_ms,wcet_ms,deadline_ms,priority\na,10,1,10,0\n' >"$TMP/bad-prio.csv"
"$BIN" "$TMP/bad-prio.csv" >/dev/null 2>&1; check "priority 0 rejected" 1 $?
printf 'name,period_ms,wcet_ms,deadline_ms,priority\na,10,1,10,254\n' >"$TMP/bad-prio2.csv"
"$BIN" "$TMP/bad-prio2.csv" >/dev/null 2>&1; check "priority 254 rejected" 1 $?
printf 'task,period,wcet,deadline,prio\na,10,1,10,30\n' >"$TMP/bad-header.csv"
"$BIN" "$TMP/bad-header.csv" >/dev/null 2>&1; check "wrong header rejected" 1 $?
"$BIN" "$ROOT/examples/robot-arm.csv" --bogus >/dev/null 2>&1; check "unknown flag rejected" 1 $?

if [ "$fail" -ne 0 ]; then echo "TESTS FAILED"; exit 1; fi
echo "ALL TESTS PASSED"
