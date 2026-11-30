/*
 * MyOS System Call Dispatcher & Core Syscalls (Experiment 5a)
 *
 * Implements int 0x80 dispatch for:
 *   1: sys_write(fd, buf, len)
 *   2: sys_getpid()
 *   3: sys_ticks()
 */

#include "syscall.h"
#include "arch/hal.h"
#include "arch/x86/trapframe.h"
#include "pit.h"
#include "uaccess.h"
#include "user.h"
#include <myos/errno.h> /* NOLINT(misc-include-cleaner) -- freestanding <myos/errno.h> provides errno macros instead of hosted <errno.h> */
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

#define SYSCALL_MAX_ARGS        6U
#define SYS_WRITE_CHUNK_SIZE    256U
#define FD_STDOUT               1
#define FD_STDERR               2

struct syscall_args {
    uint32_t arg[SYSCALL_MAX_ARGS];
};

typedef int32_t (*syscall_fn_t)(const struct syscall_args *args);

struct syscall_entry {
    syscall_fn_t handler;
    uint8_t nargs;
    const char *name;
};

static int32_t sys_write_handler(const struct syscall_args *args)
{
    const int32_t fd = (int32_t)args->arg[0];
    const uintptr_t buf = (uintptr_t)args->arg[1];
    const size_t len = (size_t)args->arg[2];
    uint8_t kbuf[SYS_WRITE_CHUNK_SIZE];
    size_t written = 0U;

    /* Both stdout (1) and stderr (2) route to the same VGA + COM1 console for now. */
    if ((fd != FD_STDOUT) && (fd != FD_STDERR)) {
        return -EBADF; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if (len > MAX_WRITE_LEN) {
        return -EINVAL; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if (!uaccess_range_ok(buf, len, (uintptr_t)UACCESS_LOW, (uintptr_t)UACCESS_HIGH)) {
        return -EFAULT; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if (len == 0U) {
        return 0;
    }

    while (written < len) {
        const size_t remaining = len - written;
        const size_t chunk = (remaining < sizeof(kbuf)) ? remaining : sizeof(kbuf);
        const int32_t rc = copy_from_user(kbuf, sizeof(kbuf), buf + written, chunk);
        if (rc != 0) {
            return (written > 0U) ? (int32_t)written : rc;
        }
        for (size_t i = 0U; i < chunk; i++) {
            const char ch = (char)kbuf[i];
            hal_vga_putc(ch);
            hal_serial_putc(ch);
        }
        written += chunk;
    }
    return (int32_t)written;
}

static int32_t sys_getpid_handler(const struct syscall_args *args)
{
    (void)args;
    /* Kernel mode acts as PID 0 until process abstraction arrives in Exp 6/8. */
    return 0;
}

static int32_t sys_ticks_handler(const struct syscall_args *args)
{
    (void)args;
    return (int32_t)pit_ticks();
}

static int32_t sys_exit_handler(const struct syscall_args *args)
{
    if (!user_is_running()) {
        return -EPERM; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    user_exit(user_status_encode_exit((int)args->arg[0]));
}

static const struct syscall_entry s_syscall_table[SYS_MAX] = {
    [SYS_INVALID] = {NULL, 0U, "invalid"},
    [SYS_WRITE]   = {sys_write_handler, 3U, "write"},
    [SYS_GETPID]  = {sys_getpid_handler, 0U, "getpid"},
    [SYS_TICKS]   = {sys_ticks_handler, 0U, "ticks"},
    [SYS_EXIT]    = {sys_exit_handler, 1U, "exit"}
};

int32_t syscall_lookup_test(uint32_t num, const char **name_out, uint8_t *nargs_out)
{
    if ((num == SYS_INVALID) || (num >= SYS_MAX) || (s_syscall_table[num].handler == NULL)) {
        return -ENOSYS; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if (name_out != NULL) {
        *name_out = s_syscall_table[num].name;
    }
    if (nargs_out != NULL) {
        *nargs_out = s_syscall_table[num].nargs;
    }
    return 0;
}

void syscall_dispatch(struct trapframe *tf)
{
    const uint32_t num = tf->eax;

    if ((num == SYS_INVALID) || (num >= SYS_MAX) || (s_syscall_table[num].handler == NULL)) {
        tf->eax = (uint32_t)(int32_t)(-ENOSYS); /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        return;
    }

    const struct syscall_args args = {
        .arg = {tf->ebx, tf->ecx, tf->edx, tf->esi, tf->edi, tf->ebp}
    };
    const int32_t ret = s_syscall_table[num].handler(&args);
    tf->eax = (uint32_t)ret;
}
