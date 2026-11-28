#!/bin/bash
# MyOS Smoke Test
# Runs QEMU headless, checks serial log for marker 'M'.
# QEMU is terminated via isa-debug-exit (attempted) or timeout.

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
IMAGE="${BUILD_DIR}/os.img"
SERIAL_LOG="${BUILD_DIR}/serial.log"
QEMU="qemu-system-i386"
TIMEOUT=10

# Clean previous logs
rm -f "${SERIAL_LOG}"

# Run QEMU headless with debug exit
# -device isa-debug-exit,iobase=0x501,iosize=0x02 attempts to exit on port write
# Use || true to prevent set -e from exiting on timeout (124) or other non-zero
timeout "${TIMEOUT}" "${QEMU}" \
    -drive format=raw,file="${IMAGE}" \
    -display none \
    -serial file:"${SERIAL_LOG}" \
    -device isa-debug-exit,iobase=0x501,iosize=0x02 \
    -no-reboot \
    -no-shutdown \
    2>/dev/null || true

# Check serial log for marker 'M'
if [ ! -f "${SERIAL_LOG}" ]; then
    echo "FAIL: Serial log not found"
    exit 1
fi

if grep -q "M" "${SERIAL_LOG}"; then
    echo "PASS"
    exit 0
else
    echo "FAIL: Marker 'M' not found in serial log"
    echo "Serial log contents:"
    cat "${SERIAL_LOG}" | xxd
    exit 1
fi