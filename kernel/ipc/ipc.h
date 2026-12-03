/*
 * MyOS Kernel-Private IPC Channel, Ring Buffer, and Wait-Queue Interface
 * (Milestone 10a)
 *
 * Implements one pre-initialized fixed-size packet-slot ring buffer (port 0)
 * with bounded FIFO waiter queues synchronized under IF=0 on uniprocessor x86.
 */

#ifndef MYOS_IPC_INTERNAL_H
#define MYOS_IPC_INTERNAL_H

#include "core/pcb.h"
#include "core/waitq.h"
#include "uaccess.h"
#include <myos/ipc.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IPC_CHANNEL_MAGIC 0x49504330U /* "IPC0" */

struct ipc_channel {
    uint32_t magic;
    bool initialized;
    struct ipc_msg slots[IPC_RING_CAP];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    struct kwaitq send_q;
    struct kwaitq recv_q;
};

void ipc_init(void);
void ipc_on_proc_exit(uint32_t slot, uint32_t pid);

int32_t ipc_send(uint32_t port, const struct uspace *space, uintptr_t user_data,
                 size_t len, uint32_t op_flags);
int32_t ipc_send_ex(uint32_t port, const struct uspace *space, uintptr_t user_data,
                    size_t len, uint32_t msg_flags, uint32_t op_flags);
int32_t ipc_recv(uint32_t port, const struct uspace *space, uintptr_t user_msg_dst,
                 size_t dst_size, uint32_t op_flags);

#ifdef TEST_BUILD
const struct ipc_channel *ipc_test_channel(uint32_t port);
struct kwaitq *ipc_test_waitq(uint32_t port, bool is_send_q);
#endif

#endif /* MYOS_IPC_INTERNAL_H */
