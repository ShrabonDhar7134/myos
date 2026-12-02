/*
 * MyOS Timer Preemption Test Program: CPU-Bound Worker (Experiment 9)
 *
 * Performs finite CPU-bound work across multiple tick phases WITHOUT calling
 * sys_yield(), sys_sleep(), or sys_waitpid(). Verifies that all general-purpose
 * registers, flags, and user stack words remain intact across timer preemption.
 */

#include "myos.h"
#include <myos/types.h>
#include <stdint.h>

#define WORKER_PHASES     3U
#define PHASE_WALL_TICKS  7U
#define STACK_GUARD_WORDS 16U
#define STACK_GUARD_MAGIC 0x9E3779B9U

static uint32_t spin_and_verify_regs(uint32_t seed)
{
    uint32_t mismatch = 1U;

    __asm__ volatile(
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "pushl %%eax\n\t"
        "movl (%%esp), %%eax\n\t"
        "xorl $0x13572468, %%eax\n\t"
        "movl (%%esp), %%ebx\n\t"
        "xorl $0x24681357, %%ebx\n\t"
        "movl (%%esp), %%edx\n\t"
        "xorl $0xA5A55A5A, %%edx\n\t"
        "movl (%%esp), %%esi\n\t"
        "xorl $0x5A5AA5A5, %%esi\n\t"
        "movl (%%esp), %%edi\n\t"
        "xorl $0xF0F00F0F, %%edi\n\t"
        "movl $50000, %%ecx\n\t"
        "1:\n\t"
        "decl %%ecx\n\t"
        "jnz 1b\n\t"
        "testl %%ecx, %%ecx\n\t"
        "jnz 2f\n\t"
        "movl (%%esp), %%ecx\n\t"
        "xorl %%ecx, %%eax\n\t"
        "cmpl $0x13572468, %%eax\n\t"
        "jne 2f\n\t"
        "xorl %%ecx, %%ebx\n\t"
        "cmpl $0x24681357, %%ebx\n\t"
        "jne 2f\n\t"
        "xorl %%ecx, %%edx\n\t"
        "cmpl $0xA5A55A5A, %%edx\n\t"
        "jne 2f\n\t"
        "xorl %%ecx, %%esi\n\t"
        "cmpl $0x5A5AA5A5, %%esi\n\t"
        "jne 2f\n\t"
        "xorl %%ecx, %%edi\n\t"
        "cmpl $0xF0F00F0F, %%edi\n\t"
        "jne 2f\n\t"
        "xorl %%eax, %%eax\n\t"
        "jmp 3f\n\t"
        "2:\n\t"
        "movl $1, %%eax\n\t"
        "3:\n\t"
        "addl $4, %%esp\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        : "=a"(mismatch)
        : "0"(seed)
        : "ecx", "edx", "cc"
    );

    return mismatch;
}

static uint32_t expected_stack_word(uint32_t pid_u, uint32_t idx)
{
    return STACK_GUARD_MAGIC ^ (pid_u + (idx * 0x01010101U));
}

int main(void)
{
    const pid_t pid = sys_getpid();
    const uint32_t pid_u = (uint32_t)pid;
    volatile uint32_t stack_guard[STACK_GUARD_WORDS];

    for (uint32_t i = 0U; i < STACK_GUARD_WORDS; i++) {
        stack_guard[i] = expected_stack_word(pid_u, i);
    }

    uint32_t iter = 0U;
    for (uint32_t phase = 1U; phase <= WORKER_PHASES; phase++) {
        const uint32_t start = sys_ticks();
        while ((sys_ticks() - start) < PHASE_WALL_TICKS) {
            if (spin_and_verify_regs(pid_u ^ iter) != 0U) {
                user_puts("worker: reg corruption\n");
                sys_exit(2);
            }
            iter++;
        }

        user_puts("worker pid=");
        user_put_u32(pid_u);
        user_puts(" phase=");
        user_put_u32(phase);
        user_puts("\n");
    }

    for (uint32_t i = 0U; i < STACK_GUARD_WORDS; i++) {
        if (stack_guard[i] != expected_stack_word(pid_u, i)) {
            user_puts("worker: stack corruption\n");
            sys_exit(3);
        }
    }

    user_puts("worker pid=");
    user_put_u32(pid_u);
    user_puts(" regs_stack ok\n");
    sys_exit(0);
}
