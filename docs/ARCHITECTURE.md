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

### Physical Map (Current: Experiment 5b — 32-bit Flat Kernel + Segmented 1 MiB Ring-3 Sandbox)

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
| 0x00100000 – `__kernel_end` | Kernel physical image (`kernel.bin` + `.bss`) | `_kentry` at `0x100000`, 16 KiB `kernel_stack`, 8 KiB `tss_kernel_stack`, `s_tss`, `s_gdt` (6 entries), `s_idt`, embedded `hello.bin` |
| 0x00200000 – 0x002FFFFF | Exp 5a `uaccess` test window (`1 MiB`) | Ring-0 `int 0x80` self-test window (`base=0`, `[0x200000, 0x300000]`) |
| 0x00300000 – 0x00300FFF | `TEST_USER_SUITE` memory canary (`4 KiB`) | Kernel-side integrity canary verified after hostile user suite |
| 0x00400000 – 0x004FFFFF | Exp 5b ring-3 user sandbox (`1 MiB`) | `USER_CS`/`USER_DS` (`base=0x00400000`, `limit=0xFFFFF`, `G=0`); `[0..0xFFF]` NULL guard, `0x1000` code (`<= 512 KiB`), `0x0FFFF0` stack top |

### Planned 32-bit VIRTUAL map (after paging enable, Exp 13)

| Range | Use | Notes |
|-------|-----|-------|
| 0x00000000 – 0xBFFFFFFF | User space | 3 GiB |
| 0xC0000000 – 0xFFFFFFFF | Kernel space | 1 GiB (high half) |
| 0xC0100000 | Kernel virtual load address | Linked here, physical at 0x00100000 |

**Page size**: 4 KiB (0x1000).
**Kernel stack**: Per-CPU, 16 KiB (`.bss` `kernel_stack` in Exp 4b; guarded by non-present page after paging).

**Current state**: Experiment 5b extends the Experiment 5a interrupt/syscall foundation with a 6-entry GDT (`USER_CS=0x1B`, `USER_DS=0x23`, `TSS=0x28`), a 104-byte TSS backed by an 8 KiB `tss_kernel_stack` and `iomap_base = 104`, ring-3 entry/exit trampolines (`user_run` / `user_exit` via `g_kernel_ctx`), segment-offset `uaccess_translate()` with `struct uspace` (`copy_from_user` / `copy_to_user`), `sys_exit`, a 50-tick PIT watchdog, ring-3 fault containment, and `user/libmyos` + embedded `hello` user binary. Virtual memory / paging and multi-process isolation remain planned for Experiments 6–9 & 13.

## Hardware Abstraction Layer (HAL) Plan

The HAL isolates architecture-specific code behind stable interfaces:
- `kernel/arch/x86/` – current implementation
- `kernel/arch/arm64/` – future port (Phase H)

Interfaces (in `kernel/arch/hal.h`): `cpu.h`, `mm.h`, `timer.h`, `interrupt.h`, `io.h`, `serial.h`.
All kernel modules include `kernel/arch/hal.h` only.
