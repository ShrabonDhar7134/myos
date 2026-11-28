# MyOS Agent Rules

## Project Summary
MyOS is a 32-bit x86 educational-to-professional operating system. Current phase: **Experiment 1-2 Scaffold** (repository setup, build system, smoke test). Target: 14 university lab experiments: exp01-intro through exp14-filesystem (exp01 and exp02 are Not for Evaluation); exp01-setup is a historic alias for the scaffold and must not be deleted.

## Toolchain & Commands
- **Host**: Ubuntu 24.04, GCC/Clang, GNU Binutils, QEMU, GDB
- **Target**: i386 (32-bit), BIOS boot, QEMU only
- **Cross-friendly vars**: `CC`, `AS`, `LD` (default to `gcc -m32`, `as --32`, `ld -m elf_i386`)

### Build/Run/Debug/Test
```bash
make all           # Build everything (default: exp03-image)
make image         # Create build/os.img (smoke test)
make exp03-image   # Create build/myos.img (exp03 production)
make run           # QEMU with serial stdio (exp03 production)
make run-smoke     # QEMU with serial stdio (smoke image)
make run-headless  # QEMU -display none -serial file:build/serial.log -device isa-debug-exit
make debug         # QEMU -s -S (paused), attach with: gdb -x scripts/gdb-init
make gdb           # Run gdb from repo root with scripts/gdb-init
make test          # Run tests/boot/smoke.sh + tests/boot/exp03.sh (headless, PASS/FAIL)
make lint          # cppcheck + clang-tidy on C sources (fails on warnings when sources exist)
make clean         # Remove build/
```

## Coding Rules
1. **No undefined behaviour**: Strict C11, `-Wall -Wextra -Werror`, `-fno-pic -fno-stack-protector` (temporary)
2. **No unbounded copies**: Every buffer operation uses explicit length; `kmemcpy_checked`/`kstrlcpy` patterns only (see `kernel/include/ksafe.h` in Exp 4+)
3. **Overflow-checked sizes**: All arithmetic on sizes/offsets uses checked helpers (e.g., `__builtin_add_overflow`, `__builtin_sub_overflow`, `__builtin_mul_overflow` via thin wrappers in `kernel/include/ksafe.h` in Exp 4+)
4. **No magic numbers**: Named constants in headers (e.g., `SECTOR_SIZE`, `PAGE_SIZE`, `COM1_PORT`)
5. **Hardware documentation**: Every function touching hardware cites the datasheet/manual section in a comment
6. **Small functions**: One logical operation per function; aim for < 30 lines
7. **One module = one header + one source**: `kernel/mm/page.c` + `kernel/mm/page.h`; public API in header only
8. **Include convention**: Shared ABI headers in `include/myos/` included as `<myos/xxx.h>`; kernel-private in `kernel/include/` as `"xxx.h"`; arch headers in `kernel/arch/` as `"arch/xxx.h"`; userland in `user/include/` as `"xxx.h"`. CFLAGS: `-Ikernel -Ikernel/include -Iinclude -Iuser/include`.

## Security Rules
1. **Never invent cryptography**: Only vetted libraries/protocols when that phase arrives (Phase B+)
2. **User pointer validation**: All user pointers go through `copy_from_user`/`copy_to_user` (once syscalls exist)
3. **Hostile input assumption**: All disk, network, ELF input treated as malicious; validate before use
4. **No kernel address leaks**: Never print or expose kernel pointers to user space; use `%pK` style or offsets

## Process Rules
1. **Feature branch per experiment**: `exp03-bootloader`, `exp04-protected-mode`, etc.
2. **Small commits, clear messages**: One logical change per commit; prefix with experiment tag
3. **Verify before done**: Run `make test` and paste its output in the commit/PR
4. **Non-obvious choices → ADR**: Write `docs/DECISIONS.md` entry instead of silently choosing
5. **Ambiguity → stop and ask**: If a requirement is ambiguous, ask the user rather than guess

## Never Do
- No network access (no `curl`, `wget`, `git fetch` from agents)
- No downloading code or binaries
- No editing files outside the repo
- No force-push (`git push --force`)
- No deleting tags (tags are immutable experiment milestones)

## Learning Rule
After each task, append a plain-English **"What this does and why"** summary suitable for a student to explain in a viva. Keep it to 3-5 sentences.
