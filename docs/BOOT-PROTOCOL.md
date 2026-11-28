# MyOS Boot Protocol (Stage 2 → Kernel Entry)

This document defines the exact disk layout and CPU state contract between Stage 2 (`boot/stage2.S`) and the 32-bit kernel entry (`_kentry` in `kernel/arch/x86/entry.S`).

---

## 1. Disk Layout (Raw Disk Image)

| LBA Range | Size | Contents |
|-----------|------|----------|
| `LBA 0` | 512 bytes (1 sector) | Stage 1 boot sector (`boot/boot.S`, signature `0x55AA`) |
| `LBA 1..16` | 8 KiB (`STAGE2_SECTORS = 16`) | Stage 2 bootloader (`boot/stage2.S`, magic `0x594D` at offset 0) |
| `LBA 17..` | `KERNEL_SECTORS * 512` bytes (max `512` sectors = `256 KiB`) | Kernel flat binary (`build/kernel.bin`, `KERNEL_LBA = 17`) |

- Stage 2 loads the kernel from disk using `INT 13h` extensions (`AH=0x42`) into a real-mode bounce buffer at `KERNEL_LOAD_BUF = 0x10000` (`0x10000..0x4FFFF` max, well below the protected-mode stack top `0x90000`).
- After entering protected mode, Stage 2 copies `KERNEL_SECTORS * 512` bytes from `0x10000` to `KERNEL_PHYS = 0x100000` (1 MiB) and jumps directly to `0x100000`.

---

## 2. Kernel Entry CPU State Contract

When Stage 2 transfers control to `_kentry` at physical `0x00100000`:

| Register / State | Guaranteed Value | Notes |
|------------------|------------------|-------|
| Execution mode | 32-bit protected mode (`CR0.PE = 1`) | Paging disabled (`CR0.PG = 0`), flat 4 GiB segments |
| Interrupts | Disabled (`IF = 0`, `cli`) | No IDT loaded; kernel must keep `IF = 0` until IDT is ready |
| Direction flag | Clear (`DF = 0`, `cld`) | Kernel also executes `cli; cld` defensively |
| `A20` | Enabled | Verified via wrap-around check |
| `EAX` | `0x4F594D42` (`BOOTINFO_MAGIC`, `'BMYO'`) | Verified by `_kentry` before proceeding |
| `EBX` | `0x00000500` (`BOOTINFO_ADDR`) | Physical pointer to `struct myos_bootinfo` (`include/myos/bootinfo.h`) |
| `CS` | `0x08` (`KERNEL_CS`) | 32-bit flat code descriptor (`0x00CF9A000000FFFF`) |
| `DS`, `ES`, `FS`, `GS`, `SS` | `0x10` (`KERNEL_DS`) | 32-bit flat data descriptor (`0x00CF92000000FFFF`) |
| `ESP` | Undefined by protocol | Kernel immediately sets `ESP` to top of its 16 KiB `.bss` stack |

---

## 3. Boot Info Structure (`0x0500`)

Defined in `include/myos/bootinfo.h` and mirrored in `boot/bootinfo.inc`:
- Offset `0`: `uint32_t magic` = `0x4F594D42`
- Offset `4`: `uint32_t boot_drive` (BIOS `DL`, e.g., `0x80`)
- Offset `8`: `uint32_t e820_count` (`1..64`)
- Offset `12`: `uint32_t reserved` (`0`)
- Offset `16`: `struct myos_e820_entry entries[64]` (`24` bytes each)

`_kentry` copies `struct myos_bootinfo` into kernel-owned memory before low memory (`0x0500`) can ever be reused.
