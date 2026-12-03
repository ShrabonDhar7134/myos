/*
 * MyOS IPC Blocked Victim User Program (Milestone 10b Scenario I)
 *
 * Calls blocking sys_ipc_recv() on an empty queue and remains blocked until
 * terminated by the kernel cleanup harness, which verifies ipc_on_proc_exit()
 * removes the stale waiter cleanly.
 */

#include "myos.h"
#include <myos/ipc.h>

int main(void)
{
    struct ipc_msg msg;
    user_puts("ipc_victim: blocking\n");
    const int rc = sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE);
    user_puts("ipc_victim: ERROR unexpectedly woke\n");
    return (rc == 0) ? 1 : 2;
}
