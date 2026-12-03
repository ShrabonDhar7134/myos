# MyOS Roadmap

## Phase A: University Lab Experiments (14 experiments)

| Experiment | Tag | Goal |
|------------|-----|------|
| 1 | exp01-intro | Repository scaffold, build system, CI smoke test (Not for Evaluation) |
| 2 | exp02-vm | VM setup and toolchain verification (Not for Evaluation) |
| 3 | exp03-bootloader | BIOS boot sector loads stage-2 from disk (LBA) |
| 4 | exp04-protected-mode | Enter 32-bit protected mode, GDT, flat memory model |
| 5 | exp05-syscall | System call interface, user/kernel boundary |
| 6 | exp06-pcb | Process control block, task structure |
| 7 | exp07-state-machine | Process state machine, context switching |
| 8 | exp08-process-creation | Process creation, fork/exec |
| 9 | exp09-scheduler | Scheduler implementation |
| 10 | exp10-ipc | Inter-process communication |
| 11 | exp11-sync | Synchronization primitives |
| 12 | exp12-resource-alloc | Resource allocation |
| 13 | exp13-paging | Paging and virtual memory |
| 14 | exp14-filesystem | File system implementation |

**Note**: exp01-setup is a historic alias for the scaffold and must not be deleted. Experiments 1 and 2 are "Not for Evaluation" per the lab sheet.

**Current progress**: Phase A Experiments 1–12 (`exp08a-scheduler-core`, `exp08b-process-lifecycle`, `exp09-preemptive-scheduler`, `exp10-ipc`, `exp11-sync`, and `exp12-resource-alloc` Banker's Algorithm) are implemented and verified. Experiments 13–14 remain planned.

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
