/*
 * MyOS System Call Dispatcher & Core Syscalls (Experiments 5a + 5b + 6)
 *
 * Implements int 0x80 dispatch for:
 *   1: sys_write(fd, buf, len)
 *   2: sys_getpid()
 *   3: sys_ticks()
 *   4: sys_exit(status)
 *   5: sys_getppid()
 *   6: sys_procinfo(pid, user_buf, buf_len)
 */

#include "syscall.h"
#include "arch/hal.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "pit.h"
#include "uaccess.h"
#include "user.h"
#include <myos/errno.h>
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SYSCALL_MAX_ARGS        6U
#define SYS_WRITE_CHUNK_SIZE    256U
#define FD_STDOUT               1
#define FD_STDERR               2

struct syscall_args {
    uint32_t arg[SYSCALL_MAX_ARGS];
};

typedef int32_t (*syscall_fn_t)(const struct syscall_ctx *ctx,
                                const struct syscall_args *args);

struct syscall_entry {
    syscall_fn_t handler;
    uint8_t nargs;
    const char *name;
};

static struct uspace caller_uspace(const struct syscall_ctx *ctx)
{
    if ((ctx != NULL) && ctx->from_user) {
        return (struct uspace){
            .base = (uintptr_t)proc_user_base(proc_current()),
            .low = (uintptr_t)USER_CODE_OFFSET,
            .high = (uintptr_t)USER_SIZE
        };
    }
    return (struct uspace){
        .base = 0U,
        .low = (uintptr_t)UACCESS_LOW,
        .high = (uintptr_t)UACCESS_HIGH
    };
}

static int32_t sys_write_handler(const struct syscall_ctx *ctx,
                                 const struct syscall_args *args)
{
    const int32_t fd = (int32_t)args->arg[0];
    const uintptr_t buf = (uintptr_t)args->arg[1];
    const size_t len = (size_t)args->arg[2];
    const struct uspace space = caller_uspace(ctx);
    uintptr_t linear = 0U;
    uint8_t kbuf[SYS_WRITE_CHUNK_SIZE];
    size_t written = 0U;

    /* Both stdout (1) and stderr (2) route to the same VGA + COM1 console for now. */
    if ((fd != FD_STDOUT) && (fd != FD_STDERR)) {
        return -EBADF;
    }
    if (len > MAX_WRITE_LEN) {
        return -EINVAL;
    }
    if (uaccess_translate(&space, buf, len, &linear) != 0) {
        return -EFAULT;
    }
    if (len == 0U) {
        return 0;
    }

    while (written < len) {
        const size_t remaining = len - written;
        const size_t chunk = (remaining < sizeof(kbuf)) ? remaining : sizeof(kbuf);
        const int32_t rc = copy_from_user(&space, kbuf, sizeof(kbuf), buf + written, chunk);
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

static int32_t sys_getpid_handler(const struct syscall_ctx *ctx,
                                  const struct syscall_args *args)
{
    (void)ctx;
    (void)args;
    return (int32_t)proc_current()->pid;
}

static int32_t sys_ticks_handler(const struct syscall_ctx *ctx,
                                 const struct syscall_args *args)
{
    (void)ctx;
    (void)args;
    return (int32_t)pit_ticks();
}

static int32_t sys_exit_handler(const struct syscall_ctx *ctx,
                                const struct syscall_args *args)
{
    if ((ctx == NULL) || !ctx->from_user || !user_is_running()) {
        return -EPERM;
    }
    user_exit(user_status_encode_exit((int)args->arg[0]));
}

static int32_t sys_getppid_handler(const struct syscall_ctx *ctx,
                                   const struct syscall_args *args)
{
    (void)ctx;
    (void)args;
    return (int32_t)proc_current()->ppid;
}

/*
 * Experiment 6 policy: any process may query any live PID via sys_procinfo.
 * Flagged in docs/THREAT_MODEL.md as an information-disclosure policy to
 * gate with per-process capabilities in Phase B.
 */
static int32_t sys_procinfo_handler(const struct syscall_ctx *ctx,
                                    const struct syscall_args *args)
{
    const uint32_t pid = args->arg[0];
    const uintptr_t user_buf = (uintptr_t)args->arg[1];
    const size_t buf_len = (size_t)args->arg[2];
    const struct uspace space = caller_uspace(ctx);
    uintptr_t linear = 0U;

    if (buf_len != sizeof(struct proc_info)) {
        return -EINVAL;
    }
    if (uaccess_translate(&space, user_buf, buf_len, &linear) != 0) {
        return -EFAULT;
    }

    const struct pcb *const target = proc_find(pid);
    if (target == NULL) {
        return -ESRCH;
    }

    struct proc_info info;
    proc_fill_info(target, &info);
    return copy_to_user(&space, user_buf, &info, sizeof(info));
}

static int32_t sys_yield_handler(const struct syscall_ctx *ctx,
                                 const struct syscall_args *args)
{
    (void)args;
    if ((ctx == NULL) || !ctx->from_user || !user_is_running()) {
        return -EPERM;
    }

    struct pcb *const p = proc_current();
    (void)proc_apply_event(p, PROC_EV_PREEMPT);
    /* Experiment 9 replaces this immediate re-dispatch with the scheduler. */
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    return 0;
}

static int32_t sys_sleep_handler(const struct syscall_ctx *ctx,
                                 const struct syscall_args *args)
{
    if ((ctx == NULL) || !ctx->from_user || !user_is_running()) {
        return -EPERM;
    }

    const uint32_t ticks = args->arg[0];
    if (ticks > MAX_SLEEP_TICKS) {
        return -EINVAL;
    }
    if (ticks == 0U) {
        return sys_yield_handler(ctx, args);
    }

    struct pcb *const p = proc_current();
    const uint32_t now = pit_ticks();
    uint32_t wake = now + ticks;
    if (wake == 0U) {
        wake = 1U;
    }

    p->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    p->wake_tick = wake;
    (void)proc_apply_event(p, PROC_EV_BLOCK);

    /*
     * Block on this process's own 8 KiB kernel stack (ADR-020).
     * Because the CPU is already at CPL=0 inside the syscall, when IRQ0 fires
     * during hlt there is NO privilege-level stack switch via TSS.esp0: the
     * CPU pushes the 3-dword ring-0 frame (EFLAGS, CS=0x08, EIP) directly onto
     * this same kernel stack below the syscall frame. Interrupts must be
     * disabled again before returning to isr_common_stub's iret so DISPATCH
     * and trapframe unwind execute atomically with IF=0.
     */
    while (p->state == (uint32_t)PROC_BLOCKED) {
        hal_irq_enable();
        hal_wait_for_interrupt();
        __asm__ volatile("" : : : "memory");
    }
    hal_irq_disable();

    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    return 0;
}

static const struct syscall_entry s_syscall_table[SYS_MAX] = {
    [SYS_INVALID]  = {NULL, 0U, "invalid"},
    [SYS_WRITE]    = {sys_write_handler, 3U, "write"},
    [SYS_GETPID]   = {sys_getpid_handler, 0U, "getpid"},
    [SYS_TICKS]    = {sys_ticks_handler, 0U, "ticks"},
    [SYS_EXIT]     = {sys_exit_handler, 1U, "exit"},
    [SYS_GETPPID]  = {sys_getppid_handler, 0U, "getppid"},
    [SYS_PROCINFO] = {sys_procinfo_handler, 3U, "procinfo"},
    [SYS_SLEEP]    = {sys_sleep_handler, 1U, "sleep"},
    [SYS_YIELD]    = {sys_yield_handler, 0U, "yield"}
};

int32_t syscall_lookup_test(uint32_t num, const char **name_out, uint8_t *nargs_out)
{
    if ((num == SYS_INVALID) || (num >= SYS_MAX) || (s_syscall_table[num].handler == NULL)) {
        return -ENOSYS;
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
        tf->eax = (uint32_t)(int32_t)(-ENOSYS);
        return;
    }

    const struct syscall_ctx ctx = {
        .from_user = ((tf->cs & 3U) == 3U)
    };
    const struct syscall_args args = {
        .arg = {tf->ebx, tf->ecx, tf->edx, tf->esi, tf->edi, tf->ebp}
    };
    const int32_t ret = s_syscall_table[num].handler(&ctx, &args);
    tf->eax = (uint32_t)ret;
}
