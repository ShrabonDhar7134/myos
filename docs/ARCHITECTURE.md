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
| `kernel/core` | Entry point, panic, logging, early init, CPU feature detection |
| `kernel/mm` | Physical allocator (buddy), virtual memory (paging), kernel heap, slab allocator |
| `kernel/proc` | Task struct, scheduler (CFS-like), context switch, signals, fork/exec |
| `kernel/ipc` | Message ports, capabilities, endpoint rights, notification events |
| `kernel/sync` | Spinlocks, mutexes, rwlocks, condition variables, semaphores, RCU |
| `kernel/fs` | VFS, ramfs, tarfs, ext2 (later), block device layer |
| `kernel/drivers` | Serial (UART 16550), timer (PIT/HPET), keyboard (PS/2), framebuffer, PCI, storage |
| `kernel/syscall` | Syscall dispatch, argument validation, user memory access helpers |

## Planned Memory Map (32-bit, 4 GiB)

| Range | Use | Notes |
|-------|-----|-------|
| 0x0000_0000 – 0x0000_03FF | Real-mode IVT | Identity-mapped, read-only after boot |
| 0x0000_0400 – 0x0000_7BFF | BIOS data area / free | Usable after boot |
| 0x0000_7C00 – 0x0000_7DFF | Boot sector (stage 1) | 512 bytes at 0x7C00 |
| 0x0000_7E00 – 0x0000_FFFF | Stage 2 / free | Stage 2 loads here |
| 0x0001_0000 – 0x0009_FFFF | Free conventional memory | 640 KiB - 1 MiB |
| 0x000A_0000 – 0x000F_FFFF | VGA / BIOS ROM | Memory-mapped I/O |
| 0x0010_0000 – 0x00FF_FFFF | Extended memory (1–16 MiB) | Kernel loads at 1 MiB (0x100000) |
| 0x0100_0000 – 0x3FFF_FFFF | Kernel space (high half) | 1 GiB kernel, 3 GiB user (later) |
| 0x4000_0000 – 0xFFFF_FFFF | User space (initially identity) | Will become separate address spaces |

**Kernel load address**: 0x0010_0000 (1 MiB), linked at 0xC010_0000 (high half).
**Page size**: 4 KiB (0x1000).
**Kernel stack**: Per-CPU, 16 KiB, guarded by non-present page.

## Hardware Abstraction Layer (HAL) Plan

The HAL isolates architecture-specific code behind stable interfaces:
- `arch/x86/` – current implementation
- `arch/arm64/` – future port (Phase H)

Interfaces: `cpu.h`, `mm.h`, `timer.h`, `interrupt.h`, `io.h`, `serial.h`.
All kernel modules include `arch/hal.h` only.