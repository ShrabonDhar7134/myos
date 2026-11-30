# Lint Suppressions Audit

All `NOLINT` annotations in MyOS must be single-line suppressions specifying an exact check name and a one-line justification. Blanket suppressions (`NOLINT` without a check name or `NOLINTBEGIN`/`NOLINTEND`) are prohibited.

## Active `clang-tidy` Suppressions

| Location | Check | Justification |
|----------|-------|---------------|
| `kernel/arch/x86/hal.c:11` | `bugprone-easily-swappable-parameters` | `hal_outb(uint16_t port, uint8_t val)` mirrors the standard x86 I/O `(port, value)` hardware convention. |
| `kernel/lib/compiler_support.c:16` | `misc-include-cleaner` | Freestanding `memcpy` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:18` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memcpy` to hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:21` | `misc-include-cleaner` | Freestanding `memset` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:23` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memset` to hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:26` | `misc-include-cleaner` | Freestanding `memmove` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:28` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memmove` to hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:31` | `misc-include-cleaner` | Freestanding `memcmp` runtime symbol declared in `kcompiler.h` cannot include hosted `<string.h>`. |
| `kernel/lib/compiler_support.c:33` | `misc-include-cleaner` | Clang-tidy attributes parameter references inside freestanding `memcmp` to hosted `<string.h>`. |

## Header Checking

`Makefile` passes `--header-filter='(^|/)(kernel|include|user)/'` to `clang-tidy`, ensuring project headers under `kernel/`, `include/`, and `user/` are checked while system headers remain excluded.
