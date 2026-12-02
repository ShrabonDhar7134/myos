/*
 * MyOS Preemption + Fork/Exec/Waitpid Mixed User Test (Experiment 9)
 *
 * Exercises fork(), CPU-bound child preemption, waitpid(), and exec("exec_target")
 * while timer-driven preemption is active.
 */

#include "myos.h"
#include <myos/types.h>
#include <stdint.h>

#define CHILD_SPIN_TICKS   5U
#define PARENT_SPIN_TICKS  4U
#define CHILD_EXIT_STATUS  19

static void spin_ticks(uint32_t wait_ticks)
{
    const uint32_t start = sys_ticks();
    while ((sys_ticks() - start) < wait_ticks) {
        __asm__ volatile("nop");
    }
}

int main(void)
{
    const pid_t c1 = sys_fork();
    if (c1 < 0) {
        user_puts("preempt_mix: fork1 failed\n");
        sys_exit(1);
    }
    if (c1 == 0) {
        spin_ticks(CHILD_SPIN_TICKS);
        user_puts("preempt_mix: child1 ok\n");
        sys_exit(CHILD_EXIT_STATUS);
    }

    spin_ticks(PARENT_SPIN_TICKS);
    int st1 = -1;
    if ((waitpid(c1, &st1, 0) != c1) || (st1 != CHILD_EXIT_STATUS)) {
        user_puts("preempt_mix: wait1 failed\n");
        sys_exit(2);
    }

    const pid_t c2 = sys_fork();
    if (c2 < 0) {
        user_puts("preempt_mix: fork2 failed\n");
        sys_exit(3);
    }
    if (c2 == 0) {
        (void)exec("exec_target");
        user_puts("preempt_mix: exec failed\n");
        sys_exit(4);
    }

    int st2 = -1;
    if ((waitpid(c2, &st2, 0) != c2) || (st2 != 0)) {
        user_puts("preempt_mix: wait2 failed\n");
        sys_exit(5);
    }

    user_puts("preempt_mix: fork_wait_exec ok\n");
    sys_exit(0);
}
