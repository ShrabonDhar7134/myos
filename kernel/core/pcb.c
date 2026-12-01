/*
 * MyOS Process Control Block (PCB) & Process Table Implementation (Experiment 6)
 *
 * Implements the static 16-slot process table (ADR-016), kernel PID 0 (ADR-017),
 * index-based parent/child linkage, monotonic PID allocation, per-process 1 MiB
 * memory slot assignment, 8 KiB kernel stack canary checking, and sanitized
 * proc_info export.
 */

#include "core/pcb.h"
#include "kprintf.h"
#include "ksafe.h"
#include "kstring.h"
#include "panic.h"
#include "pit.h"
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern uint8_t kernel_stack_bottom[];
extern uint8_t kernel_stack_top[];

static struct pcb proc_table[MAX_PROCS];
static uint8_t proc_kstacks[MAX_PROCS][KSTACK_SIZE] __attribute__((aligned(16)));

static uint32_t s_next_pid = 1U;
static uint32_t s_created_count = 0U;
static int32_t s_current_slot = 0;
static bool s_proc_initialized = false;

static void pcb_validate(const struct pcb *p)
{
    if (!s_proc_initialized) {
        PANIC("proc subsystem not initialized");
    }
    if (p == NULL) {
        PANIC("NULL PCB pointer");
    }
    if (p->magic != PCB_MAGIC) {
        PANIC("PCB magic corruption (magic=0x%08x)", (unsigned int)p->magic);
    }
    if ((p->slot >= MAX_PROCS) || (p != &proc_table[p->slot])) {
        PANIC("PCB slot corruption (slot=%u)", (unsigned int)p->slot);
    }
    if ((p->state == (uint32_t)PROC_UNUSED) || (p->state >= PROC_STATE_COUNT)) {
        PANIC("PCB invalid state (pid=%u state=%u)",
              (unsigned int)p->pid, (unsigned int)p->state);
    }
}

static void write_kstack_canary(uintptr_t kstack_base)
{
    volatile uint32_t *const word = (volatile uint32_t *)kstack_base;
    *word = KSTACK_CANARY;
}

static void copy_name_padded(char dst[PROC_NAME_LEN], const char *src)
{
    (void)kmemset(dst, (struct kmem_fill){.byte = 0U, .len = PROC_NAME_LEN});
    if (src == NULL) {
        return;
    }
    const size_t len = kstrnlen(src, PROC_NAME_LEN - 1U);
    if (len > 0U) {
        (void)kmemcpy_checked(dst, PROC_NAME_LEN - 1U, src, len);
    }
}

static void link_child(struct pcb *parent, struct pcb *child)
{
    child->parent = (int32_t)parent->slot;
    child->next_sibling = PROC_NO_IDX;

    if (parent->first_child == PROC_NO_IDX) {
        parent->first_child = (int32_t)child->slot;
        return;
    }

    int32_t sib = parent->first_child;
    uint32_t steps = 0U;
    while ((sib >= 0) && (sib < (int32_t)MAX_PROCS) && (steps < MAX_PROCS)) {
        pcb_validate(&proc_table[sib]);
        if (proc_table[sib].next_sibling == PROC_NO_IDX) {
            proc_table[sib].next_sibling = (int32_t)child->slot;
            return;
        }
        sib = proc_table[sib].next_sibling;
        steps++;
    }
    PANIC("PCB sibling list cycle or corruption");
}

static void unlink_child(struct pcb *child)
{
    if (child->parent == PROC_NO_IDX) {
        return;
    }
    if ((child->parent < 0) || (child->parent >= (int32_t)MAX_PROCS)) {
        PANIC("PCB parent index out of range (%d)", (int)child->parent);
    }

    struct pcb *const parent = &proc_table[child->parent];
    pcb_validate(parent);

    const int32_t target = (int32_t)child->slot;
    int32_t prev = PROC_NO_IDX;
    int32_t cur = parent->first_child;
    uint32_t steps = 0U;

    while ((cur >= 0) && (cur < (int32_t)MAX_PROCS) && (steps < MAX_PROCS)) {
        pcb_validate(&proc_table[cur]);
        if (cur == target) {
            if (prev == PROC_NO_IDX) {
                parent->first_child = child->next_sibling;
            } else {
                proc_table[prev].next_sibling = child->next_sibling;
            }
            child->parent = PROC_NO_IDX;
            child->next_sibling = PROC_NO_IDX;
            return;
        }
        prev = cur;
        cur = proc_table[cur].next_sibling;
        steps++;
    }
    PANIC("PCB child not linked in parent (pid=%u)", (unsigned int)child->pid);
}

static void reparent_children_to_kernel(struct pcb *p)
{
    struct pcb *const kernel = &proc_table[0];
    while (p->first_child != PROC_NO_IDX) {
        const int32_t cidx = p->first_child;
        if ((cidx <= 0) || (cidx >= (int32_t)MAX_PROCS)) {
            PANIC("PCB child index out of range (%d)", (int)cidx);
        }
        struct pcb *const child = &proc_table[cidx];
        pcb_validate(child);
        p->first_child = child->next_sibling;
        child->next_sibling = PROC_NO_IDX;
        child->ppid = 0U;
        link_child(kernel, child);
    }
}

void proc_init(void)
{
    (void)kmemset(proc_table, (struct kmem_fill){.byte = 0U, .len = sizeof(proc_table)});
    s_next_pid = 1U;
    s_created_count = 0U;
    s_current_slot = 0;
    s_proc_initialized = true;

    struct pcb *const k = &proc_table[0];
    k->magic = PCB_MAGIC;
    k->pid = 0U;
    k->ppid = 0U;
    k->state = (uint32_t)PROC_RUNNING;
    copy_name_padded(k->name, "kernel");
    k->exit_status = 0;
    k->caps = CAP_NONE;
    k->slot = 0U;
    k->aspace = (struct aspace){0U, 0U, 0U, 0U};
    k->cpu_ctx = (struct cpu_ctx){0U};
    k->kstack_base = (uintptr_t)kernel_stack_bottom;
    k->kstack_top = (uintptr_t)kernel_stack_top;
    write_kstack_canary(k->kstack_base);
    k->created_tick = pit_ticks();
    k->cpu_ticks = 0U;
    k->priority = 0U;
    k->time_slice = 0U;
    k->wait_pid = 0;
    k->parent = PROC_NO_IDX;
    k->first_child = PROC_NO_IDX;
    k->next_sibling = PROC_NO_IDX;
}

struct pcb *proc_alloc(const char *name, uint32_t ppid)
{
    if (!s_proc_initialized) {
        PANIC("proc_alloc before proc_init");
    }
    if (name == NULL) {
        return NULL;
    }
    /* Never wrap the 32-bit PID counter past UINT32_MAX (0 is reserved for kernel). */
    if (s_next_pid == 0U) {
        return NULL;
    }

    struct pcb *const parent = proc_find(ppid);
    if (parent == NULL) {
        return NULL;
    }

    uint32_t free_slot = MAX_PROCS;
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        if ((proc_table[i].state == (uint32_t)PROC_UNUSED) && (proc_table[i].magic == 0U)) {
            free_slot = i;
            break;
        }
        if (proc_table[i].magic != PCB_MAGIC) {
            PANIC("PCB magic corruption in slot %u", (unsigned int)i);
        }
    }
    if (free_slot >= MAX_PROCS) {
        return NULL;
    }

    const uint32_t pid = s_next_pid;
    s_next_pid = (s_next_pid == UINT32_MAX) ? 0U : (s_next_pid + 1U);
    s_created_count++;

    struct pcb *const p = &proc_table[free_slot];
    (void)kmemset(p, (struct kmem_fill){.byte = 0U, .len = sizeof(*p)});

    p->magic = PCB_MAGIC;
    p->pid = pid;
    p->ppid = ppid;
    p->state = (uint32_t)PROC_NEW;
    copy_name_padded(p->name, name);
    p->exit_status = 0;
    p->caps = CAP_NONE;
    p->slot = free_slot;
    p->aspace = (struct aspace){
        .base = USER_BASE + ((free_slot - 1U) * USER_SIZE),
        .size = USER_SIZE,
        .entry_offset = USER_CODE_OFFSET,
        .initial_user_esp = USER_STACK_TOP
    };
    p->cpu_ctx = (struct cpu_ctx){0U};
    p->kstack_base = (uintptr_t)&proc_kstacks[free_slot][0];
    p->kstack_top = (uintptr_t)&proc_kstacks[free_slot][KSTACK_SIZE];
    write_kstack_canary(p->kstack_base);
    p->created_tick = pit_ticks();
    p->cpu_ticks = 0U;
    p->priority = 0U;
    p->time_slice = 0U;
    p->wait_pid = 0;
    p->parent = PROC_NO_IDX;
    p->first_child = PROC_NO_IDX;
    p->next_sibling = PROC_NO_IDX;

    link_child(parent, p);
    return p;
}

void proc_free(struct pcb *p)
{
    pcb_validate(p);

    if (p->slot == 0U) {
        PANIC("Cannot free kernel PCB");
    }
    if ((int32_t)p->slot == s_current_slot) {
        PANIC("Cannot free current PCB (pid=%u)", (unsigned int)p->pid);
    }
    if ((p->state != (uint32_t)PROC_ZOMBIE) && (p->state != (uint32_t)PROC_NEW)) {
        PANIC("proc_free invalid state %u (pid=%u)",
              (unsigned int)p->state, (unsigned int)p->pid);
    }

    proc_check_canary(p);
    unlink_child(p);
    reparent_children_to_kernel(p);

    /*
     * Wipe the PCB struct (clearing magic to 0). The 8 KiB kernel stack region
     * is intentionally NOT zeroed here: kernel stacks are never exposed to user
     * space, and the next ring-3 trap overwrites stack frames while
     * write_kstack_canary() re-arms the bottom word on next proc_alloc().
     */
    (void)kmemset(p, (struct kmem_fill){.byte = 0U, .len = sizeof(*p)});
}

struct pcb *proc_find(uint32_t pid)
{
    if (!s_proc_initialized) {
        PANIC("proc_find before proc_init");
    }

    struct pcb *found = NULL;
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        struct pcb *const p = &proc_table[i];
        if ((p->state == (uint32_t)PROC_UNUSED) && (p->magic == 0U)) {
            continue;
        }
        pcb_validate(p);
        if (p->pid == pid) {
            found = p;
        }
    }
    return found;
}

struct pcb *proc_current(void)
{
    if (!s_proc_initialized) {
        PANIC("proc_current before proc_init");
    }
    if ((s_current_slot < 0) || (s_current_slot >= (int32_t)MAX_PROCS)) {
        PANIC("current slot out of range (%d)", (int)s_current_slot);
    }
    struct pcb *const cur = &proc_table[s_current_slot];
    pcb_validate(cur);
    return cur;
}

void proc_set_current(struct pcb *p)
{
    pcb_validate(p);
    s_current_slot = (int32_t)p->slot;
}

void proc_set_state(struct pcb *p, enum proc_state state)
{
    pcb_validate(p);
    if ((state == PROC_UNUSED) || ((uint32_t)state >= PROC_STATE_COUNT)) {
        PANIC("Invalid process state transition to %u (pid=%u)",
              (unsigned int)state, (unsigned int)p->pid);
    }
    p->state = (uint32_t)state;
}

uint32_t proc_user_base(const struct pcb *p)
{
    pcb_validate(p);
    return p->aspace.base;
}

void proc_check_canary(const struct pcb *p)
{
    pcb_validate(p);
    const volatile uint32_t *const word = (const volatile uint32_t *)p->kstack_base;
    if (*word != KSTACK_CANARY) {
        PANIC("kernel stack overflow detected (pid %u)", (unsigned int)p->pid);
    }
}

void proc_account_tick(void)
{
    if (!s_proc_initialized) {
        return;
    }
    struct pcb *const cur = proc_current();
    cur->cpu_ticks++;
    proc_check_canary(cur);
}

void proc_fill_info(const struct pcb *p, struct proc_info *out)
{
    pcb_validate(p);
    if (out == NULL) {
        return;
    }

    (void)kmemset(out, (struct kmem_fill){.byte = 0U, .len = sizeof(*out)});
    out->pid = p->pid;
    out->ppid = p->ppid;
    out->state = p->state;
    out->reserved0 = 0U;
    out->cpu_ticks = p->cpu_ticks;
    out->created_tick = p->created_tick;

    /* Copy only up to the first NUL so stale bytes past NUL in PCB never leak. */
    const size_t nlen = kstrnlen(p->name, PROC_NAME_LEN - 1U);
    if (nlen > 0U) {
        (void)kmemcpy_checked(out->name, PROC_NAME_LEN - 1U, p->name, nlen);
    }
}

void proc_dump(void)
{
    if (!s_proc_initialized) {
        PANIC("proc_dump before proc_init");
    }

    kprintf("PID  PPID STATE    NAME\n");
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        const struct pcb *const p = &proc_table[i];
        if ((p->state == (uint32_t)PROC_UNUSED) && (p->magic == 0U)) {
            continue;
        }
        pcb_validate(p);
        kprintf("%-4u %-4u %-8s %s\n",
                (unsigned int)p->pid,
                (unsigned int)p->ppid,
                proc_state_name(p->state),
                p->name);
    }
}

uint32_t proc_created_count(void)
{
    return s_created_count;
}

uint32_t proc_next_pid(void)
{
    return s_next_pid;
}
