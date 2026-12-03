/*
 * Host unit tests for Exercise 11a Kernel Synchronization Core (ASan + UBSan).
 *
 * Links real kernel/sync/sync.c, kernel/core/waitq.c, kernel/core/pcb.c,
 * and kernel/lib/string.c. Uses an explicit synchronous sched() hook to
 * deterministically model blocking/resumption transitions without claiming
 * to exercise real assembly context switching or hardware interrupt gates.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/procstate.h>
#include <myos/sync.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/waitq.h"
#include "stubs/kernel_stubs.h"
#include "sync/sync.h"
#include "syscall.h"
#include "uaccess.h"

typedef void (*sync_sched_hook_t)(void);
static sync_sched_hook_t s_sched_hook = NULL;
static uint32_t s_sched_calls = 0U;

void sched(void)
{
    s_sched_calls++;
    if (s_sched_hook != NULL) {
        s_sched_hook();
    }
}

static void reset_env(void)
{
    test_stubs_reset();
    proc_init();
    sync_init();
    syscall_test_set_uspace_base(0U);
    syscall_test_fail_next_sync_copyout(false);
    s_sched_hook = NULL;
    s_sched_calls = 0U;
}

static struct pcb *make_running_proc(const char *name)
{
    struct pcb *const p = proc_alloc(name, 0U);
    assert(p != NULL);
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    proc_set_current(p);
    return p;
}

static struct pcb *make_ready_proc(const char *name)
{
    struct pcb *const p = proc_alloc(name, 0U);
    assert(p != NULL);
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    return p;
}

static void switch_out_running(struct pcb *running)
{
    if ((running != NULL) && (running->state == (uint32_t)PROC_RUNNING)) {
        (void)proc_apply_event(running, PROC_EV_PREEMPT);
    }
    proc_set_current(proc_find(0U));
}

static void dispatch_proc(struct pcb *p)
{
    assert(p != NULL);
    assert(p->state == (uint32_t)PROC_READY);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    proc_set_current(p);
}

static void check_sem_invariants(const struct ksem *s)
{
    assert(s != NULL);
    assert(s->pending.len <= s->count);
    if (s->waiters.len > 0U) {
        assert(s->count == s->pending.len);
    }
}

/* 1. Generic Wait Queue (kwaitq) tests */
static void test_waitq(void)
{
    reset_env();

    struct kwaitq wq;
    struct kwaitq pending;
    kwaitq_init(&wq);
    kwaitq_init(&pending);
    assert(wq.len == 0U);

    struct pcb *const p1 = make_ready_proc("wq1");
    struct pcb *const p2 = make_ready_proc("wq2");
    struct pcb *const p3 = make_ready_proc("wq3");

    /* Invalid slot/pid & duplicate rejection */
    assert(!kwaitq_push(NULL, 1U, 1U));
    assert(!kwaitq_push(&wq, 0U, 1U));
    assert(!kwaitq_push(&wq, MAX_PROCS, 1U));
    assert(!kwaitq_push(&wq, 1U, 0U));
    assert(kwaitq_push(&wq, p1->slot, p1->pid));
    assert(!kwaitq_push(&wq, p1->slot, p1->pid));
    assert(kwaitq_contains(&wq, p1->slot, p1->pid));
    assert(kwaitq_push(&wq, p2->slot, p2->pid));
    assert(kwaitq_push(&wq, p3->slot, p3->pid));

    /* Middle removal preserves FIFO order (p1 -> p3) */
    assert(kwaitq_remove(&wq, p2->slot, p2->pid));
    assert(!kwaitq_remove(&wq, p2->slot, p2->pid));
    assert((wq.len == 2U) && (wq.entries[0].pid == p1->pid) && (wq.entries[1].pid == p3->pid));

    /* Block p1 and p3 on PROC_WAIT_MUTEX; verify FIFO wake_one + woken_out */
    dispatch_proc(p1);
    p1->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    (void)proc_apply_event(p1, PROC_EV_BLOCK);
    dispatch_proc(p3);
    p3->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    (void)proc_apply_event(p3, PROC_EV_BLOCK);

    struct pcb *woken = NULL;
    assert(kwaitq_wake_one(&wq, PROC_WAIT_MUTEX, &woken) && (woken == p1));
    assert((p1->state == (uint32_t)PROC_READY) && (p3->state == (uint32_t)PROC_BLOCKED));
    assert(kwaitq_wake_one(&wq, PROC_WAIT_MUTEX, &woken) && (woken == p3));
    assert(!kwaitq_wake_one(&wq, PROC_WAIT_MUTEX, &woken) && (woken == NULL));

    /* Stale PID, reused slot, wrong wait_reason rejection */
    dispatch_proc(p2);
    p2->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    (void)proc_apply_event(p2, PROC_EV_BLOCK);
    const uint32_t old_slot = p2->slot;
    const uint32_t old_pid = p2->pid;
    (void)proc_apply_event(p2, PROC_EV_KILL);
    proc_free(p2);

    struct pcb *const reused = proc_alloc("reused", 0U);
    assert((reused != NULL) && (reused->slot == old_slot) && (reused->pid != old_pid));
    (void)proc_apply_event(reused, PROC_EV_ADMIT);
    dispatch_proc(reused);
    reused->wait_reason = (uint32_t)PROC_WAIT_SEM;
    (void)proc_apply_event(reused, PROC_EV_BLOCK);

    assert(kwaitq_push(&wq, old_slot, old_pid));
    assert(kwaitq_push(&wq, reused->slot, reused->pid)); /* Wrong reason for MUTEX */
    assert(kwaitq_push(&wq, p1->slot, p1->pid));         /* READY, not BLOCKED */
    wq.entries[wq.len++] = (struct kwaitq_entry){0U, 1U};
    assert(!kwaitq_wake_one(&wq, PROC_WAIT_MUTEX, &woken));
    assert((wq.len == 0U) && (reused->state == (uint32_t)PROC_BLOCKED));

    /* wake_all populates pending_out */
    dispatch_proc(p1);
    p1->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    (void)proc_apply_event(p1, PROC_EV_BLOCK);
    dispatch_proc(p3);
    p3->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    (void)proc_apply_event(p3, PROC_EV_BLOCK);
    assert(kwaitq_push(&wq, p1->slot, p1->pid));
    assert(kwaitq_push(&wq, p3->slot, p3->pid));
    assert(kwaitq_wake_all(&wq, PROC_WAIT_MUTEX, &pending) == 2U);
    assert((wq.len == 0U) && (pending.len == 2U));
    assert((pending.entries[0].pid == p1->pid) && (pending.entries[1].pid == p3->pid));

    /* Capacity invariant: fill 16 entries, 17th PANICs */
    kwaitq_init(&wq);
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        assert(kwaitq_push(&wq, 1U + (i % (MAX_PROCS - 1U)), 100U + i));
    }
    EXPECT_PANIC((void)kwaitq_push(&wq, 1U, 999U));
}

/* Shared scheduler-hook state for blocking mutex/sem tests */
static struct kmutex *g_m = NULL;
static struct ksem *g_s = NULL;
static struct pcb *g_owner = NULL;
static struct pcb *g_w1 = NULL;
static struct pcb *g_w2 = NULL;
static struct pcb *g_w3 = NULL;
static struct pcb *g_w4 = NULL;
static struct pcb *g_barger = NULL;
static int32_t g_w2_rc = 999;

static void hook_mutex_handoff_w1(void)
{
    if (s_sched_calls == 1U) {
        assert((g_w1->state == (uint32_t)PROC_BLOCKED) &&
               (g_w1->wait_reason == (uint32_t)PROC_WAIT_MUTEX));
        /* Queue w2 behind w1 directly in BLOCKED state to verify strict FIFO handoff */
        dispatch_proc(g_w2);
        g_w2->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
        (void)proc_apply_event(g_w2, PROC_EV_BLOCK);
        assert(kwaitq_push(&g_m->waiters, g_w2->slot, g_w2->pid));

        /* Owner unlocks -> direct ownership handoff to w1! */
        dispatch_proc(g_owner);
        assert(kmutex_unlock(g_m) == 0);
        assert(g_m->locked);
        assert((g_m->owner_slot == g_w1->slot) && (g_m->owner_pid == g_w1->pid));
        assert(g_w1->state == (uint32_t)PROC_READY);
        switch_out_running(g_owner);

        /* Anti-barging: barger attempts trylock while w1 is READY -> must get -EBUSY! */
        dispatch_proc(g_barger);
        assert(kmutex_trylock(g_m) == -EBUSY);
        switch_out_running(g_barger);

        dispatch_proc(g_w1);
    }
}

static void hook_mutex_handoff_kill_ready_w1(void)
{
    if (s_sched_calls == 1U) {
        assert(g_w1->state == (uint32_t)PROC_BLOCKED);
        dispatch_proc(g_w2);
        g_w2_rc = kmutex_lock(g_m);
        return;
    }

    assert(s_sched_calls == 2U);
    assert(g_w2->state == (uint32_t)PROC_BLOCKED);

    dispatch_proc(g_owner);
    assert(kmutex_unlock(g_m) == 0);
    assert((g_m->owner_slot == g_w1->slot) && (g_m->owner_pid == g_w1->pid));
    assert(g_w1->state == (uint32_t)PROC_READY);
    switch_out_running(g_owner);

    /* Kill handoff recipient w1 while READY -> mutex MUST poison and wake w2! */
    (void)proc_apply_event(g_w1, PROC_EV_KILL);
    assert(g_m->poisoned && !g_m->locked && (g_m->owner_pid == 0U));
    assert(g_w2->state == (uint32_t)PROC_READY);
    assert(g_m->pending.len == 1U);
    assert(kmutex_destroy(g_m) == -EBUSY); /* Pending w2 prevents premature destroy! */

    /* Return into w2's kmutex_lock post-sched() resumption path */
    dispatch_proc(g_w2);
}

/* 2. Kernel Mutex tests */
static void test_mutex(void)
{
    /* Basic validation, PID 0 rejection, recursive, non-owner, trylock, poison destroy */
    reset_env();
    struct kmutex mtx;
    memset(&mtx, 0, sizeof(mtx));
    kmutex_init(&mtx);
    assert(kmutex_lock(&mtx) == -EPERM);
    assert(kmutex_trylock(&mtx) == -EPERM);
    assert(kmutex_unlock(&mtx) == -EPERM);

    struct pcb *const p1 = make_running_proc("m1");
    struct pcb *const p2 = make_ready_proc("m2");

    assert(kmutex_unlock(&mtx) == -EINVAL);
    assert(kmutex_trylock(&mtx) == 0);
    assert(kmutex_trylock(&mtx) == -EDEADLK);
    assert(kmutex_lock(&mtx) == -EDEADLK);
    assert(kmutex_destroy(&mtx) == -EBUSY);

    switch_out_running(p1);
    dispatch_proc(p2);
    assert(kmutex_unlock(&mtx) == -EPERM);
    assert(kmutex_trylock(&mtx) == -EBUSY);
    switch_out_running(p2);

    dispatch_proc(p1);
    assert(kmutex_unlock(&mtx) == 0);
    assert(!mtx.locked && (mtx.owner_pid == 0U));
    assert(kmutex_destroy(&mtx) == 0);

    /* Direct handoff + anti-barging + FIFO verification */
    reset_env();
    kmutex_init(&mtx);
    g_m = &mtx;
    g_owner = make_running_proc("owner");
    g_w1 = make_ready_proc("w1");
    g_w2 = make_ready_proc("w2");
    g_barger = make_ready_proc("barger");
    assert(kmutex_lock(&mtx) == 0);
    switch_out_running(g_owner);

    dispatch_proc(g_w1);
    s_sched_hook = hook_mutex_handoff_w1;
    assert(kmutex_lock(&mtx) == 0);
    assert((mtx.owner_slot == g_w1->slot) && (mtx.owner_pid == g_w1->pid));
    assert(kmutex_unlock(&mtx) == 0);
    assert((mtx.owner_slot == g_w2->slot) && (mtx.owner_pid == g_w2->pid));
    switch_out_running(g_w1);

    dispatch_proc(g_w2);
    assert(kmutex_unlock(&mtx) == 0);
    assert(!mtx.locked && (mtx.waiters.len == 0U));

    /* Owner death while RUNNING -> poisons, wakes all waiters into pending, -EOWNERDEAD */
    assert(kmutex_lock(&mtx) == 0);
    switch_out_running(g_w2);

    dispatch_proc(g_w1);
    g_w1->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    (void)proc_apply_event(g_w1, PROC_EV_BLOCK);
    assert(kwaitq_push(&mtx.waiters, g_w1->slot, g_w1->pid));

    dispatch_proc(g_barger);
    g_barger->wait_reason = (uint32_t)PROC_WAIT_MUTEX;
    (void)proc_apply_event(g_barger, PROC_EV_BLOCK);
    assert(kwaitq_push(&mtx.waiters, g_barger->slot, g_barger->pid));

    /* Kill owner g_w2 while READY (or EXIT while RUNNING) via Layer 1 exit helper */
    dispatch_proc(g_w2);
    kmutex_on_proc_exit(&mtx, g_w2->slot, g_w2->pid);
    (void)proc_apply_event(g_w2, PROC_EV_EXIT);
    kmutex_on_proc_exit(&mtx, g_w2->slot, g_w2->pid); /* Repeated cleanup idempotent */
    assert(mtx.poisoned && !mtx.locked && (mtx.waiters.len == 0U) && (mtx.pending.len == 2U));
    assert((g_w1->state == (uint32_t)PROC_READY) && (g_barger->state == (uint32_t)PROC_READY));
    assert(kmutex_destroy(&mtx) == -EBUSY);

    /* Poisoned mutex rejects new lock/trylock, draining pending waiters */
    dispatch_proc(g_owner);
    assert(kmutex_lock(&mtx) == -EOWNERDEAD);
    assert(kmutex_trylock(&mtx) == -EOWNERDEAD);
    assert(kmutex_unlock(&mtx) == -EOWNERDEAD);
    switch_out_running(g_owner);

    /* Handoff recipient killed while READY before resuming (via Layer 2 handle!) */
    reset_env();
    g_owner = make_running_proc("own");
    mutex_t mh = SYNC_INVALID_HANDLE;
    assert(sync_mutex_create(&mh) == 0);
    g_m = (struct kmutex *)(uintptr_t)sync_test_mutex_ptr(mh);
    g_w1 = make_ready_proc("w1");
    g_w2 = make_ready_proc("w2");
    assert(sync_mutex_lock(mh) == 0);
    switch_out_running(g_owner);

    dispatch_proc(g_w1);
    s_sched_hook = hook_mutex_handoff_kill_ready_w1;
    /* Call 1 enters w2 blocking (call 2), kills w1, and resumes w2 into -EOWNERDEAD. */
    (void)sync_mutex_lock(mh);
    assert(g_w2_rc == -EOWNERDEAD);
    assert((g_m->waiters.len == 0U) && (g_m->pending.len == 0U));
    assert(g_w2->state == (uint32_t)PROC_RUNNING);
    assert(sync_mutex_destroy(mh) == 0);
    assert(sync_mutex_lock(mh) == -EINVAL);
}

static void hook_sem_wake_w1_after_barge_attempt(void)
{
    assert((g_w1->state == (uint32_t)PROC_BLOCKED) &&
           (g_w1->wait_reason == (uint32_t)PROC_WAIT_SEM));
    check_sem_invariants(g_s);

    /* Queue w2 behind w1 in BLOCKED */
    dispatch_proc(g_w2);
    g_w2->wait_reason = (uint32_t)PROC_WAIT_SEM;
    (void)proc_apply_event(g_w2, PROC_EV_BLOCK);
    assert(kwaitq_push(&g_s->waiters, g_w2->slot, g_w2->pid));
    check_sem_invariants(g_s);

    /* Producer posts 1 token -> wakes w1 into pending, NOT w2! */
    dispatch_proc(g_owner);
    assert(ksem_post(g_s) == 0);
    assert((g_s->count == 1U) && (g_s->pending.len == 1U) && (g_s->waiters.len == 1U));
    assert((g_w1->state == (uint32_t)PROC_READY) && (g_w2->state == (uint32_t)PROC_BLOCKED));
    check_sem_invariants(g_s);
    switch_out_running(g_owner);

    /* Newcomer barger cannot steal token from pending w1! */
    dispatch_proc(g_barger);
    assert(ksem_trywait(g_s) == -EAGAIN);
    assert((g_s->count == 1U) && (g_s->pending.len == 1U));
    check_sem_invariants(g_s);
    switch_out_running(g_barger);

    dispatch_proc(g_w1);
}

static void hook_sem_ready_waiter_killed_redistributes(void)
{
    if (s_sched_calls == 1U) {
        assert(g_w1->state == (uint32_t)PROC_BLOCKED);
        dispatch_proc(g_w2);
        g_w2_rc = ksem_wait(g_s);
        return;
    }

    assert(s_sched_calls == 2U);
    assert(g_w2->state == (uint32_t)PROC_BLOCKED);

    /* Post once: count=1, pending=[w1], waiters=[w2] */
    dispatch_proc(g_owner);
    assert(sync_sem_post(SYNC_INVALID_HANDLE) == -EINVAL);
    assert(ksem_post(g_s) == 0);
    switch_out_running(g_owner);
    check_sem_invariants(g_s);

    /* Unrelated process X exits while w1 is READY -> w2 MUST NOT wake! */
    struct pcb *const x = make_running_proc("unrel");
    (void)proc_apply_event(x, PROC_EV_EXIT);
    proc_free(x);
    assert((g_w2->state == (uint32_t)PROC_BLOCKED) && (g_s->pending.len == 1U));
    check_sem_invariants(g_s);

    /* Destroy while pending -> -EBUSY */
    dispatch_proc(g_barger);
    assert(ksem_destroy(g_s) == -EBUSY);
    switch_out_running(g_barger);

    /* Kill pending w1 (READY -> ZOMBIE) -> token preserved and redistributed to w2 once! */
    (void)proc_apply_event(g_w1, PROC_EV_KILL);
    assert((g_s->count == 1U) && (g_s->pending.len == 1U) &&
           (g_s->pending.entries[0].pid == g_w2->pid) &&
           (g_s->waiters.len == 0U));
    assert(g_w2->state == (uint32_t)PROC_READY);
    check_sem_invariants(g_s);

    /* Repeated REAP (ZOMBIE -> UNUSED) cannot redistribute twice */
    proc_free(g_w1);
    assert((g_s->count == 1U) && (g_s->pending.len == 1U));
    check_sem_invariants(g_s);

    /* Reused slot cannot confuse old pending entry */
    struct pcb *const reused = proc_alloc("reused_s", 0U);
    assert(reused != NULL);
    (void)proc_apply_event(reused, PROC_EV_ADMIT);
    dispatch_proc(reused);
    assert(ksem_trywait(g_s) == -EAGAIN);
    switch_out_running(reused);

    /* Return into w2's ksem_wait post-sched() resumption path */
    dispatch_proc(g_w2);
}

/* 3. Counting Semaphore tests (S1-S3 + all Phase 3 edge cases) */
static void test_sem(void)
{
    /* Invalid init above KSEM_VALUE_MAX, trywait on 0 -> -EAGAIN, post overflow -> -EOVERFLOW */
    reset_env();
    struct ksem sem;
    memset(&sem, 0, sizeof(sem));
    ksem_init(&sem, KSEM_VALUE_MAX + 1U);
    (void)make_running_proc("s1");
    assert(ksem_wait(&sem) == -EINVAL);
    assert(ksem_trywait(&sem) == -EINVAL);
    assert(ksem_post(&sem) == -EINVAL);

    ksem_init(&sem, KSEM_VALUE_MAX);
    check_sem_invariants(&sem);
    assert(ksem_post(&sem) == -EOVERFLOW);
    assert(ksem_trywait(&sem) == 0);
    assert(sem.count == KSEM_VALUE_MAX - 1U);
    assert(ksem_destroy(&sem) == 0); /* Positive count with empty queues allowed */

    /* Anti-barging + FIFO wake */
    reset_env();
    ksem_init(&sem, 0U);
    assert(ksem_trywait(&sem) == -EPERM);
    g_s = &sem;
    g_owner = make_running_proc("prod");
    g_w1 = make_ready_proc("w1");
    g_w2 = make_ready_proc("w2");
    g_barger = make_ready_proc("barger");

    switch_out_running(g_owner);
    dispatch_proc(g_w1);
    s_sched_hook = hook_sem_wake_w1_after_barge_attempt;
    assert(ksem_wait(&sem) == 0);
    assert((sem.count == 0U) && (sem.pending.len == 0U) && (sem.waiters.len == 1U));
    check_sem_invariants(&sem);
    switch_out_running(g_w1);

    /* Destroy while blocked waiters exist -> -EBUSY */
    dispatch_proc(g_barger);
    assert(ksem_destroy(&sem) == -EBUSY);
    assert(ksem_post(&sem) == 0);
    assert((sem.count == 1U) && (sem.pending.len == 1U) && (sem.waiters.len == 0U));
    assert(ksem_destroy(&sem) == -EBUSY);
    switch_out_running(g_barger);

    dispatch_proc(g_w2);
    assert(ksem_wait(&sem) == 0);
    assert(ksem_destroy(&sem) == 0);

    /* Pending waiter READY death -> redistribution, unrelated exit, repeated REAP, slot reuse */
    reset_env();
    g_owner = make_running_proc("prod");
    sem_t sh = SYNC_INVALID_HANDLE;
    assert(sync_sem_create(0U, &sh) == 0);
    g_s = (struct ksem *)(uintptr_t)sync_test_sem_ptr(sh);
    g_w1 = make_ready_proc("w1");
    g_w2 = make_ready_proc("w2");
    g_barger = make_ready_proc("barger");
    switch_out_running(g_owner);

    dispatch_proc(g_w1);
    s_sched_hook = hook_sem_ready_waiter_killed_redistributes;
    /* Note: using sync_sem_wait exercises Layer 2 + Layer 1 + sync_on_proc_exit! */
    (void)sync_sem_wait(sh);
    assert(g_w2_rc == 0);
    assert((g_s->count == 0U) && (g_s->pending.len == 0U));
    check_sem_invariants(g_s);
    assert(sync_sem_destroy(sh) == 0);

    /* Option A multi-token reversed resume order + Table 5 & Table 6 multi-death */
    reset_env();
    g_owner = make_running_proc("p");
    assert(sync_sem_create(0U, &sh) == 0);
    struct ksem *const rs = (struct ksem *)(uintptr_t)sync_test_sem_ptr(sh);
    g_w1 = make_ready_proc("w1");
    g_w2 = make_ready_proc("w2");
    g_w3 = make_ready_proc("w3");
    g_w4 = make_ready_proc("w4");

    /* Block w1, w2, w3, w4 manually in FIFO waiters to verify pure state invariants */
    switch_out_running(g_owner);
    struct pcb *const ws[4] = {g_w1, g_w2, g_w3, g_w4};
    for (uint32_t i = 0U; i < 4U; i++) {
        dispatch_proc(ws[i]);
        ws[i]->wait_reason = (uint32_t)PROC_WAIT_SEM;
        (void)proc_apply_event(ws[i], PROC_EV_BLOCK);
        assert(kwaitq_push(&rs->waiters, ws[i]->slot, ws[i]->pid));
    }
    check_sem_invariants(rs);

    /* Two posts -> w1 & w2 enter pending, w3 & w4 remain BLOCKED */
    dispatch_proc(g_owner);
    assert(sync_sem_post(sh) == 0);
    assert(sync_sem_post(sh) == 0);
    assert((rs->count == 2U) && (rs->pending.len == 2U) && (rs->waiters.len == 2U));
    assert((rs->pending.entries[0].pid == g_w1->pid) &&
           (rs->pending.entries[1].pid == g_w2->pid));
    assert(sync_sem_trywait(sh) == -EAGAIN); /* Newcomer blocked even with 2 tokens! */
    check_sem_invariants(rs);
    switch_out_running(g_owner);

    /* Table 5 + Table 6: w2 consumes 1 token (Option A reversed resume) -> w1 dies READY -> wakes w3! */
    assert(kwaitq_remove(&rs->pending, g_w2->slot, g_w2->pid));
    rs->count--;
    check_sem_invariants(rs);
    (void)proc_apply_event(g_w1, PROC_EV_KILL);
    assert((rs->count == 1U) && (rs->pending.len == 1U) &&
           (rs->pending.entries[0].pid == g_w3->pid) && (rs->waiters.len == 1U));
    assert(g_w3->state == (uint32_t)PROC_READY);

    /* Repeated death: w3 dies READY -> wakes w4! */
    (void)proc_apply_event(g_w3, PROC_EV_KILL);
    assert((rs->count == 1U) && (rs->pending.len == 1U) &&
           (rs->pending.entries[0].pid == g_w4->pid) && (rs->waiters.len == 0U));
    assert(g_w4->state == (uint32_t)PROC_READY);
    check_sem_invariants(rs);

    /* Consume final token from w4 side & destroy positive/zero count check */
    assert(kwaitq_remove(&rs->pending, g_w4->slot, g_w4->pid));
    rs->count--;
    dispatch_proc(g_owner);
    assert(sync_sem_post(sh) == 0);
    assert(sync_sem_post(sh) == 0);
    assert(rs->count == 2U);
    assert(sync_sem_destroy(sh) == 0);

    /* Case 11: No unnecessary pending wakeups when post sees pending.len >= count */
    rs->count = 0U;
    kwaitq_init(&rs->waiters);
    kwaitq_init(&rs->pending);
    assert(sync_sem_create(0U, &sh) == 0);
    struct ksem *const nowake = (struct ksem *)(uintptr_t)sync_test_sem_ptr(sh);
    g_w1 = make_ready_proc("nw1");
    g_w2 = make_ready_proc("nw2");
    switch_out_running(g_owner);
    dispatch_proc(g_w1);
    g_w1->wait_reason = (uint32_t)PROC_WAIT_SEM;
    (void)proc_apply_event(g_w1, PROC_EV_BLOCK);
    assert(kwaitq_push(&nowake->pending, g_w1->slot, g_w1->pid));
    dispatch_proc(g_w2);
    g_w2->wait_reason = (uint32_t)PROC_WAIT_SEM;
    (void)proc_apply_event(g_w2, PROC_EV_BLOCK);
    assert(kwaitq_push(&nowake->waiters, g_w2->slot, g_w2->pid));
    switch_out_running(g_w2);
    dispatch_proc(g_owner);
    /* count=0 -> post sets count=1, pending.len=1 -> does NOT wake g_w2 needlessly! */
    assert(sync_sem_post(sh) == 0);
    assert((nowake->count == 1U) && (nowake->pending.len == 1U) &&
           (nowake->waiters.len == 1U) && (g_w2->state == (uint32_t)PROC_BLOCKED));
    /* Clean up synthetic state before next test */
    (void)kwaitq_remove(&nowake->pending, g_w1->slot, g_w1->pid);
    (void)kwaitq_remove(&nowake->waiters, g_w2->slot, g_w2->pid);
    assert(sync_sem_destroy(sh) == 0);
}

/* 4. Handle Table, Tagging, Rollback, and Generation Exhaustion tests */
static void test_handles(void)
{
    reset_env();
    (void)make_running_proc("ht");

    /* Invalid handle 0, wrong type, stale handle */
    assert(sync_mutex_lock(SYNC_INVALID_HANDLE) == -EINVAL);
    assert(sync_sem_wait(SYNC_INVALID_HANDLE) == -EINVAL);

    mutex_t mh = SYNC_INVALID_HANDLE;
    sem_t sh = SYNC_INVALID_HANDLE;
    assert(sync_mutex_create(&mh) == 0);
    assert(sync_sem_create(1U, &sh) == 0);
    assert((mh != SYNC_INVALID_HANDLE) && (sh != SYNC_INVALID_HANDLE));

    /* Cross-type rejection */
    assert(sync_sem_wait((sem_t)mh) == -EINVAL);
    assert(sync_mutex_lock((mutex_t)sh) == -EINVAL);

    /* Destroy bumps generation -> old handle stale; new allocate gets new handle */
    assert(sync_mutex_destroy(mh) == 0);
    assert(sync_mutex_lock(mh) == -EINVAL);
    mutex_t mh2 = SYNC_INVALID_HANDLE;
    assert(sync_mutex_create(&mh2) == 0);
    assert(mh2 != mh);
    assert(sync_mutex_lock(mh) == -EINVAL);
    assert(sync_mutex_destroy(mh2) == 0);
    assert(sync_sem_destroy(sh) == 0);

    /* Failed copyout rollback: frees slot AND advances generation so aborted handle fails */
    mutex_t aborted = SYNC_INVALID_HANDLE;
    assert(sync_mutex_create(&aborted) == 0);
    sync_mutex_rollback(aborted);
    assert(sync_mutex_lock(aborted) == -EINVAL);

    sem_t s_aborted = SYNC_INVALID_HANDLE;
    assert(sync_sem_create(2U, &s_aborted) == 0);
    sync_sem_rollback(s_aborted);
    assert(sync_sem_wait(s_aborted) == -EINVAL);

    /* Prove zero leaked slots: can still allocate all SYNC_MAX_MUTEXES and SYNC_MAX_SEMS */
    mutex_t all_m[SYNC_MAX_MUTEXES];
    for (uint32_t i = 0U; i < SYNC_MAX_MUTEXES; i++) {
        assert(sync_mutex_create(&all_m[i]) == 0);
    }
    mutex_t extra_m = SYNC_INVALID_HANDLE;
    assert(sync_mutex_create(&extra_m) == -ENOMEM);
    for (uint32_t i = 0U; i < SYNC_MAX_MUTEXES; i++) {
        assert(sync_mutex_destroy(all_m[i]) == 0);
    }

    sem_t all_s[SYNC_MAX_SEMS];
    for (uint32_t i = 0U; i < SYNC_MAX_SEMS; i++) {
        assert(sync_sem_create(0U, &all_s[i]) == 0);
    }
    sem_t extra_s = SYNC_INVALID_HANDLE;
    assert(sync_sem_create(0U, &extra_s) == -ENOMEM);
    for (uint32_t i = 0U; i < SYNC_MAX_SEMS; i++) {
        assert(sync_sem_destroy(all_s[i]) == 0);
    }

    /* Generation exhaustion retires slot permanently -> table capacity drops cleanly */
    sync_test_set_mutex_gen(0U, SYNC_MAX_GEN);
    assert(sync_mutex_create(&mh) == 0);
    assert(sync_mutex_destroy(mh) == 0); /* Slot 0 reaches SYNC_MAX_GEN -> retired */
    for (uint32_t i = 0U; i < (SYNC_MAX_MUTEXES - 1U); i++) {
        assert(sync_mutex_create(&all_m[i]) == 0);
    }
    assert(sync_mutex_create(&extra_m) == -ENOMEM);
    for (uint32_t i = 0U; i < (SYNC_MAX_MUTEXES - 1U); i++) {
        assert(sync_mutex_destroy(all_m[i]) == 0);
    }

    /* Semaphore generation exhaustion retires slot permanently -> capacity drops to 15 */
    sync_test_set_sem_gen(0U, SYNC_MAX_GEN);
    assert(sync_sem_create(0U, &sh) == 0);
    assert(sync_sem_destroy(sh) == 0); /* Slot 0 reaches SYNC_MAX_GEN -> retired */
    assert(sync_sem_wait(sh) == -EINVAL);
    for (uint32_t i = 0U; i < (SYNC_MAX_SEMS - 1U); i++) {
        assert(sync_sem_create(0U, &all_s[i]) == 0);
    }
    assert(sync_sem_create(0U, &extra_s) == -ENOMEM);
    for (uint32_t i = 0U; i < (SYNC_MAX_SEMS - 1U); i++) {
        assert(sync_sem_destroy(all_s[i]) == 0);
    }
}

static void test_syscall_integration(void)
{
    static uint8_t ubuf[USER_SIZE];
    reset_env();
    memset(ubuf, 0, sizeof(ubuf));
    syscall_test_set_uspace_base((uintptr_t)ubuf);

    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    syscall_dispatch(NULL);

    /* Reject NULL ctx, NULL ctx->tf, Ring-0 caller, and PID 0 */
    struct pcb *const p1 = make_running_proc("sc1");
    struct pcb *const p2 = make_ready_proc("sc2");

    const struct syscall_ctx null_tf_ctx = {.from_user = true, .tf = NULL};
    const uint32_t raw_args[6] = {USER_CODE_OFFSET, 0U, 0U, 0U, 0U, 0U};
    static const uint32_t nums[11] = {
        SYS_MUTEX_CREATE, SYS_MUTEX_DESTROY, SYS_MUTEX_LOCK, SYS_MUTEX_TRYLOCK, SYS_MUTEX_UNLOCK,
        SYS_SEM_CREATE, SYS_SEM_DESTROY, SYS_SEM_WAIT, SYS_SEM_TRYWAIT, SYS_SEM_POST,
        SYS_SYNC_TEST_OP
    };
    for (uint32_t i = 0U; i < 11U; i++) {
        assert(syscall_dispatch_ctx_test(nums[i], NULL, raw_args) == -EPERM);
        assert(syscall_dispatch_ctx_test(nums[i], &null_tf_ctx, raw_args) == -EPERM);

        tf.cs = 0x08U;
        tf.eax = nums[i];
        tf.ebx = USER_CODE_OFFSET;
        tf.ecx = 0U;
        tf.edx = 0U;
        syscall_dispatch(&tf);
        assert((int32_t)tf.eax == -EPERM);
    }

    switch_out_running(p1);
    for (uint32_t i = 0U; i < 11U; i++) {
        tf.cs = USER_CS;
        tf.eax = nums[i];
        tf.ebx = USER_CODE_OFFSET;
        syscall_dispatch(&tf);
        assert((int32_t)tf.eax == -EPERM);
    }

    /* Ring-3 create, pointer checks, and copyout-failure rollback */
    dispatch_proc(p1);
    const uintptr_t m_off = USER_CODE_OFFSET + 64U;
    const uintptr_t s_off = USER_CODE_OFFSET + 128U;

    /* Invalid pointers rejected before allocating */
    tf.cs = USER_CS;
    tf.eax = SYS_MUTEX_CREATE;
    tf.ebx = USER_SIZE - 2U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    /* Simulated copyout failure rolls back mutex handle, bumps gen, leaks zero slots */
    const uint32_t sentinel = 0xCAFEBABEU;
    memcpy(ubuf + m_off, &sentinel, sizeof(sentinel));
    syscall_test_fail_next_sync_copyout(true);
    tf.eax = SYS_MUTEX_CREATE;
    tf.ebx = m_off;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);
    uint32_t got_u32 = 0U;
    memcpy(&got_u32, ubuf + m_off, sizeof(got_u32));
    assert(got_u32 == sentinel);

    /* Next create gets slot 0 with generation 2 (old gen 1 rejected) */
    tf.eax = SYS_MUTEX_CREATE;
    tf.ebx = m_off;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    mutex_t mh = SYNC_INVALID_HANDLE;
    memcpy(&mh, ubuf + m_off, sizeof(mh));
    assert(((mh >> SYNC_GEN_SHIFT) & SYNC_GEN_MASK) == 2U);
    const mutex_t aborted_m = ((uint32_t)SYNC_TYPE_MUTEX << SYNC_TYPE_SHIFT) | (1U << SYNC_GEN_SHIFT);
    assert(sync_mutex_lock(aborted_m) == -EINVAL);

    /* Simulated copyout failure rolls back sem handle, bumps gen, leaks zero slots */
    memcpy(ubuf + s_off, &sentinel, sizeof(sentinel));
    syscall_test_fail_next_sync_copyout(true);
    tf.eax = SYS_SEM_CREATE;
    tf.ebx = s_off;
    tf.ecx = 1U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);
    memcpy(&got_u32, ubuf + s_off, sizeof(got_u32));
    assert(got_u32 == sentinel);

    tf.eax = SYS_SEM_CREATE;
    tf.ebx = s_off;
    tf.ecx = 1U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    sem_t sh = SYNC_INVALID_HANDLE;
    memcpy(&sh, ubuf + s_off, sizeof(sh));
    assert(((sh >> SYNC_GEN_SHIFT) & SYNC_GEN_MASK) == 2U);

    /* Prove zero slots leaked across aborted creates: 15 remaining mutexes/sems allocate */
    mutex_t extra_m[SYNC_MAX_MUTEXES - 1U];
    for (uint32_t i = 0U; i < (SYNC_MAX_MUTEXES - 1U); i++) {
        assert(sync_mutex_create(&extra_m[i]) == 0);
    }
    mutex_t overflow_m = SYNC_INVALID_HANDLE;
    assert(sync_mutex_create(&overflow_m) == -ENOMEM);
    for (uint32_t i = 0U; i < (SYNC_MAX_MUTEXES - 1U); i++) {
        assert(sync_mutex_destroy(extra_m[i]) == 0);
    }

    /* Mutex & sem syscall error propagation + owner check */
    tf.eax = SYS_MUTEX_LOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    switch_out_running(p1);
    dispatch_proc(p2);
    tf.eax = SYS_MUTEX_TRYLOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EBUSY);
    tf.eax = SYS_MUTEX_UNLOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);
    switch_out_running(p2);

    dispatch_proc(p1);
    tf.eax = SYS_MUTEX_UNLOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    tf.eax = SYS_MUTEX_DESTROY;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_SEM_WAIT;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    tf.eax = SYS_SEM_TRYWAIT;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EAGAIN);
    tf.eax = SYS_SEM_POST;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    tf.eax = SYS_SEM_DESTROY;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    /* TEST_BUILD syscall 24: all 7 sub-ops + validation */
    const uintptr_t out_off = USER_CODE_OFFSET + 256U;
    const uintptr_t log_off = USER_CODE_OFFSET + 512U;

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = 99U;
    tf.ecx = 0U;
    tf.edx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EINVAL);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_RESET;
    tf.ecx = 0U;
    tf.edx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_WRITE;
    tf.ecx = 1234U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_READ;
    tf.ecx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_READ;
    tf.ecx = out_off;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    memcpy(&got_u32, ubuf + out_off, sizeof(got_u32));
    assert(got_u32 == 1234U);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_SEM_LEAVE;
    tf.ecx = out_off;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EINVAL);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_SEM_ENTER;
    tf.ecx = out_off;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_SEM_ENTER;
    tf.ecx = out_off;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    memcpy(&got_u32, ubuf + out_off, sizeof(got_u32));
    assert(got_u32 == 2U);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_SEM_LEAVE;
    tf.ecx = out_off;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);
    memcpy(&got_u32, ubuf + out_off, sizeof(got_u32));
    assert(got_u32 == 2U);

    for (uint32_t i = 0U; i < SYNC_TEST_LOG_CAP; i++) {
        tf.eax = SYS_SYNC_TEST_OP;
        tf.ebx = SYNC_TEST_OP_LOG_PUSH;
        tf.ecx = 10U + i;
        syscall_dispatch(&tf);
        assert((int32_t)tf.eax == 0);
    }
    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_LOG_PUSH;
    tf.ecx = 999U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOMEM);

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_LOG_READ;
    tf.ecx = log_off;
    tf.edx = SYNC_TEST_LOG_CAP;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == (int32_t)SYNC_TEST_LOG_CAP);
    uint32_t log_copy[SYNC_TEST_LOG_CAP];
    memcpy(log_copy, ubuf + log_off, sizeof(log_copy));
    for (uint32_t i = 0U; i < SYNC_TEST_LOG_CAP; i++) {
        assert(log_copy[i] == (10U + i));
    }

    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_LOG_READ;
    tf.ecx = log_off;
    tf.edx = 4U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    syscall_test_set_uspace_base(0U);
}

int main(void)
{
    test_waitq();
    test_mutex();
    test_sem();
    test_handles();
    test_syscall_integration();

    printf("test_sync: ALL PASS\n");
    return 0;
}
