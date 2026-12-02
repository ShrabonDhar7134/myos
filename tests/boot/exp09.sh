#!/bin/bash
# MyOS Experiment 9 Timer-Driven Preemptive Scheduling QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. exp09_preempt: two CPU-bound workers without yield()/sleep()/waitpid()
#      interleave via timer preemption, preserve GPRs/flags/user stack, emit
#      RUNNING -> READY [PREEMPT] trace events, and exit cleanly
#   2. exp09_mix: preemption + sleeper, sole sleeper idle sti;hlt, fork/wait/exec
#      regression, and watchdog enforcement (USER_STATUS_WATCHDOG = 0x200)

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

verify_preempt_interleaving() {
    local serial_log="$1"
    tr -d '\r' < "$serial_log" | awk '
        $0 == "worker pid=1 phase=1" { p1_1 = NR }
        $0 == "worker pid=1 phase=3" { p1_3 = NR }
        $0 == "worker pid=2 phase=1" { p2_1 = NR }
        $0 == "worker pid=2 phase=3" { p2_3 = NR }
        END {
            if (!(p1_1 > 0 && p1_3 > p1_1 && p2_1 > 0 && p2_3 > p2_1)) {
                exit 1
            }
            if (!(p2_1 < p1_3 && p1_1 < p2_3)) {
                exit 2
            }
        }
    '
}

if run_qemu_test "exp09_preempt" "$BUILD_DIR/myos_exp09_preempt.img"; then
    log="${BUILD_DIR}/serial_exp09_preempt.log"
    if require_line "$log" "worker pid=1 phase=1" && \
       require_line "$log" "worker pid=1 phase=2" && \
       require_line "$log" "worker pid=1 phase=3" && \
       require_line "$log" "worker pid=2 phase=1" && \
       require_line "$log" "worker pid=2 phase=2" && \
       require_line "$log" "worker pid=2 phase=3" && \
       require_line "$log" "worker pid=1 regs_stack ok" && \
       require_line "$log" "worker pid=2 regs_stack ok" && \
       verify_preempt_interleaving "$log" && \
       tr -d '\r' < "$log" | grep -Eq '^#[0-9]+ pid=1 RUNNING -> READY \(PREEMPT\)$' && \
       require_line "$log" "0    0    RUNNING  kernel" && \
       require_line "$log" "Kernel halted." && \
       ! tr -d '\r' < "$log" | grep -Eq '^[1-9][0-9]*[[:space:]]'; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (preemption/interleaving/trace check failed)"
        failed=$((failed + 1))
    fi
fi

if run_qemu_test "exp09_mix" "$BUILD_DIR/myos_exp09_mix.img"; then
    log="${BUILD_DIR}/serial_exp09_mix.log"
    if require_line "$log" "sleeper: awake" && \
       require_line "$log" "worker pid=2 regs_stack ok" && \
       require_line "$log" "exp09_mix: sleep_plus_worker ok" && \
       require_line "$log" "exp09_mix: idle_hlt ok" && \
       require_line "$log" "preempt_mix: child1 ok" && \
       require_line "$log" "preempt_mix: fork_wait_exec ok" && \
       require_line "$log" "exp09_mix: fork_wait_exec ok" && \
       require_line "$log" "USER KILLED: CPU time limit exceeded" && \
       require_line "$log" "exp09_mix: watchdog status=0x200 ok" && \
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
