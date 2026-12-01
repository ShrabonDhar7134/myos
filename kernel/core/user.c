/*
 * MyOS User-Mode Program Runner & Exit Context (Experiments 5b + 6)
 *
 * Runs one user-mode program at a time at ring 3 inside its per-process
 * 1 MiB segmented slot [base, base + USER_SIZE) (per ADR-013 & ADR-016),
 * backed by a real PCB, monotonic PID, and per-process 8 KiB kernel stack.
 */

#include "user.h"
#include "arch/hal.h"
#include "arch/x86/gdt.h"
#include "arch/x86/tss.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "ksafe.h"
#include "kstring.h"
#include "panic.h"
#include <myos/errno.h>
#include <myos/procstate.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct kernel_ctx g_kernel_ctx;
volatile bool g_user_running = false;

bool user_is_running(void)
{
    return g_user_running;
}

static int user_run_internal(const struct user_image *img, struct pcb **keep_zombie_out)
{
    if ((img == NULL) || (img->data == NULL)) {
        return -EINVAL;
    }
    if ((img->size == 0U) || (img->size > USER_MAX_IMAGE)) {
        return -EINVAL;
    }
    if (img->entry_offset >= img->size) {
        return -EINVAL;
    }

    struct pcb *const kernel_pcb = proc_find(0U);
    if (kernel_pcb == NULL) {
        PANIC("kernel PCB (pid 0) missing");
    }

    const char *const proc_name = (img->name != NULL) ? img->name : "user";
    struct pcb *const pcb = proc_alloc(proc_name, 0U);
    if (pcb == NULL) {
        return -ENOMEM;
    }

    const uint32_t slot_base = proc_user_base(pcb);
    pcb->aspace.entry_offset = USER_CODE_OFFSET + img->entry_offset;
    pcb->aspace.initial_user_esp = USER_STACK_TOP;

    /*
     * Zero ONLY this process's 1 MiB slot before copying the image:
     *   1. Prevents data/stack remnants from prior runs from leaking.
     *   2. Keeps sibling/zombie process slots completely untouched.
     *   3. Leaves the null-guard page [0, USER_CODE_OFFSET) zeroed.
     */
    (void)kmemset((void *)(uintptr_t)slot_base,
                  (struct kmem_fill){.byte = 0U, .len = USER_SIZE});

    if (kmemcpy_checked((void *)(uintptr_t)(slot_base + USER_CODE_OFFSET),
                        USER_SIZE - USER_CODE_OFFSET,
                        img->data, img->size) != KSAFE_OK) {
        proc_free(pcb);
        return -EINVAL;
    }

    (void)proc_apply_event(pcb, PROC_EV_ADMIT);

    /*
     * Program GDT[3..4] (USER_CS/USER_DS) to this process's slot base and
     * point TSS.esp0 at this process's 8 KiB kernel stack. Segment register
     * loads in usermode_enter_asm() right before iret latch the updated GDT
     * descriptors.
     */
    gdt_set_user_base(slot_base);
    tss_set_kernel_stack((uint32_t)pcb->kstack_top);

    (void)proc_apply_event(pcb, PROC_EV_DISPATCH);
    proc_set_current(pcb);

    g_user_running = true;

    const int status = usermode_enter_asm(pcb->aspace.entry_offset,
                                          pcb->aspace.initial_user_esp);

    /* Transition exited/faulted/killed process to ZOMBIE and restore kernel PCB. */
    const enum proc_event end_ev =
        (status < USER_STATUS_FAULT_BASE) ? PROC_EV_EXIT : PROC_EV_KILL;
    (void)proc_apply_event(pcb, end_ev);
    pcb->exit_status = status;
    proc_set_current(kernel_pcb);
    tss_set_kernel_stack(tss_kernel_stack_top());
    proc_check_canary(pcb);

    /*
     * Reaping by the launcher (user_run) is a temporary stand-in for sys_wait()
     * (Experiment 8). Test hooks may retain the ZOMBIE PCB via keep_zombie_out.
     */
    if (keep_zombie_out != NULL) {
        *keep_zombie_out = pcb;
    } else {
        proc_free(pcb);
    }

    return status;
}

int user_run(const struct user_image *img)
{
    return user_run_internal(img, NULL);
}

#ifdef TEST_USER_SUITE
int user_run_keep_zombie(const struct user_image *img, struct pcb **pcb_out)
{
    if (pcb_out == NULL) {
        return -EINVAL;
    }
    *pcb_out = NULL;
    return user_run_internal(img, pcb_out);
}
#endif

__attribute__((noreturn)) void user_exit(int status)
{
    hal_irq_disable();
    g_user_running = false;
    usermode_return_asm(status);
}
