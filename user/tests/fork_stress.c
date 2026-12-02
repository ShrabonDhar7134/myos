/*
 * MyOS Fork Slot Exhaustion User Test (Experiment 8b.1)
 *
 * Forks until all 15 user slots (parent + 14 children) are occupied, verifies
 * the next sys_fork() fails cleanly with -ENOMEM, yields so all children run
 * and exit, and exits 0.
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/types.h>
#include <stdint.h>

#define EXPECTED_MAX_CHILDREN 14U
#define MAX_FORK_ATTEMPTS     16U

int main(void)
{
    const pid_t parent_pid = sys_getpid();
    uint32_t spawned = 0U;
    int last_err = 0;

    for (uint32_t i = 0U; i < MAX_FORK_ATTEMPTS; i++) {
        const pid_t rc = sys_fork();
        if (rc == 0) {
            if ((sys_getpid() <= parent_pid) || (sys_getppid() != parent_pid)) {
                sys_exit(2);
            }
            sys_exit(0);
        }
        if (rc < 0) {
            last_err = (int)rc;
            break;
        }
        spawned++;
    }

    if ((spawned != EXPECTED_MAX_CHILDREN) || (last_err != -ENOMEM)) {
        sys_exit(1);
    }

    if (sys_yield() != 0) {
        sys_exit(3);
    }

    user_puts("fork_stress: children=");
    user_put_u32(spawned);
    user_puts(" err=-ENOMEM ok\n");
    sys_exit(0);
}
