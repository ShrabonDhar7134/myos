/*
 * MyOS Ring-3 Synchronization Process-Death Cleanup Suite (Exercise 11b)
 *
 * Driven across 3 phases by main.c (TEST_SYNC_CLEANUP):
 *   Phase 1: Kill process blocked on mutex -> remove queue entry -> slot reuse
 *   Phase 2: Kill process blocked on semaphore -> slot reuse -> surviving waiter consumes token
 *   Phase 3: Kill pending-READY semaphore waiter -> token redistributed once to survivor
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/sync.h>
#include <myos/syscall.h>
#include <stddef.h>
#include <stdint.h>

#define PHASE_MUTEX_CLEANUP 1U
#define PHASE_SEM_CLEANUP   2U
#define PHASE_SEM_READY     3U
#define TOKEN_MARKER_MAGIC  77U

static __attribute__((noreturn)) void fail_step(const char *label, int rc)
{
    user_puts("synccleanup FAIL: ");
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

static int test_read_counter(uint32_t *out)
{
    return (int)syscall3(SYS_SYNC_TEST_OP, SYNC_TEST_OP_READ, (uint32_t)(uintptr_t)out, 0U);
}

static int test_write_counter(uint32_t val)
{
    return (int)syscall3(SYS_SYNC_TEST_OP, SYNC_TEST_OP_WRITE, val, 0U);
}

static void run_phase_mutex_cleanup(void)
{
    uint32_t m = SYNC_INVALID_HANDLE;
    if ((mutex_create(&m) != 0) || (mutex_lock(m) != 0)) {
        fail_step("P1 mutex setup", 1);
    }

    const pid_t victim = sys_fork();
    if (victim < 0) {
        fail_step("P1 fork victim", (int)victim);
    }
    if (victim == 0) {
        user_puts("synccleanup: mutex_victim blocking\n");
        const int rc = mutex_lock(m);
        user_puts("synccleanup: ERROR mutex_victim woke unexpectedly\n");
        sys_exit(rc == 0 ? 1 : 2);
    }

    /* Sleep while victim blocks on mutex so kernel cleanup hook terminates victim. */
    (void)sys_sleep(2U);

    int st = 0;
    if ((waitpid(victim, &st, 0) != victim) || (st != USER_STATUS_WATCHDOG)) {
        fail_step("P1 wait victim", st);
    }

    /* Spawn replacement in the same PCB slot and block it on sleep while mutex unlocks. */
    const pid_t replacement = sys_fork();
    if (replacement < 0) {
        fail_step("P1 fork replacement", (int)replacement);
    }
    if (replacement == 0) {
        (void)sys_sleep(2U);
        sys_exit(0);
    }

    if (mutex_unlock(m) != 0) {
        fail_step("P1 mutex unlock", 3);
    }
    if ((mutex_lock(m) != 0) || (mutex_unlock(m) != 0) || (mutex_destroy(m) != 0)) {
        fail_step("P1 mutex post-cleanup reuse", 4);
    }

    int rep_st = -1;
    if ((waitpid(replacement, &rep_st, 0) != replacement) || (rep_st != 0)) {
        fail_step("P1 wait replacement", rep_st);
    }
    user_puts("synccleanup: P1_mutex_cleanup ok\n");
}

static void run_phase_sem_cleanup(void)
{
    uint32_t s = SYNC_INVALID_HANDLE;
    if (sem_create(&s, 0U) != 0) {
        fail_step("P2 sem create", 1);
    }

    const pid_t victim = sys_fork();
    if (victim < 0) {
        fail_step("P2 fork victim", (int)victim);
    }
    if (victim == 0) {
        user_puts("synccleanup: sem_victim blocking\n");
        const int rc = sem_wait(s);
        user_puts("synccleanup: ERROR sem_victim woke unexpectedly\n");
        sys_exit(rc == 0 ? 1 : 2);
    }

    (void)sys_sleep(2U);

    int st = 0;
    if ((waitpid(victim, &st, 0) != victim) || (st != USER_STATUS_WATCHDOG)) {
        fail_step("P2 wait victim", st);
    }

    const pid_t replacement = sys_fork();
    if (replacement < 0) {
        fail_step("P2 fork replacement", (int)replacement);
    }
    if (replacement == 0) {
        (void)sys_sleep(2U);
        sys_exit(0);
    }

    if (sem_post(s) != 0) {
        fail_step("P2 sem post", 3);
    }

    const pid_t legit = sys_fork();
    if (legit < 0) {
        fail_step("P2 fork legit", (int)legit);
    }
    if (legit == 0) {
        if (sem_wait(s) != 0) {
            sys_exit(1);
        }
        (void)test_write_counter(TOKEN_MARKER_MAGIC);
        sys_exit(0);
    }

    int rep_st = -1;
    int legit_st = -1;
    if ((waitpid(replacement, &rep_st, 0) != replacement) || (rep_st != 0) ||
        (waitpid(legit, &legit_st, 0) != legit) || (legit_st != 0)) {
        fail_step("P2 wait children", 4);
    }

    uint32_t marker = 0U;
    if ((test_read_counter(&marker) != 0) || (marker != TOKEN_MARKER_MAGIC) ||
        (sem_trywait(s) != -EAGAIN) || (sem_destroy(s) != 0)) {
        fail_step("P2 verify single token", (int)marker);
    }
    user_puts("synccleanup: P2_sem_cleanup ok\n");
}

static void run_phase_sem_ready_redistribution(void)
{
    uint32_t s = SYNC_INVALID_HANDLE;
    if (sem_create(&s, 0U) != 0) {
        fail_step("P3 sem create", 1);
    }

    const pid_t w1 = sys_fork();
    if (w1 < 0) {
        fail_step("P3 fork w1", (int)w1);
    }
    if (w1 == 0) {
        const int rc = sem_wait(s);
        user_puts("synccleanup: ERROR ready w1 woke unexpectedly\n");
        sys_exit(rc == 0 ? 1 : 2);
    }
    (void)sys_sleep(1U);

    const pid_t w2 = sys_fork();
    if (w2 < 0) {
        fail_step("P3 fork w2", (int)w2);
    }
    if (w2 == 0) {
        if (sem_wait(s) != 0) {
            sys_exit(1);
        }
        (void)test_write_counter(TOKEN_MARKER_MAGIC);
        sys_exit(0);
    }
    (void)sys_sleep(1U);

    /* Post wakes w1 into s->pending; kernel hook kills w1 while READY -> redistributes to w2. */
    if (sem_post(s) != 0) {
        fail_step("P3 sem post", 3);
    }
    (void)sys_sleep(2U);

    int st1 = 0;
    int st2 = -1;
    if ((waitpid(w1, &st1, 0) != w1) || (st1 != USER_STATUS_WATCHDOG) ||
        (waitpid(w2, &st2, 0) != w2) || (st2 != 0)) {
        fail_step("P3 wait children", st1);
    }

    uint32_t marker = 0U;
    if ((test_read_counter(&marker) != 0) || (marker != TOKEN_MARKER_MAGIC) ||
        (sem_trywait(s) != -EAGAIN) || (sem_destroy(s) != 0)) {
        fail_step("P3 verify exact redistribution", (int)marker);
    }
    user_puts("synccleanup: P3_ready_redistribution ok\n");
}

int main(void)
{
    uint32_t phase = 0U;
    if (test_read_counter(&phase) != 0) {
        fail_step("read phase", 1);
    }

    if (phase == PHASE_MUTEX_CLEANUP) {
        run_phase_mutex_cleanup();
    } else if (phase == PHASE_SEM_CLEANUP) {
        run_phase_sem_cleanup();
    } else if (phase == PHASE_SEM_READY) {
        run_phase_sem_ready_redistribution();
    } else {
        fail_step("unknown phase", (int)phase);
    }

    return 0;
}
