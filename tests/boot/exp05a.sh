#!/bin/bash
# MyOS Experiment 5a Interrupts, Exceptions, Timer & System Call Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, expands ELF-derived
# templates for exception tests (divzero, gp), compares serial output byte-for-byte
# with cmp -s, and verifies isa-debug-exit status (33 = PASS, 35 = FAIL).

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
GOLDEN_DIR="${GOLDEN_DIR:-tests/boot/golden}"
TEMPLATE_DIR="${TEMPLATE_DIR:-tests/boot/templates}"
QEMU="${QEMU:-qemu-system-i386}"
NM="${NM:-nm}"
DEBUG_EXIT_PORT="${DEBUG_EXIT_PORT:-0xf4}"
TIMEOUT=15

RED='\033[0;31m'
GREEN='\033[0;32m'
NC='\033[0m'

PASS_EXIT=33
FAIL_EXIT=35

qemu_ver=$("$QEMU" --version | head -n 1)
if [[ ! "$qemu_ver" =~ ^QEMU\ emulator\ version\ 8\.2 ]]; then
    echo -e "${RED}ERROR: Expected QEMU emulator version 8.2.x for deterministic E820 goldens, got: $qemu_ver${NC}" >&2
    exit 1
fi

passed=0
failed=0

expand_exception_template() {
    local tmpl="$1"
    local elf="$2"
    local fault_sym="$3"
    local out_file="$4"

    local eip_hex
    local stack_hex
    local kend_hex
    eip_hex=$("$NM" "$elf" | awk -v sym="$fault_sym" '$3 == sym { print $1; exit }')
    stack_hex=$("$NM" "$elf" | awk '$3 == "test_fault_stack" { print $1; exit }')
    kend_hex=$("$NM" "$elf" | awk '$3 == "kernel_end_sym" { print $1; exit }')

    if [ -z "$eip_hex" ] || [ -z "$stack_hex" ] || [ -z "$kend_hex" ]; then
        echo "ERROR: missing symbol ($fault_sym, test_fault_stack, or kernel_end_sym) in $elf" >&2
        return 1
    fi

    local eip_fmt
    local esp_fmt
    local cr3_fmt
    eip_fmt=$(printf "0x%08x" $((16#$eip_hex)))
    # Documented trapframe ESP(frame) formula:
    #   stack_top = test_fault_stack + 4096 (4 KiB aligned test stack)
    #   CPU pushes EFLAGS/CS/EIP (12B), stub pushes error_code/vector (8B),
    #   pushal records ESP right before pushal = stack_top - 20.
    esp_fmt=$(printf "0x%08x" $((16#$stack_hex + 4096 - 20)))
    # First frame allocated by PMM after [0, ALIGN_UP(kernel_end_sym)) is the kernel PD.
    cr3_fmt=$(printf "0x%08x" $(( (16#$kend_hex + 4095) & ~4095 )))

    sed -e "s/@EIP@/${eip_fmt}/g" -e "s/@ESP@/${esp_fmt}/g" -e "s/@CR3@/${cr3_fmt}/g" "$tmpl" > "$out_file"
}

run_test() {
    local test_name="$1"
    local image="$2"
    local expected_exit="$3"
    local expected_file="$4"

    echo -n "Test: $test_name ... "

    if [ "$expected_exit" -ne "$PASS_EXIT" ] && [ "$expected_exit" -ne "$FAIL_EXIT" ]; then
        echo -e "${RED}FAIL${NC} (invalid expected_exit=$expected_exit)"
        failed=$((failed + 1))
        return
    fi

    if [ ! -f "$image" ]; then
        echo -e "${RED}FAIL${NC} (image not found: $image)"
        failed=$((failed + 1))
        return
    fi

    if [ ! -f "$expected_file" ]; then
        echo -e "${RED}FAIL${NC} (expected output file not found: $expected_file)"
        failed=$((failed + 1))
        return
    fi

    local serial_log="${BUILD_DIR}/serial_${test_name}.log"
    local qemu_err="${BUILD_DIR}/qemu_${test_name}.err"
    rm -f "$serial_log" "$qemu_err"

    set +e
    timeout --kill-after=2 --signal=TERM "$TIMEOUT" "$QEMU" \
        -m 128M \
        -drive "format=raw,file=$image,if=ide,index=0" \
        -display none \
        -serial file:"$serial_log" \
        -device isa-debug-exit,iobase="$DEBUG_EXIT_PORT",iosize=0x01 \
        -no-reboot \
        -no-shutdown \
        2>"$qemu_err"
    local qemu_rc=$?
    set -e

    if [ "$qemu_rc" -ne "$expected_exit" ]; then
        echo -e "${RED}FAIL${NC} (exit=$qemu_rc, expected=$expected_exit)"
        if [ -s "$qemu_err" ]; then
            sed 's/^/  /' "$qemu_err"
        fi
        failed=$((failed + 1))
        return
    fi

    if [ ! -f "$serial_log" ]; then
        echo -e "${RED}FAIL${NC} (serial log missing)"
        failed=$((failed + 1))
        return
    fi

    if ! cmp -s "$serial_log" "$expected_file"; then
        echo -e "${RED}FAIL${NC} (serial output mismatch)"
        diff -u <(xxd "$expected_file") <(xxd "$serial_log") | head -n 40 | sed 's/^/    /' || true
        failed=$((failed + 1))
        return
    fi

    echo -e "${GREEN}PASS${NC}"
    passed=$((passed + 1))
}

echo "=== MyOS Experiment 5a Interrupt & Syscall Tests ==="
echo "QEMU: $qemu_ver"
echo

run_test "exp05a_kernel" \
    "$BUILD_DIR/myos_exp04b_test.img" \
    "$PASS_EXIT" \
    "${GOLDEN_DIR}/exp05a_kernel.txt"

expand_exception_template \
    "${TEMPLATE_DIR}/exp05a_divzero.tmpl" \
    "${BUILD_DIR}/kernel_divzero.elf" \
    "test_fault_site_div" \
    "${BUILD_DIR}/expected_exp05a_divzero.txt"

run_test "exp05a_divzero" \
    "$BUILD_DIR/myos_exp05a_divzero.img" \
    "$FAIL_EXIT" \
    "${BUILD_DIR}/expected_exp05a_divzero.txt"

expand_exception_template \
    "${TEMPLATE_DIR}/exp05a_gp.tmpl" \
    "${BUILD_DIR}/kernel_gp.elf" \
    "test_fault_site_gp" \
    "${BUILD_DIR}/expected_exp05a_gp.txt"

run_test "exp05a_gp" \
    "$BUILD_DIR/myos_exp05a_gp.img" \
    "$FAIL_EXIT" \
    "${BUILD_DIR}/expected_exp05a_gp.txt"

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
