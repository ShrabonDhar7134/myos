/*
 * MyOS Kernel Mutexes, Counting Semaphores & Handle Tables (Exercise 11a)
 *
 * Implements:
 *   - Direct FIFO mutex ownership handoff + permanent owner-death poisoning.
 *   - Counting semaphores with pending-reservation S1-S3 anti-barging and
 *     exact-once pending-waiter token redistribution on exit/kill.
 *   - Static kernel object tables with 32-bit generation-tagged handles.
 */

#include "sync/sync.h"
#include "arch/hal.h"
#include "core/pcb.h"
#include "core/waitq.h"
#include "kstring.h"
#include "panic.h"
#ifdef TEST_BUILD
#include "ksafe.h"
#include "uaccess.h"
#endif
#include <myos/errno.h>
#include <myos/procstate.h>
#include <myos/sync.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static struct kmutex s_mutexes[SYNC_MAX_MUTEXES];
static struct ksem s_sems[SYNC_MAX_SEMS];
static bool s_sync_initialized = false;

#ifdef TEST_BUILD
struct sync_test_state {
    uint32_t counter;
    uint32_t active;
    uint32_t max_active;
    uint32_t log[SYNC_TEST_LOG_CAP];
    uint32_t log_head;
    uint32_t log_tail;
    uint32_t log_count;
};

static struct sync_test_state s_sync_test;
#endif

static struct pcb *validate_sync_caller(void)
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

static bool kmutex_valid(const struct kmutex *m)
{
    if ((m == NULL) || !m->initialized) {
        return false;
    }
    if (m->magic != KMUTEX_MAGIC) {
        PANIC("kmutex magic corruption");
    }
    return true;
}

static bool ksem_valid(const struct ksem *s)
{
    if ((s == NULL) || !s->initialized) {
        return false;
    }
    if (s->magic != KSEM_MAGIC) {
        PANIC("ksem magic corruption");
    }
    return true;
}

static sync_handle_t encode_handle(uint32_t type, uint32_t gen, uint32_t slot)
{
    return ((type & SYNC_TYPE_MASK) << SYNC_TYPE_SHIFT) |
           ((gen & SYNC_GEN_MASK) << SYNC_GEN_SHIFT) |
           (slot & SYNC_SLOT_MASK);
}

static bool decode_handle(sync_handle_t h, uint32_t expected_type,
                          uint32_t max_slots, uint32_t *slot_out, uint32_t *gen_out)
{
    if (h == SYNC_INVALID_HANDLE) {
        return false;
    }
    const uint32_t type = (h >> SYNC_TYPE_SHIFT) & SYNC_TYPE_MASK;
    const uint32_t gen = (h >> SYNC_GEN_SHIFT) & SYNC_GEN_MASK;
    const uint32_t slot = h & SYNC_SLOT_MASK;
    if ((type != expected_type) || (gen == 0U) || (slot >= max_slots)) {
        return false;
    }
    *slot_out = slot;
    *gen_out = gen;
    return true;
}

static void advance_generation(uint32_t *gen, bool *retired)
{
    if (*gen >= SYNC_MAX_GEN) {
        *retired = true;
    } else {
        (*gen)++;
    }
}

void kmutex_init(struct kmutex *m)
{
    if (m == NULL) {
        return;
    }
    m->magic = KMUTEX_MAGIC;
    m->initialized = true;
    m->locked = false;
    m->poisoned = false;
    m->owner_slot = 0U;
    m->owner_pid = 0U;
    kwaitq_init(&m->waiters);
    kwaitq_init(&m->pending);
}

static int32_t kmutex_trylock_locked(struct kmutex *m)
{
    const struct pcb *const self = validate_sync_caller();
    if (self == NULL) {
        return -EPERM;
    }
    if (!kmutex_valid(m)) {
        return -EINVAL;
    }
    if (m->poisoned) {
        return -EOWNERDEAD;
    }
    if (m->locked) {
        if ((m->owner_slot == self->slot) && (m->owner_pid == self->pid)) {
            return -EDEADLK;
        }
        return -EBUSY;
    }
    m->locked = true;
    m->owner_slot = self->slot;
    m->owner_pid = self->pid;
    return 0;
}

int32_t kmutex_trylock(struct kmutex *m)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = kmutex_trylock_locked(m);
    hal_irq_restore(irq_flags);
    return rc;
}

static int32_t kmutex_lock_locked(struct kmutex *m)
{
    const struct pcb *const caller = validate_sync_caller();
    if (caller == NULL) {
        return -EPERM;
    }
    if (!kmutex_valid(m)) {
        return -EINVAL;
    }
    if (m->poisoned) {
        return -EOWNERDEAD;
    }
    if (!m->locked) {
        m->locked = true;
        m->owner_slot = caller->slot;
        m->owner_pid = caller->pid;
        return 0;
    }
    if ((m->owner_slot == caller->slot) && (m->owner_pid == caller->pid)) {
        return -EDEADLK;
    }

    const uint32_t caller_pid = caller->pid;
    for (;;) {
        struct pcb *self = validate_sync_caller();
        if ((self == NULL) || (self->pid != caller_pid) || !kmutex_valid(m)) {
            return -EPERM;
        }
        if (!kwaitq_push(&m->waiters, self->slot, self->pid)) {
            return -EINVAL;
        }
        proc_block_current(self, PROC_WAIT_MUTEX, 0);

        self = validate_sync_caller();
        if ((self == NULL) || (self->pid != caller_pid) || !kmutex_valid(m)) {
            return -EPERM;
        }
        (void)kwaitq_remove(&m->pending, self->slot, self->pid);
        (void)kwaitq_remove(&m->waiters, self->slot, self->pid);
        if (m->poisoned) {
            return -EOWNERDEAD;
        }
        if (m->locked && (m->owner_slot == self->slot) && (m->owner_pid == self->pid)) {
            return 0;
        }
        if (!m->locked) {
            m->locked = true;
            m->owner_slot = self->slot;
            m->owner_pid = self->pid;
            return 0;
        }
    }
}

int32_t kmutex_lock(struct kmutex *m)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = kmutex_lock_locked(m);
    hal_irq_restore(irq_flags);
    return rc;
}

static int32_t kmutex_unlock_locked(struct kmutex *m)
{
    const struct pcb *const self = validate_sync_caller();
    if (self == NULL) {
        return -EPERM;
    }
    if (!kmutex_valid(m)) {
        return -EINVAL;
    }
    if (m->poisoned) {
        return -EOWNERDEAD;
    }
    if (!m->locked) {
        return -EINVAL;
    }
    if ((m->owner_slot != self->slot) || (m->owner_pid != self->pid)) {
        return -EPERM;
    }

    struct pcb *next = NULL;
    if (kwaitq_wake_one(&m->waiters, PROC_WAIT_MUTEX, &next)) {
        /* Direct ownership handoff: mutex stays locked with zero barging gap. */
        m->owner_slot = next->slot;
        m->owner_pid = next->pid;
    } else {
        m->locked = false;
        m->owner_slot = 0U;
        m->owner_pid = 0U;
    }
    return 0;
}

int32_t kmutex_unlock(struct kmutex *m)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = kmutex_unlock_locked(m);
    hal_irq_restore(irq_flags);
    return rc;
}

static int32_t kmutex_destroy_locked(struct kmutex *m)
{
    if (!kmutex_valid(m)) {
        return -EINVAL;
    }
    if (m->locked || (m->waiters.len > 0U) || (m->pending.len > 0U)) {
        return -EBUSY;
    }
    m->magic = 0U;
    m->initialized = false;
    m->locked = false;
    m->poisoned = false;
    m->owner_slot = 0U;
    m->owner_pid = 0U;
    kwaitq_init(&m->waiters);
    kwaitq_init(&m->pending);
    return 0;
}

int32_t kmutex_destroy(struct kmutex *m)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = kmutex_destroy_locked(m);
    hal_irq_restore(irq_flags);
    return rc;
}

void kmutex_on_proc_exit(struct kmutex *m, uint32_t slot, uint32_t pid)
{
    if (!kmutex_valid(m) || (slot == 0U) || (slot >= MAX_PROCS) || (pid == 0U)) {
        return;
    }
    (void)kwaitq_remove(&m->waiters, slot, pid);
    (void)kwaitq_remove(&m->pending, slot, pid);

    if (m->locked && (m->owner_slot == slot) && (m->owner_pid == pid)) {
        m->poisoned = true;
        m->locked = false;
        m->owner_slot = 0U;
        m->owner_pid = 0U;
        (void)kwaitq_wake_all(&m->waiters, PROC_WAIT_MUTEX, &m->pending);
    }
}

void ksem_init(struct ksem *s, uint32_t initial_count)
{
    if (s == NULL) {
        return;
    }
    if (initial_count > KSEM_VALUE_MAX) {
        s->magic = 0U;
        s->initialized = false;
        s->count = 0U;
        kwaitq_init(&s->waiters);
        kwaitq_init(&s->pending);
        return;
    }
    s->magic = KSEM_MAGIC;
    s->initialized = true;
    s->count = initial_count;
    kwaitq_init(&s->waiters);
    kwaitq_init(&s->pending);
}

static int32_t ksem_trywait_locked(struct ksem *s)
{
    if (validate_sync_caller() == NULL) {
        return -EPERM;
    }
    if (!ksem_valid(s)) {
        return -EINVAL;
    }
    if (s->count > s->pending.len) {
        s->count--;
        return 0;
    }
    return -EAGAIN;
}

int32_t ksem_trywait(struct ksem *s)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = ksem_trywait_locked(s);
    hal_irq_restore(irq_flags);
    return rc;
}

static int32_t ksem_wait_locked(struct ksem *s)
{
    const struct pcb *const caller = validate_sync_caller();
    if (caller == NULL) {
        return -EPERM;
    }
    if (!ksem_valid(s)) {
        return -EINVAL;
    }

    const uint32_t caller_pid = caller->pid;
    for (;;) {
        struct pcb *self = validate_sync_caller();
        if ((self == NULL) || (self->pid != caller_pid) || !ksem_valid(s)) {
            return -EPERM;
        }
        const bool was_pending = kwaitq_remove(&s->pending, self->slot, self->pid);
        (void)kwaitq_remove(&s->waiters, self->slot, self->pid);

        if ((was_pending && (s->count > 0U)) || (s->count > s->pending.len)) {
            s->count--;
            return 0;
        }
        if (!kwaitq_push(&s->waiters, self->slot, self->pid)) {
            return -EINVAL;
        }
        proc_block_current(self, PROC_WAIT_SEM, 0);
    }
}

int32_t ksem_wait(struct ksem *s)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = ksem_wait_locked(s);
    hal_irq_restore(irq_flags);
    return rc;
}

static int32_t ksem_post_locked(struct ksem *s)
{
    if (validate_sync_caller() == NULL) {
        return -EPERM;
    }
    if (!ksem_valid(s)) {
        return -EINVAL;
    }
    if (s->count >= KSEM_VALUE_MAX) {
        return -EOVERFLOW;
    }

    s->count++;
    if ((s->count > s->pending.len) && (s->waiters.len > 0U)) {
        struct pcb *next = NULL;
        if (kwaitq_wake_one(&s->waiters, PROC_WAIT_SEM, &next)) {
            (void)kwaitq_push(&s->pending, next->slot, next->pid);
        }
    }
    return 0;
}

int32_t ksem_post(struct ksem *s)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = ksem_post_locked(s);
    hal_irq_restore(irq_flags);
    return rc;
}

static int32_t ksem_destroy_locked(struct ksem *s)
{
    if (!ksem_valid(s)) {
        return -EINVAL;
    }
    if ((s->waiters.len > 0U) || (s->pending.len > 0U)) {
        return -EBUSY;
    }
    s->magic = 0U;
    s->initialized = false;
    s->count = 0U;
    kwaitq_init(&s->waiters);
    kwaitq_init(&s->pending);
    return 0;
}

int32_t ksem_destroy(struct ksem *s)
{
    const uint32_t irq_flags = hal_irq_save();
    const int32_t rc = ksem_destroy_locked(s);
    hal_irq_restore(irq_flags);
    return rc;
}

void ksem_on_proc_exit(struct ksem *s, uint32_t slot, uint32_t pid)
{
    if (!ksem_valid(s) || (slot == 0U) || (slot >= MAX_PROCS) || (pid == 0U)) {
        return;
    }
    (void)kwaitq_remove(&s->waiters, slot, pid);
    const bool was_pending = kwaitq_remove(&s->pending, slot, pid);
    if (was_pending && (s->count > s->pending.len) && (s->waiters.len > 0U)) {
        struct pcb *next = NULL;
        if (kwaitq_wake_one(&s->waiters, PROC_WAIT_SEM, &next)) {
            (void)kwaitq_push(&s->pending, next->slot, next->pid);
        }
    }
}

void sync_init(void)
{
    (void)kmemset(s_mutexes, (struct kmem_fill){.byte = 0U, .len = sizeof(s_mutexes)});
    (void)kmemset(s_sems, (struct kmem_fill){.byte = 0U, .len = sizeof(s_sems)});
    for (uint32_t i = 0U; i < SYNC_MAX_MUTEXES; i++) {
        s_mutexes[i].generation = 1U;
    }
    for (uint32_t i = 0U; i < SYNC_MAX_SEMS; i++) {
        s_sems[i].generation = 1U;
    }
#ifdef TEST_BUILD
    (void)kmemset(&s_sync_test,
                  (struct kmem_fill){.byte = 0U, .len = sizeof(s_sync_test)});
#endif
    s_sync_initialized = true;
}

static struct kmutex *lookup_mutex(mutex_t handle)
{
    if (!s_sync_initialized) {
        PANIC("sync used before sync_init");
    }
    uint32_t slot = 0U;
    uint32_t gen = 0U;
    if (!decode_handle(handle, SYNC_TYPE_MUTEX, SYNC_MAX_MUTEXES, &slot, &gen)) {
        return NULL;
    }
    struct kmutex *const m = &s_mutexes[slot];
    if (!m->allocated || !m->initialized || m->retired || (m->generation != gen)) {
        return NULL;
    }
    if (m->magic != KMUTEX_MAGIC) {
        PANIC("sync mutex table corrupted");
    }
    return m;
}

static struct ksem *lookup_sem(sem_t handle)
{
    if (!s_sync_initialized) {
        PANIC("sync used before sync_init");
    }
    uint32_t slot = 0U;
    uint32_t gen = 0U;
    if (!decode_handle(handle, SYNC_TYPE_SEM, SYNC_MAX_SEMS, &slot, &gen)) {
        return NULL;
    }
    struct ksem *const s = &s_sems[slot];
    if (!s->allocated || !s->initialized || s->retired || (s->generation != gen)) {
        return NULL;
    }
    if (s->magic != KSEM_MAGIC) {
        PANIC("sync sem table corrupted");
    }
    return s;
}

void sync_on_proc_exit(uint32_t slot, uint32_t pid)
{
    if (!s_sync_initialized || (slot == 0U) || (slot >= MAX_PROCS) || (pid == 0U)) {
        return;
    }
    for (uint32_t i = 0U; i < SYNC_MAX_MUTEXES; i++) {
        if (s_mutexes[i].allocated) {
            kmutex_on_proc_exit(&s_mutexes[i], slot, pid);
        }
    }
    for (uint32_t i = 0U; i < SYNC_MAX_SEMS; i++) {
        if (s_sems[i].allocated) {
            ksem_on_proc_exit(&s_sems[i], slot, pid);
        }
    }
}

int32_t sync_mutex_create(mutex_t *handle_out)
{
    if (handle_out == NULL) {
        return -EINVAL;
    }
    *handle_out = SYNC_INVALID_HANDLE;

    const uint32_t irq_flags = hal_irq_save();
    if (!s_sync_initialized) {
        PANIC("sync_mutex_create before sync_init");
    }
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    for (uint32_t i = 0U; i < SYNC_MAX_MUTEXES; i++) {
        struct kmutex *const m = &s_mutexes[i];
        if (!m->allocated && !m->retired) {
            m->allocated = true;
            kmutex_init(m);
            *handle_out = encode_handle(SYNC_TYPE_MUTEX, m->generation, i);
            hal_irq_restore(irq_flags);
            return 0;
        }
    }

    hal_irq_restore(irq_flags);
    return -ENOMEM;
}

void sync_mutex_rollback(mutex_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    struct kmutex *const m = lookup_mutex(handle);
    if ((m != NULL) && (kmutex_destroy_locked(m) == 0)) {
        m->allocated = false;
        advance_generation(&m->generation, &m->retired);
    }
    hal_irq_restore(irq_flags);
}

int32_t sync_mutex_destroy(mutex_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct kmutex *const m = lookup_mutex(handle);
    if (m == NULL) {
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }
    const int32_t rc = kmutex_destroy_locked(m);
    if (rc == 0) {
        m->allocated = false;
        advance_generation(&m->generation, &m->retired);
    }
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t sync_mutex_lock(mutex_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct kmutex *const m = lookup_mutex(handle);
    const int32_t rc = (m != NULL) ? kmutex_lock_locked(m) : -EINVAL;
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t sync_mutex_trylock(mutex_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct kmutex *const m = lookup_mutex(handle);
    const int32_t rc = (m != NULL) ? kmutex_trylock_locked(m) : -EINVAL;
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t sync_mutex_unlock(mutex_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct kmutex *const m = lookup_mutex(handle);
    const int32_t rc = (m != NULL) ? kmutex_unlock_locked(m) : -EINVAL;
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t sync_sem_create(uint32_t initial_count, sem_t *handle_out)
{
    if (handle_out == NULL) {
        return -EINVAL;
    }
    *handle_out = SYNC_INVALID_HANDLE;
    if (initial_count > KSEM_VALUE_MAX) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    if (!s_sync_initialized) {
        PANIC("sync_sem_create before sync_init");
    }
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }

    for (uint32_t i = 0U; i < SYNC_MAX_SEMS; i++) {
        struct ksem *const s = &s_sems[i];
        if (!s->allocated && !s->retired) {
            s->allocated = true;
            ksem_init(s, initial_count);
            *handle_out = encode_handle(SYNC_TYPE_SEM, s->generation, i);
            hal_irq_restore(irq_flags);
            return 0;
        }
    }

    hal_irq_restore(irq_flags);
    return -ENOMEM;
}

void sync_sem_rollback(sem_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    struct ksem *const s = lookup_sem(handle);
    if ((s != NULL) && (ksem_destroy_locked(s) == 0)) {
        s->allocated = false;
        advance_generation(&s->generation, &s->retired);
    }
    hal_irq_restore(irq_flags);
}

int32_t sync_sem_destroy(sem_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct ksem *const s = lookup_sem(handle);
    if (s == NULL) {
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }
    const int32_t rc = ksem_destroy_locked(s);
    if (rc == 0) {
        s->allocated = false;
        advance_generation(&s->generation, &s->retired);
    }
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t sync_sem_wait(sem_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct ksem *const s = lookup_sem(handle);
    const int32_t rc = (s != NULL) ? ksem_wait_locked(s) : -EINVAL;
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t sync_sem_trywait(sem_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct ksem *const s = lookup_sem(handle);
    const int32_t rc = (s != NULL) ? ksem_trywait_locked(s) : -EINVAL;
    hal_irq_restore(irq_flags);
    return rc;
}

int32_t sync_sem_post(sem_t handle)
{
    const uint32_t irq_flags = hal_irq_save();
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    struct ksem *const s = lookup_sem(handle);
    const int32_t rc = (s != NULL) ? ksem_post_locked(s) : -EINVAL;
    hal_irq_restore(irq_flags);
    return rc;
}

#ifdef TEST_BUILD
static int32_t sync_test_sem_enter_locked(const struct uspace *space, uintptr_t out_ptr)
{
    uintptr_t linear = 0U;
    if (uaccess_translate(space, out_ptr, sizeof(uint32_t), &linear) != 0) {
        return -EFAULT;
    }
    if (s_sync_test.active == UINT32_MAX) {
        return -EOVERFLOW;
    }
    s_sync_test.active++;
    if (s_sync_test.active > s_sync_test.max_active) {
        s_sync_test.max_active = s_sync_test.active;
    }
    return copy_to_user(space, out_ptr, &s_sync_test.active, sizeof(uint32_t));
}

static int32_t sync_test_sem_leave_locked(const struct uspace *space, uintptr_t out_ptr)
{
    if (s_sync_test.active == 0U) {
        return -EINVAL;
    }
    uintptr_t linear = 0U;
    if (uaccess_translate(space, out_ptr, sizeof(uint32_t), &linear) != 0) {
        return -EFAULT;
    }
    s_sync_test.active--;
    return copy_to_user(space, out_ptr, &s_sync_test.max_active, sizeof(uint32_t));
}

static int32_t sync_test_log_push_locked(uint32_t entry)
{
    if (s_sync_test.log_count >= SYNC_TEST_LOG_CAP) {
        return -ENOMEM;
    }
    s_sync_test.log[s_sync_test.log_tail] = entry;
    s_sync_test.log_tail = (s_sync_test.log_tail + 1U) % SYNC_TEST_LOG_CAP;
    s_sync_test.log_count++;
    return 0;
}

static int32_t sync_test_log_read_locked(const struct uspace *space,
                                         uintptr_t dst_ptr, uint32_t cap)
{
    if ((cap == 0U) || (cap > SYNC_TEST_LOG_CAP)) {
        return -EINVAL;
    }
    size_t req_bytes = 0U;
    if (ksafe_mul_size((size_t)cap, sizeof(uint32_t), &req_bytes)) {
        return -EINVAL;
    }
    uintptr_t linear = 0U;
    if (uaccess_translate(space, dst_ptr, req_bytes, &linear) != 0) {
        return -EFAULT;
    }

    const uint32_t n = (s_sync_test.log_count < cap) ? s_sync_test.log_count : cap;
    if (n == 0U) {
        return 0;
    }

    uint32_t tmp[SYNC_TEST_LOG_CAP];
    for (uint32_t i = 0U; i < n; i++) {
        tmp[i] = s_sync_test.log[(s_sync_test.log_head + i) % SYNC_TEST_LOG_CAP];
    }
    size_t copy_bytes = 0U;
    if (ksafe_mul_size((size_t)n, sizeof(uint32_t), &copy_bytes)) {
        return -EINVAL;
    }
    const int32_t rc = copy_to_user(space, dst_ptr, tmp, copy_bytes);
    if (rc != 0) {
        return rc;
    }
    s_sync_test.log_head = (s_sync_test.log_head + n) % SYNC_TEST_LOG_CAP;
    s_sync_test.log_count -= n;
    return (int32_t)n;
}

static int32_t sync_test_op_locked(uint32_t op, const struct uspace *space,
                                   uint32_t arg1, uint32_t arg2)
{
    if ((op != SYNC_TEST_OP_LOG_READ) && (arg2 != 0U)) {
        return -EINVAL;
    }
    switch (op) {
    case SYNC_TEST_OP_RESET:
        if (arg1 != 0U) {
            return -EINVAL;
        }
        (void)kmemset(&s_sync_test,
                      (struct kmem_fill){.byte = 0U, .len = sizeof(s_sync_test)});
        return 0;
    case SYNC_TEST_OP_READ:
        return copy_to_user(space, (uintptr_t)arg1, &s_sync_test.counter, sizeof(uint32_t));
    case SYNC_TEST_OP_WRITE:
        s_sync_test.counter = arg1;
        return 0;
    case SYNC_TEST_OP_SEM_ENTER:
        return sync_test_sem_enter_locked(space, (uintptr_t)arg1);
    case SYNC_TEST_OP_SEM_LEAVE:
        return sync_test_sem_leave_locked(space, (uintptr_t)arg1);
    case SYNC_TEST_OP_LOG_PUSH:
        return sync_test_log_push_locked(arg1);
    case SYNC_TEST_OP_LOG_READ:
        return sync_test_log_read_locked(space, (uintptr_t)arg1, arg2);
    default:
        return -EINVAL;
    }
}

int32_t sync_test_op(uint32_t op, const struct uspace *space, uint32_t arg1, uint32_t arg2)
{
    const uint32_t irq_flags = hal_irq_save();
    if (!s_sync_initialized) {
        PANIC("sync_test_op before sync_init");
    }
    if (validate_sync_caller() == NULL) {
        hal_irq_restore(irq_flags);
        return -EPERM;
    }
    const int32_t rc = sync_test_op_locked(op, space, arg1, arg2);
    hal_irq_restore(irq_flags);
    return rc;
}

void sync_test_set_counter_kernel(uint32_t val)
{
    const uint32_t irq_flags = hal_irq_save();
    if (!s_sync_initialized) {
        PANIC("sync_test_set_counter_kernel before sync_init");
    }
    s_sync_test.counter = val;
    hal_irq_restore(irq_flags);
}

const struct kmutex *sync_test_mutex_ptr(mutex_t handle)
{
    return lookup_mutex(handle);
}

const struct ksem *sync_test_sem_ptr(sem_t handle)
{
    return lookup_sem(handle);
}

void sync_test_set_mutex_gen(uint32_t slot, uint32_t gen)
{
    if (slot < SYNC_MAX_MUTEXES) {
        s_mutexes[slot].generation = gen;
    }
}

void sync_test_set_sem_gen(uint32_t slot, uint32_t gen)
{
    if (slot < SYNC_MAX_SEMS) {
        s_sems[slot].generation = gen;
    }
}
#endif
