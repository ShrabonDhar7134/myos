/*
 * Host unit tests for Experiment 8b.3 wait() / waitpid() (ASan + UBSan).
 *
 * Covers:
 *   1-5.   waitpid(specific) & waitpid(-1), return PID, exit status copy via
 *          uaccess, status == NULL, slot recycling
 *   6-7.   WNOHANG with specific live child and wait-any returns 0 cleanly
 *   8-11.  -ECHILD (no children, non-child PID) and -EINVAL (pid 0, pid < -1,
 *          unknown options)
 *   12-13. Invalid status pointers -> -EFAULT without reaping zombie (retryable)
 *   14-17. Blocking wait via proc_wait_impl() + simulated sched(), selective
 *          wakeup by wait_pid, non-wakeup of PROC_WAIT_SLEEP processes
 *   18-19. Multi-child out-of-order exits & intact remaining sibling links
 *   20.    PID allocator refuses values > INT32_MAX
 *   21-22. 4-level orphaned blocked-parent tree (0 -> P -> C[BLOCKED] -> G)
 *          and blocked process killed while owning a live child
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

#include "arch/x86/gdt.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "stubs/kernel_stubs.h"
#include "syscall.h"
#include "uaccess.h"
#include "user.h"

void proc_first_entry(void)
{
}

void gdt_set_user_base(uint32_t base)
{
    (void)base;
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

typedef void (*test_sched_hook_t)(void);
static test_sched_hook_t s_sched_hook = NULL;
static uint32_t s_sched_calls = 0U;

void sched(void)
{
    s_sched_calls++;
    if (s_sched_hook != NULL) {
        s_sched_hook();
    }
}

static struct pcb *g_hook_parent = NULL;
static struct pcb *g_hook_c1 = NULL;
static struct pcb *g_hook_c2 = NULL;
static struct pcb *g_hook_sleeper = NULL;

static struct uspace make_host_uspace(uint8_t *buf, size_t size)
{
    return (struct uspace){
        .base = (uintptr_t)buf,
        .low = (uintptr_t)USER_CODE_OFFSET,
        .high = (uintptr_t)size
    };
}

static void hook_block_and_wake_sequence(void)
{
    assert(g_hook_parent != NULL);
    assert(g_hook_c1 != NULL);
    assert(g_hook_c2 != NULL);
    assert(g_hook_sleeper != NULL);
    assert(g_hook_parent->state == (uint32_t)PROC_BLOCKED);
    assert(g_hook_parent->wait_reason == (uint32_t)PROC_WAIT_CHILD);
    assert(g_hook_parent->wait_pid == (int32_t)g_hook_c2->pid);

    if (s_sched_calls == 1U) {
        /* Unrelated sibling c1 exits first -> MUST NOT wake parent waiting on c2 */
        (void)proc_apply_event(g_hook_c1, PROC_EV_DISPATCH);
        g_hook_c1->exit_status = user_status_encode_exit(11);
        (void)proc_apply_event(g_hook_c1, PROC_EV_EXIT);
        assert(g_hook_parent->state == (uint32_t)PROC_BLOCKED);
        assert(g_hook_sleeper->state == (uint32_t)PROC_BLOCKED);

        /* Spurious wake: parent resumes, finds c2 still READY, blocks again */
        (void)proc_apply_event(g_hook_parent, PROC_EV_WAKE);
        (void)proc_apply_event(g_hook_parent, PROC_EV_DISPATCH);
        return;
    }

    /* Second sched() pass: target c2 exits -> MUST wake parent (and NOT sleeper) */
    (void)proc_apply_event(g_hook_c2, PROC_EV_DISPATCH);
    g_hook_c2->exit_status = user_status_encode_fault(14U);
    (void)proc_apply_event(g_hook_c2, PROC_EV_KILL);
    assert(g_hook_parent->state == (uint32_t)PROC_READY);
    assert(g_hook_parent->wait_reason == (uint32_t)PROC_WAIT_NONE);
    assert(g_hook_parent->wait_pid == 0);
    assert(g_hook_sleeper->state == (uint32_t)PROC_BLOCKED);
    assert(g_hook_sleeper->wait_reason == (uint32_t)PROC_WAIT_SLEEP);

    (void)proc_apply_event(g_hook_parent, PROC_EV_DISPATCH);
}

static void hook_wait_any_wake(void)
{
    assert(g_hook_parent != NULL);
    assert(g_hook_c1 != NULL);
    assert(g_hook_parent->state == (uint32_t)PROC_BLOCKED);
    assert(g_hook_parent->wait_reason == (uint32_t)PROC_WAIT_CHILD);
    assert(g_hook_parent->wait_pid == -1);

    (void)proc_apply_event(g_hook_c1, PROC_EV_DISPATCH);
    g_hook_c1->exit_status = user_status_encode_exit(42);
    (void)proc_apply_event(g_hook_c1, PROC_EV_EXIT);
    assert(g_hook_parent->state == (uint32_t)PROC_READY);
    assert(g_hook_parent->wait_pid == 0);

    (void)proc_apply_event(g_hook_parent, PROC_EV_DISPATCH);
}

static void test_basic_wait_and_error_paths(void)
{
    test_stubs_reset();
    proc_init();
    s_sched_hook = NULL;
    s_sched_calls = 0U;

    uint8_t ubuf[USER_CODE_OFFSET + 256U];
    memset(ubuf, 0, sizeof(ubuf));
    const struct uspace space = make_host_uspace(ubuf, sizeof(ubuf));
    const uintptr_t st_off = USER_CODE_OFFSET + 64U;

    /* Ring-0 / kernel caller rejected */
    assert(proc_wait_impl(-1, &space, st_off, NULL, 0) == -EPERM);

    struct pcb *const parent = proc_alloc("parent", 0U);
    assert(parent != NULL);
    (void)proc_apply_event(parent, PROC_EV_ADMIT);
    (void)proc_apply_event(parent, PROC_EV_DISPATCH);

    /* Invalid pid / options / pointer errors before children exist */
    assert(proc_wait_impl(0, &space, st_off, NULL, 0) == -EINVAL);
    assert(proc_wait_impl(-2, &space, st_off, NULL, 0) == -EINVAL);
    assert(proc_wait_impl(INT32_MIN, &space, st_off, NULL, 0) == -EINVAL);
    assert(proc_wait_impl(-1, &space, st_off, NULL, WNOHANG | 2) == -EINVAL);
    assert(proc_wait_impl(-1, &space, 0x100U, NULL, 0) == -EFAULT);
    assert(proc_wait_impl(-1, &space, sizeof(ubuf) - 2U, NULL, 0) == -EFAULT);
    assert(proc_wait_impl(-1, NULL, st_off, NULL, 0) == -EFAULT);

    /* No children -> -ECHILD */
    assert(proc_wait_impl(-1, &space, st_off, NULL, 0) == -ECHILD);
    assert(proc_wait_impl(-1, &space, st_off, NULL, WNOHANG) == -ECHILD);
    assert(proc_wait_impl(999, &space, st_off, NULL, 0) == -ECHILD);

    /* Fork two children (c1 live, c2 zombie) + non-child peer p2 */
    struct pcb *const c1 = proc_alloc("c1", parent->pid);
    struct pcb *const c2 = proc_alloc("c2", parent->pid);
    struct pcb *const peer = proc_alloc("peer", 0U);
    assert((c1 != NULL) && (c2 != NULL) && (peer != NULL));
    (void)proc_apply_event(c1, PROC_EV_ADMIT);
    (void)proc_apply_event(c2, PROC_EV_ADMIT);
    (void)proc_apply_event(peer, PROC_EV_ADMIT);

    /* Live children with WNOHANG return 0 */
    assert(proc_wait_impl((int32_t)c1->pid, &space, st_off, NULL, WNOHANG) == 0);
    assert(proc_wait_impl(-1, &space, st_off, NULL, WNOHANG) == 0);

    /* Waiting for self, kernel (0 via >0 check? 0 is EINVAL), or peer returns -ECHILD */
    assert(proc_wait_impl((int32_t)parent->pid, &space, st_off, NULL, 0) == -ECHILD);
    assert(proc_wait_impl((int32_t)peer->pid, &space, st_off, NULL, 0) == -ECHILD);

    /* Make c2 zombie with nonzero exit status; verify bad status ptr preserves zombie */
    c2->exit_status = user_status_encode_exit(17);
    (void)proc_apply_event(c2, PROC_EV_KILL);
    assert(c2->state == (uint32_t)PROC_ZOMBIE);

    assert(proc_wait_impl((int32_t)c2->pid, &space, sizeof(ubuf), NULL, 0) == -EFAULT);
    assert(c2->state == (uint32_t)PROC_ZOMBIE);
    assert(c2->exit_status == user_status_encode_exit(17));

    /* Grandchild under c1 cannot be waited on directly by parent (-ECHILD) */
    struct pcb *const gc = proc_alloc("gc", c1->pid);
    assert(gc != NULL);
    (void)proc_apply_event(gc, PROC_EV_ADMIT);
    assert(proc_wait_impl((int32_t)gc->pid, &space, st_off, NULL, 0) == -ECHILD);

    /* Now collect c2 with valid status buffer; verify status copy & PCB freed */
    const int32_t c2_pid = (int32_t)c2->pid;
    assert(proc_wait_impl(c2_pid, &space, st_off, NULL, 0) == c2_pid);
    int32_t got_st = 0;
    memcpy(&got_st, &ubuf[st_off], sizeof(got_st));
    assert(user_status_is_normal(got_st) && (user_status_exit_code(got_st) == 17));
    assert(c2->state == (uint32_t)PROC_UNUSED);
    assert(c2->magic == 0U);
    assert(proc_find((uint32_t)c2_pid) == NULL);

    /* Re-waiting same c2 PID -> -ECHILD; c1 and gc links remain intact */
    assert(proc_wait_impl(c2_pid, &space, st_off, NULL, 0) == -ECHILD);
    assert(parent->first_child == (int32_t)c1->slot);
    assert(c1->first_child == (int32_t)gc->slot);

    /* c1 already killed? Wait: make c1 exit properly? No, gc was killed; now kill c1 */
    /* Wait for c1 with NULL status after gc & c1 exit */
    (void)proc_apply_event(gc, PROC_EV_KILL);
    assert(proc_wait_impl((int32_t)gc->pid, NULL, 0U, NULL, 0) == -ECHILD);
    assert(proc_wait_impl(-1, NULL, 0U, NULL, WNOHANG) == 0);
    c1->exit_status = 0;
    (void)proc_apply_event(c1, PROC_EV_KILL);
    /* gc was reparented to kernel when c1 became ZOMBIE */
    assert(gc->ppid == 0U);
    assert(gc->parent == 0);
    const int32_t c1_pid = (int32_t)c1->pid;
    assert(proc_wait_impl(-1, NULL, 0U, NULL, 0) == c1_pid);

    (void)proc_apply_event(peer, PROC_EV_KILL);
    (void)proc_apply_event(parent, PROC_EV_EXIT);
    proc_free(gc);
    proc_free(peer);
    proc_free(parent);
    proc_check_invariants();
}

static void test_blocking_wakeup_and_multi_child_orders(void)
{
    test_stubs_reset();
    proc_init();
    s_sched_calls = 0U;

    struct pcb *const sleeper = proc_alloc("sleeper", 0U);
    struct pcb *const parent = proc_alloc("parent", 0U);
    assert((sleeper != NULL) && (parent != NULL));
    (void)proc_apply_event(sleeper, PROC_EV_ADMIT);
    (void)proc_apply_event(sleeper, PROC_EV_DISPATCH);
    sleeper->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    sleeper->wake_tick = 100U;
    (void)proc_apply_event(sleeper, PROC_EV_BLOCK);

    (void)proc_apply_event(parent, PROC_EV_ADMIT);
    (void)proc_apply_event(parent, PROC_EV_DISPATCH);

    struct pcb *const c1 = proc_alloc("c1", parent->pid);
    struct pcb *const c2 = proc_alloc("c2", parent->pid);
    assert((c1 != NULL) && (c2 != NULL));
    (void)proc_apply_event(c1, PROC_EV_ADMIT);
    (void)proc_apply_event(c2, PROC_EV_ADMIT);

    g_hook_parent = parent;
    g_hook_c1 = c1;
    g_hook_c2 = c2;
    g_hook_sleeper = sleeper;
    s_sched_hook = hook_block_and_wake_sequence;

    int st = -1;
    const int32_t c2_pid = (int32_t)c2->pid;
    const int32_t rc = proc_wait_impl(c2_pid, NULL, 0U, &st, 0);
    assert(rc == c2_pid);
    assert(s_sched_calls == 2U);
    assert(user_status_is_fault(st) && (user_status_fault_vector(st) == 14U));
    assert(c2->state == (uint32_t)PROC_UNUSED);

    /* Now c1 is already ZOMBIE; wait(-1) collects c1 without blocking */
    const int32_t c1_pid = (int32_t)c1->pid;
    assert(proc_wait_impl(-1, NULL, 0U, &st, 0) == c1_pid);
    assert(s_sched_calls == 2U);
    assert(user_status_is_normal(st) && (user_status_exit_code(st) == 11));

    /* Blocking wait(-1) wakes when new child exits */
    struct pcb *const c3 = proc_alloc("c3", parent->pid);
    assert(c3 != NULL);
    (void)proc_apply_event(c3, PROC_EV_ADMIT);
    g_hook_c1 = c3;
    s_sched_hook = hook_wait_any_wake;
    const int32_t c3_pid = (int32_t)c3->pid;
    assert(proc_wait_impl(-1, NULL, 0U, &st, 0) == c3_pid);
    assert(s_sched_calls == 3U);
    assert(user_status_is_normal(st) && (user_status_exit_code(st) == 42));

    s_sched_hook = NULL;
    (void)proc_apply_event(sleeper, PROC_EV_WAKE);
    (void)proc_apply_event(sleeper, PROC_EV_KILL);
    (void)proc_apply_event(parent, PROC_EV_EXIT);
    proc_free(sleeper);
    proc_free(parent);
    proc_check_invariants();
}

static void test_pid_limit_and_syscall_dispatch(void)
{
    test_stubs_reset();
    proc_init();

    /* Prevent PID allocator from issuing values > INT32_MAX */
    proc_test_set_next_pid((uint32_t)INT32_MAX - 1U);
    struct pcb *const p_prev = proc_alloc("maxm1", 0U);
    struct pcb *const p_max = proc_alloc("max", 0U);
    assert((p_prev != NULL) && (p_max != NULL));
    assert(p_prev->pid == ((uint32_t)INT32_MAX - 1U));
    assert(p_max->pid == (uint32_t)INT32_MAX);
    assert(proc_alloc("overflow", 0U) == NULL);
    assert(proc_next_pid() == 0U);

    proc_free(p_max);
    proc_free(p_prev);

    /* Syscall dispatch preserves -EFAULT / -EINVAL and rejects ring-0 callers */
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.cs = 0x08U;
    tf.eax = SYS_WAITPID;
    tf.ebx = (uint32_t)-1;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    proc_test_set_next_pid(1U);
    struct pcb *const u = proc_alloc("uwait", 0U);
    assert(u != NULL);
    (void)proc_apply_event(u, PROC_EV_ADMIT);
    (void)proc_apply_event(u, PROC_EV_DISPATCH);

    tf.cs = USER_CS;
    tf.eax = SYS_WAITPID;
    tf.ebx = (uint32_t)-1;
    tf.ecx = USER_SIZE; /* invalid user status pointer */
    tf.edx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_WAITPID;
    tf.ebx = (uint32_t)-1;
    tf.ecx = 0U;
    tf.edx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ECHILD);

    (void)proc_apply_event(u, PROC_EV_EXIT);
    proc_free(u);
    proc_check_invariants();
}

static void test_orphan_blocked_parent_tree_and_killed_blocked(void)
{
    /*
     * 1. Tree: Kernel(0) -> P(1) -> C(2)[BLOCKED: waitpid(G)] -> G(3)[READY]
     *    plus unrelated sleeper S in PROC_WAIT_SLEEP.
     */
    test_stubs_reset();
    proc_init();
    s_sched_hook = NULL;

    struct pcb *const s = proc_alloc("sleeper", 0U);
    struct pcb *const p = proc_alloc("P", 0U);
    assert((s != NULL) && (p != NULL));
    (void)proc_apply_event(s, PROC_EV_ADMIT);
    (void)proc_apply_event(s, PROC_EV_DISPATCH);
    s->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    s->wake_tick = 200U;
    (void)proc_apply_event(s, PROC_EV_BLOCK);

    (void)proc_apply_event(p, PROC_EV_ADMIT);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);

    struct pcb *const c = proc_alloc("C", p->pid);
    assert(c != NULL);
    (void)proc_apply_event(c, PROC_EV_ADMIT);

    struct pcb *const g = proc_alloc("G", c->pid);
    assert(g != NULL);
    (void)proc_apply_event(g, PROC_EV_ADMIT);

    /* C enters BLOCKED waiting on G; P is RUNNING */
    (void)proc_apply_event(p, PROC_EV_PREEMPT);
    (void)proc_apply_event(c, PROC_EV_DISPATCH);
    c->wait_reason = (uint32_t)PROC_WAIT_CHILD;
    c->wait_pid = (int32_t)g->pid;
    (void)proc_apply_event(c, PROC_EV_BLOCK);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);

    /* P exits -> P=ZOMBIE, C reparented to kernel (stays BLOCKED), G still C's child */
    (void)proc_apply_event(p, PROC_EV_EXIT);
    assert(p->state == (uint32_t)PROC_ZOMBIE);
    assert(c->ppid == 0U);
    assert(c->parent == 0);
    assert(c->state == (uint32_t)PROC_BLOCKED);
    assert(c->wait_reason == (uint32_t)PROC_WAIT_CHILD);
    assert(c->wait_pid == (int32_t)g->pid);
    assert(c->first_child == (int32_t)g->slot);
    assert(g->ppid == c->pid);
    assert(g->parent == (int32_t)c->slot);
    assert(s->state == (uint32_t)PROC_BLOCKED);
    assert(s->wait_reason == (uint32_t)PROC_WAIT_SLEEP);
    proc_check_invariants();

    /* G exits -> C wakes (READY, wait fields cleared), S remains sleeping */
    (void)proc_apply_event(g, PROC_EV_DISPATCH);
    g->exit_status = user_status_encode_exit(23);
    (void)proc_apply_event(g, PROC_EV_EXIT);
    assert(c->state == (uint32_t)PROC_READY);
    assert(c->wait_reason == (uint32_t)PROC_WAIT_NONE);
    assert(c->wait_pid == 0);
    assert(s->state == (uint32_t)PROC_BLOCKED);
    assert(s->wait_reason == (uint32_t)PROC_WAIT_SLEEP);
    proc_check_invariants();

    /* C resumes and reaps G cleanly */
    (void)proc_apply_event(c, PROC_EV_DISPATCH);
    int g_st = 0;
    const int32_t g_pid = (int32_t)g->pid;
    assert(proc_wait_impl(g_pid, NULL, 0U, &g_st, 0) == g_pid);
    assert(user_status_is_normal(g_st) && (user_status_exit_code(g_st) == 23));
    assert(g->state == (uint32_t)PROC_UNUSED);

    (void)proc_apply_event(c, PROC_EV_EXIT);
    proc_free(p);
    proc_free(c);
    (void)proc_apply_event(s, PROC_EV_KILL);
    proc_free(s);
    proc_check_invariants();

    /*
     * 2. Killing a BLOCKED process that owns a live child (while its parent waits on it).
     */
    test_stubs_reset();
    proc_init();

    struct pcb *const par = proc_alloc("par", 0U);
    assert(par != NULL);
    (void)proc_apply_event(par, PROC_EV_ADMIT);
    struct pcb *const blk = proc_alloc("blk", par->pid);
    assert(blk != NULL);
    (void)proc_apply_event(blk, PROC_EV_ADMIT);
    struct pcb *const kid = proc_alloc("kid", blk->pid);
    assert(kid != NULL);
    (void)proc_apply_event(kid, PROC_EV_ADMIT);

    (void)proc_apply_event(par, PROC_EV_DISPATCH);
    par->wait_reason = (uint32_t)PROC_WAIT_CHILD;
    par->wait_pid = (int32_t)blk->pid;
    (void)proc_apply_event(par, PROC_EV_BLOCK);

    (void)proc_apply_event(blk, PROC_EV_DISPATCH);
    blk->wait_reason = (uint32_t)PROC_WAIT_CHILD;
    blk->wait_pid = (int32_t)kid->pid;
    (void)proc_apply_event(blk, PROC_EV_BLOCK);

    /* Kill blk while BLOCKED -> clears wait fields, reparents kid to kernel, wakes par */
    (void)proc_apply_event(blk, PROC_EV_KILL);
    assert(blk->state == (uint32_t)PROC_ZOMBIE);
    assert(blk->wait_reason == (uint32_t)PROC_WAIT_NONE);
    assert(blk->wake_tick == 0U);
    assert(blk->wait_pid == 0);
    assert(kid->ppid == 0U);
    assert(kid->parent == 0);
    assert(par->state == (uint32_t)PROC_READY);
    assert(par->wait_reason == (uint32_t)PROC_WAIT_NONE);
    assert(par->wait_pid == 0);
    proc_check_invariants();

    (void)proc_apply_event(kid, PROC_EV_KILL);
    proc_free(kid);
    (void)proc_apply_event(par, PROC_EV_DISPATCH);
    const int32_t blk_pid = (int32_t)blk->pid;
    assert(proc_wait_impl(blk_pid, NULL, 0U, NULL, 0) == blk_pid);
    (void)proc_apply_event(par, PROC_EV_EXIT);
    proc_free(par);
    proc_check_invariants();
}

int main(void)
{
    test_basic_wait_and_error_paths();
    test_blocking_wakeup_and_multi_child_orders();
    test_pid_limit_and_syscall_dispatch();
    test_orphan_blocked_parent_tree_and_killed_blocked();

    printf("test_wait: ALL PASS\n");
    return 0;
}
