/*
 * MyOS Cooperative Scheduler Test Program: Yielder (Experiment 8a)
 *
 * Prints "yielder pid=<n> step <k>\n" for k=1..3, calling sys_yield() after
 * each step, then exits 0.
 */

#include "myos.h"
#include <myos/types.h>
#include <stdint.h>

#define YIELDER_STEPS 3U

int main(void)
{
    const pid_t pid = sys_getpid();

    for (uint32_t step = 1U; step <= YIELDER_STEPS; step++) {
        user_puts("yielder pid=");
        user_put_u32((uint32_t)pid);
        user_puts(" step ");
        user_put_u32(step);
        user_puts("\n");
        if (sys_yield() != 0) {
            sys_exit(1);
        }
    }

    sys_exit(0);
}
