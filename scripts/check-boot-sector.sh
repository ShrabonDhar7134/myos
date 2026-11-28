#!/bin/bash
# Check boot sector: size and signature
# Usage: check-boot-sector.sh <binary-file> [boot|stage2]

set -euo pipefail

FILE="${1:?missing file argument}"
TYPE="${2:-boot}"

if [ ! -f "$FILE" ]; then
    echo "Error: File $FILE not found" >&2
    exit 1
fi

SIZE=$(stat -c%s "$FILE")
if [ "$SIZE" -ne 512 ]; then
    echo "Error: $FILE is $SIZE bytes, expected 512" >&2
    exit 1
fi

if [ "$TYPE" = "boot" ]; then
    SIG=$(od -An -tx1 -j 510 -N 2 "$FILE" | tr -d ' \n')
    if [ "$SIG" != "55aa" ]; then
        echo "Error: Boot signature in $FILE is 0x$SIG, expected 0x55aa" >&2
        exit 1
    fi
elif [ "$TYPE" = "stage2" ]; then
    SIG=$(od -An -tx1 -j 0 -N 2 "$FILE" | tr -d ' \n')
    if [ "$SIG" != "4d59" ]; then
        echo "Error: Stage 2 magic in $FILE is 0x$SIG, expected 0x4d59" >&2
        exit 1
    fi
else
    echo "Error: Unknown type $TYPE" >&2
    exit 1
fi

exit 0
