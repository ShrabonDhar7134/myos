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
make exp03-image  # Create build/myos.img (Experiment 3 production)
make run          # QEMU with serial output to terminal (Exp 3 production)
make run-smoke    # QEMU with serial output to terminal (smoke test image)
make run-headless # QEMU headless with serial log + debug exit (Exp 3)
make debug        # QEMU paused, attach with: gdb -x scripts/gdb-init
make gdb          # Run gdb from repo root with scripts/gdb-init
make test         # Headless tests (smoke + exp03, prints PASS/FAIL)
make lint         # Static analysis on C sources
make clean        # Remove build/
```

### Smoke Test
The smoke test writes `M` to COM1 (serial port) and exits QEMU via isa-debug-exit.
```bash
make test
# Output: PASS
```

### Experiment 3 Bootloader
The Experiment 3 bootloader loads stage 2 from disk (LBA 1) with retry logic:
```bash
make exp03-image  # Creates build/myos.img
make run          # Boots the Exp 3 image in QEMU
```

## Project Structure
```
boot/           # Boot sector (smoke.S, boot.S, boot_baddrive.S), stage-2 loader (stage2_stub.S)
kernel/         # Kernel subsystems (core, mm, proc, ipc, sync, fs, drivers, syscall)
kernel/arch/    # Architecture-specific code (x86, arm64)
kernel/include/ # Kernel-private headers
include/myos/   # Shared headers (kernel + user): syscall numbers, errno, capabilities, ABI
user/           # Userland (libmyos, init, shell, bridge, tools)
user/include/   # Userland headers
host-tools/     # Build-time tools (future)
tests/          # Test suites (boot/, attacks/)
scripts/        # Helper scripts (check-env.sh, gdb-init, force_disk_error.py, check-boot-sector.sh, check-eof-newline.sh)
docs/           # Architecture, threat model, decisions, roadmap, syscalls, EXP03-BOOTLOADER.md
build/          # Build output (gitignored)
```

## Documentation
- [ROADMAP](docs/ROADMAP.md) — Phases A–H, 14 experiments
- [ARCHITECTURE](docs/ARCHITECTURE.md) — Layered diagram, memory map, HAL
- [THREAT_MODEL](docs/THREAT_MODEL.md) — Assets, attackers, mitigations
- [DECISIONS](docs/DECISIONS.md) — ADR-001 (x86/QEMU), ADR-002 (C/GAS), ADR-003 (AT&T syntax), ADR-004 (experiment tags), ADR-005 (directory layout), ADR-006 (include convention), ADR-007 (non-experiment tags)
- [SYSCALLS](docs/SYSCALLS.md) — Syscall table and i386 ABI

## Current Phase
**Experiment 1-2 Scaffold**: Repository setup, build system, CI smoke test.
Next: `exp03-bootloader` — BIOS boot sector loads stage-2 from disk (LBA).

**Note**: Experiments 1 and 2 are "Not for Evaluation" per the lab sheet. Tag `exp01-setup` is a historic alias and must not be deleted.

## License
MIT (or as specified per experiment)
