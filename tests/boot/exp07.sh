#!/bin/bash
# MyOS Experiment 7 Process State Machine QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, expands templates
# for exp07_suite, exp07_illegal, exp07_invariant, and exp07_reap_running,
# compares serial output byte-for-byte with cmp -s, and verifies isa-debug-exit
# status (33 = PASS, 35 = expected FAIL).

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
USER_BUILD="${USER_BUILD:-${BUILD_DIR}/user}"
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

resolve_fault_eip() {
    local elf="$1"
    local hex

    if [ ! -f "$elf" ]; then
        echo "ERROR: missing ELF for fault_site lookup: $elf" >&2
        return 1
    fi

    hex=$("$NM" "$elf" | awk '$3 == "fault_site" { print $1; exit }')
    if [ -z "$hex" ]; then
        echo "ERROR: missing fault_site symbol in $elf" >&2
        return 1
    fi

    printf "0x%08x" $((16#$hex))
}

expand_suite_template() {
    local tmpl="$1"
    local out_file="$2"

    local eip_cli eip_out eip_seg eip_kmem eip_edge eip_int21 eip_div0 eip_stack
    eip_cli=$(resolve_fault_eip "${USER_BUILD}/evil_cli.elf")
    eip_out=$(resolve_fault_eip "${USER_BUILD}/evil_out.elf")
    eip_seg=$(resolve_fault_eip "${USER_BUILD}/evil_seg.elf")
    eip_kmem=$(resolve_fault_eip "${USER_BUILD}/evil_kmem.elf")
    eip_edge=$(resolve_fault_eip "${USER_BUILD}/evil_edge.elf")
    eip_int21=$(resolve_fault_eip "${USER_BUILD}/evil_int21.elf")
    eip_div0=$(resolve_fault_eip "${USER_BUILD}/evil_div0.elf")
    eip_stack=$(resolve_fault_eip "${USER_BUILD}/evil_stack.elf")

    sed \
        -e "s/@EIP_EVIL_CLI@/${eip_cli}/g" \
        -e "s/@EIP_EVIL_OUT@/${eip_out}/g" \
        -e "s/@EIP_EVIL_SEG@/${eip_seg}/g" \
        -e "s/@EIP_EVIL_KMEM@/${eip_kmem}/g" \
        -e "s/@EIP_EVIL_EDGE@/${eip_edge}/g" \
        -e "s/@EIP_EVIL_INT21@/${eip_int21}/g" \
        -e "s/@EIP_EVIL_DIV0@/${eip_div0}/g" \
        -e "s/@EIP_EVIL_STACK@/${eip_stack}/g" \
        "$tmpl" > "$out_file"
}

expand_pcb_panic_template() {
    local tmpl="$1"
    local out_file="$2"
    local illegal_line
    local i1_line

    illegal_line=$(awk '/if \(next < 0\)/ { f=1; next } f && /PANIC\(/ { print NR; exit }' kernel/core/pcb.c)
    if [ -z "$illegal_line" ]; then
        echo "ERROR: could not find illegal transition PANIC line in kernel/core/pcb.c" >&2
        return 1
    fi

    i1_line=$(awk '/PANIC\("invariant I1 violated:/ { print NR; exit }' kernel/core/pcb.c)
    if [ -z "$i1_line" ]; then
        echo "ERROR: could not find invariant I1 PANIC line in kernel/core/pcb.c" >&2
        return 1
    fi

    sed \
        -e "s/@ILLEGAL_PANIC_LINE@/${illegal_line}/g" \
        -e "s/@INVARIANT_I1_LINE@/${i1_line}/g" \
        "$tmpl" > "$out_file"
}

run_test() {
    local test_name="$1"
    local image="$2"
    local expected_exit="$3"
    local expected_file="$4"
    local extra_qemu_arg="${5:-}"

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

    local qemu_args=(
        -m 128M
        -drive "format=raw,file=$image,if=ide,index=0"
        -display none
        -serial "file:$serial_log"
        -device "isa-debug-exit,iobase=$DEBUG_EXIT_PORT,iosize=0x01"
        -no-reboot
        -no-shutdown
    )
    if [ -n "$extra_qemu_arg" ]; then
        qemu_args+=("$extra_qemu_arg")
    fi

    set +e
    timeout --kill-after=2 --signal=TERM "$TIMEOUT" "$QEMU" \
        "${qemu_args[@]}" \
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

echo "=== MyOS Experiment 7 Process State Machine Tests ==="
echo "QEMU: $qemu_ver"
echo

run_test "exp07_kernel" \
    "$BUILD_DIR/myos_exp04b_test.img" \
    "$PASS_EXIT" \
    "${GOLDEN_DIR}/exp07_kernel.txt"

if [ ! -r /dev/kvm ] || [ ! -w /dev/kvm ]; then
    echo -e "${RED}ERROR: /dev/kvm is required for exp07_suite (QEMU TCG omits 32-bit DS/SS segment-limit checks)${NC}" >&2
    exit 1
fi

expand_suite_template \
    "${TEMPLATE_DIR}/exp07_suite.tmpl" \
    "${BUILD_DIR}/expected_exp07_suite.txt"

run_test "exp07_suite" \
    "$BUILD_DIR/myos_exp07_suite.img" \
    "$PASS_EXIT" \
    "${BUILD_DIR}/expected_exp07_suite.txt" \
    "-enable-kvm"

expand_pcb_panic_template \
    "${TEMPLATE_DIR}/exp07_illegal.tmpl" \
    "${BUILD_DIR}/expected_exp07_illegal.txt"

run_test "exp07_illegal" \
    "$BUILD_DIR/myos_exp07_illegal.img" \
    "$FAIL_EXIT" \
    "${BUILD_DIR}/expected_exp07_illegal.txt"

expand_pcb_panic_template \
    "${TEMPLATE_DIR}/exp07_invariant.tmpl" \
    "${BUILD_DIR}/expected_exp07_invariant.txt"

run_test "exp07_invariant" \
    "$BUILD_DIR/myos_exp07_invariant.img" \
    "$FAIL_EXIT" \
    "${BUILD_DIR}/expected_exp07_invariant.txt"

expand_pcb_panic_template \
    "${TEMPLATE_DIR}/exp07_reap_running.tmpl" \
    "${BUILD_DIR}/expected_exp07_reap_running.txt"

run_test "exp07_reap_running" \
    "$BUILD_DIR/myos_exp07_reap_running.img" \
    "$FAIL_EXIT" \
    "${BUILD_DIR}/expected_exp07_reap_running.txt"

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
