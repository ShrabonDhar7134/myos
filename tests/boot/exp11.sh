#!/bin/bash
# MyOS Experiment 11 Synchronization Syscall Integration QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. exp11_syncdemo: user-space int 0x80 mutex/semaphore scenarios A through H
#   2. exp11_synccleanup: blocked mutex waiter death, blocked sem waiter death,
#      ready-pending sem waiter death, slot reuse, and exact-once token cleanup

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

if run_qemu_test "exp11_syncdemo" "$BUILD_DIR/myos_exp11_syncdemo.img"; then
    log="${BUILD_DIR}/serial_exp11_syncdemo.log"
    if ! tr -d '\r' < "$log" | grep -Eq "PANIC|FAIL:" && \
       require_line "$log" "syncdemo: A_lost_update ok" && \
       require_line "$log" "syncdemo: B_mutex_protected ok" && \
       require_line "$log" "syncdemo: C_sem_concurrency ok" && \
       require_line "$log" "syncdemo: D_fifo_handoff ok" && \
       require_line "$log" "syncdemo: E_error_handling ok" && \
       require_line "$log" "syncdemo: F_owner_death ok" && \
       require_line "$log" "syncdemo: G_preemption_tokens ok" && \
       require_line "$log" "syncdemo: H_antibarging ok" && \
       require_line "$log" "syncdemo: ALL PASS" && \
       require_line "$log" "exp11_syncdemo: exit=0 ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (syncdemo log checks failed)"
        failed=$((failed + 1))
    fi
fi

if run_qemu_test "exp11_synccleanup" "$BUILD_DIR/myos_exp11_synccleanup.img"; then
    log="${BUILD_DIR}/serial_exp11_synccleanup.log"
    if ! tr -d '\r' < "$log" | grep -Eq "PANIC|FAIL:|ERROR" && \
       require_line "$log" "synccleanup: mutex_victim blocking" && \
       require_line "$log" "synccleanup: P1_mutex_cleanup ok" && \
       require_line "$log" "synccleanup: sem_victim blocking" && \
       require_line "$log" "synccleanup: P2_sem_cleanup ok" && \
       require_line "$log" "synccleanup: P3_ready_redistribution ok" && \
       require_line "$log" "exp11_synccleanup: exit=0 ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (synccleanup log checks failed)"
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
