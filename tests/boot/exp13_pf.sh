#!/bin/bash
# MyOS Experiment 13 M2.3 Page-Fault & CR0.WP Verification QEMU + Production Symbol Tests
# Runs QEMU headless with -m 128M, checks QEMU 8.2.x version, verifies:
#   1. exp13_pf: allowlist rejection, Ring-0 CR0.WP fault+recovery, Ring-3 not-present
#      and supervisor-only #PF handling, PTE restoration/readback, and pinned-zombie reaping
#   2. production build/kernel.elf has zero M2.3 test-only symbols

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

require_line() {
    local serial_log="$1"
    local expected="$2"
    if ! tr -d '\r' < "$serial_log" | grep -Fxq "$expected"; then
        echo -e "${RED}FAIL${NC} (missing line: '$expected')"
        return 1
    fi
    return 0
}

require_regex() {
    local serial_log="$1"
    local pattern="$2"
    if ! tr -d '\r' < "$serial_log" | grep -Eq "$pattern"; then
        echo -e "${RED}FAIL${NC} (missing pattern: '$pattern')"
        return 1
    fi
    return 0
}

echo -n "Test: exp13_pf ... "
image="${BUILD_DIR}/myos_exp13_pf.img"
serial_log="${BUILD_DIR}/serial_exp13_pf.log"
qemu_err="${BUILD_DIR}/qemu_exp13_pf.err"
rm -f "$serial_log" "$qemu_err"

if [ ! -f "$image" ]; then
    echo -e "${RED}FAIL${NC} (image not found: $image)"
    failed=$((failed + 1))
else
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
    qemu_rc=$?
    set -e

    if [ "$qemu_rc" -ne "$PASS_EXIT" ]; then
        echo -e "${RED}FAIL${NC} (exit=$qemu_rc, expected=$PASS_EXIT)"
        if [ -s "$qemu_err" ]; then
            sed 's/^/  /' "$qemu_err"
        fi
        failed=$((failed + 1))
    elif [ ! -f "$serial_log" ]; then
        echo -e "${RED}FAIL${NC} (serial log missing)"
        failed=$((failed + 1))
    elif ! tr -d '\r' < "$serial_log" | grep -Eq "PANIC|FAIL:" && \
         require_line "$serial_log" "exp13_pf allowlist: ok" && \
         require_regex "$serial_log" "^exp13_pf ring0_wp: cr2=0x[0-9a-f]+ eip=0x[0-9a-f]+ err=0x00000003 recovered=1 pte=0x[0-9a-f]+->0x[0-9a-f]+->0x[0-9a-f]+ ok$" && \
         require_regex "$serial_log" "^exp13_pf rodata_wp: cr2=0x[0-9a-f]+ eip=0x[0-9a-f]+ err=0x00000003 recovered=1 val=0x524f5750 ok$" && \
         require_regex "$serial_log" "^exp13_pf ring3_np runnable: fault=\\(pid=1,slot=1\\) sib=\\(pid=2,slot=2\\)$" && \
         require_regex "$serial_log" "^exp13_pf ring3_np: pid=1 slot=1 cr2=0x[0-9a-f]+ err=0x00000006 status=0x010e sib_pid=2 sib_slot=2 sib_status=0 pte=0x[0-9a-f]+->0x[0-9a-f]+->0x[0-9a-f]+ ok$" && \
         require_regex "$serial_log" "^exp13_pf ring3_sup runnable: fault=\\(pid=3,slot=1\\) sib=\\(pid=4,slot=2\\)$" && \
         require_regex "$serial_log" "^exp13_pf ring3_sup: pid=3 slot=1 cr2=0x[0-9a-f]+ err=0x00000007 status=0x010e sib_pid=4 sib_slot=2 sib_status=0 pte=0x[0-9a-f]+->0x[0-9a-f]+->0x[0-9a-f]+ ok$" && \
         require_line "$serial_log" "Hello from ring 3!" && \
         require_line "$serial_log" "user: ticks advancing" && \
         require_line "$serial_log" "exp13_pf: ALL PASS" && \
         require_line "$serial_log" "0    0    RUNNING  kernel" && \
         require_line "$serial_log" "Kernel halted."; then
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    else
        echo -e "${RED}FAIL${NC} (output validation failed)"
        tr -d '\r' < "$serial_log" | tail -n 30 | sed 's/^/  /'
        failed=$((failed + 1))
    fi
fi

echo -n "Test: exp13_pf_prod_symbols ... "
prod_elf="${BUILD_DIR}/kernel.elf"
if [ ! -f "$prod_elf" ]; then
    echo -e "${RED}FAIL${NC} (production kernel ELF not found: $prod_elf)"
    failed=$((failed + 1))
else
    forbidden_syms="wp_probe_page|wp_probe_write|wp_probe_fault_site|wp_probe_resume_site|s_rodata_wp_probe|exp13_run_rodata_wp_probe|paging_test_va_allowed|paging_test_read_pte|paging_test_modify_pte|paging_test_restore_pte|pf_test_reset_telemetry|pf_test_arm_ring0_wp|pf_test_disarm_ring0_wp|pf_test_get_ring0_telemetry|pf_test_get_user_telemetry|user_pf_probe_image|sched_set_keep_zombie"
    if nm -n "$prod_elf" | grep -Eq "$forbidden_syms"; then
        echo -e "${RED}FAIL${NC} (test-only symbols found in production $prod_elf)"
        nm -n "$prod_elf" | grep -E "$forbidden_syms" | sed 's/^/  /'
        failed=$((failed + 1))
    else
        echo -e "${GREEN}PASS${NC}"
        passed=$((passed + 1))
    fi
fi

echo "Exp13 M2.3 results: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
