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

### Malicious User Program
- **Capability-based syscalls**: No ambient authority; every operation requires a capability
- **copy_from_user / copy_to_user**: All user pointers validated, bounded, fault-safe
- **W^X enforcement**: No writable+executable pages; explicit W-to-X transitions required, no dual mapping
- **Stack canaries** (Phase B): Detect/prevent ROP
- **KASLR** (Phase B): Randomize kernel and module base addresses
- **Seccomp-like syscall filtering**: Per-process syscall allowlist via capabilities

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
