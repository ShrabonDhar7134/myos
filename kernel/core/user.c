/*
 * MyOS User-Mode Program Spawner & Compatibility Runner (Experiment 8a)
 *
 * Replaces the single-run setjmp/longjmp launcher with proc_spawn_user()
 * (allocating a per-process 1 MiB slot + fabricated kernel stack frame) and
 * sched_run() cooperative scheduling (ADR-021).
 */

#include "user.h"
#include "arch/hal.h"
#include "arch/x86/swtch.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "ksafe.h"
#include "kstring.h"
#include "panic.h"
#include <myos/errno.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static bool user_image_valid(const struct user_image *img)
{
    if ((img == NULL) || (img->data == NULL)) {
        return false;
    }
    if ((img->size == 0U) || (img->size > USER_MAX_IMAGE)) {
        return false;
    }
    if (img->entry_offset >= img->size) {
        return false;
    }
    return true;
}

static struct trapframe *init_user_kstack_frame(struct pcb *pcb)
{
    const uintptr_t tf_addr = pcb->kstack_top - sizeof(struct trapframe);
    const uintptr_t ctx_addr = tf_addr - sizeof(struct cpu_ctx);
    struct trapframe *const tf = (struct trapframe *)tf_addr;
    struct cpu_ctx *const ctx = (struct cpu_ctx *)ctx_addr;

    ctx->edi = 0U;
    ctx->esi = 0U;
    ctx->ebx = 0U;
    ctx->ebp = 0U;
    ctx->eip = (uint32_t)(uintptr_t)proc_first_entry;
    pcb->ctx = ctx;
    return tf;
}

static void fabricate_user_kstack(struct pcb *pcb)
{
    struct trapframe *const tf = init_user_kstack_frame(pcb);

    (void)kmemset(tf, (struct kmem_fill){.byte = 0U, .len = sizeof(*tf)});
    tf->gs = (uint32_t)USER_DS;
    tf->fs = (uint32_t)USER_DS;
    tf->es = (uint32_t)USER_DS;
    tf->ds = (uint32_t)USER_DS;
    tf->eip = pcb->aspace.entry_offset;
    tf->cs = (uint32_t)USER_CS;
    tf->eflags = (uint32_t)USER_INITIAL_EFLAGS;
    tf->useresp = pcb->aspace.initial_user_esp;
    tf->ss = (uint32_t)USER_DS;
}

struct pcb *proc_spawn_user(const struct user_image *img, uint32_t ppid)
{
    if (!user_image_valid(img)) {
        return NULL;
    }

    const uint32_t irq_flags = hal_irq_save();
    const char *const proc_name = (img->name != NULL) ? img->name : "user";
    struct pcb *const pcb = proc_alloc(proc_name, ppid);
    if (pcb == NULL) {
        hal_irq_restore(irq_flags);
        return NULL;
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
        hal_irq_restore(irq_flags);
        return NULL;
    }

    fabricate_user_kstack(pcb);
    (void)proc_apply_event(pcb, PROC_EV_ADMIT);
    hal_irq_restore(irq_flags);
    return pcb;
}

int32_t proc_fork_impl(const struct trapframe *parent_tf,
                       void *dst_mem, const void *src_mem, size_t mem_bytes,
                       struct pcb **child_out)
{
    if (parent_tf == NULL) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    const struct pcb *const parent = proc_current();
    if ((parent == NULL) || (parent->pid == 0U) ||
        (parent->state != (uint32_t)PROC_RUNNING)) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    struct pcb *const child = proc_alloc(parent->name, parent->pid);
    if (child == NULL) {
        hal_irq_restore(irq_flags);
        return -ENOMEM;
    }

    child->aspace.entry_offset = parent->aspace.entry_offset;
    child->aspace.initial_user_esp = parent->aspace.initial_user_esp;

    void *const dst = (dst_mem != NULL) ? dst_mem : (void *)(uintptr_t)proc_user_base(child);
    const void *const src = (src_mem != NULL) ? src_mem : (const void *)(uintptr_t)proc_user_base(parent);
    if (kmemcpy_checked(dst, mem_bytes, src, mem_bytes) != KSAFE_OK) {
        proc_free(child);
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }

    struct trapframe *const child_tf = init_user_kstack_frame(child);
    (void)kmemcpy_checked(child_tf, sizeof(*child_tf), parent_tf, sizeof(*child_tf));
    child_tf->eax = 0U;

    (void)proc_apply_event(child, PROC_EV_ADMIT);
    if (child_out != NULL) {
        *child_out = child;
    }
    hal_irq_restore(irq_flags);
    return (int32_t)child->pid;
}

int32_t proc_fork_current(const struct trapframe *parent_tf)
{
    return proc_fork_impl(parent_tf, NULL, NULL, USER_SIZE, NULL);
}

static int user_run_internal(const struct user_image *img, struct pcb **keep_zombie_out)
{
    if (!user_image_valid(img)) {
        return -EINVAL;
    }

    struct pcb *const pcb = proc_spawn_user(img, 0U);
    if (pcb == NULL) {
        return -ENOMEM;
    }

    const uint32_t target_pid = pcb->pid;

#ifdef TEST_USER_SUITE
    if (keep_zombie_out != NULL) {
        sched_set_keep_zombie(pcb->slot, true);
    }
#endif

    sched_run();

    int status = 0;
    if (!sched_take_exit_status(target_pid, &status)) {
        PANIC("missing exit status for pid %u", (unsigned int)target_pid);
    }

    if (keep_zombie_out != NULL) {
        *keep_zombie_out = pcb;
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
