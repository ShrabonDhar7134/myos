/*
 * MyOS Kernel Synchronization Primitives & Handle Tables (Exercise 11a)
 *
 * Layer 1: kmutex_* / ksem_* primitives operating on struct kmutex / ksem.
 * Layer 2: sync_* static-table lifecycle & generation-tagged opaque handles.
 *
 * Uniprocessor IF=0 mutual exclusion (ADR-022); blocking transitions run via
 * proc_block_current() in kernel/core/pcb.c (check-sched-rules.sh).
 */

#ifndef MYOS_SYNC_INTERNAL_H
#define MYOS_SYNC_INTERNAL_H

#include "core/waitq.h"
#include <myos/sync.h>
#include <stdbool.h>
#include <stdint.h>

#define KMUTEX_MAGIC 0x4D545830U /* "MTX0" */
#define KSEM_MAGIC   0x53454D30U /* "SEM0" */

struct kmutex {
    uint32_t magic;
    uint32_t owner_slot;
    uint32_t owner_pid;
    uint32_t generation;

    struct kwaitq waiters;
    struct kwaitq pending;

    bool initialized;
    bool allocated;
    bool locked;
    bool poisoned;
    bool retired;
};

struct ksem {
    uint32_t magic;
    uint32_t count;
    uint32_t generation;

    struct kwaitq waiters;
    struct kwaitq pending;

    bool initialized;
    bool allocated;
    bool retired;
};

/* Layer 1: Kernel synchronization object primitives */
void kmutex_init(struct kmutex *m);
int32_t kmutex_lock(struct kmutex *m);
int32_t kmutex_trylock(struct kmutex *m);
int32_t kmutex_unlock(struct kmutex *m);
int32_t kmutex_destroy(struct kmutex *m);
void kmutex_on_proc_exit(struct kmutex *m, uint32_t slot, uint32_t pid);

void ksem_init(struct ksem *s, uint32_t initial_count);
int32_t ksem_wait(struct ksem *s);
int32_t ksem_trywait(struct ksem *s);
int32_t ksem_post(struct ksem *s);
int32_t ksem_destroy(struct ksem *s);
void ksem_on_proc_exit(struct ksem *s, uint32_t slot, uint32_t pid);

/* Layer 2: Global static object tables, exit cleanup & opaque handle API */
void sync_init(void);
void sync_on_proc_exit(uint32_t slot, uint32_t pid);

int32_t sync_mutex_create(mutex_t *handle_out);
void sync_mutex_rollback(mutex_t handle);
int32_t sync_mutex_destroy(mutex_t handle);
int32_t sync_mutex_lock(mutex_t handle);
int32_t sync_mutex_trylock(mutex_t handle);
int32_t sync_mutex_unlock(mutex_t handle);

int32_t sync_sem_create(uint32_t initial_count, sem_t *handle_out);
void sync_sem_rollback(sem_t handle);
int32_t sync_sem_destroy(sem_t handle);
int32_t sync_sem_wait(sem_t handle);
int32_t sync_sem_trywait(sem_t handle);
int32_t sync_sem_post(sem_t handle);

#ifdef TEST_BUILD
struct uspace;

int32_t sync_test_op(uint32_t op, const struct uspace *space, uint32_t arg1, uint32_t arg2);
void sync_test_set_counter_kernel(uint32_t val);

const struct kmutex *sync_test_mutex_ptr(mutex_t handle);
const struct ksem *sync_test_sem_ptr(sem_t handle);
void sync_test_set_mutex_gen(uint32_t slot, uint32_t gen);
void sync_test_set_sem_gen(uint32_t slot, uint32_t gen);
#endif

#endif /* MYOS_SYNC_INTERNAL_H */
