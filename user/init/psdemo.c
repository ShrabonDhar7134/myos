/*
 * MyOS Process Info Demo User Program (Experiment 6)
 *
 * Queries its own PID and PID 0 via sys_procinfo and prints formatted lines
 * using fields from the returned struct proc_info.
 */

#include "myos.h"
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <myos/types.h>

static void print_proc_line(const struct proc_info *info)
{
    user_puts("user: pid=");
    user_put_u32(info->pid);
    user_puts(" ppid=");
    user_put_u32(info->ppid);
    user_puts(" state=");
    user_puts(proc_state_name(info->state));
    user_puts(" name=");
    user_puts(info->name);
    user_puts("\n");
}

int main(void)
{
    struct proc_info self_info;
    struct proc_info kern_info;
    const pid_t self_pid = sys_getpid();

    if (sys_procinfo(self_pid, &self_info, sizeof(self_info)) != 0) {
        sys_exit(1);
    }
    if (sys_getppid() != (pid_t)self_info.ppid) {
        sys_exit(2);
    }
    if (sys_procinfo(0, &kern_info, sizeof(kern_info)) != 0) {
        sys_exit(3);
    }

    print_proc_line(&self_info);
    print_proc_line(&kern_info);
    sys_exit(0);
}
