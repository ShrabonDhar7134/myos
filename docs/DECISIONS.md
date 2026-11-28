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
