#!/bin/bash
# Enforce Experiment 8a scheduler encapsulation rules (ADR-021, ADR-022):
#   (a) swtch() is called only from kernel/core/sched.c
#   (b) sched() is called only from allowed files:
#         kernel/core/sched.c
#         kernel/core/pcb.c
#         kernel/syscall/syscall.c
#   (c) nothing outside kernel/core/sched.c writes g_sched_ctx

set -euo pipefail

# Allowed caller files for sched()
ALLOWED_SCHED_CALLERS=(
    "kernel/core/sched.c"
    "kernel/core/pcb.c"
    "kernel/syscall/syscall.c"
)

filter_comments() {
    grep -vE '^[^:]+:[0-9]+:[[:space:]]*(//|/\*|\*)' || true
}

# Rule (a): swtch is called only from kernel/core/sched.c
swtch_raw=$(
    grep -rnE '(\bswtch[[:space:]]*\(|\b(call|jmp)[[:space:]]+swtch\b)' kernel include user boot \
        --include='*.c' --include='*.h' --include='*.S' \
        --exclude-dir='unit' \
    || true
)
swtch_violations=$(
    printf '%s\n' "$swtch_raw" \
    | filter_comments \
    | grep -vE '^kernel/core/sched\.c:' \
    | grep -vE '^kernel/arch/x86/swtch\.h:.*void[[:space:]]+swtch[[:space:]]*\(' \
    | grep -v '^$' \
    || true
)

if [ -n "$swtch_violations" ]; then
    echo "ERROR: Rule (a) violated: swtch() may only be called from kernel/core/sched.c:" >&2
    echo "$swtch_violations" >&2
    exit 1
fi

# Rule (b): sched() is called only from ALLOWED_SCHED_CALLERS
sched_raw=$(
    grep -rnE '(\bsched[[:space:]]*\(|\b(call|jmp)[[:space:]]+sched\b)' kernel include user boot \
        --include='*.c' --include='*.h' --include='*.S' \
        --exclude-dir='unit' \
    || true
)
sched_violations=$(
    printf '%s\n' "$sched_raw" \
    | filter_comments \
    | grep -vE '^kernel/core/sched\.h:.*void[[:space:]]+sched[[:space:]]*\(' \
    || true
)

for allowed in "${ALLOWED_SCHED_CALLERS[@]}"; do
    escaped=$(printf '%s' "$allowed" | sed 's/[.[\*^$()+?{|]/\\&/g')
    sched_violations=$(printf '%s\n' "$sched_violations" | grep -vE "^${escaped}:" || true)
done
sched_violations=$(printf '%s\n' "$sched_violations" | grep -v '^$' || true)

if [ -n "$sched_violations" ]; then
    echo "ERROR: Rule (b) violated: sched() may only be called from: ${ALLOWED_SCHED_CALLERS[*]}:" >&2
    echo "$sched_violations" >&2
    exit 1
fi

# Rule (c): nothing outside kernel/core/sched.c writes g_sched_ctx
gsched_raw=$(
    grep -rnE '(g_sched_ctx[[:space:]]*([+*/%&|^-]?=[^=]|\+\+|--)|&[[:space:]]*g_sched_ctx\b|[a-z0-9]+[[:space:]]+.*,[[:space:]]*g_sched_ctx\b)' kernel include user boot \
        --include='*.c' --include='*.h' --include='*.S' \
        --exclude-dir='unit' \
    || true
)
gsched_violations=$(
    printf '%s\n' "$gsched_raw" \
    | filter_comments \
    | grep -vE '^kernel/core/sched\.c:' \
    | grep -v '^$' \
    || true
)

if [ -n "$gsched_violations" ]; then
    echo "ERROR: Rule (c) violated: g_sched_ctx may only be written in kernel/core/sched.c:" >&2
    echo "$gsched_violations" >&2
    exit 1
fi

echo "Scheduler rules check OK (swtch/sched/g_sched_ctx encapsulation verified)."
exit 0
