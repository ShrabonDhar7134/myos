/*
 * MyOS Kernel Paging Structures & Initial Identity-Map Builder (Exp 13 M2.1)
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 4.3 (32-Bit Paging),
 *      Tables 4-4 and 4-6.
 */

#include "mm/paging.h"
#include "arch/hal.h"
#include "core/pcb.h"
#include "ksafe.h"
#include "kstring.h"
#include "mm/pmm.h"
#include "panic.h"
#include "uaccess.h"
#include <myos/errno.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(PAGING_KERNEL_PHYS_BASE == PMM_KERNEL_PHYS_BASE,
               "PAGING_KERNEL_PHYS_BASE must match PMM_KERNEL_PHYS_BASE");
_Static_assert(PAGING_UACCESS_PHYS_START == UACCESS_LOW,
               "PAGING_UACCESS_PHYS_START must match UACCESS_LOW");
_Static_assert(PAGING_UACCESS_PHYS_END == (UACCESS_HIGH + PAGE_SIZE),
               "PAGING_UACCESS_PHYS_END must include kernel canary page");
_Static_assert(PAGING_USER_PHYS_START == USER_BASE,
               "PAGING_USER_PHYS_START must match USER_BASE");
_Static_assert(PAGING_USER_PHYS_END == (USER_BASE + ((MAX_PROCS - 1U) * USER_SIZE)),
               "PAGING_USER_PHYS_END must cover all user PCB slots");
_Static_assert(PAGING_IDENTITY_LIMIT == (PAGING_KERNEL_PT_COUNT * PD_SPAN),
               "PAGING_IDENTITY_LIMIT must equal 5 PDE spans (20 MiB)");
_Static_assert(PAGING_DIRECT_MAP_PD_START == 768U,
               "PAGING_DIRECT_MAP_PD_START must be PDE 768 (0xC0000000)");
_Static_assert(PAGING_DIRECT_MAP_MAX_PTS == 224U,
               "PAGING_DIRECT_MAP_MAX_PTS must be 224 (896 MiB)");

struct paging_build_ctx {
    paddr_t pd_pa;
    struct page_directory *pd;
    paddr_t pt_pas[PAGING_KERNEL_PT_COUNT];
    struct page_table *pts[PAGING_KERNEL_PT_COUNT];
    uint32_t direct_pt_count;
    paddr_t direct_map_limit;
    uint32_t total_frames;
    paddr_t direct_pt_pas[PAGING_DIRECT_MAP_MAX_PTS];
    struct page_table *direct_pts[PAGING_DIRECT_MAP_MAX_PTS];
};

static bool paging_ops_valid(const struct paging_ops *ops)
{
    return (ops != NULL) &&
           (ops->alloc_frame != NULL) &&
           (ops->free_frame != NULL) &&
           (ops->phys_to_ptr != NULL);
}

static int paging_validate_free_range(paddr_t start_pa, paddr_t end_pa)
{
    if (!paddr_is_aligned(start_pa) || !paddr_is_aligned(end_pa) || (start_pa >= end_pa)) {
        return -EINVAL;
    }

    const uint32_t pfn_start = paddr_to_pfn(start_pa);
    const uint32_t pfn_end = paddr_to_pfn(end_pa);
    for (uint32_t pfn = pfn_start; pfn < pfn_end; pfn++) {
        const paddr_t pa = pfn_to_paddr(pfn);
        /* Check pmm_is_frame_reserved() first so out-of-range PFNs return -ENXIO without panicking. */
        if (pmm_is_frame_reserved(pa) || (pmm_frame_state(pa) != PMM_STATE_FREE)) {
            return -ENXIO;
        }
    }
    return 0;
}

static int paging_validate_and_reserve_legacy(void)
{
    int rc = paging_validate_free_range(PAGING_UACCESS_PHYS_START, PAGING_UACCESS_PHYS_END);
    if (rc != 0) {
        return rc;
    }
    rc = paging_validate_free_range(PAGING_USER_PHYS_START, PAGING_USER_PHYS_END);
    if (rc != 0) {
        return rc;
    }

    pmm_reserve_range(PAGING_UACCESS_PHYS_START, PAGING_UACCESS_PHYS_END);
    pmm_reserve_range(PAGING_USER_PHYS_START, PAGING_USER_PHYS_END);
    return 0;
}

static bool paging_is_tracked(paddr_t pa, const paddr_t *tracked, size_t count)
{
    for (size_t i = 0U; i < count; i++) {
        if (tracked[i] == pa) {
            return true;
        }
    }
    return false;
}

static bool paging_is_tracked_in_ctx(const struct paging_build_ctx *bctx, paddr_t pa)
{
    if ((bctx->pd_pa != 0U) && (bctx->pd_pa == pa)) {
        return true;
    }
    if (paging_is_tracked(pa, bctx->pt_pas, PAGING_KERNEL_PT_COUNT)) {
        return true;
    }
    return paging_is_tracked(pa, bctx->direct_pt_pas, bctx->direct_pt_count);
}

static bool paging_frame_addr_allowed(paddr_t pa, paddr_t kernel_aligned_end)
{
    if (!paddr_is_aligned(pa)) {
        return false;
    }
    return (pa >= kernel_aligned_end) && (pa < PAGING_UACCESS_PHYS_START);
}

static bool paging_direct_pt_addr_allowed(paddr_t pa, paddr_t direct_map_limit)
{
    if (!paddr_is_aligned(pa)) {
        return false;
    }
    return (pa >= PAGING_KERNEL_PHYS_BASE) && (pa < direct_map_limit);
}

static int paging_compute_direct_map_span(paddr_t *limit_out,
                                          uint32_t *pt_count_out,
                                          uint32_t *total_frames_out)
{
    struct pmm_stats stats = {0};
    pmm_get_stats(&stats);
    if ((stats.total_frames == 0U) || (stats.total_frames > PMM_MAX_FRAMES)) {
        return -EINVAL;
    }

    const uint64_t total_bytes = (uint64_t)stats.total_frames << PAGE_SHIFT;
    uint64_t aligned = 0ULL;
    if (ksafe_add_u64(total_bytes, (uint64_t)(PD_SPAN - 1U), &aligned)) {
        return -EINVAL;
    }
    aligned &= ~((uint64_t)(PD_SPAN - 1U));
    if (aligned > (uint64_t)PMM_MAX_PHYS_MEM) {
        aligned = (uint64_t)PMM_MAX_PHYS_MEM;
    }

    const uint32_t pt_count = (uint32_t)(aligned >> PD_SHIFT);
    if ((pt_count == 0U) || (pt_count > PAGING_DIRECT_MAP_MAX_PTS)) {
        return -EINVAL;
    }

    if (limit_out != NULL) {
        *limit_out = (paddr_t)aligned;
    }
    if (pt_count_out != NULL) {
        *pt_count_out = pt_count;
    }
    if (total_frames_out != NULL) {
        *total_frames_out = stats.total_frames;
    }
    return 0;
}

static void paging_rollback_frames(struct paging_build_ctx *bctx,
                                   const struct paging_ops *ops)
{
    for (uint32_t i = bctx->direct_pt_count; i > 0U; i--) {
        const uint32_t idx = i - 1U;
        if (bctx->direct_pt_pas[idx] != 0U) {
            if (bctx->pd != NULL) {
                bctx->pd->entries[PAGING_DIRECT_MAP_PD_START + idx] = 0U;
            }
            (void)ops->free_frame(ops->ctx, bctx->direct_pt_pas[idx],
                                  FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
            bctx->direct_pt_pas[idx] = 0U;
            bctx->direct_pts[idx] = NULL;
        }
    }
    for (uint32_t i = PAGING_KERNEL_PT_COUNT; i > 0U; i--) {
        const uint32_t idx = i - 1U;
        if (bctx->pt_pas[idx] != 0U) {
            if (bctx->pd != NULL) {
                bctx->pd->entries[idx] = 0U;
            }
            (void)ops->free_frame(ops->ctx, bctx->pt_pas[idx],
                                  FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
            bctx->pt_pas[idx] = 0U;
            bctx->pts[idx] = NULL;
        }
    }
    if (bctx->pd_pa != 0U) {
        (void)ops->free_frame(ops->ctx, bctx->pd_pa,
                              FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
        bctx->pd_pa = 0U;
        bctx->pd = NULL;
    }
    bctx->direct_pt_count = 0U;
    bctx->direct_map_limit = 0U;
    bctx->total_frames = 0U;
}

static int paging_alloc_and_zero_frame(const struct paging_build_ctx *bctx,
                                       const struct paging_ops *ops,
                                       paddr_t kernel_aligned_end,
                                       bool require_low_window,
                                       paddr_t *pa_out,
                                       void **ptr_out)
{
    paddr_t pa = 0U;
    const int rc = ops->alloc_frame(ops->ctx, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL, &pa);
    if (rc != 0) {
        return rc;
    }
    if (paging_is_tracked_in_ctx(bctx, pa)) {
        return -EINVAL;
    }
    const bool addr_ok = require_low_window
                             ? paging_frame_addr_allowed(pa, kernel_aligned_end)
                             : paging_direct_pt_addr_allowed(pa, bctx->direct_map_limit);
    if (!addr_ok) {
        (void)ops->free_frame(ops->ctx, pa, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
        return -EINVAL;
    }

    *pa_out = pa;
    void *const ptr = ops->phys_to_ptr(ops->ctx, pa);
    if (ptr == NULL) {
        return -EFAULT;
    }

    (void)kmemset(ptr, (struct kmem_fill){.byte = 0U, .len = PAGE_SIZE});
    *ptr_out = ptr;
    return 0;
}

static int paging_alloc_structures(struct paging_build_ctx *bctx,
                                   const struct paging_ops *ops,
                                   paddr_t kernel_aligned_end)
{
    void *pd_ptr = NULL;
    int rc = paging_alloc_and_zero_frame(bctx, ops, kernel_aligned_end, true,
                                         &bctx->pd_pa, &pd_ptr);
    if (rc != 0) {
        return rc;
    }
    bctx->pd = (struct page_directory *)pd_ptr;

    for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
        void *pt_ptr = NULL;
        rc = paging_alloc_and_zero_frame(bctx, ops, kernel_aligned_end, true,
                                         &bctx->pt_pas[i], &pt_ptr);
        if (rc != 0) {
            return rc;
        }
        bctx->pts[i] = (struct page_table *)pt_ptr;
    }

    for (uint32_t i = 0U; i < bctx->direct_pt_count; i++) {
        void *pt_ptr = NULL;
        rc = paging_alloc_and_zero_frame(bctx, ops, kernel_aligned_end, false,
                                         &bctx->direct_pt_pas[i], &pt_ptr);
        if (rc != 0) {
            return rc;
        }
        bctx->direct_pts[i] = (struct page_table *)pt_ptr;
    }
    return 0;
}

/* Ref: Intel SDM Vol. 3A Section 4.3, Table 4-6 (4 KiB Page-Table Entry) */
static int paging_map_4k_page(struct page_table *const pts[PAGING_KERNEL_PT_COUNT],
                              paddr_t pa, uint32_t flags)
{
    const uint32_t pd_idx = va_pd_index(pa);
    const uint32_t pt_idx = va_pt_index(pa);

    if (!paddr_is_aligned(pa) || (pd_idx >= PAGING_KERNEL_PT_COUNT)) {
        return -EINVAL;
    }
    pts[pd_idx]->entries[pt_idx] = pte_make(pa, flags);
    return 0;
}

static int paging_map_4k_range(struct page_table *const pts[PAGING_KERNEL_PT_COUNT],
                               paddr_t start_pa, paddr_t end_pa, uint32_t flags)
{
    if (!paddr_is_aligned(start_pa) || !paddr_is_aligned(end_pa) || (start_pa >= end_pa)) {
        return -EINVAL;
    }

    const uint32_t pfn_start = paddr_to_pfn(start_pa);
    const uint32_t pfn_end = paddr_to_pfn(end_pa);
    for (uint32_t pfn = pfn_start; pfn < pfn_end; pfn++) {
        const int rc = paging_map_4k_page(pts, pfn_to_paddr(pfn), flags);
        if (rc != 0) {
            return rc;
        }
    }
    return 0;
}

static bool paging_verify_low_self_map_entry(const struct paging_build_ctx *bctx,
                                             paddr_t frame_pa,
                                             paddr_t kernel_aligned_end)
{
    if (!paging_frame_addr_allowed(frame_pa, kernel_aligned_end)) {
        return false;
    }
    const uint32_t pd_idx = va_pd_index(frame_pa);
    const uint32_t pt_idx = va_pt_index(frame_pa);
    if (pd_idx != 0U) {
        return false;
    }
    const pde_t pde = bctx->pd->entries[pd_idx];
    if (((pde & (PDE_P | PDE_W | PDE_U | PDE_PS)) != (PDE_P | PDE_W)) ||
        (pde_frame_addr(pde) != bctx->pt_pas[pd_idx])) {
        return false;
    }
    const pte_t pte = bctx->pts[pd_idx]->entries[pt_idx];
    return ((pte & (PTE_P | PTE_W | PTE_U)) == (PTE_P | PTE_W)) &&
           (pte_frame_addr(pte) == frame_pa);
}

static bool paging_verify_self_maps(const struct paging_build_ctx *bctx,
                                    paddr_t kernel_aligned_end)
{
    if (!paging_verify_low_self_map_entry(bctx, bctx->pd_pa, kernel_aligned_end)) {
        return false;
    }
    for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
        if (!paging_verify_low_self_map_entry(bctx, bctx->pt_pas[i], kernel_aligned_end)) {
            return false;
        }
    }
    for (uint32_t i = 0U; i < bctx->direct_pt_count; i++) {
        const paddr_t pt_pa = bctx->direct_pt_pas[i];
        const uint32_t d_idx = va_pd_index(pt_pa);
        const uint32_t t_idx = va_pt_index(pt_pa);
        if (d_idx >= bctx->direct_pt_count) {
            return false;
        }
        const pte_t pte = bctx->direct_pts[d_idx]->entries[t_idx];
        if (((pte & (PTE_P | PTE_W | PTE_U)) != (PTE_P | PTE_W)) ||
            (pte_frame_addr(pte) != pt_pa)) {
            return false;
        }
    }
    return true;
}

int paging_validate_kernel_layout(const struct paging_kernel_layout *layout,
                                  paddr_t *aligned_end_out)
{
    if (layout == NULL) {
        return -EINVAL;
    }
    if ((layout->text_start != PAGING_KERNEL_PHYS_BASE) ||
        (layout->text_end <= layout->text_start) ||
        !paddr_is_aligned(layout->rodata_start) ||
        (layout->rodata_start < layout->text_end) ||
        (layout->rodata_end <= layout->rodata_start) ||
        !paddr_is_aligned(layout->data_start) ||
        (layout->data_start < layout->rodata_end) ||
        (layout->kernel_end <= layout->data_start)) {
        return -EINVAL;
    }

    paddr_t text_aligned_end = 0U;
    paddr_t rodata_aligned_end = 0U;
    paddr_t kernel_aligned_end = 0U;
    if (page_align_up_checked(layout->text_end, &text_aligned_end) ||
        page_align_up_checked(layout->rodata_end, &rodata_aligned_end) ||
        page_align_up_checked(layout->kernel_end, &kernel_aligned_end)) {
        return -EINVAL;
    }
    if ((text_aligned_end > layout->rodata_start) ||
        (rodata_aligned_end > layout->data_start) ||
        (kernel_aligned_end > (PAGING_UACCESS_PHYS_START - (PAGING_KERNEL_FRAME_COUNT * PAGE_SIZE)))) {
        return -EINVAL;
    }

    if (aligned_end_out != NULL) {
        *aligned_end_out = kernel_aligned_end;
    }
    return 0;
}

static bool paging_expected_direct_pte_state(paddr_t pa,
                                             uint32_t total_frames,
                                             const struct paging_kernel_layout *layout,
                                             paddr_t text_aligned_end,
                                             paddr_t rodata_aligned_end,
                                             paddr_t kernel_aligned_end,
                                             uint32_t *flags_out)
{
    if (pa < PAGING_KERNEL_PHYS_BASE) {
        *flags_out = 0U;
        return false;
    }
    if ((uint64_t)pa >= ((uint64_t)total_frames << PAGE_SHIFT)) {
        *flags_out = 0U;
        return false;
    }
    if ((pa >= layout->text_start) && (pa < text_aligned_end)) {
        *flags_out = PTE_P;
        return true;
    }
    if ((pa >= layout->rodata_start) && (pa < rodata_aligned_end)) {
        *flags_out = PTE_P;
        return true;
    }
    if ((pa >= layout->data_start) && (pa < kernel_aligned_end)) {
        *flags_out = PTE_P | PTE_W;
        return true;
    }
    if ((pa >= PAGING_UACCESS_PHYS_START) && (pa < PAGING_UACCESS_PHYS_END)) {
        *flags_out = PTE_P | PTE_W;
        return true;
    }
    if ((pa >= PAGING_USER_PHYS_START) && (pa < PAGING_USER_PHYS_END)) {
        *flags_out = PTE_P | PTE_W;
        return true;
    }
    if (pmm_is_frame_reserved(pa)) {
        *flags_out = 0U;
        return false;
    }
    *flags_out = PTE_P | PTE_W;
    return true;
}

/* Ref: Intel SDM Vol. 3A Section 4.3, Table 4-4 (32-Bit Page-Directory Entry) */
static int paging_populate_tables(const struct paging_build_ctx *bctx,
                                  const struct paging_kernel_layout *layout,
                                  paddr_t kernel_aligned_end)
{
    paddr_t text_aligned_end = 0U;
    paddr_t rodata_aligned_end = 0U;
    if (page_align_up_checked(layout->text_end, &text_aligned_end) ||
        page_align_up_checked(layout->rodata_end, &rodata_aligned_end)) {
        return -EINVAL;
    }

    bctx->pd->entries[0] = pde_make(bctx->pt_pas[0], PDE_P | PDE_W);
    for (uint32_t i = 1U; i < PAGING_KERNEL_PT_COUNT; i++) {
        bctx->pd->entries[i] = pde_make(bctx->pt_pas[i], PDE_P | PDE_W | PDE_U);
    }

    int rc = paging_map_4k_range(bctx->pts, PAGING_VGA_PHYS_START,
                                 PAGING_VGA_PHYS_END, PTE_P | PTE_W);
    if (rc != 0) {
        return rc;
    }
    rc = paging_map_4k_range(bctx->pts, layout->text_start,
                             text_aligned_end, PTE_P);
    if (rc != 0) {
        return rc;
    }
    rc = paging_map_4k_range(bctx->pts, layout->rodata_start,
                             rodata_aligned_end, PTE_P);
    if (rc != 0) {
        return rc;
    }
    rc = paging_map_4k_range(bctx->pts, layout->data_start,
                             kernel_aligned_end, PTE_P | PTE_W);
    if (rc != 0) {
        return rc;
    }
    rc = paging_map_4k_range(bctx->pts, PAGING_UACCESS_PHYS_START,
                             PAGING_UACCESS_PHYS_END, PTE_P | PTE_W);
    if (rc != 0) {
        return rc;
    }
    rc = paging_map_4k_range(bctx->pts, PAGING_USER_PHYS_START,
                             PAGING_USER_PHYS_END, PTE_P | PTE_W | PTE_U);
    if (rc != 0) {
        return rc;
    }

    rc = paging_map_4k_page(bctx->pts, bctx->pd_pa, PTE_P | PTE_W);
    if (rc != 0) {
        return rc;
    }
    for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
        rc = paging_map_4k_page(bctx->pts, bctx->pt_pas[i], PTE_P | PTE_W);
        if (rc != 0) {
            return rc;
        }
    }

    for (uint32_t d = 0U; d < bctx->direct_pt_count; d++) {
        bctx->pd->entries[PAGING_DIRECT_MAP_PD_START + d] =
            pde_make(bctx->direct_pt_pas[d], PDE_P | PDE_W);
        for (uint32_t pt_idx = 0U; pt_idx < PT_ENTRIES; pt_idx++) {
            const paddr_t pa = (d << PD_SHIFT) | (pt_idx << PAGE_SHIFT);
            uint32_t flags = 0U;
            if (paging_expected_direct_pte_state(pa, bctx->total_frames, layout,
                                                 text_aligned_end, rodata_aligned_end,
                                                 kernel_aligned_end, &flags)) {
                bctx->direct_pts[d]->entries[pt_idx] = pte_make(pa, flags);
            }
        }
    }

    return paging_verify_self_maps(bctx, kernel_aligned_end) ? 0 : -EFAULT;
}

static int paging_build_kernel_pd_internal(const struct paging_kernel_layout *layout,
                                           const struct paging_ops *ops,
                                           paddr_t *pd_pa_out,
                                           paddr_t pt_pas_out[PAGING_KERNEL_PT_COUNT])
{
    if (!paging_ops_valid(ops) || (pd_pa_out == NULL)) {
        return -EINVAL;
    }
    *pd_pa_out = 0U;

    paddr_t kernel_aligned_end = 0U;
    int rc = paging_validate_kernel_layout(layout, &kernel_aligned_end);
    if (rc != 0) {
        return rc;
    }

    paddr_t direct_map_limit = 0U;
    uint32_t direct_pt_count = 0U;
    uint32_t total_frames = 0U;
    rc = paging_compute_direct_map_span(&direct_map_limit, &direct_pt_count, &total_frames);
    if (rc != 0) {
        return rc;
    }

    rc = paging_validate_and_reserve_legacy();
    if (rc != 0) {
        return rc;
    }

    struct paging_build_ctx bctx;
    (void)kmemset(&bctx, (struct kmem_fill){.byte = 0U, .len = sizeof(bctx)});
    bctx.direct_pt_count = direct_pt_count;
    bctx.direct_map_limit = direct_map_limit;
    bctx.total_frames = total_frames;

    rc = paging_alloc_structures(&bctx, ops, kernel_aligned_end);
    if (rc != 0) {
        paging_rollback_frames(&bctx, ops);
        return rc;
    }

    rc = paging_populate_tables(&bctx, layout, kernel_aligned_end);
    if (rc != 0) {
        paging_rollback_frames(&bctx, ops);
        return rc;
    }

    if (pt_pas_out != NULL) {
        for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
            pt_pas_out[i] = bctx.pt_pas[i];
        }
    }
    *pd_pa_out = bctx.pd_pa;
    return 0;
}

int paging_build_kernel_pd(const struct paging_kernel_layout *layout,
                           const struct paging_ops *ops,
                           paddr_t *pd_pa_out)
{
    return paging_build_kernel_pd_internal(layout, ops, pd_pa_out, NULL);
}

static paddr_t s_kernel_pd_pa = 0U;
static paddr_t s_kernel_pt_pas[PAGING_KERNEL_PT_COUNT] = {0U};
static paddr_t s_direct_map_limit = 0U;
static uint32_t s_direct_map_pt_count = 0U;
static struct paging_kernel_layout s_kernel_layout = {0};
static bool s_paging_active = false;

static int paging_kernel_alloc_frame(void *ctx, uint8_t role,
                                     uint8_t owner_slot, paddr_t *pa_out)
{
    (void)ctx;
    return pmm_alloc_frame(role, owner_slot, pa_out);
}

static int paging_kernel_free_frame(void *ctx, paddr_t pa,
                                    uint8_t expected_role, uint8_t expected_owner)
{
    (void)ctx;
    return pmm_free_frame(pa, expected_role, expected_owner);
}

/*
 * Private pre-paging physical-frame pointer translation (PMM-MAP-1).
 * Valid only before CR0.PG is enabled, when linear == physical in ring 0.
 */
static void *paging_kernel_phys_to_ptr(void *ctx, paddr_t pa)
{
    (void)ctx;
    if ((hal_read_cr0() & CR0_PG) != 0U) {
        return NULL;
    }
    if (!paddr_is_aligned(pa) || (pa == 0U)) {
        return NULL;
    }
    return (void *)(uintptr_t)pa;
}

/*
 * Private post-activation pointer translation using the active direct physical
 * map (KERNEL_VBASE + pa) for paging structures inside [1 MiB, direct_map_limit).
 */
static void *paging_selfmap_phys_to_ptr(void *ctx, paddr_t pa)
{
    (void)ctx;
    if (!s_paging_active || (s_kernel_pd_pa == 0U) || !paddr_is_aligned(pa)) {
        return NULL;
    }
    return paging_phys_to_virt(pa);
}

int paging_default_ops(struct paging_ops *ops_out)
{
    if (ops_out == NULL) {
        return -EINVAL;
    }
    *ops_out = (struct paging_ops){0};

    if (!s_paging_active || (s_kernel_pd_pa == 0U) || !paging_is_enabled()) {
        return -EPERM;
    }

    ops_out->alloc_frame = paging_kernel_alloc_frame;
    ops_out->free_frame  = paging_kernel_free_frame;
    ops_out->phys_to_ptr = paging_selfmap_phys_to_ptr;
    ops_out->ctx         = NULL;
    return 0;
}

int paging_build_kernel_pd_default(const struct paging_kernel_layout *layout,
                                   paddr_t *pd_pa_out)
{
    if ((hal_read_cr0() & CR0_PG) != 0U) {
        if (pd_pa_out != NULL) {
            *pd_pa_out = 0U;
        }
        return -EPERM;
    }
    const struct paging_ops kernel_ops = {
        .alloc_frame = paging_kernel_alloc_frame,
        .free_frame  = paging_kernel_free_frame,
        .phys_to_ptr = paging_kernel_phys_to_ptr,
        .ctx         = NULL
    };
    const int rc = paging_build_kernel_pd_internal(layout, &kernel_ops,
                                                   pd_pa_out, s_kernel_pt_pas);
    if (rc != 0) {
        for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
            s_kernel_pt_pas[i] = 0U;
        }
    }
    return rc;
}

static bool paging_expected_pte_state(uint32_t va,
                                      paddr_t pd_pa,
                                      const paddr_t pt_pas[PAGING_KERNEL_PT_COUNT],
                                      const struct paging_kernel_layout *layout,
                                      paddr_t text_aligned_end,
                                      paddr_t rodata_aligned_end,
                                      paddr_t kernel_aligned_end,
                                      uint32_t *flags_out)
{
    if ((va >= PAGING_VGA_PHYS_START) && (va < PAGING_VGA_PHYS_END)) {
        *flags_out = PTE_P | PTE_W;
        return true;
    }
    if ((va >= layout->text_start) && (va < text_aligned_end)) {
        *flags_out = PTE_P;
        return true;
    }
    if ((va >= layout->rodata_start) && (va < rodata_aligned_end)) {
        *flags_out = PTE_P;
        return true;
    }
    if ((va >= layout->data_start) && (va < kernel_aligned_end)) {
        *flags_out = PTE_P | PTE_W;
        return true;
    }
    if ((va == pd_pa) || paging_is_tracked(va, pt_pas, PAGING_KERNEL_PT_COUNT)) {
        *flags_out = PTE_P | PTE_W;
        return true;
    }
    if ((va >= PAGING_UACCESS_PHYS_START) && (va < PAGING_UACCESS_PHYS_END)) {
        *flags_out = PTE_P | PTE_W;
        return true;
    }
    if ((va >= PAGING_USER_PHYS_START) && (va < PAGING_USER_PHYS_END)) {
        *flags_out = PTE_P | PTE_W | PTE_U;
        return true;
    }
    *flags_out = 0U;
    return false;
}

static bool paging_frame_owned_by_kernel_pt(paddr_t pa)
{
    return (pmm_frame_state(pa) == PMM_STATE_ALLOCATED) &&
           pmm_frame_has_role(pa, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
}

int paging_verify_invariants(paddr_t pd_pa,
                             const struct paging_kernel_layout *layout,
                             const struct paging_ops *ops)
{
    if ((ops == NULL) || (ops->phys_to_ptr == NULL)) {
        return -EINVAL;
    }

    paddr_t kernel_aligned_end = 0U;
    if (paging_validate_kernel_layout(layout, &kernel_aligned_end) != 0) {
        return -EINVAL;
    }

    paddr_t text_aligned_end = 0U;
    paddr_t rodata_aligned_end = 0U;
    if (page_align_up_checked(layout->text_end, &text_aligned_end) ||
        page_align_up_checked(layout->rodata_end, &rodata_aligned_end)) {
        return -EINVAL;
    }

    if ((pd_pa == 0U) || !paging_frame_addr_allowed(pd_pa, kernel_aligned_end)) {
        return -EINVAL;
    }
    if (!paging_frame_owned_by_kernel_pt(pd_pa)) {
        return -EFAULT;
    }

    const struct page_directory *const pd =
        (const struct page_directory *)ops->phys_to_ptr(ops->ctx, pd_pa);
    if (pd == NULL) {
        return -EFAULT;
    }

    paddr_t pt_pas[PAGING_KERNEL_PT_COUNT] = {0U};
    const struct page_table *pts[PAGING_KERNEL_PT_COUNT] = {NULL};

    for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
        const pde_t pde = pd->entries[i];
        const uint32_t exp_pde_flags = (i == 0U) ? (PDE_P | PDE_W) : (PDE_P | PDE_W | PDE_U);
        if ((pde_flags(pde) & ~PDE_A) != exp_pde_flags) {
            return -EFAULT;
        }

        const paddr_t pt_pa = pde_frame_addr(pde);
        if (!paging_frame_addr_allowed(pt_pa, kernel_aligned_end) ||
            (pt_pa == pd_pa) ||
            paging_is_tracked(pt_pa, pt_pas, i) ||
            !paging_frame_owned_by_kernel_pt(pt_pa)) {
            return -EFAULT;
        }

        pts[i] = (const struct page_table *)ops->phys_to_ptr(ops->ctx, pt_pa);
        if (pts[i] == NULL) {
            return -EFAULT;
        }
        pt_pas[i] = pt_pa;
    }

    paddr_t direct_map_limit = 0U;
    uint32_t direct_pt_count = 0U;
    uint32_t total_frames = 0U;
    if (paging_compute_direct_map_span(&direct_map_limit, &direct_pt_count,
                                       &total_frames) != 0) {
        return -EINVAL;
    }

    for (uint32_t i = PAGING_KERNEL_PT_COUNT; i < PAGING_DIRECT_MAP_PD_START; i++) {
        if (pd->entries[i] != 0U) {
            return -EFAULT;
        }
    }

    paddr_t direct_pt_pas[PAGING_DIRECT_MAP_MAX_PTS] = {0U};
    for (uint32_t d = 0U; d < direct_pt_count; d++) {
        const pde_t pde = pd->entries[PAGING_DIRECT_MAP_PD_START + d];
        if ((pde_flags(pde) & ~PDE_A) != (PDE_P | PDE_W)) {
            return -EFAULT;
        }
        const paddr_t pt_pa = pde_frame_addr(pde);
        if (!paging_direct_pt_addr_allowed(pt_pa, direct_map_limit) ||
            (pt_pa == pd_pa) ||
            paging_is_tracked(pt_pa, pt_pas, PAGING_KERNEL_PT_COUNT) ||
            paging_is_tracked(pt_pa, direct_pt_pas, d) ||
            !paging_frame_owned_by_kernel_pt(pt_pa)) {
            return -EFAULT;
        }
        direct_pt_pas[d] = pt_pa;
    }

    for (uint32_t i = PAGING_DIRECT_MAP_PD_START + direct_pt_count; i < PD_ENTRIES; i++) {
        if (pd->entries[i] != 0U) {
            return -EFAULT;
        }
    }

    for (uint32_t pd_idx = 0U; pd_idx < PAGING_KERNEL_PT_COUNT; pd_idx++) {
        for (uint32_t pt_idx = 0U; pt_idx < PT_ENTRIES; pt_idx++) {
            const uint32_t va = (pd_idx << PD_SHIFT) | (pt_idx << PAGE_SHIFT);
            const pte_t pte = pts[pd_idx]->entries[pt_idx];
            uint32_t exp_flags = 0U;
            const bool mapped = paging_expected_pte_state(
                va, pd_pa, pt_pas, layout,
                text_aligned_end, rodata_aligned_end, kernel_aligned_end,
                &exp_flags);

            if (!mapped) {
                if (pte != 0U) {
                    return -EFAULT;
                }
                continue;
            }

            const uint32_t hw_bits = ((exp_flags & PTE_W) != 0U) ? (PTE_A | PTE_D) : PTE_A;
            if ((pte_frame_addr(pte) != va) || ((pte_flags(pte) & ~hw_bits) != exp_flags)) {
                return -EFAULT;
            }
        }
    }

    for (uint32_t d = 0U; d < direct_pt_count; d++) {
        const struct page_table *const dpt =
            (const struct page_table *)ops->phys_to_ptr(ops->ctx, direct_pt_pas[d]);
        if (dpt == NULL) {
            return -EFAULT;
        }
        for (uint32_t pt_idx = 0U; pt_idx < PT_ENTRIES; pt_idx++) {
            const paddr_t pa = (d << PD_SHIFT) | (pt_idx << PAGE_SHIFT);
            const pte_t pte = dpt->entries[pt_idx];
            uint32_t exp_flags = 0U;
            const bool mapped = paging_expected_direct_pte_state(
                pa, total_frames, layout,
                text_aligned_end, rodata_aligned_end, kernel_aligned_end,
                &exp_flags);

            if (!mapped) {
                if (pte != 0U) {
                    return -EFAULT;
                }
                continue;
            }

            const uint32_t hw_bits = ((exp_flags & PTE_W) != 0U) ? (PTE_A | PTE_D) : PTE_A;
            if ((pte_frame_addr(pte) != pa) || ((pte_flags(pte) & ~hw_bits) != exp_flags)) {
                return -EFAULT;
            }
        }
    }

    return 0;
}

static void paging_verify_hw_registers(paddr_t expected_pd_pa)
{
    const uint32_t cr0 = hal_read_cr0();
    const uint32_t cr3 = hal_read_cr3();
    const uint32_t cr4 = hal_read_cr4();

    if (((cr0 & (CR0_PG | CR0_WP)) != (CR0_PG | CR0_WP)) ||
        ((cr4 & (CR4_PSE | CR4_PAE)) != 0U) ||
        (cr3 != expected_pd_pa)) {
        PANIC("paging: invalid post-activation state CR0=0x%08x CR3=0x%08x CR4=0x%08x (exp CR3=0x%08x)",
              (unsigned int)cr0, (unsigned int)cr3,
              (unsigned int)cr4, (unsigned int)expected_pd_pa);
    }
}

void paging_activate(paddr_t pd_pa, const struct paging_kernel_layout *layout)
{
    paddr_t kernel_aligned_end = 0U;
    if (paging_validate_kernel_layout(layout, &kernel_aligned_end) != 0) {
        PANIC("paging_activate: invalid kernel layout");
    }
    if ((pd_pa == 0U) || !paddr_is_aligned(pd_pa) ||
        !paging_frame_addr_allowed(pd_pa, kernel_aligned_end)) {
        PANIC("paging_activate: invalid pd_pa 0x%08x", (unsigned int)pd_pa);
    }
    if (hal_irqs_enabled()) {
        PANIC("paging_activate: interrupts must be disabled");
    }
    if (s_paging_active || ((hal_read_cr0() & CR0_PG) != 0U)) {
        PANIC("paging_activate: paging already active");
    }

    paddr_t direct_limit = 0U;
    uint32_t direct_pts = 0U;
    if (paging_compute_direct_map_span(&direct_limit, &direct_pts, NULL) != 0) {
        PANIC("paging_activate: invalid direct map span");
    }

    if (paging_enable_asm(pd_pa) != 0) {
        PANIC("paging_enable_asm failed (CR0=0x%08x CR3=0x%08x CR4=0x%08x pd=0x%08x)",
              (unsigned int)hal_read_cr0(), (unsigned int)hal_read_cr3(),
              (unsigned int)hal_read_cr4(), (unsigned int)pd_pa);
    }

    paging_verify_hw_registers(pd_pa);
    s_kernel_pd_pa = pd_pa;
    s_direct_map_limit = direct_limit;
    s_direct_map_pt_count = direct_pts;
    s_kernel_layout = *layout;
    s_paging_active = true;
}

void paging_check_invariants(void)
{
    if (!s_paging_active || (s_kernel_pd_pa == 0U)) {
        PANIC("paging_check_invariants: paging not active");
    }

    paging_verify_hw_registers(s_kernel_pd_pa);

    const struct paging_ops selfmap_ops = {
        .alloc_frame = NULL,
        .free_frame  = NULL,
        .phys_to_ptr = paging_selfmap_phys_to_ptr,
        .ctx         = NULL
    };
    const int rc = paging_verify_invariants(s_kernel_pd_pa, &s_kernel_layout, &selfmap_ops);
    if (rc != 0) {
        PANIC("paging_check_invariants: invariant failure (rc=%d)", rc);
    }
}

void paging_init(const struct paging_kernel_layout *layout)
{
    if (s_paging_active || ((hal_read_cr0() & CR0_PG) != 0U)) {
        PANIC("paging_init: paging already initialized");
    }

    paddr_t pd_pa = 0U;
    const int rc = paging_build_kernel_pd_default(layout, &pd_pa);
    if (rc != 0) {
        PANIC("paging_init: builder failed (rc=%d)", rc);
    }

    paging_activate(pd_pa, layout);
    paging_check_invariants();
}

bool paging_is_enabled(void)
{
    return (hal_read_cr0() & CR0_PG) != 0U;
}

paddr_t paging_kernel_pd_phys(void)
{
    return s_kernel_pd_pa;
}

paddr_t paging_direct_map_limit(void)
{
    return s_direct_map_limit;
}

uint32_t paging_direct_map_pt_count(void)
{
    return s_direct_map_pt_count;
}

void *paging_phys_to_virt(paddr_t pa)
{
    if (!s_paging_active || (s_kernel_pd_pa == 0U) ||
        (s_direct_map_pt_count == 0U) || !paging_is_enabled()) {
        return NULL;
    }
    if ((pa < PAGING_KERNEL_PHYS_BASE) || (pa >= s_direct_map_limit)) {
        return NULL;
    }

    const uint32_t virt = KERNEL_VBASE + pa;
    const uint32_t pd_idx = va_pd_index(virt);
    const uint32_t pt_idx = va_pt_index(virt);
    if ((pd_idx < PAGING_DIRECT_MAP_PD_START) ||
        (pd_idx >= (PAGING_DIRECT_MAP_PD_START + s_direct_map_pt_count))) {
        return NULL;
    }

    const struct page_directory *const pd =
        (const struct page_directory *)(uintptr_t)(KERNEL_VBASE + s_kernel_pd_pa);
    const pde_t pde = pd->entries[pd_idx];
    if (((pde & PDE_P) == 0U) || ((pde & PDE_PS) != 0U)) {
        return NULL;
    }

    const paddr_t pt_pa = pde_frame_addr(pde);
    if ((pt_pa < PAGING_KERNEL_PHYS_BASE) || (pt_pa >= s_direct_map_limit)) {
        return NULL;
    }

    const struct page_table *const pt =
        (const struct page_table *)(uintptr_t)(KERNEL_VBASE + pt_pa);
    const pte_t pte = pt->entries[pt_idx];
    if (((pte & PTE_P) == 0U) || (pte_frame_addr(pte) != page_align_down(pa))) {
        return NULL;
    }

    return (void *)(uintptr_t)virt;
}

#ifdef TEST_BUILD
extern uint8_t wp_probe_page[];

void paging_test_reset_state(void)
{
    s_kernel_pd_pa = 0U;
    for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
        s_kernel_pt_pas[i] = 0U;
    }
    s_direct_map_limit = 0U;
    s_direct_map_pt_count = 0U;
    s_kernel_layout = (struct paging_kernel_layout){0};
    s_paging_active = false;
}

bool paging_test_va_allowed(uint32_t va)
{
    if (!va_is_aligned(va)) {
        return false;
    }

    const uintptr_t wp_addr = (uintptr_t)wp_probe_page;
    if ((wp_addr <= UINT32_MAX) && ((uint32_t)wp_addr == va)) {
        return true;
    }

    for (uint32_t slot = 1U; slot < MAX_PROCS; slot++) {
        const uint32_t allowed = USER_BASE + ((slot - 1U) * USER_SIZE) + PAGING_TEST_USER_FAULT_OFFSET;
        if (va == allowed) {
            return true;
        }
    }
    return false;
}

static int paging_test_resolve_pte_ptr(uint32_t va, volatile pte_t **pte_ptr_out)
{
    if (pte_ptr_out == NULL) {
        return -EINVAL;
    }
    *pte_ptr_out = NULL;

    if (!paging_test_va_allowed(va)) {
        return -EPERM;
    }
    if (!paging_is_enabled() || !s_paging_active || (s_kernel_pd_pa == 0U)) {
        return -EPERM;
    }
    if (va >= PAGING_IDENTITY_LIMIT) {
        return -EINVAL;
    }

    const struct page_directory *const pd =
        (const struct page_directory *)(uintptr_t)s_kernel_pd_pa;
    const pde_t pde = pd->entries[va_pd_index(va)];
    if (((pde & PDE_P) == 0U) || ((pde & PDE_PS) != 0U)) {
        return -ENOENT;
    }

    const paddr_t pt_pa = pde_frame_addr(pde);
    if ((pt_pa == 0U) || (pt_pa >= PAGING_UACCESS_PHYS_START)) {
        return -EFAULT;
    }

    struct page_table *const pt = (struct page_table *)(uintptr_t)pt_pa;
    *pte_ptr_out = &pt->entries[va_pt_index(va)];
    return 0;
}

int paging_test_read_pte(uint32_t va, pte_t *pte_out)
{
    if (pte_out == NULL) {
        return -EINVAL;
    }
    *pte_out = 0U;

    volatile pte_t *pte_ptr = NULL;
    const int rc = paging_test_resolve_pte_ptr(va, &pte_ptr);
    if (rc != 0) {
        return rc;
    }

    *pte_out = *pte_ptr;
    return 0;
}

int paging_test_modify_pte(uint32_t va, uint32_t clear_flags, uint32_t set_flags,
                           pte_t *old_pte_out, pte_t *new_pte_out)
{
    if (((clear_flags & ~PAGE_OFFSET_MASK) != 0U) ||
        ((set_flags & ~PAGE_OFFSET_MASK) != 0U)) {
        return -EINVAL;
    }

    volatile pte_t *pte_ptr = NULL;
    const int rc = paging_test_resolve_pte_ptr(va, &pte_ptr);
    if (rc != 0) {
        return rc;
    }

    const pte_t old_pte = *pte_ptr;
    const pte_t new_pte = (old_pte & ~clear_flags) | set_flags;
    *pte_ptr = new_pte;
    hal_invlpg(va);

    const pte_t readback = *pte_ptr;
    if (old_pte_out != NULL) {
        *old_pte_out = old_pte;
    }
    if (new_pte_out != NULL) {
        *new_pte_out = readback;
    }
    /* cppcheck-suppress knownConditionTrueFalse */
    return (readback == new_pte) ? 0 : -EIO;
}

int paging_test_restore_pte(uint32_t va, pte_t orig_pte)
{
    if ((pte_frame_addr(orig_pte) != va) || ((orig_pte & PTE_P) == 0U)) {
        return -EINVAL;
    }

    volatile pte_t *pte_ptr = NULL;
    const int rc = paging_test_resolve_pte_ptr(va, &pte_ptr);
    if (rc != 0) {
        return rc;
    }

    *pte_ptr = orig_pte;
    hal_invlpg(va);

    const pte_t readback = *pte_ptr;
    /* cppcheck-suppress knownConditionTrueFalse */
    return (readback == orig_pte) ? 0 : -EIO;
}
#endif

int paging_lookup(paddr_t pd_pa, uint32_t va,
                  const struct paging_ops *ops,
                  pde_t *pde_out, pte_t *pte_out)
{
    if (pde_out != NULL) {
        *pde_out = 0U;
    }
    if (pte_out != NULL) {
        *pte_out = 0U;
    }
    if ((ops == NULL) || (ops->phys_to_ptr == NULL) ||
        !paddr_is_aligned(pd_pa) || (pd_pa == 0U)) {
        return -EINVAL;
    }

    const struct page_directory *const pd =
        (const struct page_directory *)ops->phys_to_ptr(ops->ctx, pd_pa);
    if (pd == NULL) {
        return -EFAULT;
    }

    const pde_t pde = pd->entries[va_pd_index(va)];
    if (pde_out != NULL) {
        *pde_out = pde;
    }
    if ((pde & PDE_P) == 0U) {
        return -ENOENT;
    }
    if ((pde & PDE_PS) != 0U) {
        return -EINVAL;
    }

    const struct page_table *const pt =
        (const struct page_table *)ops->phys_to_ptr(ops->ctx, pde_frame_addr(pde));
    if (pt == NULL) {
        return -EFAULT;
    }

    const pte_t pte = pt->entries[va_pt_index(va)];
    if (pte_out != NULL) {
        *pte_out = pte;
    }
    if ((pte & PTE_P) == 0U) {
        return -ENOENT;
    }
    return 0;
}

int paging_destroy_kernel_pd(paddr_t pd_pa, const struct paging_ops *ops)
{
    if (!paging_ops_valid(ops) || !paddr_is_aligned(pd_pa) || (pd_pa == 0U)) {
        return -EINVAL;
    }

    const struct page_directory *const pd =
        (const struct page_directory *)ops->phys_to_ptr(ops->ctx, pd_pa);
    if (pd == NULL) {
        return -EFAULT;
    }

    paddr_t pt_pas[PAGING_KERNEL_PT_COUNT] = {0U};
    for (uint32_t i = 0U; i < PAGING_KERNEL_PT_COUNT; i++) {
        const pde_t pde = pd->entries[i];
        if (((pde & PDE_P) == 0U) || ((pde & PDE_PS) != 0U)) {
            return -EINVAL;
        }
        pt_pas[i] = pde_frame_addr(pde);
    }

    paddr_t direct_pt_pas[PAGING_DIRECT_MAP_MAX_PTS] = {0U};
    uint32_t direct_count = 0U;
    for (uint32_t i = PAGING_DIRECT_MAP_PD_START; i < PD_ENTRIES; i++) {
        const pde_t pde = pd->entries[i];
        if ((pde & PDE_P) == 0U) {
            continue;
        }
        if ((pde & PDE_PS) != 0U) {
            return -EINVAL;
        }
        if (direct_count >= PAGING_DIRECT_MAP_MAX_PTS) {
            return -EINVAL;
        }
        direct_pt_pas[direct_count++] = pde_frame_addr(pde);
    }

    for (uint32_t i = direct_count; i > 0U; i--) {
        const int rc = ops->free_frame(ops->ctx, direct_pt_pas[i - 1U],
                                       FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
        if (rc != 0) {
            return rc;
        }
    }

    for (uint32_t i = PAGING_KERNEL_PT_COUNT; i > 0U; i--) {
        const int rc = ops->free_frame(ops->ctx, pt_pas[i - 1U],
                                       FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
        if (rc != 0) {
            return rc;
        }
    }
    return ops->free_frame(ops->ctx, pd_pa, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL);
}
