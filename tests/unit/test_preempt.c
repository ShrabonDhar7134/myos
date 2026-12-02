/*
 * Host unit tests for Experiment 9 timer-driven preemption & quantum accounting
 * (ASan + UBSan).
 *
 * Links real kernel/drivers/pit.c, kernel/arch/x86/irq.c, kernel/core/sched.c,
 * kernel/core/pcb.c, kernel/core/user.c, kernel/syscall/syscall.c, and
 * kernel/syscall/uaccess.c with minimal hardware/swtch stubs.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/procstate.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/hal.h"
#include "arch/x86/gdt.h"
#include "arch/x86/irq.h"
#include "arch/x86/swtch.h"
#include "arch/x86/trapframe.h"
#include "arch/x86/tss.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "exception.h"
#include "pic.h"
#include "pit.h"
#include "stubs/kernel_stubs.h"
#include "user.h"

#define TEST_USER_MEM_BYTES (USER_CODE_OFFSET + 4096U)
#define KERNEL_CS           0x08U

static struct cpu_ctx s_sched_dummy_ctx;
static struct cpu_ctx s_proc_dummy_ctx[MAX_PROCS];

static uint32_t s_eoi_count = 0U;
static uint32_t s_last_eoi_irq = 0xFFFFFFFFU;
static uint32_t s_eoi_at_switch_out = 0U;
static uint32_t s_switch_out_count = 0U;
static uint32_t s_exception_count = 0U;

typedef void (*sim_dispatch_fn_t)(struct pcb *p);
static sim_dispatch_fn_t s_sim_dispatch = NULL;
static bool s_inside_user_sim = false;

void proc_first_entry(void)
{
}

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

void hal_outb(uint16_t port, uint8_t val)
{
    (void)port;
    (void)val;
}

void pic_send_eoi(uint8_t irq)
{
    s_eoi_count++;
    s_last_eoi_irq = (uint32_t)irq;
}

bool pic_handle_spurious(uint8_t irq)
{
    (void)irq;
    return false;
}

void exception_handler(const struct trapframe *tf)
{
    (void)tf;
    s_exception_count++;
}

void swtch(struct cpu_ctx **old_ctx, struct cpu_ctx *new_ctx)
{
    assert(old_ctx != NULL);

    if (old_ctx == &g_sched_ctx) {
        /* Scheduler loop dispatching current user process. */
        *old_ctx = &s_sched_dummy_ctx;
        if (s_sim_dispatch != NULL) {
            struct pcb *const p = proc_current();
            assert((p != NULL) && (p->pid != 0U));
            s_inside_user_sim = true;
            s_sim_dispatch(p);
            s_inside_user_sim = false;
        }
        return;
    }

    /* User process switching back to scheduler loop. */
    assert(new_ctx == &s_sched_dummy_ctx);
    assert(s_inside_user_sim);
    const struct pcb *const cur = proc_current();
    assert((cur != NULL) && (cur->slot < MAX_PROCS));
    *old_ctx = &s_proc_dummy_ctx[cur->slot];
    s_switch_out_count++;
    s_eoi_at_switch_out = s_eoi_count;
}

static struct trapframe make_irq0_tf(uint32_t cs)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.vector = IRQ_BASE_VECTOR + PIT_IRQ;
    tf.cs = cs;
    tf.ds = (cs == USER_CS) ? USER_DS : 0x10U;
    tf.es = tf.ds;
    tf.fs = tf.ds;
    tf.gs = tf.ds;
    tf.ss = (cs == USER_CS) ? USER_DS : 0x10U;
    tf.eflags = 0x202U;
    return tf;
}

static void reset_test_env(void)
{
    test_stubs_reset();
    proc_init();
    pit_init();
    s_eoi_count = 0U;
    s_last_eoi_irq = 0xFFFFFFFFU;
    s_eoi_at_switch_out = 0U;
    s_switch_out_count = 0U;
    s_exception_count = 0U;
    s_sim_dispatch = NULL;
    s_inside_user_sim = false;
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        memset(&s_proc_dummy_ctx[i], 0, sizeof(s_proc_dummy_ctx[i]));
    }
}

/* Cases 1-5: quantum init, decrement, expiration, no underflow, no early resched */
static void test_quantum_init_dec_expire_no_underflow(void)
{
    reset_test_env();

    const struct pcb *const k = proc_find(0U);
    assert(k != NULL);
    assert(k->time_slice == 0U);

    struct pcb *const p1 = proc_alloc("p1", 0U);
    assert(p1 != NULL);
    assert(p1->time_slice == SCHED_QUANTUM_TICKS);
    assert(p1->time_slice == 3U);

    (void)proc_apply_event(p1, PROC_EV_ADMIT);
    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    proc_set_current(p1);

    const struct trapframe r3_tf = make_irq0_tf(USER_CS);

    sched_account_quantum_tick(&r3_tf);
    assert(p1->time_slice == 2U);
    assert(!sched_resched_pending());

    sched_account_quantum_tick(&r3_tf);
    assert(p1->time_slice == 1U);
    assert(!sched_resched_pending());

    sched_account_quantum_tick(&r3_tf);
    assert(p1->time_slice == 0U);
    assert(sched_resched_pending());

    /* Extra tick while time_slice == 0 must NOT underflow UINT32_MAX */
    sched_account_quantum_tick(&r3_tf);
    assert(p1->time_slice == 0U);
    assert(sched_resched_pending());

    /* With no other READY process, sched_maybe_preempt reloads & clears flag */
    sched_maybe_preempt(&r3_tf);
    assert(!sched_resched_pending());
    assert(p1->state == (uint32_t)PROC_RUNNING);
    assert(p1->time_slice == SCHED_QUANTUM_TICKS);
}

/* Cases 6-9 & 13: Ring-0, PID 0, BLOCKED, ZOMBIE, pending-flag safety */
static void test_non_preemptible_contexts(void)
{
    reset_test_env();

    struct pcb *const k = proc_find(0U);
    struct pcb *const p1 = proc_alloc("p1", 0U);
    struct pcb *const p2 = proc_alloc("p2", 0U);
    assert((k != NULL) && (p1 != NULL) && (p2 != NULL));
    (void)proc_apply_event(p1, PROC_EV_ADMIT);
    (void)proc_apply_event(p2, PROC_EV_ADMIT);

    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    proc_set_current(p1);
    assert(p1->time_slice == SCHED_QUANTUM_TICKS);

    struct trapframe r0_tf = make_irq0_tf(KERNEL_CS);
    struct trapframe r3_tf = make_irq0_tf(USER_CS);

    /* Case 6: Ring-0 interrupt leaves user quantum untouched and does not preempt */
    isr_dispatch(&r0_tf);
    assert(s_eoi_count == 1U);
    assert(p1->time_slice == SCHED_QUANTUM_TICKS);
    assert(!sched_resched_pending());
    assert(p1->state == (uint32_t)PROC_RUNNING);

    sched_request_resched();
    sched_maybe_preempt(&r0_tf);
    assert(p1->state == (uint32_t)PROC_RUNNING);
    assert(sched_resched_pending());
    /* Consume via Ring-3 check with p1 RUNNING and p2 READY? First clear cleanly via PID 0 check */

    /* Case 7: PID 0 must never be accounted or preempted */
    proc_set_current(k);
    sched_account_quantum_tick(&r3_tf);
    assert(k->time_slice == 0U);
    sched_maybe_preempt(&r3_tf);
    assert(!sched_resched_pending());
    assert(k->state == (uint32_t)PROC_RUNNING);

    /* Case 8: BLOCKED process must never be accounted or preempted */
    proc_set_current(p1);
    p1->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    p1->wake_tick = 50U;
    (void)proc_apply_event(p1, PROC_EV_BLOCK);
    proc_set_current(p1);
    sched_account_quantum_tick(&r3_tf);
    assert(p1->time_slice == SCHED_QUANTUM_TICKS);
    assert(!sched_resched_pending());

    sched_request_resched();
    sched_maybe_preempt(&r3_tf);
    assert(p1->state == (uint32_t)PROC_BLOCKED);
    assert(!sched_resched_pending());

    /* Case 9: ZOMBIE process must never be accounted or preempted */
    proc_set_current(k);
    (void)proc_apply_event(p1, PROC_EV_KILL);
    proc_set_current(p1);
    sched_account_quantum_tick(&r3_tf);
    assert(p1->time_slice == SCHED_QUANTUM_TICKS);
    assert(!sched_resched_pending());

    sched_request_resched();
    sched_maybe_preempt(&r3_tf);
    assert(p1->state == (uint32_t)PROC_ZOMBIE);
    assert(!sched_resched_pending());
    proc_set_current(k);
}

/* Case 10: No unnecessary switch when sole runnable process hits quantum 0 */
static uint32_t s_sole_steps = 0U;

static void sim_sole_process(struct pcb *p)
{
    s_sole_steps++;
    assert(p->time_slice == SCHED_QUANTUM_TICKS);

    struct trapframe r3_tf = make_irq0_tf(USER_CS);
    /* Run 4 Ring-3 timer interrupts without any other READY process */
    for (uint32_t i = 0U; i < 4U; i++) {
        isr_dispatch(&r3_tf);
        assert(p->state == (uint32_t)PROC_RUNNING);
        assert(!sched_resched_pending());
    }
    /* Tick 3 reloaded quantum to 3; Tick 4 decremented 3 -> 2; zero switches out */
    assert(p->time_slice == 2U);
    assert(s_switch_out_count == 0U);
    assert(s_eoi_count == 4U);

    p->exit_status = 42;
    (void)proc_apply_event(p, PROC_EV_EXIT);
    sched();
}

static void test_sole_runner_reloads_without_switch(void)
{
    reset_test_env();
    s_sole_steps = 0U;

    struct pcb *const p1 = proc_alloc("sole", 0U);
    struct pcb *const blocker = proc_alloc("blk", 0U);
    assert((p1 != NULL) && (blocker != NULL));
    p1->ctx = &s_proc_dummy_ctx[p1->slot];
    blocker->ctx = &s_proc_dummy_ctx[blocker->slot];
    (void)proc_apply_event(p1, PROC_EV_ADMIT);
    (void)proc_apply_event(blocker, PROC_EV_ADMIT);

    /* Put blocker in BLOCKED so only p1 is runnable */
    (void)proc_apply_event(blocker, PROC_EV_DISPATCH);
    blocker->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    blocker->wake_tick = 100U;
    (void)proc_apply_event(blocker, PROC_EV_BLOCK);

    s_sim_dispatch = sim_sole_process;
    /* Run scheduler loop? Wait: blocker is BLOCKED, so unblock it or exit sole.
     * Note: if blocker remains BLOCKED after p1 exits, sched_run() would loop
     * hal_wait_for_interrupt(), so wake blocker to exit right after sole finishes. */
    const uint32_t p1_pid = p1->pid;

    /* Put blocker unused instead for clean sched_run() termination after p1 exits */
    (void)proc_apply_event(blocker, PROC_EV_KILL);
    proc_free(blocker);

    sched_run();

    assert(s_sole_steps == 1U);
    assert(s_switch_out_count == 1U); /* Only the final EXIT switch */
    int status = -1;
    assert(sched_take_exit_status(p1_pid, &status) && (status == 42));
}

/* Cases 11, 12, 13: Two-process round-robin preemption, EOI-before-switch, yield reload */
static uint32_t s_rr_order[16];
static uint32_t s_rr_len = 0U;
static uint32_t s_p1_dispatches = 0U;
static uint32_t s_p2_dispatches = 0U;

static void sim_round_robin_preempt(struct pcb *p)
{
    assert(s_rr_len < 16U);
    s_rr_order[s_rr_len++] = p->pid;

    /* Every dispatch receives fresh SCHED_QUANTUM_TICKS and clears resched */
    assert(p->time_slice == SCHED_QUANTUM_TICKS);
    assert(!sched_resched_pending());

    struct trapframe r3_tf = make_irq0_tf(USER_CS);

    if (p->pid == 1U) {
        s_p1_dispatches++;
        if (s_p1_dispatches == 1U) {
            /* Consume full 3-tick quantum -> deferred preemption must run after EOI */
            const uint32_t before_eoi = s_eoi_count;
            isr_dispatch(&r3_tf);
            assert((p->time_slice == 2U) && !sched_resched_pending());
            isr_dispatch(&r3_tf);
            assert((p->time_slice == 1U) && !sched_resched_pending());
            isr_dispatch(&r3_tf);
            /* Here sched_run re-entered and returned; EOI ran ONCE before switch */
            assert(s_eoi_at_switch_out == before_eoi + 3U);
            assert(s_eoi_count == before_eoi + 3U);
            assert(p->state != (uint32_t)PROC_UNUSED);
            return;
        }
        if (s_p1_dispatches == 2U) {
            /* Cooperatively yield after 1 tick -> must get fresh quantum next dispatch */
            isr_dispatch(&r3_tf);
            assert(p->time_slice == 2U);
            (void)proc_apply_event(p, PROC_EV_PREEMPT);
            sched();
            return;
        }
        /* Third dispatch: verify fresh quantum after yield, then exit */
        p->exit_status = 11;
        (void)proc_apply_event(p, PROC_EV_EXIT);
        sched();
        return;
    }

    if (p->pid == 2U) {
        s_p2_dispatches++;
        if (s_p2_dispatches == 1U) {
            isr_dispatch(&r3_tf);
            isr_dispatch(&r3_tf);
            isr_dispatch(&r3_tf);
            return;
        }
        p->exit_status = 22;
        (void)proc_apply_event(p, PROC_EV_EXIT);
        sched();
        return;
    }
}

static void test_preempt_round_robin_and_eoi_order(void)
{
    reset_test_env();
    memset(s_rr_order, 0, sizeof(s_rr_order));
    s_rr_len = 0U;
    s_p1_dispatches = 0U;
    s_p2_dispatches = 0U;

    struct pcb *const p1 = proc_alloc("rr1", 0U);
    struct pcb *const p2 = proc_alloc("rr2", 0U);
    assert((p1 != NULL) && (p2 != NULL));
    assert((p1->pid == 1U) && (p2->pid == 2U));
    p1->ctx = &s_proc_dummy_ctx[p1->slot];
    p2->ctx = &s_proc_dummy_ctx[p2->slot];
    (void)proc_apply_event(p1, PROC_EV_ADMIT);
    (void)proc_apply_event(p2, PROC_EV_ADMIT);

    s_sim_dispatch = sim_round_robin_preempt;
    sched_run();

    /* Strict round-robin: 1 -> 2 -> 1 -> 2 -> 1 */
    assert(s_rr_len == 5U);
    assert(s_rr_order[0] == 1U);
    assert(s_rr_order[1] == 2U);
    assert(s_rr_order[2] == 1U);
    assert(s_rr_order[3] == 2U);
    assert(s_rr_order[4] == 1U);
    assert(!sched_resched_pending());

    int st1 = 0;
    int st2 = 0;
    assert(sched_take_exit_status(1U, &st1) && (st1 == 11));
    assert(sched_take_exit_status(2U, &st2) && (st2 == 22));
}

/* Cases 14 & 15: Fork child vs parent quantum & Exec quantum preservation */
static void test_fork_and_exec_quantum(void)
{
    static uint8_t parent_mem[TEST_USER_MEM_BYTES];
    static uint8_t child_mem[TEST_USER_MEM_BYTES];
    static const uint8_t target_code[8] = {0x90U, 0x90U, 0xC3U, 0x00U};
    const struct user_image exec_img = {
        .data = target_code,
        .size = sizeof(target_code),
        .entry_offset = 0U,
        .name = "target"
    };

    reset_test_env();
    memset(parent_mem, 0x5AU, sizeof(parent_mem));
    memset(child_mem, 0x00U, sizeof(child_mem));

    struct pcb *const parent = proc_alloc("parent", 0U);
    assert(parent != NULL);
    (void)proc_apply_event(parent, PROC_EV_ADMIT);
    (void)proc_apply_event(parent, PROC_EV_DISPATCH);
    proc_set_current(parent);

    /* Consume 2 ticks -> parent has 1 tick left */
    struct trapframe r3_tf = make_irq0_tf(USER_CS);
    sched_account_quantum_tick(&r3_tf);
    sched_account_quantum_tick(&r3_tf);
    assert(parent->time_slice == 1U);

    /* Fork: child receives full quantum; parent retains remaining 1 tick */
    struct pcb *child = NULL;
    const int32_t fork_rc = proc_fork_impl(&r3_tf, child_mem, parent_mem,
                                           TEST_USER_MEM_BYTES, &child);
    assert((fork_rc > 0) && (child != NULL));
    assert(child->time_slice == SCHED_QUANTUM_TICKS);
    assert(parent->time_slice == 1U);

    /* Exec: caller preserves its remaining 1 tick */
    const int32_t exec_rc = proc_exec_impl(&r3_tf, &exec_img, parent_mem,
                                           TEST_USER_MEM_BYTES);
    assert(exec_rc == 0);
    assert(parent->time_slice == 1U);
}

/* Case 16: Sleeper & waiter wakeup get fresh quantum when dispatched again */
static uint32_t s_wake_phase = 0U;

static void sim_wake_dispatch(struct pcb *p)
{
    /* Every dispatch after waking must reload SCHED_QUANTUM_TICKS */
    assert(p->time_slice == SCHED_QUANTUM_TICKS);

    if (s_wake_phase == 0U) {
        s_wake_phase = 1U;
        struct trapframe r3_tf = make_irq0_tf(USER_CS);
        sched_account_quantum_tick(&r3_tf);
        sched_account_quantum_tick(&r3_tf);
        assert(p->time_slice == 1U);

        p->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
        p->wake_tick = pit_ticks() + 2U;
        (void)proc_apply_event(p, PROC_EV_BLOCK);

        /* Advance PIT twice from Ring 0 idle context -> triggers PROC_EV_WAKE */
        struct trapframe r0_tf = make_irq0_tf(KERNEL_CS);
        isr_dispatch(&r0_tf);
        isr_dispatch(&r0_tf);
        assert(p->state == (uint32_t)PROC_READY);

        sched();
        return;
    }

    assert(s_wake_phase == 1U);
    s_wake_phase = 2U;
    p->exit_status = 77;
    (void)proc_apply_event(p, PROC_EV_EXIT);
    sched();
}

static void test_wakeup_quantum_reload(void)
{
    reset_test_env();
    s_wake_phase = 0U;

    struct pcb *const slp = proc_alloc("slp", 0U);
    assert(slp != NULL);
    const uint32_t slp_pid = slp->pid;
    slp->ctx = &s_proc_dummy_ctx[slp->slot];
    (void)proc_apply_event(slp, PROC_EV_ADMIT);

    s_sim_dispatch = sim_wake_dispatch;
    sched_run();

    assert(s_wake_phase == 2U);
    int st = 0;
    assert(sched_take_exit_status(slp_pid, &st) && (st == 77));
}

/* Case 16b: Waiting parent woken by child exit receives fresh quantum on redispatch */
static uint32_t s_parent_wake_step = 0U;

static void sim_wait_wake_dispatch(struct pcb *p)
{
    assert(p->time_slice == SCHED_QUANTUM_TICKS);

    if (strcmp(p->name, "waiter") == 0) {
        if (s_parent_wake_step == 0U) {
            s_parent_wake_step = 1U;
            struct trapframe r3_tf = make_irq0_tf(USER_CS);
            sched_account_quantum_tick(&r3_tf);
            assert(p->time_slice == 2U);

            p->wait_reason = (uint32_t)PROC_WAIT_CHILD;
            p->wait_pid = -1;
            (void)proc_apply_event(p, PROC_EV_BLOCK);
            sched();
            return;
        }
        assert(s_parent_wake_step == 1U);
        s_parent_wake_step = 2U;
        p->exit_status = 55;
        (void)proc_apply_event(p, PROC_EV_EXIT);
        sched();
        return;
    }

    /* Child exits cleanly, waking blocked waiter */
    p->exit_status = 3;
    (void)proc_apply_event(p, PROC_EV_EXIT);
    sched();
}

static void test_wait_child_wakeup_quantum(void)
{
    reset_test_env();
    s_parent_wake_step = 0U;

    struct pcb *const parent = proc_alloc("waiter", 0U);
    assert(parent != NULL);
    const uint32_t parent_pid = parent->pid;
    parent->ctx = &s_proc_dummy_ctx[parent->slot];
    (void)proc_apply_event(parent, PROC_EV_ADMIT);

    struct pcb *const child = proc_alloc("child", parent_pid);
    assert(child != NULL);
    child->ctx = &s_proc_dummy_ctx[child->slot];
    (void)proc_apply_event(child, PROC_EV_ADMIT);

    s_sim_dispatch = sim_wait_wake_dispatch;
    sched_run();

    assert(s_parent_wake_step == 2U);
    int st = 0;
    assert(sched_take_exit_status(parent_pid, &st) && (st == 55));
}

int main(void)
{
    test_quantum_init_dec_expire_no_underflow();
    test_non_preemptible_contexts();
    test_sole_runner_reloads_without_switch();
    test_preempt_round_robin_and_eoi_order();
    test_fork_and_exec_quantum();
    test_wakeup_quantum_reload();
    test_wait_child_wakeup_quantum();

    printf("test_preempt: ALL PASS\n");
    return 0;
}
