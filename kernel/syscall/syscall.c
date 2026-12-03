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
#include "core/sched.h"
#include "ipc/ipc.h"
#include "pit.h"
#include "resource/banker.h"
#include "sync/sync.h"
#include "uaccess.h"
#include "user.h"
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

#ifdef TEST_BUILD
static uintptr_t s_test_uspace_base = 0U;

void syscall_test_set_uspace_base(uintptr_t base)
{
    s_test_uspace_base = base;
}
#endif

static struct uspace caller_uspace(const struct syscall_ctx *ctx)
{
    if ((ctx != NULL) && ctx->from_user) {
#ifdef TEST_BUILD
        const uintptr_t base = (s_test_uspace_base != 0U)
                                   ? s_test_uspace_base
                                   : (uintptr_t)proc_user_base(proc_current());
#else
        const uintptr_t base = (uintptr_t)proc_user_base(proc_current());
#endif
        return (struct uspace){
            .base = base,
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
    const struct pcb *const cur = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (cur->pid == 0U) ||
        (cur->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }
    proc_exit_current(user_status_encode_exit((int)args->arg[0]));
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
    struct pcb *const p = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (p->pid == 0U) ||
        (p->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }

    (void)proc_apply_event(p, PROC_EV_PREEMPT);
    sched();
    return 0;
}

static int32_t sys_sleep_handler(const struct syscall_ctx *ctx,
                                 const struct syscall_args *args)
{
    struct pcb *const p = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (p->pid == 0U) ||
        (p->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }

    const uint32_t ticks = args->arg[0];
    if (ticks > MAX_SLEEP_TICKS) {
        return -EINVAL;
    }
    if (ticks == 0U) {
        return sys_yield_handler(ctx, args);
    }

    const uint32_t now = pit_ticks();
    uint32_t wake = now + ticks;
    if (wake == 0U) {
        wake = 1U;
    }

    p->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    p->wake_tick = wake;
    (void)proc_apply_event(p, PROC_EV_BLOCK);
    sched();
    return 0;
}

static int32_t sys_fork_handler(const struct syscall_ctx *ctx,
                                const struct syscall_args *args)
{
    (void)args;
    const struct pcb *const p = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (ctx->tf == NULL) ||
        (p->pid == 0U) || (p->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }
    return proc_fork_current(ctx->tf);
}

static int32_t sys_exec_handler(const struct syscall_ctx *ctx,
                                const struct syscall_args *args)
{
    const struct pcb *const p = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (ctx->tf == NULL) ||
        (p == NULL) || (p->pid == 0U) || (p->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }

    const struct uspace space = caller_uspace(ctx);
    char kname[MAX_EXEC_NAME_LEN];
    size_t name_len = 0U;
    const int32_t copy_rc = copy_str_from_user(&space, kname, sizeof(kname),
                                               (uintptr_t)args->arg[0], &name_len);
    if (copy_rc != 0) {
        return copy_rc;
    }
    if (name_len == 0U) {
        return -EINVAL;
    }

    return proc_exec_current(ctx->tf, kname);
}

static int32_t sys_waitpid_handler(const struct syscall_ctx *ctx,
                                   const struct syscall_args *args)
{
    const struct pcb *const p = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (ctx->tf == NULL) ||
        (p == NULL) || (p->pid == 0U) || (p->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }

    const struct uspace space = caller_uspace(ctx);
    return proc_wait_impl((int32_t)args->arg[0], &space,
                          (uintptr_t)args->arg[1], NULL, (int)args->arg[2]);
}

static int32_t sys_ipc_send_handler(const struct syscall_ctx *ctx,
                                    const struct syscall_args *args)
{
    const struct pcb *const p = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (ctx->tf == NULL) ||
        (p == NULL) || (p->pid == 0U) || (p->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }

    const struct uspace space = caller_uspace(ctx);
    return ipc_send((uint32_t)args->arg[0], &space, (uintptr_t)args->arg[1],
                    (size_t)args->arg[2], (uint32_t)args->arg[3]);
}

static int32_t sys_ipc_recv_handler(const struct syscall_ctx *ctx,
                                    const struct syscall_args *args)
{
    const struct pcb *const p = proc_current();
    if ((ctx == NULL) || !ctx->from_user || (ctx->tf == NULL) ||
        (p == NULL) || (p->pid == 0U) || (p->state != (uint32_t)PROC_RUNNING)) {
        return -EPERM;
    }

    const struct uspace space = caller_uspace(ctx);
    return ipc_recv((uint32_t)args->arg[0], &space, (uintptr_t)args->arg[1],
                    (size_t)args->arg[2], (uint32_t)args->arg[3]);
}

#ifdef TEST_BUILD
static bool s_fail_next_sync_copyout = false;

void syscall_test_fail_next_sync_copyout(bool fail)
{
    s_fail_next_sync_copyout = fail;
}
#endif

static bool valid_user_syscall(const struct syscall_ctx *ctx)
{
    const struct pcb *const p = proc_current();
    return (ctx != NULL) && ctx->from_user && (ctx->tf != NULL) &&
           (p != NULL) && (p->magic == PCB_MAGIC) && (p->pid != 0U) &&
           (p->slot > 0U) && (p->slot < MAX_PROCS) &&
           (p->state == (uint32_t)PROC_RUNNING);
}

static int32_t sync_copyout_handle(const struct uspace *space, uintptr_t user_dst,
                                   sync_handle_t handle)
{
#ifdef TEST_BUILD
    if (s_fail_next_sync_copyout) {
        s_fail_next_sync_copyout = false;
        return -EFAULT;
    }
#endif
    return copy_to_user(space, user_dst, &handle, sizeof(handle));
}

typedef int32_t (*sync_handle_op_t)(sync_handle_t handle);

static int32_t dispatch_sync_handle_op(const struct syscall_ctx *ctx,
                                       const struct syscall_args *args,
                                       sync_handle_op_t op)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    return op((sync_handle_t)args->arg[0]);
}

static int32_t sys_mutex_create_handler(const struct syscall_ctx *ctx,
                                        const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const struct uspace space = caller_uspace(ctx);
    const uintptr_t user_dst = (uintptr_t)args->arg[0];
    uintptr_t linear = 0U;
    if (uaccess_translate(&space, user_dst, sizeof(mutex_t), &linear) != 0) {
        return -EFAULT;
    }

    mutex_t handle = SYNC_INVALID_HANDLE;
    const int32_t rc = sync_mutex_create(&handle);
    if (rc != 0) {
        return rc;
    }
    const int32_t copy_rc = sync_copyout_handle(&space, user_dst, handle);
    if (copy_rc != 0) {
        sync_mutex_rollback(handle);
        return copy_rc;
    }
    return 0;
}

static int32_t sys_mutex_destroy_handler(const struct syscall_ctx *ctx,
                                         const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_mutex_destroy);
}

static int32_t sys_mutex_lock_handler(const struct syscall_ctx *ctx,
                                      const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_mutex_lock);
}

static int32_t sys_mutex_trylock_handler(const struct syscall_ctx *ctx,
                                         const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_mutex_trylock);
}

static int32_t sys_mutex_unlock_handler(const struct syscall_ctx *ctx,
                                        const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_mutex_unlock);
}

static int32_t sys_sem_create_handler(const struct syscall_ctx *ctx,
                                      const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const struct uspace space = caller_uspace(ctx);
    const uintptr_t user_dst = (uintptr_t)args->arg[0];
    const uint32_t initial_count = args->arg[1];
    uintptr_t linear = 0U;
    if (uaccess_translate(&space, user_dst, sizeof(sem_t), &linear) != 0) {
        return -EFAULT;
    }

    sem_t handle = SYNC_INVALID_HANDLE;
    const int32_t rc = sync_sem_create(initial_count, &handle);
    if (rc != 0) {
        return rc;
    }
    const int32_t copy_rc = sync_copyout_handle(&space, user_dst, handle);
    if (copy_rc != 0) {
        sync_sem_rollback(handle);
        return copy_rc;
    }
    return 0;
}

static int32_t sys_sem_destroy_handler(const struct syscall_ctx *ctx,
                                       const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_sem_destroy);
}

static int32_t sys_sem_wait_handler(const struct syscall_ctx *ctx,
                                    const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_sem_wait);
}

static int32_t sys_sem_trywait_handler(const struct syscall_ctx *ctx,
                                       const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_sem_trywait);
}

static int32_t sys_sem_post_handler(const struct syscall_ctx *ctx,
                                    const struct syscall_args *args)
{
    return dispatch_sync_handle_op(ctx, args, sync_sem_post);
}

#ifdef TEST_BUILD
static int32_t sys_sync_test_op_handler(const struct syscall_ctx *ctx,
                                        const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const struct uspace space = caller_uspace(ctx);
    return sync_test_op(args->arg[0], &space, args->arg[1], args->arg[2]);
}
#endif

static int32_t copy_resource_vec(const struct uspace *space, uintptr_t user_vec,
                                 size_t count, uint32_t dst[BANKER_NUM_RESOURCES])
{
    if (count != BANKER_NUM_RESOURCES) {
        return -EINVAL;
    }
    return copy_from_user(space, dst, BANKER_NUM_RESOURCES * sizeof(uint32_t),
                          user_vec, BANKER_NUM_RESOURCES * sizeof(uint32_t));
}

static int32_t sys_res_register_handler(const struct syscall_ctx *ctx,
                                        const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const struct uspace space = caller_uspace(ctx);
    uint32_t max_vec[BANKER_NUM_RESOURCES];
    const int32_t rc = copy_resource_vec(&space, (uintptr_t)args->arg[0],
                                         (size_t)args->arg[1], max_vec);
    if (rc != 0) {
        return rc;
    }
    return banker_register(max_vec);
}

static int32_t sys_res_request_handler(const struct syscall_ctx *ctx,
                                       const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const uint32_t flags = args->arg[2];
    if ((flags & ~BANKER_FLAGS_MASK) != 0U) {
        return -EINVAL;
    }
    const struct uspace space = caller_uspace(ctx);
    uint32_t req_vec[BANKER_NUM_RESOURCES];
    const int32_t rc = copy_resource_vec(&space, (uintptr_t)args->arg[0],
                                         (size_t)args->arg[1], req_vec);
    if (rc != 0) {
        return rc;
    }
    return banker_request(req_vec, flags);
}

static int32_t sys_res_release_handler(const struct syscall_ctx *ctx,
                                       const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const struct uspace space = caller_uspace(ctx);
    uint32_t rel_vec[BANKER_NUM_RESOURCES];
    const int32_t rc = copy_resource_vec(&space, (uintptr_t)args->arg[0],
                                         (size_t)args->arg[1], rel_vec);
    if (rc != 0) {
        return rc;
    }
    return banker_release(rel_vec);
}

static int32_t sys_res_query_handler(const struct syscall_ctx *ctx,
                                     const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const struct uspace space = caller_uspace(ctx);
    const uintptr_t user_dst = (uintptr_t)args->arg[0];
    const size_t buf_len = (size_t)args->arg[1];
    if (buf_len != sizeof(struct banker_query)) {
        return -EINVAL;
    }
    uintptr_t linear = 0U;
    if (uaccess_translate(&space, user_dst, buf_len, &linear) != 0) {
        return -EFAULT;
    }
    struct banker_query q;
    const int32_t rc = banker_query(&q);
    if (rc != 0) {
        return rc;
    }
    return copy_to_user(&space, user_dst, &q, sizeof(q));
}

#ifdef TEST_BUILD
static int32_t sys_res_test_op_handler(const struct syscall_ctx *ctx,
                                       const struct syscall_args *args)
{
    if (!valid_user_syscall(ctx)) {
        return -EPERM;
    }
    const struct uspace space = caller_uspace(ctx);
    return banker_test_op(args->arg[0], &space, args->arg[1], args->arg[2]);
}
#endif

static const struct syscall_entry s_syscall_table[SYS_MAX] = {
    [SYS_INVALID]       = {NULL, 0U, "invalid"},
    [SYS_WRITE]         = {sys_write_handler, 3U, "write"},
    [SYS_GETPID]        = {sys_getpid_handler, 0U, "getpid"},
    [SYS_TICKS]         = {sys_ticks_handler, 0U, "ticks"},
    [SYS_EXIT]          = {sys_exit_handler, 1U, "exit"},
    [SYS_GETPPID]       = {sys_getppid_handler, 0U, "getppid"},
    [SYS_PROCINFO]      = {sys_procinfo_handler, 3U, "procinfo"},
    [SYS_SLEEP]         = {sys_sleep_handler, 1U, "sleep"},
    [SYS_YIELD]         = {sys_yield_handler, 0U, "yield"},
    [SYS_FORK]          = {sys_fork_handler, 0U, "fork"},
    [SYS_EXEC]          = {sys_exec_handler, 1U, "exec"},
    [SYS_WAITPID]       = {sys_waitpid_handler, 3U, "waitpid"},
    [SYS_IPC_SEND]      = {sys_ipc_send_handler, 4U, "ipc_send"},
    [SYS_IPC_RECV]      = {sys_ipc_recv_handler, 4U, "ipc_recv"},
    [SYS_MUTEX_CREATE]  = {sys_mutex_create_handler, 1U, "mutex_create"},
    [SYS_MUTEX_DESTROY] = {sys_mutex_destroy_handler, 1U, "mutex_destroy"},
    [SYS_MUTEX_LOCK]    = {sys_mutex_lock_handler, 1U, "mutex_lock"},
    [SYS_MUTEX_TRYLOCK] = {sys_mutex_trylock_handler, 1U, "mutex_trylock"},
    [SYS_MUTEX_UNLOCK]  = {sys_mutex_unlock_handler, 1U, "mutex_unlock"},
    [SYS_SEM_CREATE]    = {sys_sem_create_handler, 2U, "sem_create"},
    [SYS_SEM_DESTROY]   = {sys_sem_destroy_handler, 1U, "sem_destroy"},
    [SYS_SEM_WAIT]      = {sys_sem_wait_handler, 1U, "sem_wait"},
    [SYS_SEM_TRYWAIT]   = {sys_sem_trywait_handler, 1U, "sem_trywait"},
    [SYS_SEM_POST]      = {sys_sem_post_handler, 1U, "sem_post"},
#ifdef TEST_BUILD
    [SYS_SYNC_TEST_OP]  = {sys_sync_test_op_handler, 3U, "sync_test_op"},
#else
    [SYS_SYNC_TEST_OP]  = {NULL, 0U, "sync_test_op"},
#endif
    [SYS_RES_REGISTER]  = {sys_res_register_handler, 2U, "res_register"},
    [SYS_RES_REQUEST]   = {sys_res_request_handler, 3U, "res_request"},
    [SYS_RES_RELEASE]   = {sys_res_release_handler, 2U, "res_release"},
    [SYS_RES_QUERY]     = {sys_res_query_handler, 2U, "res_query"},
#ifdef TEST_BUILD
    [SYS_RES_TEST_OP]   = {sys_res_test_op_handler, 3U, "res_test_op"}
#else
    [SYS_RES_TEST_OP]   = {NULL, 0U, "res_test_op"}
#endif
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

#ifdef TEST_BUILD
int32_t syscall_dispatch_ctx_test(uint32_t num, const struct syscall_ctx *ctx,
                                  const uint32_t raw_args[6])
{
    if ((num == SYS_INVALID) || (num >= SYS_MAX) || (s_syscall_table[num].handler == NULL)) {
        return -ENOSYS;
    }
    struct syscall_args args = {.arg = {0U, 0U, 0U, 0U, 0U, 0U}};
    if (raw_args != NULL) {
        for (uint32_t i = 0U; i < SYSCALL_MAX_ARGS; i++) {
            args.arg[i] = raw_args[i];
        }
    }
    return s_syscall_table[num].handler(ctx, &args);
}
#endif

void syscall_dispatch(struct trapframe *tf)
{
    if (tf == NULL) {
        return;
    }
    const uint32_t num = tf->eax;

    if ((num == SYS_INVALID) || (num >= SYS_MAX) || (s_syscall_table[num].handler == NULL)) {
        tf->eax = (uint32_t)(int32_t)(-ENOSYS);
        return;
    }

    const struct syscall_ctx ctx = {
        .from_user = ((tf->cs & 3U) == 3U),
        .tf = tf
    };
    const struct syscall_args args = {
        .arg = {tf->ebx, tf->ecx, tf->edx, tf->esi, tf->edi, tf->ebp}
    };
    const int32_t ret = s_syscall_table[num].handler(&ctx, &args);
    if ((num != SYS_EXEC) || (ret < 0)) {
        tf->eax = (uint32_t)ret;
    }
}
