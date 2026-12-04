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
#include "mm/aspace.h"
#include "mm/paging.h"
#include "panic.h"
#include "resource/banker.h"
#include "uaccess.h"
#include <myos/errno.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool user_image_valid(const struct user_image *img)
{
    uintptr_t src_end = 0U;
    size_t img_end = 0U;
    uint32_t entry_eip = 0U;

    if ((img == NULL) || (img->data == NULL)) {
        return false;
    }
    if ((img->size == 0U) || (img->size > USER_MAX_IMAGE)) {
        return false;
    }
    if (img->entry_offset >= img->size) {
        return false;
    }
    if (ksafe_add_uptr((uintptr_t)img->data, img->size, &src_end)) {
        return false;
    }
    if (ksafe_add_size((size_t)USER_CODE_OFFSET, img->size, &img_end) ||
        (img_end > (size_t)USER_SIZE)) {
        return false;
    }
    if (ksafe_add_u32(USER_CODE_OFFSET, img->entry_offset, &entry_eip) ||
        (entry_eip >= USER_SIZE)) {
        return false;
    }
    return true;
}

static bool regions_overlap(uintptr_t a_start, size_t a_len,
                            uintptr_t b_start, size_t b_len)
{
    uintptr_t a_end = 0U;
    uintptr_t b_end = 0U;

    if (ksafe_add_uptr(a_start, a_len, &a_end) ||
        ksafe_add_uptr(b_start, b_len, &b_end)) {
        return true;
    }
    return (a_start < b_end) && (b_start < a_end);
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

static void init_user_trapframe(struct trapframe *tf, uint32_t entry_eip, uint32_t user_esp)
{
    (void)kmemset(tf, (struct kmem_fill){.byte = 0U, .len = sizeof(*tf)});
    tf->gs = (uint32_t)USER_DS;
    tf->fs = (uint32_t)USER_DS;
    tf->es = (uint32_t)USER_DS;
    tf->ds = (uint32_t)USER_DS;
    tf->eip = entry_eip;
    tf->cs = (uint32_t)USER_CS;
    tf->eflags = (uint32_t)USER_INITIAL_EFLAGS;
    tf->useresp = user_esp;
    tf->ss = (uint32_t)USER_DS;
}

static void fabricate_user_kstack(struct pcb *pcb)
{
    struct trapframe *const tf = init_user_kstack_frame(pcb);
    init_user_trapframe(tf, pcb->aspace.entry_offset, pcb->aspace.initial_user_esp);
}

int32_t proc_load_user_image(struct pcb *pcb, const struct user_image *img,
                             void *dst_mem, size_t dst_bytes)
{
    if ((pcb == NULL) || (pcb->magic != PCB_MAGIC) ||
        (pcb->pid == 0U) || (pcb->slot == 0U) || (pcb->slot >= MAX_PROCS)) {
        return -EINVAL;
    }
    if (!user_image_valid(img)) {
        return -EINVAL;
    }

    void *const dst = (dst_mem != NULL) ? dst_mem : (void *)(uintptr_t)proc_user_base(pcb);
    const size_t slot_size = (dst_mem != NULL) ? dst_bytes : (size_t)USER_SIZE;
    size_t avail = 0U;
    uint32_t entry_eip = 0U;

    if ((dst == NULL) || ksafe_sub_size(slot_size, (size_t)USER_CODE_OFFSET, &avail) ||
        (img->size > avail)) {
        return -EINVAL;
    }
    if (ksafe_add_u32(USER_CODE_OFFSET, img->entry_offset, &entry_eip) ||
        ((size_t)entry_eip >= slot_size)) {
        return -EINVAL;
    }
    if (regions_overlap((uintptr_t)dst, slot_size,
                        (uintptr_t)img->data, img->size)) {
        return -EINVAL;
    }

    /*
     * Validation is complete above; zero the 1 MiB slot (preserving the
     * [0, USER_CODE_OFFSET) null-guard page) and load the replacement image.
     */
    (void)kmemset(dst, (struct kmem_fill){.byte = 0U, .len = slot_size});
    uint8_t *const code_dst = (uint8_t *)dst + USER_CODE_OFFSET;
    if (kmemcpy_checked(code_dst, avail, img->data, img->size) != KSAFE_OK) {
        return -EINVAL;
    }

    pcb->aspace.entry_offset = entry_eip;
    pcb->aspace.initial_user_esp = USER_STACK_TOP;
    return 0;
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

    if (proc_load_user_image(pcb, img, NULL, USER_SIZE) != 0) {
        proc_free(pcb);
        hal_irq_restore(irq_flags);
        return NULL;
    }

    fabricate_user_kstack(pcb);
    (void)proc_apply_event(pcb, PROC_EV_ADMIT);
    hal_irq_restore(irq_flags);
    return pcb;
}

struct pcb *proc_spawn_user_aspace(const struct user_image *img,
                                    uint32_t ppid,
                                    paddr_t kernel_pd_pa,
                                    const struct paging_ops *ops)
{
    if (!user_image_valid(img) || (kernel_pd_pa == 0U) ||
        !paddr_is_aligned(kernel_pd_pa) || (ops == NULL) ||
        (ops->alloc_frame == NULL) || (ops->free_frame == NULL) ||
        (ops->phys_to_ptr == NULL)) {
        return NULL;
    }

    /*
     * Uniprocessor invariant: proc_alloc() links a PROC_NEW PCB under brief
     * IRQ protection. Neither sched_pick_next() nor zombie reaping touches
     * PROC_NEW slots, so aspace_create(), aspace_load_image(), and kstack
     * setup run with the caller's interrupt state restored.
     */
    uint32_t irq_flags = hal_irq_save();
    const char *const proc_name = (img->name != NULL) ? img->name : "user";
    struct pcb *const pcb = proc_alloc(proc_name, ppid);
    hal_irq_restore(irq_flags);
    if (pcb == NULL) {
        return NULL;
    }

    if (aspace_create(&pcb->aspace, (uint8_t)pcb->slot, kernel_pd_pa, ops) != 0) {
        irq_flags = hal_irq_save();
        proc_free(pcb);
        hal_irq_restore(irq_flags);
        return NULL;
    }

    if (aspace_load_image(&pcb->aspace, img, ops) != 0) {
        /*
         * Destroy the address space using the caller's exact `ops` and
         * `kernel_pd_pa` before proc_free(), because proc_free() uses
         * paging_default_ops() whenever `pcb->aspace.valid` is still true.
         */
        if (aspace_destroy(&pcb->aspace, kernel_pd_pa, ops) != 0) {
            PANIC("proc_spawn_user_aspace: aspace_destroy rollback failed (pid=%u)",
                  (unsigned int)pcb->pid);
        }
        irq_flags = hal_irq_save();
        proc_free(pcb);
        hal_irq_restore(irq_flags);
        return NULL;
    }

    fabricate_user_kstack(pcb);
    irq_flags = hal_irq_save();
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

int32_t proc_exec_impl(struct trapframe *tf, const struct user_image *img,
                       void *dst_mem, size_t dst_bytes)
{
    if (tf == NULL) {
        return -EINVAL;
    }
    if ((tf->cs & 3U) != 3U) {
        return -EPERM;
    }
    if (!user_image_valid(img)) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    struct pcb *const cur = proc_current();
    if ((cur == NULL) || (cur->magic != PCB_MAGIC) ||
        (cur->pid == 0U) || (cur->slot == 0U) ||
        (cur->state != (uint32_t)PROC_RUNNING)) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    const int32_t rc = proc_load_user_image(cur, img, dst_mem, dst_bytes);
    if (rc != 0) {
        hal_irq_restore(irq_flags);
        return rc;
    }

    banker_on_proc_exec(cur->slot, cur->pid);
    proc_set_name(cur, (img->name != NULL) ? img->name : "user");
    init_user_trapframe(tf, cur->aspace.entry_offset, cur->aspace.initial_user_esp);
    hal_irq_restore(irq_flags);
    return 0;
}

int32_t proc_exec_current(struct trapframe *tf, const char *name)
{
    if (tf == NULL) {
        return -EINVAL;
    }
    if ((tf->cs & 3U) != 3U) {
        return -EPERM;
    }
    if (name == NULL) {
        return -EFAULT;
    }
    if (name[0] == '\0') {
        return -EINVAL;
    }

    const struct user_image *img = NULL;
    const int32_t rc = user_image_lookup(name, &img);
    if (rc != 0) {
        return rc;
    }
    return proc_exec_impl(tf, img, NULL, USER_SIZE);
}

static int32_t validate_wait_request(int32_t pid, const struct uspace *space,
                                     uintptr_t user_status, int options)
{
    if ((options & ~WNOHANG) != 0) {
        return -EINVAL;
    }
    if ((pid != -1) && (pid <= 0)) {
        return -EINVAL;
    }
    if (user_status != 0U) {
        uintptr_t linear = 0U;
        if (uaccess_translate(space, user_status, sizeof(int32_t), &linear) != 0) {
            return -EFAULT;
        }
    }
    return 0;
}

static void scan_direct_children(const struct pcb *parent, int32_t pid,
                                 struct pcb **zombie_out, bool *has_live_out)
{
    *zombie_out = NULL;
    *has_live_out = false;

    int32_t cur_slot = parent->first_child;
    uint32_t steps = 0U;
    while ((cur_slot > 0) && (cur_slot < (int32_t)MAX_PROCS) && (steps < MAX_PROCS)) {
        struct pcb *const child = proc_slot((uint32_t)cur_slot);
        if ((pid == -1) || (child->pid == (uint32_t)pid)) {
            if (child->state == (uint32_t)PROC_ZOMBIE) {
                *zombie_out = child;
                return;
            }
            *has_live_out = true;
        }
        cur_slot = child->next_sibling;
        steps++;
    }
    if (cur_slot != PROC_NO_IDX) {
        PANIC("PCB sibling list cycle during wait (pid %u)", (unsigned int)parent->pid);
    }
}

static int32_t reap_matched_zombie(struct pcb *zombie, const struct uspace *space,
                                   uintptr_t user_status, int *kstatus_out)
{
    const int32_t child_pid = (int32_t)zombie->pid;
    const int32_t child_status = zombie->exit_status;

    /* Copy exit status BEFORE proc_free() so copy failure never loses the zombie. */
    if (user_status != 0U) {
        const int32_t rc = copy_to_user(space, user_status,
                                        &child_status, sizeof(child_status));
        if (rc != 0) {
            return rc;
        }
    }
    if (kstatus_out != NULL) {
        *kstatus_out = (int)child_status;
    }

    proc_free(zombie);
    return child_pid;
}

int32_t proc_wait_impl(int32_t pid, const struct uspace *space, uintptr_t user_status,
                       int *kstatus_out, int options)
{
    const int32_t val_rc = validate_wait_request(pid, space, user_status, options);
    if (val_rc != 0) {
        return val_rc;
    }

    const uint32_t irq_flags = hal_irq_save();
    for (;;) {
        struct pcb *const parent = proc_current();
        if ((parent == NULL) || (parent->magic != PCB_MAGIC) ||
            (parent->pid == 0U) || (parent->slot == 0U) ||
            (parent->state != (uint32_t)PROC_RUNNING)) {
            hal_irq_restore(irq_flags);
            return -EPERM;
        }

        struct pcb *zombie = NULL;
        bool has_live = false;
        scan_direct_children(parent, pid, &zombie, &has_live);

        if (zombie != NULL) {
            const int32_t res = reap_matched_zombie(zombie, space, user_status, kstatus_out);
            hal_irq_restore(irq_flags);
            return res;
        }
        if (!has_live) {
            hal_irq_restore(irq_flags);
            return -ECHILD;
        }
        if ((options & WNOHANG) != 0) {
            hal_irq_restore(irq_flags);
            return 0;
        }

        proc_wait_block(parent, pid);
    }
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
