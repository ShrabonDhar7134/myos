# Experiment 13 — Kernel Paging Foundation (`exp13-paging`, Milestones M1, M2.1–M2.4)

> **Status:** **M1 (PMM & E820 normalization)**, **M2.1 (paging structures, identity-map builder, host tests)**, **M2.2 (hardware paging activation & kernel boot integration)**, **M2.3 (runtime `#PF` fault-recovery & CR0.WP probes)**, and **M2.4 (kernel read-only page protection, W^X preparation, and production invariant verification)** are implemented. **M3+** (direct physical map, dynamic post-paging frame access, per-process page directories, CR3 switching) remain deferred. MyOS does **not** yet provide NX/XD, full W^X enforcement, or per-process virtual address spaces.

---

## 1. Why Paging Is Enabled Now (M2.2–M2.4)

Through Experiment 12, MyOS ran in 32-bit protected mode with `CR0.PG = 0` and `CR0.WP = 0`, relying on GDT byte-granularity segments (`USER_BASE + slot * 1 MiB`) for Ring-3 bounds (`ADR-013`). Enabling 32-bit non-PAE paging (`CR0.PG = 1`, `CR0.WP = 1`) during early kernel boot establishes hardware page-level translation and supervisor write protection on top of the existing working kernel. M2.4 builds on this foundation to enforce **kernel read-only page protection and W^X preparation** for `.text` and `.rodata` and to verify all paging invariants at boot.

---

## 2. Linker Section Boundaries & Identity-Mapped Address Space

`kernel/linker.ld` exports explicit, non-reserved section boundary symbols (while preserving assembly-facing `__bss_start` and `__bss_end`):
- `kernel_text_start` .. `kernel_text_end` (`.text.boot` + `.text`, 4 KiB aligned at `0x00100000`)
- `kernel_rodata_start` .. `kernel_rodata_end` (`.rodata`, 4 KiB page-aligned)
- `kernel_data_start` .. `kernel_end_sym` (`.data` 4 KiB page-aligned, followed by `.bss` `[__bss_start, __bss_end)`)

M2.4 constructs a 20 MiB (`PDE[0..4]`) 4 KiB identity map (`linear == physical`) with `CR4.PSE = 0` and `CR4.PAE = 0`:

- **`PDE[0]` (`0x00000000–0x003FFFFF`)**: `PDE_P | PDE_W` (supervisor-only).
- **`PDE[1..4]` (`0x00400000–0x013FFFFF`)**: `PDE_P | PDE_W | PDE_U` (user-accessible PDEs; individual PTEs enforce supervisor vs user and presence).
- **`PDE[5..1023]`**: `0` (absent).

| Linear / Physical Range | PTE Flags | Purpose |
|---|---|---|
| `0x00000000–0x000B7FFF` | `0` (Absent) | Null page + unmapped BIOS/low memory |
| `0x000B8000–0x000B8FFF` | `PTE_P \| PTE_W` | VGA text buffer (supervisor RW) |
| `0x000B9000–0x000FFFFF` | `0` (Absent) | Unmapped BIOS/ROM gap |
| `[kernel_text_start, ALIGN_UP(kernel_text_end))` | `PTE_P` | Kernel `.text` (present, supervisor, read-only) |
| `[kernel_rodata_start, ALIGN_UP(kernel_rodata_end))` | `PTE_P` | Kernel `.rodata` (present, supervisor, read-only) |
| `[kernel_data_start, ALIGN_UP(kernel_end_sym))` | `PTE_P \| PTE_W` | Kernel `.data`, `.bss`, `kernel_stack`, `proc_kstacks`, `s_gdt`, `s_idt`, `s_tss` (supervisor RW) |
| 6 PD/PT frames in `[ALIGN_UP(kernel_end_sym), 0x00200000)` | `PTE_P \| PTE_W` | Tracked 1 PD + 5 PTs (supervisor RW) |
| `0x00200000–0x00300FFF` | `PTE_P \| PTE_W` | Legacy `UACCESS_LOW..UACCESS_HIGH` window + canary page (supervisor RW) |
| `0x00301000–0x003FFFFF` | `0` (Absent) | Guard region |
| `0x00400000–0x012FFFFF` | `PTE_P \| PTE_W \| PTE_U` | 15 × 1 MiB segmented Ring-3 process slots (user RW) |
| `0x01300000–0xFFFFFFFF` | `0` (Absent) | Upper unmapped guard region |

GDT segmentation (`USER_CS` / `USER_DS` per-slot base, `G=0`, `limit=0xFFFFF`) remains unchanged in M2.

---

## 3. Page-Directory Builder, Layout Validation & Invariant Checker (`kernel/mm/paging.c`)

- `paging_validate_kernel_layout()` validates `struct paging_kernel_layout`: kernel start at `0x00100000`, 4 KiB alignment of `rodata_start` and `data_start`, strict monotonicity and non-overlap of section ranges, and sufficient room below `0x00200000` for the 6 paging frames. Invalid boundaries are rejected with `-EINVAL` without silent rounding.
- `paging_build_kernel_pd()` validates every frame of `[0x00200000, 0x00301000)` and `[0x00400000, 0x01300000)` before reserving either range (`-ENXIO` leaves PMM untouched), allocates `1` PD and `5` PTs (`FRAME_ROLE_KERNEL_PT`, `PMM_OWNER_KERNEL`) inside `[ALIGN_UP(kernel_end_sym), 0x00200000)`, and populates section-aware RO/RW/U PTEs.
- **Pure & Production Invariant Verification**:
  - `paging_verify_invariants(pd_pa, layout, ops)` is a pure, host-testable verifier that checks layout validity, PD/PT frame placement and PMM ownership/roles (`FRAME_ROLE_KERNEL_PT`, `PMM_OWNER_KERNEL`), `PDE[0..4]` permissions, absent `PDE[5..1023]`, and all 5120 identity-map PTEs (required mappings, absent gaps/guards, identity physical frames, and no unexpected cache/PAT/global/unsupported flags).
  - **Hardware Accessed/Dirty-bit handling**: The checker tolerates legitimate hardware-managed `PDE_A` on `PDE[0..4]`, `PTE_A` on read-only `.text`/`.rodata` PTEs, and `PTE_A | PTE_D` on writable PTEs, while still rejecting `PTE_D` on read-only pages or any unexpected permission, physical-frame, cache (`PWT`/`PCD`), `PAT`, `G`, or reserved-bit differences.
  - `paging_check_invariants()` verifies live `CR0.PG`, `CR0.WP`, `CR3`, `CR4.PSE=0`, `CR4.PAE=0`, and active state, then invokes `paging_verify_invariants()` using `paging_selfmap_phys_to_ptr()`, which translates **only** the 6 tracked PD/PT frames through their identity mappings and rejects all other physical addresses. Any failure panics immediately (fail-closed, no automatic repair).

---

## 4. Hardware Activation Sequence (`paging_enable_asm` & `kmain()`)

`paging_init(&kernel_layout)` runs in `kmain()` (`kernel/core/main.c`) after `gdt_init()`, `idt_init()`, `pic_init()`, `pmm_init()`, `proc_init()`, `ipc_init()`, `sync_init()`, `banker_init()`, and `pit_init()`, and **immediately before** `hal_irq_enable()`.
After `paging_enable_asm()` and `paging_verify_hw_registers()`, `paging_init()` calls `paging_check_invariants()` while interrupts remain disabled (`EFLAGS.IF == 0`).

---

## 5. `TEST_BUILD` `.rodata` Write-Protection Verification (M2.4)

Under `TEST_BUILD && TEST_EXP13_PF`, `exp13_run_rodata_wp_probe()` verifies actual hardware `.rodata` write protection using `static const volatile uint32_t s_rodata_wp_probe` without mutating any `.rodata` PTE:
1. Confirms `&s_rodata_wp_probe` lies within `[kernel_rodata_start, kernel_rodata_end)`.
2. Arms exact-address Ring-0 WP recovery telemetry and calls `wp_probe_write()`.
3. `CR0.WP = 1` triggers `#PF` with `CR2 == &s_rodata_wp_probe`, `EIP == wp_probe_fault_site`, and `error_code == 0x03` (`Present | Write | Supervisor`).
4. Single-shot recovery resumes at `wp_probe_resume_site`, leaving `s_rodata_wp_probe` unmodified (`0x524f5750`).

All test-only symbols and probes are excluded from production `kernel.elf`.

---

## 6. Non-PAE Limitations & Deferred Milestones

- **Non-PAE paging limitation**: 32-bit non-PAE paging does not support the NX/XD bit, so read-only `.text`/`.rodata` protection does **not** prevent instruction execution from writable pages. M2.4 provides **kernel read-only page protection and W^X preparation**, not full W^X enforcement.
- **`PMM-MAP-1`**: After `CR0.PG = 1`, arbitrary `paddr_t` values are not valid kernel pointers; no general `phys_to_virt()` or `kmap()` exists in M2.
- **Deferred to M3+**: Direct physical map (`KERNEL_VBASE`), dynamic page-table allocation, per-process page directories, `CR3` switching, demand paging, copy-on-write, and PAE/NX.
