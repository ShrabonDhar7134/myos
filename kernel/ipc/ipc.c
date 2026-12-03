/*
 * MyOS Synchronized Packet-Slot IPC Ring Buffer & Wait Queues (Milestone 10a)
 *
 * Provides one kernel-managed bounded message queue at port 0:
 *   - Fixed 32-byte packets (struct ipc_msg), kernel-assigned sender_pid.
 *   - Atomic check/stage/copy/block/wake under hal_irq_save() (IF=0, ADR-022).
 *   - Copy-before-consume receive semantics so failed copy_to_user() never drops
 *     queued packets.
 *   - Identity-verified FIFO waiter queues using (slot, pid) pairs plus exit cleanup.
 *
 * Fairness limitation (Milestone 10a):
 *   Waking a blocked FIFO waiter transitions it to PROC_READY, but another
 *   runnable process dispatched first may claim the freed slot/packet before the
 *   woken waiter resumes. Callers therefore recheck the queue inside a loop and
 *   reblock if necessary; strict starvation-free handoff is deferred.
 */

#include "ipc/ipc.h"
#include "arch/hal.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/waitq.h"
#include "kstring.h"
#include "panic.h"
#include "uaccess.h"
#include <myos/errno.h>
#include <myos/ipc.h>
#include <myos/procstate.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static struct ipc_channel s_channels[IPC_MAX_CHANNELS];
static bool s_ipc_initialized = false;

static struct ipc_channel *ipc_get_channel(uint32_t port)
{
    if (!s_ipc_initialized) {
        PANIC("IPC used before ipc_init");
    }
    if (port >= IPC_MAX_CHANNELS) {
        return NULL;
    }
    struct ipc_channel *const ch = &s_channels[port];
    if (!ch->initialized || (ch->magic != IPC_CHANNEL_MAGIC)) {
        PANIC("IPC channel %u corrupted", (unsigned int)port);
    }
    return ch;
}

void ipc_init(void)
{
    (void)kmemset(s_channels, (struct kmem_fill){.byte = 0U, .len = sizeof(s_channels)});
    for (uint32_t i = 0U; i < IPC_MAX_CHANNELS; i++) {
        s_channels[i].magic = IPC_CHANNEL_MAGIC;
        s_channels[i].initialized = true;
        kwaitq_init(&s_channels[i].send_q);
        kwaitq_init(&s_channels[i].recv_q);
    }
    s_ipc_initialized = true;
}

void ipc_on_proc_exit(uint32_t slot, uint32_t pid)
{
    if (!s_ipc_initialized || (slot == 0U) || (slot >= MAX_PROCS) || (pid == 0U)) {
        return;
    }
    for (uint32_t i = 0U; i < IPC_MAX_CHANNELS; i++) {
        struct ipc_channel *const ch = &s_channels[i];
        if (!ch->initialized || (ch->magic != IPC_CHANNEL_MAGIC)) {
            continue;
        }
        (void)kwaitq_remove(&ch->send_q, slot, pid);
        (void)kwaitq_remove(&ch->recv_q, slot, pid);
    }
}

static struct pcb *validate_ipc_caller(void)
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

static int32_t stage_ipc_message(const struct uspace *space, uintptr_t user_data,
                                 size_t len, uint32_t msg_flags,
                                 uint32_t sender_pid, struct ipc_msg *staged_out)
{
    if ((msg_flags & ~IPC_MSG_FLAGS_MASK) != 0U) {
        return -EINVAL;
    }
    if (len > IPC_MAX_PAYLOAD) {
        return -EINVAL;
    }

    (void)kmemset(staged_out, (struct kmem_fill){.byte = 0U, .len = sizeof(*staged_out)});
    staged_out->sender_pid = sender_pid;
    staged_out->len = (uint16_t)len;
    staged_out->flags = (uint16_t)msg_flags;

    if (len == 0U) {
        /* Explicit contract: never dereference or validate user_data for 0-byte payload. */
        return 0;
    }

    return copy_from_user(space, staged_out->data, IPC_MAX_PAYLOAD, user_data, len);
}

int32_t ipc_send_ex(uint32_t port, const struct uspace *space, uintptr_t user_data,
                    size_t len, uint32_t msg_flags, uint32_t op_flags)
{
    const struct pcb *const caller = validate_ipc_caller();
    if (caller == NULL) {
        return -EPERM;
    }
    struct ipc_channel *const ch = ipc_get_channel(port);
    if (ch == NULL) {
        return -ENOENT;
    }
    if ((op_flags & ~IPC_OP_FLAGS_MASK) != 0U) {
        return -EINVAL;
    }

    struct ipc_msg staged;
    const int32_t stage_rc = stage_ipc_message(space, user_data, len, msg_flags,
                                               caller->pid, &staged);
    if (stage_rc != 0) {
        return stage_rc;
    }

    const uint32_t irq_flags = hal_irq_save();
    for (;;) {
        struct pcb *const self = validate_ipc_caller();
        if ((self == NULL) || (self->pid != caller->pid)) {
            hal_irq_restore(irq_flags);
            return -EPERM;
        }
        (void)kwaitq_remove(&ch->send_q, self->slot, self->pid);

        if (ch->count < IPC_RING_CAP) {
            ch->slots[ch->tail] = staged;
            ch->tail = (ch->tail + 1U) % IPC_RING_CAP;
            ch->count++;
            (void)kwaitq_wake_one(&ch->recv_q, PROC_WAIT_IPC_RECV, NULL);
            hal_irq_restore(irq_flags);
            return 0;
        }

        if ((op_flags & IPC_FLAG_NONBLOCK) != 0U) {
            hal_irq_restore(irq_flags);
            return -EAGAIN;
        }

        if (!kwaitq_push(&ch->send_q, self->slot, self->pid)) {
            hal_irq_restore(irq_flags);
            return -EINVAL;
        }
        proc_ipc_block(self, PROC_WAIT_IPC_SEND);
    }
}

int32_t ipc_send(uint32_t port, const struct uspace *space, uintptr_t user_data,
                 size_t len, uint32_t op_flags)
{
    return ipc_send_ex(port, space, user_data, len, IPC_MSG_FLAGS_NONE, op_flags);
}

static int32_t validate_ipc_recv_args(const struct uspace *space, uintptr_t user_msg_dst,
                                      size_t dst_size, uint32_t op_flags)
{
    if ((op_flags & ~IPC_OP_FLAGS_MASK) != 0U) {
        return -EINVAL;
    }
    if (dst_size != sizeof(struct ipc_msg)) {
        return -EINVAL;
    }
    uintptr_t linear = 0U;
    if (uaccess_translate(space, user_msg_dst, dst_size, &linear) != 0) {
        return -EFAULT;
    }
    return 0;
}

int32_t ipc_recv(uint32_t port, const struct uspace *space, uintptr_t user_msg_dst,
                 size_t dst_size, uint32_t op_flags)
{
    const struct pcb *const caller = validate_ipc_caller();
    if (caller == NULL) {
        return -EPERM;
    }
    struct ipc_channel *const ch = ipc_get_channel(port);
    if (ch == NULL) {
        return -ENOENT;
    }
    const int32_t arg_rc = validate_ipc_recv_args(space, user_msg_dst, dst_size, op_flags);
    if (arg_rc != 0) {
        return arg_rc;
    }

    const uint32_t irq_flags = hal_irq_save();
    for (;;) {
        struct pcb *const self = validate_ipc_caller();
        if ((self == NULL) || (self->pid != caller->pid)) {
            hal_irq_restore(irq_flags);
            return -EPERM;
        }
        (void)kwaitq_remove(&ch->recv_q, self->slot, self->pid);

        if (ch->count > 0U) {
            struct ipc_msg *const front = &ch->slots[ch->head];
            /* Copy before advancing head so a failed user write never loses a message. */
            const int32_t copy_rc = copy_to_user(space, user_msg_dst, front, sizeof(*front));
            if (copy_rc != 0) {
                hal_irq_restore(irq_flags);
                return copy_rc;
            }

            (void)kmemset(front, (struct kmem_fill){.byte = 0U, .len = sizeof(*front)});
            ch->head = (ch->head + 1U) % IPC_RING_CAP;
            ch->count--;
            (void)kwaitq_wake_one(&ch->send_q, PROC_WAIT_IPC_SEND, NULL);
            hal_irq_restore(irq_flags);
            return 0;
        }

        if ((op_flags & IPC_FLAG_NONBLOCK) != 0U) {
            hal_irq_restore(irq_flags);
            return -EAGAIN;
        }

        if (!kwaitq_push(&ch->recv_q, self->slot, self->pid)) {
            hal_irq_restore(irq_flags);
            return -EINVAL;
        }
        proc_ipc_block(self, PROC_WAIT_IPC_RECV);
    }
}

#ifdef TEST_BUILD
const struct ipc_channel *ipc_test_channel(uint32_t port)
{
    return ipc_get_channel(port);
}

struct kwaitq *ipc_test_waitq(uint32_t port, bool is_send_q)
{
    struct ipc_channel *const ch = ipc_get_channel(port);
    if (ch == NULL) {
        return NULL;
    }
    return is_send_q ? &ch->send_q : &ch->recv_q;
}
#endif
