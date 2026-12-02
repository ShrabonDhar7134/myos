/*
 * MyOS Fork Demonstration User Program (Experiment 8b.1)
 *
 * Forks one child, verifies that both parent and child resume immediately after
 * int $0x80 with distinct return values and isolated user memory slots, and
 * exits cleanly from both processes.
 */

#include "myos.h"
#include <myos/types.h>
#include <stdint.h>

#define FORK_STACK_INIT   0x12345678U
#define FORK_DATA_INIT    0xCAFE0001U
#define FORK_STACK_PARENT 0x22222222U
#define FORK_DATA_PARENT  0x33333333U
#define FORK_STACK_CHILD  0xAAAAAAAAU
#define FORK_DATA_CHILD   0xBBBBBBBBU

static volatile uint32_t s_data_probe = FORK_DATA_INIT;

int main(void)
{
    volatile uint32_t stack_probe = FORK_STACK_INIT;
    const pid_t child = sys_fork();

    if (child < 0) {
        user_puts("forkdemo: fork failed\n");
        sys_exit(1);
    }

    if (child == 0) {
        if ((stack_probe != FORK_STACK_INIT) || (s_data_probe != FORK_DATA_INIT)) {
            sys_exit(2);
        }
        stack_probe = FORK_STACK_CHILD;
        s_data_probe = FORK_DATA_CHILD;
        if ((stack_probe != FORK_STACK_CHILD) || (s_data_probe != FORK_DATA_CHILD)) {
            sys_exit(3);
        }

        const pid_t self = sys_getpid();
        const pid_t ppid = sys_getppid();
        user_puts("forkdemo child: pid=");
        user_put_u32((uint32_t)self);
        user_puts(" ppid=");
        user_put_u32((uint32_t)ppid);
        user_puts(" mem=ok\n");
        sys_exit(0);
    }

    stack_probe = FORK_STACK_PARENT;
    s_data_probe = FORK_DATA_PARENT;
    if (sys_yield() != 0) {
        sys_exit(4);
    }
    if ((stack_probe != FORK_STACK_PARENT) || (s_data_probe != FORK_DATA_PARENT)) {
        sys_exit(5);
    }

    const pid_t self = sys_getpid();
    user_puts("forkdemo parent: pid=");
    user_put_u32((uint32_t)self);
    user_puts(" child=");
    user_put_u32((uint32_t)child);
    user_puts(" mem=ok\n");
    sys_exit(0);
}
