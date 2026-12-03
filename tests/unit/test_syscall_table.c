/*
 * Host unit tests for kernel/syscall/syscall.c with ASan/UBSan.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <myos/resource.h>
#include <myos/sync.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "ipc/ipc.h"
#include "resource/banker.h"
#include "stubs/kernel_stubs.h"
#include "sync/sync.h"
#include "syscall.h"
#include "uaccess.h"
#include "user.h"

int main(void)
{
    const char *name = NULL;
    uint8_t nargs = 0xFFU;

    test_stubs_reset();
    g_test_ticks = 42U;
    proc_init();
    sync_init();
    banker_init();

    /* Lookup table boundary checks */
    assert(syscall_lookup_test(0U, &name, &nargs) == -ENOSYS);
    assert(syscall_lookup_test(SYS_WRITE, &name, &nargs) == 0);
    assert(strcmp(name, "write") == 0);
    assert(nargs == 3U);

    assert(syscall_lookup_test(SYS_GETPID, &name, &nargs) == 0);
    assert(strcmp(name, "getpid") == 0);
    assert(nargs == 0U);

    assert(syscall_lookup_test(SYS_TICKS, &name, &nargs) == 0);
    assert(strcmp(name, "ticks") == 0);
    assert(nargs == 0U);

    assert(syscall_lookup_test(SYS_EXIT, &name, &nargs) == 0);
    assert(strcmp(name, "exit") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_GETPPID, &name, &nargs) == 0);
    assert(strcmp(name, "getppid") == 0);
    assert(nargs == 0U);

    assert(syscall_lookup_test(SYS_PROCINFO, &name, &nargs) == 0);
    assert(strcmp(name, "procinfo") == 0);
    assert(nargs == 3U);

    assert(syscall_lookup_test(SYS_SLEEP, &name, &nargs) == 0);
    assert(strcmp(name, "sleep") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_YIELD, &name, &nargs) == 0);
    assert(strcmp(name, "yield") == 0);
    assert(nargs == 0U);

    assert(syscall_lookup_test(SYS_FORK, &name, &nargs) == 0);
    assert(strcmp(name, "fork") == 0);
    assert(nargs == 0U);

    assert(syscall_lookup_test(SYS_EXEC, &name, &nargs) == 0);
    assert(strcmp(name, "exec") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_WAITPID, &name, &nargs) == 0);
    assert(strcmp(name, "waitpid") == 0);
    assert(nargs == 3U);

    assert(syscall_lookup_test(SYS_IPC_SEND, &name, &nargs) == 0);
    assert(strcmp(name, "ipc_send") == 0);
    assert(nargs == 4U);

    assert(syscall_lookup_test(SYS_IPC_RECV, &name, &nargs) == 0);
    assert(strcmp(name, "ipc_recv") == 0);
    assert(nargs == 4U);

    assert(syscall_lookup_test(SYS_MUTEX_CREATE, &name, &nargs) == 0);
    assert(strcmp(name, "mutex_create") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_MUTEX_DESTROY, &name, &nargs) == 0);
    assert(strcmp(name, "mutex_destroy") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_MUTEX_LOCK, &name, &nargs) == 0);
    assert(strcmp(name, "mutex_lock") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_MUTEX_TRYLOCK, &name, &nargs) == 0);
    assert(strcmp(name, "mutex_trylock") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_MUTEX_UNLOCK, &name, &nargs) == 0);
    assert(strcmp(name, "mutex_unlock") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_SEM_CREATE, &name, &nargs) == 0);
    assert(strcmp(name, "sem_create") == 0);
    assert(nargs == 2U);

    assert(syscall_lookup_test(SYS_SEM_DESTROY, &name, &nargs) == 0);
    assert(strcmp(name, "sem_destroy") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_SEM_WAIT, &name, &nargs) == 0);
    assert(strcmp(name, "sem_wait") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_SEM_TRYWAIT, &name, &nargs) == 0);
    assert(strcmp(name, "sem_trywait") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_SEM_POST, &name, &nargs) == 0);
    assert(strcmp(name, "sem_post") == 0);
    assert(nargs == 1U);

    assert(syscall_lookup_test(SYS_RES_REGISTER, &name, &nargs) == 0);
    assert(strcmp(name, "res_register") == 0);
    assert(nargs == 2U);

    assert(syscall_lookup_test(SYS_RES_REQUEST, &name, &nargs) == 0);
    assert(strcmp(name, "res_request") == 0);
    assert(nargs == 3U);

    assert(syscall_lookup_test(SYS_RES_RELEASE, &name, &nargs) == 0);
    assert(strcmp(name, "res_release") == 0);
    assert(nargs == 2U);

    assert(syscall_lookup_test(SYS_RES_QUERY, &name, &nargs) == 0);
    assert(strcmp(name, "res_query") == 0);
    assert(nargs == 2U);

    /* Production build (no TEST_BUILD): SYS_SYNC_TEST_OP and SYS_RES_TEST_OP are disabled -> -ENOSYS */
    assert(SYS_MAX == 30U);
    assert(SYS_RES_TEST_OP == SYS_MAX - 1U);
    assert(syscall_lookup_test(SYS_SYNC_TEST_OP, &name, &nargs) == -ENOSYS);
    assert(syscall_lookup_test(SYS_RES_TEST_OP, &name, &nargs) == -ENOSYS);

    assert(syscall_lookup_test(SYS_MAX, &name, &nargs) == -ENOSYS);
    assert(syscall_lookup_test(UINT32_MAX, &name, &nargs) == -ENOSYS);

    /* NULL trapframe rejection */
    syscall_dispatch(NULL);

    /* Dispatch checks via synthetic trapframe */
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.cs = 0x08U;
    tf.eax = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    tf.eax = SYS_MAX;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    tf.eax = UINT32_MAX;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    tf.eax = SYS_GETPID;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_GETPPID;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    /* Allocate a child PCB and make it current to verify getpid/getppid */
    struct pcb *const child = proc_alloc("child", 0U);
    assert(child != NULL);
    (void)proc_apply_event(child, PROC_EV_ADMIT);
    (void)proc_apply_event(child, PROC_EV_DISPATCH);

    tf.eax = SYS_GETPID;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 1);

    tf.eax = SYS_GETPPID;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    /* Restore kernel as current before cleanup */
    struct pcb *const kernel = proc_find(0U);
    assert(kernel != NULL);
    (void)proc_apply_event(child, PROC_EV_EXIT);
    proc_set_current(kernel);
    proc_free(child);

    tf.eax = SYS_TICKS;
    syscall_dispatch(&tf);
    assert(tf.eax == 42U);

    /* sys_exit, sys_sleep, sys_yield rejected with -EPERM from ring 0 */
    tf.eax = SYS_EXIT;
    tf.ebx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    tf.eax = SYS_SLEEP;
    tf.ebx = 1U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    tf.eax = SYS_YIELD;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    tf.eax = SYS_FORK;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    tf.eax = SYS_EXEC;
    tf.ebx = UACCESS_LOW;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    tf.eax = SYS_WAITPID;
    tf.ebx = (uint32_t)-1;
    tf.ecx = 0U;
    tf.edx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    tf.eax = SYS_IPC_SEND;
    tf.ebx = 0U;
    tf.ecx = 0U;
    tf.edx = 0U;
    tf.esi = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    tf.eax = SYS_IPC_RECV;
    tf.ebx = 0U;
    tf.ecx = UACCESS_LOW;
    tf.edx = 32U;
    tf.esi = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EPERM);

    /* Sync syscalls rejected with -EPERM from Ring 0 and from PID 0 even with USER_CS */
    static const uint32_t sync_nums[10] = {
        SYS_MUTEX_CREATE, SYS_MUTEX_DESTROY, SYS_MUTEX_LOCK, SYS_MUTEX_TRYLOCK, SYS_MUTEX_UNLOCK,
        SYS_SEM_CREATE, SYS_SEM_DESTROY, SYS_SEM_WAIT, SYS_SEM_TRYWAIT, SYS_SEM_POST
    };
    for (uint32_t i = 0U; i < 10U; i++) {
        tf.cs = 0x08U;
        tf.eax = sync_nums[i];
        tf.ebx = USER_CODE_OFFSET;
        tf.ecx = 0U;
        syscall_dispatch(&tf);
        assert((int32_t)tf.eax == -EPERM);

        tf.cs = USER_CS;
        tf.eax = sync_nums[i];
        tf.ebx = USER_CODE_OFFSET;
        tf.ecx = 0U;
        syscall_dispatch(&tf);
        assert((int32_t)tf.eax == -EPERM);
    }

    /* Production SYS_SYNC_TEST_OP always returns -ENOSYS regardless of ring */
    tf.cs = 0x08U;
    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_RESET;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    tf.cs = USER_CS;
    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_RESET;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    /* Resource syscalls rejected with -EPERM from Ring 0 and PID 0; SYS_RES_TEST_OP -> -ENOSYS */
    static const uint32_t res_nums[4] = {
        SYS_RES_REGISTER, SYS_RES_REQUEST, SYS_RES_RELEASE, SYS_RES_QUERY
    };
    for (uint32_t i = 0U; i < 4U; i++) {
        tf.cs = 0x08U;
        tf.eax = res_nums[i];
        tf.ebx = USER_CODE_OFFSET;
        tf.ecx = BANKER_NUM_RESOURCES;
        tf.edx = 0U;
        syscall_dispatch(&tf);
        assert((int32_t)tf.eax == -EPERM);

        tf.cs = USER_CS;
        tf.eax = res_nums[i];
        tf.ebx = USER_CODE_OFFSET;
        tf.ecx = BANKER_NUM_RESOURCES;
        tf.edx = 0U;
        syscall_dispatch(&tf);
        assert((int32_t)tf.eax == -EPERM);
    }

    tf.cs = 0x08U;
    tf.eax = SYS_RES_TEST_OP;
    tf.ebx = RES_TEST_OP_SNAPSHOT;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    tf.cs = USER_CS;
    tf.eax = SYS_RES_TEST_OP;
    tf.ebx = RES_TEST_OP_SNAPSHOT;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    /* sys_write argument checks without dereferencing unmapped window */
    tf.cs = 0x08U;
    tf.eax = SYS_WRITE;
    tf.ebx = 7U;
    tf.ecx = UACCESS_LOW;
    tf.edx = 4U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EBADF);

    tf.eax = SYS_WRITE;
    tf.ebx = 1U;
    tf.ecx = 0U;
    tf.edx = 4U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_WRITE;
    tf.ebx = 1U;
    tf.ecx = UACCESS_LOW;
    tf.edx = MAX_WRITE_LEN + 1U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EINVAL);

    tf.eax = SYS_WRITE;
    tf.ebx = 1U;
    tf.ecx = UACCESS_LOW;
    tf.edx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    /* sys_procinfo validation checks before touching destination */
    tf.eax = SYS_PROCINFO;
    tf.ebx = 0U;
    tf.ecx = UACCESS_LOW;
    tf.edx = sizeof(struct proc_info) - 1U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EINVAL);

    tf.eax = SYS_PROCINFO;
    tf.ebx = 0U;
    tf.ecx = 0U;
    tf.edx = sizeof(struct proc_info);
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_PROCINFO;
    tf.ebx = 9999U;
    tf.ecx = UACCESS_LOW;
    tf.edx = sizeof(struct proc_info);
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ESRCH);

    /* Ring-3 caller rejects offset 0 and offset >= USER_SIZE */
    tf.cs = USER_CS;
    tf.eax = SYS_WRITE;
    tf.ebx = 1U;
    tf.ecx = 0x00000FFFU;
    tf.edx = 4U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_WRITE;
    tf.ebx = 1U;
    tf.ecx = USER_SIZE;
    tf.edx = 4U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_PROCINFO;
    tf.ebx = 0U;
    tf.ecx = USER_SIZE - 8U;
    tf.edx = sizeof(struct proc_info);
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    /* Ring-3 sys_sleep validation and sys_yield */
    struct pcb *const uproc = proc_alloc("uproc", 0U);
    assert(uproc != NULL);
    (void)proc_apply_event(uproc, PROC_EV_ADMIT);
    (void)proc_apply_event(uproc, PROC_EV_DISPATCH);

    tf.cs = USER_CS;
    tf.eax = SYS_SLEEP;
    tf.ebx = 0xFFFFFFFFU;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EINVAL);

    tf.eax = SYS_SLEEP;
    tf.ebx = MAX_SLEEP_TICKS + 1U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EINVAL);

    tf.eax = SYS_SLEEP;
    tf.ebx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_YIELD;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    /* Production sync syscalls under real Ring-3 process (pointer checks + error propagation) */
    tf.eax = SYS_SYNC_TEST_OP;
    tf.ebx = SYNC_TEST_OP_RESET;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -ENOSYS);

    tf.eax = SYS_MUTEX_CREATE;
    tf.ebx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_MUTEX_CREATE;
    tf.ebx = USER_SIZE - 2U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_SEM_CREATE;
    tf.ebx = USER_SIZE - 2U;
    tf.ecx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    mutex_t mh = SYNC_INVALID_HANDLE;
    sem_t sh = SYNC_INVALID_HANDLE;
    assert(sync_mutex_create(&mh) == 0);
    assert(sync_sem_create(0U, &sh) == 0);

    tf.eax = SYS_MUTEX_LOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_MUTEX_LOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EDEADLK);

    tf.eax = SYS_MUTEX_DESTROY;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EBUSY);

    tf.eax = SYS_MUTEX_UNLOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_MUTEX_DESTROY;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_MUTEX_LOCK;
    tf.ebx = mh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EINVAL);

    tf.eax = SYS_SEM_TRYWAIT;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EAGAIN);

    tf.eax = SYS_SEM_POST;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_SEM_WAIT;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    tf.eax = SYS_SEM_DESTROY;
    tf.ebx = sh;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == 0);

    (void)proc_apply_event(uproc, PROC_EV_EXIT);
    proc_free(uproc);

    printf("test_syscall_table: ALL PASS\n");
    return 0;
}
