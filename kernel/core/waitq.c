/*
 * MyOS Generic Bounded Kernel FIFO Wait Queue Implementation (Exercise 11a)
 *
 * Stores {slot, pid} identities so PCB slot reuse can never confuse stale
 * waiter entries. All mutating operations require IF=0 (ADR-022).
 */

#include "core/waitq.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "kstring.h"
#include "panic.h"
#include <myos/procstate.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static void shift_waitq_left_from(struct kwaitq *wq, uint32_t idx)
{
    for (uint32_t i = idx; (i + 1U) < wq->len; i++) {
        wq->entries[i] = wq->entries[i + 1U];
    }
    wq->len--;
    wq->entries[wq->len] = (struct kwaitq_entry){0U, 0U};
}

static bool waiter_is_eligible(const struct kwaitq_entry *ent,
                               enum proc_wait_reason expected_reason,
                               struct pcb **pcb_out)
{
    if ((ent->slot == 0U) || (ent->slot >= MAX_PROCS) || (ent->pid == 0U)) {
        return false;
    }

    struct pcb *const p = proc_slot(ent->slot);
    if ((p->state == (uint32_t)PROC_UNUSED) ||
        (p->magic != PCB_MAGIC) ||
        (p->slot != ent->slot) ||
        (p->pid != ent->pid) ||
        (p->state != (uint32_t)PROC_BLOCKED) ||
        (p->wait_reason != (uint32_t)expected_reason)) {
        return false;
    }

    *pcb_out = p;
    return true;
}

void kwaitq_init(struct kwaitq *wq)
{
    if (wq == NULL) {
        return;
    }
    (void)kmemset(wq, (struct kmem_fill){.byte = 0U, .len = sizeof(*wq)});
}

bool kwaitq_contains(const struct kwaitq *wq, uint32_t slot, uint32_t pid)
{
    if ((wq == NULL) || (wq->len > MAX_PROCS) || (slot == 0U) || (pid == 0U)) {
        return false;
    }
    for (uint32_t i = 0U; i < wq->len; i++) {
        if ((wq->entries[i].slot == slot) && (wq->entries[i].pid == pid)) {
            return true;
        }
    }
    return false;
}

bool kwaitq_push(struct kwaitq *wq, uint32_t slot, uint32_t pid)
{
    if ((wq == NULL) || (slot == 0U) || (slot >= MAX_PROCS) || (pid == 0U)) {
        return false;
    }
    if (wq->len >= MAX_PROCS) {
        PANIC("wait queue overflow");
    }
    if (kwaitq_contains(wq, slot, pid)) {
        return false;
    }
    wq->entries[wq->len] = (struct kwaitq_entry){
        .slot = slot,
        .pid = pid
    };
    wq->len++;
    return true;
}

bool kwaitq_remove(struct kwaitq *wq, uint32_t slot, uint32_t pid)
{
    if ((wq == NULL) || (wq->len > MAX_PROCS) || (slot == 0U) || (pid == 0U)) {
        return false;
    }

    bool removed = false;
    uint32_t i = 0U;
    while (i < wq->len) {
        if ((wq->entries[i].slot == slot) && (wq->entries[i].pid == pid)) {
            shift_waitq_left_from(wq, i);
            removed = true;
            continue;
        }
        i++;
    }
    return removed;
}

bool kwaitq_wake_one(struct kwaitq *wq, enum proc_wait_reason expected_reason,
                     struct pcb **woken_out)
{
    if (woken_out != NULL) {
        *woken_out = NULL;
    }
    if ((wq == NULL) || (wq->len > MAX_PROCS)) {
        return false;
    }

    while (wq->len > 0U) {
        const struct kwaitq_entry ent = wq->entries[0];
        shift_waitq_left_from(wq, 0U);

        struct pcb *p = NULL;
        if (!waiter_is_eligible(&ent, expected_reason, &p)) {
            continue;
        }

        (void)proc_apply_event(p, PROC_EV_WAKE);
        if (woken_out != NULL) {
            *woken_out = p;
        }
        return true;
    }
    return false;
}

uint32_t kwaitq_wake_all(struct kwaitq *wq, enum proc_wait_reason expected_reason,
                         struct kwaitq *pending_out)
{
    if ((wq == NULL) || (wq->len > MAX_PROCS)) {
        return 0U;
    }

    uint32_t woken = 0U;
    while (wq->len > 0U) {
        const struct kwaitq_entry ent = wq->entries[0];
        shift_waitq_left_from(wq, 0U);

        struct pcb *p = NULL;
        if (!waiter_is_eligible(&ent, expected_reason, &p)) {
            continue;
        }

        (void)proc_apply_event(p, PROC_EV_WAKE);
        if (pending_out != NULL) {
            (void)kwaitq_push(pending_out, p->slot, p->pid);
        }
        woken++;
    }
    return woken;
}
