/*
 * Host unit tests for kernel/mm/aspace.c and kernel/mm/aspace.h (Exp 13 M3.2):
 *   - Address-space creation, shared kernel PDEs, private USER_PD/USER_PT/USER_DATA
 *   - Null guard (PT[0]) and unused PDE/PTE absence
 *   - Exclusive slot ownership, duplicate rejection, and slot reuse
 *   - Complete rollback on OOM / phys_to_ptr failure at every allocation point (1..257)
 *   - Two-phase destruction preflight (active CR3, kernel PD, role/owner/duplicate/corrupt PTE)
 *   - Eager cloning, parent/child isolation, and clone failure rollback
 *   - Transactional flat-binary image loading and failure preservation
 *   - Hardware A/D bit tolerance vs illegal flag rejection
 *   - Maximum 15-slot capacity and leak-free cleanup under ASan/UBSan
 */

#include <assert.h>
#include <myos/bootinfo.h>
#include <myos/errno.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arch/hal.h"
#include "arch/x86/swtch.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "mm.h"
#include "mm/aspace.h"
#include "mm/paging.h"
#include "mm/pmm.h"
#include "stubs/kernel_stubs.h"
#include "user.h"

void proc_first_entry(void)
{
}

void sched_run(void)
{
}

bool sched_take_exit_status(uint32_t pid, int *status_out)
{
    (void)pid;
    (void)status_out;
    return false;
}

#define SIM_CAP_FRAMES 4096U

struct sim_frame {
    paddr_t pa;
    struct page_table frame;
    bool in_use;
};

struct sim_mem {
    struct sim_frame *slots;
    uint32_t capacity;
    uint32_t alloc_calls;
    uint32_t free_calls;
    uint32_t ptr_calls;
    uint32_t fail_alloc_at;
    uint32_t fail_ptr_at;
    bool inject_dup_pa;
    uint32_t dup_at_call;
    paddr_t last_alloc_pa;
};

static void sim_mem_init(struct sim_mem *sim, uint32_t capacity)
{
    memset(sim, 0, sizeof(*sim));
    const size_t total_bytes = (size_t)capacity * sizeof(struct sim_frame);
    sim->slots = (struct sim_frame *)aligned_alloc(PAGE_SIZE, total_bytes);
    assert(sim->slots != NULL);
    memset(sim->slots, 0, total_bytes);
    sim->capacity = capacity;
}

static void sim_mem_destroy(struct sim_mem *sim)
{
    free(sim->slots);
    sim->slots = NULL;
    sim->capacity = 0U;
}

static void sim_mem_reset_counters(struct sim_mem *sim)
{
    sim->alloc_calls = 0U;
    sim->free_calls = 0U;
    sim->ptr_calls = 0U;
    sim->fail_alloc_at = 0U;
    sim->fail_ptr_at = 0U;
    sim->inject_dup_pa = false;
    sim->dup_at_call = 0U;
}

static struct sim_frame *sim_find_slot(struct sim_mem *sim, paddr_t pa)
{
    for (uint32_t i = 0U; i < sim->capacity; i++) {
        if (sim->slots[i].in_use && (sim->slots[i].pa == pa)) {
            return &sim->slots[i];
        }
    }
    return NULL;
}

static uint32_t sim_active_count(const struct sim_mem *sim)
{
    uint32_t cnt = 0U;
    for (uint32_t i = 0U; i < sim->capacity; i++) {
        if (sim->slots[i].in_use) {
            cnt++;
        }
    }
    return cnt;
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

    paddr_t pa = 0U;
    const int rc = pmm_alloc_frame(role, owner_slot, &pa);
    if (rc != 0) {
        *pa_out = 0U;
        return rc;
    }

    struct sim_frame *free_slot = NULL;
    for (uint32_t i = 0U; i < sim->capacity; i++) {
        assert(!(sim->slots[i].in_use && (sim->slots[i].pa == pa)));
        if (!sim->slots[i].in_use && (free_slot == NULL)) {
            free_slot = &sim->slots[i];
        }
    }
    assert(free_slot != NULL);

    free_slot->pa = pa;
    free_slot->in_use = true;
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

static struct paging_kernel_layout make_test_layout(void)
{
    return (struct paging_kernel_layout){
        .text_start   = PAGING_KERNEL_PHYS_BASE,
        .text_end     = 0x00108123U,
        .rodata_start = 0x00109000U,
        .rodata_end   = 0x00120400U,
        .data_start   = 0x00121000U,
        .kernel_end   = 0x001916C8U
    };
}

static void setup_kernel_pd(struct sim_mem *sim, struct paging_ops *ops_out, paddr_t *kpd_out)
{
    test_stubs_reset();
    paging_test_reset_state();
    aspace_test_reset_state();

    struct myos_bootinfo bi;
    memset(&bi, 0, sizeof(bi));
    bi.magic = MYOS_BOOTINFO_MAGIC;
    bi.boot_drive = 0x80U;
    bi.e820_count = 1U;
    bi.entries[0].base = 0x00100000ULL;
    bi.entries[0].length = 0x07F00000ULL; /* 128 MiB */
    bi.entries[0].type = MYOS_E820_TYPE_USABLE;
    bi.entries[0].acpi_ext = 1U;
    bi.e820_entry_sizes[0] = 24U;
    pmm_init(&bi, 0x001916C8U);

    sim_mem_init(sim, SIM_CAP_FRAMES);
    *ops_out = make_sim_ops(sim);
    const struct paging_kernel_layout layout = make_test_layout();
    assert(paging_build_kernel_pd(&layout, ops_out, kpd_out) == 0);
    sim_mem_reset_counters(sim);
}

static void test_create_layout_and_destroy(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);

    struct pmm_stats before;
    pmm_get_stats(&before);

    struct proc_aspace as;
    assert(aspace_create(&as, 1U, kpd_pa, &ops) == 0);
    assert(as.valid);
    assert(as.owner_slot == 1U);
    assert(as.user_base == ASPACE_USER_BASE);
    assert(as.user_size == ASPACE_USER_SIZE);
    assert(as.entry_offset == USER_CODE_OFFSET);
    assert(as.initial_user_esp == USER_STACK_TOP);
    assert(as.mapped_pages == ASPACE_USER_PT_PAGES);
    assert(aspace_test_live_slot_mask() == (1U << 1U));
    assert(sim.alloc_calls == 257U); /* 1 PD + 1 PT + 255 USER_DATA */

    struct pmm_stats after;
    pmm_get_stats(&after);
    assert(after.allocated_frames == (before.allocated_frames + 257U));
    assert(pmm_frame_has_role(as.pd_pa, FRAME_ROLE_USER_PD, 1U));
    assert(pmm_frame_has_role(as.user_pt_pa, FRAME_ROLE_USER_PT, 1U));
    assert(aspace_verify_invariants(&as, kpd_pa, &ops) == 0);

    const struct page_directory *const kpd =
        (const struct page_directory *)ops.phys_to_ptr(ops.ctx, kpd_pa);
    const struct page_directory *const upd =
        (const struct page_directory *)ops.phys_to_ptr(ops.ctx, as.pd_pa);
    const struct page_table *const upt =
        (const struct page_table *)ops.phys_to_ptr(ops.ctx, as.user_pt_pa);
    assert((kpd != NULL) && (upd != NULL) && (upt != NULL));

    /* Shared PDE[0] & PDE[768..799], private PDE[1], absent PDE[2..767] & PDE[800..1023] */
    assert(pde_frame_addr(upd->entries[0]) == pde_frame_addr(kpd->entries[0]));
    assert((pde_flags(upd->entries[0]) & PDE_U) == 0U);
    assert(pde_frame_addr(upd->entries[1]) == as.user_pt_pa);
    assert(pde_flags(upd->entries[1]) == (PDE_P | PDE_W | PDE_U));
    for (uint32_t i = 2U; i < PAGING_DIRECT_MAP_PD_START; i++) {
        assert(upd->entries[i] == 0U);
    }
    for (uint32_t d = 0U; d < 32U; d++) {
        assert(pde_frame_addr(upd->entries[768U + d]) == pde_frame_addr(kpd->entries[768U + d]));
        assert((pde_flags(upd->entries[768U + d]) & PDE_U) == 0U);
    }
    for (uint32_t i = 800U; i < PD_ENTRIES; i++) {
        assert(upd->entries[i] == 0U);
    }

    /* Null guard PT[0] absent, PT[1..255] zero-filled USER_DATA, PT[256..1023] absent */
    assert(upt->entries[0] == 0U);
    for (uint32_t i = 1U; i <= ASPACE_USER_PT_PAGES; i++) {
        const paddr_t pa = pte_frame_addr(upt->entries[i]);
        assert(pte_flags(upt->entries[i]) == (PTE_P | PTE_W | PTE_U));
        assert(pmm_frame_is_user_mapped(pa, 1U));
        const uint8_t *const page = (const uint8_t *)ops.phys_to_ptr(ops.ctx, pa);
        for (size_t b = 0U; b < PAGE_SIZE; b++) {
            assert(page[b] == 0U);
        }
    }
    for (uint32_t i = 256U; i < PT_ENTRIES; i++) {
        assert(upt->entries[i] == 0U);
    }

    assert(aspace_destroy(&as, kpd_pa, &ops) == 0);
    assert(!as.valid && (as.pd_pa == 0U) && (as.user_pt_pa == 0U));
    assert(aspace_test_live_slot_mask() == 0U);
    pmm_get_stats(&after);
    assert(after.allocated_frames == before.allocated_frames);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_slot_ownership_and_reuse(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);

    struct proc_aspace a1, a2;
    assert(aspace_create(&a1, 0U, kpd_pa, &ops) == -EINVAL);
    assert(aspace_create(&a1, MAX_PROCS, kpd_pa, &ops) == -EINVAL);
    assert(aspace_create(&a1, 3U, kpd_pa, &ops) == 0);

    /* Duplicate live slot must be rejected with -EBUSY without disturbing a1 */
    assert(aspace_create(&a2, 3U, kpd_pa, &ops) == -EBUSY);
    assert(aspace_verify_invariants(&a1, kpd_pa, &ops) == 0);

    /* Destroy releases slot 3 so it can be reused */
    assert(aspace_destroy(&a1, kpd_pa, &ops) == 0);
    assert(aspace_create(&a2, 3U, kpd_pa, &ops) == 0);
    assert(aspace_destroy(&a2, kpd_pa, &ops) == 0);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_create_rollback_every_alloc_and_ptr(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);

    struct pmm_stats base;
    pmm_get_stats(&base);
    const uint32_t base_sim = sim_active_count(&sim);

    /* Fail allocation at every point 1..257 (PD, PT, 255 data frames) */
    for (uint32_t fail_at = 1U; fail_at <= 257U; fail_at++) {
        sim_mem_reset_counters(&sim);
        sim.fail_alloc_at = fail_at;
        struct proc_aspace as;
        assert(aspace_create(&as, 2U, kpd_pa, &ops) == -ENOMEM);
        assert(!as.valid && (as.pd_pa == 0U));
        assert(aspace_test_live_slot_mask() == 0U);
        assert(sim_active_count(&sim) == base_sim);
        struct pmm_stats now;
        pmm_get_stats(&now);
        assert(now.allocated_frames == base.allocated_frames);
        pmm_check_invariants();
    }

    /* Fail phys_to_ptr at PD (1), kernel_pd (2), PT (3), and data frames (4..258) */
    for (uint32_t fail_ptr = 1U; fail_ptr <= 258U; fail_ptr++) {
        sim_mem_reset_counters(&sim);
        sim.fail_ptr_at = fail_ptr;
        struct proc_aspace as;
        assert(aspace_create(&as, 2U, kpd_pa, &ops) == -EFAULT);
        assert(!as.valid && (as.pd_pa == 0U));
        assert(aspace_test_live_slot_mask() == 0U);
        assert(sim_active_count(&sim) == base_sim);
        struct pmm_stats now;
        pmm_get_stats(&now);
        assert(now.allocated_frames == base.allocated_frames);
        pmm_check_invariants();
    }

    /* Duplicate PA returned by alloc_frame must roll back cleanly */
    sim_mem_reset_counters(&sim);
    sim.inject_dup_pa = true;
    sim.dup_at_call = 5U;
    struct proc_aspace as;
    assert(aspace_create(&as, 2U, kpd_pa, &ops) == -EINVAL);
    assert(aspace_test_live_slot_mask() == 0U);
    assert(sim_active_count(&sim) == base_sim);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_destroy_guards_and_invariant_tampering(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);

    struct proc_aspace as;
    assert(aspace_create(&as, 4U, kpd_pa, &ops) == 0);

    /* Reject destroying kernel PD */
    struct proc_aspace fake_kpd = as;
    fake_kpd.pd_pa = kpd_pa;
    assert(aspace_destroy(&fake_kpd, kpd_pa, &ops) == -EPERM);

    /* Reject destroying active PD when paging is enabled */
    g_test_cr0 = CR0_PG | CR0_WP;
    g_test_cr3 = as.pd_pa;
    assert(aspace_destroy(&as, kpd_pa, &ops) == -EBUSY);
    g_test_cr0 = 0x11U;
    g_test_cr3 = 0U;

    /* Hardware A/D bits must be tolerated */
    struct page_directory *const upd =
        (struct page_directory *)ops.phys_to_ptr(ops.ctx, as.pd_pa);
    struct page_table *const upt =
        (struct page_table *)ops.phys_to_ptr(ops.ctx, as.user_pt_pa);
    upd->entries[0] |= PDE_A;
    upd->entries[1] |= PDE_A;
    upd->entries[768] |= PDE_A;
    upt->entries[1] |= (PTE_A | PTE_D);
    assert(aspace_verify_invariants(&as, kpd_pa, &ops) == 0);

    /* Tampering: PDE[0] user bit, unexpected PDE[5], PT[0] mapped, duplicate PTE, wrong owner */
    upd->entries[0] |= PDE_U;
    assert(aspace_verify_invariants(&as, kpd_pa, &ops) == -EFAULT);
    upd->entries[0] &= ~PDE_U;

    upd->entries[5] = upd->entries[1];
    assert(aspace_verify_invariants(&as, kpd_pa, &ops) == -EFAULT);
    upd->entries[5] = 0U;

    /* Preflight failure on corrupted PTE must NOT partially destroy any frames */
    const pte_t orig_pte2 = upt->entries[2];
    upt->entries[2] = upt->entries[1]; /* duplicate physical frame */
    const uint32_t frees_before = sim.free_calls;
    assert(aspace_destroy(&as, kpd_pa, &ops) == -EFAULT);
    assert(sim.free_calls == frees_before);
    assert(as.valid && (aspace_test_live_slot_mask() == (1U << 4U)));
    upt->entries[2] = orig_pte2;

    /* Wrong role/owner on PT frame fails preflight without partial destruction */
    const uint8_t orig_meta = pmm_test_read_meta(as.user_pt_pa);
    pmm_test_corrupt_frame(as.user_pt_pa, false, true,
                           (uint8_t)((FRAME_ROLE_USER_PT << FRAME_META_ROLE_SHIFT) | 5U));
    assert(aspace_destroy(&as, kpd_pa, &ops) == -EFAULT);
    assert(sim.free_calls == frees_before);
    pmm_test_corrupt_frame(as.user_pt_pa, false, true, orig_meta);

    /* Corrupted descriptor fields (user_base, user_size, mapped_pages) fail with -EINVAL */
    const pde_t saved_pde1 = upd->entries[ASPACE_USER_PD_INDEX];
    const pte_t saved_pte1 = upt->entries[1];
    const paddr_t data1_pa = pte_frame_addr(saved_pte1);

    as.user_base = ASPACE_USER_BASE + PAGE_SIZE;
    assert(aspace_destroy(&as, kpd_pa, &ops) == -EINVAL);
    assert((sim.free_calls == frees_before) && (as.user_base == (ASPACE_USER_BASE + PAGE_SIZE)));
    assert(as.valid && (aspace_test_live_slot_mask() == (1U << 4U)));
    assert((upd->entries[ASPACE_USER_PD_INDEX] == saved_pde1) && (upt->entries[1] == saved_pte1));
    assert(pmm_frame_is_user_mapped(data1_pa, 4U));
    as.user_base = ASPACE_USER_BASE;

    as.user_size = ASPACE_USER_SIZE - PAGE_SIZE;
    assert(aspace_destroy(&as, kpd_pa, &ops) == -EINVAL);
    assert((sim.free_calls == frees_before) && (as.user_size == (ASPACE_USER_SIZE - PAGE_SIZE)));
    assert(as.valid && (aspace_test_live_slot_mask() == (1U << 4U)));
    assert((upd->entries[ASPACE_USER_PD_INDEX] == saved_pde1) && (upt->entries[1] == saved_pte1));
    assert(pmm_frame_is_user_mapped(data1_pa, 4U));
    as.user_size = ASPACE_USER_SIZE;

    as.mapped_pages = ASPACE_USER_PT_PAGES - 1U;
    assert(aspace_destroy(&as, kpd_pa, &ops) == -EINVAL);
    assert((sim.free_calls == frees_before) && (as.mapped_pages == (ASPACE_USER_PT_PAGES - 1U)));
    assert(as.valid && (aspace_test_live_slot_mask() == (1U << 4U)));
    assert((upd->entries[ASPACE_USER_PD_INDEX] == saved_pde1) && (upt->entries[1] == saved_pte1));
    assert(pmm_frame_is_user_mapped(data1_pa, 4U));
    as.mapped_pages = ASPACE_USER_PT_PAGES;

    assert(aspace_destroy(&as, kpd_pa, &ops) == 0);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_eager_clone_isolation_and_rollback(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);

    struct proc_aspace parent, child;
    assert(aspace_create(&parent, 1U, kpd_pa, &ops) == 0);
    parent.entry_offset = 0x1234U;
    parent.initial_user_esp = USER_STACK_TOP - 64U;

    const struct page_table *const ppt =
        (const struct page_table *)ops.phys_to_ptr(ops.ctx, parent.user_pt_pa);
    uint8_t *const p_page1 = (uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(ppt->entries[1]));
    uint8_t *const p_page255 = (uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(ppt->entries[255]));
    p_page1[0] = 0x42U;
    p_page255[PAGE_SIZE - 1U] = 0x99U;

    assert(aspace_clone(&child, &parent, 2U, kpd_pa, &ops) == 0);
    assert(child.entry_offset == 0x1234U);
    assert(child.initial_user_esp == (USER_STACK_TOP - 64U));

    const struct page_table *const cpt =
        (const struct page_table *)ops.phys_to_ptr(ops.ctx, child.user_pt_pa);
    assert(pte_frame_addr(cpt->entries[1]) != pte_frame_addr(ppt->entries[1]));
    uint8_t *const c_page1 = (uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(cpt->entries[1]));
    uint8_t *const c_page255 = (uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(cpt->entries[255]));
    assert((c_page1[0] == 0x42U) && (c_page255[PAGE_SIZE - 1U] == 0x99U));

    /* Mutating child must not affect parent */
    c_page1[0] = 0xAAU;
    assert(p_page1[0] == 0x42U);

    /* Same-slot clone rejected */
    struct proc_aspace dup;
    assert(aspace_clone(&dup, &parent, 1U, kpd_pa, &ops) == -EBUSY);

    /* Clone OOM rollback preserves parent */
    sim_mem_reset_counters(&sim);
    sim.fail_alloc_at = 10U;
    assert(aspace_clone(&dup, &parent, 3U, kpd_pa, &ops) == -ENOMEM);
    assert(!dup.valid && (aspace_test_live_slot_mask() == ((1U << 1U) | (1U << 2U))));
    assert(aspace_verify_invariants(&parent, kpd_pa, &ops) == 0);

    assert(aspace_destroy(&child, kpd_pa, &ops) == 0);
    assert(aspace_destroy(&parent, kpd_pa, &ops) == 0);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_transactional_image_load(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);

    struct proc_aspace as;
    assert(aspace_create(&as, 1U, kpd_pa, &ops) == 0);

    /* Seed page 1 and page 255 with sentinel bytes */
    const struct page_table *const pt =
        (const struct page_table *)ops.phys_to_ptr(ops.ctx, as.user_pt_pa);
    uint8_t *const p1 = (uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(pt->entries[1]));
    uint8_t *const p255 = (uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(pt->entries[255]));
    p1[0] = 0x5AU;
    p255[0] = 0xA5U;

    static uint8_t img_buf[PAGE_SIZE + 512U];
    for (size_t i = 0U; i < sizeof(img_buf); i++) {
        img_buf[i] = (uint8_t)((i * 7U) & 0xFFU);
    }

    /* Invalid image (zero size, oversized, bad entry) leaves memory untouched */
    const struct user_image bad_zero = {.data = img_buf, .size = 0U, .entry_offset = 0U, .name = "bad"};
    const struct user_image bad_big = {.data = img_buf, .size = USER_MAX_IMAGE + 1U, .entry_offset = 0U, .name = "big"};
    const struct user_image bad_ent = {.data = img_buf, .size = 16U, .entry_offset = 16U, .name = "ent"};
    assert(aspace_load_image(&as, &bad_zero, &ops) == -EINVAL);
    assert(aspace_load_image(&as, &bad_big, &ops) == -EINVAL);
    assert(aspace_load_image(&as, &bad_ent, &ops) == -EINVAL);
    assert((p1[0] == 0x5AU) && (p255[0] == 0xA5U));

    /* Pointer resolution failure during preflight leaves memory untouched */
    const struct user_image good = {.data = img_buf, .size = sizeof(img_buf), .entry_offset = 0x20U, .name = "ok"};
    sim_mem_reset_counters(&sim);
    sim.fail_ptr_at = 5U;
    assert(aspace_load_image(&as, &good, &ops) == -EFAULT);
    assert((p1[0] == 0x5AU) && (p255[0] == 0xA5U));

    /* Successful multi-page load zeros upper pages and copies image starting at 0x1000 */
    sim_mem_reset_counters(&sim);
    assert(aspace_load_image(&as, &good, &ops) == 0);
    assert(as.entry_offset == (USER_CODE_OFFSET + 0x20U));
    assert(as.initial_user_esp == USER_STACK_TOP);
    assert(memcmp(p1, img_buf, PAGE_SIZE) == 0);
    const uint8_t *const p2 = (const uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(pt->entries[2]));
    assert(memcmp(p2, img_buf + PAGE_SIZE, 512U) == 0);
    assert((p2[512] == 0U) && (p255[0] == 0U));

    assert(aspace_destroy(&as, kpd_pa, &ops) == 0);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_max_15_slots_capacity(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);

    struct proc_aspace spaces[MAX_PROCS];
    memset(spaces, 0, sizeof(spaces));

    for (uint8_t slot = 1U; slot < MAX_PROCS; slot++) {
        assert(aspace_create(&spaces[slot], slot, kpd_pa, &ops) == 0);
        assert(aspace_verify_invariants(&spaces[slot], kpd_pa, &ops) == 0);
    }
    assert(aspace_test_live_slot_mask() == 0xFFFEU);

    for (uint8_t slot = 1U; slot < MAX_PROCS; slot++) {
        assert(aspace_destroy(&spaces[slot], kpd_pa, &ops) == 0);
    }
    assert(aspace_test_live_slot_mask() == 0U);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_m33_p2_pcb_free_lifecycle(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);
    proc_init();

    struct pcb *const p = proc_alloc("p2_proc", 0U);
    assert(p != NULL);
    assert(aspace_create(&p->aspace, (uint8_t)p->slot, kpd_pa, &ops) == 0);
    assert(proc_user_base(p) == ASPACE_USER_BASE);
    assert(aspace_test_live_slot_mask() == (1U << p->slot));

    /* Invalid state (READY) rejects proc_free() before touching aspace */
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    EXPECT_PANIC(proc_free(p));
    assert(p->aspace.valid && (p->state == (uint32_t)PROC_READY));
    assert(aspace_test_live_slot_mask() == (1U << p->slot));

    /* Transition to ZOMBIE, then arm active-CR3 failure: PCB & aspace must stay intact */
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    (void)proc_apply_event(p, PROC_EV_EXIT);
    const uint32_t slot = p->slot;
    const uint32_t pid = p->pid;
    g_test_cr0 = CR0_PG | CR0_WP;
    g_test_cr3 = p->aspace.pd_pa;
    EXPECT_PANIC(proc_free(p));
    assert((p->magic == PCB_MAGIC) && (p->pid == pid) && (p->slot == slot));
    assert(p->state == (uint32_t)PROC_ZOMBIE);
    assert(p->aspace.valid && (aspace_test_live_slot_mask() == (1U << slot)));

    /* Inactive paging failure in paging_default_ops() also preserves PCB & aspace */
    g_test_cr3 = kpd_pa;
    paging_test_reset_state();
    EXPECT_PANIC(proc_free(p));
    assert((p->magic == PCB_MAGIC) && (p->state == (uint32_t)PROC_ZOMBIE));
    assert(p->aspace.valid && (aspace_test_live_slot_mask() == (1U << slot)));

    /* Destroy aspace via simulated ops, then proc_free() & verify slot reuse */
    assert(aspace_destroy(&p->aspace, kpd_pa, &ops) == 0);
    assert(!p->aspace.valid && (aspace_test_live_slot_mask() == 0U));
    proc_free(p);
    assert((p->magic == 0U) && (p->state == (uint32_t)PROC_UNUSED));

    struct pcb *const reused = proc_alloc("reused", 0U);
    assert((reused != NULL) && (reused->slot == slot));
    proc_free(reused);
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

static void test_m33_p31_spawn_and_image_loading(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);
    proc_init();

    uint8_t img_buf[PAGE_SIZE + 256U];
    for (size_t i = 0U; i < sizeof(img_buf); i++) {
        img_buf[i] = (uint8_t)((i * 29U) ^ 0x5AU);
    }
    const struct user_image img = {
        .data = img_buf,
        .size = sizeof(img_buf),
        .entry_offset = 0x34U,
        .name = "p31_app"
    };

    /* Invalid arguments rejected cleanly without PCB or frame leaks */
    const uint32_t frames_base = sim_active_count(&sim);
    assert(proc_spawn_user_aspace(NULL, 0U, kpd_pa, &ops) == NULL);
    assert(proc_spawn_user_aspace(&img, 0U, 0U, &ops) == NULL);
    assert(proc_spawn_user_aspace(&img, 0U, kpd_pa + 4U, &ops) == NULL);
    assert(proc_spawn_user_aspace(&img, 0U, kpd_pa, NULL) == NULL);
    struct paging_ops bad_ops = ops;
    bad_ops.phys_to_ptr = NULL;
    assert(proc_spawn_user_aspace(&img, 0U, kpd_pa, &bad_ops) == NULL);
    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    /* Successful spawn: PCB, private aspace, image bytes, zeroed tail, trapframe, admission */
    struct pcb *const p1 = proc_spawn_user_aspace(&img, 0U, kpd_pa, &ops);
    assert(p1 != NULL);
    const uint32_t slot1 = p1->slot;
    assert((p1->state == (uint32_t)PROC_READY) && p1->aspace.valid);
    assert(p1->aspace.owner_slot == (uint8_t)slot1);
    assert(p1->aspace.entry_offset == (USER_CODE_OFFSET + 0x34U));
    assert(p1->aspace.initial_user_esp == USER_STACK_TOP);
    assert(proc_user_base(p1) == ASPACE_USER_BASE);
    assert(aspace_test_live_slot_mask() == (1U << slot1));
    assert(aspace_verify_invariants(&p1->aspace, kpd_pa, &ops) == 0);

    const struct trapframe *const tf1 =
        (const struct trapframe *)(p1->kstack_top - sizeof(struct trapframe));
    assert((tf1->eip == (USER_CODE_OFFSET + 0x34U)) && (tf1->useresp == USER_STACK_TOP));
    assert((tf1->cs == USER_CS) && (tf1->ss == USER_DS) && (tf1->eflags == USER_INITIAL_EFLAGS));
    assert((p1->ctx != NULL) && (p1->ctx->eip == (uint32_t)(uintptr_t)proc_first_entry));

    const struct page_table *const pt1 =
        (const struct page_table *)ops.phys_to_ptr(ops.ctx, p1->aspace.user_pt_pa);
    assert((pt1 != NULL) && (pt1->entries[0] == 0U));
    const uint8_t *const page0 = (const uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(pt1->entries[1]));
    const uint8_t *const page1 = (const uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(pt1->entries[2]));
    const uint8_t *const page_last = (const uint8_t *)ops.phys_to_ptr(ops.ctx, pte_frame_addr(pt1->entries[255]));
    assert(memcmp(page0, img_buf, PAGE_SIZE) == 0);
    assert(memcmp(page1, img_buf + PAGE_SIZE, 256U) == 0);
    assert((page1[256] == 0U) && (page_last[0] == 0U));

    /* aspace_create() OOM failure rolls back frames & PCB slot */
    const uint32_t frames_after_p1 = sim_active_count(&sim);
    sim_mem_reset_counters(&sim);
    sim.fail_alloc_at = 5U;
    assert(proc_spawn_user_aspace(&img, 0U, kpd_pa, &ops) == NULL);
    assert(sim_active_count(&sim) == frames_after_p1);
    assert(aspace_test_live_slot_mask() == (1U << slot1));

    /* aspace_load_image() phys_to_ptr failure triggers full aspace_destroy + proc_free rollback */
    sim_mem_reset_counters(&sim);
    /* aspace_create() uses 3 + (1 + 32) + 1 + 255? Let's fail on ptr_calls > 260 inside load_image */
    sim.fail_ptr_at = 270U;
    assert(proc_spawn_user_aspace(&img, 0U, kpd_pa, &ops) == NULL);
    assert(sim_active_count(&sim) == frames_after_p1);
    assert(aspace_test_live_slot_mask() == (1U << slot1));
    sim_mem_reset_counters(&sim);

    /* Slot 2 is reusable immediately after failed spawns */
    struct pcb *const p2 = proc_spawn_user_aspace(&img, 0U, kpd_pa, &ops);
    assert((p2 != NULL) && (p2->slot == 2U) && p2->aspace.valid);

    assert(aspace_destroy(&p2->aspace, kpd_pa, &ops) == 0);
    (void)proc_apply_event(p2, PROC_EV_DISPATCH);
    (void)proc_apply_event(p2, PROC_EV_EXIT);
    /*
     * Intentional cleanup order: destroy custom-ops address space with the
     * exact `ops` and `kpd_pa` that created it BEFORE proc_free(), because
     * proc_free() uses production paging_default_ops() if aspace.valid is set.
     */
    proc_free(p2);

    assert(aspace_destroy(&p1->aspace, kpd_pa, &ops) == 0);
    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    (void)proc_apply_event(p1, PROC_EV_EXIT);
    proc_free(p1);

    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

struct irq_obs_ctx {
    struct paging_ops inner;
    uint32_t alloc_irq_on;
    uint32_t alloc_irq_off;
    uint32_t free_irq_on;
    uint32_t free_irq_off;
    uint32_t ptr_irq_on;
    uint32_t ptr_irq_off;
};

static int irq_obs_alloc(void *ctx, uint8_t role, uint8_t owner_slot, paddr_t *pa_out)
{
    struct irq_obs_ctx *const obs = (struct irq_obs_ctx *)ctx;
    if (hal_irqs_enabled()) {
        obs->alloc_irq_on++;
    } else {
        obs->alloc_irq_off++;
    }
    return obs->inner.alloc_frame(obs->inner.ctx, role, owner_slot, pa_out);
}

static int irq_obs_free(void *ctx, paddr_t pa, uint8_t expected_role, uint8_t expected_owner)
{
    struct irq_obs_ctx *const obs = (struct irq_obs_ctx *)ctx;
    if (hal_irqs_enabled()) {
        obs->free_irq_on++;
    } else {
        obs->free_irq_off++;
    }
    return obs->inner.free_frame(obs->inner.ctx, pa, expected_role, expected_owner);
}

static void *irq_obs_ptr(void *ctx, paddr_t pa)
{
    struct irq_obs_ctx *const obs = (struct irq_obs_ctx *)ctx;
    if (hal_irqs_enabled()) {
        obs->ptr_irq_on++;
    } else {
        obs->ptr_irq_off++;
    }
    return obs->inner.phys_to_ptr(obs->inner.ctx, pa);
}

static void test_m33_p31_hardening_and_irq_semantics(void)
{
    struct sim_mem sim;
    struct paging_ops ops;
    paddr_t kpd_pa = 0U;
    setup_kernel_pd(&sim, &ops, &kpd_pa);
    proc_init();
    test_stubs_reset();

    uint8_t img_buf[PAGE_SIZE + 64U];
    for (size_t i = 0U; i < sizeof(img_buf); i++) {
        img_buf[i] = (uint8_t)((i * 17U) ^ 0xA5U);
    }
    const struct user_image valid_img = {
        .data = img_buf,
        .size = sizeof(img_buf),
        .entry_offset = 0x10U,
        .name = "p31_hard"
    };

    const uint32_t frames_base = sim_active_count(&sim);

    /* 1. Missing alloc_frame / free_frame callbacks */
    struct paging_ops bad_ops = ops;
    bad_ops.alloc_frame = NULL;
    assert(proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &bad_ops) == NULL);
    bad_ops = ops;
    bad_ops.free_frame = NULL;
    assert(proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &bad_ops) == NULL);

    /* 2. Invalid user image fields */
    struct user_image bad_img = valid_img;
    bad_img.data = NULL;
    assert(proc_spawn_user_aspace(&bad_img, 0U, kpd_pa, &ops) == NULL);
    bad_img = valid_img;
    bad_img.size = 0U;
    assert(proc_spawn_user_aspace(&bad_img, 0U, kpd_pa, &ops) == NULL);
    bad_img = valid_img;
    bad_img.size = USER_MAX_IMAGE + 1U;
    assert(proc_spawn_user_aspace(&bad_img, 0U, kpd_pa, &ops) == NULL);
    bad_img = valid_img;
    bad_img.entry_offset = (uint32_t)valid_img.size;
    assert(proc_spawn_user_aspace(&bad_img, 0U, kpd_pa, &ops) == NULL);

    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    /* 3. Nonzero parent PID & parent-child linkage */
    struct pcb *const parent = proc_alloc("parent", 0U);
    assert(parent != NULL);
    struct pcb *const child = proc_spawn_user_aspace(&valid_img, parent->pid, kpd_pa, &ops);
    assert(child != NULL);
    assert((child->ppid == parent->pid) && (parent->first_child == (int32_t)child->slot));
    assert((child->state == (uint32_t)PROC_READY) && child->aspace.valid);
    assert(aspace_verify_invariants(&child->aspace, kpd_pa, &ops) == 0);

    assert(aspace_destroy(&child->aspace, kpd_pa, &ops) == 0);
    (void)proc_apply_event(child, PROC_EV_DISPATCH);
    (void)proc_apply_event(child, PROC_EV_EXIT);
    proc_free(child);
    proc_free(parent);
    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    /* 4. PCB allocation failure (exhaust all 15 user slots) */
    struct pcb *held[MAX_PROCS];
    memset(held, 0, sizeof(held));
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        held[i] = proc_alloc("held", 0U);
        assert(held[i] != NULL);
    }
    hal_irq_enable();
    assert(proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &ops) == NULL);
    assert(hal_irqs_enabled());
    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    /* Free slot 1 and verify spawn succeeds into that slot */
    proc_free(held[1]);
    held[1] = proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &ops);
    assert((held[1] != NULL) && (held[1]->slot == 1U) && held[1]->aspace.valid);
    assert(aspace_destroy(&held[1]->aspace, kpd_pa, &ops) == 0);
    (void)proc_apply_event(held[1], PROC_EV_DISPATCH);
    (void)proc_apply_event(held[1], PROC_EV_EXIT);
    proc_free(held[1]);
    for (uint32_t i = 2U; i < MAX_PROCS; i++) {
        proc_free(held[i]);
    }
    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    /* 5. IRQ state semantics: enabled caller keeps IRQs enabled during aspace_* and on return */
    struct irq_obs_ctx obs = { .inner = ops };
    const struct paging_ops obs_ops = {
        .ctx = &obs,
        .alloc_frame = irq_obs_alloc,
        .free_frame = irq_obs_free,
        .phys_to_ptr = irq_obs_ptr
    };

    hal_irq_enable();
    struct pcb *const p_irq_on = proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &obs_ops);
    assert(p_irq_on != NULL);
    assert(hal_irqs_enabled());
    assert((obs.alloc_irq_on > 0U) && (obs.alloc_irq_off == 0U));
    assert((obs.ptr_irq_on > 0U) && (obs.ptr_irq_off == 0U));
    assert(aspace_destroy(&p_irq_on->aspace, kpd_pa, &obs_ops) == 0);
    (void)proc_apply_event(p_irq_on, PROC_EV_DISPATCH);
    (void)proc_apply_event(p_irq_on, PROC_EV_EXIT);
    proc_free(p_irq_on);

    /* Failure during aspace_create() with IRQs enabled restores IRQs */
    obs = (struct irq_obs_ctx){ .inner = ops };
    sim_mem_reset_counters(&sim);
    sim.fail_alloc_at = 3U;
    hal_irq_enable();
    assert(proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &obs_ops) == NULL);
    assert(hal_irqs_enabled());
    assert((obs.alloc_irq_on > 0U) && (obs.alloc_irq_off == 0U));
    assert(obs.free_irq_off == 0U);
    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    /* Failure during aspace_load_image() with IRQs enabled restores IRQs and rolls back */
    obs = (struct irq_obs_ctx){ .inner = ops };
    sim_mem_reset_counters(&sim);
    sim.fail_ptr_at = 270U;
    hal_irq_enable();
    assert(proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &obs_ops) == NULL);
    assert(hal_irqs_enabled());
    assert((obs.alloc_irq_on > 0U) && (obs.alloc_irq_off == 0U));
    assert((obs.ptr_irq_on > 0U) && (obs.ptr_irq_off == 0U));
    assert((obs.free_irq_on > 0U) && (obs.free_irq_off == 0U));
    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    /* Nested IRQ-disabled caller keeps IRQs disabled throughout and on return */
    obs = (struct irq_obs_ctx){ .inner = ops };
    sim_mem_reset_counters(&sim);
    hal_irq_disable();
    struct pcb *const p_irq_off = proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &obs_ops);
    assert(p_irq_off != NULL);
    assert(!hal_irqs_enabled());
    assert((obs.alloc_irq_off > 0U) && (obs.alloc_irq_on == 0U));
    assert((obs.ptr_irq_off > 0U) && (obs.ptr_irq_on == 0U));
    assert(aspace_destroy(&p_irq_off->aspace, kpd_pa, &obs_ops) == 0);
    (void)proc_apply_event(p_irq_off, PROC_EV_DISPATCH);
    (void)proc_apply_event(p_irq_off, PROC_EV_EXIT);
    proc_free(p_irq_off);

    sim_mem_reset_counters(&sim);
    sim.fail_ptr_at = 270U;
    hal_irq_disable();
    assert(proc_spawn_user_aspace(&valid_img, 0U, kpd_pa, &obs_ops) == NULL);
    assert(!hal_irqs_enabled());
    assert((obs.free_irq_off > 0U) && (obs.free_irq_on == 0U));
    assert((sim_active_count(&sim) == frames_base) && (aspace_test_live_slot_mask() == 0U));

    test_stubs_reset();
    pmm_check_invariants();
    sim_mem_destroy(&sim);
}

int main(void)
{
    test_create_layout_and_destroy();
    test_slot_ownership_and_reuse();
    test_create_rollback_every_alloc_and_ptr();
    test_destroy_guards_and_invariant_tampering();
    test_eager_clone_isolation_and_rollback();
    test_transactional_image_load();
    test_max_15_slots_capacity();
    test_m33_p2_pcb_free_lifecycle();
    test_m33_p31_spawn_and_image_loading();
    test_m33_p31_hardening_and_irq_semantics();

    printf("test_aspace: ALL PASS\n");
    return 0;
}
