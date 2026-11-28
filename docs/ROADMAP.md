# MyOS Roadmap

## Phase A: University Lab Experiments (14 experiments)

| Experiment | Tag | Goal |
|------------|-----|------|
| 1-2 | exp01-setup, exp02-smoke | Repository scaffold, build system, CI smoke test |
| 3 | exp03-bootloader | BIOS boot sector loads stage-2 from disk (LBA) |
| 4 | exp04-protected-mode | Enter 32-bit protected mode, GDT, flat memory model |
| 5 | exp05-interrupts | IDT, PIC remapping, timer + keyboard ISRs |
| 6 | exp06-memory | Physical page allocator, kernel heap, paging enable |
| 7 | exp07-process | Task struct, context switch, scheduler, fork/exec skeleton |
| 8 | exp08-sync | Spinlocks, mutexes, condition variables, semaphores |
| 9 | exp09-ipc | Message passing, ports, capability-based rights |
| 10 | exp10-filesystem | RAMdisk + simple FS (inodes, dirs, read/write) |
| 11 | exp11-drivers | Serial, framebuffer, PS/2, PCI enumeration, IDE/AHCI stubs |
| 12 | exp12-syscall | User/kernel boundary, syscall table, copy_from_user |
| 13 | exp13-userland | libc wrapper, init, shell, basic commands (ls, cat, echo) |
| 14 | exp14-integration | End-to-end demo: boot → shell → run user program |

## Phase B: Hardening & Foundations
- Kernel hardening: KASLR, stack canaries, RELRO, W^X, CET shadow stacks
- Hardware Abstraction Layer (HAL) for ARM64 portability
- Signed boot chain: BIOS → stage-1 (verified) → stage-2 (verified) → kernel (verified)
- Encrypted storage: dm-crypt style, per-volume keys sealed to TPM/PCR
- Capability-based security: C-space, capability invocation, revocation

## Phase C: Graphics & UI Compositor
- Framebuffer driver → compositor (wayland-like protocol)
- Window manager, input routing, vsync
- GPU acceleration stub (virtio-GPU / virgl)

## Phase D: Network Stack & E2EE Messenger
- TCP/IP stack (lwIP or custom): ARP, IPv4, TCP, UDP, DHCP
- TLS 1.3 (using vetted library: mbedTLS or boringssl)
- Double Ratchet / Signal Protocol for E2EE messaging
- Relay server (store-and-forward, no plaintext access)

## Phase E: Audio & Push-to-Talk Voice
- Audio driver (Intel HDA / AC'97 / virtio-sound)
- Opus codec, jitter buffer, VAD
- Push-to-talk UI, group calls, encrypted voice frames

## Phase F: Camera Vault & Gallery
- Camera driver (UVC), secure capture path
- Encrypted vault (per-file keys, capability-gated access)
- Gallery app with thumbnails, search, secure delete

## Phase G: Website & Signed Reproducible Releases
- Project website (docs, downloads, verification instructions)
- Reproducible builds (fixed toolchain, hermetic build env)
- Signed releases (cosign/sigstore), SBOM, SLSA provenance

## Phase H: ARM64 Port & AVF Research
- ARM64 HAL implementation, QEMU virt + Apple Silicon (AVF/VMNet)
- Hypervisor-assisted isolation, pointer authentication (PAC), MTE
- Research: confidential computing, remote attestation