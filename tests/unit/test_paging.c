/*
 * Host unit tests for kernel/mm/paging.c and kernel/include/mm.h (Exp 13 M2.1):
 *   - 4 KiB paging constants, alignment, and PDE/PTE index/entry helpers
 *   - Exact PDE[0..4] flags and 4 KiB identity-map layout & permissions
 *   - Null-page, VGA, kernel image, legacy windows, user slots, guard regions
 *   - PD/PT self-mapping completeness and PMM role/owner metadata
 *   - E820 hole, insufficient RAM, already-reserved, and already-allocated rejection
 *   - Allocation/pointer/validation failure rollback and zero frame leaks
 */

#include <assert.h>
#include <myos/bootinfo.h>
#include <myos/errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/hal.h"
#include "mm.h"
#include "mm/paging.h"
#include "mm/pmm.h"
#include "stubs/kernel_stubs.h"
#include <myos/usermode.h>

#define SIM_MAX_FRAMES 256U

struct sim_frame {
    paddr_t pa;
    struct page_table frame;
    bool in_use;
};

struct sim_mem {
    struct sim_frame slots[SIM_MAX_FRAMES];
    uint32_t alloc_calls;
    uint32_t free_calls;
    uint32_t ptr_calls;
    uint32_t fail_alloc_at;
    uint32_t fail_ptr_at;
    bool inject_bad_pa;
    uint32_t bad_pa_at_call;
    paddr_t bad_pa;
    bool bad_pa_lookup_called;
    bool inject_dup_pa;
    uint32_t dup_at_call;
    paddr_t last_alloc_pa;
};

static struct sim_mem g_sim;

static void sim_mem_init(struct sim_mem *sim)
{
    memset(sim, 0, sizeof(*sim));
}

static struct sim_frame *sim_find_slot(struct sim_mem *sim, paddr_t pa)
{
    for (size_t i = 0U; i < SIM_MAX_FRAMES; i++) {
        if (sim->slots[i].in_use && (sim->slots[i].pa == pa)) {
            return &sim->slots[i];
        }
    }
    return NULL;
}

static int sim_alloc_frame(void *ctx, uint8_t role, uint8_t owner_slot, paddr_t *pa_out)
{
    struct sim_mem *const sim = (struct sim_mem *)ctx;
    sim->alloc_calls++;

    if ((sim->fail_alloc_at != 0U) && (sim->alloc_calls == sim->fail_alloc_at)) {
        *pa_out = 0U;
        return -ENOMEM;
    }

    if (sim->inject_dup_pa && (sim->alloc_calls == sim->dup_at_call)) {
        *pa_out = sim->last_alloc_pa;
        return 0;
    }

    if (sim->inject_bad_pa &&
        ((sim->bad_pa_at_call == 0U) || (sim->alloc_calls == sim->bad_pa_at_call))) {
        sim->inject_bad_pa = false;
        *pa_out = sim->bad_pa;
        return 0;
    }

    paddr_t pa = 0U;
    const int rc = pmm_alloc_frame(role, owner_slot, &pa);
    if (rc != 0) {
        *pa_out = 0U;
        return rc;
    }

    struct sim_frame *free_slot = NULL;
    for (size_t i = 0U; i < SIM_MAX_FRAMES; i++) {
        assert(!(sim->slots[i].in_use && (sim->slots[i].pa == pa)));
        if (!sim->slots[i].in_use && (free_slot == NULL)) {
            free_slot = &sim->slots[i];
        }
    }
    assert(free_slot != NULL);

    free_slot->pa = pa;
    free_slot->in_use = true;
    /* Poison before returning so we verify paging_build_kernel_pd() zeroes every frame. */
    memset(&free_slot->frame, 0xAA, sizeof(free_slot->frame));
    sim->last_alloc_pa = pa;
    *pa_out = pa;
    return 0;
}

static int sim_free_frame(void *ctx, paddr_t pa, uint8_t expected_role, uint8_t expected_owner)
{
    struct sim_mem *const sim = (struct sim_mem *)ctx;
    sim->free_calls++;

    struct sim_frame *const slot = sim_find_slot(sim, pa);
    if (slot == NULL) {
        /* Rejecting an out-of-range mock address triggers free without a sim slot. */
        return 0;
    }
    slot->in_use = false;
    slot->pa = 0U;
    memset(&slot->frame, 0xDD, sizeof(slot->frame));
    return pmm_free_frame(pa, expected_role, expected_owner);
}

static void *sim_phys_to_ptr(void *ctx, paddr_t pa)
{
    struct sim_mem *const sim = (struct sim_mem *)ctx;
    sim->ptr_calls++;

    if ((sim->fail_ptr_at != 0U) && (sim->ptr_calls == sim->fail_ptr_at)) {
        return NULL;
    }
    if (pa == sim->bad_pa) {
        sim->bad_pa_lookup_called = true;
    }
    struct sim_frame *const slot = sim_find_slot(sim, pa);
    return (slot != NULL) ? (void *)&slot->frame : NULL;
}

static struct paging_ops make_sim_ops(struct sim_mem *sim)
{
    return (struct paging_ops){
        .alloc_frame = sim_alloc_frame,
        .free_frame  = sim_free_frame,
        .phys_to_ptr = sim_phys_to_ptr,
        .ctx         = sim
    };
}

static uint32_t sim_active_frame_count(const struct sim_mem *sim)
{
    uint32_t count = 0U;
    for (size_t i = 0U; i < SIM_MAX_FRAMES; i++) {
        if (sim->slots[i].in_use) {
            count++;
        }
    }
    return count;
}

static void bootinfo_init(struct myos_bootinfo *bi)
{
    memset(bi, 0, sizeof(*bi));
    bi->magic = MYOS_BOOTINFO_MAGIC;
    bi->boot_drive = 0x80U;
}

static void bootinfo_add(struct myos_bootinfo *bi, uint64_t base, uint64_t len,
                         uint32_t type, uint32_t acpi_ext, uint8_t size)
{
    const uint32_t idx = bi->e820_count;
    assert(idx < MYOS_E820_MAX_ENTRIES);
    bi->entries[idx].base = base;
    bi->entries[idx].length = len;
    bi->entries[idx].type = type;
    bi->entries[idx].acpi_ext = acpi_ext;
    bi->e820_entry_sizes[idx] = size;
    bi->e820_count = idx + 1U;
}

static void init_standard_pmm(paddr_t kernel_end)
{
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00000000ULL, 0x0009FC00ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    bootinfo_add(&bi, 0x0009FC00ULL, 0x00000400ULL, MYOS_E820_TYPE_RESV, 1U, 24U);
    bootinfo_add(&bi, 0x000F0000ULL, 0x00010000ULL, MYOS_E820_TYPE_RESV, 1U, 24U);
    /* 127 MiB usable above 1 MiB (covers 0x00100000 .. 0x08000000) */
    bootinfo_add(&bi, 0x00100000ULL, 0x07F00000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, kernel_end);
}

static void test_constants_alignment_and_helpers(void)
{
    assert(PAGE_SIZE == 4096U);
    assert(PAGE_SHIFT == 12U);
    assert(PD_ENTRIES == 1024U);
    assert(PT_ENTRIES == 1024U);
    assert(PD_SPAN == 0x00400000U);
    assert(sizeof(struct page_directory) == 4096U);
    assert(sizeof(struct page_table) == 4096U);

    assert(CR0_WP == (1U << 16U));
    assert(CR0_PG == (1U << 31U));
    assert(CR4_PSE == (1U << 4U));
    assert(CR4_PAE == (1U << 5U));

    assert(PTE_P == 0x001U);
    assert(PTE_W == 0x002U);
    assert(PTE_U == 0x004U);
    assert(PTE_A == 0x020U);
    assert(PTE_D == 0x040U);
    assert(PTE_PS == 0x080U);
    assert(PTE_G == 0x100U);

    assert(page_align_down(0x001916C8U) == 0x00191000U);
    assert(page_align_down(0x00192000U) == 0x00192000U);

    uint32_t aligned = 0U;
    assert(!page_align_up_checked(0x00191000U, &aligned) && (aligned == 0x00191000U));
    assert(!page_align_up_checked(0x00191001U, &aligned) && (aligned == 0x00192000U));
    assert(!page_align_up_checked(0x00191FFFU, &aligned) && (aligned == 0x00192000U));
    assert(page_align_up_checked(0xFFFFF001U, &aligned));
    assert(page_align_up_checked(0x00100000U, NULL));

    const uint32_t va = 0x01234567U;
    assert(va_pd_index(va) == 4U);
    assert(va_pt_index(va) == 0x234U);
    assert(va_page_offset(va) == 0x567U);
    assert(!va_is_aligned(va));
    assert(va_is_aligned(0x01234000U));
    assert(pd_pt_to_va(4U, 0x234U) == 0x01234000U);

    const pde_t pde = pde_make(0x00193000U, PDE_P | PDE_W | PDE_U);
    assert(pde_frame_addr(pde) == 0x00193000U);
    assert(pde_flags(pde) == (PDE_P | PDE_W | PDE_U));

    const pte_t pte = pte_make(0x00405000U, PTE_P | PTE_W | PTE_U | PTE_G);
    assert(pte_frame_addr(pte) == 0x00405000U);
    assert(pte_flags(pte) == (PTE_P | PTE_W | PTE_U | PTE_G));
}

static struct paging_kernel_layout make_test_layout(paddr_t kernel_end)
{
    if (kernel_end >= 0x00150000U) {
        return (struct paging_kernel_layout){
            .text_start   = PAGING_KERNEL_PHYS_BASE,
            .text_end     = 0x00108123U,
            .rodata_start = 0x00109000U,
            .rodata_end   = 0x00120400U,
            .data_start   = 0x00121000U,
            .kernel_end   = kernel_end
        };
    }
    return (struct paging_kernel_layout){
        .text_start   = PAGING_KERNEL_PHYS_BASE,
        .text_end     = 0x00100800U,
        .rodata_start = 0x00101000U,
        .rodata_end   = 0x00101400U,
        .data_start   = 0x00102000U,
        .kernel_end   = kernel_end
    };
}

static void test_invalid_arguments(void)
{
    const struct paging_kernel_layout layout = make_test_layout(0x001916C8U);
    init_standard_pmm(0x001916C8U);
    static struct sim_mem sim;
    sim_mem_init(&sim);
    const struct paging_ops ops = make_sim_ops(&sim);
    paddr_t pd_pa = 0xDEADBEEFU;

    assert(paging_build_kernel_pd(NULL, &ops, &pd_pa) == -EINVAL);
    assert(paging_build_kernel_pd(&layout, NULL, &pd_pa) == -EINVAL);
    assert(paging_build_kernel_pd(&layout, &ops, NULL) == -EINVAL);

    struct paging_ops bad_ops = ops;
    bad_ops.alloc_frame = NULL;
    assert(paging_build_kernel_pd(&layout, &bad_ops, &pd_pa) == -EINVAL);
    bad_ops = ops;
    bad_ops.free_frame = NULL;
    assert(paging_build_kernel_pd(&layout, &bad_ops, &pd_pa) == -EINVAL);
    bad_ops = ops;
    bad_ops.phys_to_ptr = NULL;
    assert(paging_build_kernel_pd(&layout, &bad_ops, &pd_pa) == -EINVAL);

    /* Invalid layouts: bad text_start, unaligned rodata/data, monotonic/overlap, > 2 MiB */
    struct paging_kernel_layout bad_layout = layout;
    bad_layout.text_start = 0x00101000U;
    assert(paging_build_kernel_pd(&bad_layout, &ops, &pd_pa) == -EINVAL);
    assert(pd_pa == 0U);

    bad_layout = layout;
    bad_layout.rodata_start = 0x00109004U; /* unaligned, must NOT be rounded */
    assert(paging_build_kernel_pd(&bad_layout, &ops, &pd_pa) == -EINVAL);

    bad_layout = layout;
    bad_layout.data_start = 0x00121004U; /* unaligned, must NOT be rounded */
    assert(paging_build_kernel_pd(&bad_layout, &ops, &pd_pa) == -EINVAL);

    bad_layout = layout;
    bad_layout.rodata_start = 0x00108000U; /* overlaps .text last page */
    assert(paging_build_kernel_pd(&bad_layout, &ops, &pd_pa) == -EINVAL);

    bad_layout = layout;
    bad_layout.kernel_end = 0x001FA001U; /* leaves < 6 frames below 2 MiB */
    assert(paging_build_kernel_pd(&bad_layout, &ops, &pd_pa) == -EINVAL);

    bad_layout = layout;
    bad_layout.kernel_end = 0x00200001U;
    assert(paging_build_kernel_pd(&bad_layout, &ops, &pd_pa) == -EINVAL);

    bad_layout = layout;
    bad_layout.kernel_end = 0xFFFFFFFFU;
    assert(paging_build_kernel_pd(&bad_layout, &ops, &pd_pa) == -EINVAL);

    /* No legacy frames should have been reserved on argument errors */
    assert(pmm_frame_state(PAGING_UACCESS_PHYS_START) == PMM_STATE_FREE);
    assert(pmm_frame_state(PAGING_USER_PHYS_START) == PMM_STATE_FREE);
    pmm_check_invariants();
}

static void verify_exact_mapping_layout(const struct sim_mem *sim,
                                        const struct paging_ops *ops,
                                        paddr_t pd_pa,
                                        const struct paging_kernel_layout *layout,
                                        paddr_t kernel_aligned_end)
{
    const struct page_directory *const pd =
        (const struct page_directory *)ops->phys_to_ptr(ops->ctx, pd_pa);
    assert(pd != NULL);

    /* PDE[0] supervisor-only RW, PDE[1..4] P|W|U, PDE[5..767] absent */
    assert((pd->entries[0] & (PDE_P | PDE_W | PDE_U | PDE_PS)) == (PDE_P | PDE_W));
    for (uint32_t i = 1U; i < PAGING_KERNEL_PT_COUNT; i++) {
        assert((pd->entries[i] & (PDE_P | PDE_W | PDE_U | PDE_PS)) == (PDE_P | PDE_W | PDE_U));
    }
    for (uint32_t i = PAGING_KERNEL_PT_COUNT; i < PAGING_DIRECT_MAP_PD_START; i++) {
        assert(pd->entries[i] == 0U);
    }

    struct pmm_stats stats = {0};
    pmm_get_stats(&stats);
    uint64_t limit64 = ((uint64_t)stats.total_frames << PAGE_SHIFT) + (uint64_t)(PD_SPAN - 1U);
    limit64 &= ~((uint64_t)(PD_SPAN - 1U));
    if (limit64 > (uint64_t)PMM_MAX_PHYS_MEM) {
        limit64 = (uint64_t)PMM_MAX_PHYS_MEM;
    }
    const uint32_t direct_pts = (uint32_t)(limit64 >> PD_SHIFT);
    for (uint32_t i = 0U; i < direct_pts; i++) {
        const pde_t dpde = pd->entries[PAGING_DIRECT_MAP_PD_START + i];
        assert((dpde & (PDE_P | PDE_W | PDE_U | PDE_PS)) == (PDE_P | PDE_W));
    }
    for (uint32_t i = PAGING_DIRECT_MAP_PD_START + direct_pts; i < PD_ENTRIES; i++) {
        assert(pd->entries[i] == 0U);
    }

    /* Low 6 PD/PT frames must reside strictly in [kernel_aligned_end, 0x00200000) */
    assert((pd_pa >= kernel_aligned_end) && (pd_pa < PAGING_UACCESS_PHYS_START));
    for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
        const paddr_t pt_pa = pde_frame_addr(pd->entries[i]);
        assert((pt_pa >= kernel_aligned_end) && (pt_pa < PAGING_UACCESS_PHYS_START));
    }
    /* All tracked frames must reside within [PAGING_KERNEL_PHYS_BASE, limit64) */
    for (size_t i = 0U; i < SIM_MAX_FRAMES; i++) {
        if (sim->slots[i].in_use) {
            assert((sim->slots[i].pa >= PAGING_KERNEL_PHYS_BASE) &&
                   ((uint64_t)sim->slots[i].pa < limit64));
        }
    }

    paddr_t text_aligned_end = 0U;
    paddr_t rodata_aligned_end = 0U;
    assert(!page_align_up_checked(layout->text_end, &text_aligned_end));
    assert(!page_align_up_checked(layout->rodata_end, &rodata_aligned_end));

    /* Walk every 4 KiB page across [0, 0x01400000) */
    for (uint32_t pa = 0U; pa < PAGING_IDENTITY_LIMIT; pa += PAGE_SIZE) {
        pde_t pde = 0U;
        pte_t pte = 0U;
        const int rc = paging_lookup(pd_pa, pa, ops, &pde, &pte);

        const bool is_vga = (pa >= PAGING_VGA_PHYS_START) && (pa < PAGING_VGA_PHYS_END);
        const bool is_text = (pa >= layout->text_start) && (pa < text_aligned_end);
        const bool is_rodata = (pa >= layout->rodata_start) && (pa < rodata_aligned_end);
        const bool is_data = (pa >= layout->data_start) && (pa < kernel_aligned_end);
        const bool is_uacc = (pa >= PAGING_UACCESS_PHYS_START) && (pa < PAGING_UACCESS_PHYS_END);
        const bool is_user = (pa >= PAGING_USER_PHYS_START) && (pa < PAGING_USER_PHYS_END);
        bool is_ptpd = (pa == pd_pa);
        for (uint32_t k = 0U; k < PAGING_KERNEL_PT_COUNT; k++) {
            if (pa == pde_frame_addr(pd->entries[k])) {
                is_ptpd = true;
            }
        }

        if (is_user) {
            assert(rc == 0);
            assert(pte_frame_addr(pte) == pa);
            assert(pte_flags(pte) == (PTE_P | PTE_W | PTE_U));
        } else if (is_text || is_rodata) {
            assert(rc == 0);
            assert(pte_frame_addr(pte) == pa);
            assert(pte_flags(pte) == PTE_P);
        } else if (is_vga || is_data || is_uacc || is_ptpd) {
            assert(rc == 0);
            assert(pte_frame_addr(pte) == pa);
            assert(pte_flags(pte) == (PTE_P | PTE_W));
        } else {
            assert(rc == -ENOENT);
            assert(pte == 0U);
        }
    }

    /* Spot-check null page, low BIOS gap, upper guard, and >= 0x01400000 */
    pde_t pde = 0U;
    pte_t pte = 0U;
    assert(paging_lookup(pd_pa, 0x00000000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x00000500U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x000B7000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x000B9000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x000FF000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x00301000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x003FF000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x01300000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0x01400000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0xC0000000U, ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, 0xFFFFF000U, ops, &pde, &pte) == -ENOENT);
}

static void test_full_build_layout_and_self_mapping(void)
{
    /* Unaligned kernel_end 0x001916C8 -> aligns up to 0x00192000 */
    const paddr_t raw_kend = 0x001916C8U;
    const paddr_t aligned_kend = 0x00192000U;
    const struct paging_kernel_layout layout = make_test_layout(raw_kend);
    init_standard_pmm(raw_kend);

    struct pmm_stats before;
    pmm_get_stats(&before);

    static struct sim_mem sim;
    sim_mem_init(&sim);
    const struct paging_ops ops = make_sim_ops(&sim);
    paddr_t pd_pa = 0U;

    const uint32_t expected_total_frames = PAGING_KERNEL_FRAME_COUNT + 32U; /* 6 + 32 for 128 MiB */
    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == 0);
    assert(pd_pa != 0U);
    assert(paddr_is_aligned(pd_pa));
    assert(sim.alloc_calls == expected_total_frames);
    assert(sim.free_calls == 0U);
    assert(sim_active_frame_count(&sim) == expected_total_frames);

    /* Verify PMM reservations and metadata on all 38 paging frames */
    struct pmm_stats after;
    pmm_get_stats(&after);
    const uint32_t expected_newly_reserved =
        ((PAGING_UACCESS_PHYS_END - PAGING_UACCESS_PHYS_START) / PAGE_SIZE) +
        ((PAGING_USER_PHYS_END - PAGING_USER_PHYS_START) / PAGE_SIZE);
    assert(after.allocated_frames == (before.allocated_frames + expected_total_frames));
    assert(after.reserved_frames == (before.reserved_frames + expected_newly_reserved));
    assert(after.free_frames ==
           (before.free_frames - expected_newly_reserved - expected_total_frames));
    pmm_check_invariants();

    /* Legacy ranges must now be RESERVED */
    assert(pmm_is_frame_reserved(PAGING_UACCESS_PHYS_START));
    assert(pmm_is_frame_reserved(PAGING_UACCESS_PHYS_END - PAGE_SIZE));
    assert(pmm_is_frame_reserved(PAGING_USER_PHYS_START));
    assert(pmm_is_frame_reserved(PAGING_USER_PHYS_END - PAGE_SIZE));
    assert(!pmm_is_frame_reserved(PAGING_UACCESS_PHYS_END));
    assert(!pmm_is_frame_reserved(PAGING_USER_PHYS_END));

    /* Every PD/PT frame must have FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL, and be mapped in direct map */
    for (size_t i = 0U; i < SIM_MAX_FRAMES; i++) {
        if (sim.slots[i].in_use) {
            const paddr_t pa = sim.slots[i].pa;
            assert(pmm_frame_has_role(pa, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL));
            assert(!pmm_frame_can_map_user(pa, 1U));
            pde_t pde = 0U;
            pte_t pte = 0U;
            assert(paging_lookup(pd_pa, KERNEL_VBASE + pa, &ops, &pde, &pte) == 0);
            assert(pte_frame_addr(pte) == pa);
            assert(pte_flags(pte) == (PTE_P | PTE_W));
        }
    }

    verify_exact_mapping_layout(&sim, &ops, pd_pa, &layout, aligned_kend);
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);

    /* Clean destroy releases all 6 frames back to FREE */
    assert(paging_destroy_kernel_pd(pd_pa, &ops) == 0);
    assert(sim_active_frame_count(&sim) == 0U);
    pmm_get_stats(&after);
    assert(after.allocated_frames == before.allocated_frames);
    pmm_check_invariants();
}

static void test_e820_hole_and_insufficient_ram_rejection(void)
{
    /* Case 1: Hole inside [0x00200000, 0x00301000) -> -ENXIO */
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00180000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    /* Missing/hole [0x00280000, 0x00281000) */
    bootinfo_add(&bi, 0x00281000ULL, 0x01100000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00120000U);

    static struct sim_mem sim;
    sim_mem_init(&sim);
    const struct paging_ops ops = make_sim_ops(&sim);
    const struct paging_kernel_layout l12 = make_test_layout(0x00120000U);
    paddr_t pd_pa = 0U;
    assert(paging_build_kernel_pd(&l12, &ops, &pd_pa) == -ENXIO);
    assert(sim.alloc_calls == 0U);
    assert(pmm_frame_state(0x00200000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00400000U) == PMM_STATE_FREE);
    pmm_check_invariants();

    /* Case 2: Hole inside [0x00400000, 0x01300000) -> -ENXIO, uaccess NOT reserved */
    test_stubs_reset();
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00700000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    bootinfo_add(&bi, 0x00800000ULL, 0x00010000ULL, MYOS_E820_TYPE_RESV, 1U, 24U);
    bootinfo_add(&bi, 0x00810000ULL, 0x01000000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00120000U);

    sim_mem_init(&sim);
    assert(paging_build_kernel_pd(&l12, &ops, &pd_pa) == -ENXIO);
    assert(sim.alloc_calls == 0U);
    assert(pmm_frame_state(0x00200000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00300000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00400000U) == PMM_STATE_FREE);
    pmm_check_invariants();

    /* Case 3: Insufficient RAM (ends at 16 MiB < 0x01300000) -> -ENXIO without panic */
    test_stubs_reset();
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00F00000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00120000U);

    sim_mem_init(&sim);
    assert(paging_build_kernel_pd(&l12, &ops, &pd_pa) == -ENXIO);
    assert(sim.alloc_calls == 0U);
    assert(pmm_frame_state(0x00200000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00400000U) == PMM_STATE_FREE);
    pmm_check_invariants();
}

static void test_reserved_and_allocated_legacy_frame_rejection(void)
{
    static struct sim_mem sim;
    const struct paging_ops ops = make_sim_ops(&sim);
    const struct paging_kernel_layout l15 = make_test_layout(0x00150000U);
    paddr_t pd_pa = 0U;

    /* Case 1: Canary page 0x00300000 already reserved -> -ENXIO */
    init_standard_pmm(0x00150000U);
    pmm_reserve_range(0x00300000U, 0x00301000U);
    sim_mem_init(&sim);
    assert(paging_build_kernel_pd(&l15, &ops, &pd_pa) == -ENXIO);
    assert(pmm_frame_state(0x00200000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00400000U) == PMM_STATE_FREE);
    pmm_check_invariants();

    /* Case 2: Last user-slot page 0x012FF000 already reserved -> -ENXIO, range 1 untouched */
    init_standard_pmm(0x00150000U);
    pmm_reserve_range(0x012FF000U, 0x01300000U);
    sim_mem_init(&sim);
    assert(paging_build_kernel_pd(&l15, &ops, &pd_pa) == -ENXIO);
    assert(pmm_frame_state(0x00200000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00300000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00400000U) == PMM_STATE_FREE);
    pmm_check_invariants();

    /* Case 3: A frame inside [0x00200000, 0x00301000) is ALLOCATED -> -ENXIO (no panic) */
    init_standard_pmm(0x00200000U); /* 0x00100000..0x001FFFFF reserved by kernel */
    paddr_t taken = 0U;
    assert(pmm_alloc_frame(FRAME_ROLE_PMM_META, PMM_OWNER_KERNEL, &taken) == 0);
    assert(taken == 0x00200000U);
    sim_mem_init(&sim);
    assert(paging_build_kernel_pd(&l15, &ops, &pd_pa) == -ENXIO);
    assert(pmm_frame_state(0x00201000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00400000U) == PMM_STATE_FREE);
    assert(pmm_free_frame(taken, FRAME_ROLE_PMM_META, PMM_OWNER_KERNEL) == 0);
    pmm_check_invariants();
}

static void test_allocation_failure_rollback_all_points(void)
{
    for (uint32_t fail_at = 1U; fail_at <= PAGING_KERNEL_FRAME_COUNT; fail_at++) {
        init_standard_pmm(0x001916C8U);
        static struct sim_mem sim;
        sim_mem_init(&sim);
        sim.fail_alloc_at = fail_at;
        const struct paging_ops ops = make_sim_ops(&sim);
        paddr_t pd_pa = 0xCAFEBABEU;

        const struct paging_kernel_layout l_191 = make_test_layout(0x001916C8U);
    assert(paging_build_kernel_pd(&l_191, &ops, &pd_pa) == -ENOMEM);
        assert(pd_pa == 0U);
        assert(sim.alloc_calls == fail_at);
        assert(sim.free_calls == (fail_at - 1U));
        assert(sim_active_frame_count(&sim) == 0U);

        struct pmm_stats st;
        pmm_get_stats(&st);
        assert(st.allocated_frames == 0U);
        pmm_check_invariants();
    }
}

static void test_phys_to_ptr_and_bad_alloc_rollback(void)
{
    /* Fail phys_to_ptr at each of the 6 frames */
    for (uint32_t fail_at = 1U; fail_at <= PAGING_KERNEL_FRAME_COUNT; fail_at++) {
        init_standard_pmm(0x001916C8U);
        static struct sim_mem sim;
        sim_mem_init(&sim);
        sim.fail_ptr_at = fail_at;
        const struct paging_ops ops = make_sim_ops(&sim);
        paddr_t pd_pa = 0U;

        const struct paging_kernel_layout l_191 = make_test_layout(0x001916C8U);
    assert(paging_build_kernel_pd(&l_191, &ops, &pd_pa) == -EFAULT);
        assert(pd_pa == 0U);
        assert(sim.free_calls == fail_at);
        assert(sim_active_frame_count(&sim) == 0U);

        struct pmm_stats st;
        pmm_get_stats(&st);
        assert(st.allocated_frames == 0U);
        pmm_check_invariants();
    }

    /* Bad physical address returned by alloc_frame (below kernel_aligned_end, guard regions, >= 2 MiB) */
    const paddr_t bad_addrs[] = {
        0x00000000U,
        0x000B8000U,
        0x00100000U,
        0x00150000U,
        0x00191000U,
        0x00192001U,
        0x00200000U,
        0x00301000U,
        0x003FF000U,
        0x00400000U,
        0x01300000U,
        0x013FF000U,
        0x01400000U,
        0x10000000U
    };
    for (size_t i = 0U; i < (sizeof(bad_addrs) / sizeof(bad_addrs[0])); i++) {
        init_standard_pmm(0x001916C8U);
        static struct sim_mem sim;
        sim_mem_init(&sim);
        sim.inject_bad_pa = true;
        sim.bad_pa_at_call = 1U;
        sim.bad_pa = bad_addrs[i];
        const struct paging_ops ops = make_sim_ops(&sim);
        paddr_t pd_pa = 0U;

        const struct paging_kernel_layout l_191 = make_test_layout(0x001916C8U);
    assert(paging_build_kernel_pd(&l_191, &ops, &pd_pa) == -EINVAL);
        assert(pd_pa == 0U);
        assert(!sim.bad_pa_lookup_called);
        assert(sim_active_frame_count(&sim) == 0U);
        struct pmm_stats st;
        pmm_get_stats(&st);
        assert(st.allocated_frames == 0U);
        pmm_check_invariants();
    }

    /* Inject guard-region addresses mid-sequence (call 3 after 2 valid below-2 MiB allocations) */
    const paddr_t guard_addrs[] = {0x00301000U, 0x00380000U, 0x003FF000U, 0x01300000U, 0x013FF000U, 0x02000000U};
    for (size_t i = 0U; i < (sizeof(guard_addrs) / sizeof(guard_addrs[0])); i++) {
        init_standard_pmm(0x001916C8U);
        static struct sim_mem sim;
        sim_mem_init(&sim);
        sim.inject_bad_pa = true;
        sim.bad_pa_at_call = 3U;
        sim.bad_pa = guard_addrs[i];
        const struct paging_ops ops = make_sim_ops(&sim);
        paddr_t pd_pa = 0xCAFEBABEU;

        const struct paging_kernel_layout l_191 = make_test_layout(0x001916C8U);
    assert(paging_build_kernel_pd(&l_191, &ops, &pd_pa) == -EINVAL);
        assert(pd_pa == 0U);
        assert(!sim.bad_pa_lookup_called);
        assert(sim.alloc_calls == 3U);
        /* 1 free for rejected mock address + 2 rollback frees for valid frames */
        assert(sim.free_calls == 3U);
        assert(sim_active_frame_count(&sim) == 0U);

        struct pmm_stats st;
        pmm_get_stats(&st);
        assert(st.allocated_frames == 0U);
        assert(pmm_frame_state(0x00192000U) == PMM_STATE_FREE);
        assert(pmm_test_read_meta(0x00192000U) == 0x00U);
        assert(pmm_frame_state(0x00193000U) == PMM_STATE_FREE);
        assert(pmm_test_read_meta(0x00193000U) == 0x00U);
        pmm_check_invariants();
    }

    /* Duplicate frame address returned on second allocation -> rollback without double-free */
    init_standard_pmm(0x001916C8U);
    static struct sim_mem sim;
    sim_mem_init(&sim);
    sim.inject_dup_pa = true;
    sim.dup_at_call = 2U;
    const struct paging_ops ops = make_sim_ops(&sim);
    paddr_t pd_pa = 0U;

    const struct paging_kernel_layout l_191 = make_test_layout(0x001916C8U);
    assert(paging_build_kernel_pd(&l_191, &ops, &pd_pa) == -EINVAL);
    assert(pd_pa == 0U);
    assert(sim.free_calls == 1U);
    assert(sim_active_frame_count(&sim) == 0U);

    struct pmm_stats st;
    pmm_get_stats(&st);
    assert(st.allocated_frames == 0U);
    pmm_check_invariants();
}

static void test_real_pmm_oom_after_legacy_reservation(void)
{
    /*
     * Provide usable RAM covering:
     *   [0x00100000, 0x00105000) -> 5 frames (kernel takes 1 -> 4 free)
     *   [0x00200000, 0x00301000) -> 257 frames (legacy uaccess + canary)
     *   [0x00400000, 0x01300000) -> 3840 frames (legacy user slots)
     * Total free after legacy reservations = 4 frames < 6 needed -> real PMM -ENOMEM
     * on the 5th allocation, rolling back the first 4 frames cleanly!
     */
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00007000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    bootinfo_add(&bi, 0x00200000ULL, 0x00101000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    bootinfo_add(&bi, 0x00400000ULL, 0x00F00000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00103000U);

    static struct sim_mem sim;
    sim_mem_init(&sim);
    const struct paging_ops ops = make_sim_ops(&sim);
    paddr_t pd_pa = 0U;

    const struct paging_kernel_layout layout = make_test_layout(0x00103000U);
    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == -ENOMEM);
    assert(pd_pa == 0U);
    assert(sim.alloc_calls == 5U);
    assert(sim.free_calls == 4U);
    assert(sim_active_frame_count(&sim) == 0U);

    struct pmm_stats st;
    pmm_get_stats(&st);
    assert(st.allocated_frames == 0U);
    assert(st.free_frames == 4U);
    pmm_check_invariants();
}

static void test_insufficient_space_below_2mib_rejects_guard_fallback(void)
{
    /*
     * Provide usable RAM covering:
     *   [0x00100000, 0x00105000) -> 5 frames (kernel takes 1 -> 4 free below 2 MiB)
     *   [0x00200000, 0x00301000) -> 257 frames (legacy uaccess + canary)
     *   [0x00301000, 0x00400000) -> 255 free frames in lower guard region!
     *   [0x00400000, 0x01300000) -> 3840 frames (legacy user slots)
     *   [0x01300000, 0x01400000) -> 256 free frames in upper guard region!
     * PMM allocates 4 frames below 2 MiB, then returns 0x00301000 on call 5.
     * Builder MUST reject 0x00301000 (never fall back to guard region),
     * release 0x00301000 and all 4 earlier frames, and restore PMM invariants.
     */
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00007000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    bootinfo_add(&bi, 0x00200000ULL, 0x01200000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00103000U);

    struct pmm_stats init_st;
    pmm_get_stats(&init_st);
    const uint32_t legacy_frames =
        ((PAGING_UACCESS_PHYS_END - PAGING_UACCESS_PHYS_START) / PAGE_SIZE) +
        ((PAGING_USER_PHYS_END - PAGING_USER_PHYS_START) / PAGE_SIZE);

    static struct sim_mem sim;
    sim_mem_init(&sim);
    const struct paging_ops ops = make_sim_ops(&sim);
    paddr_t pd_pa = 0xDEADBEEFU;

    const struct paging_kernel_layout layout = make_test_layout(0x00103000U);
    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == -EINVAL);
    assert(pd_pa == 0U);
    assert(sim.alloc_calls == 5U);
    assert(sim.free_calls == 5U);
    assert(sim_active_frame_count(&sim) == 0U);

    struct pmm_stats st;
    pmm_get_stats(&st);
    assert(st.allocated_frames == 0U);
    assert(st.reserved_frames == (init_st.reserved_frames + legacy_frames));
    assert(st.free_frames == (init_st.free_frames - legacy_frames));
    assert(pmm_frame_state(0x00103000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00106000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00301000U) == PMM_STATE_FREE);
    assert(pmm_test_read_meta(0x00103000U) == 0x00U);
    assert(pmm_test_read_meta(0x00301000U) == 0x00U);
    pmm_check_invariants();
}

static void test_paging_activation_and_validation(void)
{
    const struct paging_kernel_layout layout = make_test_layout(0x001916C8U);
    struct paging_kernel_layout bad_layout = layout;
    bad_layout.kernel_end = 0x001FA001U;

    /* 1. Successful activation sets CR0.PG|CR0.WP, CR3=pd_pa, clears CR4.PSE|CR4.PAE */
    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    g_test_cr0 = 0x00000011U;
    g_test_cr4 = CR4_PSE | CR4_PAE | (1U << 9U); /* PSE/PAE cleared; unrelated bit 9 preserved */
    g_test_cr3 = 0U;
    g_test_irqs_enabled = false;

    static struct sim_mem sim;
    sim_mem_init(&sim);
    const struct paging_ops ops = make_sim_ops(&sim);
    paddr_t pd_pa = 0U;
    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == 0);
    assert(!paging_is_enabled());
    assert(paging_kernel_pd_phys() == 0U);

    paging_activate(pd_pa, &layout);
    assert(g_test_paging_asm_calls == 1U);
    assert(paging_is_enabled());
    assert(paging_kernel_pd_phys() == pd_pa);
    assert(g_test_cr0 == 0x80010011U);
    assert(g_test_cr3 == pd_pa);
    assert(g_test_cr4 == (1U << 9U));

    /* PMM-MAP-1: paging_build_kernel_pd_default() refused after CR0.PG is active */
    paddr_t second_pd = 0xDEADBEEFU;
    assert(paging_build_kernel_pd_default(&layout, &second_pd) == -EPERM);
    assert(second_pd == 0U);

    /* Double activation must PANIC */
    EXPECT_PANIC(paging_activate(pd_pa, &layout));
    EXPECT_PANIC(paging_init(&layout));

    /* 2. Pre-activation validation failures must PANIC without calling paging_enable_asm */
    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    EXPECT_PANIC(paging_activate(0U, &layout));
    EXPECT_PANIC(paging_activate(0x00192001U, &layout));
    EXPECT_PANIC(paging_activate(0x00191000U, &layout)); /* inside kernel image */
    EXPECT_PANIC(paging_activate(0x00301000U, &layout)); /* inside guard region */
    EXPECT_PANIC(paging_activate(0x00192000U, &bad_layout)); /* invalid kernel_end */
    assert(g_test_paging_asm_calls == 0U);

    g_test_irqs_enabled = true;
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));
    assert(g_test_paging_asm_calls == 0U);

    g_test_irqs_enabled = false;
    g_test_cr0 = 0x80000011U; /* CR0.PG already enabled */
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));
    assert(g_test_paging_asm_calls == 0U);

    /* 3. paging_enable_asm returning failure must PANIC */
    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    g_test_paging_asm_ret = -1;
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));
    assert(g_test_paging_asm_calls == 1U);
    assert(!paging_is_enabled());

    /* 4. Post-activation register mismatches must report and PANIC */
    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    g_test_paging_post_cr0_mask_clear = CR0_WP;
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));

    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    g_test_paging_post_cr0_mask_clear = CR0_PG;
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));

    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    g_test_paging_post_cr3_xor = PAGE_SIZE;
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));

    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    g_test_paging_post_cr4_or = CR4_PSE;
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));

    init_standard_pmm(0x001916C8U);
    paging_test_reset_state();
    g_test_paging_post_cr4_or = CR4_PAE;
    EXPECT_PANIC(paging_activate(0x00192000U, &layout));

    paging_test_reset_state();
    test_stubs_reset();
}

static void test_invariant_verification(void)
{
    const paddr_t raw_kend = 0x001916C8U;
    const struct paging_kernel_layout layout = make_test_layout(raw_kend);
    init_standard_pmm(raw_kend);
    paging_test_reset_state();

    /* Production wrapper panics when paging is not active */
    EXPECT_PANIC(paging_check_invariants());

    static struct sim_mem sim;
    sim_mem_init(&sim);
    const struct paging_ops ops = make_sim_ops(&sim);
    paddr_t pd_pa = 0U;
    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == 0);
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);

    struct page_directory *const pd =
        (struct page_directory *)ops.phys_to_ptr(ops.ctx, pd_pa);
    struct page_table *const pt0 =
        (struct page_table *)ops.phys_to_ptr(ops.ctx, pde_frame_addr(pd->entries[0]));
    struct page_table *const pt1 =
        (struct page_table *)ops.phys_to_ptr(ops.ctx, pde_frame_addr(pd->entries[1]));
    assert((pd != NULL) && (pt0 != NULL) && (pt1 != NULL));

    /* 1. Hardware Accessed and Dirty bits are tolerated where applicable */
    pd->entries[0] |= PDE_A;
    pd->entries[1] |= PDE_A;
    pt0->entries[va_pt_index(PAGING_KERNEL_PHYS_BASE)] |= PTE_A; /* .text RO */
    pt0->entries[va_pt_index(layout.rodata_start)] |= PTE_A;     /* .rodata RO */
    pt0->entries[va_pt_index(layout.data_start)] |= (PTE_A | PTE_D); /* .data RW */
    pt1->entries[va_pt_index(PAGING_USER_PHYS_START)] |= (PTE_A | PTE_D); /* user RW */
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);

    /* 2. Dirty bit on RO page or unsupported cache/PAT/global flags must fail */
    pt0->entries[va_pt_index(layout.rodata_start)] |= PTE_D;
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[va_pt_index(layout.rodata_start)] &= ~PTE_D;
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);

    pt0->entries[va_pt_index(layout.rodata_start)] |= PTE_W; /* writable .rodata */
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[va_pt_index(layout.rodata_start)] &= ~PTE_W;

    pt0->entries[va_pt_index(PAGING_KERNEL_PHYS_BASE)] |= PTE_W; /* writable .text */
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[va_pt_index(PAGING_KERNEL_PHYS_BASE)] &= ~PTE_W;

    pt0->entries[va_pt_index(layout.data_start)] |= PTE_G; /* unexpected global flag */
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[va_pt_index(layout.data_start)] &= ~PTE_G;

    pt0->entries[va_pt_index(layout.data_start)] |= PTE_PCD; /* unexpected cache flag */
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[va_pt_index(layout.data_start)] &= ~PTE_PCD;

    /* 3. Non-identity physical frame or mapped guard/null page must fail */
    const pte_t orig_vga = pt0->entries[va_pt_index(PAGING_VGA_PHYS_START)];
    pt0->entries[va_pt_index(PAGING_VGA_PHYS_START)] = pte_make(0x000B9000U, PTE_P | PTE_W);
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[va_pt_index(PAGING_VGA_PHYS_START)] = orig_vga;

    pt0->entries[0] = pte_make(0x00000000U, PTE_P | PTE_W); /* mapped null page */
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[0] = 0U;

    pt0->entries[va_pt_index(0x00301000U)] = pte_make(0x00301000U, PTE_P | PTE_W); /* guard */
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pt0->entries[va_pt_index(0x00301000U)] = 0U;

    /* 4. PDE tampering (PDE[0] user bit, PDE[5] present, duplicate PT) must fail */
    const pde_t orig_pde0 = pd->entries[0];
    pd->entries[0] |= PDE_U;
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pd->entries[0] = orig_pde0;

    pd->entries[5] = pd->entries[1];
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pd->entries[5] = 0U;

    const pde_t orig_pde1 = pd->entries[1];
    pd->entries[1] = pde_make(pde_frame_addr(orig_pde0), PDE_P | PDE_W | PDE_U);
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pd->entries[1] = orig_pde1;

    /* 5. PMM ownership/role corruption on PD or PT frame must fail */
    const paddr_t pt0_pa = pde_frame_addr(orig_pde0);
    const uint8_t orig_meta = pmm_test_read_meta(pt0_pa);
    pmm_test_corrupt_frame(pt0_pa, false, true,
                           (uint8_t)((FRAME_ROLE_USER_PT << FRAME_META_ROLE_SHIFT) | 1U));
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    pmm_test_corrupt_frame(pt0_pa, false, true, orig_meta);
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);
}

static void test_m23_pte_allowlist_and_guards(void)
{
    paging_test_reset_state();
    test_stubs_reset();

    /* Exact user-slot fault offsets (slot 1..15 at base + 0x90000) are allowlisted. */
    assert(paging_test_va_allowed(USER_BASE + PAGING_TEST_USER_FAULT_OFFSET));
    assert(paging_test_va_allowed(USER_BASE + (14U * USER_SIZE) + PAGING_TEST_USER_FAULT_OFFSET));

    /* Unaligned, out-of-range slot, wrong offset, and kernel addresses are rejected. */
    assert(!paging_test_va_allowed(0x00000000U));
    assert(!paging_test_va_allowed(PAGING_VGA_PHYS_START));
    assert(!paging_test_va_allowed(PAGING_KERNEL_PHYS_BASE));
    assert(!paging_test_va_allowed(PAGING_UACCESS_PHYS_START));
    assert(!paging_test_va_allowed(USER_BASE + PAGING_TEST_USER_FAULT_OFFSET + 4U));
    assert(!paging_test_va_allowed(USER_BASE + 0x1000U));
    assert(!paging_test_va_allowed(USER_BASE + (15U * USER_SIZE) + PAGING_TEST_USER_FAULT_OFFSET));

    pte_t pte = 0U;
    assert(paging_test_read_pte(PAGING_KERNEL_PHYS_BASE, &pte) == -EPERM);
    assert(paging_test_modify_pte(PAGING_KERNEL_PHYS_BASE, PTE_W, 0U, NULL, NULL) == -EPERM);
    assert(paging_test_restore_pte(PAGING_KERNEL_PHYS_BASE, PAGING_KERNEL_PHYS_BASE | PTE_P | PTE_W) == -EPERM);

    /* Even allowlisted VA is rejected when paging is not yet active. */
    const uint32_t u_va = USER_BASE + PAGING_TEST_USER_FAULT_OFFSET;
    assert(paging_test_read_pte(u_va, &pte) == -EPERM);
    assert(paging_test_modify_pte(u_va, PTE_P, 0U, NULL, NULL) == -EPERM);
    assert(paging_test_restore_pte(u_va, u_va | PTE_P | PTE_W | PTE_U) == -EPERM);

    /* Invalid flag masks and non-present/mismatched restore PTEs return -EINVAL. */
    assert(paging_test_modify_pte(u_va, PAGE_SIZE, 0U, NULL, NULL) == -EINVAL);
    assert(paging_test_modify_pte(u_va, 0U, PAGE_SIZE, NULL, NULL) == -EINVAL);
    assert(paging_test_restore_pte(u_va, u_va) == -EINVAL);
    assert(paging_test_restore_pte(u_va, (u_va + PAGE_SIZE) | PTE_P) == -EINVAL);
}

static void test_m31_direct_map_128m_and_aliases(void)
{
    const struct paging_kernel_layout layout = make_test_layout(0x001916C8U);
    init_standard_pmm(0x001916C8U);
    struct sim_mem *const sim = &g_sim;
    sim_mem_init(sim);
    const struct paging_ops ops = make_sim_ops(sim);
    paddr_t pd_pa = 0U;

    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == 0);
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);

    const struct page_directory *const pd =
        (const struct page_directory *)ops.phys_to_ptr(ops.ctx, pd_pa);
    assert(pd != NULL);

    /* 128 MiB -> 32 direct-map PTs at PDE[768..799], PDE[800..1023] absent */
    for (uint32_t d = 0U; d < 32U; d++) {
        assert((pd->entries[PAGING_DIRECT_MAP_PD_START + d] & (PDE_P | PDE_W | PDE_U | PDE_PS)) ==
               (PDE_P | PDE_W));
    }
    for (uint32_t i = PAGING_DIRECT_MAP_PD_START + 32U; i < PD_ENTRIES; i++) {
        assert(pd->entries[i] == 0U);
    }

    pde_t pde = 0U;
    pte_t pte = 0U;
    /* Below 1 MiB must be absent in direct map */
    assert(paging_lookup(pd_pa, KERNEL_VBASE, &ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + PAGING_VGA_PHYS_START, &ops, &pde, &pte) == -ENOENT);

    /* .text and .rodata aliases must be supervisor RO */
    assert(paging_lookup(pd_pa, KERNEL_VBASE + layout.text_start, &ops, &pde, &pte) == 0);
    assert((pte_flags(pte) == PTE_P) && (pte_frame_addr(pte) == layout.text_start));
    assert(paging_lookup(pd_pa, KERNEL_VBASE + layout.rodata_start, &ops, &pde, &pte) == 0);
    assert((pte_flags(pte) == PTE_P) && (pte_frame_addr(pte) == layout.rodata_start));

    /* .data, UACCESS, legacy user window, and ordinary RAM must be supervisor RW */
    assert(paging_lookup(pd_pa, KERNEL_VBASE + layout.data_start, &ops, &pde, &pte) == 0);
    assert(pte_flags(pte) == (PTE_P | PTE_W));
    assert(paging_lookup(pd_pa, KERNEL_VBASE + PAGING_UACCESS_PHYS_START, &ops, &pde, &pte) == 0);
    assert(pte_flags(pte) == (PTE_P | PTE_W));
    assert(paging_lookup(pd_pa, KERNEL_VBASE + PAGING_USER_PHYS_START, &ops, &pde, &pte) == 0);
    assert(pte_flags(pte) == (PTE_P | PTE_W));
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x07FFF000U, &ops, &pde, &pte) == 0);
    assert((pte_flags(pte) == (PTE_P | PTE_W)) && (pte_frame_addr(pte) == 0x07FFF000U));

    /* Verify invariant checker rejects writable/dirty .text/.rodata aliases and PTE_U */
    struct page_table *const dpt0 =
        (struct page_table *)ops.phys_to_ptr(ops.ctx, pde_frame_addr(pd->entries[PAGING_DIRECT_MAP_PD_START]));
    assert(dpt0 != NULL);
    dpt0->entries[va_pt_index(KERNEL_VBASE + layout.rodata_start)] |= PTE_W;
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    dpt0->entries[va_pt_index(KERNEL_VBASE + layout.rodata_start)] &= ~PTE_W;

    dpt0->entries[va_pt_index(KERNEL_VBASE + layout.text_start)] |= PTE_D;
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    dpt0->entries[va_pt_index(KERNEL_VBASE + layout.text_start)] &= ~PTE_D;

    dpt0->entries[va_pt_index(KERNEL_VBASE + layout.data_start)] |= PTE_U;
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == -EFAULT);
    dpt0->entries[va_pt_index(KERNEL_VBASE + layout.data_start)] &= ~PTE_U;
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);
}

static void test_m31_e820_holes_reserved_mmio_and_max_cap(void)
{
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x01300000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U); /* 1..20 MiB */
    /* Hole at 20..24 MiB */
    bootinfo_add(&bi, 0x01800000ULL, 0x00200000ULL, MYOS_E820_TYPE_RESV, 1U, 24U);   /* 24..26 MiB */
    bootinfo_add(&bi, 0x01A00000ULL, 0x00100000ULL, MYOS_E820_TYPE_ACPI, 1U, 24U);   /* 26..27 MiB */
    bootinfo_add(&bi, 0x01B00000ULL, 0x00100000ULL, MYOS_E820_TYPE_NVS, 1U, 24U);    /* 27..28 MiB */
    bootinfo_add(&bi, 0x01C00000ULL, 0x00600000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U); /* 28..34 MiB */
    pmm_init(&bi, 0x001916C8U);

    struct sim_mem *const sim = &g_sim;
    sim_mem_init(sim);
    const struct paging_ops ops = make_sim_ops(sim);
    const struct paging_kernel_layout layout = make_test_layout(0x001916C8U);
    paddr_t pd_pa = 0U;

    /* 34 MiB aligns up to 36 MiB -> 9 direct-map PTs, 6 + 9 = 15 frames */
    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == 0);
    assert(sim_active_frame_count(sim) == (PAGING_KERNEL_FRAME_COUNT + 9U));
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);

    pde_t pde = 0U;
    pte_t pte = 0U;
    /* Hole, RESV, ACPI, NVS, and 34..36 MiB tail must all be absent */
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x01400000U, &ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x01800000U, &ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x01A00000U, &ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x01B00000U, &ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x02200000U, &ops, &pde, &pte) == -ENOENT);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x01C00000U, &ops, &pde, &pte) == 0);
    assert(pte_flags(pte) == (PTE_P | PTE_W));

    /* 1024 MiB E820 clamped to 896 MiB (0x38000000) -> 224 direct-map PTs (230 total) */
    test_stubs_reset();
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x3FF00000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x001916C8U);
    sim_mem_init(sim);
    pd_pa = 0U;
    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == 0);
    assert(sim_active_frame_count(sim) == (PAGING_KERNEL_FRAME_COUNT + 224U));
    assert(paging_verify_invariants(pd_pa, &layout, &ops) == 0);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x37FFF000U, &ops, &pde, &pte) == 0);
    assert(paging_lookup(pd_pa, KERNEL_VBASE + 0x38000000U, &ops, &pde, &pte) == -ENOENT);
    assert(paging_destroy_kernel_pd(pd_pa, &ops) == 0);
    pmm_check_invariants();
}

static void test_m31_destroy_rejects_excess_direct_pdes(void)
{
    /* Build an 896 MiB PD (224 direct PDEs), then inject a 225th present PDE at 992. */
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x37F00000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x001916C8U);

    struct sim_mem *const sim = &g_sim;
    sim_mem_init(sim);
    const struct paging_ops ops = make_sim_ops(sim);
    const struct paging_kernel_layout layout = make_test_layout(0x001916C8U);
    paddr_t pd_pa = 0U;

    assert(paging_build_kernel_pd(&layout, &ops, &pd_pa) == 0);
    struct page_directory *const pd =
        (struct page_directory *)ops.phys_to_ptr(ops.ctx, pd_pa);
    assert(pd != NULL);

    /* Corrupt PDE[992] (225th direct-map PDE) -> must return -EINVAL without freeing any frame */
    pd->entries[PAGING_DIRECT_MAP_PD_START + PAGING_DIRECT_MAP_MAX_PTS] =
        pde_make(0x00200000U, PDE_P | PDE_W);
    const uint32_t before_free_calls = sim->free_calls;
    assert(paging_destroy_kernel_pd(pd_pa, &ops) == -EINVAL);
    assert(sim->free_calls == before_free_calls);
    assert(sim_active_frame_count(sim) == (PAGING_KERNEL_FRAME_COUNT + 224U));
    pmm_check_invariants();

    /* Restore PDE[992] and verify clean destruction */
    pd->entries[PAGING_DIRECT_MAP_PD_START + PAGING_DIRECT_MAP_MAX_PTS] = 0U;
    assert(paging_destroy_kernel_pd(pd_pa, &ops) == 0);
    assert(sim_active_frame_count(sim) == 0U);
    pmm_check_invariants();
}

static void test_m31_direct_map_rollback_all_points(void)
{
    const uint32_t total_128m = PAGING_KERNEL_FRAME_COUNT + 32U;
    for (uint32_t fail_at = 1U; fail_at <= total_128m; fail_at++) {
        init_standard_pmm(0x001916C8U);
        struct sim_mem *const sim = &g_sim;
        sim_mem_init(sim);
        sim->fail_alloc_at = fail_at;
        const struct paging_ops ops = make_sim_ops(sim);
        paddr_t pd_pa = 0xCAFEBABEU;
        const struct paging_kernel_layout l_191 = make_test_layout(0x001916C8U);

        assert(paging_build_kernel_pd(&l_191, &ops, &pd_pa) == -ENOMEM);
        assert(pd_pa == 0U);
        assert(sim->alloc_calls == fail_at);
        assert(sim->free_calls == (fail_at - 1U));
        assert(sim_active_frame_count(sim) == 0U);

        struct pmm_stats st;
        pmm_get_stats(&st);
        assert(st.allocated_frames == 0U);
        pmm_check_invariants();
    }
}

static void test_m31_phys_to_virt_guards(void)
{
    paging_test_reset_state();
    test_stubs_reset();

    /* Inactive paging must return NULL */
    assert(paging_phys_to_virt(PAGING_KERNEL_PHYS_BASE) == NULL);
    assert(paging_direct_map_limit() == 0U);
    assert(paging_direct_map_pt_count() == 0U);

    init_standard_pmm(0x001916C8U);
    const struct paging_kernel_layout layout = make_test_layout(0x001916C8U);
    paging_activate(0x00192000U, &layout);
    assert(paging_direct_map_limit() == 0x08000000U);
    assert(paging_direct_map_pt_count() == 32U);

    /* Addresses < 1 MiB or >= direct_map_limit must return NULL */
    assert(paging_phys_to_virt(0x00000000U) == NULL);
    assert(paging_phys_to_virt(PAGING_VGA_PHYS_START) == NULL);
    assert(paging_phys_to_virt(0x08000000U) == NULL);
    assert(paging_phys_to_virt(0xFFFFFFFFU) == NULL);
    paging_test_reset_state();
}

static void test_m33_p1_hal_cr3_and_default_ops(void)
{
    paging_test_reset_state();
    test_stubs_reset();

    /* hal_write_cr3() preconditions and CR0/CR4 preservation */
    g_test_cr0 = CR0_PG | CR0_WP;
    g_test_cr4 = 0x1234U;
    g_test_cr3 = 0x00192000U;
    g_test_irqs_enabled = false;
    EXPECT_PANIC(hal_write_cr3(0U));
    EXPECT_PANIC(hal_write_cr3(0x00192004U));
    g_test_irqs_enabled = true;
    EXPECT_PANIC(hal_write_cr3(0x00193000U));
    g_test_irqs_enabled = false;
    assert(hal_read_cr3() == 0x00192000U);

    hal_write_cr3(0x00193000U);
    assert(hal_read_cr3() == 0x00193000U);
    assert(hal_read_cr0() == (CR0_PG | CR0_WP));
    assert(hal_read_cr4() == 0x1234U);

    /* paging_default_ops() rejects NULL and inactive paging */
    struct paging_ops ops;
    memset(&ops, 0xA5, sizeof(ops));
    assert(paging_default_ops(NULL) == -EINVAL);
    assert(paging_default_ops(&ops) == -EPERM);
    assert((ops.alloc_frame == NULL) && (ops.free_frame == NULL) &&
           (ops.phys_to_ptr == NULL) && (ops.ctx == NULL));

    /* Activate paging and verify paging_default_ops() callbacks */
    paging_test_reset_state();
    init_standard_pmm(0x001916C8U);
    const struct paging_kernel_layout layout = make_test_layout(0x001916C8U);
    paging_activate(0x00192000U, &layout);

    assert(paging_default_ops(&ops) == 0);
    assert((ops.alloc_frame != NULL) && (ops.free_frame != NULL) &&
           (ops.phys_to_ptr != NULL) && (ops.ctx == NULL));

    paddr_t pa = 0U;
    assert(ops.alloc_frame(ops.ctx, FRAME_ROLE_USER_DATA, 1U, &pa) == 0);
    assert(pmm_frame_has_role(pa, FRAME_ROLE_USER_DATA, 1U));
    assert(ops.phys_to_ptr(ops.ctx, 0U) == NULL);
    assert(ops.phys_to_ptr(ops.ctx, pa + 4U) == NULL);
    assert(ops.phys_to_ptr(ops.ctx, PAGING_VGA_PHYS_START) == NULL);
    assert(ops.phys_to_ptr(ops.ctx, paging_direct_map_limit()) == NULL);
    assert(ops.free_frame(ops.ctx, pa, FRAME_ROLE_USER_DATA, 1U) == 0);

    paging_test_reset_state();
    assert(ops.phys_to_ptr(ops.ctx, pa) == NULL);
}

int main(void)
{
    test_constants_alignment_and_helpers();
    test_invalid_arguments();
    test_full_build_layout_and_self_mapping();
    test_e820_hole_and_insufficient_ram_rejection();
    test_reserved_and_allocated_legacy_frame_rejection();
    test_allocation_failure_rollback_all_points();
    test_phys_to_ptr_and_bad_alloc_rollback();
    test_real_pmm_oom_after_legacy_reservation();
    test_insufficient_space_below_2mib_rejects_guard_fallback();
    test_paging_activation_and_validation();
    test_invariant_verification();
    test_m23_pte_allowlist_and_guards();
    test_m31_direct_map_128m_and_aliases();
    test_m31_e820_holes_reserved_mmio_and_max_cap();
    test_m31_destroy_rejects_excess_direct_pdes();
    test_m31_direct_map_rollback_all_points();
    test_m31_phys_to_virt_guards();
    test_m33_p1_hal_cr3_and_default_ops();

    printf("test_paging: ALL PASS\n");
    return 0;
}
