# MyOS Threat Model

## Assets

| Asset | Description | Sensitivity |
|-------|-------------|-------------|
| Kernel memory | Code, page tables, capability tables, scheduler state | Critical |
| Process isolation | Address spaces, capability spaces, thread contexts | Critical |
| Vault keys | Master key, per-file keys, key encryption keys | Critical |
| Messages | E2EE message plaintext, metadata, Double Ratchet state | High |
| Voice frames | Encrypted Opus frames, call metadata | High |
| Camera data | Encrypted images/video, thumbnails, metadata | High |
| Boot integrity | Bootloader, kernel, initramfs signatures | Critical |

## Attackers

| Attacker | Capabilities | Motivation |
|----------|--------------|------------|
| Malicious user program | Arbitrary syscalls, memory corruption in own process, capability invocation | Escalate privilege, leak data, bypass capability checks |
| Malicious disk image | Crafted filesystem, boot sector, ELF binaries, kernel modules | Persist, execute code at boot, corrupt kernel parsing |
| Malicious network peer | Arbitrary packets, TLS MITM (if cert validation broken), DoS | Decrypt traffic, inject messages, exploit parser bugs |
| Physical attacker with device | DMA (if IOMMU absent), cold boot, JTAG, firmware flashing | Extract keys, bypass login, install persistent implants |
| Tampered bootloader | Modified stage-1/stage-2, evil maid, supply chain | Subvert chain of trust, install rootkit before kernel |

## Out of Scope (Honest Assessment)

| Item | Reason |
|------|--------|
| Baseband / cellular modem | Separate processor, proprietary firmware, no visibility |
| Side-channel attacks (cache, timing, power, EM) | Requires hardware mitigation; documented but not solved in software alone |
| Supply chain (compiler, toolchain, hardware backdoors) | Requires reproducible builds + diverse double-compilation + hardware audits; tracked in Phase G/H |
| Rowhammer / DRAM disturbance | Requires ECC + targeted refresh; mitigated in hardware config |
| Speculative execution (Spectre/Meltdown) | Mitigated via retpoline, IBRS, KPTI in Phase B; not eliminated |

---

## Applies to the Current 32-bit i386/QEMU Target

### Malicious User Program & System Call Attack Surface (Experiment 5a + 5b)
- **Attack surface (`int $0x80` & ring-3 execution)**: Untrusted ring-3 code controls `EAX` (syscall number), `EBX..EBP` (arguments), segment-relative pointers (`buf`), sizes (`len`), registers, and user stack/instructions. Without strict privilege separation and mediation, a malicious program can execute privileged instructions (`cli`, `outb`), load kernel selectors, read/corrupt kernel memory, spoof interrupts (`int $0x21`), hang the CPU (`jmp .`), or exploit confused-deputy syscall pointers.
- **Mitigations implemented in Experiment 5a**:
  - **Syscall number bounds check**: `syscall_dispatch()` rejects `num == 0` (`SYS_INVALID`), `num >= SYS_MAX`, or `NULL` handlers with `-ENOSYS` before indexing `s_syscall_table`.
  - **Overflow-checked pointer & length validation (`uaccess_range_ok`)**: Rejects `NULL`, `low >= high`, out-of-window addresses, and `addr + len` 32-bit wraparound via `__builtin_add_overflow` (`ksafe_add_uptr`). No kernel code outside `copy_from_user()`/`copy_to_user()` dereferences user pointers.
  - **Bounded stack staging**: `sys_write()` validates `fd` (`1` or `2` only -> `-EBADF`), caps `len <= MAX_WRITE_LEN` (`4096` -> `-EINVAL`), and copies in `256`-byte chunks.
  - **Interrupt gate `IF=0` on entry**: IDT vector `0x80` uses a 32-bit Interrupt Gate (`DPL=3`) while `0..47` use `DPL=0`.
- **Mitigations implemented in Experiment 5b**:
  - **Privilege separation (`CPL=3`) & TSS `esp0`**: User code executes at ring 3 (`USER_CS=0x1B`, `USER_DS=0x23`, `IOPL=0`), cannot execute `cli`/I/O ports (`iomap_base = sizeof(struct tss)` beyond TSS limit), cannot load `DPL=0` selectors or call `DPL=0` IDT gates (`int $0x21`), and transitions onto an isolated 8 KiB `tss_kernel_stack` on traps.
  - **Segmented 1 MiB sandbox & offset translation (`ADR-013`)**: User segments span `[0x00400000, 0x00500000)` with `[0, 0x1000)` unused as a `NULL` guard; `uaccess_translate()` checks `[USER_CODE_OFFSET, USER_SIZE]` and overflow-checks `USER_BASE + addr` and `lin + len` before `copy_from_user`/`copy_to_user`.
  - **Sandbox scrubbing**: `user_run()` zeroes the full 1 MiB user region before loading each binary so prior runs cannot leak secrets.
  - **Fault & CPU-DoS containment**: Ring-3 exceptions print a one-line `USER FAULT` diagnostic and unwind cleanly via `user_exit(0x100 | vector)` instead of panicking the kernel; the 100 Hz PIT watchdog terminates infinite loops after `50` ticks (`0x200`).
- **Mitigations implemented in Experiment 6**:
  - **PCB integrity checks (`PCB_MAGIC`)**: Every PCB accessor validates `magic == PCB_MAGIC`, slot ownership, and legal state (`PANIC` on tampering or use-after-free).
  - **Kernel stack overflow canary (`KSTACK_CANARY = 0x4B53544B`)**: Each process's 8 KiB kernel stack (and boot stack) carries a bottom canary verified on PIT IRQ0 ticks, exit, and `proc_free()`.
  - **Per-process slot isolation & zeroing**: Slots `1..15` occupy disjoint 1 MiB windows (`0x00400000 + (k - 1) * 0x100000`), and `user_run()` zeroes only the target slot before loading an image.
  - **Sanitized `sys_procinfo` ABI & bounds validation**: Validates `buf_len == sizeof(struct proc_info)` (`40`) and `uaccess_translate()` before PID lookup, zero-initializes `struct proc_info` (`reserved0 == 0` and zero-padded `name`), and never modifies the user buffer on error.
  - **Wrap-safe watchdog (`ticks_after`) & NMI containment**: Modular tick comparisons survive 32-bit wraparound; hardware NMI (vector 2) returns via `iret` without killing ring-3 programs.
- **Mitigations implemented in Experiment 7**:
  - **Table-driven state machine & single-writer enforcement (`ADR-018`)**: Only the 12 legal `(state, event)` entries in `s_next_state[6][10]` can transition; `proc_set_state()` is deleted and `scripts/check-state-writes.sh` fails `make lint` if any source outside `kernel/core/pcb.c` writes `->state` or `.state`. Illegal events or violations of invariants `I1..I6` immediately halt the kernel (`PANIC`).
  - **Bounded `sys_sleep` & ring-0 `-EPERM` checks**: `sys_sleep()` validates `ticks <= MAX_SLEEP_TICKS` (`1000`, `-EINVAL` above), treats `0` as `sys_yield()`, and both `sys_sleep` and `sys_yield` return `-EPERM` when invoked from ring 0 (`from_user == false`) so kernel PID `0` cannot block.
  - **CPU-time watchdog (`ADR-019`)**: `cpu_ticks` increments only when `cur->pid != 0 && cur->state == PROC_RUNNING`, preventing sleeping processes from being killed while infinite CPU loops (`evil_loop`) still terminate at `51` CPU ticks (`0x200`).
- **Mitigations implemented in Experiment 8a**:
  - **FPU/SIMD isolation & covert-channel removal (`ADR-024`)**: `sched_run()` sets `CR0.EM=1`, `CR0.TS=1` and clears `CR4.OSFXSR`, `CR4.OSXMMEXCPT` while user processes execute (and the kernel compiles with `-mgeneral-regs-only`), forcing ring-3 x87 (`fld1` -> `#NM`) and SSE (`pxor %xmm0, %xmm0` -> `#UD`) attempts to fault cleanly instead of leaking FPU/SIMD register state across context switches.
  - **Kernel-stack canary verification on every context switch (`ADR-021`)**: `sched_run()` verifies `proc_check_canary(p)` both before `swtch(&g_sched_ctx, p->ctx)` (catching corruption while `BLOCKED`/`READY`, tested by `exp08a_stack_canary`) and immediately after `swtch` returns.
  - **Static scheduler-encapsulation lint (`scripts/check-sched-rules.sh`)**: Fails `make lint` if `swtch()` is called outside `sched.c`, `sched()` is called outside `{sched.c, pcb.c, syscall.c}`, or `g_sched_ctx` is written outside `sched.c`.
  - **Sleep-hold DoS mitigated**: `sys_sleep()` now calls `sched()` to yield the CPU to other `READY` processes instead of idling inside the syscall.
- **Mitigations implemented in Experiment 12 (Banker's Algorithm)**:
  - **Input, bounds, and arithmetic safety (`kernel/resource/banker.c`, `syscall.c`)**: `SYS_RES_*` (`25..28`) reject Ring-0/PID-0 callers with `-EPERM`, unknown flags or vector counts `!= 3` with `-EINVAL`, and bad user pointers with `-EFAULT` via `copy_from_user()`/`copy_to_user()`. All resource additions/subtractions use `ksafe_add_u32()`/`ksafe_sub_u32()`, over-releases fail atomically before mutating state (`-EINVAL`), and conservation invariants (`Available + sum(Allocation) == Total`, `Need == Max - Allocation`) are verified on every mutation.
  - **Query privacy & `TEST_BUILD` isolation**: Production `SYS_RES_QUERY` exposes only global `Total`/`Available` and the caller's own registration/vectors (`struct banker_query`), never other processes' claims or allocations. Full matrix snapshots (`SYS_RES_TEST_OP = 29`) compile only under `TEST_BUILD` and return `-ENOSYS` in production.
  - **Waiter identity, pre-grant safety, and lifecycle cleanup**: Queued requests store kernel-copied vectors (`pending_req`) and `{slot, pid}` identities in `kwaitq`, preventing stale wakeups on slot reuse and double allocations via `BANKER_REQ_GRANTED`. Exit, kill, fault termination, and successful `exec()` reclaim held resources and purge waiters; `fork()` starts children unregistered.
  - **Scope boundary**: Manages only the three abstract Banker resource classes (`R0..R2`); does not automatically prevent deadlocks across unrelated mutexes, semaphores, IPC channels, or `waitpid()`. Small continuous requests can starve larger blocked requests.
- **Remaining gaps & mitigations pending (Experiments 8b+, 13+, Hardening)**:
  - **Information disclosure in `sys_procinfo` (Phase B capabilities)**: Currently any ring-3 process may query any live PID (`0..N`) for its `ppid`, `state`, `cpu_ticks`, `created_tick`, and `name`. Must be gated by per-process capabilities (`caps` field) / ownership checks in Phase B.
  - **Single contiguous region / no paging (Exp 13)**: Segmentation provides one flat 1 MiB region per slot without per-page `R/W/X` protection (`W^X` missing, code and data share the same segment, no read-only `.rodata`, and no unmapped guard page between user data and stack).
  - **Canary cannot catch large stack skips; `#DF` runs on current stack (Exp 13 / Hardening)**: Only paging guard pages and a separate `#DF` TSS task gate stop overflows that skip past `kstack_base` before a tick/switch.
  - **No timer-driven preemption of user processes yet (Exp 9)**: Scheduling in Experiment 8a is cooperative (`sys_yield`, `sys_sleep`, exit/fault/watchdog); CPU-bound processes keep the CPU until they yield, block, exit, or exceed `USER_MAX_TICKS`.
  - **No lazy FPU switching yet (Hardening)** and **single-CPU only (`ADR-022`)**: SMP will require spinlocks alongside interrupt disabling.
  - **No `fork()`/`exec()`/`wait()` yet (Exp 8b)**, **Fault-safe copy recovery (Exp 13)**, **Capability-based syscalls (Exp 10+)**, and **Compiler stack protector / KASLR (Phase B)**.

### Malicious Disk Image
- **Signed boot chain**: Stage-1 verifies stage-2, stage-2 verifies kernel (Phase B)
- **Filesystem parser hardening**: Bounds-checked, fuzzed, no unbounded allocs
- **ELF loader validation**: Strict phdr checks, no PT_INTERP without verification, W^X segments
- **dm-verity / fsverity** (Phase B): Authenticated read-only rootfs

### Malicious Network Peer
- **TLS 1.3 only**: No fallback, cert pinning for relay (Phase D)
- **Protocol parsers in userland**: Network stack in isolated process, capability-gated
- **Constant-time crypto**: Vetted library (mbedTLS/boringssl), no custom implementations
- **Rate limiting + DoS mitigation**: Per-capability quotas, backpressure

### Physical Attacker (Limited)
- **Full-disk encryption** (Phase B): AES-XTS, key sealed to TPM PCRs (boot integrity)
- **Secure boot + measured boot**: PCRs extend through boot chain

### Tampered Bootloader
- **Hardware root of trust**: TPM / Platform Key → KEK → DB (UEFI) or signed stage-1 (BIOS)
- **Rollback protection**: Monotonic counter in TPM/NVRAM for kernel version
- **Reproducible builds** (Phase G): Anyone can verify binary matches source

---

## Deferred (Needs UEFI, x86-64, or ARM64)

The following mitigations require hardware features not present in the 32-bit i386/QEMU target and are deferred to later phases:

- **CET shadow stacks / IBT**: Requires x86-64 with CET support (Phase B+ on x86-64)
- **VT-d / AMD-Vi (IOMMU)**: Requires x86-64 with virtualization extensions
- **TME / SEV-SNP (Memory encryption)**: Requires x86-64 or ARM64 with hardware support
- **TPM 2.0 / PCR sealing**: Requires UEFI firmware with TPM support
- **Pointer Authentication (PAC) / MTE**: Requires ARM64 (Phase H)
- **AVF / VMNet**: Requires Apple Silicon / ARM64 (Phase H)

## Security Principles Applied
- **Least privilege**: Capabilities, not ACLs
- **Fail-safe defaults**: Deny by default, explicit grants
- **Economy of mechanism**: Small TCB, microkernel-like IPC
- **Complete mediation**: Every access checked (syscall layer)
- **Open design**: No security by obscurity; docs public
- **Psychological acceptability**: Usable security (Phase C/G)
