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
make test         # All tests (unit + smoke + exp03 + exp04 + exp04b + exp05a + exp05b + exp06 + exp07 + exp08a)
make lint         # Static analysis (cppcheck + clang-tidy + state-write + sched-rules check) on C sources
make clean        # Remove build/
```

### Bootloader & Kernel Execution (Experiments 4–7)
Stage 1 (`boot/boot.S`, LBA 0) loads Stage 2 (`boot/stage2.S`, LBA 1..16). Stage 2 collects the BIOS E820 memory map into `0x0500`, enables A20, loads `kernel.bin` from LBA 17 into bounce buffer `0x10000`, switches to 32-bit protected mode, copies the kernel to `0x00100000`, and jumps to `_kentry`. The freestanding C11 kernel preserves `BootInfo`, installs its 6-entry GDT and 256-entry IDT (`49` gates), remaps the 8259 PIC (`0x20`/`0x28`), initializes the 16-slot PCB table (`proc_init()`, PID `0` = `"kernel"`), runs a `100 Hz` PIT timer, loads TSS (`0x28`), enters ring 3 (`0x00400000` slot 1) to execute `hello` (PID 1), `psdemo` (PID 2), and `statedemo` (PID 3, exercising `sys_sleep(60)` and `sys_yield()`), dumps PID 3's state trace (`proc_trace_dump_pid(3)`) and the process table (`proc_dump()`), and halts:
```bash
make all
make run
```

## Project Structure
```
boot/           # Boot sector (boot.S, smoke.S, smoke_fail.S), stage 2 (stage2.S, stage2_stub.S), boot.inc, bootinfo.inc
kernel/         # Kernel entry, core (main, panic, exception, pcb, procevent.h, user, user_images), arch/x86 (GDT, TSS, IDT, ISR, IRQ, usermode, HAL), drivers (vga, serial, pic, pit), syscall (syscall, uaccess), lib, linker.ld
kernel/arch/    # Architecture-specific code (x86: entry.S, gdt_flush.S, isr.S, usermode.S, user_images.S, gdt.c/h, tss.c/h, idt.c/h, irq.c/h, trapframe.h, syscall_call.h, hal.c; hal.h)
kernel/include/ # Kernel-private headers (config.h, hal.h, exception.h, pic.h, pit.h, syscall.h, uaccess.h, user.h, kprintf.h, ksafe.h, kstring.h, panic.h, serial.h, vga.h)
include/myos/   # Shared headers (kernel + user): bootinfo.h, errno.h, procinfo.h, procstate.h, syscall.h, types.h, usermode.h
user/           # Userland: libmyos (crt0.S, syscall.c), init (hello.c, psdemo.c, statedemo.c), tests (evil_*.S, evil_syscalls.c, evil_procinfo.c, evil_sleep.c), user.ld
user/include/   # Userland headers (myos.h)
tests/          # Test suites (boot/: smoke.sh, exp03.sh..exp07.sh, golden/, templates/; unit/: test_*.c, stubs/)
scripts/        # Helper scripts (check-env.sh, gdb-init, check-boot-sector.sh, check-eof-newline.sh, check-state-writes.sh)
docs/           # Architecture, boot protocol, decisions, roadmap, syscalls, threat model, EXP03..EXP07 guides
build/          # Build output (gitignored)
```

## Documentation
- [ROADMAP](docs/ROADMAP.md) — Phases A–H, 14 experiments
- [ARCHITECTURE](docs/ARCHITECTURE.md) — Layered diagram, memory map, HAL
- [BOOT-PROTOCOL](docs/BOOT-PROTOCOL.md) — Stage 2 to kernel `_kentry` handoff ABI and BootInfo contract
- [THREAT_MODEL](docs/THREAT_MODEL.md) — Assets, attackers, mitigations
- [DECISIONS](docs/DECISIONS.md) — ADR-001 through ADR-024
- [SYSCALLS](docs/SYSCALLS.md) — Syscall table and i386 ABI
- [EXP03-BOOTLOADER](docs/EXP03-BOOTLOADER.md) — Experiment 3 bootloader guide
- [EXP04-PROTECTED-MODE](docs/EXP04-PROTECTED-MODE.md) — Experiment 4a protected mode guide
- [EXP04B-KERNEL-ENTRY](docs/EXP04B-KERNEL-ENTRY.md) — Experiment 4b kernel entry, C runtime, GDT, and console guide
- [EXP05-SYSTEM-CALL](docs/EXP05-SYSTEM-CALL.md) — Experiment 5a IDT, exceptions, PIC/PIT, and `int 0x80` syscall guide
- [EXP05B-USER-MODE](docs/EXP05B-USER-MODE.md) — Experiment 5b ring-3 user mode, TSS, segmented sandbox, and fault containment guide
- [EXP06-PCB](docs/EXP06-PCB.md) — Experiment 6 Process Control Block, process table, and `sys_procinfo` guide
- [EXP07-STATE-MACHINE](docs/EXP07-STATE-MACHINE.md) — Experiment 7 Process State Machine, invariants, trace ring, and `sys_sleep` / `sys_yield` guide
- [EXP08A-SCHEDULER-CORE](docs/EXP08A-SCHEDULER-CORE.md) — Experiment 8a cooperative scheduler core, `swtch()`, `proc_first_entry`, and FPU/SIMD isolation guide
- [LINT-SUPPRESSIONS](docs/LINT-SUPPRESSIONS.md) — Audit of every single-line `NOLINT` suppression

## Current Phase
**Experiment 8a Complete**: xv6-style cooperative scheduler core (`sched_run()` on `g_sched_ctx`, `sched()`, `sched_pick_next()`), stack-switching `swtch()` + `proc_first_entry` (`isr_return`), `proc_spawn_user()` / `proc_exit_current()` (replacing `g_kernel_ctx` / `usermode.S`), real multi-process `sys_sleep` / `sys_yield`, FPU/SIMD isolation (`CR0.EM`/`TS`, `CR4.OSFXSR` -> `evil_fpu` `#NM` / `evil_sse` `#UD`), `scripts/check-sched-rules.sh`, ASan/UBSan `test_sched` & `test_cpu_ctx`, and QEMU `exp08a` tests (`exp08a_yield`, `exp08a_sleep_yield`, `exp08a_stack_canary`, `exp08a_suite`).
Next: Experiment 8b (`fork`/`exec`/`wait`) per [ROADMAP](docs/ROADMAP.md).

**Note**: Experiments 1 and 2 are "Not for Evaluation" per the lab sheet. Tag `exp01-setup` is a historic alias and must not be deleted.

## License
MIT (or as specified per experiment)
