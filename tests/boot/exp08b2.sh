#!/bin/bash
# MyOS Experiment 8b.2 Exec Foundation QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. execdemo starts as PID 1, verifies negative exec() cases preserve caller
#      memory and state, then calls exec("exec_target")
#   2. exec_target executes with clean .bss, fresh .data, updated name, and
#      unchanged PID 1, then exits 0
#   3. execdemo never executes post-exec code ("UNREACHABLE")
#   4. Kernel confirms 1 process created (next pid 2), kernel running, halted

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

if run_qemu_test "exp08b2_execdemo" "$BUILD_DIR/myos_exp08b2_execdemo.img"; then
    log="${BUILD_DIR}/serial_exp08b2_execdemo.log"
    if require_line "$log" "execdemo: pid=1 ppid=0" && \
       require_line "$log" "execdemo: neg_checks=ok" && \
       require_line "$log" "execdemo: calling exec(exec_target)" && \
       require_line "$log" "exec_target: pid=1 ppid=0 name=exec_target bss=ok data=ok" && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Processes created: 1 (next pid 2)" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -q "UNREACHABLE" && \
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
