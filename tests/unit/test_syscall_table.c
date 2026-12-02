/*
 * Host unit tests for kernel/syscall/syscall.c with ASan/UBSan.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/procinfo.h>
#include <myos/procstate.h>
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
#include "stubs/kernel_stubs.h"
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

    assert(syscall_lookup_test(SYS_MAX - 1U, &name, &nargs) == 0);
    assert(strcmp(name, "waitpid") == 0);
    assert(nargs == 3U);

    assert(syscall_lookup_test(SYS_MAX, &name, &nargs) == -ENOSYS);
    assert(syscall_lookup_test(UINT32_MAX, &name, &nargs) == -ENOSYS);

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

    /* sys_write argument checks without dereferencing unmapped window */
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

    (void)proc_apply_event(uproc, PROC_EV_EXIT);
    proc_free(uproc);

    printf("test_syscall_table: ALL PASS\n");
    return 0;
}
