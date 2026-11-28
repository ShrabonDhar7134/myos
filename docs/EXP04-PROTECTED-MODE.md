# MyOS Experiment 4a: Activating the 32-Bit Protected Mode Execution Environment

*A teaching document for the university OS lab. Read this before your viva.*

---

## 1. Real Mode vs. Protected Mode

| Feature | 16-bit Real Mode | 32-bit Protected Mode |
|---------|------------------|-----------------------|
| Addressable memory | ~1 MiB (`seg * 16 + off`) | 4 GiB (flat 32-bit linear) |
| Segment registers | Base address shifted by 4 bits | 16-bit selectors indexing the GDT |
| Default operand/addr size | 16-bit (`ax`, `sp`, `ip`) | 32-bit (`eax`, `esp`, `eip`) |
| Privilege & protection | None (ring 0 only, no limit checks) | Ring 0..3, segment limits, R/W/X checks |
| BIOS interrupts | Available (`INT 10h`, `13h`, `15h`) | Unavailable (IVT incompatible; needs IDT) |

### Why Does a PC Boot Into Real Mode?
For backward compatibility with the original Intel 8086/8088 (1978) and IBM PC BIOS. On reset, the CPU starts in 16-bit real mode (`CS=0xFFFF, IP=0x0000`, physical `0xFFFF0`) so legacy BIOS code can run POST and load the 512-byte stage-1 sector at `0x7C00`. An OS must explicitly query firmware (E820), enable A20, load a GDT, and set `CR0.PE` to unlock 32-bit mode.

---

## 2. The A20 Gate: History and Three Enable Methods

### 8086 Wrap-Around History
On the 8086 (20 address pins `A0..A19`), computing `(0xFFFF << 4) + 0x0010` yields `0x100000`, which wraps modulo 1 MiB to `0x00000`. Early DOS programs depended on this wrap-around bug. When the 80286 introduced 24 address lines (`A0..A23`), IBM added an AND gate on address line **A20** controlled by the 8042 keyboard controller so legacy software could force `A20 = 0` (emulating 1 MiB wrap-around). In modern OSes, A20 **must** be enabled; otherwise all odd megabytes (1–2 MiB, 3–4 MiB, etc.) alias onto even megabytes, corrupting any kernel loaded at `0x00100000` (1 MiB).

### Wrap-Around Detection (`a20_check`)
Stage 2 compares `0000:0500` (physical `0x000500`) against `FFFF:0510` (physical `0x100500`, or `0x000500` if A20 is masked to 0):
1. Save original bytes at `0000:0500` and `FFFF:0510`.
2. Write `0x00` to `0000:0500` and `0xFF` to `FFFF:0510`.
3. Read `0000:0500`: if it changed to `0xFF`, A20 is **off** (wrapped); if still `0x00`, A20 is **on**.
4. Restore both original bytes.

### Three Enable Methods (Tried in Order)
1. **BIOS `INT 15h, AX=0x2401`**: Cleanest firmware call when supported.
2. **Fast A20 via System Control Port A (`0x92`)**: Read port `0x92`, set bit 1 (`|= 0x02`), **clear bit 0 (`&= 0xFE`)** because bit 0 triggers an immediate CPU reset, preserve bits `2..7`, write back.
3. **8042 Keyboard Controller (`0x64`/`0x60`)**: Bounded-timeout waits on status bit 1 (input buffer empty) and bit 0 (output buffer full), disable KBD (`0xAD`), read output port (`0xD0`/`0x60`), set bit 1 (`0x02`), write output port (`0xD1`/`0x60`), re-enable KBD (`0xAE`).

*(QEMU SeaBIOS boots with A20 already enabled: `A20 on`. The `TEST_DISABLE_A20` hook clears bit 1 of port `0x92` to prove the enable path works and outputs `A20 enabled`.)*

---

## 3. E820 Memory Map (`INT 15h, EAX=0xE820`)

Because BIOS services disappear after entering protected mode, Stage 2 queries the physical memory layout via `INT 15h, EAX=0xE820` while still in real mode and stores it at `0x0500` (`struct myos_bootinfo` in `include/myos/bootinfo.h`, offsets in `boot/bootinfo.inc`).

### E820 Entry Layout (24 bytes each, max 64 entries = 1536 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 8 | `base` | 64-bit physical start address |
| 8 | 8 | `length` | 64-bit length in bytes |
| 16 | 4 | `type` | `1`=usable RAM, `2`=reserved, `3`=ACPI reclaim, `4`=NVS, `5`=bad |
| 20 | 4 | `acpi_ext` | ACPI 3.0 attribute (defaulted to `1` before call in case BIOS writes 20 B) |

### Worked Example (Observed in QEMU GDB Session)
- Call 1: `EAX=0xE820, EDX=0x534D4150 ('SMAP'), ECX=24, EBX=0, ES:DI=0x0510` → returns `EAX='SMAP', EBX=1, CF=0`, entry 0: `base=0x00000000, len=0x0009FC00, type=1` (conventional RAM up to EBDA).
- Entry 1 (`0x528`): `base=0x0009FC00, len=0x00000400, type=2` (1 KiB EBDA, reserved).
- Entry 2 (`0x540`): `base=0x000F0000, len=0x00010000, type=2` (64 KiB BIOS ROM, reserved).
- Entry 3 (`0x558`): `base=0x00100000, len=0x07EE0000, type=1` (~126.9 MiB usable extended RAM starting at 1 MiB — satisfies our validation check: `type == 1`, `base == 0x100000`, `length >= 0x100000`).

---

## 4. Global Descriptor Table (GDT) & Worked Descriptor Computation

In flat 32-bit protected mode, all segments span `0x00000000`..`0xFFFFFFFF` (`Base = 0`, `Limit = 0xFFFFF` with 4 KiB granularity = `(0xFFFFF + 1) * 4096 = 4 GiB`).

### 64-Bit Descriptor Bit Layout
```
63       56 55 54 53 52  51     48 47 46..45 44 43..40 39       16 15        0
+----------+--+--+--+---+---------+--+------+--+------+----------+-----------+
|Base[31:24]|G|DB| L|AVL|Lim[19:16]|P|  DPL | S| Type |Base[23:0]| Limit[15:0]|
+----------+--+--+--+---+---------+--+------+--+------+----------+-----------+
```

### Worked Assembly of Code Descriptor (`0x00CF9A000000FFFF`)
- `Limit[15:0]` = `0xFFFF` → low 16 bits = `FFFF`
- `Base[23:0]` = `0x000000` → bits `39..16` = `000000`
- **Access byte (bits `47..40`)**: `P=1` (`1`), `DPL=00` (`00`), `S=1` (`1`), `Type=1010` (Code, Execute/Read, non-conforming, not accessed) → binary `1001_1010` = **`0x9A`**
- **Flags + Limit[19:16] (bits `55..48`)**: `G=1` (4 KiB), `D/B=1` (32-bit), `L=0`, `AVL=0` → upper nibble `1100` = `0xC`; `Limit[19:16] = 0xF` → byte **`0xCF`**
- `Base[31:24]` = `0x00` → top byte = `00`
- Combined 64-bit value: **`0x00CF9A000000FFFF`** (in memory little-endian: `ff ff 00 00 00 9a cf 00`).

### Data Descriptor (`0x00CF92000000FFFF`)
Identical except Access byte `Type=0010` (Data, Read/Write, expand-up) → `1001_0010` = **`0x92`** → **`0x00CF92000000FFFF`** (bytes: `ff ff 00 00 00 92 cf 00`).

### Selectors, TI, and RPL Bits
A 16-bit segment selector has format `[ Index (13 bits) | TI (1 bit) | RPL (2 bits) ]`:
- `KERNEL_CS = 0x08` (`Index = 1`, `TI = 0` [GDT], `RPL = 00` [Ring 0])
- `KERNEL_DS = 0x10` (`Index = 2`, `TI = 0` [GDT], `RPL = 00` [Ring 0])

---

## 5. Switching to Protected Mode

1. **Why `cli` before the switch:** In protected mode there is no IDT loaded yet (and the real-mode IVT format is invalid in PM). Any hardware interrupt or timer tick before an IDT exists would cause a General Protection / Double Fault → **Triple Fault** (instant CPU reset).
2. **Why a far jump right after setting `CR0.PE`:**
   - Setting `CR0` bit 0 (`PE=1`) enables protected mode, but the CPU instruction prefetch queue still holds decoded 16-bit instructions and `CS` still caches its real-mode hidden descriptor.
   - Executing `ljmp $KERNEL_CS, $pm_entry` immediately **flushes the instruction pipeline** and **reloads `CS`** (and its hidden descriptor cache) from GDT entry 1 (`0x08`, 32-bit code segment).
3. **Why `ESP` is set to `0x90000`:** Conventional RAM ends at `0x9FBFF` (below the 1 KiB EBDA at `0x9FC00`). Placing the 32-bit stack top at `0x90000` leaves ~512 KiB of downward stack room far above Stage 2 (`0x7E00..0x9DFF`) and well below EBDA/VGA (`0x9FC00+`).

---

## 6. Memory Map After Experiment 4a

| Physical Range | Use | Notes |
|----------------|-----|-------|
| `0x00000000 – 0x000003FF` | IVT | 1 KiB (legacy real mode) |
| `0x00000400 – 0x000004FF` | BDA | 256 bytes |
| `0x00000500 – 0x00000B0F` | BootInfo (`struct myos_bootinfo`) | Magic `'BMYO'`, `boot_drive`, E820 count + 64 entries |
| `0x00000B10 – 0x00007BFF` | Free / real-mode stack | `SP = 0x7C00` grows down |
| `0x00007C00 – 0x00007DFF` | Stage 1 boot sector | 512 bytes |
| `0x00007E00 – 0x00009DFF` | Stage 2 bootloader | 16 sectors (`8 KiB`), entry `0x7E02`, `pm_entry` `.code32` |
| `0x00009E00 – 0x0009FBFF` | Free conventional RAM | Protected-mode stack top `ESP = 0x90000` grows down |
| `0x0009FC00 – 0x0009FFFF` | EBDA | 1 KiB reserved |
| `0x000A0000 – 0x000BFFFF` | VGA memory | Text buffer at `0xB8000` (`Protected mode OK`) |
| `0x000C0000 – 0x000FFFFF` | BIOS / Option ROMs | Reserved |
| `0x00100000+` | Extended memory | Verified usable by E820; kernel loads here in Exp 4b+ |

---

## 7. Bugs Found and Fixed

1. **`cc -E` ignoring `.inc` files during `STAGE2_SECTORS > 17` build-check probe:** Passing a `.inc` path to `cc -E` without `-x assembler-with-cpp` caused GCC to skip preprocessing instead of firing `#error`. Verified the check triggers properly with `-x assembler-with-cpp` (matching the `Makefile` assembly rules).
2. **Real-mode `%ds` dependency before saving `%dl`:** In `boot/stage2.S`, `movb %dl, boot_drive_rm` writes via `%ds`, so `%ds` must be zeroed first (without touching `%dl`) before saving `%dl`. Likewise `rm_putc` saves/restores `AX, BX, CX, DX` across `INT 10h` and COM1 polling so `rm_put_hex8` never suffers a `BL` clobber.
3. **Floppy `-fda` QEMU stderr raw-format warning:** Running `exp04_floppy` with `-fda` emits a raw-format probing warning on QEMU `stderr`; `tests/boot/exp04.sh` captures `stderr` to per-test `.err` logs so test stdout and `build/build.log` remain zero-warning.
4. **Isolating `exp03` regression tests from real `stage2.S`:** Because `exp03` golden files match `boot/stage2_stub.S` output, `Makefile` retains `stage2_stub.S` solely for `exp03` regression images while `build/myos.img` and all `exp04` tests use `boot/stage2.S`.

---

## 8. `TEST_*` Conditional Compilation Blocks

Every `#ifdef TEST_*` block in `boot/` is compiled **only** into test images and excluded from production `build/myos.img`:

| Macro | File | Purpose |
|-------|------|---------|
| `TEST_BUILD` | `boot/boot.S`, `boot/stage2.S`, `boot/stage2_stub.S` | Emits retry dots (`'.'`) in Stage 1 and writes PASS (`0x10` → 33) or FAIL (`0x11` → 35) to `DEBUG_EXIT_PORT` (`0xF4`). |
| `TEST_FORCE_DISK_ERROR` | `boot/boot.inc` (`BIOS_INT13`) | Replaces `int $0x13` with `movb $0x20, %ah; stc` to trigger deterministic BIOS error `0x20` for `retry_fail`. |
| `TEST_DISABLE_A20` | `boot/stage2.S` (`test_disable_a20`) | Clears port `0x92` bit 1 before `enable_a20` to verify A20 detection and re-enabling (`exp04_a20_forced`). |
| `TEST_FORCE_NO_E820` | `boot/stage2.S` (`detect_e820`) | Replaces `int $0x15` with `stc` so `E820` fails deterministically (`exp04_no_e820`, exit 35). |
| `TEST_FORCE_A20_FAIL` | `boot/stage2.S` (`a20_check`) | Forces `a20_check` to return `0` so all 3 methods fail (`exp04_a20_fail`, exit 35). |

---

## 9. 15 Viva Questions with Model Answers

### Q1: Why does the x86 CPU start in 16-bit real mode instead of 32-bit protected mode?
**A:** For backward compatibility with the 8086/BIOS ecosystem; the BIOS runs in real mode and hands control to the boot sector at `0x7C00` in 16-bit real mode.

### Q2: Why must Stage 1 stay `STAGE2_SECTORS <= 17` for the floppy CHS path?
**A:** A 1.44 MiB floppy has 18 sectors per track (numbered 1..18). Stage 1 occupies sector 1, so reading Stage 2 starting at sector 2 on track 0 can read at most 17 sectors (`2..18`) in a single `INT 13h AH=0x02` call.

### Q3: Why can't we use BIOS interrupts like `INT 10h` or `INT 13h` after entering protected mode?
**A:** BIOS handlers are 16-bit real-mode code relying on `seg * 16 + off` addressing and the real-mode IVT at `0x0000`, which is invalid in 32-bit protected mode.

### Q4: What is the A20 line, and what goes wrong if it remains disabled?
**A:** A20 is address bit 20 (`2^20 = 1 MiB`). If masked to 0, addresses with bit 20 set wrap down by 1 MiB, causing `0x100000` (where the kernel loads) to alias onto `0x000000`.

### Q5: How does our wrap-around test detect whether A20 is enabled?
**A:** It writes distinct bytes to `0000:0500` (`0x000500`) and `FFFF:0510` (`0x100500`) and checks whether `0000:0500` changed; then it restores the original bytes.

### Q6: Why must bit 0 of port `0x92` never be set when enabling Fast A20?
**A:** Bit 0 of System Control Port A (`0x92`) is the fast CPU reset pin; writing 1 to it immediately resets the machine.

### Q7: Why does `detect_e820` set `acpi_ext` to `1` before each `INT 15h E820` call?
**A:** Older BIOSes only write 20 bytes instead of 24; defaulting offset 20 (`acpi_ext`) to `1` ensures bit 0 ("entry valid, do not ignore") is set in 24-byte `struct myos_e820_entry` structs.

### Q8: Why does Stage 2 validate that E820 reports a usable entry at `0x100000` of length `>= 0x100000`?
**A:** Subsequent experiments load the 32-bit kernel at physical `0x00100000` (1 MiB); verifying at least 1 MiB of usable RAM there prevents loading the kernel into reserved memory or a memory hole.

### Q9: Why must `boot/bootinfo.inc` and `include/myos/bootinfo.h` stay strictly synchronized?
**A:** Stage 2 assembly writes raw fields at `0x0500` using `bootinfo.inc` offsets, while the C kernel reads `struct myos_bootinfo` via `bootinfo.h`; any mismatch silently corrupts the parsed memory map.

### Q10: Decode `0x00CF9A000000FFFF` into GDT fields.
**A:** `Base = 0x00000000`, `Limit = 0xFFFFF`, `G = 1` (4 KiB → 4 GiB), `D/B = 1` (32-bit), `L = 0`, `P = 1`, `DPL = 0`, `S = 1`, `Type = 0xA` (code, execute/read).

### Q11: What do the selector values `0x08` and `0x10` encode?
**A:** `0x08` selects GDT index 1 (`TI=0`, `RPL=0` → `KERNEL_CS`), and `0x10` selects GDT index 2 (`TI=0`, `RPL=0` → `KERNEL_DS`).

### Q12: Why is `cli` mandatory before setting `CR0.PE`?
**A:** No protected-mode IDT exists yet, so any interrupt arriving after `CR0.PE=1` triggers a fault cascade into a triple fault.

### Q13: Why is `ljmp $KERNEL_CS, $pm_entry` required immediately after `movl %eax, %cr0`?
**A:** It serializes execution by flushing prefetched 16-bit instructions and reloads `CS` (and its hidden descriptor cache) with the 32-bit code descriptor `0x08`.

### Q14: Why is `ESP` initialized to `0x90000` in protected mode?
**A:** `0x90000` sits safely in free conventional RAM well above Stage 2 (`0x7E00..0x9DFF`) and safely below the EBDA at `0x9FC00` and VGA memory at `0xA0000`.

### Q15: Why does `CR0` read `0x00000011` in protected mode right after the switch?
**A:** Bit 0 (`0x01`) is `PE` (Protection Enable, just set by Stage 2) and bit 4 (`0x10`) is `ET` (Extension Type, hardwired `1` on i386/newer CPUs indicating 387 coprocessor support).

---

*End of Experiment 4a teaching document.*
