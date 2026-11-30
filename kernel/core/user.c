/*
 * MyOS User-Mode Program Runner & Exit Context (Experiment 5b)
 *
 * Runs one user-mode program at a time at ring 3 inside the segmented 1 MiB
 * sandbox [USER_BASE, USER_BASE + USER_SIZE) (per ADR-013).
 */

#include "user.h"
#include "arch/hal.h"
#include "arch/x86/tss.h"
#include "ksafe.h"
#include "kstring.h"
#include "pit.h"
#include <myos/errno.h> /* NOLINT(misc-include-cleaner) -- freestanding <myos/errno.h> provides errno macros instead of hosted <errno.h> */
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct kernel_ctx g_kernel_ctx;
volatile uint32_t g_user_deadline = 0U;
volatile bool g_user_running = false;

bool user_is_running(void)
{
    return g_user_running;
}

uint32_t user_deadline(void)
{
    return g_user_deadline;
}

int user_run(const struct user_image *img)
{
    if ((img == NULL) || (img->data == NULL)) {
        return -EINVAL; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if ((img->size == 0U) || (img->size > USER_MAX_IMAGE)) {
        return -EINVAL; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if (img->entry_offset >= img->size) {
        return -EINVAL; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }

    /*
     * Zero the entire 1 MiB user region before copying the image:
     *   1. Prevents data/stack remnants from a prior user program from leaking
     *      to the next user program (confidentiality across sequential runs).
     *   2. Ensures the null-guard page [0, USER_CODE_OFFSET) and stack area
     *      start cleanly zeroed.
     */
    (void)kmemset((void *)(uintptr_t)USER_BASE,
                  (struct kmem_fill){.byte = 0U, .len = USER_SIZE});

    if (kmemcpy_checked((void *)(uintptr_t)(USER_BASE + USER_CODE_OFFSET),
                        USER_SIZE - USER_CODE_OFFSET,
                        img->data, img->size) != KSAFE_OK) {
        return -EINVAL; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }

    /*
     * Stack discipline for setjmp-like context restore:
     *   - user_run() runs on the 16 KiB boot kernel_stack; usermode_enter_asm()
     *     records callee-saved registers and %esp (pointing to user_run()'s
     *     return address) into g_kernel_ctx before entering CPL=3.
     *   - All ring 3 -> ring 0 traps switch to the separate 8 KiB
     *     tss_kernel_stack via TSS.esp0, so user_run()'s saved stack frame
     *     cannot be overwritten while user mode executes.
     *   - user_exit() restores g_kernel_ctx and returns directly out of
     *     usermode_enter_asm() into user_run() with the exit status.
     */
    tss_set_kernel_stack(tss_kernel_stack_top());
    g_user_deadline = pit_ticks() + USER_MAX_TICKS;
    g_user_running = true;

    return usermode_enter_asm((uint32_t)(USER_CODE_OFFSET + img->entry_offset),
                              (uint32_t)USER_STACK_TOP);
}

__attribute__((noreturn)) void user_exit(int status)
{
    hal_irq_disable();
    g_user_running = false;
    g_user_deadline = 0U;
    usermode_return_asm(status);
}
