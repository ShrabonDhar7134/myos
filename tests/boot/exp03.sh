#!/bin/bash
# MyOS Experiment 3 Bootloader Tests
# Runs QEMU headless with TEST_BUILD images, checks serial output and exit status
# Golden files in tests/boot/golden/ contain exact expected serial output (with \r\n)

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
GOLDEN_DIR="${GOLDEN_DIR:-tests/boot/golden}"
QEMU="${QEMU:-qemu-system-i386}"
DEBUG_EXIT_PORT="${DEBUG_EXIT_PORT:-0xf4}"
TIMEOUT=15

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'

# Expected exit codes (from isa-debug-exit: (value << 1) | 1)
# 0x10 -> 33 = PASS
# 0x11 -> 35 = FAIL
# 124 = timeout
# 137 = killed

PASS_EXIT=33
FAIL_EXIT=35

passed=0
failed=0

run_test() {
    local test_name="$1"
    local image="$2"
    local expected_exit="$3"
    local expect_drive="$4"
    local drive_type="${5:-hdd}"  # hdd or fda
    local golden_file="${GOLDEN_DIR}/${test_name}.txt"

    echo -n "Test: $test_name ... "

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

    # Check exit code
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

    # Check serial log matches golden file exactly (byte-exact)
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

    # Verify boot drive if specified
    if [ -n "$expect_drive" ]; then
        if ! grep -Fq "Boot drv: 0x$expect_drive" "$serial_log"; then
            echo -e "${RED}FAIL${NC} (boot drive mismatch, expected 0x$expect_drive)"
            echo "  Serial output:"
            cat "$serial_log" | sed 's/^/  /'
            failed=$((failed + 1))
            return
        fi
    fi

    echo -e "${GREEN}PASS${NC}"
    passed=$((passed + 1))
}

echo "=== MyOS Experiment 3 Bootloader Tests ==="
echo

# Test 1: Hard disk boot (drive 0x80 - BIOS standard for first hard disk)
run_test "hdd_boot" \
    "$BUILD_DIR/myos_test.img" \
    "$PASS_EXIT" \
    "80" \
    "hdd"

# Test 2: Floppy boot (drive 0x00 - BIOS standard for floppy A:)
run_test "floppy_boot" \
    "$BUILD_DIR/myos_test.img" \
    "$PASS_EXIT" \
    "00" \
    "fda"

# Test 3: Missing stage 2 (zeros after stage 1)
run_test "missing_stage2" \
    "$BUILD_DIR/myos_nostage2.img" \
    "$FAIL_EXIT" \
    "" \
    "hdd"

# Test 4: Bad magic in stage 2
run_test "bad_magic" \
    "$BUILD_DIR/myos_badmagic.img" \
    "$FAIL_EXIT" \
    "" \
    "hdd"

# Test 5: Forced disk error retry test (patches INT 13h to force errors)
# Verifies exactly 3 retry dots are printed before disk error
# Uses drive 0x80 (first HDD) with forced error to trigger retry logic
run_test "retry_test" \
    "$BUILD_DIR/myos_retry.img" \
    "$FAIL_EXIT" \
    "80" \
    "hdd" \
    "MyOS v0.1" \
    "Boot drv: 0x80" \
    "Disk err: 0x" \
    "..."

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
