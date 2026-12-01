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

---

## ADR-016: Process Control Block (PCB) & Process Table Design

## Status
Accepted

## Context
Experiment 6 introduces the Process Control Block (`struct pcb`) and a kernel process table before dynamic kernel heap (`kmalloc`) or virtual memory paging (`CR0.PG`, Experiment 13) exist. Processes need unique PIDs, parent-child linkage, isolated physical memory windows, isolated kernel stacks, and integrity checks.

## Decision
1. **Static process table**: `static struct pcb proc_table[MAX_PROCS]` with `MAX_PROCS = 16` (`slot 0` reserved for the kernel; slots `1..15` for user processes). No dynamic allocation is required before Experiment 12.
2. **Slot indices for process tree links**: `parent`, `first_child`, and `next_sibling` store `int32_t` slot indices (`-1` = none) rather than raw `struct pcb *` pointers. Indices remain bounded (`[-1, MAX_PROCS)`), serialize cleanly for debugging, and prevent dangling kernel pointer dereferences across slot reuse.
3. **Monotonic, never-reused PIDs**: `next_pid` increments monotonically from `1` on each `proc_alloc()` and is never reused even after `proc_free()`. If `next_pid` would wrap past `UINT32_MAX` (or `INT32_MAX` for signed `pid_t`), `proc_alloc()` fails cleanly (`NULL`, mapped to `-ENOMEM` at process creation) rather than wrapping and aliasing an existing PID.
4. **Per-process segmented memory slots**: Before Experiment 13 paging, user slot `k` (`1 <= k < MAX_PROCS`) is assigned physical base `0x00400000 + (k - 1) * 0x00100000` (`USER_BASE + (k - 1) * USER_SIZE`) and size `USER_SIZE` (`1 MiB`). `proc_alloc()` selects the lowest free slot (`1..15`), so the first active user process always receives `0x00400000` and preserves Experiment 5b behaviour.
5. **Per-process 8 KiB kernel stack with bottom canary**: Each user slot `1..15` has a dedicated 16-byte-aligned 8 KiB kernel stack (`proc_kstacks[MAX_PROCS][KSTACK_SIZE]`), and slot 0 uses the entry-code `kernel_stack`. `KSTACK_CANARY = 0x4B53544B` (`"KSTK"`) is written at the lowest word (`kstack_base`) at allocation (and boot for slot 0) and verified on timer ticks and `proc_free()`.
6. **Integrity & future capability fields**: Every `struct pcb` carries `magic` (`PCB_MAGIC` while live, `0` when free) checked on every accessor (`PANIC` on corruption) and `caps` (`CAP_NONE = 0` in Experiment 6; capability enforcement begins in Phase B).

## Consequences
### Positive
- Deterministic memory footprint with zero heap/allocator dependencies.
- Multiple zombies or suspended processes can coexist in disjoint 1 MiB physical slots (`0x00400000..0x012FFFFF`, well within 128 MiB QEMU RAM).
- Monotonic PIDs prevent stale-PID confusion and race conditions.
- Stack overflow and PCB corruption fail loudly (`PANIC`) instead of silently corrupting adjacent structs.

### Negative
- Hard cap of 15 concurrent user processes (`MAX_PROCS - 1`) until dynamic tables/paging arrive.
- `1 MiB` fixed slot size limits single-process memory until Experiment 13 paging.

## References
- `kernel/core/pcb.h`, `kernel/core/pcb.c`
- `include/myos/procinfo.h`, `include/myos/procstate.h`
- `docs/EXP06-PCB.md`

---

## ADR-017: Kernel Is Process 0 (`"kernel"`, `RUNNING`)

## Status
Accepted

## Context
SysV/Unix kernels either omit the kernel from the process table or represent it explicitly as PID 0 (swapper/idle). MyOS needs `proc_current()` to always return a valid live PCB even before any user program runs or after user programs exit, and `sys_procinfo(0, ...)` / `proc_dump()` need a consistent root parent for init/user processes (`ppid = 0`).

## Decision
- Slot `0` of `proc_table` is permanently initialized by `proc_init()` as PID `0`, PPID `0`, name `"kernel"`, state `PROC_RUNNING`, `parent = -1`, using the boot `kernel_stack` (with canary at `kernel_stack_bottom`).
- In Experiment 6, process 0 stays permanently in `PROC_RUNNING` (even while a user process executes via `user_run()`, or once Experiment 7 introduces enforced state transitions, where the full kernel/user state machine is defined).

## Consequences
### Positive
- `proc_current()` is never `NULL` after `proc_init()`, simplifying IRQ0 tick accounting and syscall handlers.
- Every user process launched by the kernel has a valid parent (`ppid = 0`) in `proc_table[0]`, and `sys_procinfo(0, ...)` works uniformly.

### Negative
- While a single user process runs in Experiment 6, `proc_table[0]` remains `PROC_RUNNING` alongside the user process (`PROC_RUNNING`) until Experiment 7 enforces single-running-process transitions and scheduling.

## References
- `kernel/core/pcb.c`
- `docs/EXP06-PCB.md`

---

## ADR-018: Table-Driven Process State Machine, Single Writer, Events, and PID 0 Exemption

## Status
Accepted

## Context
In Experiment 6, `proc_set_state()` accepted any target state `1..5` directly, allowing impossible jumps (such as `ZOMBIE -> RUNNING` or `NEW -> ZOMBIE`), leaving state invariants unenforced, and offering no transition audit log. Experiment 7 introduces a formal process state machine covering `UNUSED`, `NEW`, `READY`, `RUNNING`, `BLOCKED`, and `ZOMBIE`.

## Decision
1. **Table-driven transitions (`next_state[6][10]`)**: Legal transitions are specified as a static `6 x 10` lookup matrix indexed by `(current_state, event)`, with `-1` for every illegal `(state, event)` pair. Only the 12 legal pairs transition:
   - `UNUSED + ALLOC -> NEW`, `NEW + ADMIT -> READY`, `NEW + ABORT -> UNUSED`
   - `READY + DISPATCH -> RUNNING`, `READY + KILL -> ZOMBIE`
   - `RUNNING + PREEMPT -> READY`, `RUNNING + BLOCK -> BLOCKED`, `RUNNING + EXIT -> ZOMBIE`, `RUNNING + KILL -> ZOMBIE`
   - `BLOCKED + WAKE -> READY`, `BLOCKED + KILL -> ZOMBIE`
   - `ZOMBIE + REAP -> UNUSED`
2. **Events rather than raw target states**: Callers pass `enum proc_event` (`kernel/core/procevent.h`) to `proc_apply_event()`, never raw `enum proc_state` values. Illegal `(state, event)` combinations fail loudly with `PANIC("illegal event %s in state %s (pid %u)")`.
3. **Only one writer of `->state`**: `proc_apply_event()` in `kernel/core/pcb.c` is the sole function permitted to write `p->state` (`proc_set_state()` is removed). A static lint check (`scripts/check-state-writes.sh`, invoked by `make lint`) fails the build if any source outside `kernel/core/pcb.c` (and `tests/unit/`) assigns to `->state` or `.state`.
4. **Post-transition invariants (`I1..I6`) & trace ring buffer**: Every legal transition appends an entry `{seq, pid, from, to, event}` to a 32-entry ring buffer and calls `proc_check_invariants()`, which `PANIC`s on any violation of `I1..I6`.
5. **Exemption of kernel PID 0**: Per ADR-017, `proc_table[0]` (`"kernel"`) retains `PROC_RUNNING` permanently and never goes through `proc_apply_event()`. PID 0 is excluded from invariants `I1..I6` except where explicitly named: `I2` requires `proc_current()` to equal `proc_table[0]` whenever no `pid >= 1` process is `RUNNING`, and `I6` accepts slot `0` as a valid live parent while PID 0 itself has `parent == -1`.

## Consequences
### Positive
- Every state change passes through one auditable gate with compile-time/lint enforcement against bypasses.
- Transition bugs and invariant violations (`I1..I6`) fail immediately with exact diagnostic context instead of corrupting scheduler state.
- The 32-entry transition ring buffer provides deterministic post-mortem and trace inspection (`proc_trace_dump_pid()`).

### Negative
- Direct state assignment is forbidden even in ad-hoc debugging helpers outside `TEST_BUILD` unit hooks.

## References
- `include/myos/procstate.h`
- `kernel/core/procevent.h`
- `kernel/core/pcb.c`
- `scripts/check-state-writes.sh`
- `docs/EXP07-STATE-MACHINE.md`

---

## ADR-019: Watchdog Charges CPU Time, Not Wall-Clock Time

## Status
Accepted

## Context
Experiment 5b/6 enforced the `USER_MAX_TICKS = 50` watchdog limit using a wall-clock deadline (`g_user_deadline = pit_ticks() + USER_MAX_TICKS`). Once Experiment 7 introduces `sys_sleep(ticks)` (which puts a process into `PROC_BLOCKED` for up to `MAX_SLEEP_TICKS = 1000` ticks), a wall-clock deadline would falsely kill any process that sleeps longer than 50 ticks even though it consumed almost no CPU time.

## Decision
- Remove `g_user_deadline` and wall-clock watchdog comparisons.
- Charge `cur->cpu_ticks++` in the PIT IRQ0 handler **only** when `cur->pid != 0` and `cur->state == PROC_RUNNING`. Time spent in `PROC_BLOCKED` (or `PROC_READY` / `PROC_NEW` / `PROC_ZOMBIE`) is never charged to `cpu_ticks`.
- Trigger the watchdog (`"USER KILLED: CPU time limit exceeded\n"` followed by `user_exit(USER_STATUS_WATCHDOG)`) only when `user_is_running() && ((tf->cs & 3U) == 3U) && (cur->pid != 0U) && (cur->state == PROC_RUNNING) && (cur->cpu_ticks > USER_MAX_TICKS)`.
- Keep `ticks_after()` (`kernel/include/pit.h`) for wrap-safe sleep wake-up deadline comparisons (`ticks_after(now, wake_tick) || (now == wake_tick)`).

## Consequences
### Positive
- Sleeping user processes (`sys_sleep(60)`, up to `MAX_SLEEP_TICKS = 1000`) are never killed for blocking.
- Infinite CPU loops (`evil_loop`) still terminate reliably after `50` CPU ticks (`0.5 s` at `100 Hz`).

### Negative
- None; `cpu_ticks` now reflects actual CPU consumption rather than elapsed wall time.

## References
- `kernel/drivers/pit.c`
- `kernel/core/pcb.c`
- `kernel/core/user.c`
- `docs/EXP07-STATE-MACHINE.md`

---

## ADR-020: `sys_sleep` Without a Scheduler (Blocking on Process Kernel Stack)

## Status
Accepted (Temporary until Experiment 9 scheduler)

## Context
Experiment 7 requires real `RUNNING -> BLOCKED -> READY -> RUNNING` transitions via `sys_sleep(ticks)`, even though multi-process scheduling and `switch_to()` are not implemented until Experiment 9.

## Decision
- In `sys_sleep(ticks)`:
  - Reject ring-0 callers (`!ctx->from_user`) with `-EPERM` and `ticks > MAX_SLEEP_TICKS` (`1000`) with `-EINVAL`.
  - Treat `ticks == 0` as `sys_yield()` (`PREEMPT -> DISPATCH`), returning `0` immediately.
  - Otherwise set `wait_reason = PROC_WAIT_SLEEP`, `wake_tick = now + ticks`, apply `PROC_EV_BLOCK` (`RUNNING -> BLOCKED`, restoring `proc_current()` to kernel PID 0 per `I2`), and idle inside the syscall on the process's own 8 KiB kernel stack:
    `while (p->state == PROC_BLOCKED) { hal_irq_enable(); hal_wait_for_interrupt(); }`
  - Because the CPU is already at `CPL=0`, PIT IRQ0 interrupts the `hlt` loop without a stack switch (pushing a ring-0 frame onto the same process kernel stack). `pit_irq_handler()` calls `proc_wake_expired()`, which applies `PROC_EV_WAKE` (`BLOCKED -> READY`) once `ticks_after(now, wake_tick) || (now == wake_tick)`.
  - Once `p->state != PROC_BLOCKED`, `sys_sleep` calls `hal_irq_disable()`, applies `PROC_EV_DISPATCH` (`READY -> RUNNING`), and returns `0` through the normal `iret` path (which restores ring-3 `EFLAGS` with `IF=1`).
- Experiment 9 replaces this single-process `hlt` wait loop with a scheduler invocation (`schedule()` / `switch_to()`) so other `READY` processes run while the caller is `BLOCKED`.

## Consequences
### Positive
- Exercises genuine `BLOCKED`/`WAKE`/`READY`/`DISPATCH` transitions and nested ring-0 timer interrupts on per-process kernel stacks without needing full context switching yet.
- Keeps the CPU idle in `hlt` rather than busy-spinning during sleep.

### Negative
- No other user process can run while one process is sleeping until Experiment 9 introduces `switch_to()`.

## References
- `kernel/syscall/syscall.c`
- `kernel/core/pcb.c`
- `kernel/drivers/pit.c`
- `docs/EXP07-STATE-MACHINE.md`
