#!/bin/bash
# MyOS Experiment 10 IPC Syscall Integration QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. exp10_ipcdemo: user-space int 0x80 IPC scenarios A through H
#   2. exp10_cleanup: scenario I (process killed while blocked in IPC removes
#      waiter cleanly; slot reuse does not spuriously wake sleeper; IPC intact)

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
QEMU="${QEMU:-qemu-system-i386}"
DEBUG_EXIT_PORT="${DEBUG_EXIT_PORT:-0xf4}"
TIMEOUT=15

RED='\033[0;31m'
GREEN='\033[0;32m'
NC='\033[0m'

PASS_EXIT=33

qemu_ver=$("$QEMU" --version | head -n 1)
if [[ ! "$qemu_ver" =~ ^QEMU\ emulator\ version\ 8\.2 ]]; then
    echo -e "${RED}ERROR: Expected QEMU emulator version 8.2.x, got: $qemu_ver${NC}" >&2
    exit 1
fi

passed=0
failed=0

run_qemu_test() {
    local test_name="$1"
    local image="$2"

    echo -n "Test: $test_name ... "

    if [ ! -f "$image" ]; then
        echo -e "${RED}FAIL${NC} (image not found: $image)"
        failed=$((failed + 1))
        return 1
    fi

    local serial_log="${BUILD_DIR}/serial_${test_name}.log"
    local qemu_err="${BUILD_DIR}/qemu_${test_name}.err"
    rm -f "$serial_log" "$qemu_err"

    set +e
    timeout --kill-after=2 --signal=TERM "$TIMEOUT" "$QEMU" \
        -m 128M \
        -drive "format=raw,file=$image,if=ide,index=0" \
        -display none \
        -serial "file:$serial_log" \
        -device "isa-debug-exit,iobase=$DEBUG_EXIT_PORT,iosize=0x01" \
        -no-reboot \
        -no-shutdown \
        2>"$qemu_err"
    local qemu_rc=$?
    set -e

    if [ "$qemu_rc" -ne "$PASS_EXIT" ]; then
        echo -e "${RED}FAIL${NC} (exit=$qemu_rc, expected=$PASS_EXIT)"
        if [ -s "$qemu_err" ]; then
            sed 's/^/  /' "$qemu_err"
        fi
        failed=$((failed + 1))
        return 1
    fi

    if [ ! -f "$serial_log" ]; then
        echo -e "${RED}FAIL${NC} (serial log missing)"
        failed=$((failed + 1))
        return 1
    fi

    return 0
}

require_line() {
    local serial_log="$1"
    local expected="$2"
    if ! tr -d '\r' < "$serial_log" | grep -Fxq "$expected"; then
        echo -e "${RED}FAIL${NC} (missing line: '$expected')"
        return 1
    fi
    return 0
}

if run_qemu_test "exp10_ipcdemo" "$BUILD_DIR/myos_exp10_ipcdemo.img"; then
    log="${BUILD_DIR}/serial_exp10_ipcdemo.log"
    if require_line "$log" "ipcdemo: A_basic_transfer ok" && \
       require_line "$log" "ipcdemo: B_nonblock_bounds ok" && \
       require_line "$log" "ipcdemo: C_blocking_recv ok" && \
       require_line "$log" "ipcdemo: D_blocking_send ok" && \
       require_line "$log" "ipcdemo: E_stolen_recheck ok" && \
       require_line "$log" "ipcdemo: F_mpmc ok" && \
       require_line "$log" "ipcdemo: G_sched_mix ok" && \
       require_line "$log" "ipcdemo: H_error_handling ok" && \
       require_line "$log" "ipcdemo: ALL PASS" && \
       require_line "$log" "exp10_ipcdemo: exit=0 ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (ipcdemo log checks failed)"
        failed=$((failed + 1))
    fi
fi

if run_qemu_test "exp10_cleanup" "$BUILD_DIR/myos_exp10_cleanup.img"; then
    log="${BUILD_DIR}/serial_exp10_cleanup.log"
    if require_line "$log" "ipc_victim: blocking" && \
       ! tr -d '\r' < "$log" | grep -Fq "ipc_victim: ERROR unexpectedly woke" && \
       require_line "$log" "exp10_cleanup: killed pid=1 slot=1 ok" && \
       require_line "$log" "sleeper: awake" && \
       require_line "$log" "ipcdemo: ALL PASS" && \
       require_line "$log" "exp10_cleanup: stale_waiter_prevented reused_slot=1 ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (exp10_cleanup log checks failed)"
        failed=$((failed + 1))
    fi
fi

echo
echo "=== Summary ==="
echo -e "Passed: ${GREEN}$passed${NC}"
echo -e "Failed: ${RED}$failed${NC}"

if [ "$failed" -eq 0 ]; then
    echo -e "${GREEN}All tests passed!${NC}"
    exit 0
else
    echo -e "${RED}Some tests failed!${NC}"
    exit 1
fi
