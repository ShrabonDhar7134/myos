#!/bin/bash
# MyOS Smoke Test
# Runs QEMU headless with a given boot image, checks serial log is exactly "M",
# and verifies QEMU exit status via isa-debug-exit.
#
# Usage: smoke.sh <image> <expected_exit_status>
#   expected_exit_status: 33 (PASS), 35 (FAIL), 124 (HANG), other (ERROR)
#
# Required environment variables:
#   QEMU              - path to qemu-system-i386
#   DEBUG_EXIT_PORT   - I/O port for isa-debug-exit (e.g., 0xf4)

set -euo pipefail

IMAGE="${1:?missing image argument}"
EXPECTED_EXIT="${2:?missing expected exit status argument}"

: "${QEMU:?ERROR: QEMU environment variable not set}"
: "${DEBUG_EXIT_PORT:?ERROR: DEBUG_EXIT_PORT environment variable not set}"

SERIAL_LOG="build/serial.log"
QEMU_ERR_LOG="build/qemu.stderr"
TIMEOUT=10

if [ ! -f "${IMAGE}" ]; then
    echo "FAIL: Boot image not found: ${IMAGE}"
    exit 1
fi

# Check if image is locked by another process (e.g., QEMU from make debug)
if lsof "${IMAGE}" >/dev/null 2>&1; then
    echo "FAIL: Boot image ${IMAGE} is locked by another process (is make debug running?)"
    exit 1
fi

# Clean previous logs
rm -f "${SERIAL_LOG}" "${QEMU_ERR_LOG}"

# Run QEMU headless with debug exit
# -device isa-debug-exit,iobase=DEBUG_EXIT_PORT,iosize=0x01 returns exit status = (value << 1) | 1
set +e
timeout --kill-after=2 --signal=TERM "${TIMEOUT}" "${QEMU}" \
    -drive format=raw,file="${IMAGE}" \
    -display none \
    -serial file:"${SERIAL_LOG}" \
    -device isa-debug-exit,iobase="${DEBUG_EXIT_PORT}",iosize=0x01 \
    -no-reboot \
    -no-shutdown \
    2>"${QEMU_ERR_LOG}"
qemu_rc=$?
set -e

# Check serial log is EXACTLY "M" (byte 0x4D, no newline, nothing else)
if [ ! -f "${SERIAL_LOG}" ]; then
    echo "FAIL: Serial log not found (QEMU may have failed before booting)"
    if [ -s "${QEMU_ERR_LOG}" ]; then
        echo "--- QEMU stderr ---"
        cat "${QEMU_ERR_LOG}"
    fi
    exit 1
fi

serial_content=$(xxd -p "${SERIAL_LOG}" | tr -d '\n')
if [ "${serial_content}" != "4d" ]; then
    echo "FAIL: Serial log is not exactly 'M' (0x4D). Got: ${serial_content}"
    echo "Serial log contents:"
    xxd "${SERIAL_LOG}"
    if [ -s "${QEMU_ERR_LOG}" ]; then
        echo "--- QEMU stderr ---"
        cat "${QEMU_ERR_LOG}"
    fi
    exit 1
fi

# Check QEMU exit status
case "${qemu_rc}" in
    33)  # (0x10 << 1) | 1 = PASS
        if [ "${EXPECTED_EXIT}" -eq 33 ]; then
            echo "PASS"
            exit 0
        else
            echo "FAIL: Expected exit ${EXPECTED_EXIT}, got PASS (33)"
            if [ -s "${QEMU_ERR_LOG}" ]; then
                echo "--- QEMU stderr ---"
                cat "${QEMU_ERR_LOG}"
            fi
            exit 1
        fi
        ;;
    35)  # (0x11 << 1) | 1 = FAIL
        if [ "${EXPECTED_EXIT}" -eq 35 ]; then
            echo "FAIL (expected)"  # This is the negative test passing
            exit 0
        else
            echo "FAIL: Expected exit ${EXPECTED_EXIT}, got FAIL (35)"
            if [ -s "${QEMU_ERR_LOG}" ]; then
                echo "--- QEMU stderr ---"
                cat "${QEMU_ERR_LOG}"
            fi
            exit 1
        fi
        ;;
    124) # timeout
        if [ "${EXPECTED_EXIT}" -eq 124 ]; then
            echo "HANG (expected)"
            exit 0
        else
            echo "FAIL: QEMU timed out after ${TIMEOUT}s (HANG)"
            if [ -s "${QEMU_ERR_LOG}" ]; then
                echo "--- QEMU stderr ---"
                cat "${QEMU_ERR_LOG}"
            fi
            exit 1
        fi
        ;;
    137) # killed (SIGKILL from timeout --kill-after)
        if [ "${EXPECTED_EXIT}" -eq 124 ]; then
            echo "HANG (expected)"
            exit 0
        else
            echo "FAIL: QEMU was killed (HANG)"
            if [ -s "${QEMU_ERR_LOG}" ]; then
                echo "--- QEMU stderr ---"
                cat "${QEMU_ERR_LOG}"
            fi
            exit 1
        fi
        ;;
    *)
        echo "FAIL: QEMU exited with unexpected status ${qemu_rc} (expected ${EXPECTED_EXIT})"
        if [ -s "${QEMU_ERR_LOG}" ]; then
            echo "--- QEMU stderr ---"
            cat "${QEMU_ERR_LOG}"
        fi
        exit 1
        ;;
esac
