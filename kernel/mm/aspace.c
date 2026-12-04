/*
 * MyOS Per-Process Virtual Address-Space Manager Implementation (Exp 13 M3.2)
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 4.3 (32-Bit Paging),
 *      Tables 4-4 and 4-6.
 */

#include "mm/aspace.h"
#include "arch/hal.h"
#include "core/pcb.h"
#include "ksafe.h"
#include "kstring.h"
#include "mm/pmm.h"
#include "user.h"
#include <myos/errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ASPACE_PDE_FLAGS_MASK   (PDE_P | PDE_W | PDE_U | PDE_PWT | PDE_PCD | PDE_PS | PDE_G)
#define ASPACE_PTE_FLAGS_MASK   (PTE_P | PTE_W | PTE_U | PTE_PWT | PTE_PCD | PTE_PAT | PTE_G)

static uint32_t s_live_slot_mask = 0U;

struct aspace_alloc_state {
    uint8_t owner_slot;
    bool    slot_acquired;
    paddr_t pd_pa;
    struct page_directory *pd;
    paddr_t user_pt_pa;
    struct page_table *user_pt;
    uint32_t data_count;
    paddr_t data_pas[ASPACE_USER_PT_PAGES];
    bool    data_mapped[ASPACE_USER_PT_PAGES];
};

static bool aspace_slot_valid(uint8_t slot)
{
    return (slot >= 1U) && (slot < MAX_PROCS);
}

static bool aspace_ops_valid(const struct paging_ops *ops)
{
    return (ops != NULL) &&
           (ops->alloc_frame != NULL) &&
           (ops->free_frame != NULL) &&
           (ops->phys_to_ptr != NULL);
}

static int aspace_slot_try_acquire(uint8_t slot)
{
    if (!aspace_slot_valid(slot)) {
        return -EINVAL;
    }
    const uint32_t irq_flags = hal_irq_save();
    const uint32_t bit = 1U << slot;
    if ((s_live_slot_mask & bit) != 0U) {
        hal_irq_restore(irq_flags);
        return -EBUSY;
    }
    s_live_slot_mask |= bit;
    hal_irq_restore(irq_flags);
    return 0;
}

static void aspace_slot_release(uint8_t slot)
{
    if (!aspace_slot_valid(slot)) {
        return;
    }
    const uint32_t irq_flags = hal_irq_save();
    s_live_slot_mask &= ~(1U << slot);
    hal_irq_restore(irq_flags);
}

static bool aspace_slot_is_live(uint8_t slot)
{
    if (!aspace_slot_valid(slot)) {
        return false;
    }
    const uint32_t irq_flags = hal_irq_save();
    const bool live = (s_live_slot_mask & (1U << slot)) != 0U;
    hal_irq_restore(irq_flags);
    return live;
}

static bool aspace_pa_in_array(paddr_t pa, const paddr_t *arr, uint32_t count)
{
    for (uint32_t i = 0U; i < count; i++) {
        if (arr[i] == pa) {
            return true;
        }
    }
    return false;
}

static bool aspace_kernel_pde_valid(pde_t pde, paddr_t *pt_pa_out)
{
    if ((pde_flags(pde) & (ASPACE_PDE_FLAGS_MASK & ~PDE_A)) != (PDE_P | PDE_W)) {
        return false;
    }
    if ((pde & ~PAGE_FRAME_MASK & ~(PDE_P | PDE_W | PDE_A)) != 0U) {
        return false;
    }
    const paddr_t pt_pa = pde_frame_addr(pde);
    if ((pt_pa == 0U) || !pmm_frame_has_role(pt_pa, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL)) {
        return false;
    }
    if (pt_pa_out != NULL) {
        *pt_pa_out = pt_pa;
    }
    return true;
}

static int aspace_validate_and_copy_kernel_pdes(struct page_directory *user_pd,
                                                const struct page_directory *kernel_pd,
                                                uint32_t *direct_count_out)
{
    paddr_t pt0_pa = 0U;
    if (!aspace_kernel_pde_valid(kernel_pd->entries[0], &pt0_pa)) {
        return -EFAULT;
    }
    if (user_pd != NULL) {
        user_pd->entries[0] = pde_make(pt0_pa, PDE_P | PDE_W);
    }

    for (uint32_t i = PAGING_KERNEL_PT_COUNT; i < PAGING_DIRECT_MAP_PD_START; i++) {
        if (kernel_pd->entries[i] != 0U) {
            return -EFAULT;
        }
    }

    uint32_t direct_count = 0U;
    bool ended = false;
    for (uint32_t d = 0U; d < PAGING_DIRECT_MAP_MAX_PTS; d++) {
        const pde_t kpde = kernel_pd->entries[PAGING_DIRECT_MAP_PD_START + d];
        if (kpde == 0U) {
            ended = true;
            continue;
        }
        if (ended) {
            return -EFAULT;
        }
        paddr_t dpt_pa = 0U;
        if (!aspace_kernel_pde_valid(kpde, &dpt_pa)) {
            return -EFAULT;
        }
        if (user_pd != NULL) {
            user_pd->entries[PAGING_DIRECT_MAP_PD_START + d] = pde_make(dpt_pa, PDE_P | PDE_W);
        }
        direct_count++;
    }

    for (uint32_t i = PAGING_DIRECT_MAP_PD_START + PAGING_DIRECT_MAP_MAX_PTS; i < PD_ENTRIES; i++) {
        if (kernel_pd->entries[i] != 0U) {
            return -EFAULT;
        }
    }

    if (direct_count == 0U) {
        return -EFAULT;
    }
    if (direct_count_out != NULL) {
        *direct_count_out = direct_count;
    }
    return 0;
}

static void aspace_rollback_alloc(struct aspace_alloc_state *st,
                                  const struct paging_ops *ops)
{
    for (uint32_t i = st->data_count; i > 0U; i--) {
        const uint32_t idx = i - 1U;
        const paddr_t pa = st->data_pas[idx];
        if (st->user_pt != NULL) {
            st->user_pt->entries[ASPACE_USER_PT_FIRST + idx] = 0U;
        }
        if (st->data_mapped[idx]) {
            pmm_frame_clear_user_mapped(pa, st->owner_slot);
            st->data_mapped[idx] = false;
        }
        if (pa != 0U) {
            (void)ops->free_frame(ops->ctx, pa, FRAME_ROLE_USER_DATA, st->owner_slot);
            st->data_pas[idx] = 0U;
        }
    }
    st->data_count = 0U;

    if (st->pd != NULL) {
        st->pd->entries[ASPACE_USER_PD_INDEX] = 0U;
    }
    if (st->user_pt_pa != 0U) {
        (void)ops->free_frame(ops->ctx, st->user_pt_pa, FRAME_ROLE_USER_PT, st->owner_slot);
        st->user_pt_pa = 0U;
        st->user_pt = NULL;
    }
    if (st->pd_pa != 0U) {
        (void)ops->free_frame(ops->ctx, st->pd_pa, FRAME_ROLE_USER_PD, st->owner_slot);
        st->pd_pa = 0U;
        st->pd = NULL;
    }
    if (st->slot_acquired) {
        aspace_slot_release(st->owner_slot);
        st->slot_acquired = false;
    }
}

static int aspace_alloc_one_frame(struct aspace_alloc_state *st,
                                  const struct paging_ops *ops,
                                  uint8_t role,
                                  paddr_t *pa_out,
                                  void **ptr_out)
{
    paddr_t pa = 0U;
    const int rc = ops->alloc_frame(ops->ctx, role, st->owner_slot, &pa);
    if (rc != 0) {
        return rc;
    }
    if ((pa == 0U) || !paddr_is_aligned(pa) ||
        (pa == st->pd_pa) || (pa == st->user_pt_pa) ||
        aspace_pa_in_array(pa, st->data_pas, st->data_count)) {
        return -EINVAL;
    }
    if (!pmm_frame_has_role(pa, role, st->owner_slot)) {
        return -EFAULT;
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

static int aspace_verify_shared_pdes(const struct page_directory *user_pd,
                                     const struct page_directory *kernel_pd)
{
    paddr_t kpt0_pa = 0U;
    if (!aspace_kernel_pde_valid(kernel_pd->entries[0], &kpt0_pa)) {
        return -EFAULT;
    }
    const pde_t upde0 = user_pd->entries[0];
    if (((pde_flags(upde0) & ~PDE_A) != (PDE_P | PDE_W)) ||
        (pde_frame_addr(upde0) != kpt0_pa)) {
        return -EFAULT;
    }

    for (uint32_t i = 2U; i < PAGING_DIRECT_MAP_PD_START; i++) {
        if (user_pd->entries[i] != 0U) {
            return -EFAULT;
        }
    }

    uint32_t direct_count = 0U;
    const int krc = aspace_validate_and_copy_kernel_pdes(NULL, kernel_pd, &direct_count);
    if (krc != 0) {
        return krc;
    }

    for (uint32_t d = 0U; d < direct_count; d++) {
        const pde_t kpde = kernel_pd->entries[PAGING_DIRECT_MAP_PD_START + d];
        const pde_t upde = user_pd->entries[PAGING_DIRECT_MAP_PD_START + d];
        if (((pde_flags(upde) & ~PDE_A) != (PDE_P | PDE_W)) ||
            (pde_frame_addr(upde) != pde_frame_addr(kpde))) {
            return -EFAULT;
        }
    }
    for (uint32_t i = PAGING_DIRECT_MAP_PD_START + direct_count; i < PD_ENTRIES; i++) {
        if (user_pd->entries[i] != 0U) {
            return -EFAULT;
        }
    }
    return 0;
}

static int aspace_verify_user_pt(const struct proc_aspace *as,
                                 const struct page_table *pt,
                                 paddr_t data_pas_out[ASPACE_USER_PT_PAGES])
{
    if (pt->entries[0] != 0U) {
        return -EFAULT;
    }
    for (uint32_t i = ASPACE_USER_PT_FIRST + ASPACE_USER_PT_PAGES; i < PT_ENTRIES; i++) {
        if (pt->entries[i] != 0U) {
            return -EFAULT;
        }
    }

    for (uint32_t idx = 0U; idx < ASPACE_USER_PT_PAGES; idx++) {
        const pte_t pte = pt->entries[ASPACE_USER_PT_FIRST + idx];
        if ((pte_flags(pte) & ~(PTE_A | PTE_D)) != (PTE_P | PTE_W | PTE_U)) {
            return -EFAULT;
        }
        const paddr_t pa = pte_frame_addr(pte);
        if ((pa == 0U) || (pa == as->pd_pa) || (pa == as->user_pt_pa) ||
            aspace_pa_in_array(pa, data_pas_out, idx) ||
            !pmm_frame_is_user_mapped(pa, as->owner_slot)) {
            return -EFAULT;
        }
        data_pas_out[idx] = pa;
    }
    return 0;
}

int aspace_verify_invariants(const struct proc_aspace *as,
                             paddr_t kernel_pd_pa,
                             const struct paging_ops *ops)
{
    if ((as == NULL) || (ops == NULL) || (ops->phys_to_ptr == NULL) ||
        (kernel_pd_pa == 0U) || !paddr_is_aligned(kernel_pd_pa)) {
        return -EINVAL;
    }
    if (!as->valid || !aspace_slot_valid(as->owner_slot) ||
        (as->pd_pa == 0U) || !paddr_is_aligned(as->pd_pa) ||
        (as->user_pt_pa == 0U) || !paddr_is_aligned(as->user_pt_pa) ||
        (as->pd_pa == kernel_pd_pa) || (as->pd_pa == as->user_pt_pa) ||
        (as->user_base != ASPACE_USER_BASE) || (as->user_size != ASPACE_USER_SIZE) ||
        (as->mapped_pages != ASPACE_USER_PT_PAGES)) {
        return -EINVAL;
    }
    if (!aspace_slot_is_live(as->owner_slot) ||
        !pmm_frame_has_role(as->pd_pa, FRAME_ROLE_USER_PD, as->owner_slot) ||
        !pmm_frame_has_role(as->user_pt_pa, FRAME_ROLE_USER_PT, as->owner_slot)) {
        return -EFAULT;
    }

    const struct page_directory *const kernel_pd =
        (const struct page_directory *)ops->phys_to_ptr(ops->ctx, kernel_pd_pa);
    const struct page_directory *const user_pd =
        (const struct page_directory *)ops->phys_to_ptr(ops->ctx, as->pd_pa);
    const struct page_table *const user_pt =
        (const struct page_table *)ops->phys_to_ptr(ops->ctx, as->user_pt_pa);
    if ((kernel_pd == NULL) || (user_pd == NULL) || (user_pt == NULL)) {
        return -EFAULT;
    }

    const int shared_rc = aspace_verify_shared_pdes(user_pd, kernel_pd);
    if (shared_rc != 0) {
        return shared_rc;
    }

    const pde_t pde1 = user_pd->entries[ASPACE_USER_PD_INDEX];
    if (((pde_flags(pde1) & ~PDE_A) != (PDE_P | PDE_W | PDE_U)) ||
        (pde_frame_addr(pde1) != as->user_pt_pa)) {
        return -EFAULT;
    }

    paddr_t data_pas[ASPACE_USER_PT_PAGES] = {0U};
    return aspace_verify_user_pt(as, user_pt, data_pas);
}

int aspace_create(struct proc_aspace *as,
                  uint8_t owner_slot,
                  paddr_t kernel_pd_pa,
                  const struct paging_ops *ops)
{
    if ((as == NULL) || !aspace_slot_valid(owner_slot) ||
        (kernel_pd_pa == 0U) || !paddr_is_aligned(kernel_pd_pa) ||
        !aspace_ops_valid(ops)) {
        return -EINVAL;
    }

    (void)kmemset(as, (struct kmem_fill){.byte = 0U, .len = sizeof(*as)});

    struct aspace_alloc_state st;
    (void)kmemset(&st, (struct kmem_fill){.byte = 0U, .len = sizeof(st)});
    st.owner_slot = owner_slot;

    int rc = aspace_slot_try_acquire(owner_slot);
    if (rc != 0) {
        return rc;
    }
    st.slot_acquired = true;

    void *pd_ptr = NULL;
    rc = aspace_alloc_one_frame(&st, ops, FRAME_ROLE_USER_PD, &st.pd_pa, &pd_ptr);
    if (rc != 0) {
        aspace_rollback_alloc(&st, ops);
        return rc;
    }
    st.pd = (struct page_directory *)pd_ptr;
    if (st.pd_pa == kernel_pd_pa) {
        aspace_rollback_alloc(&st, ops);
        return -EFAULT;
    }

    const struct page_directory *const kernel_pd =
        (const struct page_directory *)ops->phys_to_ptr(ops->ctx, kernel_pd_pa);
    if (kernel_pd == NULL) {
        aspace_rollback_alloc(&st, ops);
        return -EFAULT;
    }

    rc = aspace_validate_and_copy_kernel_pdes(st.pd, kernel_pd, NULL);
    if (rc != 0) {
        aspace_rollback_alloc(&st, ops);
        return rc;
    }

    void *pt_ptr = NULL;
    rc = aspace_alloc_one_frame(&st, ops, FRAME_ROLE_USER_PT, &st.user_pt_pa, &pt_ptr);
    if (rc != 0) {
        aspace_rollback_alloc(&st, ops);
        return rc;
    }
    st.user_pt = (struct page_table *)pt_ptr;
    st.pd->entries[ASPACE_USER_PD_INDEX] = pde_make(st.user_pt_pa, PDE_P | PDE_W | PDE_U);

    for (uint32_t i = 0U; i < ASPACE_USER_PT_PAGES; i++) {
        void *data_ptr = NULL;
        paddr_t data_pa = 0U;
        rc = aspace_alloc_one_frame(&st, ops, FRAME_ROLE_USER_DATA, &data_pa, &data_ptr);
        if (rc != 0) {
            if (data_pa != 0U) {
                (void)ops->free_frame(ops->ctx, data_pa, FRAME_ROLE_USER_DATA, owner_slot);
            }
            aspace_rollback_alloc(&st, ops);
            return rc;
        }
        st.data_pas[st.data_count] = data_pa;
        st.data_count++;
        st.user_pt->entries[ASPACE_USER_PT_FIRST + i] = pte_make(data_pa, PTE_P | PTE_W | PTE_U);
        pmm_frame_mark_user_mapped(data_pa, owner_slot);
        st.data_mapped[i] = true;
    }

    as->pd_pa = st.pd_pa;
    as->user_pt_pa = st.user_pt_pa;
    as->user_base = ASPACE_USER_BASE;
    as->user_size = ASPACE_USER_SIZE;
    as->entry_offset = USER_CODE_OFFSET;
    as->initial_user_esp = USER_STACK_TOP;
    as->mapped_pages = ASPACE_USER_PT_PAGES;
    as->owner_slot = owner_slot;
    as->valid = true;

    rc = aspace_verify_invariants(as, kernel_pd_pa, ops);
    if (rc != 0) {
        (void)kmemset(as, (struct kmem_fill){.byte = 0U, .len = sizeof(*as)});
        aspace_rollback_alloc(&st, ops);
        return rc;
    }
    return 0;
}

int aspace_destroy(struct proc_aspace *as,
                   paddr_t kernel_pd_pa,
                   const struct paging_ops *ops)
{
    if ((as == NULL) || (kernel_pd_pa == 0U) || !paddr_is_aligned(kernel_pd_pa) ||
        (ops == NULL) || (ops->free_frame == NULL) || (ops->phys_to_ptr == NULL)) {
        return -EINVAL;
    }
    if (!as->valid || !aspace_slot_valid(as->owner_slot) ||
        (as->pd_pa == 0U) || !paddr_is_aligned(as->pd_pa) ||
        (as->user_pt_pa == 0U) || !paddr_is_aligned(as->user_pt_pa) ||
        (as->user_base != ASPACE_USER_BASE) || (as->user_size != ASPACE_USER_SIZE) ||
        (as->mapped_pages != ASPACE_USER_PT_PAGES)) {
        return -EINVAL;
    }
    if (as->pd_pa == kernel_pd_pa) {
        return -EPERM;
    }
    if (paging_is_enabled() && (hal_read_cr3() == as->pd_pa)) {
        return -EBUSY;
    }
    if (!aspace_slot_is_live(as->owner_slot) ||
        !pmm_frame_has_role(as->pd_pa, FRAME_ROLE_USER_PD, as->owner_slot) ||
        !pmm_frame_has_role(as->user_pt_pa, FRAME_ROLE_USER_PT, as->owner_slot)) {
        return -EFAULT;
    }

    struct page_directory *const pd =
        (struct page_directory *)ops->phys_to_ptr(ops->ctx, as->pd_pa);
    struct page_table *const pt =
        (struct page_table *)ops->phys_to_ptr(ops->ctx, as->user_pt_pa);
    if ((pd == NULL) || (pt == NULL)) {
        return -EFAULT;
    }

    const pde_t pde1 = pd->entries[ASPACE_USER_PD_INDEX];
    if (((pde_flags(pde1) & ~PDE_A) != (PDE_P | PDE_W | PDE_U)) ||
        (pde_frame_addr(pde1) != as->user_pt_pa)) {
        return -EFAULT;
    }

    paddr_t data_pas[ASPACE_USER_PT_PAGES] = {0U};
    const int pt_rc = aspace_verify_user_pt(as, pt, data_pas);
    if (pt_rc != 0) {
        return pt_rc;
    }

    /* Preflight complete: release all mappings, metadata, and frames atomically. */
    const uint8_t slot = as->owner_slot;
    const paddr_t pd_pa = as->pd_pa;
    const paddr_t pt_pa = as->user_pt_pa;

    for (uint32_t i = ASPACE_USER_PT_PAGES; i > 0U; i--) {
        const uint32_t idx = i - 1U;
        pt->entries[ASPACE_USER_PT_FIRST + idx] = 0U;
        pmm_frame_clear_user_mapped(data_pas[idx], slot);
        (void)ops->free_frame(ops->ctx, data_pas[idx], FRAME_ROLE_USER_DATA, slot);
    }

    pd->entries[ASPACE_USER_PD_INDEX] = 0U;
    (void)ops->free_frame(ops->ctx, pt_pa, FRAME_ROLE_USER_PT, slot);

    pd->entries[0] = 0U;
    for (uint32_t i = PAGING_DIRECT_MAP_PD_START; i < PD_ENTRIES; i++) {
        pd->entries[i] = 0U;
    }
    (void)ops->free_frame(ops->ctx, pd_pa, FRAME_ROLE_USER_PD, slot);

    (void)kmemset(as, (struct kmem_fill){.byte = 0U, .len = sizeof(*as)});
    aspace_slot_release(slot);
    return 0;
}

int aspace_clone(struct proc_aspace *dst,
                 const struct proc_aspace *src,
                 uint8_t dst_slot,
                 paddr_t kernel_pd_pa,
                 const struct paging_ops *ops)
{
    if ((dst == NULL) || (src == NULL) || (dst == src) ||
        !aspace_slot_valid(dst_slot) || !aspace_ops_valid(ops)) {
        return -EINVAL;
    }

    int rc = aspace_verify_invariants(src, kernel_pd_pa, ops);
    if (rc != 0) {
        return rc;
    }
    if (dst_slot == src->owner_slot) {
        return -EBUSY;
    }

    rc = aspace_create(dst, dst_slot, kernel_pd_pa, ops);
    if (rc != 0) {
        return rc;
    }

    const struct page_table *const src_pt =
        (const struct page_table *)ops->phys_to_ptr(ops->ctx, src->user_pt_pa);
    const struct page_table *const dst_pt =
        (const struct page_table *)ops->phys_to_ptr(ops->ctx, dst->user_pt_pa);
    if ((src_pt == NULL) || (dst_pt == NULL)) {
        (void)aspace_destroy(dst, kernel_pd_pa, ops);
        return -EFAULT;
    }

    for (uint32_t i = 0U; i < ASPACE_USER_PT_PAGES; i++) {
        const paddr_t src_pa = pte_frame_addr(src_pt->entries[ASPACE_USER_PT_FIRST + i]);
        const paddr_t dst_pa = pte_frame_addr(dst_pt->entries[ASPACE_USER_PT_FIRST + i]);
        const void *const src_ptr = ops->phys_to_ptr(ops->ctx, src_pa);
        void *const dst_ptr = ops->phys_to_ptr(ops->ctx, dst_pa);
        if ((src_ptr == NULL) || (dst_ptr == NULL) ||
            (kmemcpy_checked(dst_ptr, PAGE_SIZE, src_ptr, PAGE_SIZE) != KSAFE_OK)) {
            (void)aspace_destroy(dst, kernel_pd_pa, ops);
            return -EFAULT;
        }
    }

    dst->entry_offset = src->entry_offset;
    dst->initial_user_esp = src->initial_user_esp;
    return 0;
}

int aspace_load_image(struct proc_aspace *as,
                      const struct user_image *img,
                      const struct paging_ops *ops)
{
    if ((as == NULL) || (img == NULL) || (img->data == NULL) ||
        (ops == NULL) || (ops->phys_to_ptr == NULL)) {
        return -EINVAL;
    }
    if ((img->size == 0U) || (img->size > USER_MAX_IMAGE) ||
        (img->entry_offset >= img->size)) {
        return -EINVAL;
    }

    size_t img_end = 0U;
    uint32_t entry_eip = 0U;
    if (ksafe_add_size((size_t)USER_CODE_OFFSET, img->size, &img_end) ||
        (img_end > (size_t)USER_SIZE) ||
        ksafe_add_u32(USER_CODE_OFFSET, img->entry_offset, &entry_eip) ||
        (entry_eip >= USER_SIZE)) {
        return -EINVAL;
    }

    if (!as->valid || !aspace_slot_valid(as->owner_slot) ||
        (as->pd_pa == 0U) || !paddr_is_aligned(as->pd_pa) ||
        (as->user_pt_pa == 0U) || !paddr_is_aligned(as->user_pt_pa) ||
        (as->user_base != ASPACE_USER_BASE) || (as->user_size != ASPACE_USER_SIZE) ||
        (as->mapped_pages != ASPACE_USER_PT_PAGES) ||
        !aspace_slot_is_live(as->owner_slot) ||
        !pmm_frame_has_role(as->pd_pa, FRAME_ROLE_USER_PD, as->owner_slot) ||
        !pmm_frame_has_role(as->user_pt_pa, FRAME_ROLE_USER_PT, as->owner_slot)) {
        return -EINVAL;
    }

    const struct page_table *const pt =
        (const struct page_table *)ops->phys_to_ptr(ops->ctx, as->user_pt_pa);
    if (pt == NULL) {
        return -EFAULT;
    }

    paddr_t data_pas[ASPACE_USER_PT_PAGES] = {0U};
    const int pt_rc = aspace_verify_user_pt(as, pt, data_pas);
    if (pt_rc != 0) {
        return pt_rc;
    }

    void *page_ptrs[ASPACE_USER_PT_PAGES] = {NULL};
    for (uint32_t i = 0U; i < ASPACE_USER_PT_PAGES; i++) {
        page_ptrs[i] = ops->phys_to_ptr(ops->ctx, data_pas[i]);
        if (page_ptrs[i] == NULL) {
            return -EFAULT;
        }
    }

    /* Preflight complete: zero all 255 pages and copy flat image starting at 0x1000. */
    for (uint32_t i = 0U; i < ASPACE_USER_PT_PAGES; i++) {
        (void)kmemset(page_ptrs[i], (struct kmem_fill){.byte = 0U, .len = PAGE_SIZE});
    }

    size_t copied = 0U;
    uint32_t page_idx = 0U;
    while (copied < img->size) {
        const size_t rem = img->size - copied;
        const size_t chunk = (rem < PAGE_SIZE) ? rem : PAGE_SIZE;
        if (kmemcpy_checked(page_ptrs[page_idx], PAGE_SIZE,
                            img->data + copied, chunk) != KSAFE_OK) {
            return -EINVAL;
        }
        copied += chunk;
        page_idx++;
    }

    as->entry_offset = entry_eip;
    as->initial_user_esp = USER_STACK_TOP;
    return 0;
}

#ifdef TEST_BUILD
void aspace_test_reset_state(void)
{
    const uint32_t irq_flags = hal_irq_save();
    s_live_slot_mask = 0U;
    hal_irq_restore(irq_flags);
}

uint32_t aspace_test_live_slot_mask(void)
{
    const uint32_t irq_flags = hal_irq_save();
    const uint32_t mask = s_live_slot_mask;
    hal_irq_restore(irq_flags);
    return mask;
}
#endif
