#!/bin/bash
# MyOS Experiment 8a Scheduler Core QEMU Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. exp08a_yield (deterministic slot-order round-robin golden)
#   2. exp08a_sleep_yield (timing-independent sleeper state-trace template)
#   3. exp08a_stack_canary (canary smashed while BLOCKED -> PANIC at dispatch)
#   4. exp08a_suite (hostile suite with evil_fpu #NM and evil_sse #UD, KVM)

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

    local eip_cli eip_out eip_seg eip_kmem eip_edge eip_int21 eip_div0 eip_stack eip_fpu eip_sse
    eip_cli=$(resolve_fault_eip "${USER_BUILD}/evil_cli.elf")
    eip_out=$(resolve_fault_eip "${USER_BUILD}/evil_out.elf")
    eip_seg=$(resolve_fault_eip "${USER_BUILD}/evil_seg.elf")
    eip_kmem=$(resolve_fault_eip "${USER_BUILD}/evil_kmem.elf")
    eip_edge=$(resolve_fault_eip "${USER_BUILD}/evil_edge.elf")
    eip_int21=$(resolve_fault_eip "${USER_BUILD}/evil_int21.elf")
    eip_div0=$(resolve_fault_eip "${USER_BUILD}/evil_div0.elf")
    eip_stack=$(resolve_fault_eip "${USER_BUILD}/evil_stack.elf")
    eip_fpu=$(resolve_fault_eip "${USER_BUILD}/evil_fpu.elf")
    eip_sse=$(resolve_fault_eip "${USER_BUILD}/evil_sse.elf")

    sed \
        -e "s/@EIP_EVIL_CLI@/${eip_cli}/g" \
        -e "s/@EIP_EVIL_OUT@/${eip_out}/g" \
        -e "s/@EIP_EVIL_SEG@/${eip_seg}/g" \
        -e "s/@EIP_EVIL_KMEM@/${eip_kmem}/g" \
        -e "s/@EIP_EVIL_EDGE@/${eip_edge}/g" \
        -e "s/@EIP_EVIL_INT21@/${eip_int21}/g" \
        -e "s/@EIP_EVIL_DIV0@/${eip_div0}/g" \
        -e "s/@EIP_EVIL_STACK@/${eip_stack}/g" \
        -e "s/@EIP_EVIL_FPU@/${eip_fpu}/g" \
        -e "s/@EIP_EVIL_SSE@/${eip_sse}/g" \
        "$tmpl" > "$out_file"
}

expand_kstack_template() {
    local tmpl="$1"
    local out_file="$2"
    local kstack_line

    kstack_line=$(awk '/PANIC\("kernel stack overflow detected/ { print NR; exit }' kernel/core/pcb.c)
    if [ -z "$kstack_line" ]; then
        echo "ERROR: could not find kstack PANIC line in kernel/core/pcb.c" >&2
        return 1
    fi

    sed -e "s/@KSTACK_PANIC_LINE@/${kstack_line}/g" "$tmpl" > "$out_file"
}

expand_sleep_yield_template() {
    local serial_log="$1"
    local tmpl="$2"
    local out_file="$3"

    mapfile -t seqs < <(awk '/^#[0-9]+ pid=1 / { sub(/^#/, "", $1); print $1 }' "$serial_log")
    if [ "${#seqs[@]}" -ne 8 ]; then
        echo "ERROR: expected 8 state-trace entries for pid 1 in $serial_log, got ${#seqs[@]}" >&2
        return 1
    fi

    local prev=0
    for s in "${seqs[@]}"; do
        if [ "$s" -le "$prev" ]; then
            echo "ERROR: trace sequence numbers not strictly increasing (${seqs[*]})" >&2
            return 1
        fi
        prev="$s"
    done

    sed \
        -e "s/@SEQ1@/${seqs[0]}/g" \
        -e "s/@SEQ2@/${seqs[1]}/g" \
        -e "s/@SEQ3@/${seqs[2]}/g" \
        -e "s/@SEQ4@/${seqs[3]}/g" \
        -e "s/@SEQ5@/${seqs[4]}/g" \
        -e "s/@SEQ6@/${seqs[5]}/g" \
        -e "s/@SEQ7@/${seqs[6]}/g" \
        -e "s/@SEQ8@/${seqs[7]}/g" \
        "$tmpl" > "$out_file"
}

run_qemu_capture() {
    local test_name="$1"
    local image="$2"
    local expected_exit="$3"
    local extra_qemu_arg="${4:-}"

    if [ "$expected_exit" -ne "$PASS_EXIT" ] && [ "$expected_exit" -ne "$FAIL_EXIT" ]; then
        echo -e "${RED}FAIL${NC} (invalid expected_exit=$expected_exit)"
        return 1
    fi

    if [ ! -f "$image" ]; then
        echo -e "${RED}FAIL${NC} (image not found: $image)"
        return 1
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
        return 1
    fi

    if [ ! -f "$serial_log" ]; then
        echo -e "${RED}FAIL${NC} (serial log missing)"
        return 1
    fi

    return 0
}

run_test() {
    local test_name="$1"
    local image="$2"
    local expected_exit="$3"
    local expected_file="$4"
    local extra_qemu_arg="${5:-}"

    echo -n "Test: $test_name ... "

    if [ ! -f "$expected_file" ]; then
        echo -e "${RED}FAIL${NC} (expected output file not found: $expected_file)"
        failed=$((failed + 1))
        return
    fi

    if ! run_qemu_capture "$test_name" "$image" "$expected_exit" "$extra_qemu_arg"; then
        failed=$((failed + 1))
        return
    fi

    local serial_log="${BUILD_DIR}/serial_${test_name}.log"
    if ! cmp -s "$serial_log" "$expected_file"; then
        echo -e "${RED}FAIL${NC} (serial output mismatch)"
        diff -u <(xxd "$expected_file") <(xxd "$serial_log") | head -n 40 | sed 's/^/    /' || true
        failed=$((failed + 1))
        return
    fi

    echo -e "${GREEN}PASS${NC}"
    passed=$((passed + 1))
}

run_sleep_yield_test() {
    local test_name="exp08a_sleep_yield"
    local image="$BUILD_DIR/myos_exp08a_sleep_yield.img"
    local tmpl="${TEMPLATE_DIR}/exp08a_sleep_yield.tmpl"
    local expected_file="${BUILD_DIR}/expected_exp08a_sleep_yield.txt"

    echo -n "Test: $test_name ... "

    if [ ! -f "$tmpl" ]; then
        echo -e "${RED}FAIL${NC} (template not found: $tmpl)"
        failed=$((failed + 1))
        return
    fi

    if ! run_qemu_capture "$test_name" "$image" "$PASS_EXIT" ""; then
        failed=$((failed + 1))
        return
    fi

    local serial_log="${BUILD_DIR}/serial_${test_name}.log"
    if ! expand_sleep_yield_template "$serial_log" "$tmpl" "$expected_file"; then
        echo -e "${RED}FAIL${NC} (state trace sequence mismatch)"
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

echo "=== MyOS Experiment 8a Scheduler Core Tests ==="
echo "QEMU: $qemu_ver"
echo

run_test "exp08a_yield" \
    "$BUILD_DIR/myos_exp08a_yield.img" \
    "$PASS_EXIT" \
    "${GOLDEN_DIR}/exp08a_yield.txt"

run_sleep_yield_test

expand_kstack_template \
    "${TEMPLATE_DIR}/exp08a_stack_canary.tmpl" \
    "${BUILD_DIR}/expected_exp08a_stack_canary.txt"

run_test "exp08a_stack_canary" \
    "$BUILD_DIR/myos_exp08a_stack_canary.img" \
    "$FAIL_EXIT" \
    "${BUILD_DIR}/expected_exp08a_stack_canary.txt"

if [ ! -r /dev/kvm ] || [ ! -w /dev/kvm ]; then
    echo -e "${RED}ERROR: /dev/kvm is required for exp08a_suite (QEMU TCG omits 32-bit DS/SS segment-limit checks)${NC}" >&2
    exit 1
fi

expand_suite_template \
    "${TEMPLATE_DIR}/exp08a_suite.tmpl" \
    "${BUILD_DIR}/expected_exp08a_suite.txt"

run_test "exp08a_suite" \
    "$BUILD_DIR/myos_exp08a_suite.img" \
    "$PASS_EXIT" \
    "${BUILD_DIR}/expected_exp08a_suite.txt" \
    "-enable-kvm"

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
