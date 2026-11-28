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
- Design a **Hardware Abstraction Layer (HAL)** from day one: all architecture-specific code lives under `arch/x86/` behind stable interfaces (`arch/hal.h`).
- The HAL interfaces cover: CPU init, paging, interrupts, timers, serial I/O, PCI, SMP.
- Phase H will implement `arch/arm64/` against the same HAL.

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
- **Assembly**: GNU Assembler (GAS), AT&T syntax default; `.intel_syntax noprefix` permitted per-file for clarity (e.g., boot sector, context switch).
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
- GAS AT&T syntax is standard on Linux; `.intel_syntax` allowed where it improves readability (boot, context switch).
- C11 `_Generic`, `_Static_assert`, `alignas` used for compile-time checks.

## Alternatives Considered
- **Rust from start**: Rejected — toolchain bootstrap, fewer OS devs know it, university lab expects C.
- **Zig / Odin / C++**: Rejected — smaller ecosystem, less teaching material, C++ adds runtime overhead (exceptions, RTTI disabled but still complex).
- **C with MISRA subset**: Rejected — too restrictive for OS kernel; coding rules achieve similar safety pragmatically.

## References
- C11 Standard (ISO/IEC 9899:2011)
- GNU Assembler Manual
- Linux kernel coding style (reference for C kernel conventions)