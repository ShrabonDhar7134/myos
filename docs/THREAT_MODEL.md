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

### Malicious User Program & System Call Attack Surface (Experiment 5a+)
- **Attack surface (`int $0x80`)**: Untrusted callers control `EAX` (syscall number), `EBX..EBP` (arguments), pointers (`buf`), and sizes (`len`). Without strict mediation, a malicious caller can trigger out-of-bounds dispatch table reads, **confused deputy** memory disclosure (`sys_write` reading kernel memory/secrets), kernel memory corruption, or integer-overflow bypasses (`addr + len` wraparound).
- **Mitigations implemented in Experiment 5a**:
  - **Syscall number bounds check**: `syscall_dispatch()` rejects `num == 0` (`SYS_INVALID`), `num >= SYS_MAX`, or `NULL` handlers with `-ENOSYS` before indexing `s_syscall_table`.
  - **Strict pointer & length validation (`uaccess_range_ok` / `copy_from_user`)**: Rejects `NULL`, `low >= high`, `addr < UACCESS_LOW`, `addr > UACCESS_HIGH`, and uses `__builtin_add_overflow` (`ksafe_add_uptr`) so `addr + len` wraparound is rejected with `-EFAULT`. No kernel code outside `copy_from_user()` dereferences user pointers.
  - **Bounded stack staging**: `sys_write()` validates `fd` (`1` or `2` only -> `-EBADF`), caps `len <= MAX_WRITE_LEN` (`4096` -> `-EINVAL`), and copies in `256`-byte chunks via `copy_from_user()` to prevent kernel stack overflow.
  - **Interrupt gate `IF=0` on entry**: IDT vector `0x80` uses a 32-bit Interrupt Gate so interrupts stay disabled during trapframe setup.
- **Mitigations pending (Experiments 5b, 6+, 13+)**:
  - **Privilege separation (Exp 5b)**: Move user callers to ring 3 (`CPL=3`), add TSS `ESP0`, and restrict `UACCESS_LOW..HIGH` to user-mode address segments.
  - **Page-level isolation & fault-safe copy (Exp 13)**: Enforce user/supervisor PTE bits, W^X (no writable+executable pages), and fault-table recovery on `copy_from_user`/`copy_to_user`.
  - **Double-fault TSS / guard pages (Hardening)**: Separate stack for `#DF` so kernel stack overflow cannot triple-fault.
  - **Capability-based syscalls & filtering (Exp 10+)**: No ambient authority; per-process capability allowlists.
  - **Stack canaries & KASLR** (Phase B): Prevent/detect ROP and randomize kernel layout.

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
