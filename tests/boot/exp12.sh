#!/bin/bash
# MyOS Experiment 12 Banker's Algorithm Resource Allocation QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. exp12_bankerdemo: 3-process Total=[6,4,4] demo (Cases 1..5 + query privacy)
#   2. exp12_bankercleanup: fault reclaim, fork/exec lifecycle, blocked kill +
#      slot reuse, and pre-granted PROC_READY waiter kill exact-once reclaim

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

if run_qemu_test "exp12_bankerdemo" "$BUILD_DIR/myos_exp12_bankerdemo.img"; then
    log="${BUILD_DIR}/serial_exp12_bankerdemo.log"
    if ! tr -d '\r' < "$log" | grep -Eq "PANIC|FAIL:" && \
       require_line "$log" "bankerdemo: initial_safe_seq <P1, P2, P0> verified" && \
       require_line "$log" "bankerdemo: case1_safe_request ok" && \
       require_line "$log" "bankerdemo: case2_unsafe_rollback ok (-EDEADLK)" && \
       require_line "$log" "bankerdemo: case3_exceed_need ok (-EINVAL)" && \
       require_line "$log" "bankerdemo: case4_exceed_avail ok (-EAGAIN)" && \
       require_line "$log" "bankerdemo: case5_P0_blocked" && \
       require_line "$log" "bankerdemo: case5_block_pregrant ok (<P0, P2, P1> verified)" && \
       require_line "$log" "bankerdemo: ALL PASS" && \
       require_line "$log" "exp12_bankerdemo: exit=0 ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (bankerdemo log checks failed)"
        failed=$((failed + 1))
    fi
fi

if run_qemu_test "exp12_bankercleanup" "$BUILD_DIR/myos_exp12_bankercleanup.img"; then
    log="${BUILD_DIR}/serial_exp12_bankercleanup.log"
    if ! tr -d '\r' < "$log" | grep -Eq "PANIC|FAIL:|ERROR" && \
       require_line "$log" "bankercleanup: P1_fault_and_lifecycle ok" && \
       require_line "$log" "bankercleanup: blocked_victim waiting" && \
       require_line "$log" "bankercleanup: P2_blocked_kill_slot_reuse ok" && \
       require_line "$log" "bankercleanup: P3_pregrant_ready_kill ok" && \
       require_line "$log" "exp12_bankercleanup: exit=0 ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (bankercleanup log checks failed)"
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
