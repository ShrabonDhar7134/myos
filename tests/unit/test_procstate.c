/*
 * Host unit tests for Experiment 7 Process State Machine (ASan + UBSan):
 *   - Exhaustive 6 x 10 transition table check against independent spec
 *   - Full lifecycles (normal, KILL while READY/BLOCKED, ABORT from NEW)
 *   - Invariants I1..I6 (valid states pass; each violation PANICs)
 *   - 32-entry trace ring buffer wrap, ordering, monotonic seq, and pid filter
 *   - Sleep wake arithmetic across 32-bit tick wraparound (0xFFFFFFFF -> 0)
 */

#include <assert.h>
#include <myos/procstate.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/pcb.h"
#include "core/procevent.h"
#include "stubs/kernel_stubs.h"

static void check_single_transition(uint32_t s, uint32_t ev, int exp)
{
    test_stubs_reset();
    proc_init();

    struct pcb *const p = proc_alloc("exh", 0U);
    assert(p != NULL);
    assert(p->pid == 1U);

    if (s == (uint32_t)PROC_RUNNING) {
        proc_set_current(p);
    }
    if ((s == (uint32_t)PROC_BLOCKED) ||
        ((s == (uint32_t)PROC_RUNNING) && (ev == (uint32_t)PROC_EV_BLOCK))) {
        p->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
        p->wake_tick = 100U;
    }

    proc_test_force_state(p, (enum proc_state)s);

    if (exp >= 0) {
        const int got = proc_apply_event(p, (enum proc_event)ev);
        assert(got == exp);
        assert((int)p->state == exp);
    } else {
        char exp_msg[128];
        (void)snprintf(exp_msg, sizeof(exp_msg),
                       "illegal event %s in state %s (pid %u)",
                       proc_event_name(ev),
                       proc_state_name(s),
                       1U);
        EXPECT_PANIC((void)proc_apply_event(p, (enum proc_event)ev));
        assert(strcmp(g_test_panic_msg, exp_msg) == 0);
    }
}

static void test_exhaustive_matrix(void)
{
    /* Independent specification table from Task 1 (-1 = illegal). */
    static const int expected_next[PROC_STATE_COUNT][PROC_EVENT_COUNT] = {
        /* UNUSED */  { PROC_NEW, -1,         -1,           -1,         -1,           -1,         -1,          -1,          -1,          -1 },
        /* NEW */     { -1,       PROC_READY, -1,           -1,         -1,           -1,         -1,          -1,          -1,          PROC_UNUSED },
        /* READY */   { -1,       -1,         PROC_RUNNING, -1,         -1,           -1,         -1,          PROC_ZOMBIE, -1,          -1 },
        /* RUNNING */ { -1,       -1,         -1,           PROC_READY, PROC_BLOCKED, -1,         PROC_ZOMBIE, PROC_ZOMBIE, -1,          -1 },
        /* BLOCKED */ { -1,       -1,         -1,           -1,         -1,           PROC_READY, -1,          PROC_ZOMBIE, -1,          -1 },
        /* ZOMBIE */  { -1,       -1,         -1,           -1,         -1,           -1,         -1,          -1,          PROC_UNUSED, -1 }
    };

    for (uint32_t s = 0U; s < PROC_STATE_COUNT; s++) {
        for (uint32_t ev = 0U; ev < PROC_EVENT_COUNT; ev++) {
            check_single_transition(s, ev, expected_next[s][ev]);
        }
    }
}

static void test_full_lifecycles(void)
{
    /* 1. Normal path with BLOCK/WAKE and PREEMPT/DISPATCH */
    test_stubs_reset();
    proc_init();
    struct pcb *const p1 = proc_alloc("normal", 0U);
    assert(p1 != NULL);
    assert(p1->state == (uint32_t)PROC_NEW);
    assert(proc_apply_event(p1, PROC_EV_ADMIT) == (int)PROC_READY);
    assert(proc_apply_event(p1, PROC_EV_DISPATCH) == (int)PROC_RUNNING);
    assert(proc_current() == p1);

    p1->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    p1->wake_tick = 50U;
    assert(proc_apply_event(p1, PROC_EV_BLOCK) == (int)PROC_BLOCKED);
    assert(proc_current()->pid == 0U);
    assert(proc_apply_event(p1, PROC_EV_WAKE) == (int)PROC_READY);
    assert(p1->wait_reason == (uint32_t)PROC_WAIT_NONE);
    assert(p1->wake_tick == 0U);

    assert(proc_apply_event(p1, PROC_EV_DISPATCH) == (int)PROC_RUNNING);
    assert(proc_apply_event(p1, PROC_EV_PREEMPT) == (int)PROC_READY);
    assert(proc_apply_event(p1, PROC_EV_DISPATCH) == (int)PROC_RUNNING);
    assert(proc_apply_event(p1, PROC_EV_EXIT) == (int)PROC_ZOMBIE);
    assert(proc_current()->pid == 0U);
    proc_free(p1);
    assert(p1->state == (uint32_t)PROC_UNUSED);
    assert(p1->magic == 0U);

    /* 2. KILL while READY */
    test_stubs_reset();
    proc_init();
    struct pcb *const p2 = proc_alloc("kill_rdy", 0U);
    assert(p2 != NULL);
    assert(proc_apply_event(p2, PROC_EV_ADMIT) == (int)PROC_READY);
    assert(proc_apply_event(p2, PROC_EV_KILL) == (int)PROC_ZOMBIE);
    proc_free(p2);
    assert(p2->state == (uint32_t)PROC_UNUSED);

    /* 3. KILL while BLOCKED (must clear wait_reason and wake_tick) */
    test_stubs_reset();
    proc_init();
    struct pcb *const p3 = proc_alloc("kill_blk", 0U);
    assert(p3 != NULL);
    assert(proc_apply_event(p3, PROC_EV_ADMIT) == (int)PROC_READY);
    assert(proc_apply_event(p3, PROC_EV_DISPATCH) == (int)PROC_RUNNING);
    p3->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    p3->wake_tick = 77U;
    assert(proc_apply_event(p3, PROC_EV_BLOCK) == (int)PROC_BLOCKED);
    assert(proc_apply_event(p3, PROC_EV_KILL) == (int)PROC_ZOMBIE);
    assert(p3->wait_reason == (uint32_t)PROC_WAIT_NONE);
    assert(p3->wake_tick == 0U);
    proc_free(p3);
    assert(p3->state == (uint32_t)PROC_UNUSED);

    /* 4. ABORT from NEW via proc_free */
    test_stubs_reset();
    proc_init();
    struct pcb *const p4 = proc_alloc("aborted", 0U);
    assert(p4 != NULL);
    assert(p4->state == (uint32_t)PROC_NEW);
    proc_free(p4);
    assert(p4->state == (uint32_t)PROC_UNUSED);
    assert(p4->magic == 0U);
}

static void test_invariants(void)
{
    /* Valid states pass */
    test_stubs_reset();
    proc_init();
    proc_check_invariants();

    /* I1: two pid >= 1 processes RUNNING */
    test_stubs_reset();
    proc_init();
    struct pcb *const a = proc_alloc("a", 0U);
    struct pcb *const b = proc_alloc("b", 0U);
    assert((a != NULL) && (b != NULL));
    proc_set_current(a);
    proc_test_force_state(a, PROC_RUNNING);
    proc_test_force_state(b, PROC_RUNNING);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I1") != NULL);

    /* I2a: pid >= 1 is RUNNING, but current is kernel (pid 0) */
    test_stubs_reset();
    proc_init();
    struct pcb *const i2a = proc_alloc("i2a", 0U);
    assert(i2a != NULL);
    proc_test_force_state(i2a, PROC_RUNNING);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I2") != NULL);

    /* I2b: no pid >= 1 RUNNING, but current is non-kernel READY */
    test_stubs_reset();
    proc_init();
    struct pcb *const i2b = proc_alloc("i2b", 0U);
    assert(i2b != NULL);
    proc_test_force_state(i2b, PROC_READY);
    proc_set_current(i2b);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I2") != NULL);

    /* I3a: BLOCKED with wait_reason == NONE */
    test_stubs_reset();
    proc_init();
    struct pcb *const i3a = proc_alloc("i3a", 0U);
    assert(i3a != NULL);
    proc_test_force_state(i3a, PROC_BLOCKED);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I3") != NULL);

    /* I3b: BLOCKED/SLEEP with wake_tick == 0 */
    test_stubs_reset();
    proc_init();
    struct pcb *const i3b = proc_alloc("i3b", 0U);
    assert(i3b != NULL);
    i3b->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    i3b->wake_tick = 0U;
    proc_test_force_state(i3b, PROC_BLOCKED);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I3") != NULL);

    /* I3c: RUNNING with wait_reason set */
    test_stubs_reset();
    proc_init();
    struct pcb *const i3c = proc_alloc("i3c", 0U);
    assert(i3c != NULL);
    i3c->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    i3c->wake_tick = 42U;
    proc_set_current(i3c);
    proc_test_force_state(i3c, PROC_RUNNING);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I3") != NULL);

    /* I3d: PROC_WAIT_MUTEX / PROC_WAIT_SEM / PROC_WAIT_BANKER valid with wait_pid == 0, PANIC if wait_pid != 0 or out of range */
    test_stubs_reset();
    proc_init();
    struct pcb *const i3d = proc_alloc("i3d", 0U);
    assert(i3d != NULL);
    (void)proc_apply_event(i3d, PROC_EV_ADMIT);
    (void)proc_apply_event(i3d, PROC_EV_DISPATCH);
    i3d->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    i3d->wait_pid = 0;
    assert(proc_apply_event(i3d, PROC_EV_BLOCK) == (int)PROC_BLOCKED);
    assert(proc_apply_event(i3d, PROC_EV_WAKE) == (int)PROC_READY);
    assert(proc_apply_event(i3d, PROC_EV_DISPATCH) == (int)PROC_RUNNING);
    i3d->wait_reason = (uint32_t)PROC_WAIT_SEM;
    i3d->wait_pid = 0;
    assert(proc_apply_event(i3d, PROC_EV_BLOCK) == (int)PROC_BLOCKED);
    assert(proc_apply_event(i3d, PROC_EV_WAKE) == (int)PROC_READY);
    assert(proc_apply_event(i3d, PROC_EV_DISPATCH) == (int)PROC_RUNNING);
    i3d->wait_reason = (uint32_t)PROC_WAIT_BANKER;
    i3d->wait_pid = 0;
    assert(proc_apply_event(i3d, PROC_EV_BLOCK) == (int)PROC_BLOCKED);
    i3d->wait_pid = 7;
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I3") != NULL);

    test_stubs_reset();
    proc_init();
    struct pcb *const i3e = proc_alloc("i3e", 0U);
    assert(i3e != NULL);
    i3e->wait_reason = (uint32_t)PROC_WAIT_BANKER + 1U;
    proc_test_force_state(i3e, PROC_BLOCKED);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I3") != NULL);

    /* I4: ZOMBIE is current */
    test_stubs_reset();
    proc_init();
    struct pcb *const i4 = proc_alloc("i4", 0U);
    assert(i4 != NULL);
    proc_test_force_state(i4, PROC_ZOMBIE);
    proc_set_current(i4);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I4") != NULL);

    /* I5: UNUSED slot with non-zero PCB / magic */
    test_stubs_reset();
    proc_init();
    struct pcb *const i5 = proc_alloc("i5", 0U);
    assert(i5 != NULL);
    proc_test_force_state(i5, PROC_UNUSED);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I5") != NULL);

    /* I6: live pid >= 1 process with parent index pointing to UNUSED slot */
    test_stubs_reset();
    proc_init();
    struct pcb *const i6 = proc_alloc("i6", 0U);
    assert(i6 != NULL);
    i6->parent = 5; /* Slot 5 is UNUSED */
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I6") != NULL);
}

static void test_trace_ring_overflow_and_filter(void)
{
    test_stubs_reset();
    proc_init();

    /* PID 1: 25 transitions (ALLOC, ADMIT, DISPATCH, 10x(PREEMPT+DISPATCH), EXIT, REAP) */
    struct pcb *const p1 = proc_alloc("tr1", 0U);
    assert(p1 != NULL);
    (void)proc_apply_event(p1, PROC_EV_ADMIT);
    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    for (uint32_t i = 0U; i < 10U; i++) {
        (void)proc_apply_event(p1, PROC_EV_PREEMPT);
        (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    }
    (void)proc_apply_event(p1, PROC_EV_EXIT);
    proc_free(p1);
    assert(proc_trace_count() == 25U);

    /* PID 2: 15 transitions (ALLOC, ADMIT, DISPATCH, 5x(PREEMPT+DISPATCH), EXIT, REAP) */
    struct pcb *const p2 = proc_alloc("tr2", 0U);
    assert(p2 != NULL);
    (void)proc_apply_event(p2, PROC_EV_ADMIT);
    (void)proc_apply_event(p2, PROC_EV_DISPATCH);
    for (uint32_t i = 0U; i < 5U; i++) {
        (void)proc_apply_event(p2, PROC_EV_PREEMPT);
        (void)proc_apply_event(p2, PROC_EV_DISPATCH);
    }
    (void)proc_apply_event(p2, PROC_EV_EXIT);
    proc_free(p2);

    /* Total = 40 transitions; ring holds newest 32 (seq #9..#40). */
    assert(proc_trace_count() == PROC_TRACE_CAP);

    test_stubs_clear_kprintf();
    proc_trace_dump_pid(1U);
    assert(strstr(g_test_kprintf_buf, "#8 pid=1") == NULL);
    assert(strstr(g_test_kprintf_buf, "#9 pid=1") != NULL);
    assert(strstr(g_test_kprintf_buf, "#25 pid=1 ZOMBIE -> UNUSED (REAP)\n") != NULL);
    assert(strstr(g_test_kprintf_buf, "pid=2") == NULL);

    /* Verify strictly increasing seq numbers across all 17 lines of pid=1 */
    uint32_t expected_seq = 9U;
    const char *cursor = g_test_kprintf_buf;
    while (*cursor != '\0') {
        uint32_t seq = 0U;
        uint32_t pid = 0U;
        assert(sscanf(cursor, "#%u pid=%u", &seq, &pid) == 2);
        assert(seq == expected_seq);
        assert(pid == 1U);
        expected_seq++;
        const char *const nl = strchr(cursor, '\n');
        assert(nl != NULL);
        cursor = nl + 1;
    }
    assert(expected_seq == 26U);

    test_stubs_clear_kprintf();
    proc_trace_dump_pid(2U);
    assert(strstr(g_test_kprintf_buf, "pid=1") == NULL);
    assert(strstr(g_test_kprintf_buf, "#26 pid=2 UNUSED -> NEW (ALLOC)\n") != NULL);
    assert(strstr(g_test_kprintf_buf, "#40 pid=2 ZOMBIE -> UNUSED (REAP)\n") != NULL);

    expected_seq = 26U;
    cursor = g_test_kprintf_buf;
    while (*cursor != '\0') {
        uint32_t seq = 0U;
        uint32_t pid = 0U;
        assert(sscanf(cursor, "#%u pid=%u", &seq, &pid) == 2);
        assert(seq == expected_seq);
        assert(pid == 2U);
        expected_seq++;
        const char *const nl = strchr(cursor, '\n');
        assert(nl != NULL);
        cursor = nl + 1;
    }
    assert(expected_seq == 41U);
}

static void test_sleep_wake_wraparound(void)
{
    /* Case 1: wake_tick wraps across 0xFFFFFFFF -> 1U */
    test_stubs_reset();
    g_test_ticks = 0xFFFFFFFCU;
    proc_init();
    struct pcb *const p = proc_alloc("wrap1", 0U);
    assert(p != NULL);
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    p->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    p->wake_tick = g_test_ticks + 5U; /* 1U */
    assert(p->wake_tick == 1U);
    (void)proc_apply_event(p, PROC_EV_BLOCK);

    g_test_ticks = 0xFFFFFFFDU;
    proc_wake_expired();
    assert(p->state == (uint32_t)PROC_BLOCKED);

    g_test_ticks = 0xFFFFFFFFU;
    proc_wake_expired();
    assert(p->state == (uint32_t)PROC_BLOCKED);

    g_test_ticks = 0x00000000U;
    proc_wake_expired();
    assert(p->state == (uint32_t)PROC_BLOCKED);

    g_test_ticks = 0x00000001U;
    proc_wake_expired();
    assert(p->state == (uint32_t)PROC_READY);
    assert(p->wait_reason == (uint32_t)PROC_WAIT_NONE);
    assert(p->wake_tick == 0U);
    (void)proc_apply_event(p, PROC_EV_KILL);
    proc_free(p);

    /* Case 2: wake_tick == 0xFFFFFFFFU, woken strictly after wrap (0x00000002U) */
    test_stubs_reset();
    g_test_ticks = 0xFFFFFFFEU;
    proc_init();
    struct pcb *const p2 = proc_alloc("wrap2", 0U);
    assert(p2 != NULL);
    (void)proc_apply_event(p2, PROC_EV_ADMIT);
    (void)proc_apply_event(p2, PROC_EV_DISPATCH);
    p2->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    p2->wake_tick = 0xFFFFFFFFU;
    (void)proc_apply_event(p2, PROC_EV_BLOCK);

    proc_wake_expired();
    assert(p2->state == (uint32_t)PROC_BLOCKED);

    g_test_ticks = 0x00000002U;
    proc_wake_expired();
    assert(p2->state == (uint32_t)PROC_READY);
    (void)proc_apply_event(p2, PROC_EV_KILL);
    proc_free(p2);
}

int main(void)
{
    test_exhaustive_matrix();
    test_full_lifecycles();
    test_invariants();
    test_trace_ring_overflow_and_filter();
    test_sleep_wake_wraparound();

    printf("test_procstate: ALL PASS\n");
    return 0;
}
