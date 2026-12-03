# MyOS Architecture

## Layered Diagram

```
+----------------------------------------------------------+
|                      Userland                            |
|  libmyos  |  init  |  shell  |  bridge  |  tools          |
+----------------------------------------------------------+
|                     Syscall Layer                        |
|            copy_from_user / copy_to_user                 |
+----------------------------------------------------------+
|                      Kernel                              |
|  core  |  mm  |  proc  |  ipc  |  sync  |  fs  | drivers |
+----------------------------------------------------------+
|                    Boot / HAL                            |
|  boot.S  →  stage2  →  kernel_entry  →  arch_init        |
+----------------------------------------------------------+
|                       Hardware                           |
|  x86 CPU  |  PIC/APIC  |  PIT/HPET  |  UART  |  Disk     |
+----------------------------------------------------------+
```

## Module Responsibilities

| Module | Responsibility |
|--------|----------------|
| `kernel/core` | Entry point, panic, exception handler, logging, early init, CPU feature detection |
| `kernel/mm` | Physical allocator (buddy), virtual memory (paging), kernel heap, slab allocator |
| `kernel/proc` | Task struct, scheduler (CFS-like), context switch, signals, fork/exec |
| `kernel/ipc` | Message ports, capabilities, endpoint rights, notification events |
| `kernel/sync` | Spinlocks, mutexes, rwlocks, condition variables, semaphores, RCU |
| `kernel/fs` | VFS, ramfs, tarfs, ext2 (later), block device layer |
| `kernel/drivers` | Serial (UART 16550), timer (PIT/HPET), interrupt controller (8259A PIC), VGA, PCI, storage |
| `kernel/syscall` | Syscall dispatch, argument validation, user memory access helpers |

## Directory Layout

Per ADR-005:
- `include/myos/` — headers shared by kernel and user space (syscall numbers, errno, capability types, ABI structs)
- `kernel/include/` — kernel-private headers
- `user/include/` — userland headers
- `kernel/arch/x86/` — architecture-specific code
- `kernel/arch/hal.h` — HAL interface

## Planned Memory Map (32-bit, 4 GiB)

### Physical Map (Current: Experiment 6 — 32-bit Flat Kernel + Per-Process 1 MiB Segmented Slots)

| Range | Use | Notes |
|-------|-----|-------|
| 0x00000000 – 0x000003FF | IVT (Interrupt Vector Table) | 1 KiB (unused in PM until IDT) |
| 0x00000400 – 0x000004FF | BDA (BIOS Data Area) | 256 bytes |
| 0x00000500 – 0x00000B0F | Initial BootInfo (`struct myos_bootinfo`) | Magic `0x4F594D42`, `boot_drive`, E820 count + 64×24 B entries; copied to kernel `.bss` (`k_bootinfo`) |
| 0x00000B10 – 0x00007BFF | Free conventional memory | Real-mode stack (`SP=0x7C00` grows down) |
| 0x00007C00 – 0x00007DFF | Boot sector (stage 1) | 512 bytes, loaded by BIOS from LBA 0 |
| 0x00007E00 – 0x00009DFF | Stage 2 bootloader | 16 sectors (`8 KiB`, LBA 1..16), magic `'MY'` at `0x7E00`, temp GDT (reclaimable after `gdt_init`) |
| 0x00010000 – 0x0004FFFF | Kernel real-mode bounce buffer | Up to 512 sectors (`256 KiB`) loaded from LBA 17 before PM copy |
| 0x00050000 – 0x0009FBFF | Free conventional memory | Stage 2 protected-mode stack (`ESP=0x90000` grows down) |
| 0x0009FC00 – 0x0009FFFF | EBDA (Extended BIOS Data Area) | 1 KiB, reserved |
| 0x000A0000 – 0x000BFFFF | Video memory | VGA text buffer at `0xB8000` |
| 0x000C0000 – 0x000FFFFF | ROMs / BIOS | Option ROMs, system BIOS |
| 0x00100000 – `__kernel_end` | Kernel physical image (`kernel.bin` + `.bss`) | `_kentry` at `0x100000`, 16 KiB `kernel_stack`, 8 KiB `tss_kernel_stack`, `proc_table[16]`, `proc_kstacks[16][8192]`, `s_trace_ring[32]`, `s_tss`, `s_gdt` (6 entries), `s_idt`, embedded `hello.bin`, `psdemo.bin` & `statedemo.bin` |
| 0x00200000 – 0x002FFFFF | Exp 5a `uaccess` test window (`1 MiB`) | Ring-0 `int 0x80` self-test window (`base=0`, `[0x200000, 0x300000]`) |
| 0x00300000 – 0x00300FFF | `TEST_USER_SUITE` memory canary (`4 KiB`) | Kernel-side integrity canary verified after hostile user suite |
| 0x00400000 – 0x004FFFFF | Process slot `1` (`1 MiB`) | `USER_BASE + 0 * USER_SIZE`; `USER_CS`/`USER_DS` (`limit=0xFFFFF`, `G=0`), `[0..0xFFF]` NULL guard, `0x1000` code (`<= 512 KiB`), `0x0FFFF0` stack top |
| 0x00500000 – 0x005FFFFF | Process slot `2` (`1 MiB`) | `USER_BASE + 1 * USER_SIZE` (assigned when slot 1 is occupied) |
| 0x00600000 – 0x012FFFFF | Process slots `3..15` (`1 MiB` each) | `USER_BASE + (slot - 1) * USER_SIZE` (`slot 15` at `0x01200000..0x012FFFFF`) |

### Planned 32-bit VIRTUAL map (after paging enable, Exp 13)

| Range | Use | Notes |
|-------|-----|-------|
| 0x00000000 – 0xBFFFFFFF | User space | 3 GiB |
| 0xC0000000 – 0xFFFFFFFF | Kernel space | 1 GiB (high half) |
| 0xC0100000 | Kernel virtual load address | Linked here, physical at 0x00100000 |

**Page size**: 4 KiB (0x1000).
**Kernel stack**: 16 KiB boot stack (`kernel_stack`, slot 0) plus per-process 8 KiB stacks (`proc_kstacks[16][8192]` with `KSTACK_CANARY = 0x4B53544B`; guarded by non-present page after paging).

**Current state**: Building on Experiment 8a's xv6-style scheduler core (`kernel/core/sched.c`, `kernel/core/sched.h`, `g_sched_ctx`, `swtch()` + `proc_first_entry` in `kernel/arch/x86/swtch.S`, `isr_return` in `isr.S`, `ADR-021`..`ADR-024`) and Experiment 8b's complete `fork()`/`exec()`/`wait()`/`waitpid()` process lifecycle (`exp08b-process-lifecycle`), Experiment 9 adds **timer-driven Ring-3 preemptive round-robin scheduling** (`ADR-025`). `pit_irq_handler()` decrements a 3-tick quantum (`SCHED_QUANTUM_TICKS = 3U`) only when interrupting `CPL=3` `PROC_RUNNING` execution and raises a pending-reschedule request; `dispatch_hardware_irq()` acknowledges the PIC with a single EOI before returning; and `isr_dispatch()` invokes `sched_maybe_preempt(tf)` at interrupt return strictly when returning to Ring 3 and another `PROC_READY` process exists. Kernel execution (`CPL=0`, idle `sti; hlt`, `IF=0` per `ADR-022`), `USER_MAX_TICKS = 50U` watchdog enforcement (`ADR-019`), and ring-3 FPU/SIMD isolation (`ADR-024`) remain intact. Experiments 10–12 (IPC, mutexes/semaphores, Banker's Algorithm) are implemented, and Experiment 13 Milestones M1 (PMM/E820), M2.1 (4 KiB identity-map builder), and M2.2 (hardware paging activation with `CR0.PG=1, CR0.WP=1, CR4.PSE=0, CR4.PAE=0`, `PMM-MAP-1`, see `docs/EXP13-PAGING.md` and `ADR-029`) are active at boot; M2.3 fault-recovery demonstrations and M3 direct-map / per-process paging remain deferred.

## Hardware Abstraction Layer (HAL) Plan

The HAL isolates architecture-specific code behind stable interfaces:
- `kernel/arch/x86/` – current implementation
- `kernel/arch/arm64/` – future port (Phase H)

Interfaces (in `kernel/arch/hal.h`): `cpu.h`, `mm.h`, `timer.h`, `interrupt.h`, `io.h`, `serial.h`.
All kernel modules include `kernel/arch/hal.h` only.
