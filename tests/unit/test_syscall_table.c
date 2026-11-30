/*
 * Host unit tests for kernel/syscall/syscall.c with ASan/UBSan.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/syscall.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/hal.h"
#include "arch/x86/trapframe.h"
#include "pit.h"
#include "syscall.h"
#include "uaccess.h"

/* Minimal host stubs for hardware drivers referenced by syscall.c */
volatile uint32_t g_ticks = 42U;

void hal_vga_putc(char c)
{
    (void)c;
}

void hal_serial_putc(char c)
{
    (void)c;
}

uint32_t pit_ticks(void)
{
    return g_ticks;
}

int main(void)
{
    const char *name = NULL;
    uint8_t nargs = 0xFFU;

    /* Lookup table boundary checks */
    assert(syscall_lookup_test(0U, &name, &nargs) == -ENOSYS);
    assert(syscall_lookup_test(SYS_WRITE, &name, &nargs) == 0);
    assert(strcmp(name, "write") == 0);
    assert(nargs == 3U);

    assert(syscall_lookup_test(SYS_GETPID, &name, &nargs) == 0);
    assert(strcmp(name, "getpid") == 0);
    assert(nargs == 0U);

    assert(syscall_lookup_test(SYS_MAX - 1U, &name, &nargs) == 0);
    assert(strcmp(name, "ticks") == 0);
    assert(nargs == 0U);

    assert(syscall_lookup_test(SYS_MAX, &name, &nargs) == -ENOSYS);
    assert(syscall_lookup_test(UINT32_MAX, &name, &nargs) == -ENOSYS);

    /* Dispatch checks via synthetic trapframe */
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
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

    tf.eax = SYS_TICKS;
    syscall_dispatch(&tf);
    assert(tf.eax == 42U);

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

    printf("test_syscall_table: ALL PASS\n");
    return 0;
}
