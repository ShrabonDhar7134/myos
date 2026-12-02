#!/bin/bash
# MyOS Experiment 8b.3 Wait/Waitpid Foundation QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. waitpid() with WNOHANG, blocking wait, nonzero exit status (17), -ECHILD
#   2. Multi-child out-of-order exit, -EFAULT status pointer preserving zombie, NULL status
#   3. 25 repeated fork()+waitpid() cycles recycling finite 15 user slots cleanly
#   4. 4-level orphaned blocked-parent tree (P exits -> C reparented to 0 -> G exits -> C wakes & reaps G)
#   5. Final process table contains zero leaked user/zombie processes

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

if run_qemu_test "exp08b3_waitdemo" "$BUILD_DIR/myos_exp08b3_waitdemo.img"; then
    log="${BUILD_DIR}/serial_exp08b3_waitdemo.log"
    if require_line "$log" "waitdemo: step1 pid=2 exit=17 ok" && \
       require_line "$log" "waitdemo: multi_order_efault ok" && \
       require_line "$log" "waitdemo: reuse_cycles=25 ok" && \
       require_line "$log" "waitdemo child: waiting on grandchild" && \
       require_line "$log" "waitdemo parent: exiting before C and G" && \
       require_line "$log" "waitdemo grandchild: exiting status=23" && \
       require_line "$log" "waitdemo child: reaped grandchild ppid=0 ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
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
