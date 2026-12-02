/*
 * MyOS Wait/Waitpid Demonstration User Program (Experiment 8b.3)
 *
 * Exercises real ring-3 wait() / waitpid() syscalls deterministically:
 *   1. fork() + WNOHANG (returns 0 while child runs) + blocking waitpid() -> status 17
 *   2. Multiple children exiting out of order, bad status pointer (-EFAULT without
 *      losing zombie), wait(&st), specific waitpid(pid, NULL, 0), and -ECHILD
 *   3. 4-level orphaned blocked-parent tree: P(1) -> C(2)[waitpid(G)] -> G(3)
 *      where P exits before G exits, verifying C stays blocked on G and wakes/reaps G
 *   4. 25 repeated fork() + waitpid() cycles proving full slot reuse without leaks
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/types.h>
#include <myos/usermode.h>
#include <stdint.h>

#define WAIT_STRESS_CYCLES 25U
#define EXIT_CODE_STEP1    17
#define EXIT_CODE_CA       11
#define EXIT_CODE_CB       22
#define EXIT_CODE_GC       23

static int test_basic_and_blocking_wait(void)
{
    const pid_t child = sys_fork();
    if (child < 0) {
        return 1;
    }
    if (child == 0) {
        (void)sys_yield();
        (void)sys_yield();
        sys_exit(EXIT_CODE_STEP1);
    }

    int st = -1;
    if (waitpid(child, &st, WNOHANG) != 0) {
        return 2;
    }
    if (waitpid(child, &st, 0) != child) {
        return 3;
    }
    if (!user_status_is_normal(st) || (user_status_exit_code(st) != EXIT_CODE_STEP1)) {
        return 4;
    }
    if (waitpid(child, &st, 0) != -ECHILD) {
        return 5;
    }

    user_puts("waitdemo: step1 pid=");
    user_put_u32((uint32_t)child);
    user_puts(" exit=17 ok\n");
    return 0;
}

static int test_multi_child_and_efault(void)
{
    const pid_t ca = sys_fork();
    if (ca < 0) {
        return 10;
    }
    if (ca == 0) {
        (void)sys_sleep(4U);
        sys_exit(EXIT_CODE_CA);
    }

    const pid_t cb = sys_fork();
    if (cb < 0) {
        return 11;
    }
    if (cb == 0) {
        (void)sys_yield();
        sys_exit(EXIT_CODE_CB);
    }

    /* Let cb exit while ca is sleeping; ca must still report 0 on WNOHANG */
    (void)sys_sleep(1U);
    int st = 0;
    if (waitpid(ca, &st, WNOHANG) != 0) {
        return 12;
    }

    /* Bad status pointer must return -EFAULT without losing cb's zombie status */
    if (wait((int *)(uintptr_t)USER_SIZE) != -EFAULT) {
        return 13;
    }

    const pid_t first_reaped = wait(&st);
    if ((first_reaped != cb) || !user_status_is_normal(st) ||
        (user_status_exit_code(st) != EXIT_CODE_CB)) {
        return 14;
    }

    /* Blocking wait on remaining ca with NULL status */
    if (waitpid(ca, NULL, 0) != ca) {
        return 15;
    }
    if (wait(&st) != -ECHILD) {
        return 16;
    }

    user_puts("waitdemo: multi_order_efault ok\n");
    return 0;
}

static int run_orphan_tree_child(void)
{
    const pid_t gc = sys_fork();
    if (gc < 0) {
        sys_exit(30);
    }
    if (gc == 0) {
        (void)sys_sleep(5U);
        user_puts("waitdemo grandchild: exiting status=23\n");
        sys_exit(EXIT_CODE_GC);
    }

    user_puts("waitdemo child: waiting on grandchild\n");
    int gst = 0;
    const pid_t got = waitpid(gc, &gst, 0);
    if ((got != gc) || !user_status_is_normal(gst) ||
        (user_status_exit_code(gst) != EXIT_CODE_GC)) {
        sys_exit(31);
    }
    if (sys_getppid() != 0) {
        sys_exit(32);
    }

    user_puts("waitdemo child: reaped grandchild ppid=0 ok\n");
    sys_exit(0);
}

static int test_slot_reuse_cycles(void)
{
    for (uint32_t i = 0U; i < WAIT_STRESS_CYCLES; i++) {
        const pid_t pid = sys_fork();
        if (pid < 0) {
            return 40;
        }
        if (pid == 0) {
            sys_exit((int)(i & 0x7FU));
        }

        int st = -1;
        if (waitpid(pid, &st, 0) != pid) {
            return 41;
        }
        if (!user_status_is_normal(st) ||
            (user_status_exit_code(st) != (int)(i & 0x7FU))) {
            return 42;
        }
    }

    user_puts("waitdemo: reuse_cycles=25 ok\n");
    return 0;
}

int main(void)
{
    int rc = test_basic_and_blocking_wait();
    if (rc != 0) {
        user_puts("waitdemo: fail code=");
        user_put_u32((uint32_t)rc);
        user_puts("\n");
        sys_exit(rc);
    }

    rc = test_multi_child_and_efault();
    if (rc != 0) {
        user_puts("waitdemo: fail code=");
        user_put_u32((uint32_t)rc);
        user_puts("\n");
        sys_exit(rc);
    }

    rc = test_slot_reuse_cycles();
    if (rc != 0) {
        user_puts("waitdemo: fail code=");
        user_put_u32((uint32_t)rc);
        user_puts("\n");
        sys_exit(rc);
    }

    /* Spawn P -> C -> G where waitdemo (P) exits while C is blocked waiting on G */
    const pid_t child = sys_fork();
    if (child < 0) {
        sys_exit(29);
    }
    if (child == 0) {
        run_orphan_tree_child();
    }

    (void)sys_sleep(2U);
    user_puts("waitdemo parent: exiting before C and G\n");
    sys_exit(0);
}
