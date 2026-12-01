/*
 * MyOS Process State Machine Demo User Program (Experiment 7)
 *
 * Queries own state via sys_procinfo, sleeps past USER_MAX_TICKS (60 > 50)
 * to prove BLOCKED time is not charged to cpu_ticks, yields via sys_yield,
 * re-queries state, and exits cleanly.
 */

#include "myos.h"
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <myos/types.h>

#define STATEDEMO_SLEEP_TICKS 60U

int main(void)
{
    struct proc_info info;
    const pid_t self_pid = sys_getpid();

    if (sys_procinfo(self_pid, &info, sizeof(info)) != 0) {
        sys_exit(1);
    }

    user_puts("user: state=");
    user_puts(proc_state_name(info.state));
    user_puts("\n");

    if (sys_sleep(STATEDEMO_SLEEP_TICKS) != 0) {
        sys_exit(2);
    }

    if (sys_yield() != 0) {
        sys_exit(3);
    }

    if (sys_procinfo(self_pid, &info, sizeof(info)) != 0) {
        sys_exit(4);
    }

    user_puts("user: woke up, state=");
    user_puts(proc_state_name(info.state));
    user_puts("\n");

    sys_exit(0);
}
