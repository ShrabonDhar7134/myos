#!/bin/bash
# MyOS Experiment 4a Protected Mode Tests
# Runs QEMU headless with TEST_BUILD images, checks serial output byte-for-byte
# against golden files in tests/boot/golden/ using cmp, and verifies exit status (33 or 35).

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
GOLDEN_DIR="${GOLDEN_DIR:-tests/boot/golden}"
QEMU="${QEMU:-qemu-system-i386}"
DEBUG_EXIT_PORT="${DEBUG_EXIT_PORT:-0xf4}"
TIMEOUT=15

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
NC='\033[0m'

# Expected exit codes (from isa-debug-exit: (value << 1) | 1)
# 0x10 -> 33 = PASS
# 0x11 -> 35 = FAIL
PASS_EXIT=33
FAIL_EXIT=35

passed=0
failed=0

run_test() {
    local test_name="$1"
    local image="$2"
    local expected_exit="$3"
    local drive_type="${4:-hdd}"  # hdd or fda
    local golden_file="${GOLDEN_DIR}/${test_name}.txt"

    echo -n "Test: $test_name ... "

    # Only exit status 33 (PASS) or 35 (FAIL) are accepted; never 124/137
    if [ "$expected_exit" -ne "$PASS_EXIT" ] && [ "$expected_exit" -ne "$FAIL_EXIT" ]; then
        echo -e "${RED}FAIL${NC} (invalid expected_exit=$expected_exit; only 33 or 35 allowed)"
        failed=$((failed + 1))
        return
    fi

    if [ ! -f "$image" ]; then
        echo -e "${RED}FAIL${NC} (image not found: $image)"
        failed=$((failed + 1))
        return
    fi

    if [ ! -f "$golden_file" ]; then
        echo -e "${RED}FAIL${NC} (golden file not found: $golden_file)"
        failed=$((failed + 1))
        return
    fi

    local serial_log="${BUILD_DIR}/serial_${test_name}.log"
    local qemu_err="${BUILD_DIR}/qemu_${test_name}.err"
    rm -f "$serial_log" "$qemu_err"

    # Build QEMU drive arguments based on drive type
    local drive_args=()
    if [ "$drive_type" = "fda" ]; then
        drive_args=(-fda "$image")
    else
        drive_args=(-drive "format=raw,file=$image,if=ide,index=0")
    fi

    set +e
    timeout --kill-after=2 --signal=TERM "$TIMEOUT" "$QEMU" \
        "${drive_args[@]}" \
        -display none \
        -serial file:"$serial_log" \
        -device isa-debug-exit,iobase="$DEBUG_EXIT_PORT",iosize=0x01 \
        -no-reboot \
        -no-shutdown \
        2>"$qemu_err"
    local qemu_rc=$?
    set -e

    # Check exit code (must be exact 33 or 35; 124/137 timeouts always fail)
    if [ "$qemu_rc" -ne "$expected_exit" ]; then
        echo -e "${RED}FAIL${NC} (exit=$qemu_rc, expected=$expected_exit)"
        if [ -s "$qemu_err" ]; then
            echo "  QEMU stderr:"
            cat "$qemu_err" | sed 's/^/  /'
        fi
        failed=$((failed + 1))
        return
    fi

    # Check serial log exists
    if [ ! -f "$serial_log" ]; then
        echo -e "${RED}FAIL${NC} (serial log missing)"
        failed=$((failed + 1))
        return
    fi

    # Check serial log matches golden file byte-for-byte
    if ! cmp -s "$serial_log" "$golden_file"; then
        echo -e "${RED}FAIL${NC} (serial output mismatch)"
        echo "  Expected (golden):"
        xxd "$golden_file" | sed 's/^/    /'
        echo "  Actual:"
        xxd "$serial_log" | sed 's/^/    /'
        echo "  Diff:"
        diff -u <(xxd "$golden_file") <(xxd "$serial_log") | sed 's/^/    /' || true
        failed=$((failed + 1))
        return
    fi

    echo -e "${GREEN}PASS${NC}"
    passed=$((passed + 1))
}

echo "=== MyOS Experiment 4a Protected Mode Tests ==="
echo

# Test 1: Hard disk boot (drive 0x80, E820 ok, A20 on, PM active)
run_test "exp04_hdd" \
    "$BUILD_DIR/myos_exp04_test.img" \
    "$PASS_EXIT" \
    "hdd"

# Test 2: Floppy boot (-fda, drive 0x00, proves CHS 16-sector read works)
run_test "exp04_floppy" \
    "$BUILD_DIR/myos_exp04_test.img" \
    "$PASS_EXIT" \
    "fda"

# Test 3: Forced A20 disable before check -> verifies A20 enable path runs
run_test "exp04_a20_forced" \
    "$BUILD_DIR/myos_exp04_a20_forced.img" \
    "$PASS_EXIT" \
    "hdd"

# Test 4: Forced E820 failure -> expects "E820 failed" and exit 35
run_test "exp04_no_e820" \
    "$BUILD_DIR/myos_exp04_no_e820.img" \
    "$FAIL_EXIT" \
    "hdd"

# Test 5: Forced A20 check failure -> expects "A20 failed" and exit 35
run_test "exp04_a20_fail" \
    "$BUILD_DIR/myos_exp04_a20_fail.img" \
    "$FAIL_EXIT" \
    "hdd"

echo
echo "=== Summary ==="
echo -e "Passed: ${GREEN}$passed${NC}"
echo -e "Failed: ${RED}$failed${NC}"

if [ $failed -eq 0 ]; then
    echo -e "${GREEN}All tests passed!${NC}"
    exit 0
else
    echo -e "${RED}Some tests failed!${NC}"
    exit 1
fi
