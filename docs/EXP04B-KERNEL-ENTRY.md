# Experiment 4b: Kernel Entry, C Runtime, and Early Console

## Lab Requirement
> "Experiment 4. Activating Execution Environment: Migrate from a 16-bit bootloader to a functional 32-bit execution environment for MyOS."

Experiment 4b builds on Experiment 4a (`d435876`) by having Stage 2 load the compiled ELF-derived kernel binary (`build/kernel.bin`) from disk into physical memory at 1 MiB (`0x00100000`), hand off execution in 32-bit flat protected mode to `_kentry`, establish a freestanding C11 execution environment, install a kernel-owned GDT, bring up dual VGA + COM1 serial output with `kprintf`/`kpanic`, and run deterministic self-tests plus ASan/UBSan host unit tests and byte-exact QEMU verification.

## End-to-End Boot-to-Kernel Flow

1. **Stage 1 (`boot/boot.S`, LBA 0 at `0x7C00`)**:
   Loads 16 sectors (`8 KiB`) of Stage 2 from LBA 1..16 into `0x0000:0x7E00`, verifies `STAGE2_MAGIC` (`0x594D` / `"MY"`), and jumps to `0x7E02` with `%dl = boot_drive`.
2. **Stage 2 Real Mode (`boot/stage2.S`, LBA 1..16 at `0x7E00`)**:
   - Collects BIOS E820 memory map (`INT 15h, EAX=0xE820`) into `struct myos_bootinfo` at `0x0500` (`MYOS_BOOTINFO_MAGIC = 0x4F594D42`).
   - Enables and verifies A20 (`INT 15h AH=0x2401` / Fast A20 port `0x92`).
   - Loads `KERNEL_SECTORS` sectors from `KERNEL_LBA = 17` into the real-mode bounce buffer at `KERNEL_LOAD_BUF = 0x10000` (`0x1000:0x0000`, below the 1 MiB real-mode boundary) using `INT 13h AH=0x41` + chunked `AH=0x42` (up to `KERNEL_CHUNK_SECS = 64` sectors per transfer, advancing `%es` by `(sectors * 512) >> 4`, i.e., `shlw $5`, with up to 3 disk reset/retry attempts via `k_retry` in memory).
3. **Stage 2 Protected Mode (`boot/stage2.S`)**:
   - Loads temporary Stage 2 GDT, sets `CR0.PE = 1`, `ljmp $0x08, $pm_entry`, sets `DS=ES=FS=GS=SS=0x10`, `ESP=0x90000`.
   - Prints `Protected mode OK`, `CR0=0x00000011`, `CS=0x0008`, `Jumping to kernel`.
   - Copies `KERNEL_SECTORS * 128` dwords (`rep movsl`) from `0x10000` to `KERNEL_PHYS = 0x100000`.
   - Loads handoff registers (`EAX = BOOTINFO_MAGIC`, `EBX = BOOTINFO_PHYS_ADDR = 0x0500`) and jumps to `0x100000` (`_kentry`).
4. **Kernel Assembly Entry (`kernel/arch/x86/entry.S` at `0x100000`, `.text.boot`)**:
   - Executes `cli; cld` and verifies `EAX == 0x4F594D42` (on mismatch: writes `'B'`, `'M'` to VGA cells 0–1 white-on-red, emits `"BM\r\n"` to COM1, exits QEMU with `0x11` under `TEST_BUILD`, or halts).
   - Preserves `EBX` in `%esi`, switches `%esp` to `kernel_stack_top` (16-byte aligned top of 16 KiB `.bss` stack), clears `EFLAGS` (`pushl $0; popfl`), and zeroes `[__bss_start, __bss_end)` using `rep stosl` + tail `rep stosb` so any byte size works cleanly.
   - Aligns the stack to 16 bytes right before `call kearly_entry` (`subl $12, %esp; pushl %esi`) per the System V i386 cdecl ABI.
5. **Early C Entry (`kernel/core/main.c`)**:
   - `kearly_entry(raw_bootinfo)` initializes COM1 (`serial_init`, 115200 8N1) and VGA (`vga_init`, `0xB8000`), copies `sizeof(struct myos_bootinfo)` from `0x0500` into static `.bss` `k_bootinfo` (`>= 0x100000`) via `kmemcpy_checked`, validates magic, and calls `kmain(&k_bootinfo)`.
   - `kmain()` prints boot info and all E820 entries, computes usable RAM above 1 MiB (`129920 KiB` with `-m 128M`), installs the kernel-owned GDT (`gdt_init`), checks `.bss`/`.data` via `volatile` probes (`s_bss_probe`, `s_data_probe`) and `ksafe`/`kstring` self-tests, reports `Self-tests: PASS`, emits QEMU exit `0x10` (status `33`) under `TEST_BUILD`, and enters `hal_halt()` (`Kernel halted.`).

## Physical Memory Layout (Experiment 4b)

| Address Range | Contents | Owner |
|---------------|----------|-------|
| `0x00000500 – 0x00000B0F` | Initial `struct myos_bootinfo` | Stage 2 -> copied to `k_bootinfo` |
| `0x00007C00 – 0x00007DFF` | Stage 1 MBR boot sector (`512 B`) | BIOS / `boot/boot.S` |
| `0x00007E00 – 0x00009DFF` | Stage 2 bootloader (`8 KiB`) + temporary GDT | `boot/stage2.S` (reclaimable after `gdt_init`) |
| `0x00010000 – 0x0004FFFF` | Kernel real-mode bounce buffer (up to `256 KiB`) | Stage 2 `load_kernel` |
| `0x00090000` (grows down) | Stage 2 protected-mode stack | `boot/stage2.S` |
| `0x000B8000 – 0x000B8F9F` | VGA color text buffer (`80x25`) | `kernel/drivers/vga.c` |
| `0x00100000 – __kernel_end` | Kernel ELF flat image (`.text.boot`, `.text`, `.rodata`, `.data`, `.bss` incl. 16 KiB `kernel_stack` and `k_bootinfo`) | `kernel/linker.ld` |

## Technical Design Highlights

- **Linker Script (`kernel/linker.ld`)**: Places `.text.boot` first at `0x00100000` (`_kentry` == `0x100000`), aligns sections on 4 KiB page boundaries (`ALIGN(4096)`), exports `__kernel_start`, `__bss_start`, `__bss_end`, `__kernel_end`, and discards `.eh_frame`, `.note.*`, and `.comment` from `kernel.bin`. Uses `.section .note.GNU-stack,"",@progbits` in `entry.S` so binutils 2.42 `--fatal-warnings` knows no executable stack is required.
- **Compiler Support (`kernel/lib/string.c`, `kernel/lib/compiler_support.c`)**: Compiled with `-fno-tree-loop-distribute-patterns` so GCC at `-O2` cannot replace byte copy/fill loops in `kmemcpy`/`kmemset`/`kmemmove`/`kmemcmp` with tail/recursive calls back to `memcpy`/`memset`. Parameter types in `kernel/include/kstring.h` bundle buffer/length/fill descriptors (`struct kmem_cregion`, `struct kmem_fill`, `struct kmem_pair`) so `clang-tidy` `bugprone-easily-swappable-parameters` passes without suppressions.
- **Kernel-Owned GDT (`kernel/arch/x86/gdt.c`)**: Builds Null (`0x00`), Code (`0x08`, `0x00CF9A000000FFFF`), and Data (`0x10`, `0x00CF92000000FFFF`) descriptors in `.bss` (`s_gdt`) and reloads `DS/ES/FS/GS/SS=0x10` plus `ljmp $0x08, $1f`. Reloading data segments in QEMU causes the CPU hardware to set the Accessed bit (`0x92 -> 0x93`, yielding `0x00cf93000000ffff` when inspected in GDB), proving the CPU actively switched from Stage 2's GDT in low memory (`0x7E00`) to `s_gdt` above 1 MiB.
- **Freestanding Formatted Output & Panic (`kernel/lib/printf.c`, `kernel/core/panic.c`)**: `kvsnprintf` supports `%c`, `%s`, `%d`, `%u`, `%x`, `%X`, `%p`, `-`/`0`/width formatting using `uintptr_t` digit conversion (clean on both 32-bit target and 64-bit ASan/UBSan host tests). `PANIC(...)` prints location (`file:line`), switches VGA to white-on-red, writes both VGA and COM1, exits with `KTEST_EXIT_FAIL` (`0x11` -> host status `35`) only under `TEST_BUILD`, and halts.

## `TEST_*` Compile-Time Blocks Inventory

All automated QEMU tests run the **real** production sources; only explicit `#ifdef TEST_*` instrumentation hooks differ:

| Macro | Location | Purpose |
|-------|----------|---------|
| `TEST_BUILD` | `boot/boot.S`, `boot/stage2.S`, `kernel/arch/x86/entry.S`, `kernel/arch/hal.h`, `kernel/arch/x86/hal.c`, `kernel/core/main.c`, `kernel/core/panic.c` | Enables deterministic QEMU `isa-debug-exit` (`0x10 -> 33`, `0x11 -> 35`); stripped completely in production builds (`nm build/kernel.elf \| grep -c ktest_exit` is `0`) |
| `TEST_PANIC` | `kernel/core/main.c` | Triggers `PANIC("test panic %d", 42)` after printing the kernel banner (`exp04b_panic`) |
| `TEST_POISON_RAM` | `boot/stage2.S` | Fills `0x100000` (`128 KiB`) with `0xAAAAAAAA` prior to copying `kernel.bin`, proving `entry.S` zeroes `.bss` completely (`exp04b_poison`) |
| `TEST_BAD_BOOT_MAGIC` | `boot/stage2.S` | Passes `EAX = 0xDEADBEEF` instead of `BOOTINFO_MAGIC` to verify `_kentry` bad-magic rejection (`exp04b_bad_magic`) |
| `TEST_STOP_AFTER_PM` | `boot/stage2.S` | Halts/exits after Exp 4a protected-mode checks without loading or jumping to a kernel (keeps Exp 4a regression suite intact) |
| `TEST_DISABLE_A20`, `TEST_FORCE_NO_E820`, `TEST_FORCE_A20_FAIL` | `boot/stage2.S` | Exp 4a negative/retry test hooks (`exp04_a20_forced`, `exp04_no_e820`, `exp04_a20_fail`) |
| `TEST_FORCE_DISK_ERROR` | `boot/boot.inc` (`BIOS_INT13`) | Exp 3 retry failure test hook (`retry_fail`) |

## Bugs Found and Fixed During Experiment 4b

1. **Missing `.note.GNU-stack` section in `kernel/arch/x86/entry.S`**: Binutils 2.42 (`ld --fatal-warnings`) warned `missing .note.GNU-stack section implies executable stack` and aborted the kernel link until `.section .note.GNU-stack,"",@progbits` was added.
2. **GCC `-O2` constant-folding/eliding `.bss` and `.data` probes**: Non-`volatile` `static` `s_bss_probe` and `s_data_probe` in `kernel/core/main.c` were optimized out by GCC (leaving `.data` at `1 B` and `.bss` at `17998 B`). Marking both `volatile` kept them in `.bss`/`.data` (`83530 B` / `5 B`) so self-tests genuinely read memory.
3. **Makefile variable evaluation ordering for `KERNEL_SIZE_INC`**: `KERNEL_SIZE_INC` was originally defined below `$(STAGE2_BIN): $(STAGE2_SRC) $(KERNEL_SIZE_INC)`, so GNU Make expanded an empty prerequisite at parse time. Moving `KERNEL_*` definitions above `$(STAGE2_BIN)` restored the build dependency.
4. **Missing `pipefail` masking linker errors**: Under Make's default `/bin/sh`, `$(LD) ... | tee -a build/build.log` masked linker failures behind `tee`'s exit code `0`. Adding `SHELL := /bin/bash` and `.SHELLFLAGS := -o pipefail -c` guarantees compiler/linker failures stop the build immediately.
5. **Off-by-one assertion in `tests/unit/test_printf.c`**: Expected return value for `"(null) A % %z"` was initially written as `12` instead of the true length `13` (caught immediately on the first ASan host run).
6. **`clang-tidy` static analysis findings on initial kernel C sources**: `misc-include-cleaner` (missing direct `<stdint.h>`/`<stddef.h>` includes) and `bugprone-easily-swappable-parameters` (`gdt_encode_entry`, `vga_write_cell`, `fmt_emit_pad`, `kmemcpy`/`kmemset`/`kmemmove`/`kmemcmp`) were fixed structurally via typed parameter structs (`struct gdt_desc`, `struct vga_pos`, `struct fmt_pad`, `struct kmem_cregion`/`kmem_fill`/`kmem_pair`). Only `hal_outb` (`outb` port/value I/O) and `compiler_support.c` (GCC freestanding `memcpy`/`memset`/`memmove`/`memcmp` runtime symbols without hosted `<string.h>`) retain narrow single-line `NOLINT` annotations.
7. **Trailing newline compliance on bad-magic golden file**: `entry.S` initially emitted `"BM"` with no line terminator, causing `scripts/check-eof-newline.sh` to flag `tests/boot/golden/exp04b_bad_magic.txt`. Updating `bad_boot_magic` to emit `"BM\r\n"` keeps serial logs well-formed and satisfies repository EOL checks.

## Running & Regenerating Golden Files (QEMU 8.2.x)

`tests/boot/exp04b.sh` enforces `qemu-system-i386 --version` matching `QEMU emulator version 8.2.*` and passes `-m 128M` so SeaBIOS produces the exact 6 E820 entries expected by `cmp -s`:
- **Floppy test note (`exp04b_floppy`)**: On QEMU 8.2.2 + SeaBIOS, booting `-fda` (drive `0x00`) returns `CF=1` for `INT 13h AH=0x41` (`Check Extensions Present`), so Stage 2 cleanly prints `No INT13 ext` and exits with `FAIL_EXIT` (`35`), exercised as a deterministic negative test alongside `exp04b_bad_magic` and `exp04b_panic`.

To run tests or regenerate goldens cleanly after intentional serial output changes on QEMU 8.2.x:

```bash
make clean && make test
make lint

# Inspect live serial logs generated by a clean test run:
ls -l build/serial_exp04b_*.log
# Compare differences byte-for-byte before updating any golden:
diff -u <(xxd tests/boot/golden/exp04b_kernel.txt) <(xxd build/serial_exp04b_kernel.log)
```

## Viva Study Q&A (15 Questions)

1. **Why must Stage 2 load the kernel to `0x10000` first instead of directly to `0x100000`?**
   BIOS `INT 13h` disk reads run in 16-bit real mode (`CS/ES:BX`), which can only address up to `0xFFFF:0xFFFF` (`~1 MiB + 64 KiB` only with A20), and SeaBIOS/real-mode pointers work cleanly in conventional memory `< 640 KiB`. Therefore Stage 2 reads `kernel.bin` into a bounce buffer at `0x10000` (`0x1000:0x0000`), switches to 32-bit protected mode, and copies it with `rep movsl` to `0x100000`.
2. **Why is the bounce buffer at `0x10000` (`256 KiB` capacity up to `0x4FFFF`) safe?**
   Real-mode stack is `0x0B10..0x7BFF`, Stage 1 is `0x7C00`, Stage 2 is `0x7E00..0x9DFF`, and the E820 PM stack is at `0x90000` downward (`~64 KiB` down to `0x80000`). Up to `KERNEL_MAX_SECTORS = 512` sectors (`256 KiB`) fits in `0x10000..0x4FFFF` without overlapping Stage 2, the PM stack, EBDA (`0x9FC00`), or VGA/BIOS (`0xA0000+`).
3. **Why does `load_kernel` advance `%es` using `shlw $5` per chunk?**
   Each sector is `512 = 2^9` bytes, and each real-mode segment unit is `16 = 2^4` bytes. Thus advancing the base address by `N * 512` bytes equals advancing `%es` by `N * 512 / 16 = N * 32 = N << 5` (`shlw $5`). Limiting transfers to `KERNEL_CHUNK_SECS = 64` keeps each `INT 13h AH=0x42` read strictly within one `64 KiB` segment (`64 * 512 = 32 KiB`).
4. **Why is `.text.boot` placed first in `kernel/linker.ld`?**
   Because `build/kernel.bin` is a flat binary created by `objcopy -O binary`, Stage 2 jumps directly to byte offset `0` at `0x00100000`. Placing `.text.boot` first ensures `_kentry` sits at exact physical address `0x00100000` regardless of function ordering in other object files.
5. **Why does `_kentry` check `EAX == 0x4F594D42` before setting the stack or zeroing `.bss`?**
   If an incompatible bootloader jumps to `_kentry`, touching arbitrary memory or trusting `EBX` could corrupt hardware or triple-fault silently. Checking the handoff magic first using only registers (`%eax`), VGA MMIO (`0xB8000`), and `COM1` (`0x3F8`) guarantees fail-fast diagnostics.
6. **Why does `_kentry` copy `%ebx` to `%esi` before zeroing `.bss`?**
   Zeroing `.bss` uses `rep stosl` / `rep stosb`, which overwrite `%eax`, `%ecx`, `%edx`, and `%edi`. `%esi` is callee-saved / untouched by `stos`, preserving the physical `BootInfo` pointer until it is pushed onto the new kernel stack.
7. **How does `_kentry` satisfy System V i386 16-byte stack alignment?**
   `kernel_stack_top` in `.bss` is aligned to 16 bytes (`.align 16`). `_kentry` sets `%esp = kernel_stack_top`, executes `subl $12, %esp` and pushes one 4-byte argument (`pushl %esi`), leaving `%esp` 16-byte aligned (`0x107000`, `%esp % 16 == 0`) immediately before `call kearly_entry`.
8. **How is `.bss` zeroing safe if `__bss_end - __bss_start` is not a multiple of 4?**
   `entry.S` saves the byte count in `%edx`, divides `%ecx` by 4 (`shrl $2`) for fast dword `rep stosl`, then restores `%edx & 3` into `%ecx` for a byte-by-byte tail `rep stosb`. `nm` verified `__bss_start = 0x103008` and `__bss_end = 0x117652` (`83530` bytes, `83530 % 4 == 2`), which `entry.S` zeroes exactly.
9. **How do we prove `.bss` zeroing actually works at runtime?**
   Under `TEST_POISON_RAM`, Stage 2 fills `128 KiB` starting at `0x100000` with `0xAAAAAAAA` before copying `kernel.bin` (which omits `.bss` since it is `NOBITS`). `main.c` checks all `64 KiB` of `s_bss_probe` equal `0`, and `exp04b_poison` matches `exp04b_kernel` byte-for-byte.
10. **Why must `kearly_entry` copy `struct myos_bootinfo` from `0x0500` into `k_bootinfo`?**
    Physical `0x0500..0x0B0F` lies in low memory below 1 MiB, which later experiments will reclaim or reuse once virtual memory/paging is enabled. Copying into `k_bootinfo` (`0x117020` in kernel `.bss`) preserves the boot drive and E820 map safely alongside the kernel.
11. **Why does the kernel install its own GDT if Stage 2 already entered protected mode with a GDT?**
    Stage 2's GDT resides at `0x7E00..0x9DFF` in low bootloader memory that will later be reclaimed. Installing `s_gdt` inside kernel `.bss` (`0x117638`) and reloading `CS=0x08` + `DS/ES/FS/GS/SS=0x10` detaches the CPU cleanly from Stage 2 memory.
12. **Why did GDB show `0x00cf93000000ffff` instead of `0x00cf92000000ffff` in `s_gdt[2]` after `gdt_init()`?**
    Because `gdt_init()` wrote access byte `0x92` (`P=1, DPL=0, S=1, Type=0010`), and when the CPU loaded `DS=0x10`, `ES=0x10`, `SS=0x10` right after `lgdt`, the x86 hardware automatically set bit 0 (the Accessed bit `A=1`), turning `0x92` into `0x93` inside the live descriptor in RAM.
13. **Why are `string.c` and `compiler_support.c` compiled with `-fno-tree-loop-distribute-patterns`?**
    At `-O2`, GCC's loop-distribution pass recognizes standard byte-copy and byte-fill `for` loops and rewrites them into calls to `memcpy`/`memset`. Without that flag, `kmemcpy` -> `memcpy` -> `kmemcpy` could compile into infinite mutual recursion in a freestanding kernel.
14. **Why are `-mgeneral-regs-only`, `-fno-pic -fno-pie`, and `-fno-stack-protector` required for kernel C compilation?**
    Before SSE/x87 state or TLS/canary runtime support is initialized, `-mgeneral-regs-only` prevents GCC from emitting SSE/MMX instructions that would `#NM` fault; `-fno-pic -fno-pie` avoids GOT-relative addressing in a fixed-physical flat binary; `-fno-stack-protector` disables `__stack_chk_fail` references.
15. **How do we verify `TEST_BUILD` debug-exit code never leaks into the production kernel?**
    `hal.h`/`hal.c`/`entry.S`/`panic.c`/`main.c` guard `ktest_exit` and test triggers strictly under `#ifdef TEST_BUILD`. Building the production target verifies `nm build/kernel.elf | grep -c ktest_exit` returns `0` while `nm build/kernel_test.elf | grep -c ktest_exit` returns `1`.
