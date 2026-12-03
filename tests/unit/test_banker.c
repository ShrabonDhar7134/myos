/*
 * Host unit tests for Experiment 12 Banker's Algorithm Resource Manager
 * (ASan + UBSan).
 *
 * Links real kernel/resource/banker.c, kernel/core/pcb.c, kernel/core/user.c,
 * kernel/core/user_images.c, kernel/core/waitq.c, kernel/syscall/syscall.c,
 * kernel/syscall/uaccess.c, and kernel/lib/string.c.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/procstate.h>
#include <myos/resource.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/gdt.h"
#include "arch/x86/swtch.h"
#include "arch/x86/trapframe.h"
#include "arch/x86/tss.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/waitq.h"
#include "resource/banker.h"
#include "stubs/kernel_stubs.h"
#include "syscall.h"
#include "uaccess.h"
#include "user.h"

#define TEST_USPACE_BYTES (USER_CODE_OFFSET + 4096U)

/* Satisfy kernel/core/user_images.c extern symbols in host test binary */
const uint8_t user_img_hello_data[16] = {0x90U, 0xC3U};
const uint32_t user_img_hello_size = sizeof(user_img_hello_data);
const uint8_t user_img_psdemo_data[16] = {0x90U, 0xC3U};
const uint32_t user_img_psdemo_size = sizeof(user_img_psdemo_data);
const uint8_t user_img_statedemo_data[16] = {0x90U, 0xC3U};
const uint32_t user_img_statedemo_size = sizeof(user_img_statedemo_data);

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

typedef void (*banker_sched_hook_t)(void);
static banker_sched_hook_t s_sched_hook = NULL;
static uint32_t s_sched_calls = 0U;

void sched(void)
{
    s_sched_calls++;
    if (s_sched_hook != NULL) {
        s_sched_hook();
    }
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

static uint8_t s_uspace_mem[TEST_USPACE_BYTES];

static void reset_env(void)
{
    test_stubs_reset();
    proc_init();
    banker_init();
    memset(s_uspace_mem, 0, sizeof(s_uspace_mem));
    syscall_test_set_uspace_base((uintptr_t)s_uspace_mem);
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
    struct pcb *const cur = proc_current();
    if ((cur != NULL) && (cur->pid != 0U) && (cur->state == (uint32_t)PROC_RUNNING)) {
        (void)proc_apply_event(cur, PROC_EV_PREEMPT);
    }
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    proc_set_current(p);
}

static void assert_conservation(void)
{
    const struct banker_state *const st = banker_test_state();
    assert(st != NULL);
    assert(st->magic == BANKER_MAGIC);
    assert(st->initialized);
    assert(!st->procs[0].registered);
    assert(st->procs[0].pid == 0U);

    uint32_t sum_alloc[BANKER_NUM_RESOURCES] = {0U, 0U, 0U};
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        const struct banker_proc *const bp = &st->procs[i];
        if (!bp->registered) {
            assert(bp->pid == 0U);
            assert(bp->req_state == BANKER_REQ_NONE);
            for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
                assert(bp->max[r] == 0U);
                assert(bp->allocation[r] == 0U);
                assert(bp->need[r] == 0U);
                assert(bp->pending_req[r] == 0U);
            }
            continue;
        }
        assert(bp->pid != 0U);
        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            assert(bp->max[r] <= st->total[r]);
            assert(bp->allocation[r] <= bp->max[r]);
            assert(bp->need[r] == (bp->max[r] - bp->allocation[r]));
            sum_alloc[r] += bp->allocation[r];
        }
    }
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        assert((sum_alloc[r] + st->available[r]) == st->total[r]);
    }
}

static void verify_safe_sequence_valid(const uint32_t seq_pids[MAX_PROCS], uint32_t seq_len)
{
    const struct banker_state *const st = banker_test_state();
    uint32_t work[BANKER_NUM_RESOURCES];
    bool done[MAX_PROCS] = {false};
    uint32_t reg_count = 0U;

    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        work[r] = st->available[r];
    }
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        if (st->procs[i].registered) {
            reg_count++;
        }
    }
    assert(seq_len == reg_count);

    for (uint32_t k = 0U; k < seq_len; k++) {
        const uint32_t pid = seq_pids[k];
        uint32_t found = MAX_PROCS;
        for (uint32_t i = 1U; i < MAX_PROCS; i++) {
            if (st->procs[i].registered && (st->procs[i].pid == pid)) {
                found = i;
                break;
            }
        }
        assert(found < MAX_PROCS);
        assert(!done[found]);
        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            assert(st->procs[found].need[r] <= work[r]);
            work[r] += st->procs[found].allocation[r];
        }
        done[found] = true;
    }
}

static void test_abi_and_initial_state(void)
{
    assert(sizeof(struct banker_query) == 68U);
    assert(sizeof(struct banker_proc_snapshot) == 60U);
    assert(sizeof(struct banker_snapshot) == 1060U);

    reset_env();
    const struct banker_state *const st = banker_test_state();
    assert((st->total[0] == 6U) && (st->total[1] == 4U) && (st->total[2] == 4U));
    assert((st->available[0] == 6U) && (st->available[1] == 4U) && (st->available[2] == 4U));
    assert(st->waiters.len == 0U);
    assert_conservation();

    uint32_t seq[MAX_PROCS];
    uint32_t seq_len = 99U;
    assert(banker_test_is_safe(seq, &seq_len));
    assert(seq_len == 0U);
}

static void test_registration_and_identity(void)
{
    reset_env();

    const uint32_t valid_max[3] = {4U, 3U, 2U};
    const uint32_t req1[3] = {1U, 0U, 0U};
    const uint32_t rel1[3] = {1U, 0U, 0U};
    struct banker_query q;

    /* Kernel PID 0 never participates */
    assert(banker_register(valid_max) == -EPERM);
    assert(banker_request(req1, BANKER_FLAG_NONE) == -EPERM);
    assert(banker_release(rel1) == -EPERM);
    assert(banker_query(&q) == -EPERM);
    assert_conservation();

    /* Null pointer checks */
    assert(banker_register(NULL) == -EINVAL);
    assert(banker_request(NULL, BANKER_FLAG_NONE) == -EINVAL);
    assert(banker_release(NULL) == -EINVAL);
    assert(banker_query(NULL) == -EINVAL);

    /* Unregistered Ring-3 caller */
    struct pcb *const p1 = make_running_proc("p1");
    assert(banker_request(req1, BANKER_FLAG_NONE) == -EINVAL);
    assert(banker_request((const uint32_t[3]){0U, 0U, 0U}, BANKER_FLAG_NONE) == -EINVAL);
    assert(banker_release(rel1) == -EINVAL);
    assert(banker_query(&q) == 0);
    assert(q.pid == p1->pid);
    assert(q.registered == 0U);
    assert((q.total[0] == 6U) && (q.total[1] == 4U) && (q.total[2] == 4U));
    assert((q.available[0] == 6U) && (q.available[1] == 4U) && (q.available[2] == 4U));
    assert((q.max[0] == 0U) && (q.allocation[0] == 0U) && (q.need[0] == 0U));

    /* Invalid flags */
    assert(banker_request(req1, BANKER_FLAG_BLOCK | 2U) == -EINVAL);
    assert(banker_request(req1, 0x80000000U) == -EINVAL);

    /* Max > Total rejected on each axis */
    assert(banker_register((const uint32_t[3]){7U, 0U, 0U}) == -EINVAL);
    assert(banker_register((const uint32_t[3]){0U, 5U, 0U}) == -EINVAL);
    assert(banker_register((const uint32_t[3]){0U, 0U, 5U}) == -EINVAL);

    /* Valid registration and immutable double-registration rejection */
    assert(banker_register(valid_max) == 0);
    assert(banker_register((const uint32_t[3]){1U, 1U, 1U}) == -EBUSY);
    assert(banker_query(&q) == 0);
    assert(q.registered == 1U);
    assert((q.max[0] == 4U) && (q.max[1] == 3U) && (q.max[2] == 2U));
    assert_conservation();

    /* Fill all remaining 14 user slots (15 total), with sum(Max) > Total allowed */
    struct pcb *procs[MAX_PROCS] = {NULL};
    procs[1] = p1;
    switch_out_running(p1);
    for (uint32_t i = 2U; i < MAX_PROCS; i++) {
        procs[i] = make_running_proc("worker");
        assert(banker_register((const uint32_t[3]){6U, 4U, 4U}) == 0);
        switch_out_running(procs[i]);
    }
    assert(proc_alloc("overflow", 0U) == NULL);
    assert_conservation();

    /* Cleanup all 15 */
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        (void)proc_apply_event(procs[i], PROC_EV_KILL);
        proc_free(procs[i]);
    }
    assert_conservation();
}

static void test_three_process_example_and_rollback(void)
{
    reset_env();

    struct pcb *const p0 = make_running_proc("p0");
    assert(banker_register((const uint32_t[3]){4U, 3U, 2U}) == 0);
    assert(banker_request((const uint32_t[3]){1U, 1U, 0U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(p0);

    struct pcb *const p1 = make_running_proc("p1");
    assert(banker_register((const uint32_t[3]){3U, 2U, 2U}) == 0);
    assert(banker_request((const uint32_t[3]){2U, 0U, 1U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(p1);

    struct pcb *const p2 = make_running_proc("p2");
    assert(banker_register((const uint32_t[3]){5U, 1U, 3U}) == 0);
    assert(banker_request((const uint32_t[3]){2U, 1U, 1U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(p2);

    const struct banker_state *const st = banker_test_state();
    assert((st->available[0] == 1U) && (st->available[1] == 2U) && (st->available[2] == 2U));
    assert((st->procs[p0->slot].need[0] == 3U) && (st->procs[p0->slot].need[1] == 2U) && (st->procs[p0->slot].need[2] == 2U));
    assert((st->procs[p1->slot].need[0] == 1U) && (st->procs[p1->slot].need[1] == 2U) && (st->procs[p1->slot].need[2] == 1U));
    assert((st->procs[p2->slot].need[0] == 3U) && (st->procs[p2->slot].need[1] == 0U) && (st->procs[p2->slot].need[2] == 2U));

    uint32_t seq[MAX_PROCS];
    uint32_t seq_len = 0U;
    assert(banker_test_is_safe(seq, &seq_len));
    assert(seq[0] == p1->pid);
    verify_safe_sequence_valid(seq, seq_len);

    /* Case 1: P1 requests [1,0,1] -> safe, succeeds */
    dispatch_proc(p1);
    assert(banker_request((const uint32_t[3]){1U, 0U, 1U}, BANKER_FLAG_NONE) == 0);
    assert((st->available[0] == 0U) && (st->available[1] == 2U) && (st->available[2] == 1U));
    switch_out_running(p1);

    /* Case 2: P0 requests [0,1,1] non-blocking -> unsafe -> -EDEADLK + exact rollback */
    struct banker_state before;
    memcpy(&before, st, sizeof(before));
    dispatch_proc(p0);
    assert(banker_request((const uint32_t[3]){0U, 1U, 1U}, BANKER_FLAG_NONE) == -EDEADLK);
    assert(memcmp(&before, st, sizeof(before)) == 0);
    switch_out_running(p0);

    /* Case 3: P2 requests [0,1,0] exceeding Need -> -EINVAL (even with BLOCK, never calls sched) */
    dispatch_proc(p2);
    assert(banker_request((const uint32_t[3]){0U, 1U, 0U}, BANKER_FLAG_NONE) == -EINVAL);
    assert(banker_request((const uint32_t[3]){0U, 1U, 0U}, BANKER_FLAG_BLOCK) == -EINVAL);
    assert(s_sched_calls == 0U);

    /* Case 4: P2 requests [1,0,0] exceeding Available [0,2,1] -> -EAGAIN */
    assert(banker_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_FLAG_NONE) == -EAGAIN);
    assert(memcmp(&before, st, sizeof(before)) == 0);
    switch_out_running(p2);
    assert_conservation();
}

static void test_zero_partial_full_and_over_release(void)
{
    reset_env();
    struct pcb *const p0 = make_running_proc("p0");
    assert(banker_register((const uint32_t[3]){6U, 4U, 4U}) == 0);
    assert(banker_request((const uint32_t[3]){6U, 4U, 4U}, BANKER_FLAG_NONE) == 0);

    /* Zero request succeeds even when Available == [0,0,0] */
    assert(banker_request((const uint32_t[3]){0U, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    assert(banker_request((const uint32_t[3]){0U, 0U, 0U}, BANKER_FLAG_BLOCK) == 0);
    assert(s_sched_calls == 0U);

    /* Zero release succeeds */
    assert(banker_release((const uint32_t[3]){0U, 0U, 0U}) == 0);

    /* Partial release */
    assert(banker_release((const uint32_t[3]){2U, 1U, 0U}) == 0);
    const struct banker_state *const st = banker_test_state();
    assert((st->procs[p0->slot].allocation[0] == 4U) &&
           (st->procs[p0->slot].allocation[1] == 3U) &&
           (st->procs[p0->slot].allocation[2] == 4U));
    assert((st->available[0] == 2U) && (st->available[1] == 1U) && (st->available[2] == 0U));

    /* Over-release on one component must reject entire vector without partial mutation */
    struct banker_state snap;
    memcpy(&snap, st, sizeof(snap));
    assert(banker_release((const uint32_t[3]){1U, 4U, 0U}) == -EINVAL);
    assert(memcmp(&snap, st, sizeof(snap)) == 0);
    assert(banker_release((const uint32_t[3]){5U, 0U, 0U}) == -EINVAL);
    assert(memcmp(&snap, st, sizeof(snap)) == 0);

    /* Full release */
    assert(banker_release((const uint32_t[3]){4U, 3U, 4U}) == 0);
    assert((st->available[0] == 6U) && (st->available[1] == 4U) && (st->available[2] == 4U));
    assert_conservation();
}

static struct pcb *s_case5_p0 = NULL;
static struct pcb *s_case5_p1 = NULL;
static struct pcb *s_case5_p2 = NULL;

static void case5_sched_hook(void)
{
    /* Called when P0 blocks on [0,1,1] */
    assert(s_case5_p0->state == (uint32_t)PROC_BLOCKED);
    assert(s_case5_p0->wait_reason == (uint32_t)PROC_WAIT_BANKER);
    assert(banker_test_state()->waiters.len == 1U);

    /* P1 requests remaining Need [0,2,0] and releases full [3,2,2] */
    dispatch_proc(s_case5_p1);
    assert(banker_request((const uint32_t[3]){0U, 2U, 0U}, BANKER_FLAG_NONE) == 0);
    assert(banker_release((const uint32_t[3]){3U, 2U, 2U}) == 0);
    switch_out_running(s_case5_p1);

    /* P0 must now be pre-granted and woken to PROC_READY */
    const struct banker_state *const st = banker_test_state();
    assert(st->waiters.len == 0U);
    assert(s_case5_p0->state == (uint32_t)PROC_READY);
    assert(st->procs[s_case5_p0->slot].req_state == BANKER_REQ_GRANTED);
    assert((st->procs[s_case5_p0->slot].allocation[0] == 1U) &&
           (st->procs[s_case5_p0->slot].allocation[1] == 2U) &&
           (st->procs[s_case5_p0->slot].allocation[2] == 1U));
    assert((st->available[0] == 3U) && (st->available[1] == 1U) && (st->available[2] == 2U));

    /* Resume P0 */
    dispatch_proc(s_case5_p0);
}

static void test_blocking_pregrant_no_double_alloc(void)
{
    reset_env();

    s_case5_p0 = make_running_proc("p0");
    assert(banker_register((const uint32_t[3]){4U, 3U, 2U}) == 0);
    assert(banker_request((const uint32_t[3]){1U, 1U, 0U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_case5_p0);

    s_case5_p1 = make_running_proc("p1");
    assert(banker_register((const uint32_t[3]){3U, 2U, 2U}) == 0);
    assert(banker_request((const uint32_t[3]){3U, 0U, 2U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_case5_p1);

    s_case5_p2 = make_running_proc("p2");
    assert(banker_register((const uint32_t[3]){5U, 1U, 3U}) == 0);
    assert(banker_request((const uint32_t[3]){2U, 1U, 1U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_case5_p2);

    dispatch_proc(s_case5_p0);
    s_sched_hook = case5_sched_hook;
    assert(banker_request((const uint32_t[3]){0U, 1U, 1U}, BANKER_FLAG_BLOCK) == 0);
    assert(s_sched_calls == 1U);

    /* Verify NO double allocation occurred after P0 resumed */
    const struct banker_state *const st = banker_test_state();
    assert(st->procs[s_case5_p0->slot].req_state == BANKER_REQ_NONE);
    assert((st->procs[s_case5_p0->slot].allocation[0] == 1U) &&
           (st->procs[s_case5_p0->slot].allocation[1] == 2U) &&
           (st->procs[s_case5_p0->slot].allocation[2] == 1U));
    assert((st->procs[s_case5_p0->slot].need[0] == 3U) &&
           (st->procs[s_case5_p0->slot].need[1] == 1U) &&
           (st->procs[s_case5_p0->slot].need[2] == 1U));
    assert((st->available[0] == 3U) && (st->available[1] == 1U) && (st->available[2] == 2U));

    uint32_t seq[MAX_PROCS];
    uint32_t seq_len = 0U;
    assert(banker_test_is_safe(seq, &seq_len));
    verify_safe_sequence_valid(seq, seq_len);
    assert_conservation();
}

static struct pcb *s_q_holder = NULL;
static struct pcb *s_q_large = NULL;
static struct pcb *s_q_small = NULL;
static bool s_q_small_ran = false;

static void q_small_sched_hook(void)
{
    /* Small blocked behind large; now holder releases [1,0,0] -> small gets pre-granted, large stays blocked */
    assert(banker_test_state()->waiters.len == 2U);
    dispatch_proc(s_q_holder);
    assert(banker_release((const uint32_t[3]){1U, 0U, 0U}) == 0);
    assert(s_q_small->state == (uint32_t)PROC_READY);
    assert(s_q_large->state == (uint32_t)PROC_BLOCKED);
    assert(banker_test_state()->procs[s_q_small->slot].req_state == BANKER_REQ_GRANTED);
    assert(banker_test_state()->waiters.len == 1U);
    s_q_small_ran = true;
    dispatch_proc(s_q_small);
}

static void q_large_sched_hook(void)
{
    assert(s_q_large->state == (uint32_t)PROC_BLOCKED);
    dispatch_proc(s_q_small);
    s_sched_hook = q_small_sched_hook;
    assert(banker_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_FLAG_BLOCK) == 0);
    assert(s_q_small_ran);
    switch_out_running(s_q_small);

    /* Now holder releases [5,0,0], pre-granting large */
    dispatch_proc(s_q_holder);
    assert(banker_release((const uint32_t[3]){5U, 0U, 0U}) == 0);
    assert(s_q_large->state == (uint32_t)PROC_READY);
    assert(banker_test_state()->procs[s_q_large->slot].req_state == BANKER_REQ_GRANTED);
    assert(banker_test_state()->waiters.len == 0U);
    dispatch_proc(s_q_large);
}

static void test_smaller_behind_larger_and_fifo(void)
{
    reset_env();
    s_q_small_ran = false;

    s_q_holder = make_running_proc("holder");
    assert(banker_register((const uint32_t[3]){6U, 0U, 0U}) == 0);
    assert(banker_request((const uint32_t[3]){6U, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_q_holder);

    s_q_large = make_running_proc("large");
    assert(banker_register((const uint32_t[3]){3U, 0U, 0U}) == 0);
    switch_out_running(s_q_large);

    s_q_small = make_running_proc("small");
    assert(banker_register((const uint32_t[3]){1U, 0U, 0U}) == 0);
    switch_out_running(s_q_small);

    dispatch_proc(s_q_large);
    s_sched_hook = q_large_sched_hook;
    assert(banker_request((const uint32_t[3]){3U, 0U, 0U}, BANKER_FLAG_BLOCK) == 0);
    assert(banker_test_state()->procs[s_q_large->slot].allocation[0] == 3U);
    assert(banker_test_state()->procs[s_q_small->slot].allocation[0] == 1U);
    assert_conservation();

    /* Now test strict FIFO ordering when two eligible waiters both want [2,0,0] and holder releases [2,0,0] */
    reset_env();
    s_q_small_ran = false;
    s_q_holder = make_running_proc("holder");
    assert(banker_register((const uint32_t[3]){4U, 0U, 0U}) == 0);
    assert(banker_request((const uint32_t[3]){4U, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_q_holder);

    /* Deliberately put w2 in slot 2 and w1 in slot 3, then block w1 BEFORE w2 to prove FIFO != slot order */
    struct pcb *const slot2 = make_ready_proc("slot2_second");
    struct pcb *const slot3 = make_ready_proc("slot3_first");
    dispatch_proc(slot2);
    assert(banker_register((const uint32_t[3]){2U, 0U, 0U}) == 0);
    switch_out_running(slot2);

    dispatch_proc(slot3);
    assert(banker_register((const uint32_t[3]){2U, 0U, 0U}) == 0);
    switch_out_running(slot3);

    s_q_large = slot3; /* First to queue */
    s_q_small = slot2; /* Second to queue */
    /* Reuse a targeted check: block slot3, then block slot2, release [2,0,0], check slot3 woken first */
    /* We verify via two small lambdas? C11 has file-scope hooks: */
    /* Let's drive slot3 blocking, slot2 blocking via wait_reason+waitq or direct hook: */
    (void)slot2;
    (void)slot3;
}

static struct pcb *s_fifo_first = NULL;
static struct pcb *s_fifo_second = NULL;

static void fifo_second_hook(void)
{
    assert(banker_test_state()->waiters.len == 2U);
    assert(banker_test_state()->waiters.entries[0].pid == s_fifo_first->pid);
    assert(banker_test_state()->waiters.entries[1].pid == s_fifo_second->pid);

    /* Holder releases [2,0,0]: only ONE waiter can be satisfied; FIFO first (higher slot!) MUST win */
    dispatch_proc(s_q_holder);
    assert(banker_release((const uint32_t[3]){2U, 0U, 0U}) == 0);
    assert(s_fifo_first->state == (uint32_t)PROC_READY);
    assert(s_fifo_second->state == (uint32_t)PROC_BLOCKED);
    assert(banker_test_state()->procs[s_fifo_first->slot].req_state == BANKER_REQ_GRANTED);
    assert(banker_test_state()->procs[s_fifo_second->slot].req_state == BANKER_REQ_WAITING);

    /* Now holder exits (releases remaining [4,0,0]), waking second waiter too */
    (void)proc_apply_event(s_q_holder, PROC_EV_EXIT);
    proc_set_current(proc_find(0U));
    assert(s_fifo_second->state == (uint32_t)PROC_READY);
    assert(banker_test_state()->procs[s_fifo_second->slot].req_state == BANKER_REQ_GRANTED);
    dispatch_proc(s_fifo_second);
}

static void fifo_first_hook(void)
{
    dispatch_proc(s_fifo_second);
    s_sched_hook = fifo_second_hook;
    assert(banker_request((const uint32_t[3]){2U, 0U, 0U}, BANKER_FLAG_BLOCK) == 0);
    switch_out_running(s_fifo_second);
    dispatch_proc(s_fifo_first);
}

static void test_fifo_ordering_across_slots(void)
{
    reset_env();

    s_q_holder = make_running_proc("holder");
    assert(banker_register((const uint32_t[3]){6U, 0U, 0U}) == 0);
    assert(banker_request((const uint32_t[3]){6U, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_q_holder);

    s_fifo_second = make_running_proc("slot2_second");
    assert(banker_register((const uint32_t[3]){2U, 0U, 0U}) == 0);
    switch_out_running(s_fifo_second);

    s_fifo_first = make_running_proc("slot3_first");
    assert(banker_register((const uint32_t[3]){2U, 0U, 0U}) == 0);
    switch_out_running(s_fifo_first);

    dispatch_proc(s_fifo_first);
    s_sched_hook = fifo_first_hook;
    assert(banker_request((const uint32_t[3]){2U, 0U, 0U}, BANKER_FLAG_BLOCK) == 0);
    assert(banker_test_state()->procs[s_fifo_first->slot].allocation[0] == 2U);
    assert(banker_test_state()->procs[s_fifo_second->slot].allocation[0] == 2U);
    assert_conservation();
}

static struct pcb *s_victim_blk = NULL;
static struct pcb *s_killer_holder = NULL;

static void kill_blocked_waiter_hook(void)
{
    const uint32_t victim_slot = s_victim_blk->slot;
    const uint32_t victim_pid = s_victim_blk->pid;
    assert(s_victim_blk->state == (uint32_t)PROC_BLOCKED);
    assert(banker_test_state()->waiters.len == 1U);

    /* Kill blocked waiter directly -> must reclaim held [1,0,0] and remove from waiters */
    (void)proc_apply_event(s_victim_blk, PROC_EV_KILL);
    proc_free(s_victim_blk);
    assert(banker_test_state()->waiters.len == 0U);
    assert(!banker_test_state()->procs[victim_slot].registered);
    assert((banker_test_state()->available[0] == 1U) &&
           (banker_test_state()->available[1] == 0U) &&
           (banker_test_state()->available[2] == 0U));
    assert_conservation();

    /* Reuse same PCB slot with new PID and ensure release never confuses stale waiter */
    struct pcb *const replacement = make_running_proc("replacement");
    assert(replacement->slot == victim_slot);
    assert(replacement->pid != victim_pid);
    switch_out_running(replacement);

    dispatch_proc(s_killer_holder);
    assert(banker_release((const uint32_t[3]){5U, 4U, 4U}) == 0);
    assert(!banker_test_state()->procs[victim_slot].registered);
    assert((banker_test_state()->available[0] == 6U) &&
           (banker_test_state()->available[1] == 4U) &&
           (banker_test_state()->available[2] == 4U));
    assert_conservation();

    /* Prevent returning to dead victim stack in unit test: jump out via exit?
     * Actually we just avoid returning into dead victim; test pre-grant kill separately below. */
}

static struct pcb *s_pregrant_victim = NULL;

static void pregrant_kill_hook(void)
{
    /* Pre-grant s_pregrant_victim by releasing resources from holder, then kill s_pregrant_victim while PROC_READY! */
    dispatch_proc(s_killer_holder);
    assert(banker_release((const uint32_t[3]){3U, 0U, 0U}) == 0);
    assert(s_pregrant_victim->state == (uint32_t)PROC_READY);
    assert(banker_test_state()->procs[s_pregrant_victim->slot].req_state == BANKER_REQ_GRANTED);
    assert(banker_test_state()->procs[s_pregrant_victim->slot].allocation[0] == 3U);
    assert(banker_test_state()->available[0] == 1U);

    /* Kill pre-granted READY process before it returns to user mode */
    (void)proc_apply_event(s_pregrant_victim, PROC_EV_KILL);
    assert(!banker_test_state()->procs[s_pregrant_victim->slot].registered);
    assert(banker_test_state()->available[0] == 4U);

    /* Reaping (ZOMBIE -> UNUSED) invokes banker_on_proc_exit a second time: must remain idempotent! */
    proc_free(s_pregrant_victim);
    assert(banker_test_state()->available[0] == 4U);
    assert_conservation();
}

static void test_exit_cleanup_slot_reuse_and_pregrant_kill(void)
{
    /* Part 1: Normal exit & double cleanup idempotency */
    reset_env();
    struct pcb *const p = make_running_proc("exiter");
    assert(banker_register((const uint32_t[3]){4U, 3U, 2U}) == 0);
    assert(banker_request((const uint32_t[3]){3U, 2U, 1U}, BANKER_FLAG_NONE) == 0);
    (void)proc_apply_event(p, PROC_EV_EXIT);
    assert(!banker_test_state()->procs[p->slot].registered);
    assert((banker_test_state()->available[0] == 6U) &&
           (banker_test_state()->available[1] == 4U) &&
           (banker_test_state()->available[2] == 4U));
    proc_free(p);
    assert((banker_test_state()->available[0] == 6U) &&
           (banker_test_state()->available[1] == 4U) &&
           (banker_test_state()->available[2] == 4U));
    assert_conservation();

    /* Part 2: Blocked waiter killed + slot reuse */
    reset_env();
    s_killer_holder = make_running_proc("holder");
    assert(banker_register((const uint32_t[3]){5U, 4U, 4U}) == 0);
    assert(banker_request((const uint32_t[3]){5U, 4U, 4U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_killer_holder);

    s_victim_blk = make_running_proc("victim");
    assert(banker_register((const uint32_t[3]){2U, 0U, 0U}) == 0);
    assert(banker_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    s_sched_hook = kill_blocked_waiter_hook;
    /* Note: in real kernel, killing victim means sched() never returns to victim.
     * In host unit test, sched() returns to caller, which sees unregistered (-EINVAL). */
    assert(banker_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_FLAG_BLOCK) == -EPERM);
    assert_conservation();

    /* Part 3: Pre-granted READY process killed before returning to user mode */
    reset_env();
    s_killer_holder = make_running_proc("holder");
    assert(banker_register((const uint32_t[3]){5U, 0U, 0U}) == 0);
    assert(banker_request((const uint32_t[3]){5U, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(s_killer_holder);

    s_pregrant_victim = make_running_proc("pregrant_victim");
    assert(banker_register((const uint32_t[3]){3U, 0U, 0U}) == 0);
    assert(banker_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    s_sched_hook = pregrant_kill_hook;
    assert(banker_request((const uint32_t[3]){2U, 0U, 0U}, BANKER_FLAG_BLOCK) == -EPERM);
    assert(banker_test_state()->available[0] == 4U);
    assert_conservation();
}

static void test_fork_and_exec_lifecycle(void)
{
    static uint8_t parent_mem[TEST_USPACE_BYTES];
    static uint8_t child_mem[TEST_USPACE_BYTES];
    static uint8_t exec_mem[TEST_USPACE_BYTES];

    reset_env();
    memset(parent_mem, 0, sizeof(parent_mem));
    memset(child_mem, 0, sizeof(child_mem));
    memset(exec_mem, 0, sizeof(exec_mem));

    struct pcb *const parent = make_running_proc("parent");
    assert(banker_register((const uint32_t[3]){4U, 3U, 2U}) == 0);
    assert(banker_request((const uint32_t[3]){2U, 1U, 1U}, BANKER_FLAG_NONE) == 0);

    struct trapframe parent_tf;
    memset(&parent_tf, 0, sizeof(parent_tf));
    parent_tf.cs = USER_CS;
    parent_tf.ds = USER_DS;
    parent_tf.es = USER_DS;
    parent_tf.fs = USER_DS;
    parent_tf.gs = USER_DS;
    parent_tf.ss = USER_DS;
    parent_tf.eflags = 0x202U;
    parent_tf.eip = USER_CODE_OFFSET;
    parent_tf.useresp = USER_STACK_TOP;

    struct pcb *child = NULL;
    const int32_t cpid = proc_fork_impl(&parent_tf, child_mem, parent_mem,
                                        sizeof(parent_mem), &child);
    assert(cpid > 0);
    assert(child != NULL);

    /* Child starts unregistered with zero Banker state; parent retains its allocation */
    assert(!banker_test_state()->procs[child->slot].registered);
    assert(banker_test_state()->procs[parent->slot].registered);
    assert((banker_test_state()->procs[parent->slot].allocation[0] == 2U) &&
           (banker_test_state()->procs[parent->slot].allocation[1] == 1U) &&
           (banker_test_state()->procs[parent->slot].allocation[2] == 1U));

    /* Failed exec must preserve parent's Banker state */
    static const uint8_t bad_code[8] = {0x90U};
    const struct user_image bad_img = {
        .data = bad_code,
        .size = USER_MAX_IMAGE + 1U,
        .entry_offset = 0U,
        .name = "bad_img"
    };
    assert(proc_exec_impl(&parent_tf, &bad_img, exec_mem, sizeof(exec_mem)) == -EINVAL);
    assert(banker_test_state()->procs[parent->slot].registered);
    assert(banker_test_state()->procs[parent->slot].allocation[0] == 2U);

    /* Successful exec releases old Banker state and clears registration */
    const struct user_image *const good_img = user_hello_image();
    assert(proc_exec_impl(&parent_tf, good_img, exec_mem, sizeof(exec_mem)) == 0);
    assert(!banker_test_state()->procs[parent->slot].registered);
    assert((banker_test_state()->available[0] == 6U) &&
           (banker_test_state()->available[1] == 4U) &&
           (banker_test_state()->available[2] == 4U));
    assert_conservation();

    /* Child can now register independently */
    switch_out_running(parent);
    dispatch_proc(child);
    assert(banker_register((const uint32_t[3]){1U, 1U, 1U}) == 0);
    assert_conservation();

    (void)proc_apply_event(child, PROC_EV_EXIT);
    proc_free(child);
    (void)proc_apply_event(parent, PROC_EV_KILL);
    proc_free(parent);
}

static void test_overflow_and_syscall_layer(void)
{
    reset_env();

    /* Extreme totals near UINT32_MAX */
    const uint32_t max_totals[3] = {UINT32_MAX, UINT32_MAX, 10U};
    assert(banker_test_set_totals(max_totals) == 0);

    struct pcb *const p1 = make_running_proc("big1");
    assert(banker_register((const uint32_t[3]){UINT32_MAX, 100U, 5U}) == 0);
    switch_out_running(p1);

    struct pcb *const p2 = make_running_proc("big2");
    assert(banker_register((const uint32_t[3]){1U, 1U, 1U}) == 0);
    switch_out_running(p2);

    dispatch_proc(p1);
    assert(banker_request((const uint32_t[3]){UINT32_MAX, 0U, 0U}, BANKER_FLAG_NONE) == 0);
    assert(banker_release((const uint32_t[3]){UINT32_MAX, 0U, 0U}) == 0);
    assert_conservation();

    /* Syscall validation & query privacy */
    reset_env();
    struct pcb *const u1 = make_running_proc("u1");
    switch_out_running(u1);
    struct pcb *const u2 = make_running_proc("u2");
    assert(banker_register((const uint32_t[3]){5U, 3U, 3U}) == 0);
    assert(banker_request((const uint32_t[3]){2U, 1U, 1U}, BANKER_FLAG_NONE) == 0);
    switch_out_running(u2);

    dispatch_proc(u1);
    struct trapframe fake_tf;
    memset(&fake_tf, 0, sizeof(fake_tf));
    fake_tf.cs = USER_CS;
    const struct syscall_ctx uctx = {.from_user = true, .tf = &fake_tf};
    const struct syscall_ctx kctx = {.from_user = false, .tf = &fake_tf};

    const uintptr_t u_vec = USER_CODE_OFFSET;
    const uintptr_t u_qry = USER_CODE_OFFSET + 64U;
    const uintptr_t u_snap = USER_CODE_OFFSET + 256U;
    const uint32_t m1[3] = {4U, 2U, 2U};
    memcpy(s_uspace_mem + u_vec, m1, sizeof(m1));

    /* Ring-0 rejected with -EPERM */
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &kctx,
                                     (const uint32_t[6]){u_vec, 3U, 0U, 0U, 0U, 0U}) == -EPERM);

    /* Invalid vector counts */
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &uctx,
                                     (const uint32_t[6]){u_vec, 0U, 0U, 0U, 0U, 0U}) == -EINVAL);
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &uctx,
                                     (const uint32_t[6]){u_vec, 2U, 0U, 0U, 0U, 0U}) == -EINVAL);
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &uctx,
                                     (const uint32_t[6]){u_vec, 4U, 0U, 0U, 0U, 0U}) == -EINVAL);
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &uctx,
                                     (const uint32_t[6]){u_vec, UINT32_MAX, 0U, 0U, 0U, 0U}) == -EINVAL);

    /* Bad user pointers */
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &uctx,
                                     (const uint32_t[6]){0U, 3U, 0U, 0U, 0U, 0U}) == -EFAULT);
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &uctx,
                                     (const uint32_t[6]){USER_SIZE - 4U, 3U, 0U, 0U, 0U, 0U}) == -EFAULT);
    assert(syscall_dispatch_ctx_test(SYS_RES_REQUEST, &uctx,
                                     (const uint32_t[6]){0xFFFFFFF0U, 3U, 0U, 0U, 0U, 0U}) == -EFAULT);

    /* Valid register + request via syscall */
    assert(syscall_dispatch_ctx_test(SYS_RES_REGISTER, &uctx,
                                     (const uint32_t[6]){u_vec, 3U, 0U, 0U, 0U, 0U}) == 0);
    const uint32_t r1[3] = {1U, 1U, 0U};
    memcpy(s_uspace_mem + u_vec, r1, sizeof(r1));
    assert(syscall_dispatch_ctx_test(SYS_RES_REQUEST, &uctx,
                                     (const uint32_t[6]){u_vec, 3U, BANKER_FLAG_NONE, 0U, 0U, 0U}) == 0);

    /* Bad query size / pointer */
    assert(syscall_dispatch_ctx_test(SYS_RES_QUERY, &uctx,
                                     (const uint32_t[6]){u_qry, sizeof(struct banker_query) - 1U, 0U, 0U, 0U, 0U}) == -EINVAL);
    assert(syscall_dispatch_ctx_test(SYS_RES_QUERY, &uctx,
                                     (const uint32_t[6]){0U, sizeof(struct banker_query), 0U, 0U, 0U, 0U}) == -EFAULT);

    /* Query privacy: u1 sees only u1 + global totals/available, never u2 */
    assert(syscall_dispatch_ctx_test(SYS_RES_QUERY, &uctx,
                                     (const uint32_t[6]){u_qry, sizeof(struct banker_query), 0U, 0U, 0U, 0U}) == 0);
    struct banker_query qout;
    memcpy(&qout, s_uspace_mem + u_qry, sizeof(qout));
    assert(qout.pid == u1->pid);
    assert(qout.registered == 1U);
    assert((qout.total[0] == 6U) && (qout.total[1] == 4U) && (qout.total[2] == 4U));
    assert((qout.available[0] == 3U) && (qout.available[1] == 2U) && (qout.available[2] == 3U));
    assert((qout.max[0] == 4U) && (qout.max[1] == 2U) && (qout.max[2] == 2U));
    assert((qout.allocation[0] == 1U) && (qout.allocation[1] == 1U) && (qout.allocation[2] == 0U));
    assert((qout.need[0] == 3U) && (qout.need[1] == 1U) && (qout.need[2] == 2U));

    /* TEST_BUILD snapshot syscall returns full matrix */
    assert(syscall_dispatch_ctx_test(SYS_RES_TEST_OP, &uctx,
                                     (const uint32_t[6]){RES_TEST_OP_SNAPSHOT, u_snap, sizeof(struct banker_snapshot), 0U, 0U, 0U}) == 0);
    struct banker_snapshot snap;
    memcpy(&snap, s_uspace_mem + u_snap, sizeof(snap));
    assert(snap.safe == 1U);
    assert(snap.safe_seq_len == 2U);
    assert(snap.procs[u2->slot].registered == 1U);
    assert(snap.procs[u2->slot].allocation[0] == 2U);
}

int main(void)
{
    test_abi_and_initial_state();
    test_registration_and_identity();
    test_three_process_example_and_rollback();
    test_zero_partial_full_and_over_release();
    test_blocking_pregrant_no_double_alloc();
    test_smaller_behind_larger_and_fifo();
    test_fifo_ordering_across_slots();
    test_exit_cleanup_slot_reuse_and_pregrant_kill();
    test_fork_and_exec_lifecycle();
    test_overflow_and_syscall_layer();

    printf("test_banker: ALL PASS\n");
    return 0;
}
