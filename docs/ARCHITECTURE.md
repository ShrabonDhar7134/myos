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

## Directory Layout

Per ADR-005:
- `include/myos/` — headers shared by kernel and user space (syscall numbers, errno, capability types, ABI structs)
- `kernel/include/` — kernel-private headers
- `user/include/` — userland headers
- `kernel/arch/x86/` — architecture-specific code
- `kernel/arch/hal.h` — HAL interface

## Planned Memory Map (32-bit, 4 GiB)

### Real-mode PHYSICAL map (current, before paging)

| Range | Use | Notes |
|-------|-----|-------|
| 0x00000000 – 0x000003FF | IVT (Interrupt Vector Table) | 1 KiB, identity-mapped |
| 0x00000400 – 0x000004FF | BDA (BIOS Data Area) | 256 bytes |
| 0x00000500 – 0x00007BFF | Free conventional memory | Stack, buffers (≈30 KiB) |
| 0x00007C00 – 0x00007DFF | Boot sector (stage 1) | 512 bytes, loaded by BIOS |
| 0x00007E00 – 0x0009FBFF | Free conventional memory | Stage 2, buffers (≈600 KiB) |
| 0x0009FC00 – 0x0009FFFF | EBDA (Extended BIOS Data Area) | 1 KiB, reserved |
| 0x000A0000 – 0x000BFFFF | Video memory | VGA text/graphics buffers |
| 0x000C0000 – 0x000FFFFF | ROMs / BIOS | Option ROMs, system BIOS |
| 0x00100000+ | Extended memory | Kernel physical load address at 0x00100000 (1 MiB) |

### Planned 32-bit VIRTUAL map (after paging enable, Exp 13)

| Range | Use | Notes |
|-------|-----|-------|
| 0x00000000 – 0xBFFFFFFF | User space | 3 GiB |
| 0xC0000000 – 0xFFFFFFFF | Kernel space | 1 GiB (high half) |
| 0xC0100000 | Kernel virtual load address | Linked here, physical at 0x00100000 |

**Page size**: 4 KiB (0x1000).
**Kernel stack**: Per-CPU, 16 KiB, guarded by non-present page.

**Current state**: Real-mode physical map exists now. Virtual map is planned for Exp 13 (paging).

## Hardware Abstraction Layer (HAL) Plan

The HAL isolates architecture-specific code behind stable interfaces:
- `kernel/arch/x86/` – current implementation
- `kernel/arch/arm64/` – future port (Phase H)

Interfaces (in `kernel/arch/hal.h`): `cpu.h`, `mm.h`, `timer.h`, `interrupt.h`, `io.h`, `serial.h`.
All kernel modules include `kernel/arch/hal.h` only.