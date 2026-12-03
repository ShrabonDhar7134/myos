/*
 * MyOS Kernel Banker's Algorithm Resource Manager Implementation (Experiment 12)
 *
 * Maintains Total[3], Available[3], Max[16][3], Allocation[16][3], Need[16][3],
 * and bounded FIFO waiters with explicit BANKER_REQ_GRANTED pre-grant state.
 * All shared state is mutated strictly under IF=0 (ADR-022).
 */

#include "resource/banker.h"
#include "arch/hal.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/waitq.h"
#include "ksafe.h"
#include "kstring.h"
#include "panic.h"
#ifdef TEST_BUILD
#include "uaccess.h"
#endif
#include <myos/errno.h>
#include <myos/procstate.h>
#include <myos/resource.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(BANKER_MAX_PROCS == MAX_PROCS, "BANKER_MAX_PROCS must match MAX_PROCS");

static struct banker_state s_banker;

#ifdef TEST_BUILD
static struct banker_snapshot s_test_snapshot;
static uint32_t s_test_phase = 0U;
#endif

static const uint32_t s_default_totals[BANKER_NUM_RESOURCES] = {
    BANKER_DEFAULT_TOTAL_R0,
    BANKER_DEFAULT_TOTAL_R1,
    BANKER_DEFAULT_TOTAL_R2
};

static struct pcb *validate_banker_caller(void)
{
    struct pcb *const cur = proc_current();
    if ((cur == NULL) || (cur->magic != PCB_MAGIC) ||
        (cur->pid == 0U) || (cur->slot == 0U) ||
        (cur->slot >= MAX_PROCS) ||
        (cur->state != (uint32_t)PROC_RUNNING)) {
        return NULL;
    }
    return cur;
}

static bool vec_is_zero(const uint32_t v[BANKER_NUM_RESOURCES])
{
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        if (v[r] != 0U) {
            return false;
        }
    }
    return true;
}

static bool vec_le(const uint32_t a[BANKER_NUM_RESOURCES],
                   const uint32_t b[BANKER_NUM_RESOURCES])
{
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        if (a[r] > b[r]) {
            return false;
        }
    }
    return true;
}

static void zero_vec(uint32_t v[BANKER_NUM_RESOURCES])
{
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        v[r] = 0U;
    }
}

static void clear_pending_request(struct banker_proc *bp)
{
    bp->req_state = (uint32_t)BANKER_REQ_NONE;
    bp->pending_pid = 0U;
    zero_vec(bp->pending_req);
}

static void clear_banker_proc(struct banker_proc *bp)
{
    bp->registered = false;
    bp->pid = 0U;
    zero_vec(bp->max);
    zero_vec(bp->allocation);
    zero_vec(bp->need);
    clear_pending_request(bp);
}

static void banker_check_invariants_locked(void)
{
    if (!s_banker.initialized || (s_banker.magic != BANKER_MAGIC)) {
        PANIC("banker subsystem corrupted or uninitialized");
    }

    const struct banker_proc *const kslot = &s_banker.procs[0];
    if (kslot->registered || (kslot->pid != 0U) ||
        (kslot->req_state != (uint32_t)BANKER_REQ_NONE) ||
        (kslot->pending_pid != 0U) ||
        !vec_is_zero(kslot->max) || !vec_is_zero(kslot->allocation) ||
        !vec_is_zero(kslot->need) || !vec_is_zero(kslot->pending_req)) {
        PANIC("banker invariant violated: kernel slot 0 participated");
    }

    uint32_t sum_alloc[BANKER_NUM_RESOURCES] = {0U, 0U, 0U};

    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        const struct banker_proc *const bp = &s_banker.procs[i];
        if (!bp->registered) {
            if ((bp->pid != 0U) ||
                (bp->req_state != (uint32_t)BANKER_REQ_NONE) ||
                (bp->pending_pid != 0U) ||
                !vec_is_zero(bp->max) || !vec_is_zero(bp->allocation) ||
                !vec_is_zero(bp->need) || !vec_is_zero(bp->pending_req)) {
                PANIC("banker invariant violated: unregistered slot %u non-zero",
                      (unsigned int)i);
            }
            continue;
        }
        if (bp->pid == 0U) {
            PANIC("banker invariant violated: registered slot %u has pid 0",
                  (unsigned int)i);
        }

        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            uint32_t expected_need = 0U;
            if (bp->max[r] > s_banker.total[r]) {
                PANIC("banker invariant violated: Max > Total");
            }
            if (bp->allocation[r] > bp->max[r]) {
                PANIC("banker invariant violated: Allocation > Max");
            }
            if (ksafe_sub_u32(bp->max[r], bp->allocation[r], &expected_need) ||
                (bp->need[r] != expected_need)) {
                PANIC("banker invariant violated: Need mismatch");
            }
            if (ksafe_add_u32(sum_alloc[r], bp->allocation[r], &sum_alloc[r])) {
                PANIC("banker invariant violated: sum_alloc overflow");
            }
        }
    }

    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        uint32_t conserved = 0U;
        if (ksafe_add_u32(sum_alloc[r], s_banker.available[r], &conserved) ||
            (conserved != s_banker.total[r])) {
            PANIC("banker invariant violated: resource conservation failed");
        }
    }
}

static void reset_state_with_totals(const uint32_t total[BANKER_NUM_RESOURCES])
{
    (void)kmemset(&s_banker, (struct kmem_fill){.byte = 0U, .len = sizeof(s_banker)});
    s_banker.magic = BANKER_MAGIC;
    s_banker.initialized = true;
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        s_banker.total[r] = total[r];
        s_banker.available[r] = total[r];
    }
    kwaitq_init(&s_banker.waiters);
    banker_check_invariants_locked();
}

void banker_init(void)
{
    reset_state_with_totals(s_default_totals);
}

static bool banker_is_safe_locked(uint32_t seq_pids_out[MAX_PROCS],
                                  uint32_t *seq_len_out)
{
    uint32_t work[BANKER_NUM_RESOURCES];
    bool finish[MAX_PROCS];

    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        work[r] = s_banker.available[r];
    }

    finish[0] = true;
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        finish[i] = !s_banker.procs[i].registered;
    }

    uint32_t seq_idx = 0U;
    for (;;) {
        bool progressed = false;
        for (uint32_t i = 1U; i < MAX_PROCS; i++) {
            if (finish[i]) {
                continue;
            }
            const struct banker_proc *const bp = &s_banker.procs[i];
            if (vec_le(bp->need, work)) {
                for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
                    if (ksafe_add_u32(work[r], bp->allocation[r], &work[r])) {
                        PANIC("banker safety work overflow");
                    }
                }
                finish[i] = true;
                if ((seq_pids_out != NULL) && (seq_idx < MAX_PROCS)) {
                    seq_pids_out[seq_idx] = bp->pid;
                }
                seq_idx++;
                progressed = true;
            }
        }
        if (!progressed) {
            break;
        }
    }

    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        if (!finish[i]) {
            if (seq_len_out != NULL) {
                *seq_len_out = 0U;
            }
            return false;
        }
    }

    if (seq_len_out != NULL) {
        *seq_len_out = seq_idx;
    }
    return true;
}

static void apply_allocation_locked(struct banker_proc *bp,
                                    const uint32_t req[BANKER_NUM_RESOURCES])
{
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        if (ksafe_sub_u32(s_banker.available[r], req[r], &s_banker.available[r]) ||
            ksafe_add_u32(bp->allocation[r], req[r], &bp->allocation[r]) ||
            ksafe_sub_u32(bp->need[r], req[r], &bp->need[r])) {
            PANIC("banker allocation arithmetic error");
        }
    }
}

static void rollback_allocation_locked(struct banker_proc *bp,
                                       const uint32_t req[BANKER_NUM_RESOURCES])
{
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        if (ksafe_add_u32(s_banker.available[r], req[r], &s_banker.available[r]) ||
            ksafe_sub_u32(bp->allocation[r], req[r], &bp->allocation[r]) ||
            ksafe_add_u32(bp->need[r], req[r], &bp->need[r])) {
            PANIC("banker rollback arithmetic error");
        }
    }
}

static bool try_allocate_if_safe_locked(struct banker_proc *bp,
                                        const uint32_t req[BANKER_NUM_RESOURCES])
{
    apply_allocation_locked(bp, req);
    if (banker_is_safe_locked(NULL, NULL)) {
        return true;
    }
    rollback_allocation_locked(bp, req);
    return false;
}

static bool waiter_entry_valid(const struct kwaitq_entry *ent,
                               struct pcb **pcb_out,
                               struct banker_proc **bp_out)
{
    if ((ent->slot == 0U) || (ent->slot >= MAX_PROCS) || (ent->pid == 0U)) {
        return false;
    }

    struct pcb *const p = proc_slot(ent->slot);
    struct banker_proc *const bp = &s_banker.procs[ent->slot];

    const bool pcb_ok = (p->state == (uint32_t)PROC_BLOCKED) &&
                        (p->magic == PCB_MAGIC) &&
                        (p->slot == ent->slot) &&
                        (p->pid == ent->pid) &&
                        (p->wait_reason == (uint32_t)PROC_WAIT_BANKER);
    const bool bp_ok = bp->registered &&
                       (bp->pid == ent->pid) &&
                       (bp->req_state == (uint32_t)BANKER_REQ_WAITING) &&
                       (bp->pending_pid == ent->pid) &&
                       vec_le(bp->pending_req, bp->need);
    if (!pcb_ok || !bp_ok) {
        return false;
    }

    *pcb_out = p;
    *bp_out = bp;
    return true;
}

static void banker_retry_waiters_locked(void)
{
    uint32_t idx = 0U;

    while (idx < s_banker.waiters.len) {
        const struct kwaitq_entry ent = s_banker.waiters.entries[idx];
        struct pcb *p = NULL;
        struct banker_proc *bp = NULL;

        if (!waiter_entry_valid(&ent, &p, &bp)) {
            (void)kwaitq_remove(&s_banker.waiters, ent.slot, ent.pid);
            if ((ent.slot > 0U) && (ent.slot < MAX_PROCS) &&
                (s_banker.procs[ent.slot].pending_pid == ent.pid) &&
                (s_banker.procs[ent.slot].req_state == (uint32_t)BANKER_REQ_WAITING)) {
                clear_pending_request(&s_banker.procs[ent.slot]);
            }
            continue;
        }

        if (!vec_le(bp->pending_req, s_banker.available)) {
            idx++;
            continue;
        }

        if (try_allocate_if_safe_locked(bp, bp->pending_req)) {
            bp->req_state = (uint32_t)BANKER_REQ_GRANTED;
            (void)kwaitq_remove(&s_banker.waiters, ent.slot, ent.pid);
            (void)proc_apply_event(p, PROC_EV_WAKE);
            continue;
        }

        idx++;
    }
}

static void banker_cleanup_proc_locked(uint32_t slot, uint32_t pid)
{
    if (!s_banker.initialized || (slot == 0U) || (slot >= MAX_PROCS) || (pid == 0U)) {
        return;
    }
    if (s_banker.magic != BANKER_MAGIC) {
        PANIC("banker state corrupted");
    }

    const bool had_waiter = kwaitq_remove(&s_banker.waiters, slot, pid);
    struct banker_proc *const bp = &s_banker.procs[slot];
    bool had_registration = false;

    if (bp->registered && (bp->pid == pid)) {
        had_registration = true;
        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            if (bp->allocation[r] > 0U) {
                if (ksafe_add_u32(s_banker.available[r], bp->allocation[r],
                                  &s_banker.available[r])) {
                    PANIC("banker cleanup reclaim overflow");
                }
            }
        }
        clear_banker_proc(bp);
    } else if (bp->pending_pid == pid) {
        clear_pending_request(bp);
    }

    banker_check_invariants_locked();
    if ((had_registration || had_waiter) && (s_banker.waiters.len > 0U)) {
        banker_retry_waiters_locked();
        banker_check_invariants_locked();
    }
}

void banker_on_proc_exec(uint32_t slot, uint32_t pid)
{
    const uint32_t irq_flags = hal_irq_save();
    banker_cleanup_proc_locked(slot, pid);
    hal_irq_restore(irq_flags);
}

void banker_on_proc_exit(uint32_t slot, uint32_t pid)
{
    const uint32_t irq_flags = hal_irq_save();
    banker_cleanup_proc_locked(slot, pid);
    hal_irq_restore(irq_flags);
}

int32_t banker_register(const uint32_t max_vec[BANKER_NUM_RESOURCES])
{
    if (max_vec == NULL) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    if (!s_banker.initialized) {
        PANIC("banker_register before banker_init");
    }

    const struct pcb *const self = validate_banker_caller();
    if (self == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    struct banker_proc *const bp = &s_banker.procs[self->slot];
    if (bp->registered) {
        if (bp->pid != self->pid) {
            PANIC("banker stale slot %u registration (old pid %u, new pid %u)",
                  (unsigned int)self->slot, (unsigned int)bp->pid, (unsigned int)self->pid);
        }
        hal_irq_restore(irq_flags);
        return -EBUSY;
    }

    if (!vec_le(max_vec, s_banker.total)) {
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }

    bp->registered = true;
    bp->pid = self->pid;
    clear_pending_request(bp);
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        bp->max[r] = max_vec[r];
        bp->allocation[r] = 0U;
        bp->need[r] = max_vec[r];
    }

    banker_check_invariants_locked();
    hal_irq_restore(irq_flags);
    return 0;
}

static int32_t banker_request_locked(const uint32_t req_vec[BANKER_NUM_RESOURCES],
                                     uint32_t flags)
{
    const struct pcb *const initial = validate_banker_caller();
    if (initial == NULL) {
        return -EPERM;
    }

    const uint32_t caller_pid = initial->pid;
    for (;;) {
        struct pcb *const self = validate_banker_caller();
        if ((self == NULL) || (self->pid != caller_pid)) {
            return -EPERM;
        }

        struct banker_proc *const bp = &s_banker.procs[self->slot];
        if (!bp->registered || (bp->pid != caller_pid)) {
            return -EINVAL;
        }

        if ((bp->req_state == (uint32_t)BANKER_REQ_GRANTED) &&
            (bp->pending_pid == caller_pid)) {
            clear_pending_request(bp);
            (void)kwaitq_remove(&s_banker.waiters, self->slot, self->pid);
            banker_check_invariants_locked();
            return 0;
        }

        if ((bp->req_state == (uint32_t)BANKER_REQ_WAITING) &&
            (bp->pending_pid == caller_pid)) {
            clear_pending_request(bp);
            (void)kwaitq_remove(&s_banker.waiters, self->slot, self->pid);
        }

        if (!vec_le(req_vec, bp->need)) {
            return -EINVAL;
        }
        if (vec_is_zero(req_vec)) {
            return 0;
        }

        if (vec_le(req_vec, s_banker.available)) {
            if (try_allocate_if_safe_locked(bp, req_vec)) {
                banker_check_invariants_locked();
                return 0;
            }
            if ((flags & BANKER_FLAG_BLOCK) == 0U) {
                banker_check_invariants_locked();
                return -EDEADLK;
            }
        } else if ((flags & BANKER_FLAG_BLOCK) == 0U) {
            return -EAGAIN;
        }

        if (bp->req_state != (uint32_t)BANKER_REQ_NONE) {
            return -EBUSY;
        }

        bp->req_state = (uint32_t)BANKER_REQ_WAITING;
        bp->pending_pid = self->pid;
        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            bp->pending_req[r] = req_vec[r];
        }
        if (!kwaitq_push(&s_banker.waiters, self->slot, self->pid)) {
            clear_pending_request(bp);
            return -EINVAL;
        }

        proc_block_current(self, PROC_WAIT_BANKER, 0);
    }
}

int32_t banker_request(const uint32_t req_vec[BANKER_NUM_RESOURCES], uint32_t flags)
{
    if ((req_vec == NULL) || ((flags & ~BANKER_FLAGS_MASK) != 0U)) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    if (!s_banker.initialized) {
        PANIC("banker_request before banker_init");
    }
    const int32_t rc = banker_request_locked(req_vec, flags);
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t banker_release(const uint32_t rel_vec[BANKER_NUM_RESOURCES])
{
    if (rel_vec == NULL) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    if (!s_banker.initialized) {
        PANIC("banker_release before banker_init");
    }

    const struct pcb *const self = validate_banker_caller();
    if (self == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    struct banker_proc *const bp = &s_banker.procs[self->slot];
    if (!bp->registered || (bp->pid != self->pid)) {
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }

    if (!vec_le(rel_vec, bp->allocation)) {
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }

    if (vec_is_zero(rel_vec)) {
        hal_irq_restore(irq_flags);
        return 0;
    }

    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        if (ksafe_sub_u32(bp->allocation[r], rel_vec[r], &bp->allocation[r]) ||
            ksafe_add_u32(bp->need[r], rel_vec[r], &bp->need[r]) ||
            ksafe_add_u32(s_banker.available[r], rel_vec[r], &s_banker.available[r])) {
            PANIC("banker release arithmetic error");
        }
    }

    banker_check_invariants_locked();
    banker_retry_waiters_locked();
    banker_check_invariants_locked();

    hal_irq_restore(irq_flags);
    return 0;
}

int32_t banker_query(struct banker_query *out)
{
    if (out == NULL) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    if (!s_banker.initialized) {
        PANIC("banker_query before banker_init");
    }

    const struct pcb *const self = validate_banker_caller();
    if (self == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    (void)kmemset(out, (struct kmem_fill){.byte = 0U, .len = sizeof(*out)});
    out->pid = self->pid;
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        out->total[r] = s_banker.total[r];
        out->available[r] = s_banker.available[r];
    }

    const struct banker_proc *const bp = &s_banker.procs[self->slot];
    if (bp->registered && (bp->pid == self->pid)) {
        out->registered = 1U;
        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            out->max[r] = bp->max[r];
            out->allocation[r] = bp->allocation[r];
            out->need[r] = bp->need[r];
        }
    }

    hal_irq_restore(irq_flags);
    return 0;
}

#ifdef TEST_BUILD
static void fill_snapshot_locked(struct banker_snapshot *snap)
{
    (void)kmemset(snap, (struct kmem_fill){.byte = 0U, .len = sizeof(*snap)});
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        snap->total[r] = s_banker.total[r];
        snap->available[r] = s_banker.available[r];
    }

    uint32_t seq_len = 0U;
    snap->safe = banker_is_safe_locked(snap->safe_seq_pids, &seq_len) ? 1U : 0U;
    snap->safe_seq_len = seq_len;
    snap->waiter_count = s_banker.waiters.len;

    for (uint32_t i = 0U; i < MAX_PROCS; i++) {
        const struct banker_proc *const bp = &s_banker.procs[i];
        struct banker_proc_snapshot *const dst = &snap->procs[i];
        dst->pid = bp->pid;
        dst->registered = bp->registered ? 1U : 0U;
        dst->req_state = bp->req_state;
        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            dst->max[r] = bp->max[r];
            dst->allocation[r] = bp->allocation[r];
            dst->need[r] = bp->need[r];
            dst->pending_req[r] = bp->pending_req[r];
        }
    }
}

static int32_t banker_test_snapshot_locked(const struct uspace *space,
                                           uintptr_t user_dst, size_t len)
{
    if (len != sizeof(struct banker_snapshot)) {
        return -EINVAL;
    }
    uintptr_t linear = 0U;
    if (uaccess_translate(space, user_dst, len, &linear) != 0) {
        return -EFAULT;
    }
    fill_snapshot_locked(&s_test_snapshot);
    return copy_to_user(space, user_dst, &s_test_snapshot, sizeof(s_test_snapshot));
}

static int32_t banker_test_reset_locked(const struct uspace *space,
                                        uintptr_t user_total, size_t count)
{
    if (s_banker.waiters.len > 0U) {
        return -EBUSY;
    }
    if (user_total == 0U) {
        if (count != 0U) {
            return -EINVAL;
        }
        reset_state_with_totals(s_default_totals);
        return 0;
    }
    if (count != BANKER_NUM_RESOURCES) {
        return -EINVAL;
    }
    uint32_t totals[BANKER_NUM_RESOURCES];
    const int32_t rc = copy_from_user(space, totals, sizeof(totals),
                                      user_total, sizeof(totals));
    if (rc != 0) {
        return rc;
    }
    reset_state_with_totals(totals);
    return 0;
}

int32_t banker_test_op(uint32_t op, const struct uspace *space,
                       uint32_t arg1, uint32_t arg2)
{
    const uint32_t irq_flags = hal_irq_save();
    if (!s_banker.initialized) {
        PANIC("banker_test_op before banker_init");
    }
    if (validate_banker_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    int32_t rc = -EINVAL;
    switch (op) {
    case RES_TEST_OP_SNAPSHOT:
        rc = banker_test_snapshot_locked(space, (uintptr_t)arg1, (size_t)arg2);
        break;
    case RES_TEST_OP_RESET:
        rc = banker_test_reset_locked(space, (uintptr_t)arg1, (size_t)arg2);
        break;
    case RES_TEST_OP_GET_PHASE:
        if (arg2 != 0U) {
            rc = -EINVAL;
        } else {
            rc = copy_to_user(space, (uintptr_t)arg1, &s_test_phase, sizeof(uint32_t));
        }
        break;
    default:
        rc = -EINVAL;
        break;
    }

    hal_irq_restore(irq_flags);
    return rc;
}

void banker_test_set_phase_kernel(uint32_t phase)
{
    const uint32_t irq_flags = hal_irq_save();
    s_test_phase = phase;
    hal_irq_restore(irq_flags);
}

const struct banker_state *banker_test_state(void)
{
    return &s_banker;
}

int32_t banker_test_set_totals(const uint32_t total[BANKER_NUM_RESOURCES])
{
    if (total == NULL) {
        return -EINVAL;
    }
    const uint32_t irq_flags = hal_irq_save();
    reset_state_with_totals(total);
    hal_irq_restore(irq_flags);
    return 0;
}

bool banker_test_is_safe(uint32_t seq_pids_out[MAX_PROCS], uint32_t *seq_len_out)
{
    const uint32_t irq_flags = hal_irq_save();
    const bool safe = banker_is_safe_locked(seq_pids_out, seq_len_out);
    hal_irq_restore(irq_flags);
    return safe;
}
#endif
