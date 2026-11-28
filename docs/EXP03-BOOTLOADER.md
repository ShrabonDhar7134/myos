# MyOS Experiment 3: Bare-Metal Bootloader

*A teaching document for the university OS lab. Read this before your viva.*

---

## 1. The x86 Boot Process: From Power-On to Your Code

### 1.1 Power-On and Reset Vector
When an x86 CPU powers on (or resets), it starts in **real mode** (16-bit, segmented addressing). The CPU loads:
- **CS = 0xFFFF**
- **IP = 0x0000**
- **Physical address = CS×16 + IP = 0xFFFF0**

This is the **reset vector** — the first instruction executed. It points into the system BIOS ROM.

### 1.2 BIOS POST and Boot Device Search
The BIOS (Basic Input/Output System) runs the **Power-On Self Test (POST)**:
1. Initializes hardware (CPU, memory, chipset, peripherals)
2. Detects and initializes video (INT 10h)
3. Searches for a bootable device in configured order (floppy, HDD, CD, USB, network)

A device is **bootable** if its first sector (512 bytes) ends with the magic bytes **0x55 0xAA** (little-endian: 0xAA55).

### 1.3 Loading the Boot Sector
When the BIOS finds a bootable device:
- It loads the first **512-byte sector** (LBA 0) into physical memory at **0x00007C00**
- The CPU jumps to this address to begin executing your bootloader

**Two common entry conventions** (why we normalize CS:IP):
| BIOS Type | CS:IP | Physical Address |
|-----------|-------|------------------|
| Traditional | 0x0000:0x7C00 | 0x0000×16 + 0x7C00 = 0x7C00 |
| Some BIOSes | 0x07C0:0x0000 | 0x07C0×16 + 0x0000 = 0x7C00 |

Both result in the same physical address (0x7C00), but different CS:IP values. Our far jump `ljmp $0x0000, $start_real` normalizes to CS=0, IP=start_real.

### 1.4 The 0xAA55 Signature Rule
The BIOS checks bytes 510-511 of the loaded sector:
- Byte 510 = 0x55
- Byte 511 = 0xAA
If not present, the BIOS treats the device as non-bootable and tries the next device.

---

## 2. Real-Mode Addressing: Segment × 16 + Offset

In 16-bit real mode, **physical address = segment × 16 + offset** (segment << 4 + offset).

### Worked Examples

| Segment | Offset | Calculation | Physical Address |
|---------|--------|-------------|------------------|
| 0x0000  | 0x7C00 | 0x00000 + 0x7C00 | 0x07C00 |
| 0x07C0  | 0x0000 | 0x07C00 + 0x0000 | 0x07C00 |
| 0x0000  | 0x7E00 | 0x00000 + 0x7E00 | 0x07E00 |
| 0x0000  | 0x0500 | 0x00000 + 0x0500 | 0x00500 |
| 0xFFFF  | 0x0010 | 0xFFFF0 + 0x0010 | 0x10000 (1 MiB, wraps on 8086) |

**Key insight**: Multiple (segment, offset) pairs map to the same physical address. Our bootloader uses **segment 0x0000** for everything, making offset = physical address.

---

## 3. Memory Map Used by Our Bootloader

| Physical Range | Use | Notes |
|----------------|-----|-------|
| 0x00000000 – 0x000003FF | IVT (Interrupt Vector Table) | 256 vectors × 4 bytes |
| 0x00000400 – 0x000004FF | BDA (BIOS Data Area) | Hardware params |
| 0x00000500 – 0x00007BFF | Free conventional memory | Our stack, buffers |
| **0x00007C00 – 0x00007DFF** | **Stage 1 boot sector** | **512 bytes, loaded by BIOS** |
| **0x00007E00 – 0x0009FBFF** | **Stage 2 load area** | **~600 KiB free** |
| 0x0009FC00 – 0x0009FFFF | EBDA | Extended BIOS Data |
| 0x000A0000 – 0x000BFFFF | Video memory | VGA text/graphics |
| 0x000C0000 – 0x000FFFFF | ROMs / BIOS | Option ROMs, system BIOS |
| 0x00100000+ | Extended memory | Kernel load address (Exp 4+) |

**Our stack**: Starts at 0x7C00, grows downward toward 0x500. Plenty of space (≈30 KiB).

---

## 4. BIOS Interrupts Used

### INT 10h — Video Services
| AH | Function | Inputs | Notes |
|----|----------|--------|-------|
| 0x00 | Set video mode | AL = mode | 0x03 = 80×25 text, clears screen |
| 0x0E | Teletype output | AL = char, BH=page, BL=color | Scrolls, wraps, updates cursor |

**Used in our code:**
```asm
movb $0x00, %ah      ; AH=0x00 Set video mode
movb $0x03, %al      ; AL=0x03 80x25 text
int $0x10            ; Clears screen, homes cursor
```
```asm
movb $0x0E, %ah      ; AH=0x0E Teletype
movb $0x00, %bh      ; BH=0 page
movb $0x07, %bl      ; BL=0x07 light gray on black
int $0x10            ; Prints AL, advances cursor
```

### INT 13h — Disk Services
| AH | Function | Key Inputs | Outputs |
|----|----------|------------|---------|
| 0x00 | Reset disk | DL = drive | CF=0 success, CF=1 error (AH=code) |
| 0x02 | Read sectors (CHS) | AL=count, CH=cyl, CL=sec, DH=head, DL=drive, ES:BX=buf | CF=0 success, AL=sectors read |
| 0x41 | Check extensions | BX=0x55AA, DL=drive | CF=0 supported, BX=0xAA55, CX=features |
| 0x42 | Extended read (LBA) | DL=drive, DS:SI=DAP | CF=0 success |

**CHS vs LBA:**
- **CHS (Cylinder/Head/Sector)**: Legacy, limited to ~8 GB (1024×256×63×512)
- **LBA (Logical Block Addressing)**: Linear sector numbering, supports huge disks

**Our strategy**: Try LBA (AH=0x42) first via INT 13h extensions. If not supported (CF=1), fall back to CHS (AH=0x02). LBA 1 = cylinder 0, head 0, sector 2 (sectors are 1-based in CHS).

### Disk Address Packet (DAP) for AH=0x42
```
Offset  Size  Field
0       1     Packet size (0x10 = 16 bytes)
1       1     Reserved (0)
2       2     Sector count (1)
4       2     Transfer buffer offset (0)
6       2     Transfer buffer segment (0x0000)
8       8     LBA (64-bit, little-endian) = 1
```

### INT 13h Error Codes (in AH when CF=1)
| Code | Meaning |
|------|---------|
| 0x01 | Invalid function |
| 0x02 | Address mark not found |
| 0x03 | Write protect error |
| 0x04 | Sector not found |
| 0x08 | DMA overrun |
| 0x10 | CRC error |
| 0x20 | Controller failure |
| 0x40 | Seek failure |
| 0x80 | Timeout |

---

## 5. Why We Normalize CS and Set Our Own Stack

### CS Normalization
```asm
ljmp $0x0000, $start_real
```
- Ensures **CS = 0** regardless of BIOS entry convention
- Makes IP = physical address, simplifying addressing
- Without this, CS might be 0x07C0, making offsets relative to 0x7C00

### Stack Setup
```asm
xorw %ax, %ax
movw %ax, %ss
movw $0x7C00, %sp
```
- **SS = 0, SP = 0x7C00** → stack at physical 0x7C00, grows down
- Below the boot sector (which ends at 0x7DFF)
- ≈30 KiB of stack space down to 0x0500
- Must be set **before** any `call`, `int`, or `push`

### Direction Flag
```asm
cld
```
- Ensures string instructions (`lodsb`, `stosb`, `movsb`) increment SI/DI
- BIOS may leave DF=1 (decrement), breaking our string loops

---

## 6. Why Save DL Immediately?

The BIOS passes the **boot drive number in DL** when jumping to the boot sector:
- 0x00–0x7F = floppy drives (0x00 = A:, 0x01 = B:)
- 0x80–0xFF = hard disks (0x80 = first HDD, 0x81 = second, etc.)

**Any INT call can clobber DL.** We save it **before any BIOS call**:
```asm
movb %dl, boot_drive   ; First instruction after stack setup
```
This value is used for:
- All INT 13h disk calls (DL = drive)
- Passing to stage 2 in DL
- Error reporting

---

## 7. LBA vs CHS: Why Both Paths?

| Aspect | LBA (AH=0x42) | CHS (AH=0x02) |
|--------|---------------|---------------|
| Addressing | Linear sector number | Cylinder/Head/Sector |
| Max disk | 2^64 sectors (huge) | ~8 GB (1024×256×63) |
| BIOS support | Extensions (AH=0x41) | Universal (all BIOSes) |
| Complexity | DAP structure | Simple registers |

**Our approach**: Try LBA first (modern, simple). If BIOS doesn't support extensions (INT 13h AH=0x41 returns CF=1), fall back to CHS. This works on all BIOSes from 1990s onward.

**LBA 1 → CHS conversion:**
- LBA = (cylinder × heads + head) × sectors_per_track + sector - 1
- For standard geometry (63 sectors/track, 255 heads):
  - LBA 1 → cylinder 0, head 0, sector 2

---

## 8. Retry Logic + Disk Reset

Disk reads can fail transiently (motor spin-up, seek settling). We retry **up to 3 times** with a disk reset between attempts:

```asm
try_read:
    ; ... attempt read ...
    jnc success
    decb %cl           ; decrement retry counter
    jz failed
    movb $0x00, %ah    ; AH=0x00 Reset disk
    int $0x13
    jmp try_read
```

**Reset (AH=0x00)** reinitializes the disk controller, often clearing transient errors.

---

## 9. Disk Address Packet (DAP) Layout Table

| Offset | Size | Field | Our Value | Description |
|--------|------|-------|-----------|-------------|
| 0 | 1 | Packet size | 0x10 | 16 bytes |
| 1 | 1 | Reserved | 0x00 | Must be 0 |
| 2 | 2 | Sector count | 0x0001 | Read 1 sector |
| 4 | 2 | Buffer offset | 0x0000 | Offset within segment |
| 6 | 2 | Buffer segment | 0x0000 | Physical = 0x00000 |
| 8 | 8 | LBA | 0x0000000000000001 | Sector 1 (64-bit LE) |

---

## 10. Line-by-Line Code Walk-Through

### Entry and Segment Setup (0x7C00)
```asm
_start:
    cli                         ; Disable interrupts
    ljmp $0x0000, $start_real   ; Normalize CS=0

start_real:
    xorw %ax, %ax
    movw %ax, %ds               ; DS=0
    movw %ax, %es               ; ES=0
    movw %ax, %ss               ; SS=0
    movw $0x7C00, %sp           ; Stack at 0x7C00 (grows down)
    sti                         ; Re-enable interrupts
    cld                         ; String ops forward
```

### Save Boot Drive
```asm
movb %dl, boot_drive   ; Save DL before ANY BIOS call
```

### COM1 Initialization (115200 8N1)
```asm
; DLAB=1 to access divisor
movb $0x80, %al
outb %al, $0x3FB
; Divisor = 1843200/(16*115200) = 1
movb $0x01, %al; outb %al, $0x3F8  ; DLL
movb $0x00, %al; outb %al, $0x3F9  ; DLH
; LCR: 8N1, DLAB=0
movb $0x03, %al; outb %al, $0x3FB
; FCR: Enable FIFO
movb $0x01, %al; outb %al, $0x3FA
```

### Clear Screen
```asm
movb $0x00, %ah
movb $0x03, %al
int $0x10
```

### Print Banner + Boot Drive
```asm
movw $banner_msg, %si; call puts
movw $boot_drive_msg, %si; call puts
movb boot_drive, %al; call put_hex8
movw $crlf, %si; call puts
```

### Disk Read with Retry (max 3)
```asm
movb $3, %cl                ; Retry counter
try_read:
    ; Try LBA first (INT 13h AH=0x41 check, then AH=0x42)
    movw $0x55AA, %bx; movb $0x41, %ah; movb boot_drive, %dl; int $0x13
    jc try_chs               ; Extensions not supported
    call read_lba            ; AH=0x42 with DAP
    jnc verify_stage2
try_chs:
    call read_chs            ; AH=0x02 CHS fallback
    jnc verify_stage2
    decb %cl; jz read_failed
    movb $0x00, %ah; int $0x13 ; Reset disk
    jmp try_read
```

### Verify Stage 2 Magic
```asm
movw $0x0000, %ax; movw %ax, %ds
cmpw $0x594D, 0x7E00         ; 'M','Y' little-endian
jne bad_magic
```

### Jump to Stage 2
```asm
movb boot_drive, %dl
ljmp $0x0000, $0x7E02        ; Stage 2 code after 2-byte magic
```

---

## 11. Common Pitfalls

| Pitfall | Symptom | Fix |
|---------|---------|-----|
| **Forgetting to save DL** | Wrong drive used, stage 2 gets garbage | `movb %dl, boot_drive` FIRST |
| **Stack overlaps boot sector** | Corruption, crash | SP = 0x7C00, grows down |
| **Forgetting `cld`** | String loops go backward | `cld` after segment setup |
| **Stack not set before CALL/INT** | Crash, triple fault | Set SS:SP before any call |
| **Not checking CF after INT 13h** | Silent data corruption | Always `jc error_handler` |
| **CHS sector 0** | Invalid sector | CHS sectors are 1-based! |
| **Exceeding 510 bytes** | No room for 0xAA55 | Keep strings short, `.org 510` |
| **Wrong boot signature** | BIOS won't boot | `.word 0xAA55` at offset 510 |
| **Stage 2 magic wrong** | "Bad stage 2 magic" | `.word 0x594D` at 0x7E00 |
| **Serial port not ready** | Lost output | Poll LSR THRE before each byte |

---

## 12. 10 Likely Viva Questions with Model Answers

### Q1: Why does the BIOS load the boot sector at 0x7C00?
**A:** Historical convention from the original IBM PC (1981). The BIOS reserves 0x00000–0x004FF for IVT and BDA, 0x00500–0x7BFF for stack/buffers, and loads the 512-byte boot sector at 0x7C00, leaving room for the stack to grow down from there.

### Q2: What are the two ways a BIOS can enter the boot sector, and how do you handle both?
**A:** CS:IP = 0x0000:0x7C00 or 0x07C0:0x0000. Both yield physical 0x7C00. We normalize with `ljmp $0x0000, $start_real` to force CS=0, IP=start_real.

### Q3: Why must you save DL before any BIOS call?
**A:** DL contains the boot drive number (0x00=floppy, 0x80=first HDD). Any INT instruction can overwrite registers, including DL. We save it to `boot_drive` immediately after stack setup.

### Q4: What is the difference between CHS and LBA addressing? Why do you implement both?
**A:** CHS uses Cylinder/Head/Sector (legacy, limited to ~8 GB). LBA uses a linear sector number (supports huge disks). We try LBA first (INT 13h extensions, AH=0x42) and fall back to CHS (AH=0x02) for BIOSes without extensions.

### Q5: How does the Disk Address Packet (DAP) work for INT 13h AH=0x42?
**A:** The DAP is a 16-byte structure at DS:SI containing: size(1), reserved(1), count(2), offset(2), segment(2), LBA(8). We populate it to read 1 sector from LBA 1 into 0x0000:0x7E00.

### Q6: Why do you retry disk reads up to 3 times with a reset between attempts?
**A:** Transient errors (motor spin-up, seek settling) are common. Reset (AH=0x00) reinitializes the controller. Three attempts balance reliability vs. boot time.

### Q7: What is the 0xAA55 signature, and where must it be?
**A:** Bytes 510–511 of the boot sector must be 0x55, 0xAA (little-endian 0xAA55). The BIOS checks this to verify the device is bootable. We place it with `.org 510; .word 0xAA55`.

### Q8: What is the stage 2 magic, and why verify it?
**A:** The first word at 0x7E00 must be 0x594D ('M','Y' little-endian). This validates that stage 2 was loaded correctly and not corrupted or missing. If mismatch, we halt with "Bad stage 2 magic".

### Q9: Why do you output to both screen (INT 10h) and serial (COM1)?
**A:** Screen output is visible in the QEMU window. Serial output is captured in the log file for automated headless testing (CI). Serial also works on headless servers without a display.

### Q10: How does the isa-debug-exit device work in QEMU for testing?
**A:** Writing a byte to I/O port 0xF4 (or configured port) causes QEMU to exit with status `(value << 1) | 1`. We write 0x10 for PASS (exit 33) and 0x11 for FAIL (exit 35). This lets automated tests detect success/failure without parsing output.

---

## 13. Byte Budget Summary

| Component | Approx. Bytes |
|-----------|---------------|
| Entry + segment setup | ~15 |
| Stack + DL save | ~10 |
| COM1 init | ~25 |
| Clear screen | ~5 |
| Print banner + drive | ~30 |
| LBA read (DAP + call) | ~35 |
| CHS fallback | ~20 |
| Retry loop + reset | ~15 |
| Magic verification | ~10 |
| Jump to stage 2 | ~5 |
| Error handlers | ~20 |
| `puts` + `put_hex8` + helpers | ~60 |
| COM1 putc | ~10 |
| Data (messages, DAP, boot_drive) | ~120 |
| **Total** | **~380 / 510** |
| **Remaining** | **~130 bytes** |

**If space ran out, first cuts:**
1. Shorten messages (remove "MyOS bootloader v0.1" → "MyOS")
2. Remove serial output (COM1 init + puts serial path) — saves ~60 bytes
3. Combine CHS/LBA into single path if target is known
4. Remove retry logic (single attempt) — risky but saves ~20 bytes

---

## 14. What This Does Not Do (Experiment 4+ Scope)

- ❌ Enable A20 line
- ❌ Load GDT / enter protected mode
- ❌ Set up paging
- ❌ Load kernel ELF
- ❌ Initialize heap / scheduler / drivers

All of the above are **Experiment 4 and beyond**. This bootloader is a minimal, correct foundation for the next experiment.

---

*End of Experiment 3 teaching document.*
