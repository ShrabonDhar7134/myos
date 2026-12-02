/*
 * MyOS Exec Demonstration User Program (Experiment 8b.2)
 *
 * Verifies negative exec() cases preserve caller memory and execution state,
 * then replaces itself in-place with `exec_target` while keeping the same PID.
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/syscall.h>
#include <myos/types.h>
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

#define EXEC_DATA_MAGIC   0xCAFE8B02U
#define EXEC_STACK_MAGIC  0x55AA1234U
#define EXEC_LONG_LEN     (MAX_EXEC_NAME_LEN + 8U)

static volatile uint32_t s_data_canary = EXEC_DATA_MAGIC;

static int verify_negative_exec_cases(const volatile uint32_t *stack_canary,
                                      char *long_buf, size_t long_cap)
{
    for (size_t i = 0U; i + 1U < long_cap; i++) {
        long_buf[i] = 'a';
    }
    long_buf[long_cap - 1U] = '\0';

    if (exec("no_such_program") != -ENOENT) {
        return 1;
    }
    if (exec("exec_targe") != -ENOENT) {
        return 2;
    }
    if (exec("exec_target_x") != -ENOENT) {
        return 3;
    }
    if (exec("") != -EINVAL) {
        return 4;
    }
    if (exec(NULL) != -EFAULT) {
        return 5;
    }
    if (exec((const char *)(uintptr_t)(USER_CODE_OFFSET - 16U)) != -EFAULT) {
        return 6;
    }
    if (exec((const char *)(uintptr_t)USER_SIZE) != -EFAULT) {
        return 7;
    }
    if (exec(long_buf) != -EINVAL) {
        return 8;
    }
    if (exec("bad_oversize") != -EINVAL) {
        return 9;
    }
    if ((*stack_canary != EXEC_STACK_MAGIC) || (s_data_canary != EXEC_DATA_MAGIC)) {
        return 10;
    }
    return 0;
}

int main(void)
{
    volatile uint32_t stack_canary = EXEC_STACK_MAGIC;
    char long_name[EXEC_LONG_LEN + 1U];

    const pid_t pid = sys_getpid();
    const pid_t ppid = sys_getppid();
    user_puts("execdemo: pid=");
    user_put_u32((uint32_t)pid);
    user_puts(" ppid=");
    user_put_u32((uint32_t)ppid);
    user_puts("\n");

    const int neg_rc = verify_negative_exec_cases(&stack_canary, long_name, sizeof(long_name));
    if (neg_rc != 0) {
        user_puts("execdemo: neg_check failed code=");
        user_put_u32((uint32_t)neg_rc);
        user_puts("\n");
        sys_exit(neg_rc);
    }

    user_puts("execdemo: neg_checks=ok\n");
    user_puts("execdemo: calling exec(exec_target)\n");

    const int rc = exec("exec_target");
    user_puts("execdemo: UNREACHABLE rc=");
    user_put_u32((uint32_t)(-rc));
    user_puts("\n");
    sys_exit(99);
}
