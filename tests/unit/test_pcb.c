/*
 * Host unit tests for kernel/core/pcb.c, ticks_after(), and gdt_build_table()
 * with ASan/UBSan.
 */

#include <assert.h>
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/gdt.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "pit.h"
#include "stubs/kernel_stubs.h"

void gdt_flush(const struct gdt_ptr *gdtr)
{
    (void)gdtr;
}

static void test_init_state(void)
{
    test_stubs_reset();
    g_test_ticks = 7U;
    proc_init();

    struct pcb *const k = proc_current();
    assert(k != NULL);
    assert(k->magic == PCB_MAGIC);
    assert(k->pid == 0U);
    assert(k->ppid == 0U);
    assert(k->state == (uint32_t)PROC_RUNNING);
    assert(strcmp(k->name, "kernel") == 0);
    assert(k->slot == 0U);
    assert(k->parent == PROC_NO_IDX);
    assert(k->first_child == PROC_NO_IDX);
    assert(k->next_sibling == PROC_NO_IDX);
    assert(k->created_tick == 7U);
    assert(*(const uint32_t *)k->kstack_base == KSTACK_CANARY);
    assert(proc_find(0U) == k);
    assert(proc_user_base(k) == 0U);
}

static void test_alloc_pids_and_slot_reuse(void)
{
    test_stubs_reset();
    proc_init();

    struct pcb *const p1 = proc_alloc("first", 0U);
    struct pcb *const p2 = proc_alloc("second", 0U);
    assert(p1 != NULL);
    assert(p2 != NULL);
    assert(p1->pid == 1U);
    assert(p1->slot == 1U);
    assert(p2->pid == 2U);
    assert(p2->slot == 2U);
    assert(proc_user_base(p1) == 0x00400000U);
    assert(proc_user_base(p2) == 0x00500000U);

    /* Free slot 1 (pid 1) and allocate again: lowest free slot 1, NEW pid 3 */
    (void)proc_apply_event(p1, PROC_EV_ADMIT);
    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    (void)proc_apply_event(p1, PROC_EV_EXIT);
    proc_free(p1);
    assert(proc_find(1U) == NULL);

    struct pcb *const p3 = proc_alloc("third", 0U);
    assert(p3 != NULL);
    assert(p3->slot == 1U);
    assert(p3->pid == 3U);
    assert(proc_find(3U) == p3);
    assert(proc_find(1U) == NULL);

    proc_free(p3);
    proc_free(p2);
}

static void test_table_full_and_unknown_parent(void)
{
    test_stubs_reset();
    proc_init();

    /* Unknown parent must fail cleanly and not consume PIDs */
    assert(proc_alloc("orphan", 9999U) == NULL);
    assert(proc_next_pid() == 1U);

    /* Fill slots 1..15 (15 user procs + slot 0 kernel = 16 live) */
    struct pcb *procs[MAX_PROCS];
    memset(procs, 0, sizeof(procs));

    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        procs[i] = proc_alloc("worker", 0U);
        assert(procs[i] != NULL);
        assert(procs[i]->slot == i);
        assert(procs[i]->pid == i);
    }
    assert(proc_user_base(procs[1]) == 0x00400000U);
    assert(proc_user_base(procs[2]) == 0x00500000U);
    assert(proc_user_base(procs[15]) == 0x01200000U);

    /* 16th user alloc must fail with NULL */
    assert(proc_alloc("overflow", 0U) == NULL);

    /* Free slot 5 and reallocate: gets slot 5 and monotonic PID 16 */
    proc_free(procs[5]);
    procs[5] = proc_alloc("replacement", 0U);
    assert(procs[5] != NULL);
    assert(procs[5]->slot == 5U);
    assert(procs[5]->pid == 16U);

    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        proc_free(procs[i]);
    }
}

static void test_parent_child_links(void)
{
    test_stubs_reset();
    proc_init();

    struct pcb *const k = proc_find(0U);
    struct pcb *const parent = proc_alloc("parent", 0U);
    assert(parent != NULL);
    assert(k->first_child == (int32_t)parent->slot);

    struct pcb *const c1 = proc_alloc("c1", parent->pid);
    struct pcb *const c2 = proc_alloc("c2", parent->pid);
    struct pcb *const c3 = proc_alloc("c3", parent->pid);
    assert((c1 != NULL) && (c2 != NULL) && (c3 != NULL));

    assert(parent->first_child == (int32_t)c1->slot);
    assert(c1->next_sibling == (int32_t)c2->slot);
    assert(c2->next_sibling == (int32_t)c3->slot);
    assert(c3->next_sibling == PROC_NO_IDX);

    /* Remove middle (c2) */
    proc_free(c2);
    assert(parent->first_child == (int32_t)c1->slot);
    assert(c1->next_sibling == (int32_t)c3->slot);
    assert(c3->next_sibling == PROC_NO_IDX);

    /* Remove head (c1) */
    proc_free(c1);
    assert(parent->first_child == (int32_t)c3->slot);
    assert(c3->next_sibling == PROC_NO_IDX);

    /* Remove tail (c3) */
    proc_free(c3);
    assert(parent->first_child == PROC_NO_IDX);

    /* Re-verify head/tail removal with 2 children */
    struct pcb *const d1 = proc_alloc("d1", parent->pid);
    struct pcb *const d2 = proc_alloc("d2", parent->pid);
    assert((d1 != NULL) && (d2 != NULL));
    proc_free(d2);
    assert(parent->first_child == (int32_t)d1->slot);
    assert(d1->next_sibling == PROC_NO_IDX);
    proc_free(d1);
    assert(parent->first_child == PROC_NO_IDX);

    proc_free(parent);
    assert(k->first_child == PROC_NO_IDX);
}

static void test_panic_paths(void)
{
    /* 1. proc_free of RUNNING process panics with illegal event REAP */
    test_stubs_reset();
    proc_init();
    struct pcb *const p = proc_alloc("running_proc", 0U);
    assert(p != NULL);
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    EXPECT_PANIC(proc_free(p));
    assert(strstr(g_test_panic_msg, "illegal event REAP in state RUNNING") != NULL);

    /* 2. Stack canary corruption detected on proc_free */
    test_stubs_reset();
    proc_init();
    struct pcb *const smash = proc_alloc("smash", 0U);
    assert(smash != NULL);
    (void)proc_apply_event(smash, PROC_EV_ADMIT);
    (void)proc_apply_event(smash, PROC_EV_DISPATCH);
    (void)proc_apply_event(smash, PROC_EV_EXIT);
    *(volatile uint32_t *)smash->kstack_base = 0xDEADBEEFU;
    EXPECT_PANIC(proc_free(smash));
    assert(strstr(g_test_panic_msg, "kernel stack overflow detected") != NULL);

    /* 3. Magic corruption detected by proc_find and proc_current */
    test_stubs_reset();
    proc_init();
    struct pcb *const bad = proc_alloc("badmagic", 0U);
    assert(bad != NULL);
    bad->magic = 0x12345678U;
    EXPECT_PANIC((void)proc_find(bad->pid));

    test_stubs_reset();
    proc_init();
    struct pcb *const cur = proc_current();
    cur->magic = 0U;
    EXPECT_PANIC((void)proc_current());

    /* 4. proc_apply_event rejects illegal transition and invalid event */
    test_stubs_reset();
    proc_init();
    struct pcb *const sproc = proc_alloc("state", 0U);
    assert(sproc != NULL);
    EXPECT_PANIC((void)proc_apply_event(sproc, PROC_EV_EXIT));
    EXPECT_PANIC((void)proc_apply_event(sproc, (enum proc_event)99U));
}

static void test_name_and_proc_fill_info(void)
{
    test_stubs_reset();
    g_test_ticks = 123U;
    proc_init();

    struct pcb *const p_short = proc_alloc("init", 0U);
    struct pcb *const p_long = proc_alloc("very_long_process_name_here", 0U);
    assert((p_short != NULL) && (p_long != NULL));

    /* Truncation & NUL padding check */
    assert(strcmp(p_long->name, "very_long_proce") == 0);
    assert(p_long->name[PROC_NAME_LEN - 1U] == '\0');
    assert(strcmp(p_short->name, "init") == 0);
    for (size_t i = 4U; i < PROC_NAME_LEN; i++) {
        assert(p_short->name[i] == '\0');
    }

    /* Simulate stale bytes after first NUL in PCB name (must NOT leak via proc_fill_info) */
    p_short->name[6] = 'X';
    p_short->name[15] = 'Y';

    /* Account ticks on p_short */
    (void)proc_apply_event(p_short, PROC_EV_ADMIT);
    (void)proc_apply_event(p_short, PROC_EV_DISPATCH);
    proc_account_tick();
    proc_account_tick();
    (void)proc_apply_event(p_short, PROC_EV_EXIT);
    proc_set_current(proc_find(0U));

    /* Poison output struct with 0xAA before proc_fill_info */
    struct proc_info info;
    assert(sizeof(info) == 40U);
    memset(&info, 0xAA, sizeof(info));

    proc_fill_info(p_short, &info);
    assert(info.pid == p_short->pid);
    assert(info.ppid == 0U);
    assert(info.state == (uint32_t)PROC_ZOMBIE);
    assert(info.reserved0 == 0U);
    assert(info.cpu_ticks == 2U);
    assert(info.created_tick == 123U);
    assert(strcmp(info.name, "init") == 0);
    for (size_t i = 4U; i < PROC_NAME_LEN; i++) {
        assert(info.name[i] == '\0');
    }

    /* Verify proc_dump output format */
    test_stubs_clear_kprintf();
    proc_dump();
    assert(strstr(g_test_kprintf_buf, "PID  PPID STATE    NAME\n") != NULL);
    assert(strstr(g_test_kprintf_buf, "0    0    RUNNING  kernel\n") != NULL);

    proc_free(p_short);
    proc_free(p_long);
}

static void test_ticks_after_wrap(void)
{
    /* Equal values */
    assert(!ticks_after(0U, 0U));
    assert(!ticks_after(100U, 100U));
    assert(!ticks_after(0xFFFFFFFFU, 0xFFFFFFFFU));
    assert(!ticks_after(0x80000000U, 0x80000000U));

    /* Just before and after 0xFFFFFFFF wrap */
    assert(!ticks_after(0xFFFFFFFEU, 0xFFFFFFFFU));
    assert(ticks_after(0x00000000U, 0xFFFFFFFFU));
    assert(ticks_after(0x00000005U, 0xFFFFFFFCU));
    assert(!ticks_after(0xFFFFFFFCU, 0x00000005U));

    /* Deadline far in the future (within signed 32-bit half-space) */
    assert(!ticks_after(10U, 10U + 0x70000000U));
    assert(!ticks_after(0xFFFFFF00U, 0xFFFFFF00U + 0x70000000U));
    assert(ticks_after(0xFFFFFF00U + 0x70000001U, 0xFFFFFF00U));
}

static void test_gdt_table_builder(void)
{
    struct gdt_desc descs[GDT_ENTRIES];
    gdt_build_table(descs, 0x00118800U);

    assert(descs[0].base == 0U && descs[0].access == 0U);
    assert(descs[1].base == 0U && descs[1].limit == GDT_FLAT_LIMIT &&
           descs[1].access == GDT_ACCESS_KERNEL_CODE);
    assert(descs[2].base == 0U && descs[2].limit == GDT_FLAT_LIMIT &&
           descs[2].access == GDT_ACCESS_KERNEL_DATA);
    assert(descs[3].base == USER_BASE && descs[3].limit == USER_SEG_LIMIT &&
           descs[3].access == GDT_ACCESS_USER_CODE);
    assert(descs[4].base == USER_BASE && descs[4].limit == USER_SEG_LIMIT &&
           descs[4].access == GDT_ACCESS_USER_DATA);
    assert(descs[5].base == 0x00118800U && descs[5].limit == GDT_TSS_LIMIT &&
           descs[5].access == GDT_ACCESS_TSS);
}

static void test_m33_p2_pcb_aspace_ownership(void)
{
    test_stubs_reset();
    proc_init();

    struct pcb *const k = proc_slot(0U);
    assert(proc_user_base(k) == 0U);
    EXPECT_PANIC(proc_free(k));

    /* Kernel slot 0 must never hold a valid user address space */
    k->aspace.valid = true;
    EXPECT_PANIC(proc_check_invariants());
    EXPECT_PANIC((void)proc_user_base(k));
    k->aspace = (struct proc_aspace){0};
    proc_check_invariants();

    /* proc_user_base(): legacy fallback when !valid, ASPACE_USER_BASE when valid */
    struct pcb *const p1 = proc_alloc("p1", 0U);
    struct pcb *const p2 = proc_alloc("p2", 0U);
    assert((p1 != NULL) && (p2 != NULL));
    assert(proc_user_base(p1) == 0x00400000U);
    assert(proc_user_base(p2) == 0x00500000U);

    p2->aspace = (struct proc_aspace){
        .pd_pa = 0x00210000U,
        .user_pt_pa = 0x00211000U,
        .user_base = ASPACE_USER_BASE,
        .user_size = ASPACE_USER_SIZE,
        .entry_offset = USER_CODE_OFFSET,
        .initial_user_esp = USER_STACK_TOP,
        .mapped_pages = ASPACE_USER_PT_PAGES,
        .owner_slot = (uint8_t)p2->slot,
        .valid = true
    };
    assert(proc_user_base(p2) == ASPACE_USER_BASE);

    /* Inconsistent descriptor is rejected even when valid == true */
    p2->aspace.owner_slot = 9U;
    EXPECT_PANIC((void)proc_user_base(p2));
    EXPECT_PANIC(proc_check_invariants());
    p2->aspace.owner_slot = (uint8_t)p2->slot;

    /* Illegal state/event panics before touching aspace, and preserves p2->aspace */
    (void)proc_apply_event(p2, PROC_EV_ADMIT);
    EXPECT_PANIC(proc_free(p2));
    assert(p2->aspace.valid && (p2->state == (uint32_t)PROC_READY));

    /* Current-process guard on proc_free */
    (void)proc_apply_event(p2, PROC_EV_DISPATCH);
    EXPECT_PANIC(proc_free(p2));
    assert(p2->aspace.valid && (p2->state == (uint32_t)PROC_RUNNING));

    /* Clear test-only synthetic valid flag before proc_free in non-MM unit test */
    p2->aspace = (struct proc_aspace){0};
    (void)proc_apply_event(p2, PROC_EV_EXIT);
    proc_free(p2);
    proc_free(p1);
}

int main(void)
{
    test_init_state();
    test_alloc_pids_and_slot_reuse();
    test_table_full_and_unknown_parent();
    test_parent_child_links();
    test_panic_paths();
    test_name_and_proc_fill_info();
    test_ticks_after_wrap();
    test_gdt_table_builder();
    test_m33_p2_pcb_aspace_ownership();

    printf("test_pcb: ALL PASS\n");
    return 0;
}
