/*
 * MyOS Exec Target User Program (Experiment 8b.2)
 *
 * Replacement executable invoked by execdemo via exec("exec_target").
 * Verifies clean .bss, fresh .data, clean stack, updated proc_info name,
 * and unchanged PID/PPID before exiting cleanly.
 */

#include "myos.h"
#include <myos/procinfo.h>
#include <myos/types.h>
#include <stddef.h>
#include <stdint.h>

#define TARGET_BSS_WORDS   64U
#define TARGET_DATA_MAGIC  0xE8B20001U
#define TARGET_STACK_MAGIC 0x13572468U

static uint32_t s_target_bss[TARGET_BSS_WORDS];
static volatile uint32_t s_target_data = TARGET_DATA_MAGIC;

static int str_eq(const char *a, const char *b)
{
    size_t i = 0U;
    while ((a[i] != '\0') && (b[i] != '\0')) {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return (a[i] == b[i]) ? 1 : 0;
}

int main(void)
{
    volatile uint32_t stack_probe = TARGET_STACK_MAGIC;

    for (size_t i = 0U; i < TARGET_BSS_WORDS; i++) {
        if (s_target_bss[i] != 0U) {
            user_puts("exec_target: dirty bss\n");
            sys_exit(2);
        }
    }
    if ((s_target_data != TARGET_DATA_MAGIC) || (stack_probe != TARGET_STACK_MAGIC)) {
        user_puts("exec_target: data/stack mismatch\n");
        sys_exit(3);
    }

    const pid_t self = sys_getpid();
    const pid_t ppid = sys_getppid();
    struct proc_info info;
    if (sys_procinfo(self, &info, sizeof(info)) != 0) {
        user_puts("exec_target: procinfo failed\n");
        sys_exit(4);
    }
    if ((info.pid != (uint32_t)self) || (info.ppid != (uint32_t)ppid) ||
        (str_eq(info.name, "exec_target") == 0)) {
        user_puts("exec_target: identity mismatch\n");
        sys_exit(5);
    }

    user_puts("exec_target: pid=");
    user_put_u32((uint32_t)self);
    user_puts(" ppid=");
    user_put_u32((uint32_t)ppid);
    user_puts(" name=exec_target bss=ok data=ok\n");
    sys_exit(0);
}
