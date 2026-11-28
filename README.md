# MyOS

A 32-bit x86 educational-to-professional operating system. Built for a university OS lab (14 experiments) with a long-term vision of a secure communications OS.

## Quickstart

### Prerequisites (Ubuntu 24.04)
```bash
sudo apt update && sudo apt install -y \
    build-essential gcc-multilib gdb qemu-system-x86 \
    cppcheck clang-tidy make xxd
```

### Verify Environment
```bash
./scripts/check-env.sh
```

### Build & Run
```bash
make all          # Build build/myos.img (stage1 + stage2 + kernel)
make kernel       # Build build/kernel.elf, build/kernel.bin, build/kernel_size.inc
make run          # QEMU (-m 128M) with serial output to terminal
make run-smoke    # QEMU with serial output to terminal (smoke test image)
make run-headless # QEMU headless with serial log + debug exit
make debug        # QEMU paused (-m 128M), attach with: gdb -x scripts/gdb-init
make gdb          # Run gdb from repo root with scripts/gdb-init
make unit         # Host unit tests (ASan + UBSan)
make test         # All tests (unit + smoke + exp03 + exp04 + exp04b)
make lint         # Static analysis (cppcheck + clang-tidy) on C sources
make clean        # Remove build/
```

### Bootloader & Kernel Execution (Experiment 4)
Stage 1 (`boot/boot.S`, LBA 0) loads Stage 2 (`boot/stage2.S`, LBA 1..16). Stage 2 collects the BIOS E820 memory map into `0x0500`, enables A20, loads `kernel.bin` from LBA 17 into bounce buffer `0x10000`, switches to 32-bit protected mode, copies the kernel to `0x00100000`, and jumps to `_kentry`. The freestanding C11 kernel preserves `BootInfo`, installs its own GDT, initializes VGA + COM1 consoles (`kprintf`, `kpanic`), runs self-tests, and halts cleanly:
```bash
make all
make run
```

## Project Structure
```
boot/           # Boot sector (boot.S, smoke.S, smoke_fail.S), stage 2 (stage2.S, stage2_stub.S), boot.inc, bootinfo.inc
kernel/         # Kernel entry, core, GDT, HAL, drivers (vga, serial), lib (printf, string, compiler_support), linker.ld
kernel/arch/    # Architecture-specific code (x86: entry.S, hal.c, gdt.c, gdt.h; hal.h)
kernel/include/ # Kernel-private headers (hal.h, kcompiler.h, kprintf.h, ksafe.h, kstring.h, panic.h, serial.h, vga.h)
include/myos/   # Shared headers (kernel + user): bootinfo.h, types.h
user/           # Userland (future experiments)
user/include/   # Userland headers (future experiments)
tests/          # Test suites (boot/: smoke.sh, exp03.sh, exp04.sh, exp04b.sh, golden/; unit/: test_*.c)
scripts/        # Helper scripts (check-env.sh, gdb-init, check-boot-sector.sh, check-eof-newline.sh)
docs/           # Architecture, boot protocol, decisions, roadmap, syscalls, threat model, EXP03..EXP04B guides
build/          # Build output (gitignored)
```

## Documentation
- [ROADMAP](docs/ROADMAP.md) — Phases A–H, 14 experiments
- [ARCHITECTURE](docs/ARCHITECTURE.md) — Layered diagram, memory map, HAL
- [BOOT-PROTOCOL](docs/BOOT-PROTOCOL.md) — Stage 2 to kernel `_kentry` handoff ABI and BootInfo contract
- [THREAT_MODEL](docs/THREAT_MODEL.md) — Assets, attackers, mitigations
- [DECISIONS](docs/DECISIONS.md) — ADR-001 through ADR-011
- [SYSCALLS](docs/SYSCALLS.md) — Syscall table and i386 ABI
- [EXP03-BOOTLOADER](docs/EXP03-BOOTLOADER.md) — Experiment 3 bootloader guide
- [EXP04-PROTECTED-MODE](docs/EXP04-PROTECTED-MODE.md) — Experiment 4a protected mode guide
- [EXP04B-KERNEL-ENTRY](docs/EXP04B-KERNEL-ENTRY.md) — Experiment 4b kernel entry, C runtime, GDT, and console guide

## Current Phase
**Experiment 4 Complete (4a + 4b)**: 32-bit protected mode activation, kernel load at `0x00100000`, `_kentry`, `kearly_entry`/`kmain`, kernel-owned GDT, VGA + COM1 console, `kprintf`/`kpanic`, ASan/UBSan host unit tests, and QEMU byte-exact verification.
Next: Experiment 5 (interrupts / IDT) per [ROADMAP](docs/ROADMAP.md).

**Note**: Experiments 1 and 2 are "Not for Evaluation" per the lab sheet. Tag `exp01-setup` is a historic alias and must not be deleted.

## License
MIT (or as specified per experiment)
