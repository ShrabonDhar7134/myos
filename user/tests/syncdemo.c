/*
 * MyOS Ring-3 Synchronization Integration Test Suite (Exercise 11b)
 *
 * Exercises user-space int 0x80 mutex and semaphore syscalls across scenarios A-H:
 *   A. Deterministic lost update without mutex (counter < 20)
 *   B. Mutex-protected read-modify-write (counter == 20)
 *   C. Semaphore concurrency limit (initial count 2, 4 workers, max_active == 2)
 *   D. FIFO mutex handoff order ([1, 2, 3])
 *   E. Invalid-handle, stale-handle, cross-type, EBUSY, EAGAIN, EFAULT, EOVERFLOW
 *   F. Mutex owner death poisoning (-EOWNERDEAD)
 *   G. Real Ring-3 timer preemption & semaphore token preservation
 *   H. Deterministic semaphore & mutex anti-barging against pending READY waiter
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/sync.h>
#include <myos/syscall.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LOST_UPDATE_ITERS   10U
#define EXPECTED_MUTEX_SUM  20U
#define SEM_LIMIT_WORKERS   4U
#define SEM_LIMIT_CAP       2U
#define FIFO_WORKERS        3U
#define PREEMPT_PRODUCERS   2U
#define PREEMPT_PROD_ITERS  6U
#define PREEMPT_CONSUMERS   3U
#define PREEMPT_CONS_ITERS  4U
#define PREEMPT_HOG_TICKS   6U
#define BAD_KERNEL_PTR      0xC0000000U
#define BAD_LOW_PTR         0x00000100U
#define LOG_TAG_BARGER_SEM  101U
#define LOG_TAG_WAITER_SEM  202U
#define LOG_TAG_BARGER_MTX  301U
#define LOG_TAG_WAITER_MTX  402U
#define FORGED_BAD_TYPE     0xF0000100U
#define FORGED_BAD_GEN      0x10000000U
#define FORGED_BAD_SLOT     0x100001FFU

static __attribute__((noreturn)) void fail_step(const char *label, int rc)
{
    user_puts("syncdemo FAIL: ");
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

static int sync_test_call(uint32_t op, uint32_t a1, uint32_t a2)
{
    return (int)syscall3(SYS_SYNC_TEST_OP, op, a1, a2);
}

static void test_reset_or_fail(const char *ctx)
{
    const int rc = sync_test_call(SYNC_TEST_OP_RESET, 0U, 0U);
    if (rc != 0) {
        fail_step(ctx, rc);
    }
}

static void wait_child_ok(pid_t pid, const char *label)
{
    int st = -1;
    if ((waitpid(pid, &st, 0) != pid) || (st != 0)) {
        fail_step(label, st);
    }
}

static void spin_until_ticks(uint32_t delta_ticks)
{
    const uint32_t start = sys_ticks();
    while ((sys_ticks() - start) < delta_ticks) {
        __asm__ volatile("nop");
    }
}

/*
 * Race explanation (Scenario A):
 * Each worker performs READ -> sys_yield() -> WRITE without holding any lock.
 * Because sys_yield() switches to the sibling worker after reading the current
 * counter value and before writing val + 1, both workers read the same value
 * and the second writer overwrites the first worker's increment (lost update).
 */
static void run_rmw_worker(bool use_mutex, uint32_t mtx)
{
    for (uint32_t i = 0U; i < LOST_UPDATE_ITERS; i++) {
        if (use_mutex && (mutex_lock(mtx) != 0)) {
            sys_exit(1);
        }
        uint32_t val = 0U;
        if (sync_test_call(SYNC_TEST_OP_READ, (uint32_t)(uintptr_t)&val, 0U) != 0) {
            sys_exit(2);
        }
        /* Intentional race window: unguarded yield lets peer read stale val. */
        (void)sys_yield();
        if (sync_test_call(SYNC_TEST_OP_WRITE, val + 1U, 0U) != 0) {
            sys_exit(3);
        }
        if (use_mutex && (mutex_unlock(mtx) != 0)) {
            sys_exit(4);
        }
    }
    sys_exit(0);
}

static void test_a_lost_update(void)
{
    test_reset_or_fail("A reset");
    const pid_t w1 = sys_fork();
    if (w1 == 0) {
        run_rmw_worker(false, SYNC_INVALID_HANDLE);
    }
    const pid_t w2 = sys_fork();
    if (w2 == 0) {
        run_rmw_worker(false, SYNC_INVALID_HANDLE);
    }
    if ((w1 < 0) || (w2 < 0)) {
        fail_step("A fork", 1);
    }

    wait_child_ok(w1, "A wait w1");
    wait_child_ok(w2, "A wait w2");

    uint32_t val = 0U;
    if ((sync_test_call(SYNC_TEST_OP_READ, (uint32_t)(uintptr_t)&val, 0U) != 0) ||
        (val == 0U) || (val >= EXPECTED_MUTEX_SUM)) {
        fail_step("A counter check", (int)val);
    }
    user_puts("syncdemo: A_lost_update ok\n");
}

static void test_b_mutex_protected(void)
{
    test_reset_or_fail("B reset");
    uint32_t m = SYNC_INVALID_HANDLE;
    if (mutex_create(&m) != 0) {
        fail_step("B mutex_create", 1);
    }

    const pid_t w1 = sys_fork();
    if (w1 == 0) {
        run_rmw_worker(true, m);
    }
    const pid_t w2 = sys_fork();
    if (w2 == 0) {
        run_rmw_worker(true, m);
    }
    if ((w1 < 0) || (w2 < 0)) {
        fail_step("B fork", 2);
    }

    wait_child_ok(w1, "B wait w1");
    wait_child_ok(w2, "B wait w2");

    uint32_t val = 0U;
    if ((sync_test_call(SYNC_TEST_OP_READ, (uint32_t)(uintptr_t)&val, 0U) != 0) ||
        (val != EXPECTED_MUTEX_SUM) || (mutex_destroy(m) != 0)) {
        fail_step("B verify", (int)val);
    }
    user_puts("syncdemo: B_mutex_protected ok\n");
}

static void test_c_sem_concurrency(void)
{
    test_reset_or_fail("C reset");
    uint32_t s = SYNC_INVALID_HANDLE;
    if (sem_create(&s, SEM_LIMIT_CAP) != 0) {
        fail_step("C sem_create", 1);
    }

    pid_t pids[SEM_LIMIT_WORKERS];
    for (uint32_t i = 0U; i < SEM_LIMIT_WORKERS; i++) {
        pids[i] = sys_fork();
        if (pids[i] < 0) {
            fail_step("C fork", (int)pids[i]);
        }
        if (pids[i] == 0) {
            if (sem_wait(s) != 0) {
                sys_exit(250);
            }
            uint32_t active = 0U;
            if ((sync_test_call(SYNC_TEST_OP_SEM_ENTER, (uint32_t)(uintptr_t)&active, 0U) != 0) ||
                (active > SEM_LIMIT_CAP)) {
                sys_exit(251);
            }
            (void)sys_sleep(2U);
            uint32_t max_seen = 0U;
            if (sync_test_call(SYNC_TEST_OP_SEM_LEAVE, (uint32_t)(uintptr_t)&max_seen, 0U) != 0) {
                sys_exit(252);
            }
            if (sem_post(s) != 0) {
                sys_exit(253);
            }
            sys_exit((int)max_seen);
        }
    }

    int peak = 0;
    for (uint32_t i = 0U; i < SEM_LIMIT_WORKERS; i++) {
        int st = -1;
        if ((waitpid(pids[i], &st, 0) != pids[i]) || (st > (int)SEM_LIMIT_CAP) || (st <= 0)) {
            fail_step("C worker st", st);
        }
        if (st > peak) {
            peak = st;
        }
    }
    if ((peak != (int)SEM_LIMIT_CAP) || (sem_destroy(s) != 0)) {
        fail_step("C peak verify", peak);
    }
    user_puts("syncdemo: C_sem_concurrency ok\n");
}

static void test_d_fifo_handoff(void)
{
    test_reset_or_fail("D reset");
    uint32_t m = SYNC_INVALID_HANDLE;
    if ((mutex_create(&m) != 0) || (mutex_lock(m) != 0)) {
        fail_step("D setup", 1);
    }

    pid_t pids[FIFO_WORKERS];
    for (uint32_t id = 1U; id <= FIFO_WORKERS; id++) {
        pids[id - 1U] = sys_fork();
        if (pids[id - 1U] < 0) {
            fail_step("D fork", (int)pids[id - 1U]);
        }
        if (pids[id - 1U] == 0) {
            if (mutex_lock(m) != 0) {
                sys_exit(1);
            }
            if (sync_test_call(SYNC_TEST_OP_LOG_PUSH, id, 0U) != 0) {
                sys_exit(2);
            }
            if (mutex_unlock(m) != 0) {
                sys_exit(3);
            }
            sys_exit(0);
        }
        (void)sys_sleep(1U);
    }

    if (mutex_unlock(m) != 0) {
        fail_step("D unlock", 2);
    }
    for (uint32_t i = 0U; i < FIFO_WORKERS; i++) {
        wait_child_ok(pids[i], "D wait");
    }

    uint32_t entries[FIFO_WORKERS];
    const int n = sync_test_call(SYNC_TEST_OP_LOG_READ,
                                 (uint32_t)(uintptr_t)entries, FIFO_WORKERS);
    if ((n != (int)FIFO_WORKERS) || (entries[0] != 1U) ||
        (entries[1] != 2U) || (entries[2] != 3U) || (mutex_destroy(m) != 0)) {
        fail_step("D fifo verify", n);
    }
    user_puts("syncdemo: D_fifo_handoff ok\n");
}

static void test_e_errors_basic(void)
{
    if ((mutex_create(NULL) != -EFAULT) ||
        (mutex_create((uint32_t *)(uintptr_t)BAD_LOW_PTR) != -EFAULT) ||
        (mutex_create((uint32_t *)(uintptr_t)BAD_KERNEL_PTR) != -EFAULT) ||
        (mutex_create((uint32_t *)(uintptr_t)(USER_SIZE - 2U)) != -EFAULT) ||
        (sem_create(NULL, 0U) != -EFAULT) ||
        (sem_create((uint32_t *)(uintptr_t)BAD_KERNEL_PTR, 0U) != -EFAULT)) {
        fail_step("E pointer faults", 1);
    }

    static const uint32_t bad_handles[4] = {
        SYNC_INVALID_HANDLE, FORGED_BAD_TYPE, FORGED_BAD_GEN, FORGED_BAD_SLOT
    };
    for (uint32_t i = 0U; i < 4U; i++) {
        if ((mutex_destroy(bad_handles[i]) != -EINVAL) ||
            (mutex_lock(bad_handles[i]) != -EINVAL) ||
            (mutex_trylock(bad_handles[i]) != -EINVAL) ||
            (mutex_unlock(bad_handles[i]) != -EINVAL) ||
            (sem_destroy(bad_handles[i]) != -EINVAL) ||
            (sem_wait(bad_handles[i]) != -EINVAL) ||
            (sem_trywait(bad_handles[i]) != -EINVAL) ||
            (sem_post(bad_handles[i]) != -EINVAL)) {
            fail_step("E invalid handles", (int)i);
        }
    }

    uint32_t m = SYNC_INVALID_HANDLE;
    uint32_t s = SYNC_INVALID_HANDLE;
    if ((sem_create(&s, KSEM_VALUE_MAX + 1U) != -EINVAL) ||
        (mutex_create(&m) != 0) || (sem_create(&s, 0U) != 0)) {
        fail_step("E create", 2);
    }
    if ((mutex_lock(s) != -EINVAL) || (sem_wait(m) != -EINVAL) ||
        (mutex_unlock(m) != -EINVAL) || (sem_trywait(s) != -EAGAIN)) {
        fail_step("E cross-type / trywait", 3);
    }

    if (mutex_lock(m) != 0) {
        fail_step("E stale/deadlk lock", 4);
    }
    if ((mutex_lock(m) != -EDEADLK) || (mutex_trylock(m) != -EDEADLK) ||
        (mutex_destroy(m) != -EBUSY) || (mutex_unlock(m) != 0) ||
        (mutex_destroy(m) != 0) || (mutex_lock(m) != -EINVAL) ||
        (sem_destroy(s) != 0) || (sem_wait(s) != -EINVAL)) {
        fail_step("E stale / deadlk", 5);
    }

    uint32_t smax = SYNC_INVALID_HANDLE;
    if ((sem_create(&smax, KSEM_VALUE_MAX) != 0) ||
        (sem_post(smax) != -EOVERFLOW) || (sem_destroy(smax) != 0)) {
        fail_step("E overflow", 5);
    }
}

static void test_e_errors_contention(void)
{
    uint32_t m = SYNC_INVALID_HANDLE;
    uint32_t s = SYNC_INVALID_HANDLE;
    if ((mutex_create(&m) != 0) || (sem_create(&s, 0U) != 0)) {
        fail_step("E2 create", 1);
    }

    const pid_t holder = sys_fork();
    if (holder < 0) {
        fail_step("E2 fork holder", (int)holder);
    }
    if (holder == 0) {
        if (mutex_lock(m) != 0) {
            sys_exit(1);
        }
        (void)sys_sleep(2U);
        (void)mutex_unlock(m);
        sys_exit(0);
    }
    (void)sys_sleep(1U);
    if ((mutex_trylock(m) != -EBUSY) || (mutex_unlock(m) != -EPERM)) {
        fail_step("E2 trylock/non-owner", 2);
    }
    wait_child_ok(holder, "E2 wait holder");

    if (mutex_lock(m) != 0) {
        fail_step("E2 lock", 3);
    }
    const pid_t mw = sys_fork();
    if (mw == 0) {
        sys_exit(mutex_lock(m) == 0 ? 0 : 1);
    }
    const pid_t sw = sys_fork();
    if (sw == 0) {
        sys_exit(sem_wait(s) == 0 ? 0 : 1);
    }
    if ((mw < 0) || (sw < 0)) {
        fail_step("E2 fork waiters", 4);
    }
    (void)sys_sleep(1U);
    if ((mutex_destroy(m) != -EBUSY) || (sem_destroy(s) != -EBUSY)) {
        fail_step("E2 destroy with waiters", 5);
    }
    if ((mutex_unlock(m) != 0) || (sem_post(s) != 0)) {
        fail_step("E2 release", 6);
    }
    wait_child_ok(mw, "E2 wait mw");
    wait_child_ok(sw, "E2 wait sw");
    if ((mutex_destroy(m) != 0) || (sem_destroy(s) != 0)) {
        fail_step("E2 destroy clean", 7);
    }
}

static void test_e_error_handling(void)
{
    test_e_errors_basic();
    test_e_errors_contention();
    user_puts("syncdemo: E_error_handling ok\n");
}

static void test_f_owner_death(void)
{
    test_reset_or_fail("F reset");
    uint32_t m = SYNC_INVALID_HANDLE;
    if (mutex_create(&m) != 0) {
        fail_step("F create", 1);
    }

    const pid_t bad_owner = sys_fork();
    if (bad_owner < 0) {
        fail_step("F fork owner", (int)bad_owner);
    }
    if (bad_owner == 0) {
        if (mutex_lock(m) != 0) {
            sys_exit(1);
        }
        (void)sys_sleep(2U);
        sys_exit(0);
    }
    (void)sys_sleep(1U);

    const pid_t waiter = sys_fork();
    if (waiter < 0) {
        fail_step("F fork waiter", (int)waiter);
    }
    if (waiter == 0) {
        const int rc = mutex_lock(m);
        (void)sync_test_call(SYNC_TEST_OP_LOG_PUSH,
                             (rc < 0) ? (uint32_t)(-rc) : 0U, 0U);
        sys_exit((rc == -EOWNERDEAD) ? 0 : 1);
    }

    wait_child_ok(bad_owner, "F wait owner");
    wait_child_ok(waiter, "F wait waiter");

    uint32_t err_logged = 0U;
    if ((sync_test_call(SYNC_TEST_OP_LOG_READ,
                        (uint32_t)(uintptr_t)&err_logged, 1U) != 1) ||
        (err_logged != (uint32_t)EOWNERDEAD)) {
        fail_step("F log check", (int)err_logged);
    }
    if ((mutex_lock(m) != -EOWNERDEAD) || (mutex_trylock(m) != -EOWNERDEAD) ||
        (mutex_unlock(m) != -EOWNERDEAD) || (mutex_destroy(m) != 0)) {
        fail_step("F poisoned state", 2);
    }
    user_puts("syncdemo: F_owner_death ok\n");
}

static void test_g_preemption_tokens(void)
{
    test_reset_or_fail("G reset");
    uint32_t s = SYNC_INVALID_HANDLE;
    if (sem_create(&s, 0U) != 0) {
        fail_step("G create", 1);
    }

    pid_t cons[PREEMPT_CONSUMERS];
    for (uint32_t i = 0U; i < PREEMPT_CONSUMERS; i++) {
        cons[i] = sys_fork();
        if (cons[i] < 0) {
            fail_step("G fork cons", (int)cons[i]);
        }
        if (cons[i] == 0) {
            uint32_t got = 0U;
            for (uint32_t j = 0U; j < PREEMPT_CONS_ITERS; j++) {
                if (sem_wait(s) != 0) {
                    sys_exit(250);
                }
                got++;
                spin_until_ticks(1U);
            }
            sys_exit((int)got);
        }
    }

    const pid_t hog = sys_fork();
    if (hog < 0) {
        fail_step("G fork hog", (int)hog);
    }
    if (hog == 0) {
        spin_until_ticks(PREEMPT_HOG_TICKS);
        sys_exit(0);
    }

    pid_t prod[PREEMPT_PRODUCERS];
    for (uint32_t i = 0U; i < PREEMPT_PRODUCERS; i++) {
        prod[i] = sys_fork();
        if (prod[i] < 0) {
            fail_step("G fork prod", (int)prod[i]);
        }
        if (prod[i] == 0) {
            for (uint32_t j = 0U; j < PREEMPT_PROD_ITERS; j++) {
                spin_until_ticks(1U);
                if (sem_post(s) != 0) {
                    sys_exit(1);
                }
            }
            sys_exit(0);
        }
    }

    for (uint32_t i = 0U; i < PREEMPT_PRODUCERS; i++) {
        wait_child_ok(prod[i], "G wait prod");
    }
    wait_child_ok(hog, "G wait hog");

    uint32_t total_consumed = 0U;
    for (uint32_t i = 0U; i < PREEMPT_CONSUMERS; i++) {
        int st = -1;
        if ((waitpid(cons[i], &st, 0) != cons[i]) || (st != (int)PREEMPT_CONS_ITERS)) {
            fail_step("G wait cons", st);
        }
        total_consumed += (uint32_t)st;
    }
    if ((total_consumed != (PREEMPT_PRODUCERS * PREEMPT_PROD_ITERS)) ||
        (sem_trywait(s) != -EAGAIN) || (sem_destroy(s) != 0)) {
        fail_step("G token accounting", (int)total_consumed);
    }
    user_puts("syncdemo: G_preemption_tokens ok\n");
}

static void run_sem_antibarging(void)
{
    test_reset_or_fail("H1 reset");
    uint32_t s = SYNC_INVALID_HANDLE;
    uint32_t gate = SYNC_INVALID_HANDLE;
    if ((sem_create(&s, 0U) != 0) || (sem_create(&gate, 0U) != 0)) {
        fail_step("H1 create", 1);
    }

    /* Slot-order dispatch (ADR-023): barger is lower slot than waiter w1. */
    const pid_t barger = sys_fork();
    if (barger == 0) {
        if (sem_wait(gate) != 0) {
            sys_exit(1);
        }
        const int rc = sem_trywait(s);
        (void)sync_test_call(SYNC_TEST_OP_LOG_PUSH,
                             (rc == -EAGAIN) ? LOG_TAG_BARGER_SEM : 999U, 0U);
        sys_exit((rc == -EAGAIN) ? 0 : 2);
    }
    const pid_t waiter = sys_fork();
    if (waiter == 0) {
        const int rc = sem_wait(s);
        (void)sync_test_call(SYNC_TEST_OP_LOG_PUSH,
                             (rc == 0) ? LOG_TAG_WAITER_SEM : 998U, 0U);
        sys_exit((rc == 0) ? 0 : 2);
    }
    if ((barger < 0) || (waiter < 0)) {
        fail_step("H1 fork", 2);
    }

    (void)sys_sleep(1U);
    if ((sem_post(s) != 0) || (sem_post(gate) != 0)) {
        fail_step("H1 post", 3);
    }
    wait_child_ok(barger, "H1 wait barger");
    wait_child_ok(waiter, "H1 wait waiter");

    uint32_t log[2];
    if ((sync_test_call(SYNC_TEST_OP_LOG_READ, (uint32_t)(uintptr_t)log, 2U) != 2) ||
        (log[0] != LOG_TAG_BARGER_SEM) || (log[1] != LOG_TAG_WAITER_SEM) ||
        (sem_trywait(s) != -EAGAIN) || (sem_destroy(s) != 0) || (sem_destroy(gate) != 0)) {
        fail_step("H1 verify", 4);
    }
}

static void run_mutex_antibarging(void)
{
    test_reset_or_fail("H2 reset");
    uint32_t m = SYNC_INVALID_HANDLE;
    uint32_t gate = SYNC_INVALID_HANDLE;
    if ((mutex_create(&m) != 0) || (mutex_lock(m) != 0) || (sem_create(&gate, 0U) != 0)) {
        fail_step("H2 create", 1);
    }

    const pid_t barger = sys_fork();
    if (barger == 0) {
        if (sem_wait(gate) != 0) {
            sys_exit(1);
        }
        const int rc = mutex_trylock(m);
        (void)sync_test_call(SYNC_TEST_OP_LOG_PUSH,
                             (rc == -EBUSY) ? LOG_TAG_BARGER_MTX : 999U, 0U);
        sys_exit((rc == -EBUSY) ? 0 : 2);
    }
    const pid_t waiter = sys_fork();
    if (waiter == 0) {
        const int rc = mutex_lock(m);
        (void)sync_test_call(SYNC_TEST_OP_LOG_PUSH,
                             (rc == 0) ? LOG_TAG_WAITER_MTX : 998U, 0U);
        if (rc == 0) {
            (void)mutex_unlock(m);
        }
        sys_exit((rc == 0) ? 0 : 2);
    }
    if ((barger < 0) || (waiter < 0)) {
        fail_step("H2 fork", 2);
    }

    (void)sys_sleep(1U);
    if ((mutex_unlock(m) != 0) || (sem_post(gate) != 0)) {
        fail_step("H2 unlock", 3);
    }
    wait_child_ok(barger, "H2 wait barger");
    wait_child_ok(waiter, "H2 wait waiter");

    uint32_t log[2];
    if ((sync_test_call(SYNC_TEST_OP_LOG_READ, (uint32_t)(uintptr_t)log, 2U) != 2) ||
        (log[0] != LOG_TAG_BARGER_MTX) || (log[1] != LOG_TAG_WAITER_MTX) ||
        (mutex_destroy(m) != 0) || (sem_destroy(gate) != 0)) {
        fail_step("H2 verify", 4);
    }
}

static void test_h_antibarging(void)
{
    run_sem_antibarging();
    run_mutex_antibarging();
    user_puts("syncdemo: H_antibarging ok\n");
}

int main(void)
{
    test_a_lost_update();
    test_b_mutex_protected();
    test_c_sem_concurrency();
    test_d_fifo_handoff();
    test_e_error_handling();
    test_f_owner_death();
    test_g_preemption_tokens();
    test_h_antibarging();
    user_puts("syncdemo: ALL PASS\n");
    return 0;
}
