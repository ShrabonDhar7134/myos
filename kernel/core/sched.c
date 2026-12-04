/*
 * MyOS Cooperative Round-Robin Scheduler Core (Experiment 8a)
 *
 * Implements:
 *   - Pure host-testable dispatch selection sched_pick_next() (ADR-023)
 *   - Kernel scheduler loop sched_run() on g_sched_ctx (ADR-021, ADR-022)
 *   - Cooperative context yield/block/exit handoff sched()
 *   - Invariant I7: g_sched_ctx != NULL while any user process is active in
 *     the scheduler loop
 */

#include "core/sched.h"
#include "arch/hal.h"
#include "arch/x86/gdt.h"
#include "arch/x86/swtch.h"
#include "arch/x86/trapframe.h"
#include "arch/x86/tss.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "panic.h"
#include <myos/procstate.h>
#if defined(TEST_IPC_CLEANUP) || defined(TEST_SYNC_CLEANUP) || defined(TEST_BANKER_CLEANUP)
#include <myos/usermode.h>
#endif
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct sched_exit_record {
    uint32_t pid;
    uint32_t seq;
    int status;
    bool valid;
};

struct cpu_ctx *g_sched_ctx = NULL;

static struct pcb *s_running_user = NULL;
static uint32_t s_last_slot = 0U;
static volatile bool s_need_resched = false;
static struct sched_exit_record s_reaped[MAX_PROCS];
static uint32_t s_reaped_seq = 1U;

#if defined(TEST_USER_SUITE) || defined(TEST_EXP13_PF)
static uint32_t s_keep_zombie_mask = 0U;

void sched_set_keep_zombie(uint32_t slot, bool keep)
{
    if ((slot == 0U) || (slot >= MAX_PROCS)) {
        return;
    }
    if (keep) {
        s_keep_zombie_mask |= (1U << slot);
    } else {
        s_keep_zombie_mask &= ~(1U << slot);
    }
}
#endif

#ifdef TEST_SCHED_SMASH
static bool s_sched_smash_armed = false;
static bool s_sched_smashed_once = false;

void sched_arm_smash_test(void)
{
    s_sched_smash_armed = true;
}

static void smash_first_blocked_canary(void)
{
    if (!s_sched_smash_armed || s_sched_smashed_once) {
        return;
    }
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        struct pcb *const victim = proc_slot(i);
        if (victim->state == (uint32_t)PROC_BLOCKED) {
            *(volatile uint32_t *)victim->kstack_base = 0xDEADBEEFU;
            s_sched_smashed_once = true;
            return;
        }
    }
}
#endif

#ifdef TEST_IPC_CLEANUP
static bool s_ipc_cleanup_armed = false;

void sched_arm_ipc_cleanup_test(void)
{
    s_ipc_cleanup_armed = true;
}

static void kill_first_ipc_blocked(void)
{
    if (!s_ipc_cleanup_armed) {
        return;
    }
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        struct pcb *const victim = proc_slot(i);
        if ((victim->state == (uint32_t)PROC_BLOCKED) &&
            ((victim->wait_reason == (uint32_t)PROC_WAIT_IPC_RECV) ||
             (victim->wait_reason == (uint32_t)PROC_WAIT_IPC_SEND))) {
            victim->exit_status = USER_STATUS_WATCHDOG;
            (void)proc_apply_event(victim, PROC_EV_KILL);
            s_ipc_cleanup_armed = false;
            return;
        }
    }
}
#endif

#ifdef TEST_SYNC_CLEANUP
static enum sched_sync_cleanup_mode s_sync_cleanup_mode = SCHED_SYNC_CLEANUP_NONE;
static bool s_sync_ready_saw_waiters = false;

void sched_arm_sync_cleanup_test(enum sched_sync_cleanup_mode mode)
{
    s_sync_cleanup_mode = mode;
    s_sync_ready_saw_waiters = false;
}

static uint32_t count_blocked_with_reason(enum proc_wait_reason reason)
{
    uint32_t n = 0U;
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        const struct pcb *const p = proc_slot(i);
        if ((p->state == (uint32_t)PROC_BLOCKED) &&
            (p->wait_reason == (uint32_t)reason)) {
            n++;
        }
    }
    return n;
}

static void handle_sync_cleanup_blocked_hook(void)
{
    if (s_sync_cleanup_mode == SCHED_SYNC_CLEANUP_SEM_READY) {
        if (count_blocked_with_reason(PROC_WAIT_SEM) >= 2U) {
            s_sync_ready_saw_waiters = true;
        }
        return;
    }

    enum proc_wait_reason target = PROC_WAIT_NONE;
    if (s_sync_cleanup_mode == SCHED_SYNC_CLEANUP_MUTEX_BLOCKED) {
        target = PROC_WAIT_MUTEX;
    } else if (s_sync_cleanup_mode == SCHED_SYNC_CLEANUP_SEM_BLOCKED) {
        target = PROC_WAIT_SEM;
    } else {
        return;
    }

    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        struct pcb *const victim = proc_slot(i);
        if ((victim->state == (uint32_t)PROC_BLOCKED) &&
            (victim->wait_reason == (uint32_t)target)) {
            victim->exit_status = USER_STATUS_WATCHDOG;
            (void)proc_apply_event(victim, PROC_EV_KILL);
            s_sync_cleanup_mode = SCHED_SYNC_CLEANUP_NONE;
            return;
        }
    }
}

static bool maybe_kill_sync_ready_waiter(struct pcb *p)
{
    if ((s_sync_cleanup_mode == SCHED_SYNC_CLEANUP_SEM_READY) &&
        s_sync_ready_saw_waiters && (p->slot > 1U) &&
        (p->state == (uint32_t)PROC_READY)) {
        p->exit_status = USER_STATUS_WATCHDOG;
        (void)proc_apply_event(p, PROC_EV_KILL);
        s_sync_cleanup_mode = SCHED_SYNC_CLEANUP_NONE;
        s_sync_ready_saw_waiters = false;
        return true;
    }
    return false;
}
#endif

#ifdef TEST_BANKER_CLEANUP
static enum sched_banker_cleanup_mode s_banker_cleanup_mode = SCHED_BANKER_CLEANUP_NONE;
static uint32_t s_banker_ready_target_pid = 0U;

void sched_arm_banker_cleanup_test(enum sched_banker_cleanup_mode mode)
{
    s_banker_cleanup_mode = mode;
    s_banker_ready_target_pid = 0U;
}

static void handle_banker_cleanup_blocked_hook(void)
{
    if (s_banker_cleanup_mode == SCHED_BANKER_CLEANUP_NONE) {
        return;
    }
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        struct pcb *const victim = proc_slot(i);
        if ((victim->state == (uint32_t)PROC_BLOCKED) &&
            (victim->wait_reason == (uint32_t)PROC_WAIT_BANKER)) {
            if (s_banker_cleanup_mode == SCHED_BANKER_CLEANUP_PREGRANT_READY) {
                s_banker_ready_target_pid = victim->pid;
                return;
            }
            victim->exit_status = USER_STATUS_WATCHDOG;
            (void)proc_apply_event(victim, PROC_EV_KILL);
            s_banker_cleanup_mode = SCHED_BANKER_CLEANUP_NONE;
            return;
        }
    }
}

static bool maybe_kill_banker_ready_waiter(struct pcb *p)
{
    if ((s_banker_cleanup_mode == SCHED_BANKER_CLEANUP_PREGRANT_READY) &&
        (s_banker_ready_target_pid != 0U) &&
        (p->pid == s_banker_ready_target_pid) &&
        (p->state == (uint32_t)PROC_READY)) {
        p->exit_status = USER_STATUS_WATCHDOG;
        (void)proc_apply_event(p, PROC_EV_KILL);
        s_banker_cleanup_mode = SCHED_BANKER_CLEANUP_NONE;
        s_banker_ready_target_pid = 0U;
        return true;
    }
    return false;
}
#endif

static void record_reaped_status(uint32_t pid, int status)
{
    const uint32_t seq = s_reaped_seq++;
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        if (s_reaped[i].valid && (s_reaped[i].pid == pid)) {
            s_reaped[i].seq = seq;
            s_reaped[i].status = status;
            return;
        }
    }
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        if (!s_reaped[i].valid) {
            s_reaped[i].pid = pid;
            s_reaped[i].seq = seq;
            s_reaped[i].status = status;
            s_reaped[i].valid = true;
            return;
        }
    }
    /* Evict the oldest uncollected entry if > MAX_PROCS exits occur without lookup. */
    uint32_t oldest_idx = 0U;
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        if ((int32_t)(s_reaped[i].seq - s_reaped[oldest_idx].seq) < 0) {
            oldest_idx = i;
        }
    }
    s_reaped[oldest_idx].pid = pid;
    s_reaped[oldest_idx].seq = seq;
    s_reaped[oldest_idx].status = status;
    s_reaped[oldest_idx].valid = true;
}

bool sched_take_exit_status(uint32_t pid, int *status_out)
{
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        if (s_reaped[i].valid && (s_reaped[i].pid == pid)) {
            if (status_out != NULL) {
                *status_out = s_reaped[i].status;
            }
            s_reaped[i].valid = false;
            s_reaped[i].pid = 0U;
            s_reaped[i].status = 0;
            return true;
        }
    }
    return false;
}

int sched_pick_next(const struct pcb *table, uint32_t nslots, uint32_t last_slot)
{
    if ((table == NULL) || (nslots <= 1U)) {
        return -1;
    }

    const uint32_t start = (last_slot < nslots) ? last_slot : 0U;
    for (uint32_t step = 1U; step <= nslots; step++) {
        const uint32_t idx = (start + step) % nslots;
        if (idx == 0U) {
            continue;
        }
        if (table[idx].state == (uint32_t)PROC_READY) {
            return (int)idx;
        }
    }
    return -1;
}

static bool has_blocked_process(const struct pcb *table)
{
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        if (table[i].state == (uint32_t)PROC_BLOCKED) {
            return true;
        }
    }
    return false;
}

static void reap_kernel_zombies(void)
{
    bool reaped_any = false;
    do {
        reaped_any = false;
        for (uint32_t i = 1U; i < MAX_PROCS; i++) {
            struct pcb *const p = proc_slot(i);
            if ((p->state == (uint32_t)PROC_ZOMBIE) && (p->ppid == 0U)) {
                record_reaped_status(p->pid, p->exit_status);
#if defined(TEST_USER_SUITE) || defined(TEST_EXP13_PF)
                if ((s_keep_zombie_mask & (1U << i)) != 0U) {
                    continue;
                }
#endif
                proc_free(p);
                reaped_any = true;
            }
        }
    } while (reaped_any);
}

static void proc_activate(struct pcb *p)
{
    /*
     * Pre-P4 fail-closed boundary: until the scheduler switches CR3 on context
     * switch, refuse to load a private-aspace GDT base or enter Ring 3 unless
     * that process's private page directory is already active in CR3.
     */
    if (p->aspace.valid) {
        const uint32_t active_cr3 = hal_read_cr3();
        if ((p->aspace.pd_pa == 0U) || (active_cr3 != p->aspace.pd_pa)) {
            PANIC("proc_activate: private aspace CR3 mismatch (pid=%u pd=0x%08x cr3=0x%08x)",
                  (unsigned int)p->pid, (unsigned int)p->aspace.pd_pa,
                  (unsigned int)active_cr3);
        }
    }
    /* Centralize per-dispatch quantum & pending-resched reset on every switch in. */
    p->time_slice = SCHED_QUANTUM_TICKS;
    s_need_resched = false;
    proc_set_current(p);
    gdt_set_user_base(proc_user_base(p));
    tss_set_kernel_stack((uint32_t)p->kstack_top);
}

void sched_run(void)
{
    const uint32_t irq_flags = hal_irq_save();
    uint32_t saved_cr0 = 0U;
    uint32_t saved_cr4 = 0U;
    hal_disable_fpu_simd(&saved_cr0, &saved_cr4);

    struct pcb *const kernel_pcb = proc_find(0U);
    if (kernel_pcb == NULL) {
        PANIC("kernel PCB (pid 0) missing");
    }

    const struct pcb *const table = proc_table_raw();
    s_last_slot = 0U;
    s_need_resched = false;

    for (;;) {
        reap_kernel_zombies();

        const int next_slot = sched_pick_next(table, MAX_PROCS, s_last_slot);
        if (next_slot > 0) {
            struct pcb *const p = proc_slot((uint32_t)next_slot);
            s_last_slot = (uint32_t)next_slot;

#ifdef TEST_SYNC_CLEANUP
            if (maybe_kill_sync_ready_waiter(p)) {
                continue;
            }
#endif
#ifdef TEST_BANKER_CLEANUP
            if (maybe_kill_banker_ready_waiter(p)) {
                continue;
            }
#endif
            (void)proc_apply_event(p, PROC_EV_DISPATCH);
            proc_activate(p);
            s_running_user = p;
            proc_check_canary(p);

            swtch(&g_sched_ctx, p->ctx);

            s_running_user = NULL;
            proc_set_current(kernel_pcb);
            KASSERT(g_sched_ctx != NULL);
            proc_check_canary(p);
            continue;
        }

        if (has_blocked_process(table)) {
#ifdef TEST_SCHED_SMASH
            smash_first_blocked_canary();
#endif
#ifdef TEST_IPC_CLEANUP
            kill_first_ipc_blocked();
            reap_kernel_zombies();
            if (!has_blocked_process(table) &&
                (sched_pick_next(table, MAX_PROCS, s_last_slot) <= 0)) {
                break;
            }
#endif
#ifdef TEST_SYNC_CLEANUP
            handle_sync_cleanup_blocked_hook();
            reap_kernel_zombies();
            if (!has_blocked_process(table) &&
                (sched_pick_next(table, MAX_PROCS, s_last_slot) <= 0)) {
                break;
            }
#endif
#ifdef TEST_BANKER_CLEANUP
            handle_banker_cleanup_blocked_hook();
            reap_kernel_zombies();
            if (!has_blocked_process(table) &&
                (sched_pick_next(table, MAX_PROCS, s_last_slot) <= 0)) {
                break;
            }
#endif
            /*
             * ADR-022 (K3): sti sets IF after the next instruction (hlt),
             * avoiding any lost-wakeup race before halting. Immediately cli
             * on wakeup so the scheduler loop runs with IF=0.
             */
            hal_wait_for_interrupt();
            hal_irq_disable();
            continue;
        }

        break;
    }

    g_sched_ctx = NULL;
    s_need_resched = false;
    tss_set_kernel_stack(tss_kernel_stack_top());
    hal_restore_fpu_simd(saved_cr0, saved_cr4);
    hal_irq_restore(irq_flags);
}

void sched(void)
{
    struct pcb *const p = s_running_user;

    if ((p == NULL) || (p->pid == 0U)) {
        PANIC("sched() called from kernel context");
    }
    if (p->state == (uint32_t)PROC_RUNNING) {
        PANIC("sched() called while process still RUNNING (pid %u)",
              (unsigned int)p->pid);
    }
    if (g_sched_ctx == NULL) {
        PANIC("invariant I7 violated: g_sched_ctx is NULL");
    }

    swtch(&p->ctx, g_sched_ctx);
}

void sched_request_resched(void)
{
    s_need_resched = true;
}

bool sched_resched_pending(void)
{
    return s_need_resched;
}

void sched_account_quantum_tick(const struct trapframe *tf)
{
    if ((tf == NULL) || ((tf->cs & 3U) != 3U)) {
        return;
    }

    struct pcb *const cur = proc_current();
    if ((cur == NULL) || (cur->pid == 0U) ||
        (cur->state != (uint32_t)PROC_RUNNING)) {
        return;
    }

    if (cur->time_slice > 0U) {
        cur->time_slice--;
    }
    if (cur->time_slice == 0U) {
        sched_request_resched();
    }
}

void sched_maybe_preempt(const struct trapframe *tf)
{
    if ((tf == NULL) || ((tf->cs & 3U) != 3U)) {
        return;
    }
    if (!s_need_resched) {
        return;
    }

    /* Consume pending request immediately so it never stays stale across paths. */
    s_need_resched = false;

    struct pcb *const cur = proc_current();
    if ((cur == NULL) || (cur->pid == 0U) ||
        (cur->state != (uint32_t)PROC_RUNNING)) {
        return;
    }

    if (sched_pick_next(proc_table_raw(), MAX_PROCS, s_last_slot) <= 0) {
        /* Sole runnable user process: reload quantum without a wasted switch. */
        cur->time_slice = SCHED_QUANTUM_TICKS;
        return;
    }

    (void)proc_apply_event(cur, PROC_EV_PREEMPT);
    sched();
}
