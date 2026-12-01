/*
 * Host unit tests for kernel/core/sched.c: sched_pick_next() (ASan + UBSan).
 *
 * Covers ADR-023 dispatch rules across 16 slots:
 *   - invalid inputs (NULL, nslots <= 1)
 *   - all UNUSED -> -1
 *   - skipping kernel slot 0 (even if slot 0 were PROC_READY)
 *   - skipping UNUSED, NEW, RUNNING, BLOCKED, ZOMBIE states
 *   - single READY process
 *   - only last dispatched process READY -> returns itself after wrap
 *   - wrap-around from last_slot = 15 and mid-table last_slot
 *   - full table (slots 1..15 READY -> strict round-robin 1..15->1)
 */

#include <assert.h>
#include <myos/procstate.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/gdt.h"
#include "arch/x86/swtch.h"
#include "arch/x86/tss.h"
#include "core/pcb.h"
#include "core/sched.h"

void gdt_set_user_base(uint32_t base)
{
    (void)base;
}

void tss_set_kernel_stack(uint32_t esp0)
{
    (void)esp0;
}

uint32_t tss_kernel_stack_top(void)
{
    return 0U;
}

void swtch(struct cpu_ctx **old_ctx, struct cpu_ctx *new_ctx)
{
    (void)old_ctx;
    (void)new_ctx;
}

static void init_table(struct pcb table[MAX_PROCS])
{
    memset(table, 0, sizeof(struct pcb) * MAX_PROCS);
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        table[i].slot = i;
        table[i].pid = (i == 0U) ? 0U : i;
        table[i].state = (uint32_t)PROC_UNUSED;
    }
    table[0].state = (uint32_t)PROC_RUNNING;
}

static void test_invalid_and_empty(void)
{
    struct pcb table[MAX_PROCS];
    init_table(table);

    assert(sched_pick_next(NULL, MAX_PROCS, 0U) == -1);
    assert(sched_pick_next(table, 0U, 0U) == -1);
    assert(sched_pick_next(table, 1U, 0U) == -1);

    /* All user slots UNUSED -> -1 */
    assert(sched_pick_next(table, MAX_PROCS, 0U) == -1);
    assert(sched_pick_next(table, MAX_PROCS, 15U) == -1);

    /* Kernel slot 0 must always be skipped even if marked PROC_READY */
    table[0].state = (uint32_t)PROC_READY;
    assert(sched_pick_next(table, MAX_PROCS, 0U) == -1);
    assert(sched_pick_next(table, MAX_PROCS, 15U) == -1);
}

static void test_skips_non_ready_states(void)
{
    struct pcb table[MAX_PROCS];
    init_table(table);

    table[0].state = (uint32_t)PROC_READY;
    table[1].state = (uint32_t)PROC_UNUSED;
    table[2].state = (uint32_t)PROC_NEW;
    table[3].state = (uint32_t)PROC_RUNNING;
    table[4].state = (uint32_t)PROC_BLOCKED;
    table[5].state = (uint32_t)PROC_ZOMBIE;
    assert(sched_pick_next(table, MAX_PROCS, 0U) == -1);

    /* Place one READY process at slot 6 */
    table[6].state = (uint32_t)PROC_READY;
    assert(sched_pick_next(table, MAX_PROCS, 0U) == 6);
    assert(sched_pick_next(table, MAX_PROCS, 5U) == 6);
}

static void test_single_and_self_wrap(void)
{
    struct pcb table[MAX_PROCS];
    init_table(table);

    /* Single READY at slot 1 */
    table[1].state = (uint32_t)PROC_READY;
    assert(sched_pick_next(table, MAX_PROCS, 0U) == 1);
    assert(sched_pick_next(table, MAX_PROCS, 1U) == 1);
    assert(sched_pick_next(table, MAX_PROCS, 15U) == 1);

    /* Only last_slot = 7 is READY -> wraps past 0 and returns itself */
    init_table(table);
    table[7].state = (uint32_t)PROC_READY;
    table[3].state = (uint32_t)PROC_BLOCKED;
    table[12].state = (uint32_t)PROC_ZOMBIE;
    assert(sched_pick_next(table, MAX_PROCS, 7U) == 7);

    /* Only slot 15 is READY with last_slot = 15 */
    init_table(table);
    table[15].state = (uint32_t)PROC_READY;
    assert(sched_pick_next(table, MAX_PROCS, 15U) == 15);
}

static void test_wrap_around_and_last_slot_15(void)
{
    struct pcb table[MAX_PROCS];
    init_table(table);

    table[2].state = (uint32_t)PROC_READY;
    table[5].state = (uint32_t)PROC_READY;
    table[14].state = (uint32_t)PROC_READY;

    /* From 0 -> 2 -> 5 -> 14 -> wrap to 2 */
    assert(sched_pick_next(table, MAX_PROCS, 0U) == 2);
    assert(sched_pick_next(table, MAX_PROCS, 2U) == 5);
    assert(sched_pick_next(table, MAX_PROCS, 5U) == 14);
    assert(sched_pick_next(table, MAX_PROCS, 14U) == 2);

    /* From last_slot = 15 -> wraps past slot 0 to slot 2 */
    assert(sched_pick_next(table, MAX_PROCS, 15U) == 2);
}

static void test_full_table_round_robin(void)
{
    struct pcb table[MAX_PROCS];
    init_table(table);

    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        table[i].state = (uint32_t)PROC_READY;
    }

    uint32_t cur = 0U;
    for (uint32_t step = 1U; step <= 30U; step++) {
        const int next = sched_pick_next(table, MAX_PROCS, cur);
        const int expected = (int)(((step - 1U) % (MAX_PROCS - 1U)) + 1U);
        assert(next == expected);
        cur = (uint32_t)next;
    }
}

int main(void)
{
    test_invalid_and_empty();
    test_skips_non_ready_states();
    test_single_and_self_wrap();
    test_wrap_around_and_last_slot_15();
    test_full_table_round_robin();

    printf("test_sched: ALL PASS\n");
    return 0;
}
