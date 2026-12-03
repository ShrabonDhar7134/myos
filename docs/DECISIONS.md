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
Superseded by ADR-021 (Replaced in Experiment 8a by `sched_run()`, `sched()`, and `swtch()` — see ADR-021, ADR-022, ADR-023)

## Context
Experiment 7 required real `RUNNING -> BLOCKED -> READY -> RUNNING` transitions via `sys_sleep(ticks)`, even though multi-process context switching had not yet been implemented.

## Decision
- In `sys_sleep(ticks)`:
  - Reject ring-0 callers (`!ctx->from_user`) with `-EPERM` and `ticks > MAX_SLEEP_TICKS` (`1000`) with `-EINVAL`.
  - Treat `ticks == 0` as `sys_yield()` (`PREEMPT -> DISPATCH`), returning `0` immediately.
  - Otherwise set `wait_reason = PROC_WAIT_SLEEP`, `wake_tick = now + ticks`, apply `PROC_EV_BLOCK` (`RUNNING -> BLOCKED`, restoring `proc_current()` to kernel PID 0 per `I2`), and idle inside the syscall on the process's own 8 KiB kernel stack:
    `while (p->state == PROC_BLOCKED) { hal_irq_enable(); hal_wait_for_interrupt(); }`
  - Because the CPU is already at `CPL=0`, PIT IRQ0 interrupts the `hlt` loop without a stack switch (pushing a ring-0 frame onto the same process kernel stack). `pit_irq_handler()` calls `proc_wake_expired()`, which applies `PROC_EV_WAKE` (`BLOCKED -> READY`) once `ticks_after(now, wake_tick) || (now == wake_tick)`.
  - Once `p->state != PROC_BLOCKED`, `sys_sleep` calls `hal_irq_disable()`, applies `PROC_EV_DISPATCH` (`READY -> RUNNING`), and returns `0` through the normal `iret` path (which restores ring-3 `EFLAGS` with `IF=1`).
- **Replacement (Experiment 8a)**: Replaced in Experiment 8a by the cooperative scheduler loop (`sched_run()` on `g_sched_ctx`), `sched()`, and stack-switching `swtch()`, plus removal of `g_kernel_ctx` / `usermode_enter_asm` / `usermode_return_asm` / `user_exit` and the in-syscall `hlt` loop. `sys_sleep()` now applies `PROC_EV_BLOCK` and calls `sched()`, allowing other `READY` processes to run while the caller sleeps, and `sched_run()` executes the single `sti; hlt; cli` idle path only when no process is `READY` and at least one is `BLOCKED`.

## Consequences
### Positive
- Exercises genuine `BLOCKED`/`WAKE`/`READY`/`DISPATCH` transitions and nested ring-0 timer interrupts on per-process kernel stacks without needing full context switching yet.
- Keeps the CPU idle in `hlt` rather than busy-spinning during sleep.

### Negative
- No other user process can run while one process is sleeping until Experiment 8a introduces `sched_run()` and `swtch()`.

## References
- `kernel/syscall/syscall.c`
- `kernel/core/pcb.c`
- `kernel/drivers/pit.c`
- `docs/EXP07-STATE-MACHINE.md`
- Superseded by ADR-021, ADR-022, ADR-023

---

## ADR-021: Scheduler Context Design (xv6-Style Cooperative Stack Switch)

## Status
Accepted

## Context
Experiments 5b–7 used a single-user `setjmp`/`longjmp`-style launcher (`user_run` + `g_kernel_ctx` + `usermode_enter_asm`/`usermode_return_asm` + `user_exit`), which could run only one user process at a time and kept `sys_sleep` idling on the sleeper's own kernel stack (ADR-020). Experiment 8a establishes the multi-process foundation so multiple user processes can coexist, yield, and sleep while yielding the CPU to other `READY` processes.

## Decision
- Adopt an **xv6-style scheduler context architecture**:
  - Each user process (`pid >= 1`) has its own 8 KiB kernel stack (`proc_kstacks[slot][8192]`) and a saved kernel context pointer `struct cpu_ctx *ctx` in `struct pcb`.
  - `struct cpu_ctx` (`20` bytes) describes the saved stack frame layout pushed by `swtch()`: `{ uint32_t edi, esi, ebx, ebp, eip; }`. Only callee-saved registers (`EDI`, `ESI`, `EBX`, `EBP`) and the return `EIP` are saved on the stack; the caller already treats `EAX`, `ECX`, `EDX` as caller-saved under the i386 SysV/cdecl ABI.
  - The kernel process (`pid 0`) owns the scheduler loop `sched_run()` running on the 16 KiB boot `kernel_stack`, with its saved context pointer `struct cpu_ctx *g_sched_ctx`.
  - A process gives up the CPU **only** by transitioning out of `PROC_RUNNING` via `proc_apply_event()` and calling `sched()`, which calls `swtch(&prev->ctx, g_sched_ctx)` to return to the scheduler loop.
  - Processes **never switch directly to each other**; every context switch passes through `g_sched_ctx` (`process A -> sched_run -> process B`).
  - Newly spawned user processes have a fabricated kernel stack: a 76-byte ring-3 `struct trapframe` at `kstack_top - 76` (`CS=0x1B`, `SS/DS/ES/FS/GS=0x23`, `EFLAGS=0x202`, `EIP=entry_offset`, `USERESP=USER_STACK_TOP`) and a 20-byte `struct cpu_ctx` directly below it (`edi=esi=ebx=ebp=0`, `eip=proc_first_entry`). On first dispatch, `swtch()` returns into `proc_first_entry`, which jumps to `isr_return` to pop the trapframe and `iret` to ring 3.
  - Invariant **I7**: `g_sched_ctx` is non-`NULL` whenever a user process has been switched in and remains active in the scheduler loop (`sched()` asserts `g_sched_ctx != NULL`).
  - Remove `g_kernel_ctx`, `usermode_enter_asm`, `usermode_return_asm`, `user_exit`, and `g_user_running`. `user_run(img)` becomes a compatibility wrapper that calls `proc_spawn_user(img, 0)`, `sched_run()`, and returns the recorded exit status.

## Consequences
### Positive
- Clean separation between kernel-stack execution (`proc_kstacks[slot]`) and the scheduler loop (`kernel_stack`), eliminating nested longjmp hacks.
- Enables true multi-process concurrency for `sys_yield()`, `sys_sleep()`, and upcoming `fork()`/`exec()`/`wait()` in Experiment 8b.
- Every context switch returns to a single central loop (`sched_run()`) that checks stack canaries, updates `GDT` user base and `TSS.esp0`, and reaps kernel children (`ppid == 0`).

### Negative
- Two `swtch()` calls occur per process-to-process transition (`A -> sched_run -> B`) instead of one direct `A -> B` switch; negligible at MyOS's scale and much simpler to reason about and verify invariants.

## Alternatives Considered
- **Direct process-to-process `swtch(prev, next)`**: Rejected — complicates stack-canary checking on exit, zombie reaping (a dying process cannot safely free its own active kernel stack), and `idle` handling when no process is `READY`.
- **Hardware x86 TSS task-gate switching**: Rejected — slower, non-portable across architectures (ARM64 HAL), and unnecessary.

## References
- `kernel/arch/x86/swtch.S`, `kernel/arch/x86/swtch.h`
- `kernel/core/sched.c`, `kernel/core/sched.h`
- `kernel/core/user.c`, `kernel/core/pcb.c`
- `docs/EXP08A-SCHEDULER-CORE.md`

---

## ADR-022: Concurrency by Disabling Interrupts (Single CPU)

## Status
Accepted

## Context
MyOS currently targets a uniprocessor (single-CPU) 32-bit x86 system. Shared kernel state (`proc_table`, `s_trace_ring`, `g_ticks`, `g_sched_ctx`, `s_last_slot`) is accessed both from kernel threads/syscalls and from the PIT IRQ0 interrupt handler (`proc_account_tick`, `proc_wake_expired`). Without explicit interrupt-discipline invariants, an interrupt arriving mid-transition or mid-switch could observe torn PCB/scheduler state or lose a wakeup before `hlt`.

## Decision
Enforce single-CPU mutual exclusion by disabling maskable interrupts (`IF=0`) across all kernel-data critical sections, expressed as six numbered invariants:

- **(K1)** All shared kernel data (`proc_table`, trace ring `s_trace_ring`, tick counters `g_ticks` / `cpu_ticks`) is accessed only with `IF=0`, except by the IRQ0 handler which runs with `IF=0` by hardware construction (all IDT entries are 32-bit Interrupt Gates).
- **(K2)** User processes execute at ring 3 (`CPL=3`) with `IF=1` (`EFLAGS = 0x202`, `IOPL=0`).
- **(K3)** The scheduler loop (`sched_run()`) runs with `IF=0` everywhere except for the single `sti; hlt` idle instruction pair (`hal_wait_for_interrupt()`), immediately followed by `cli` (`hal_irq_disable()`).
- **(K4)** `swtch()` is always called with `IF=0` (both from `sched_run()` and from `sched()`).
- **(K5)** A running user process blocks or yields only by transitioning out of `PROC_RUNNING` via `proc_apply_event()` and then calling `sched()`, all with `IF=0`.
- **(K6)** No kernel function may return to user mode with `IF=0` incorrectly: every return to ring 3 goes through `iret` (either via `isr_return` on `proc_first_entry` or on trap/syscall exit), which atomically restores the user's `EFLAGS` (`IF=1`).

### Why `(K3)`'s `sti; hlt` Has No Lost-Wakeup Race
Per Intel SDM Vol. 2B (`STI — Set Interrupt Flag`), executing `STI` when `IF=0` delays the enabling of external maskable interrupts until **after the immediately following instruction completes** (a one-instruction interrupt shadow). In the sequence `sti; hlt`:
1. While `sched_run()` checks `sched_pick_next()` and `has_blocked_process()` with `IF=0`, no `WAKE` interrupt can arrive between the check and `hlt`.
2. `sti` sets the interrupt shadow so no IRQ can be delivered *between* `sti` and `hlt`.
3. `hlt` enters the halted state and the interrupt shadow expires, so any pending or subsequent IRQ0 immediately wakes the CPU, enters the IDT Interrupt Gate (`IF=0`), runs `proc_wake_expired()`, and returns to the instruction right after `hlt`, which is `cli` (`hal_irq_disable()`).
4. Thus a `WAKE` event can never be missed before `hlt` sleeps.

## Consequences
### Positive
- Simple, lock-free critical sections on uniprocessor x86 with zero deadlock risk.
- Eliminates race conditions between `sched_run()` / `sched()` and `pit_irq_handler()`.

### Negative
- Interrupts remain masked while inside the kernel (`IF=0`), increasing interrupt latency if long kernel operations are added later.
- Will require spinlocks alongside interrupt disabling if SMP is ever introduced.

## Alternatives Considered
- **Fine-grained spinlocks with `IF=1` in kernel**: Rejected — unnecessary complexity on a single CPU and prone to IRQ-reentrancy deadlocks without disciplined `spin_lock_irqsave`.

## References
- Intel SDM Vol. 2B (`STI`, `HLT`, `IRET`)
- `kernel/arch/x86/hal.c` (`hal_wait_for_interrupt`)
- `kernel/core/sched.c`

---

## ADR-023: Deterministic Round-Robin Dispatch Order by Slot Index

## Status
Accepted

## Context
When multiple user processes are `PROC_READY`, `sched_run()` needs a deterministic, starvation-free selection rule that is pure and unit-testable on the host without hardware dependencies. Because processes are stored in `proc_table[MAX_PROCS]` (`MAX_PROCS = 16`, slot `0` reserved for kernel PID `0`, slots `1..15` for user processes) and freed slots are reused lowest-free-first while PIDs increase monotonically (ADR-016), slot order and PID order can differ after exits and respawns.

## Decision
- Implement pure function `int sched_pick_next(const struct pcb *table, uint32_t nslots, uint32_t last_slot)`:
  - Scans slots starting at `(last_slot + 1) % nslots` and wrapping around through `last_slot` (checking up to `nslots` steps), **always skipping slot `0`** (kernel).
  - Skips `PROC_UNUSED`, `PROC_NEW`, `PROC_BLOCKED`, `PROC_ZOMBIE`, and `PROC_RUNNING`.
  - Returns the **smallest slot index greater than `last_slot` (wrapping around past slot `0` back to `1..last_slot`)** whose state is `PROC_READY`, or `-1` if no user slot is `PROC_READY`.
- **Rule is by SLOT index, not PID**: Once a slot is freed and reused for a new process, a higher-numbered PID placed into a lower slot index (e.g., PID `5` in slot `1`) will precede an older lower-PID process residing in a higher slot index (e.g., PID `2` in slot `3`) when scanning wraps past `0`.
- Inside `sched_run()`:
  - If `sched_pick_next()` returns a valid slot `s > 0`, `last_slot` is updated to `s` and that process is dispatched.
  - If `sched_pick_next()` returns `-1` and at least one user slot (`1..15`) is `PROC_BLOCKED`, the scheduler idles via `sti; hlt; cli` (ADR-022 K3).
  - If `sched_pick_next()` returns `-1` and no user slot is `PROC_BLOCKED` (no live runnable/blocked user process remains after kernel-child reaping), `sched_run()` returns.

## Consequences
### Positive
- Completely deterministic and starvation-free round-robin over active `READY` slots.
- O(`MAX_PROCS`) = O(16) bounded execution with zero dynamic allocation and zero hardware coupling (host unit-testable).

### Negative
- Dispatch order follows slot index rather than strict PID creation order after slot reuse (documented as expected behaviour).
- No priorities or time-slice preemption yet (out of scope for Experiment 8a; timer preemption and priorities arrive in Experiment 9).

## Alternatives Considered
- **Always scan from slot 1**: Rejected — would starve higher-numbered slots whenever slot 1 yields and remains `READY`.
- **Scan by smallest/next PID**: Rejected — requires sorting or tracking PIDs across wrap/gaps instead of a simple bounded circular scan over `proc_table`.

## References
- `kernel/core/sched.c`, `kernel/core/sched.h`
- `tests/unit/test_sched.c`

---

## ADR-024: FPU/SIMD Disabled for User Mode Until Lazy FPU Switching

## Status
Accepted (Temporary until hardening phase / lazy FPU switching)

## Context
Context switching (`swtch()`) saves and restores only general-purpose integer callee-saved registers (`EDI`, `ESI`, `EBX`, `EBP`, `EIP`, `ESP`). It does **not** save or restore x87 FPU (`ST0..ST7`), MMX, or SSE (`XMM0..XMM7`) register state. Leaving FPU/SIMD instructions enabled in ring 3 without per-process `FXSAVE`/`FXRSTOR` state isolation creates a covert channel and silent register corruption between processes: process B could read floating-point or SIMD values left behind by process A, or overwrite A's values across a yield/sleep.

## Decision
- During scheduler execution (`sched_run()`), explicitly disable x87/MMX and SSE/SIMD execution for ring 3 (saving `CR0`/`CR4` on entry and restoring them on exit so ring-0 `exp05a` exception register dumps retain `CR0=0x00000011`):
  - Set `CR0.EM` (bit 2, Emulation) and `CR0.TS` (bit 3, Task Switched).
  - Clear `CR4.OSFXSR` (bit 9) and `CR4.OSXMMEXCPT` (bit 10).
- Build the kernel with `-mgeneral-regs-only` (already enforced in `Makefile` `CFLAGS`) so kernel code itself never emits x87/MMX/SSE instructions.
- Under these control bits (Intel SDM Vol. 3A, Section 2.5 & Table 2-2):
  - Ring-3 x87/MMX instructions (e.g., `fld1`) raise **`#NM` (Device Not Available, vector 7, no error code)**.
  - Ring-3 SSE instructions (e.g., `pxor %xmm0, %xmm0`) raise **`#UD` (Invalid Opcode, vector 6, no error code)**.
  - Both are caught by `exception_handler()` as ring-3 user faults (`USER FAULT`), terminating the offending process cleanly via `proc_exit_current(0x100 | vector)` (`0x107` / `0x106`).

## Consequences
### Positive
- Eliminates cross-process FPU/MMX/SSE register leakage and covert channels without adding `512`-byte `FXSAVE` buffers to every PCB yet.
- Fails loudly and deterministically (`#NM` / `#UD`) if any ring-3 binary attempts to use floating-point or SIMD instructions.

### Negative
- Ring-3 programs cannot use x87/MMX/SSE floating-point operations until lazy FPU switching (`TS` trap + `FXSAVE`/`FXRSTOR`) is implemented in the hardening phase.

## Alternatives Considered
- **Eager `FXSAVE`/`FXRSTOR` on every `swtch()`**: Rejected — enlarges `struct pcb` / kernel stacks by 512 bytes (16-byte aligned) and adds context-switch cost before userland uses FPU.
- **Leave FPU/SIMD enabled without saving**: Rejected — leaks sensitive register state across user processes (covert channel) and corrupts FPU calculations across context switches.

## References
- Intel SDM Vol. 3A, Section 2.5 ("Control Registers"), Table 2-2 ("x87 FPU and SIMD Floating-Point Control Bits")
- `kernel/arch/x86/hal.c`
- `user/tests/evil_fpu.S`, `user/tests/evil_sse.S`
- `docs/THREAT_MODEL.md`

---

## ADR-025: User-Mode Deferred Timer Preemption at Interrupt Return (Experiment 9)

## Status
Accepted

## Context
Experiments 8a and 8b established cooperative context switching (`sched_run()` / `sched()` / `swtch()`) and full process lifecycle management (`fork()`, `exec()`, `wait()`/`waitpid()`). Under cooperative scheduling alone, a CPU-bound user process that never calls `yield()` or blocks can monopolize the CPU until the `USER_MAX_TICKS = 50U` watchdog kills it (`ADR-019`). Two kernel mechanisms in MyOS constrain how PIT IRQ0 preemption may be added:
1. `dispatch_hardware_irq()` (`kernel/arch/x86/irq.c`) sends `pic_send_eoi(irq)` **after** the registered IRQ handler returns. Switching out directly inside `pit_irq_handler()` would either leave IRQ0 un-acknowledged in the 8259A PIC (freezing ticks while another process runs) or send a duplicate EOI when the interrupted process later resumes.
2. `sched_run()` idles in `sti; hlt` with `proc_current()` equal to kernel PID `0` (`s_running_user == NULL`), and all shared kernel data (`proc_table`, child lists, VGA, serial, trace ring) relies on `IF=0` uniprocessor exclusion rather than spinlocks (`ADR-022`).

## Decision
Implement **Design C — Deferred Scheduling at Interrupt Return, Restricted to Ring 3**:
- **User-mode-only preemption**: Quantum accounting (`sched_account_quantum_tick(tf)`) and deferred preemption (`sched_maybe_preempt(tf)`) act **only** when `(tf->cs & 3U) == 3U` (interrupt originated from Ring 3), `cur->pid != 0U`, and `cur->state == PROC_RUNNING`. Ring-0 execution and the kernel idle `sti; hlt` context are never preempted.
- **Deferred scheduling & single PIC EOI**: `pit_irq_handler()` increments `g_ticks`, performs `proc_account_tick()`, `proc_wake_expired()`, and watchdog checks, then decrements `cur->time_slice` without calling `sched()`, raising a pending-reschedule flag when `time_slice` reaches `0U`. Normal return allows `dispatch_hardware_irq()` to send **one** `pic_send_eoi(PIT_IRQ)`. `isr_dispatch()` then invokes `sched_maybe_preempt(tf)` before returning through `isr_common_stub` / `isr_return` (`iret`).
- **Three-tick quantum & lifecycle**: Define `SCHED_QUANTUM_TICKS = 3U` (~30 ms at 100 Hz). `proc_alloc()` initializes new/forked PCBs to `SCHED_QUANTUM_TICKS`, and `proc_activate()` centralizes reloading `time_slice = SCHED_QUANTUM_TICKS` and clearing the pending-reschedule flag on every dispatch (`ADMIT`, `PREEMPT`, `WAKE`). `fork()` leaves the parent's remaining quantum intact; `exec()` preserves the caller's remaining quantum; when a sole `RUNNING` process hits `time_slice == 0U` with no other `PROC_READY` process, `sched_maybe_preempt()` reloads `time_slice` in-place without a wasted `swtch()`.
- **Equal-priority round-robin**: Dispatch order continues using slot-order round-robin (`ADR-023`); `pcb.priority` remains ignored (`0U`) in Experiment 9.
- **Kernel non-preemptibility & `IF=0`**: Preserve `ADR-022` (`IF=0` across syscalls, exceptions, IRQs, and `swtch()`); no preemption counter or spinlocks are added.
- **Watchdog compatibility**: Keep `USER_MAX_TICKS = 50U` cumulative CPU-tick enforcement and early EOI before `proc_exit_current(USER_STATUS_WATCHDOG)`.

## Consequences
### Positive
- Fair, starvation-free CPU sharing among CPU-bound Ring-3 processes while preserving full GPR, segment, flag, and user-stack state across arbitrary preemption points.
- Clean single-EOI ordering and strict adherence to `ADR-021`, `ADR-022`, `ADR-023`, and `check-sched-rules.sh` (`sched()` remains encapsulated inside `kernel/core/sched.c`).

### Negative
- Long-running kernel syscalls remain non-preemptible until a future preemptible-kernel or SMP phase.

## References
- `kernel/core/sched.c`, `kernel/core/sched.h`
- `kernel/drivers/pit.c`, `kernel/arch/x86/irq.c`
- `kernel/core/pcb.c`, `docs/EXP09-SCHEDULER.md`

---

## ADR-026: Kernel Synchronization Primitives, Shared Wait Queues, and Opaque Handles (Exercise 11a)

## Status
Accepted

## Context
MyOS needs sleeping kernel mutexes and counting semaphores integrated with the uniprocessor `IF=0` kernel execution model (`ADR-022`), table-driven PCB state machine (`ADR-018`), and disjoint 1 MiB Ring-3 memory sandboxes (`ADR-013`). Replicating `{slot, pid}` FIFO queue code separately for IPC and synchronization would duplicate critical waiter validation logic.

## Decision
1. **Shared generic wait queues (`kernel/core/waitq.[ch]`)**: Extract `{slot, pid}` FIFO queue operations (`kwaitq_*`, `kwaitq_wake_one` with nullable `struct pcb **woken_out`, `kwaitq_wake_all`) for shared use by IPC and kernel synchronization without introducing backwards dependencies.
2. **Scheduler encapsulation (`proc_block_current`)**: Extend `enum proc_wait_reason` (`PROC_WAIT_MUTEX`, `PROC_WAIT_SEM`) and invariant `I3` in `pcb.c`; route all blocking from `sync.c` through `proc_block_current()` in `pcb.c` so `sched()` stays confined to approved callers (`check-sched-rules.sh`).
3. **Mutex direct ownership handoff & permanent poisoning**: `kmutex_unlock()` transfers ownership directly to the oldest eligible FIFO waiter while keeping `locked = true` (`zero` barging window); recursive acquisition returns `-EDEADLK`; dying owners (`RUNNING` or post-handoff `READY`) permanently poison the mutex, wake all blocked waiters into `pending`, and cause `-EOWNERDEAD` returns without recovery.
4. **Counting semaphore `S1–S3` pending-reservation model**: Track woken unconsumed waiters in `pending` (`pending.len <= count`, `waiters.len > 0 ==> count == pending.len`, newcomers allowed only when `count > pending.len`) with FIFO wakeup selection, anti-barging, and exact-once token redistribution via `sync_on_proc_exit()`.
5. **Generation-tagged global opaque handles**: Allocate mutexes (`16`) and semaphores (`16`) from static tables encoded as `[type:4][gen:20][slot:8]`, retiring slots permanently at `SYNC_MAX_GEN` (`0xFFFFFU`) and offering copyout-failure rollback helpers (`sync_*_rollback`). Handles are globally accessible across Ring-3 processes until Phase B per-process capability ACLs.

## References
- `kernel/core/waitq.h`, `kernel/core/waitq.c`
- `kernel/sync/sync.h`, `kernel/sync/sync.c`
- `include/myos/sync.h`, `include/myos/errno.h`
- `kernel/core/pcb.h`, `kernel/core/pcb.c`
- `docs/EXP11-SYNC.md`

---

## ADR-027: Syscall 24 (`SYS_SYNC_TEST_OP`) Test-Only Shared State Instead of General Shared Memory (Exercise 11b)

## Status
Accepted

## Context
Every Ring-3 process in MyOS currently executes inside a disjoint 1 MiB segmented memory slot (`ADR-013`) until paging/shared memory in Experiment 13. Independent forked Ring-3 workers therefore cannot read or write common user-space counters or event logs directly to prove mutex mutual exclusion, lost-update races, semaphore concurrency bounds, or FIFO acquisition order.

## Decision
1. **Narrow `TEST_BUILD`-only test syscall (`SYS_SYNC_TEST_OP = 24`)**: Provide a small fixed-size shared test counter, active-worker gauge, and 32-entry FIFO log inside `#ifdef TEST_BUILD` in `kernel/sync/sync.c` without using mutexes or semaphores internally.
2. **Production exclusion**: Production builds leave `s_syscall_table[SYS_SYNC_TEST_OP].handler == NULL`, always returning `-ENOSYS` and omitting all shared test globals, cleanup kill hooks, and test user binaries.
3. **No general shared memory / no user kill syscall**: Defer shared memory until paging (`Experiment 13`) and keep process-death verification confined to `#ifdef TEST_SYNC_CLEANUP` kernel hooks (`kernel/core/sched.c`).

## References
- `include/myos/syscall.h`, `include/myos/sync.h`
- `kernel/syscall/syscall.c`, `kernel/sync/sync.c`, `kernel/core/sched.c`
- `user/tests/syncdemo.c`, `user/tests/synccleanup.c`, `docs/EXP11-SYNC.md`

---

## ADR-028: Kernel Banker's Algorithm Subsystem, Pre-Grant State, and Query Privacy (Experiment 12)

## Status
Accepted

## Context
Experiment 12 requires deadlock-avoidance resource management via Banker's Algorithm across up to 15 user processes and three abstract resource classes (`R0..R2`), integrated with MyOS's 112-byte static PCB layout (`_Static_assert(sizeof(struct pcb) == 112)`), uniprocessor `IF=0` concurrency (`ADR-022`), table-driven process state machine (`ADR-018`), and shared FIFO wait queues (`kernel/core/waitq.[ch]`, `ADR-026`). Blocking requests that succeed asynchronously when another process releases resources or exits must neither lose their request parameters nor allocate resources twice upon syscall resumption, and production queries must not leak other processes' claims or allocations.

## Decision
1. **Kernel-private subsystem separate from `struct pcb` (`kernel/resource/banker.[ch]`):** Store `Total[3]`, `Available[3]`, per-slot `{registered, pid, max[3], allocation[3], need[3], req_state, pending_pid, pending_req[3]}`, and a shared `struct kwaitq waiters` inside `struct banker_state` so `sizeof(struct pcb) == 112` and all PCB offsets remain untouched. Kernel slot `0` (PID `0`) never participates.
2. **Explicit opt-in blocking (`BANKER_FLAG_BLOCK`) & pre-grant state (`BANKER_REQ_GRANTED`):** Requests exceeding `Need` fail immediately with `-EINVAL`. Valid requests that are unavailable or unsafe return `-EAGAIN` / `-EDEADLK` unless `BANKER_FLAG_BLOCK` is set. When `banker_retry_waiters_locked()` finds an eligible FIFO waiter whose tentative allocation passes the non-mutating safety check, it commits the allocation immediately under `IF=0`, sets `req_state = BANKER_REQ_GRANTED`, removes the waiter from `kwaitq`, and wakes the PCB via `proc_apply_event(p, PROC_EV_WAKE)` (`PROC_WAIT_BANKER`). Resuming inside `banker_request_locked()` recognizes `BANKER_REQ_GRANTED` and returns `0` without double-allocating; if killed while `PROC_READY` before returning to user mode, `banker_on_proc_exit()` reclaims `Allocation` once.
3. **Selective FIFO retry:** Scan `s_banker.waiters` in FIFO arrival order against the progressively updated `Available` vector, leaving unavailable/unsafe requests queued while allowing smaller eligible requests behind them to proceed (noting possible starvation of large requests under continuous small-request traffic).
4. **Lifecycle integration:** `fork()` leaves the child unregistered; successful `exec()` calls `banker_on_proc_exec()` only after `proc_load_user_image()` succeeds; transitions to `PROC_ZOMBIE` and `PROC_UNUSED` call idempotent `banker_on_proc_exit()`.
5. **Query privacy & `TEST_BUILD` separation:** Production `SYS_RES_QUERY` (28) returns `struct banker_query` containing only global `Total`/`Available` and the caller's own registration/vectors. Full matrix inspection (`RES_TEST_OP_SNAPSHOT`) is gated behind `SYS_RES_TEST_OP` (29), which compiles only under `TEST_BUILD` and returns `-ENOSYS` in production (`ADR-027` pattern).

## Consequences
### Positive
- Zero bloat or ABI breakage in `struct pcb`, zero unchecked user pointers retained across `sched()`, and zero double-allocation races on wakeup.
- Reuses `kwaitq`, `proc_block_current()`, `proc_apply_event()`, `ksafe.h`, and `uaccess` without duplicating synchronization or scheduling primitives.

### Negative
- Large blocked requests can starve behind continuous smaller safe requests; manages only the three abstract Banker resource classes (not mutexes, semaphores, IPC, or `waitpid`).

## References
- `include/myos/resource.h`, `include/myos/syscall.h`
- `kernel/resource/banker.h`, `kernel/resource/banker.c`
- `kernel/core/pcb.c`, `kernel/core/user.c`, `kernel/syscall/syscall.c`
- `tests/unit/test_banker.c`, `user/tests/bankerdemo.c`, `user/tests/bankercleanup.c`
- `docs/EXP12-RESOURCE-ALLOC.md`

---

## ADR-029: 32-Bit Identity-Mapped Paging Activation Before Interrupt Enable and `PMM-MAP-1` (Experiment 13 M2.1–M2.2)

## Status
Accepted

## Context
Experiment 13 transitions MyOS from unpaged protected mode (`CR0.PG=0`, `CR0.WP=0`) to 32-bit non-PAE 4 KiB paging (`CR0.PG=1`, `CR0.WP=1`, `CR4.PSE=0`, `CR4.PAE=0`) while preserving GDT-segmented Ring-3 process slots (`ADR-013`), existing kernel stacks in `.bss`, VGA at `0xB8000`, the `UACCESS_LOW..UACCESS_HIGH` + canary window (`0x00200000..0x00300FFF`), and all Experiment 3–12 boot invariants. Enabling paging before a general direct physical map (M3) exists also creates a hazard if kernel code dereferences arbitrary PMM-returned `paddr_t` values once `CR0.PG=1`.

## Decision
1. **Static 6-frame pre-2 MiB identity map (`kernel/mm/paging.[ch]`):** Validate and reserve `[0x00200000, 0x00301000)` and `[0x00400000, 0x01300000)` atomically before reserving either, then allocate `1` PD + `5` PTs (`FRAME_ROLE_KERNEL_PT`, `PMM_OWNER_KERNEL`) strictly within `[ALIGN_UP(__kernel_end), 0x00200000)`, zeroing and self-mapping all 6 frames (`PDE[0]` supervisor RW, `PDE[1..4]` user RW, null page and `0x00301000–0x003FFFFF` / `0x01300000+` guard regions absent).
2. **Host-testable `struct paging_ops` abstraction:** All shared builder/lookup logic accesses frame buffers exclusively through `paging_ops->phys_to_ptr` rather than casting `paddr_t` integers to pointers, enabling ASan/UBSan verification on 64-bit hosts (`tests/unit/test_paging.c`).
3. **`PMM-MAP-1` enforcement (no general `phys_to_virt` in M2):** Keep pre-paging identity translation private inside `paging.c` and refuse both `paging_kernel_phys_to_ptr()` and `paging_build_kernel_pd_default()` once `CR0.PG != 0`. General post-paging physical-frame access is deferred to M3's direct map.
4. **Activation point & assembly sequence (`kernel/arch/x86/paging_enable.S`):** Call `paging_init((paddr_t)(uintptr_t)__kernel_end)` in `kmain()` after `pit_init()` and immediately before `hal_irq_enable()` while `IF=0`. `paging_enable_asm()` verifies preconditions, clears `CR4.PSE|CR4.PAE`, loads `CR3`, sets `CR0.PG|CR0.WP` preserving unrelated bits (`0x00000011 -> 0x80010011`), and executes `ljmp $GDT_KERNEL_CS, ...` to serialize instruction fetch. Post-activation HAL reads verify `CR0`, `CR3`, and `CR4` and halt safely on mismatch without attempting an unsafe paging disable.

## Consequences
### Positive
- Zero-churn transition: all existing kernel `.text`/`.rodata`/`.data`/`.bss`, stacks, GDT, IDT, TSS, VGA, syscalls, and segmented user processes continue running unchanged with `CR0.PG=1, CR0.WP=1`.
- Strict guard-region and null-page unmapping verified before hardware activation.

### Negative / Deferred Limitations
- Post-reservation PD/PT allocation failure leaves the two legacy ranges `PMM_STATE_RESERVED` (non-retryable single-shot boot contract).
- Dynamic post-paging page-table allocation, runtime `#PF` fault/WP tests (M2.3), per-process page directories, and W^X kernel permissions remain deferred to later milestones.

## References
- `kernel/include/mm.h`, `kernel/mm/paging.h`, `kernel/mm/paging.c`
- `kernel/arch/x86/paging_enable.S`, `kernel/arch/hal.h`, `kernel/arch/x86/hal.c`
- `kernel/core/main.c`, `tests/unit/test_paging.c`, `docs/EXP13-PAGING.md`
