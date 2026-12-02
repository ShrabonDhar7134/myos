/*
 * Host unit tests for Experiment 8b.1 fork() foundation (ASan + UBSan).
 *
 * Covers:
 *   1-9.  Parent forks one child: positive child PID, child trapframe EAX=0,
 *         all other trapframe fields identical, distinct PIDs, distinct 1 MiB
 *         user bases, disjoint 8 KiB kernel-stack ranges, valid child canary,
 *         copied user memory matches parent, fresh cpu_ctx -> proc_first_entry
 *   10-11. Slot exhaustion (15 user slots full -> -ENOMEM, no leaked NEW slot
 *         or corrupted parent child list, PID counter unchanged)
 *   12.   Ring-0 / NULL trapframe rejection (-EPERM / -EINVAL)
 *   13.   Repeated fork/exit/reap cycles (> MAX_PROCS) + sched_pick_next()
 *         integrity and orphan-child reaping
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
#include "arch/x86/swtch.h"
#include "arch/x86/trapframe.h"
#include "arch/x86/tss.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "stubs/kernel_stubs.h"
#include "syscall.h"
#include "user.h"

#define TEST_USER_MEM_BYTES 4096U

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

void swtch(struct cpu_ctx **old_ctx, struct cpu_ctx *new_ctx)
{
    (void)old_ctx;
    (void)new_ctx;
}

static struct trapframe make_parent_tf(void)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gs = USER_DS;
    tf.fs = USER_DS;
    tf.es = USER_DS;
    tf.ds = USER_DS;
    tf.edi = 0x11111111U;
    tf.esi = 0x22222222U;
    tf.ebp = 0x33333333U;
    tf.ebx = 0x44444444U;
    tf.edx = 0x55555555U;
    tf.ecx = 0x66666666U;
    tf.eax = SYS_FORK;
    tf.vector = SYSCALL_VECTOR;
    tf.error_code = 0U;
    tf.eip = USER_CODE_OFFSET + 0x120U;
    tf.cs = USER_CS;
    tf.eflags = USER_INITIAL_EFLAGS | 0x00000040U; /* include ZF */
    tf.useresp = USER_STACK_TOP - 64U;
    tf.ss = USER_DS;
    return tf;
}

static void test_fork_single_child_and_isolation(void)
{
    test_stubs_reset();
    proc_init();

    struct pcb *const parent = proc_alloc("forkdemo", 0U);
    assert(parent != NULL);
    parent->aspace.entry_offset = USER_CODE_OFFSET;
    parent->aspace.initial_user_esp = USER_STACK_TOP;
    (void)proc_apply_event(parent, PROC_EV_ADMIT);
    (void)proc_apply_event(parent, PROC_EV_DISPATCH);

    uint8_t parent_mem[TEST_USER_MEM_BYTES];
    uint8_t child_mem[TEST_USER_MEM_BYTES];
    for (size_t i = 0U; i < TEST_USER_MEM_BYTES; i++) {
        parent_mem[i] = (uint8_t)((i * 37U) ^ 0xA5U);
    }
    memset(child_mem, 0, sizeof(child_mem));

    const struct trapframe parent_tf = make_parent_tf();
    const struct trapframe saved_parent_tf = parent_tf;
    struct pcb *child = NULL;

    const int32_t rc = proc_fork_impl(&parent_tf, child_mem, parent_mem,
                                      TEST_USER_MEM_BYTES, &child);
    assert(rc > 0);
    assert(child != NULL);
    assert((uint32_t)rc == child->pid);
    assert(child->pid != parent->pid);
    assert(child->ppid == parent->pid);
    assert(child->parent == (int32_t)parent->slot);
    assert(parent->first_child == (int32_t)child->slot);
    assert(child->state == (uint32_t)PROC_READY);

    /* Distinct user-memory bases and disjoint kernel-stack ranges */
    assert(proc_user_base(child) != proc_user_base(parent));
    assert(proc_user_base(parent) == USER_BASE);
    assert(proc_user_base(child) == (USER_BASE + USER_SIZE));
    assert((child->kstack_top <= parent->kstack_base) ||
           (parent->kstack_top <= child->kstack_base));
    assert(*(const uint32_t *)child->kstack_base == KSTACK_CANARY);
    proc_check_canary(child);

    /* User memory matches parent byte-for-byte, and mutating child does not affect parent */
    assert(memcmp(child_mem, parent_mem, TEST_USER_MEM_BYTES) == 0);
    child_mem[128] ^= 0xFFU;
    assert(parent_mem[128] != child_mem[128]);

    /* Child trapframe and cpu_ctx placed at top of child kernel stack */
    const uintptr_t expected_tf_addr = child->kstack_top - sizeof(struct trapframe);
    const uintptr_t expected_ctx_addr = expected_tf_addr - sizeof(struct cpu_ctx);
    assert((uintptr_t)child->ctx == expected_ctx_addr);
    assert(child->ctx->edi == 0U);
    assert(child->ctx->esi == 0U);
    assert(child->ctx->ebx == 0U);
    assert(child->ctx->ebp == 0U);
    assert(child->ctx->eip == (uint32_t)(uintptr_t)proc_first_entry);

    const struct trapframe *const child_tf = (const struct trapframe *)expected_tf_addr;
    assert(child_tf->eax == 0U);
    assert(child_tf->ebx == saved_parent_tf.ebx);
    assert(child_tf->ecx == saved_parent_tf.ecx);
    assert(child_tf->edx == saved_parent_tf.edx);
    assert(child_tf->esi == saved_parent_tf.esi);
    assert(child_tf->edi == saved_parent_tf.edi);
    assert(child_tf->ebp == saved_parent_tf.ebp);
    assert(child_tf->eip == saved_parent_tf.eip);
    assert(child_tf->cs == USER_CS);
    assert(child_tf->eflags == saved_parent_tf.eflags);
    assert(child_tf->useresp == saved_parent_tf.useresp);
    assert(child_tf->ss == USER_DS);
    assert(child_tf->ds == USER_DS);
    assert(child_tf->es == USER_DS);
    assert(child_tf->fs == USER_DS);
    assert(child_tf->gs == USER_DS);

    /* Parent trapframe untouched by fork */
    assert(memcmp(&parent_tf, &saved_parent_tf, sizeof(parent_tf)) == 0);

    /* Clean up child and parent */
    (void)proc_apply_event(child, PROC_EV_KILL);
    (void)proc_apply_event(parent, PROC_EV_EXIT);
    proc_free(child);
    proc_free(parent);
    proc_check_invariants();
}

static void test_fork_rejection_and_slot_exhaustion(void)
{
    test_stubs_reset();
    proc_init();

    const struct trapframe parent_tf = make_parent_tf();
    uint8_t parent_mem[64];
    uint8_t child_mem[64];
    memset(parent_mem, 0x5AU, sizeof(parent_mem));
    memset(child_mem, 0, sizeof(child_mem));

    /* NULL trapframe rejected */
    assert(proc_fork_impl(NULL, child_mem, parent_mem, sizeof(parent_mem), NULL) == -EINVAL);

    /* Kernel PID 0 rejected via both proc_fork_impl and syscall_dispatch */
    assert(proc_fork_impl(&parent_tf, child_mem, parent_mem, sizeof(parent_mem), NULL) == -EPERM);
    struct trapframe sys_tf = parent_tf;
    sys_tf.cs = 0x08U;
    sys_tf.eax = SYS_FORK;
    syscall_dispatch(&sys_tf);
    assert((int32_t)sys_tf.eax == -EPERM);

    /* Spawn parent in slot 1, then fork 14 children (slots 2..15) */
    struct pcb *const parent = proc_alloc("parent", 0U);
    assert(parent != NULL);
    (void)proc_apply_event(parent, PROC_EV_ADMIT);
    (void)proc_apply_event(parent, PROC_EV_DISPATCH);

    struct pcb *children[MAX_PROCS];
    memset(children, 0, sizeof(children));
    for (uint32_t i = 0U; i < (MAX_PROCS - 2U); i++) {
        const int32_t pid = proc_fork_impl(&parent_tf, child_mem, parent_mem,
                                           sizeof(parent_mem), &children[i]);
        assert(pid > 1);
        assert(children[i] != NULL);
    }

    const uint32_t pid_before_fail = proc_next_pid();
    const uint32_t count_before_fail = proc_created_count();
    struct pcb *failed_child = (struct pcb *)(uintptr_t)0x1234U;

    /* 16th user process must fail cleanly with -ENOMEM */
    assert(proc_fork_impl(&parent_tf, child_mem, parent_mem,
                          sizeof(parent_mem), &failed_child) == -ENOMEM);
    assert(proc_next_pid() == pid_before_fail);
    assert(proc_created_count() == count_before_fail);
    proc_check_invariants();

    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        const struct pcb *const slot = proc_slot(i);
        assert(slot->state != (uint32_t)PROC_NEW);
    }

    /* Tear down all 15 user slots cleanly */
    for (uint32_t i = 0U; i < (MAX_PROCS - 2U); i++) {
        (void)proc_apply_event(children[i], PROC_EV_KILL);
        proc_free(children[i]);
    }
    (void)proc_apply_event(parent, PROC_EV_EXIT);
    proc_free(parent);
    proc_check_invariants();
}

static void test_repeated_fork_exit_cycles(void)
{
    test_stubs_reset();
    proc_init();

    const struct trapframe parent_tf = make_parent_tf();
    uint8_t parent_mem[128];
    uint8_t child_mem[128];
    memset(parent_mem, 0x33U, sizeof(parent_mem));

    struct pcb *const parent = proc_alloc("looper", 0U);
    assert(parent != NULL);
    (void)proc_apply_event(parent, PROC_EV_ADMIT);
    (void)proc_apply_event(parent, PROC_EV_DISPATCH);

    for (uint32_t cyc = 0U; cyc < 32U; cyc++) {
        memset(child_mem, 0, sizeof(child_mem));
        struct pcb *child = NULL;
        const int32_t cpid = proc_fork_impl(&parent_tf, child_mem, parent_mem,
                                            sizeof(parent_mem), &child);
        assert(cpid > 1);
        assert(child != NULL);
        assert(child->slot == 2U);

        /* Verify scheduler sees child as READY */
        assert(sched_pick_next(proc_table_raw(), MAX_PROCS, 0U) == (int)child->slot);

        /* Parent yields -> child runs -> child exits -> parent resumes */
        (void)proc_apply_event(parent, PROC_EV_PREEMPT);
        assert(sched_pick_next(proc_table_raw(), MAX_PROCS, parent->slot) == (int)child->slot);
        (void)proc_apply_event(child, PROC_EV_DISPATCH);
        (void)proc_apply_event(child, PROC_EV_EXIT);
        (void)proc_apply_event(parent, PROC_EV_DISPATCH);

        proc_free(child);
        proc_check_invariants();
    }

    assert(proc_next_pid() == 34U);
    (void)proc_apply_event(parent, PROC_EV_EXIT);
    proc_free(parent);
    assert(sched_pick_next(proc_table_raw(), MAX_PROCS, 0U) == -1);
    proc_check_invariants();
}

int main(void)
{
    test_fork_single_child_and_isolation();
    test_fork_rejection_and_slot_exhaustion();
    test_repeated_fork_exit_cycles();

    printf("test_fork: ALL PASS\n");
    return 0;
}
