/*
 * MyOS Generic Bounded Kernel FIFO Wait Queue (Exercise 11a)
 *
 * Shared by IPC channels and kernel synchronization primitives (mutexes and
 * counting semaphores). Every mutating operation requires interrupts disabled
 * (IF=0 per ADR-022).
 */

#ifndef MYOS_CORE_WAITQ_H
#define MYOS_CORE_WAITQ_H

#include "core/pcb.h"
#include "core/procevent.h"
#include <stdbool.h>
#include <stdint.h>

struct kwaitq_entry {
    uint32_t slot;
    uint32_t pid;
};

struct kwaitq {
    struct kwaitq_entry entries[MAX_PROCS];
    uint32_t len;
};

void kwaitq_init(struct kwaitq *wq);
bool kwaitq_contains(const struct kwaitq *wq, uint32_t slot, uint32_t pid);
bool kwaitq_push(struct kwaitq *wq, uint32_t slot, uint32_t pid);
bool kwaitq_remove(struct kwaitq *wq, uint32_t slot, uint32_t pid);
bool kwaitq_wake_one(struct kwaitq *wq, enum proc_wait_reason expected_reason,
                     struct pcb **woken_out);
uint32_t kwaitq_wake_all(struct kwaitq *wq, enum proc_wait_reason expected_reason,
                         struct kwaitq *pending_out);

#endif /* MYOS_CORE_WAITQ_H */
