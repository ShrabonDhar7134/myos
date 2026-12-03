/*
 * MyOS Ring-3 Banker's Algorithm Cleanup & Lifecycle Test Suite (Experiment 12)
 *
 * Driven across 3 phases by kernel/core/main.c (TEST_BANKER_CLEANUP):
 *   Phase 1: Holder faults (#DE) while holding [6,4,4] -> reclaimed & blocked
 *            waiter unblocked; plus fork() unregistered & exec() cleanup checks.
 *   Phase 2: Blocked Banker waiter killed -> removed from queue -> slot reused
 *            by replacement PID -> no stale wakeup or double return.
 *   Phase 3: Pre-granted PROC_READY waiter killed before returning to Ring 3 ->
 *            initial + pre-granted allocation reclaimed once; conservation holds.
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/resource.h>
#include <myos/sync.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PHASE_FAULT_AND_LIFECYCLE 1U
#define PHASE_BLOCKED_KILL_REUSE  2U
#define PHASE_PREGRANT_READY_KILL 3U
#define POLL_YIELD_MAX            500U

static __attribute__((noreturn)) void fail_step(const char *label, int rc)
{
    user_puts("bankercleanup FAIL: ");
    user_puts(label);
    user_puts(" rc=");
    if (rc < 0) {
        user_puts("-");
        user_put_u32((uint32_t)(-rc));
    } else {
        user_put_u32((uint32_t)rc);
    }
    user_puts("\n");
    sys_exit(1);
}

static int res_snapshot(struct banker_snapshot *out)
{
    return (int)syscall3(SYS_RES_TEST_OP, RES_TEST_OP_SNAPSHOT,
                         (uint32_t)(uintptr_t)out,
                         (uint32_t)sizeof(*out));
}

static int res_get_phase(uint32_t *out)
{
    return (int)syscall3(SYS_RES_TEST_OP, RES_TEST_OP_GET_PHASE,
                         (uint32_t)(uintptr_t)out, 0U);
}

static bool vec_eq3(const uint32_t a[BANKER_NUM_RESOURCES],
                    const uint32_t b[BANKER_NUM_RESOURCES])
{
    return (a[0] == b[0]) && (a[1] == b[1]) && (a[2] == b[2]);
}

static uint32_t find_slot_by_pid(const struct banker_snapshot *snap, pid_t pid)
{
    for (uint32_t i = 1U; i < BANKER_MAX_PROCS; i++) {
        if (snap->procs[i].registered && (snap->procs[i].pid == (uint32_t)pid)) {
            return i;
        }
    }
    return 0U;
}

static void assert_conservation(const struct banker_snapshot *snap)
{
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        uint32_t sum = snap->available[r];
        for (uint32_t i = 1U; i < BANKER_MAX_PROCS; i++) {
            if (snap->procs[i].registered) {
                sum += snap->procs[i].allocation[r];
            }
        }
        if (sum != snap->total[r]) {
            fail_step("conservation", (int)r);
        }
    }
}

static __attribute__((noreturn)) void trigger_divzero_fault(void)
{
    __asm__ volatile("xorl %%ecx, %%ecx\n\t"
                     "movl $1, %%eax\n\t"
                     "xorl %%edx, %%edx\n\t"
                     "divl %%ecx\n\t"
                     :
                     :
                     : "eax", "ecx", "edx");
    sys_exit(1);
}

static void run_phase1_fault_and_lifecycle(void)
{
    uint32_t s_held = SYNC_INVALID_HANDLE;
    uint32_t s_crash = SYNC_INVALID_HANDLE;
    if ((sem_create(&s_held, 0U) != 0) || (sem_create(&s_crash, 0U) != 0)) {
        fail_step("P1 sem_create", 1);
    }

    const pid_t holder = sys_fork();
    if (holder < 0) {
        fail_step("P1 fork holder", (int)holder);
    }
    if (holder == 0) {
        if ((res_register((const uint32_t[3]){6U, 4U, 4U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){6U, 4U, 4U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(1);
        }
        (void)sem_post(s_held);
        (void)sem_wait(s_crash);
        trigger_divzero_fault();
    }
    (void)sem_wait(s_held);

    const pid_t waiter = sys_fork();
    if (waiter < 0) {
        fail_step("P1 fork waiter", (int)waiter);
    }
    if (waiter == 0) {
        if (res_register((const uint32_t[3]){2U, 2U, 2U}, BANKER_NUM_RESOURCES) != 0) {
            sys_exit(1);
        }
        if (res_request((const uint32_t[3]){2U, 2U, 2U}, BANKER_NUM_RESOURCES,
                        BANKER_FLAG_BLOCK) != 0) {
            sys_exit(2);
        }
        sys_exit(0);
    }

    struct banker_snapshot snap;
    bool waiter_blocked = false;
    for (uint32_t poll = 0U; poll < POLL_YIELD_MAX; poll++) {
        (void)sys_yield();
        if (res_snapshot(&snap) != 0) {
            fail_step("P1 poll snapshot", 2);
        }
        if (snap.waiter_count == 1U) {
            waiter_blocked = true;
            break;
        }
    }
    if (!waiter_blocked) {
        fail_step("P1 waiter did not block", 3);
    }

    /* Trigger fault in holder -> allocation reclaimed -> waiter wakes & succeeds */
    (void)sem_post(s_crash);

    int h_st = -1;
    int w_st = -1;
    if ((waitpid(holder, &h_st, 0) != holder) || (h_st != USER_STATUS_FAULT(0U)) ||
        (waitpid(waiter, &w_st, 0) != waiter) || (w_st != 0)) {
        fail_step("P1 wait holder/waiter", h_st);
    }
    (void)sem_destroy(s_held);
    (void)sem_destroy(s_crash);

    if ((res_snapshot(&snap) != 0) ||
        !vec_eq3(snap.available, (const uint32_t[3]){6U, 4U, 4U}) ||
        (snap.waiter_count != 0U)) {
        fail_step("P1 post-fault reclaim", 4);
    }
    assert_conservation(&snap);

    /* Fork + Exec lifecycle verification */
    if ((res_register((const uint32_t[3]){4U, 3U, 2U}, BANKER_NUM_RESOURCES) != 0) ||
        (res_request((const uint32_t[3]){2U, 1U, 1U}, BANKER_NUM_RESOURCES,
                     BANKER_FLAG_NONE) != 0)) {
        fail_step("P1 parent register", 5);
    }

    const pid_t fchild = sys_fork();
    if (fchild < 0) {
        fail_step("P1 fork child", (int)fchild);
    }
    if (fchild == 0) {
        struct banker_query q;
        if ((res_query(&q, sizeof(q)) != 0) || (q.registered != 0U) ||
            !vec_eq3(q.allocation, (const uint32_t[3]){0U, 0U, 0U}) ||
            !vec_eq3(q.max, (const uint32_t[3]){0U, 0U, 0U})) {
            sys_exit(1);
        }
        if ((res_register((const uint32_t[3]){1U, 1U, 1U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(2);
        }
        sys_exit(0);
    }
    int fc_st = -1;
    if ((waitpid(fchild, &fc_st, 0) != fchild) || (fc_st != 0)) {
        fail_step("P1 wait fork child", fc_st);
    }

    /* Failed exec must preserve parent Banker state */
    if (sys_exec("no_such_program") != -ENOENT) {
        fail_step("P1 failed exec rc", 6);
    }
    struct banker_query pq;
    if ((res_query(&pq, sizeof(pq)) != 0) || (pq.registered != 1U) ||
        !vec_eq3(pq.allocation, (const uint32_t[3]){2U, 1U, 1U})) {
        fail_step("P1 failed exec lost state", 7);
    }

    /* Successful exec releases old image's Banker resources */
    const pid_t echild = sys_fork();
    if (echild < 0) {
        fail_step("P1 fork execer", (int)echild);
    }
    if (echild == 0) {
        if ((res_register((const uint32_t[3]){2U, 1U, 1U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){2U, 1U, 1U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(1);
        }
        (void)sys_exec("hello");
        sys_exit(2);
    }
    int ec_st = -1;
    if ((waitpid(echild, &ec_st, 0) != echild) || (ec_st != 0)) {
        fail_step("P1 wait exec child", ec_st);
    }

    if (res_release((const uint32_t[3]){2U, 1U, 1U}, BANKER_NUM_RESOURCES) != 0) {
        fail_step("P1 parent release", 8);
    }
    if ((res_snapshot(&snap) != 0) ||
        !vec_eq3(snap.available, (const uint32_t[3]){6U, 4U, 4U})) {
        fail_step("P1 final conservation", 9);
    }
    assert_conservation(&snap);
    user_puts("bankercleanup: P1_fault_and_lifecycle ok\n");
}

static void run_phase2_blocked_kill_and_slot_reuse(void)
{
    uint32_t s_held = SYNC_INVALID_HANDLE;
    uint32_t s_release = SYNC_INVALID_HANDLE;
    uint32_t s_done = SYNC_INVALID_HANDLE;
    if ((sem_create(&s_held, 0U) != 0) || (sem_create(&s_release, 0U) != 0) ||
        (sem_create(&s_done, 0U) != 0)) {
        fail_step("P2 sem_create", 1);
    }

    const pid_t holder = sys_fork();
    if (holder < 0) {
        fail_step("P2 fork holder", (int)holder);
    }
    if (holder == 0) {
        if ((res_register((const uint32_t[3]){5U, 4U, 4U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){5U, 4U, 4U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(1);
        }
        (void)sem_post(s_held);
        (void)sem_wait(s_release);
        if (res_release((const uint32_t[3]){5U, 4U, 4U}, BANKER_NUM_RESOURCES) != 0) {
            sys_exit(2);
        }
        (void)sem_post(s_done);
        sys_exit(0);
    }
    (void)sem_wait(s_held);

    const pid_t victim = sys_fork();
    if (victim < 0) {
        fail_step("P2 fork victim", (int)victim);
    }
    if (victim == 0) {
        if ((res_register((const uint32_t[3]){2U, 0U, 0U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(1);
        }
        user_puts("bankercleanup: blocked_victim waiting\n");
        const int rc = res_request((const uint32_t[3]){1U, 0U, 0U},
                                   BANKER_NUM_RESOURCES, BANKER_FLAG_BLOCK);
        user_puts("bankercleanup: ERROR blocked_victim woke unexpectedly\n");
        sys_exit(rc == 0 ? 1 : 2);
    }

    /* Ensure victim has entered PROC_WAIT_BANKER, then sleep so idle hook kills it */
    struct banker_snapshot snap;
    bool saw_waiter = false;
    for (uint32_t poll = 0U; poll < POLL_YIELD_MAX; poll++) {
        (void)sys_yield();
        if (res_snapshot(&snap) != 0) {
            fail_step("P2 poll snapshot", 2);
        }
        if (snap.waiter_count == 1U) {
            saw_waiter = true;
            break;
        }
    }
    if (!saw_waiter) {
        fail_step("P2 victim did not block", 2);
    }
    (void)sys_sleep(2U);

    int vst = -1;
    if ((waitpid(victim, &vst, 0) != victim) || (vst != USER_STATUS_WATCHDOG)) {
        fail_step("P2 wait victim", vst);
    }

    if ((res_snapshot(&snap) != 0) || (snap.waiter_count != 0U) ||
        !vec_eq3(snap.available, (const uint32_t[3]){1U, 0U, 0U}) ||
        (find_slot_by_pid(&snap, victim) != 0U)) {
        fail_step("P2 victim cleanup state", 2);
    }
    assert_conservation(&snap);

    /* Replacement process reuses victim's PCB slot with a new PID */
    uint32_t s_rep_wait = SYNC_INVALID_HANDLE;
    if (sem_create(&s_rep_wait, 0U) != 0) {
        fail_step("P2 sem_create rep", 3);
    }
    const pid_t replacement = sys_fork();
    if (replacement < 0) {
        fail_step("P2 fork replacement", (int)replacement);
    }
    if (replacement == 0) {
        struct banker_query q;
        if ((res_query(&q, sizeof(q)) != 0) || (q.registered != 0U)) {
            sys_exit(1);
        }
        (void)sem_wait(s_rep_wait);
        if ((res_register((const uint32_t[3]){1U, 0U, 0U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(2);
        }
        sys_exit(0);
    }

    /* Release holder resources -> Available must become [6,4,4], zero stale wakeups */
    (void)sem_post(s_release);
    (void)sem_wait(s_done);

    if ((res_snapshot(&snap) != 0) ||
        !vec_eq3(snap.available, (const uint32_t[3]){6U, 4U, 4U}) ||
        (snap.waiter_count != 0U)) {
        fail_step("P2 post-release no double return", 4);
    }
    assert_conservation(&snap);

    (void)sem_post(s_rep_wait);
    int hst = -1;
    int rst = -1;
    if ((waitpid(holder, &hst, 0) != holder) || (hst != 0) ||
        (waitpid(replacement, &rst, 0) != replacement) || (rst != 0)) {
        fail_step("P2 wait holder/replacement", rst);
    }

    (void)sem_destroy(s_held);
    (void)sem_destroy(s_release);
    (void)sem_destroy(s_done);
    (void)sem_destroy(s_rep_wait);
    user_puts("bankercleanup: P2_blocked_kill_slot_reuse ok\n");
}

static void run_phase3_pregrant_ready_kill(void)
{
    uint32_t s_held = SYNC_INVALID_HANDLE;
    uint32_t s_release = SYNC_INVALID_HANDLE;
    uint32_t s_done = SYNC_INVALID_HANDLE;
    if ((sem_create(&s_held, 0U) != 0) || (sem_create(&s_release, 0U) != 0) ||
        (sem_create(&s_done, 0U) != 0)) {
        fail_step("P3 sem_create", 1);
    }

    const pid_t holder = sys_fork();
    if (holder < 0) {
        fail_step("P3 fork holder", (int)holder);
    }
    if (holder == 0) {
        if ((res_register((const uint32_t[3]){5U, 0U, 0U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){5U, 0U, 0U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(1);
        }
        (void)sem_post(s_held);
        (void)sem_wait(s_release);
        /* Releases [5,0,0] -> waiter gets pre-granted [2,0,0] + woken to READY */
        if (res_release((const uint32_t[3]){5U, 0U, 0U}, BANKER_NUM_RESOURCES) != 0) {
            sys_exit(2);
        }
        (void)sem_post(s_done);
        sys_exit(0);
    }
    (void)sem_wait(s_held);

    const pid_t victim = sys_fork();
    if (victim < 0) {
        fail_step("P3 fork victim", (int)victim);
    }
    if (victim == 0) {
        if ((res_register((const uint32_t[3]){3U, 0U, 0U}, BANKER_NUM_RESOURCES) != 0) ||
            (res_request((const uint32_t[3]){1U, 0U, 0U}, BANKER_NUM_RESOURCES,
                         BANKER_FLAG_NONE) != 0)) {
            sys_exit(1);
        }
        const int rc = res_request((const uint32_t[3]){2U, 0U, 0U},
                                   BANKER_NUM_RESOURCES, BANKER_FLAG_BLOCK);
        user_puts("bankercleanup: ERROR pregranted ready victim ran in Ring 3\n");
        sys_exit(rc == 0 ? 1 : 2);
    }

    /* Ensure victim is blocked in PROC_WAIT_BANKER, then sleep so hook arms target_pid */
    struct banker_snapshot snap;
    bool saw_waiter = false;
    for (uint32_t poll = 0U; poll < POLL_YIELD_MAX; poll++) {
        (void)sys_yield();
        if (res_snapshot(&snap) != 0) {
            fail_step("P3 poll snapshot", 2);
        }
        if (snap.waiter_count == 1U) {
            saw_waiter = true;
            break;
        }
    }
    if (!saw_waiter) {
        fail_step("P3 victim did not block", 2);
    }
    (void)sys_sleep(2U);

    /* Holder releases [5,0,0], pre-granting victim [2,0,0] (total held 3);
     * kernel hook kills victim while PROC_READY before it returns to Ring 3. */
    (void)sem_post(s_release);
    (void)sem_wait(s_done);

    int hst = -1;
    int vst = -1;
    if ((waitpid(holder, &hst, 0) != holder) || (hst != 0) ||
        (waitpid(victim, &vst, 0) != victim) || (vst != USER_STATUS_WATCHDOG)) {
        fail_step("P3 wait children", vst);
    }

    if ((res_snapshot(&snap) != 0) ||
        !vec_eq3(snap.available, (const uint32_t[3]){6U, 4U, 4U}) ||
        (snap.waiter_count != 0U)) {
        fail_step("P3 pregrant reclaim mismatch", 2);
    }
    assert_conservation(&snap);

    (void)sem_destroy(s_held);
    (void)sem_destroy(s_release);
    (void)sem_destroy(s_done);
    user_puts("bankercleanup: P3_pregrant_ready_kill ok\n");
}

int main(void)
{
    uint32_t phase = 0U;
    if (res_get_phase(&phase) != 0) {
        fail_step("get phase", 1);
    }

    if (phase == PHASE_FAULT_AND_LIFECYCLE) {
        run_phase1_fault_and_lifecycle();
    } else if (phase == PHASE_BLOCKED_KILL_REUSE) {
        run_phase2_blocked_kill_and_slot_reuse();
    } else if (phase == PHASE_PREGRANT_READY_KILL) {
        run_phase3_pregrant_ready_kill();
    } else {
        fail_step("unknown phase", (int)phase);
    }

    return 0;
}
