# Architecture Decision Records (ADRs)

## ADR Template

```
# ADR-XXX: Title

## Status
Proposed | Accepted | Superseded by ADR-YYY

## Context
What is the issue that motivates this decision?

## Decision
What is the change we are proposing/doing?

## Consequences
### Positive
- Benefit 1
- Benefit 2

### Negative
- Drawback 1
- Drawback 2

### Neutral
- Note 1

## Alternatives Considered
- Alternative 1: why rejected
- Alternative 2: why rejected

## References
- Links to docs, issues, discussions
```

---

## ADR-001: 32-bit x86 + QEMU First, with HAL Planned for ARM64 Port

## Status
Accepted

## Context
MyOS must satisfy a university OS lab curriculum that targets 32-bit x86 (i386) on QEMU. The long-term vision includes an ARM64 port (Phase H) for mobile/secure-enclave deployment.

## Decision
- Target **i386 (32-bit protected mode)** for Phases A–G.
- Run **only on QEMU** (qemu-system-i386) — no real hardware.
- Design a **Hardware Abstraction Layer (HAL)** from day one: all architecture-specific code lives under `kernel/arch/x86/` behind stable interfaces (`kernel/arch/hal.h`).
- The HAL interfaces cover: CPU init, paging, interrupts, timers, serial I/O, PCI, SMP.
- Phase H will implement `kernel/arch/arm64/` against the same HAL.

## Consequences
### Positive
- Meets university lab requirements immediately.
- QEMU provides deterministic, reproducible environment for teaching and CI.
- HAL isolates porting effort; kernel subsystems (mm, proc, ipc) remain portable.
- 32-bit x86 is well-documented; vast reference material for students.

### Negative
- 32-bit address space limits kernel/user split (1 GiB / 3 GiB typical).
- No hardware virtualization extensions (VT-x/AMD-V) in 32-bit guests.
- ARM64 port deferred; HAL design must anticipate 64-bit, PAC, MTE, SVE.

### Neutral
- x86-64 long mode skipped; not needed for lab scope.
- BIOS boot (not UEFI) simplifies early boot but limits modern hardware relevance.

## Alternatives Considered
- **x86-64 from start**: Rejected — lab curriculum specifies 32-bit protected mode experiments.
- **UEFI boot**: Rejected — BIOS is simpler for stage-1 bootloader teaching; UEFI added in Phase B signed boot.
- **No HAL, direct port later**: Rejected — leads to architecture leakage into core subsystems; expensive to refactor.

## References
- Intel SDM Vol 3A: Protected-mode memory management
- OSDev Wiki: "Getting Started with x86"
- Phase H roadmap item in ROADMAP.md

---

## ADR-002: C + GAS, No Rust for Now

## Status
Accepted

## Context
Language choice affects toolchain complexity, hiring/teaching pool, and long-term maintenance. Rust offers memory safety but adds compiler bootstrap complexity and a steeper learning curve for OS students.

## Decision
- **Implementation language**: C11 (freestanding, `-ffreestanding -nostdlib`).
- **Assembly**: GNU Assembler (GAS), AT&T syntax default.
- **No Rust** in Phases A–G. Re-evaluate at Phase H (ARM64 port) or if a vetted Rust HAL crate matures.
- **Toolchain**: Host GCC/Clang with `-m32` for cross-compilation; later replace with `i686-elf-*` toolchain.

## Consequences
### Positive
- Ubiquitous skill set; students already know C.
- Simple, mature toolchain; no `rustc` bootstrap, no `cargo` in freestanding env.
- Fine-grained control over layout, calling conventions, inline asm.
- Easier to audit for undefined behaviour with `-Wall -Wextra -Werror -fno-pic -fno-stack-protector` (temporary).

### Negative
- No borrow checker; memory safety via discipline, coding rules, and tooling (cppcheck, clang-tidy, sanitizers in userland).
- Manual capability discipline; no type-level enforcement.
- Higher risk of use-after-free, double-free, buffer overflow — mitigated by rules (overflow-checked arithmetic, bounded copies, slab allocator with redzones in Phase B).

### Neutral
- GAS AT&T syntax is standard on Linux.
- C11 `_Generic`, `_Static_assert`, `alignas` used for compile-time checks.

## Alternatives Considered
- **Rust from start**: Rejected — toolchain bootstrap, fewer OS devs know it, university lab expects C.
- **Zig / Odin / C++**: Rejected — smaller ecosystem, less teaching material, C++ adds runtime overhead (exceptions, RTTI disabled but still complex).
- **C with MISRA subset**: Rejected — too restrictive for OS kernel; coding rules achieve similar safety pragmatically.

## References
- C11 Standard (ISO/IEC 9899:2011)
- GNU Assembler Manual
- Linux kernel coding style (reference for C kernel conventions)

---

## ADR-003: Assembly Syntax is AT&T Everywhere

## Status
Accepted

## Context
The project uses GNU Assembler (GAS) which defaults to AT&T syntax. Previous documentation mentioned Intel syntax as an option for clarity.

## Decision
- **Assembly syntax**: AT&T syntax (GAS default) everywhere, no exceptions.
- Remove all references to `.intel_syntax noprefix` or Intel syntax from documentation and code comments.
- This includes boot sector, context switch, and all other assembly files.

## Consequences
### Positive
- Consistency across all assembly files.
- No need to switch syntax modes mentally.
- Standard on Linux/GNU toolchain.

### Negative
- Some developers find AT&T syntax less readable for x86.
- Intel syntax reference materials need mental translation.

### Neutral
- AT&T syntax is the GAS default and well-supported.

## Alternatives Considered
- **Intel syntax everywhere**: Rejected — requires `.intel_syntax noprefix` in every file, not the default.
- **Per-file choice**: Rejected — leads to inconsistency.

## References
- GNU Assembler Manual
- ADR-002

---

## ADR-004: Official Experiment Tags

## Status
Accepted

## Context
The university lab sheet defines exactly 14 experiments with specific tags. Previous documentation had incorrect tags (up to exp16) and wrong experiment names.

## Decision
Official experiment tags are exactly:
- exp01-intro (Not for Evaluation)
- exp02-vm (Not for Evaluation)
- exp03-bootloader
- exp04-protected-mode
- exp05-syscall
- exp06-pcb
- exp07-state-machine
- exp08-process-creation
- exp09-scheduler
- exp10-ipc
- exp11-sync
- exp12-resource-alloc
- exp13-paging
- exp14-filesystem

exp01-setup is a historic alias for the scaffold and must not be deleted.

## Consequences
### Positive
- Aligns with lab sheet requirements.
- Clear naming convention.
- Historic tag preserved.

### Negative
- None.

### Neutral
- Requires updating all documentation.

## Alternatives Considered
- **Keep old tags**: Rejected — does not match lab sheet.

## References
- University lab sheet
- ROADMAP.md

---

## ADR-005: Directory Layout

## Status
Accepted

## Context
The project needs a clear directory structure separating kernel-private headers, shared headers (kernel/user), userland headers, and architecture-specific code.

## Decision
Directory layout:
- `include/myos/` — headers shared by kernel and user space (syscall numbers, errno, capability types, ABI structs)
- `kernel/include/` — kernel-private headers
- `user/include/` — userland headers
- `kernel/arch/x86/` — architecture-specific code
- `kernel/arch/hal.h` — HAL interface
- `boot/` — boot sector and stage-2 loader
- `kernel/{core,mm,proc,ipc,sync,fs,drivers,syscall}/` — kernel subsystems
- `user/{libmyos,init,shell,bridge,tools}/` — userland
- `host-tools/` — build-time tools
- `tests/{boot,attacks}/` — test suites
- `scripts/` — helper scripts
- `docs/` — documentation
- `build/` — build output (gitignored)

All empty directories kept with `.gitkeep`.

## Consequences
### Positive
- Clear separation of concerns.
- Shared headers in `include/myos/` prevent duplication.
- Architecture-specific code isolated in `kernel/arch/`.

### Negative
- More directories to manage.

### Neutral
- Standard practice in OS projects.

## Alternatives Considered
- **Flat include/**: Rejected — no separation between kernel/user/shared.
- **arch/ at root**: Rejected — architecture code is kernel-specific.

## References
- ARCHITECTURE.md
- Linux kernel source layout

---

## ADR-006: Include Convention

## Status
Accepted

## Context
The project has multiple include directories with different purposes. A clear convention is needed for how each component includes headers to avoid confusion and ensure proper isolation.

## Decision
Include paths and conventions:
- **Shared ABI headers** (in `include/myos/`): included as `<myos/xxx.h>` with `-Iinclude` in compiler flags. Used by both kernel and userland.
- **Kernel-private headers** (in `kernel/include/`): included as `"xxx.h"` or `"subdir/xxx.h"` with `-Ikernel -Ikernel/include` in compiler flags. Kernel code uses these.
- **Architecture-specific headers** (in `kernel/arch/x86/`): included as `"arch/xxx.h"` with `-Ikernel` in compiler flags.
- **Userland headers** (in `user/include/`): included as `"xxx.h"` with `-Iuser/include` in compiler flags. Userland code uses these plus `<myos/...>`.

CFLAGS must include: `-Ikernel -Ikernel/include -Iinclude -Iuser/include`
cppcheck and clang-tidy must use the same include paths.

## Consequences
### Positive
- Clear separation: shared ABI vs kernel-private vs userland headers.
- No accidental inclusion of kernel internals from userland.
- Predictable include paths.

### Negative
- More `-I` flags to maintain.

### Neutral
- Standard practice in OS kernels (Linux, BSDs).

## Alternatives Considered
- **Single include/ with subdirs**: Rejected — no clear kernel/user boundary.
- **Kernel headers in shared**: Rejected — leaks implementation details.

## References
- ARCHITECTURE.md
- Makefile CFLAGS

---

## ADR-007: Non-Experiment Tags

## Status
Accepted

## Context
The project uses official experiment tags (exp01-intro through exp14-filesystem). Additional tags may be needed for baselines, releases, or other milestones that don't correspond to lab experiments.

## Decision
Non-experiment tags like `baseline-*` are allowed alongside the official exp tags. They follow the format `baseline-X.Y` for versioned baselines. These tags are not part of the lab evaluation but serve as project milestones.

## Consequences
### Positive
- Clear distinction between lab experiments and project milestones.
- Allows versioned baselines for reproducibility.

### Negative
- None significant.

### Neutral
- Must document the naming convention.

## Alternatives Considered
- **Only exp tags**: Rejected — too restrictive for project management.

## References
- AGENTS.md (Process Rules)

---

## ADR-008: Stage-1 Bootloader Design Choices

## Status
Accepted

## Context
Experiment 3 requires a minimal 16-bit real-mode bootloader that loads a stage 2 from disk. Several design choices must be made that affect the code structure, testing approach, and future extensibility.

## Decision
1. **Single-sector read**: Stage 1 reads exactly one sector (512 bytes) from LBA 1 into 0x7E00. This is the minimal viable stage 2 size and keeps the bootloader simple. Stage 2 itself is a throwaway stub (replaced in Exp 4).

2. **Serial + screen output**: The bootloader writes to both the VGA text buffer (INT 10h AH=0x0E) and COM1 serial port (0x3F8). Serial enables headless CI testing; screen provides visible feedback during manual `make run`.

3. **TEST_BUILD gating**: Debug-exit codes (0x10=PASS, 0x11=FAIL) are only compiled when `-DTEST_BUILD` is defined. Production images contain no debug-exit code and halt on failure. This ensures the production bootloader has no test scaffolding.

4. **LBA first, CHS fallback**: Try INT 13h extensions (AH=0x41/0x42) for LBA reads. If unsupported (CF=1), fall back to CHS (AH=0x02). This works on all BIOSes from ~1994 onward.

5. **Retry with reset**: Disk reads retry up to 3 times with a disk reset (AH=0x00) between attempts. This handles transient errors without complex timeout logic.

5. **Stage 2 magic validation**: Stage 2 must begin with magic 0x594D ('M','Y' little-endian). This catches missing/corrupted stage 2 before jumping to it.

6. **Boot drive passed in DL**: Stage 1 saves BIOS-provided DL (boot drive) and passes it to stage 2 in DL. Stage 2 saves it before any BIOS calls.

## Consequences
### Positive
- Minimal, auditable bootloader (~380/510 bytes used).
- Works on both floppy (CHS) and hard disk (LBA).
- Headless testable via serial + isa-debug-exit.
- Clean separation between test and production builds.
- Strong foundation for Exp 4 (protected mode transition).

### Negative
- Single-sector stage 2 limits future growth (but it's a throwaway).
- No A20 enable, no GDT, no protected mode — all deferred to Exp 4.
- CHS fallback only works for first ~8 GB of disk.

### Neutral
- AT&T syntax only (per ADR-003).
- Shared constants in boot/boot.inc (per ADR-005).

## Alternatives Considered
- **Load multiple sectors for stage 2**: Rejected — adds BIOS parameter block parsing, exceeds 510-byte budget.
- **ELF loading in stage 1**: Rejected — too complex for 510 bytes; deferred to Exp 4 kernel loader.
- **UEFI boot**: Rejected — lab curriculum specifies BIOS boot.
- **No CHS fallback**: Rejected — breaks on older BIOSes / VM configurations.

## References
- boot/boot.S
- boot/stage2_stub.S
- docs/EXP03-BOOTLOADER.md

---

## ADR-009: Kernel Loading Requires INT 13h Extensions (Hard Disk)

## Status
Accepted

## Context
Experiment 4b loads a multi-sector kernel image (up to 256 KiB / 512 sectors) starting at LBA 17 into a real-mode bounce buffer at `0x10000`. Legacy CHS (`INT 13h AH=0x02`) is constrained by track boundaries (18 sectors/track on 1.44 MiB floppies) and cylinder/head geometry math.

## Decision
- Stage 2 requires `INT 13h` extensions (`AH=0x41` check + `AH=0x42` Extended Read) to load the kernel from LBA 17 on a hard disk.
- If `INT 13h` extensions are unavailable (e.g., floppy drive `0x00`), Stage 2 prints `"No INT13 ext\r\n"` and halts (exiting with status `35` in `TEST_BUILD`).
- Floppy boot of Stage 1 and Stage 2 alone (proving Stage 1's 16-sector CHS fallback) remains supported and tested via `exp04_floppy` (`TEST_STOP_AFTER_PM`).

## Consequences
### Positive
- Simple, reliable LBA sector chunking (`<= 64` sectors per call) independent of disk geometry.
- Clear, fail-fast error message instead of silent CHS wrap failures.

### Negative
- Kernel boot requires an LBA-capable BIOS/hard disk image.

## References
- boot/stage2.S
- docs/BOOT-PROTOCOL.md

---

## ADR-010: Kernel Linked at Physical 0x100000 (Flat)

## Status
Accepted

## Context
Paging is not enabled until Experiment 13. The kernel needs a deterministic load and link address in extended memory above the 1 MiB BIOS/VGA hole.

## Decision
- Link and load the kernel at physical `0x00100000` (1 MiB) with flat 4 GiB segments (`CS=0x08`, `DS=0x10`).
- Higher-half virtual linking (`0xC0100000`) is deferred until Experiment 13 (paging).

## Consequences
### Positive
- Physical and virtual addresses match 1:1 before paging, simplifying early debugging and linker setup.
- Clears conventional memory (`< 1 MiB`), EBDA, and VGA/BIOS ROM regions completely.

### Negative
- Relocating to `0xC0100000` later requires updating `kernel/linker.ld` and early boot page tables in Exp 13.

## References
- kernel/linker.ld
- docs/ARCHITECTURE.md

---

## ADR-011: Dual Kernel Artifacts (ELF for Debugging + Flat Binary for Loading)

## Status
Accepted

## Context
Stage 2 copies raw sectors from LBA 17 directly to `0x100000` and jumps to `0x100000` without an ELF parser, whereas GDB and `objdump`/`nm` require DWARF debug info and symbol tables.

## Decision
- Link `build/kernel.elf` (`ld -m elf_i386 -T kernel/linker.ld`) for GDB symbol loading (`file build/kernel.elf`), `nm`, `size`, and `objdump`.
- Strip `build/kernel.elf` into `build/kernel.bin` via `objcopy -O binary` for writing at LBA 17 and loading into memory at `0x100000`.

## Consequences
### Positive
- Zero ELF-parsing complexity in 16-bit/early-32-bit Stage 2.
- Full source-level and symbol-level GDB debugging via `build/kernel.elf`.

### Negative
- `.bss` is not stored in `kernel.bin` on disk, so `_kentry` must explicitly zero `[__bss_start, __bss_end)` before entering C code.

## References
- Makefile
- kernel/linker.ld
- kernel/arch/x86/entry.S

---

## ADR-012: Disable `bugprone-easily-swappable-parameters` Project-Wide in `.clang-tidy`

## Status
Accepted

## Context
Experiment 4b and Experiment 5a enabled `bugprone-*` checks in `clang-tidy` with `-warnings-as-errors='*'`. The `bugprone-easily-swappable-parameters` check flags any function taking two or more adjacent parameters of the same or implicitly convertible integer/pointer types — including standard kernel APIs such as `(addr, len, low, high)`, `(port, val)`, `(dst, dst_size, user_src, n)`, and positional syscall register wrappers `(eax, ebx, ecx, edx)`. Satisfying this check previously forced either inline `NOLINTNEXTLINE` suppressions or artificial wrapper structs (`struct kmem_cregion`, `struct kmem_fill`, `struct kmem_pair`) on low-level primitives.

## Decision
- Add a root `.clang-tidy` configuration disabling **only** `bugprone-easily-swappable-parameters` (`-bugprone-easily-swappable-parameters`) while keeping all other `bugprone-*`, `clang-analyzer-*`, `cert-*`, and `misc-*` checks as errors.
- Remove inline `NOLINT` suppressions that existed solely for `bugprone-easily-swappable-parameters`.
- Keep existing wrapper structs as-is (do not churn working Exp 4b code) and rely on explicit host ASan/UBSan unit tests plus typed wrappers where argument confusion is genuinely hazardous.
- Keep narrow, single-line, check-specific `NOLINT` comments only for real hardware access or freestanding limitations (e.g., `misc-include-cleaner` for `<myos/errno.h>` and compiler runtime `memcpy`/`memset`/`memmove`/`memcmp`), each documented in `docs/LINT-SUPPRESSIONS.md`.

## Consequences
### Positive
- Eliminates noisy false positives on `(addr, len, ...)` and hardware `(port, val)` APIs.
- Avoids future proliferation of awkward wrapper structs or inline suppressions on standard kernel interfaces.
- Centralizes `clang-tidy` configuration in `.clang-tidy` for both `make lint` and editor tooling.

### Negative
- The compiler/linter no longer flags adjacent same-typed arguments automatically.
- Mitigated by clear parameter naming, small functions, and comprehensive host unit tests.

## References
- `.clang-tidy`
- `Makefile`
- `docs/LINT-SUPPRESSIONS.md`

---

## ADR-013: User-Mode Sandbox by Segmentation (Until Paging in Experiment 13)

## Status
Accepted (Temporary until Experiment 13 paging)

## Context
Experiment 5b requires executing untrusted user programs at ring 3 (`CPL=3`) and containing faults, privileged instructions, bad syscall pointers, and infinite loops without corrupting the kernel. Paging (`CR0.PG`) is deferred to Experiment 13.

## Decision
Use x86 32-bit segmentation in the kernel GDT to isolate user code, data, and stack within a dedicated 1 MiB physical window:
- **User segment base (`USER_BASE`)**: `0x00400000` (4 MiB physical, well above the kernel at 1 MiB and the Exp 5a test window at 2–3 MiB).
- **User segment size (`USER_SIZE`)**: `0x00100000` (1 MiB). With byte granularity (`G=0`) and `limit = 0xFFFFF`, valid byte offsets inside user segments are `[0x00000000, 0x000FFFFF]`.
- **Segment-relative user addresses**: All user pointers and `EIP`/`ESP` values are **offsets** within the `USER_BASE` segment, not flat physical addresses.
- **Null-guard page (`USER_CODE_OFFSET`)**: `0x00001000` (4 KiB). Leaving `[0, 0x1000)` unused ensures offset `0` (`NULL`) never refers to valid user code or data, and the syscall layer explicitly rejects `NULL`.
- **Image size cap (`USER_MAX_IMAGE`)**: `0x00080000` (512 KiB), keeping loaded program code/data well below the user stack area.
- **User stack top (`USER_STACK_TOP`)**: `USER_SIZE - 16` (`0x000FFFF0`, 16-byte aligned near the top of the 1 MiB sandbox).

## Consequences
### Positive
- Hardware-enforced memory bounds at ring 3 without enabling paging yet: any user read, write, jump, or stack access at offset `>= 0x100000` (or straddling `0xFFFFF`) triggers `#GP(0)` / `#SS(0)`.
- `NULL` pointers are cleanly distinguishable from valid user offsets.
- Zeroes before loading each user image prevent information disclosure across sequential runs.

### Negative / Limitations
- **No per-page protection**: no W^X (`CS` and `DS` cover the same 1 MiB region), no read-only `.rodata`, and no guard page between stack and heap/data.
- **One contiguous region**: code, data, and stack share the same `USER_BASE..USER_BASE+USER_SIZE` physical window.
- **Single active user sandbox**: multiple concurrent address spaces require paging (Experiment 13).

## References
- `include/myos/usermode.h`
- `kernel/arch/x86/gdt.c`
- `kernel/core/user.c`
- Intel SDM Vol. 3A, Chapter 3 (Protected-Mode Memory Management)

---

## ADR-014: Disable `misc-include-cleaner` Project-Wide in `.clang-tidy`

## Status
Accepted

## Context
Experiment 5b accumulated 57 inline `NOLINT(misc-include-cleaner)` comments because `clang-tidy`'s `misc-include-cleaner` check expects hosted standard headers (`<errno.h>`, `<string.h>`) rather than MyOS's freestanding headers (`<myos/errno.h>`, `kcompiler.h`) and flags transitive/project header usage as include-hygiene warnings rather than defects.

## Decision
- Disable `misc-include-cleaner` project-wide (`-misc-include-cleaner`) in `.clang-tidy` alongside `-bugprone-easily-swappable-parameters` (ADR-012).
- Remove all inline `NOLINT(misc-include-cleaner)` comments that existed solely for this check.
- Retain strict `NOLINT` discipline: any remaining `NOLINT` must be single-line, check-specific, strictly for real hardware access or freestanding limitations, and justified in `docs/LINT-SUPPRESSIONS.md`.

## Consequences
### Positive
- Eliminates 57 noisy freestanding false positives while keeping all `bugprone-*`, `clang-analyzer-*`, `cert-*`, and other `misc-*` checks as errors.
- Keeps source files clean and readable.

### Negative
- Unused `#include` directives are no longer flagged automatically by `clang-tidy`.
- Mitigated by code review and `-Wall -Wextra -Werror`.

## References
- `.clang-tidy`
- `docs/LINT-SUPPRESSIONS.md`

---

## ADR-015: Retain Boot Self-Tests in Production Kernel During Development (Gated for Phase B Hardening)

## Status
Accepted

## Context
The kernel runs boot-time self-tests (`run_kernel_selftests()`, `run_syscall_demo_and_validation()`) during `kmain()` to continuously verify `.bss` zeroing, `.data` integrity, safe arithmetic, `int $0x80` syscall validation, and ring-3 execution on every boot.

## Decision
- Keep boot self-tests active in the production kernel during Phase A lab development (`CONFIG_BOOT_SELFTESTS = 1`).
- Gate them behind a `CONFIG_BOOT_SELFTESTS` switch (`kernel/include/config.h`) so Phase B hardening builds can disable them cleanly (`-DCONFIG_BOOT_SELFTESTS=0`) without removing test code or shifting fault/panic locations.

## Consequences
### Positive
- Every production boot exercises core kernel invariants automatically during development.
- Hardening builds have a single clean compile-time switch to strip self-tests.

### Negative
- Slightly larger production kernel binary and boot time during development.

## References
- `kernel/include/config.h`
- `kernel/core/main.c`
