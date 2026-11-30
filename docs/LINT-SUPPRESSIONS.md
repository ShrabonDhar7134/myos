# Lint Suppressions Audit

All `NOLINT` annotations in MyOS must be single-line suppressions specifying an exact check name and a one-line justification. Blanket suppressions (`NOLINT` without a check name or `NOLINTBEGIN`/`NOLINTEND`) are prohibited.

## Active `clang-tidy` Suppressions

| Location | Check | Justification |
|----------|-------|---------------|
| `kernel/arch/x86/hal.c:13` | `bugprone-easily-swappable-parameters` | `hal_outb(uint16_t port, uint8_t val)` mirrors the standard x86 I/O `(port, value)` hardware convention. |
| `kernel/arch/x86/syscall_call.h:20` | `bugprone-easily-swappable-parameters` | `syscall1` positional `int $0x80` register arguments `(eax, ebx)`. |
| `kernel/arch/x86/syscall_call.h:28` | `bugprone-easily-swappable-parameters` | `syscall2` positional `int $0x80` register arguments `(eax, ebx, ecx)`. |
| `kernel/arch/x86/syscall_call.h:36` | `bugprone-easily-swappable-parameters` | `syscall3` positional `int $0x80` register arguments `(eax, ebx, ecx, edx)`. |
| `kernel/include/uaccess.h:20` | `bugprone-easily-swappable-parameters` | Required `uaccess_range_ok(addr, len, low, high)` validation API signature. |
| `kernel/include/uaccess.h:22` | `bugprone-easily-swappable-parameters` | Required `copy_from_user(dst, dst_size, user_src, n)` user-copy API signature. |
| `kernel/syscall/uaccess.c:16` | `bugprone-easily-swappable-parameters` | Matches required `uaccess_range_ok(addr, len, low, high)` declaration. |
| `kernel/syscall/uaccess.c:43` | `bugprone-easily-swappable-parameters` | Matches required `copy_from_user(dst, dst_size, user_src, n)` declaration. |
| `kernel/syscall/uaccess.c:11,47,50,58` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
| `kernel/syscall/syscall.c:15,47,50,53,99,115` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
| `kernel/core/main.c:6,131-145,200-207` | `misc-include-cleaner` | Freestanding `<myos/errno.h>` provides errno macros instead of hosted `<errno.h>`. |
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
