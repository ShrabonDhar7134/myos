# Lint Suppressions Audit

All `NOLINT` annotations in MyOS must be single-line suppressions specifying an exact check name and a one-line justification. Blanket suppressions (`NOLINT` without a check name or `NOLINTBEGIN`/`NOLINTEND`) are prohibited.

## Project-Wide Disabled Checks (`.clang-tidy`)

1. `bugprone-easily-swappable-parameters` — disabled per **ADR-012** (false positives on standard kernel `(addr, len)` / `(port, val)` APIs).
2. `misc-include-cleaner` — disabled per **ADR-014** (flags freestanding `<myos/errno.h>` and compiler-runtime `memcpy`/`memset`/`memmove`/`memcmp` against hosted `<errno.h>`/`<string.h>`).

## Active `clang-tidy` Suppressions

There are currently **0** inline `NOLINT` suppressions in `kernel/`, `include/`, `user/`, and `tests/`.

Any future inline `NOLINT` must be strictly for real hardware access or freestanding environment limits, single-line, check-specific, and documented in this table.

## Header Checking

`.clang-tidy` sets `HeaderFilterRegex: '(^|/)(kernel|include|user)/'`, ensuring project headers under `kernel/`, `include/`, and `user/` are checked while system headers remain excluded.
