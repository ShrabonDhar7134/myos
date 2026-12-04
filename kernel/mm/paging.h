/*
 * MyOS Kernel Paging Structures & Initial Identity-Map Builder (Exp 13 M2.1)
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 4.3 (32-Bit Paging),
 *      Tables 4-4 and 4-6.
 *
 * ============================================================================
 * INVARIANT PMM-MAP-1 (M2 Physical-Address Access Restriction):
 * ============================================================================
 * After paging is enabled (CR0.PG = 1), a paddr_t returned by the PMM is NOT
 * automatically a valid kernel pointer.
 *
 * For M2:
 *   - All kernel paging structures (1 page directory + 5 page tables covering
 *     PDE[0..4]) are allocated and populated before CR0.PG activation.
 *   - Do not dynamically allocate new page tables after activation.
 *   - Do not expose a general physical-to-virtual conversion helper
 *     (phys_to_virt() is intentionally omitted in M2).
 *   - Do not dereference arbitrary PMM-returned physical addresses.
 *   - Physical-frame translation remains private to paging.c via struct
 *     paging_ops (pre-paging identity access on target before CR0.PG = 1, or a
 *     simulated physical-frame lookup table in host unit tests).
 *   - General physical-frame access is deferred to M3's direct map.
 *   - No temporary mappings, recursive mappings, or kmap subsystem exist.
 *   - M2.1 covers paging structures, the builder, PMM validation/reservation,
 *     and host unit tests only; hardware activation (CR3/CR0.PG/CR0.WP) is
 *     deferred to M2.2.
 * ============================================================================
 */

#ifndef MYOS_MM_PAGING_H
#define MYOS_MM_PAGING_H

#include "mm.h"
#ifndef __ASSEMBLER__
#include <stdbool.h>
#include <stdint.h>
#endif

#define PAGING_KERNEL_PD_COUNT      1U
#define PAGING_KERNEL_PT_COUNT      5U
#define PAGING_KERNEL_FRAME_COUNT   (PAGING_KERNEL_PD_COUNT + PAGING_KERNEL_PT_COUNT)

#define PAGING_KERNEL_PHYS_BASE     0x00100000U

#define PAGING_VGA_PHYS_START       0x000B8000U
#define PAGING_VGA_PHYS_END         0x000B9000U

#define PAGING_UACCESS_PHYS_START   0x00200000U
#define PAGING_UACCESS_PHYS_END     0x00301000U

#define PAGING_USER_PHYS_START      0x00400000U
#define PAGING_USER_PHYS_END        0x01300000U

#define PAGING_IDENTITY_LIMIT       0x01400000U

#define PAGING_DIRECT_MAP_PD_START  (KERNEL_VBASE >> PD_SHIFT)
#define PAGING_DIRECT_MAP_MAX_PTS   (PMM_MAX_PHYS_MEM / PD_SPAN)

#ifndef __ASSEMBLER__

struct paging_kernel_layout {
    paddr_t text_start;
    paddr_t text_end;
    paddr_t rodata_start;
    paddr_t rodata_end;
    paddr_t data_start;
    paddr_t kernel_end;
};

/*
 * Physical-frame operations abstraction used by the builder and invariant
 * verifier so shared paging logic never casts arbitrary paddr_t values to
 * pointers and can be tested on a 64-bit host with ASan/UBSan.
 */
struct paging_ops {
    int   (*alloc_frame)(void *ctx, uint8_t role, uint8_t owner_slot, paddr_t *pa_out);
    int   (*free_frame)(void *ctx, paddr_t pa, uint8_t expected_role, uint8_t expected_owner);
    void *(*phys_to_ptr)(void *ctx, paddr_t pa);
    void *ctx;
};

/*
 * Validate linker-provided kernel section boundaries without rounding invalid
 * boundaries. On success, returns 0 and sets *aligned_end_out to
 * ALIGN_UP(layout->kernel_end, PAGE_SIZE). Returns -EINVAL on invalid layout.
 */
int paging_validate_kernel_layout(const struct paging_kernel_layout *layout,
                                  paddr_t *aligned_end_out);

/*
 * Validate and reserve legacy windows [0x00200000, 0x00301000) and
 * [0x00400000, 0x01300000), allocate 1 PD + 5 PTs (FRAME_ROLE_KERNEL_PT,
 * PMM_OWNER_KERNEL) strictly within [ALIGN_UP(layout->kernel_end), 0x00200000),
 * zero them, build the 4 KiB identity map for PDE[0..4] with section-aware
 * permissions (.text and .rodata supervisor RO; .data/.bss/VGA/UACCESS
 * supervisor RW; user slots user RW; null and guard regions absent), and
 * self-map all 6 paging frames as supervisor RW.
 *
 * Returns 0 on success with *pd_pa_out set to the page directory physical
 * address, -ENXIO if any required legacy frame is reserved/unavailable, or
 * -ENOMEM/-EINVAL/-EFAULT on allocation, address-constraint, or argument failure.
 */
int paging_build_kernel_pd(const struct paging_kernel_layout *layout,
                           const struct paging_ops *ops,
                           paddr_t *pd_pa_out);

/*
 * Target-kernel convenience entry point using private pre-paging identity
 * access. Must only be called before CR0.PG is enabled (PMM-MAP-1).
 * Returns -EPERM if CR0.PG is already enabled.
 */
int paging_build_kernel_pd_default(const struct paging_kernel_layout *layout,
                                   paddr_t *pd_pa_out);

/*
 * Pure, host-testable paging invariant verifier. Validates layout, PD/PT
 * physical placement and PMM ownership/roles, PDE[0..4] permissions, absent
 * PDE[5..1023], and all 5120 identity-map PTEs (tolerating hardware-managed
 * Accessed/Dirty bits where applicable while rejecting unexpected permissions,
 * physical frames, cache/PAT/global, or unsupported flags).
 * Returns 0 on success or a negative errno on any violation.
 */
int paging_verify_invariants(paddr_t pd_pa,
                             const struct paging_kernel_layout *layout,
                             const struct paging_ops *ops);

/*
 * Low-level x86 paging activation routine (kernel/arch/x86/paging_enable.S).
 * Loads CR3 = pd_phys, clears CR4.PSE|CR4.PAE, sets CR0.PG|CR0.WP, and
 * performs a far jump to serialize execution. Must be called with IF=0.
 * Returns 0 on success, -1 on precondition failure.
 */
int paging_enable_asm(paddr_t pd_phys);

/*
 * Validate preconditions, activate 32-bit paging on `pd_pa`, and verify
 * post-activation CR0/CR3/CR4 state. Panics/halts safely on any mismatch.
 */
void paging_activate(paddr_t pd_pa, const struct paging_kernel_layout *layout);

/*
 * Verify live hardware control registers, PMM ownership/roles of tracked
 * paging frames, and all PDE/PTE invariants. Panics on any mismatch.
 */
void paging_check_invariants(void);

/*
 * Build the initial kernel page directory, activate paging during boot before
 * interrupts are enabled, and verify all paging invariants.
 */
void paging_init(const struct paging_kernel_layout *layout);

/*
 * Query live hardware paging status (CR0.PG != 0), active kernel PD phys,
 * direct physical map span [0, limit), direct-map PT count, and translate a
 * direct-mapped physical address to its KERNEL_VBASE virtual pointer.
 * paging_phys_to_virt() returns NULL if paging is inactive, pa is below 1 MiB
 * or outside the direct-map limit, or its direct-map PTE is absent.
 */
bool paging_is_enabled(void);
paddr_t paging_kernel_pd_phys(void);
paddr_t paging_direct_map_limit(void);
uint32_t paging_direct_map_pt_count(void);
void *paging_phys_to_virt(paddr_t pa);

/*
 * Populate `ops_out` with production PMM frame alloc/free callbacks and
 * direct-map physical-to-virtual translation via paging_phys_to_virt().
 * Returns 0 on success, -EINVAL if ops_out is NULL, or -EPERM if paging is
 * not active.
 */
int paging_default_ops(struct paging_ops *ops_out);

#ifdef TEST_BUILD
#define PAGING_TEST_USER_FAULT_OFFSET 0x00090000U

void paging_test_reset_state(void);
bool paging_test_va_allowed(uint32_t va);
int paging_test_read_pte(uint32_t va, pte_t *pte_out);
int paging_test_modify_pte(uint32_t va, uint32_t clear_flags, uint32_t set_flags,
                           pte_t *old_pte_out, pte_t *new_pte_out);
int paging_test_restore_pte(uint32_t va, pte_t orig_pte);
#endif

/*
 * Inspect the PDE and 4 KiB PTE for linear address `va` inside `pd_pa` using
 * `ops->phys_to_ptr`. Returns 0 if mapped, -ENOENT if PDE or PTE is not
 * present, or a negative errno on invalid arguments/4 MiB PDE.
 */
int paging_lookup(paddr_t pd_pa, uint32_t va,
                  const struct paging_ops *ops,
                  pde_t *pde_out, pte_t *pte_out);

/*
 * Release the 1 PD + 5 PT frames referenced by `pd_pa` via `ops->free_frame`.
 */
int paging_destroy_kernel_pd(paddr_t pd_pa, const struct paging_ops *ops);

#endif /* __ASSEMBLER__ */

#endif /* MYOS_MM_PAGING_H */
