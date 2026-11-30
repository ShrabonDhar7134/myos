# Lint Suppressions Audit

All `NOLINT` annotations in MyOS must be single-line suppressions specifying an exact check name and a one-line justification. Blanket suppressions (`NOLINT` without a check name or `NOLINTBEGIN`/`NOLINTEND`) are prohibited.

## Active `clang-tidy` Suppressions

`bugprone-easily-swappable-parameters` is disabled project-wide in `.clang-tidy` per ADR-012. Remaining suppressions are strictly for freestanding environment limitations:

| Location | Check | Justification |
|----------|-------|---------------|
| `kernel/syscall/uaccess.c:12,50,53,56,59,72,75,83,94,97,105` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
| `kernel/syscall/syscall.c:17,71,74,77,121,137,153` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
| `kernel/core/main.c:4,131-145,200-207` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
| `kernel/core/user.c:14,37,40,43,59` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
| `user/tests/evil_syscalls.c:6,31-38` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
| `kernel/lib/compiler_support.c:16` | `misc-include-cleaner` | Freestanding `memcpy` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:18` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memcpy` to hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:21` | `misc-include-cleaner` | Freestanding `memset` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:23` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memset` to hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:26` | `misc-include-cleaner` | Freestanding `memmove` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:28` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memmove` to hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:31` | `misc-include-cleaner` | Freestanding `memcmp` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:33` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memcmp` to hosted `<string.h>`. |

## Header Checking

`.clang-tidy` sets `HeaderFilterRegex: '(^|/)(kernel|include|user)/'`, ensuring project headers under `kernel/`, `include/`, and `user/` are checked while system headers remain excluded.
