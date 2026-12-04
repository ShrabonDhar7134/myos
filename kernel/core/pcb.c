/*
 * MyOS Process Control Block (PCB), Process Table & State Machine (Experiments 6 + 7)
 *
 * Implements the static 16-slot process table (ADR-016), kernel PID 0 (ADR-017),
 * table-driven state machine with invariants I1..I6 and 32-entry trace ring
 * buffer (ADR-018), monotonic PID allocation, per-process 1 MiB memory slots,
 * 8 KiB kernel stack canary checking, and sanitized proc_info export.
 */

#include "core/pcb.h"
#include "arch/hal.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "ipc/ipc.h"
#include "mm/aspace.h"
#include "mm/paging.h"
#include "resource/banker.h"
#include "sync/sync.h"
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

static struct proc_trace_entry s_trace_ring[PROC_TRACE_CAP];
static uint32_t s_trace_next_seq = 1U;
static uint32_t s_trace_write_idx = 0U;
static uint32_t s_trace_total = 0U;

/*
 * Specification transition table next_state[state][event] (-1 = illegal).
 * Indexed by [enum proc_state][enum proc_event].
 */
static const int32_t s_next_state[PROC_STATE_COUNT][PROC_EVENT_COUNT] = {
    /*               ALLOC               ADMIT                DISPATCH              PREEMPT             BLOCK                WAKE                EXIT                 KILL                 REAP                 ABORT */
    [PROC_UNUSED]  = { (int32_t)PROC_NEW, -1,                  -1,                   -1,                 -1,                  -1,                 -1,                  -1,                  -1,                  -1 },
    [PROC_NEW]     = { -1,                (int32_t)PROC_READY, -1,                   -1,                 -1,                  -1,                 -1,                  -1,                  -1,                  (int32_t)PROC_UNUSED },
    [PROC_READY]   = { -1,                -1,                  (int32_t)PROC_RUNNING,-1,                 -1,                  -1,                 -1,                  (int32_t)PROC_ZOMBIE,-1,                  -1 },
    [PROC_RUNNING] = { -1,                -1,                  -1,                   (int32_t)PROC_READY,(int32_t)PROC_BLOCKED,-1,                 (int32_t)PROC_ZOMBIE,(int32_t)PROC_ZOMBIE,-1,                  -1 },
    [PROC_BLOCKED] = { -1,                -1,                  -1,                   -1,                 -1,                  (int32_t)PROC_READY,-1,                  (int32_t)PROC_ZOMBIE,-1,                  -1 },
    [PROC_ZOMBIE]  = { -1,                -1,                  -1,                   -1,                 -1,                  -1,                 -1,                  -1,                  (int32_t)PROC_UNUSED,-1 }
};

static bool pcb_kernel_aspace_empty(const struct proc_aspace *as)
{
    return !as->valid && (as->pd_pa == 0U) && (as->user_pt_pa == 0U) &&
           (as->user_base == 0U) && (as->user_size == 0U) &&
           (as->entry_offset == 0U) && (as->initial_user_esp == 0U) &&
           (as->mapped_pages == 0U) && (as->owner_slot == 0U);
}

static bool pcb_aspace_consistent(const struct pcb *p)
{
    return p->aspace.valid &&
           (p->slot > 0U) && (p->slot < MAX_PROCS) &&
           (p->aspace.owner_slot == (uint8_t)p->slot) &&
           (p->aspace.pd_pa != 0U) && paddr_is_aligned(p->aspace.pd_pa) &&
           (p->aspace.user_pt_pa != 0U) && paddr_is_aligned(p->aspace.user_pt_pa) &&
           (p->aspace.user_base == ASPACE_USER_BASE) &&
           (p->aspace.user_size == ASPACE_USER_SIZE) &&
           (p->aspace.mapped_pages == ASPACE_USER_PT_PAGES);
}

static bool proc_transition_legal(uint32_t from, enum proc_event ev)
{
    const uint32_t ev_u = (uint32_t)ev;
    return (from < PROC_STATE_COUNT) &&
           (ev_u < PROC_EVENT_COUNT) &&
           (s_next_state[from][ev_u] >= 0);
}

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
    uint32_t steps = 0U;
    while (p->first_child != PROC_NO_IDX) {
        if (steps >= MAX_PROCS) {
            PANIC("PCB child list cycle during reparent (pid %u)",
                  (unsigned int)p->pid);
        }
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
        steps++;
    }
}

static void record_trace(uint32_t pid, uint32_t from, uint32_t to, uint32_t ev)
{
    struct proc_trace_entry *const ent = &s_trace_ring[s_trace_write_idx];
    ent->seq = s_trace_next_seq;
    ent->pid = pid;
    ent->from = from;
    ent->to = to;
    ent->event = ev;

    if (s_trace_next_seq < UINT32_MAX) {
        s_trace_next_seq++;
    }
    s_trace_write_idx = (s_trace_write_idx + 1U) % PROC_TRACE_CAP;
    s_trace_total++;
}

void proc_check_invariants(void)
{
    if (!s_proc_initialized) {
        PANIC("proc_check_invariants before proc_init");
    }
    if ((s_current_slot < 0) || (s_current_slot >= (int32_t)MAX_PROCS)) {
        PANIC("current slot out of range (%d)", (int)s_current_slot);
    }

    const struct pcb *const kernel = &proc_table[0];
    if ((kernel->magic != PCB_MAGIC) || (kernel->pid != 0U) ||
        (kernel->state != (uint32_t)PROC_RUNNING) ||
        (kernel->wait_reason != (uint32_t)PROC_WAIT_NONE) ||
        !pcb_kernel_aspace_empty(&kernel->aspace)) {
        PANIC("kernel PCB (pid 0) corrupted");
    }

    uint32_t running_count = 0U;
    const struct pcb *running_proc = NULL;

    /* I5: UNUSED slots have magic == 0 and a zeroed PCB. */
    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        const struct pcb *const p = &proc_table[i];
        if (p->state == (uint32_t)PROC_UNUSED) {
            if (p->magic != 0U) {
                PANIC("invariant I5 violated: UNUSED slot %u has magic 0x%08x",
                      (unsigned int)i, (unsigned int)p->magic);
            }
            const uint8_t *const raw = (const uint8_t *)p;
            for (size_t b = 0U; b < sizeof(*p); b++) {
                if (raw[b] != 0U) {
                    PANIC("invariant I5 violated: UNUSED slot %u is not zeroed",
                          (unsigned int)i);
                }
            }
            continue;
        }

        if (p->magic != PCB_MAGIC) {
            PANIC("PCB magic corruption in slot %u (magic=0x%08x)",
                  (unsigned int)i, (unsigned int)p->magic);
        }
        if ((p->slot != i) || (p->state >= PROC_STATE_COUNT)) {
            PANIC("PCB metadata corruption in slot %u", (unsigned int)i);
        }

        if ((i > 0U) && p->aspace.valid && !pcb_aspace_consistent(p)) {
            PANIC("PCB pid %u has inconsistent proc_aspace", (unsigned int)p->pid);
        }

        if ((i > 0U) && (p->state == (uint32_t)PROC_RUNNING)) {
            running_count++;
            running_proc = p;
        }
    }

    /* I4: a ZOMBIE is never current. */
    const struct pcb *const cur = &proc_table[s_current_slot];
    if (cur->state == (uint32_t)PROC_ZOMBIE) {
        PANIC("invariant I4 violated: ZOMBIE process is current (pid %u)",
              (unsigned int)cur->pid);
    }

    /* I1: at most one process with pid >= 1 is RUNNING. */
    if (running_count > 1U) {
        PANIC("invariant I1 violated: %u processes with pid >= 1 are RUNNING",
              (unsigned int)running_count);
    }

    /*
     * I2: if a pid >= 1 process is RUNNING then proc_current() is that process,
     * otherwise proc_current() is the kernel (pid 0).
     */
    if (running_proc != NULL) {
        if (s_current_slot != (int32_t)running_proc->slot) {
            PANIC("invariant I2 violated: RUNNING pid %u is not current (cur pid %u)",
                  (unsigned int)running_proc->pid, (unsigned int)cur->pid);
        }
    } else if (s_current_slot != 0) {
        PANIC("invariant I2 violated: no pid >= 1 RUNNING, but current is pid %u",
              (unsigned int)cur->pid);
    }

    /*
     * I3 & I6: wait_reason / wake_tick consistency on all live slots, and valid
     * live parent index for every live pid >= 1 process (pid 0 excluded per ADR-018).
     */
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        const struct pcb *const p = &proc_table[i];
        if (p->state == (uint32_t)PROC_UNUSED) {
            continue;
        }
        if (p->pid == 0U) {
            PANIC("live user slot %u has pid 0", (unsigned int)i);
        }

        if (p->state == (uint32_t)PROC_BLOCKED) {
            if (p->wait_reason == (uint32_t)PROC_WAIT_NONE) {
                PANIC("invariant I3 violated: BLOCKED pid %u has wait_reason NONE",
                      (unsigned int)p->pid);
            }
            if (p->wait_reason > (uint32_t)PROC_WAIT_BANKER) {
                PANIC("invariant I3 violated: BLOCKED pid %u has unknown wait_reason %u",
                      (unsigned int)p->pid, (unsigned int)p->wait_reason);
            }
            if ((p->wait_reason == (uint32_t)PROC_WAIT_SLEEP) && (p->wake_tick == 0U)) {
                PANIC("invariant I3 violated: SLEEP pid %u has wake_tick 0",
                      (unsigned int)p->pid);
            }
            if ((p->wait_reason == (uint32_t)PROC_WAIT_CHILD) &&
                (p->wait_pid != -1) && (p->wait_pid <= 0)) {
                PANIC("invariant I3 violated: WAIT_CHILD pid %u has invalid wait_pid %d",
                      (unsigned int)p->pid, (int)p->wait_pid);
            }
            if (((p->wait_reason == (uint32_t)PROC_WAIT_IPC_SEND) ||
                 (p->wait_reason == (uint32_t)PROC_WAIT_IPC_RECV) ||
                 (p->wait_reason == (uint32_t)PROC_WAIT_MUTEX) ||
                 (p->wait_reason == (uint32_t)PROC_WAIT_SEM) ||
                 (p->wait_reason == (uint32_t)PROC_WAIT_BANKER)) &&
                (p->wait_pid != 0)) {
                PANIC("invariant I3 violated: wait_reason %u pid %u has wait_pid %d",
                      (unsigned int)p->wait_reason,
                      (unsigned int)p->pid,
                      (int)p->wait_pid);
            }
        } else if ((p->wait_reason != (uint32_t)PROC_WAIT_NONE) || (p->wait_pid != 0)) {
            PANIC("invariant I3 violated: non-BLOCKED pid %u has wait_reason %u wait_pid %d",
                  (unsigned int)p->pid, (unsigned int)p->wait_reason, (int)p->wait_pid);
        }

        if ((p->parent < 0) || (p->parent >= (int32_t)MAX_PROCS) ||
            (p->parent == (int32_t)i) ||
            (proc_table[p->parent].state == (uint32_t)PROC_UNUSED) ||
            (proc_table[p->parent].magic != PCB_MAGIC)) {
            PANIC("invariant I6 violated: live pid %u has invalid parent slot %d",
                  (unsigned int)p->pid, (int)p->parent);
        }
    }
}

static int proc_apply_event_one(struct pcb *p, enum proc_event ev)
{
    if (!s_proc_initialized) {
        PANIC("proc_apply_event before proc_init");
    }
    if (p == NULL) {
        PANIC("NULL PCB pointer");
    }
    if ((p->slot >= MAX_PROCS) || (p != &proc_table[p->slot])) {
        PANIC("PCB slot corruption (slot=%u)", (unsigned int)p->slot);
    }
    if (p->slot == 0U) {
        PANIC("illegal event %s in state %s (pid %u)",
              proc_event_name((uint32_t)ev),
              proc_state_name(p->state),
              (unsigned int)p->pid);
    }

    const uint32_t from = p->state;
    if (from >= PROC_STATE_COUNT) {
        PANIC("PCB invalid state (pid=%u state=%u)",
              (unsigned int)p->pid, (unsigned int)from);
    }
    if (from != (uint32_t)PROC_UNUSED) {
        pcb_validate(p);
    }

    const uint32_t ev_u = (uint32_t)ev;
    if (ev_u >= PROC_EVENT_COUNT) {
        PANIC("illegal event %s in state %s (pid %u)",
              proc_event_name(ev_u),
              proc_state_name(from),
              (unsigned int)p->pid);
    }

    const int32_t next = s_next_state[from][ev_u];
    if (next < 0) {
        PANIC("illegal event %s in state %s (pid %u)",
              proc_event_name(ev_u),
              proc_state_name(from),
              (unsigned int)p->pid);
    }

    const uint32_t pid = p->pid;
    const uint32_t to = (uint32_t)next;

    if (to == (uint32_t)PROC_UNUSED) {
        const uint32_t dead_slot = p->slot;
        if ((int32_t)p->slot == s_current_slot) {
            s_current_slot = 0;
        }
        ipc_on_proc_exit(dead_slot, pid);
        sync_on_proc_exit(dead_slot, pid);
        banker_on_proc_exit(dead_slot, pid);
        unlink_child(p);
        reparent_children_to_kernel(p);
        /*
         * Wipe the PCB struct (clearing state to PROC_UNUSED and magic to 0).
         * The 8 KiB kernel stack region is intentionally NOT zeroed here:
         * kernel stacks are never exposed to user space, and the next ring-3
         * trap overwrites stack frames while write_kstack_canary() re-arms the
         * bottom word on next proc_alloc().
         */
        (void)kmemset(p, (struct kmem_fill){.byte = 0U, .len = sizeof(*p)});
    } else {
        if ((from == (uint32_t)PROC_BLOCKED) && (to != (uint32_t)PROC_BLOCKED)) {
            p->wait_reason = (uint32_t)PROC_WAIT_NONE;
            p->wake_tick = 0U;
            p->wait_pid = 0;
        }
        if ((from == (uint32_t)PROC_RUNNING) && (to != (uint32_t)PROC_RUNNING)) {
            if ((int32_t)p->slot == s_current_slot) {
                s_current_slot = 0;
            }
        }
        if (to == (uint32_t)PROC_RUNNING) {
            s_current_slot = (int32_t)p->slot;
        }
        p->state = to;
        if (to == (uint32_t)PROC_ZOMBIE) {
            ipc_on_proc_exit(p->slot, pid);
            sync_on_proc_exit(p->slot, pid);
            banker_on_proc_exit(p->slot, pid);
            reparent_children_to_kernel(p);
        }
    }

    record_trace(pid, from, to, ev_u);
    proc_check_invariants();
    return next;
}

static void wake_waiting_parent(const struct pcb *child)
{
    if ((child->parent <= 0) || (child->parent >= (int32_t)MAX_PROCS)) {
        return;
    }
    struct pcb *const parent = &proc_table[child->parent];
    if ((parent->state == (uint32_t)PROC_BLOCKED) &&
        (parent->wait_reason == (uint32_t)PROC_WAIT_CHILD) &&
        ((parent->wait_pid == -1) || (parent->wait_pid == (int32_t)child->pid))) {
        (void)proc_apply_event_one(parent, PROC_EV_WAKE);
    }
}

int proc_apply_event(struct pcb *p, enum proc_event ev)
{
    const int next = proc_apply_event_one(p, ev);
    if (next == (int)PROC_ZOMBIE) {
        wake_waiting_parent(p);
    }
    return next;
}

void proc_init(void)
{
    (void)kmemset(proc_table, (struct kmem_fill){.byte = 0U, .len = sizeof(proc_table)});
    (void)kmemset(s_trace_ring, (struct kmem_fill){.byte = 0U, .len = sizeof(s_trace_ring)});
    s_next_pid = 1U;
    s_created_count = 0U;
    s_current_slot = 0;
    s_trace_next_seq = 1U;
    s_trace_write_idx = 0U;
    s_trace_total = 0U;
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
    k->aspace = (struct proc_aspace){0};
    k->ctx = NULL;
    k->kstack_base = (uintptr_t)kernel_stack_bottom;
    k->kstack_top = (uintptr_t)kernel_stack_top;
    write_kstack_canary(k->kstack_base);
    k->created_tick = pit_ticks();
    k->cpu_ticks = 0U;
    k->priority = 0U;
    k->time_slice = 0U;
    k->wake_tick = 0U;
    k->wait_reason = (uint32_t)PROC_WAIT_NONE;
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
    /* Never exceed INT32_MAX (signed pid_t ABI) or wrap past UINT32_MAX (0 = kernel). */
    if ((s_next_pid == 0U) || (s_next_pid > (uint32_t)INT32_MAX)) {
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
    s_next_pid = (s_next_pid >= (uint32_t)INT32_MAX) ? 0U : (s_next_pid + 1U);
    s_created_count++;

    struct pcb *const p = &proc_table[free_slot];
    (void)kmemset(p, (struct kmem_fill){.byte = 0U, .len = sizeof(*p)});

    p->magic = PCB_MAGIC;
    p->pid = pid;
    p->ppid = ppid;
    copy_name_padded(p->name, name);
    p->exit_status = 0;
    p->caps = CAP_NONE;
    p->slot = free_slot;
    p->aspace = (struct proc_aspace){
        .entry_offset = USER_CODE_OFFSET,
        .initial_user_esp = USER_STACK_TOP
    };
    p->ctx = NULL;
    p->kstack_base = (uintptr_t)&proc_kstacks[free_slot][0];
    p->kstack_top = (uintptr_t)&proc_kstacks[free_slot][KSTACK_SIZE];
    write_kstack_canary(p->kstack_base);
    p->created_tick = pit_ticks();
    p->cpu_ticks = 0U;
    p->priority = 0U;
    p->time_slice = SCHED_QUANTUM_TICKS;
    p->wake_tick = 0U;
    p->wait_reason = (uint32_t)PROC_WAIT_NONE;
    p->wait_pid = 0;
    p->parent = PROC_NO_IDX;
    p->first_child = PROC_NO_IDX;
    p->next_sibling = PROC_NO_IDX;

    link_child(parent, p);
    (void)proc_apply_event(p, PROC_EV_ALLOC);
    return p;
}

void proc_set_name(struct pcb *p, const char *name)
{
    pcb_validate(p);
    if (name != NULL) {
        copy_name_padded(p->name, name);
    }
}

void proc_free(struct pcb *p)
{
    pcb_validate(p);

    if (p->slot == 0U) {
        PANIC("Cannot free kernel PCB");
    }

    const enum proc_event ev =
        (p->state == (uint32_t)PROC_NEW) ? PROC_EV_ABORT : PROC_EV_REAP;

    /* Non-mutating lifecycle preflight before touching address-space state. */
    if (!proc_transition_legal(p->state, ev)) {
        /* Guaranteed to panic in proc_apply_event_one() without mutating state. */
        (void)proc_apply_event(p, ev);
        return;
    }
    if ((int32_t)p->slot == s_current_slot) {
        PANIC("Cannot free current PCB (pid=%u)", (unsigned int)p->pid);
    }
    proc_check_canary(p);

    if (p->aspace.valid) {
        if (!pcb_aspace_consistent(p)) {
            PANIC("proc_free: inconsistent proc_aspace (pid=%u slot=%u)",
                  (unsigned int)p->pid, (unsigned int)p->slot);
        }
        struct paging_ops ops;
        const int ops_rc = paging_default_ops(&ops);
        if (ops_rc != 0) {
            PANIC("proc_free: paging_default_ops failed (pid=%u rc=%d)",
                  (unsigned int)p->pid, ops_rc);
        }
        const int as_rc = aspace_destroy(&p->aspace, paging_kernel_pd_phys(), &ops);
        if (as_rc != 0) {
            PANIC("proc_free: aspace_destroy failed (pid=%u slot=%u rc=%d)",
                  (unsigned int)p->pid, (unsigned int)p->slot, as_rc);
        }
    }

    (void)proc_apply_event(p, ev);
}

void proc_block_current(struct pcb *p, enum proc_wait_reason reason, int32_t wait_pid)
{
    pcb_validate(p);
    if ((p->slot == 0U) || (p->pid == 0U) ||
        (p != proc_current()) || (p->state != (uint32_t)PROC_RUNNING)) {
        PANIC("proc_block_current requires current RUNNING user process");
    }

    if (reason == PROC_WAIT_SLEEP) {
        if ((p->wake_tick == 0U) || (wait_pid != 0)) {
            PANIC("proc_block_current invalid SLEEP metadata (wake=%u wait_pid=%d)",
                  (unsigned int)p->wake_tick, (int)wait_pid);
        }
    } else if (reason == PROC_WAIT_CHILD) {
        if ((wait_pid != -1) && (wait_pid <= 0)) {
            PANIC("proc_block_current invalid CHILD wait_pid (%d)", (int)wait_pid);
        }
    } else if ((reason == PROC_WAIT_IPC_SEND) || (reason == PROC_WAIT_IPC_RECV) ||
               (reason == PROC_WAIT_MUTEX) || (reason == PROC_WAIT_SEM) ||
               (reason == PROC_WAIT_BANKER)) {
        if (wait_pid != 0) {
            PANIC("proc_block_current non-child wait_reason %u requires wait_pid 0",
                  (unsigned int)reason);
        }
    } else {
        PANIC("proc_block_current invalid wait_reason (%u)", (unsigned int)reason);
    }

    p->wait_reason = (uint32_t)reason;
    p->wait_pid = wait_pid;
    (void)proc_apply_event(p, PROC_EV_BLOCK);
    sched();
}

void proc_wait_block(struct pcb *p, int32_t target_pid)
{
    proc_block_current(p, PROC_WAIT_CHILD, target_pid);
}

void proc_ipc_block(struct pcb *p, enum proc_wait_reason reason)
{
    pcb_validate(p);
    if ((reason != PROC_WAIT_IPC_SEND) && (reason != PROC_WAIT_IPC_RECV)) {
        PANIC("proc_ipc_block invalid wait_reason (%u)", (unsigned int)reason);
    }
    proc_block_current(p, reason, 0);
}

__attribute__((noreturn)) void proc_exit_current(int status)
{
    hal_irq_disable();
    struct pcb *const p = proc_current();
    if ((p == NULL) || (p->pid == 0U) || (p->state != (uint32_t)PROC_RUNNING)) {
        PANIC("proc_exit_current called without RUNNING user process");
    }

    p->exit_status = (int32_t)status;
    const enum proc_event ev =
        (status < USER_STATUS_FAULT_BASE) ? PROC_EV_EXIT : PROC_EV_KILL;
    (void)proc_apply_event(p, ev);
    sched();
    hal_halt();
}

void proc_wake_expired(void)
{
    if (!s_proc_initialized) {
        return;
    }

    const uint32_t now = pit_ticks();
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        struct pcb *const p = &proc_table[i];
        if ((p->state == (uint32_t)PROC_UNUSED) && (p->magic == 0U)) {
            continue;
        }
        pcb_validate(p);
        if ((p->state == (uint32_t)PROC_BLOCKED) &&
            (p->wait_reason == (uint32_t)PROC_WAIT_SLEEP)) {
            if (ticks_after(now, p->wake_tick) || (now == p->wake_tick)) {
                (void)proc_apply_event(p, PROC_EV_WAKE);
            }
        }
    }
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

const struct pcb *proc_table_raw(void)
{
    if (!s_proc_initialized) {
        PANIC("proc_table_raw before proc_init");
    }
    return proc_table;
}

struct pcb *proc_slot(uint32_t slot)
{
    if (!s_proc_initialized) {
        PANIC("proc_slot before proc_init");
    }
    if (slot >= MAX_PROCS) {
        PANIC("proc_slot out of range (%u)", (unsigned int)slot);
    }
    return &proc_table[slot];
}

uint32_t proc_user_base(const struct pcb *p)
{
    pcb_validate(p);
    if (p->slot == 0U) {
        if (!pcb_kernel_aspace_empty(&p->aspace)) {
            PANIC("kernel PCB (pid 0) has non-empty proc_aspace");
        }
        return 0U;
    }
    if (p->aspace.valid) {
        if (!pcb_aspace_consistent(p)) {
            PANIC("PCB pid %u has inconsistent proc_aspace", (unsigned int)p->pid);
        }
        return p->aspace.user_base;
    }
    return USER_BASE + ((p->slot - 1U) * USER_SIZE);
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
    if ((cur->pid != 0U) && (cur->state == (uint32_t)PROC_RUNNING)) {
        cur->cpu_ticks++;
    }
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

uint32_t proc_trace_count(void)
{
    return (s_trace_total < PROC_TRACE_CAP) ? s_trace_total : PROC_TRACE_CAP;
}

void proc_trace_dump_pid(uint32_t pid)
{
    if (!s_proc_initialized) {
        PANIC("proc_trace_dump_pid before proc_init");
    }

    const uint32_t count = proc_trace_count();
    const uint32_t start = (s_trace_total <= PROC_TRACE_CAP) ? 0U : s_trace_write_idx;

    for (uint32_t k = 0U; k < count; k++) {
        const uint32_t idx = (start + k) % PROC_TRACE_CAP;
        const struct proc_trace_entry *const e = &s_trace_ring[idx];
        if (e->pid != pid) {
            continue;
        }
        kprintf("#%u pid=%u %s -> %s (%s)\n",
                (unsigned int)e->seq,
                (unsigned int)e->pid,
                proc_state_name(e->from),
                proc_state_name(e->to),
                proc_event_name(e->event));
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

#ifdef TEST_BUILD
void proc_test_force_state(struct pcb *p, enum proc_state state)
{
    if (!s_proc_initialized || (p == NULL) || (p->slot >= MAX_PROCS) ||
        (p != &proc_table[p->slot])) {
        PANIC("proc_test_force_state invalid pcb");
    }
    p->state = (uint32_t)state;
}

void proc_test_set_next_pid(uint32_t next_pid)
{
    if (!s_proc_initialized) {
        PANIC("proc_test_set_next_pid before proc_init");
    }
    s_next_pid = next_pid;
}
#endif
