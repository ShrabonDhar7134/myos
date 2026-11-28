#!/bin/bash
# Check that all tracked text files end with a newline (LF)

set -euo pipefail

failed=0

while IFS= read -r f; do
    if [ -f "$f" ] && [ -s "$f" ]; then
        last_byte=$(tail -c1 "$f" 2>/dev/null | xxd -p 2>/dev/null)
        if [ "$last_byte" != "0a" ]; then
            echo "ERROR: $f does not end with newline (last byte: 0x$last_byte)"
            failed=1
        fi
    fi
done < <(git ls-files)

if [ $failed -eq 0 ]; then
    echo "All tracked text files end with newline."
    exit 0
else
    exit 1
fi
