#!/bin/bash
# Check boot sector or stage 2 binary: size and signature/magic
# Usage: check-boot-sector.sh <binary-file> [boot|stage2|stage2_stub] [expected_size]

set -euo pipefail

FILE="${1:?missing file argument}"
TYPE="${2:-boot}"
EXPECTED_SIZE="${3:-}"

if [ ! -f "$FILE" ]; then
    echo "Error: File $FILE not found" >&2
    exit 1
fi

SIZE=$(stat -c%s "$FILE")

if [ "$TYPE" = "boot" ]; then
    REQ_SIZE="${EXPECTED_SIZE:-512}"
    if [ "$SIZE" -ne "$REQ_SIZE" ]; then
        echo "Error: $FILE is $SIZE bytes, expected $REQ_SIZE" >&2
        exit 1
    fi
    SIG=$(od -An -tx1 -j 510 -N 2 "$FILE" | tr -d ' \n')
    if [ "$SIG" != "55aa" ]; then
        echo "Error: Boot signature in $FILE is 0x$SIG, expected 0x55aa" >&2
        exit 1
    fi
elif [ "$TYPE" = "stage2" ]; then
    REQ_SIZE="${EXPECTED_SIZE:-8192}"
    if [ "$SIZE" -ne "$REQ_SIZE" ]; then
        echo "Error: $FILE is $SIZE bytes, expected $REQ_SIZE" >&2
        exit 1
    fi
    SIG=$(od -An -tx1 -j 0 -N 2 "$FILE" | tr -d ' \n')
    if [ "$SIG" != "4d59" ]; then
        echo "Error: Stage 2 magic in $FILE is 0x$SIG, expected 0x4d59" >&2
        exit 1
    fi
elif [ "$TYPE" = "stage2_stub" ]; then
    if [ "$SIZE" -ne 512 ]; then
        echo "Error: $FILE is $SIZE bytes, expected 512" >&2
        exit 1
    fi
    SIG=$(od -An -tx1 -j 0 -N 2 "$FILE" | tr -d ' \n')
    if [ "$SIG" != "4d59" ]; then
        echo "Error: Stage 2 stub magic in $FILE is 0x$SIG, expected 0x4d59" >&2
        exit 1
    fi
else
    echo "Error: Unknown type $TYPE" >&2
    exit 1
fi

exit 0
