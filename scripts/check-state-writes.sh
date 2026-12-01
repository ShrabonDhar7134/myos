#!/bin/bash
# Check that only kernel/core/pcb.c writes to a PCB's ->state or .state field.
# Unit tests under tests/unit/ are excluded.

set -euo pipefail

# Match assignments like `->state =`, `.state =`, `->state +=`, `->state++`, etc.,
# while ignoring `==` comparisons and lines that are purely C/C++ comments.
PATTERN='(->|\.)[[:space:]]*state[[:space:]]*([+*/%&|^-]?=[^=]|\+\+|--)'

violations=$(
    grep -rnE "$PATTERN" kernel include user boot \
        --include='*.c' --include='*.h' \
        --exclude-dir='unit' \
    | grep -v '^kernel/core/pcb\.c:' \
    | grep -vE '^[^:]+:[0-9]+:[[:space:]]*(//|/\*|\*)' \
    || true
)

if [ -n "$violations" ]; then
    echo "ERROR: Direct writes to ->state / .state outside kernel/core/pcb.c are forbidden (ADR-018):" >&2
    echo "$violations" >&2
    exit 1
fi

echo "State-write check OK (only kernel/core/pcb.c mutates ->state)."
exit 0
