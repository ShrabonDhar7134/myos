/*
 * Host unit tests for Milestone 10a IPC Kernel Core (ASan + UBSan).
 *
 * Links real kernel/ipc/ipc.c, kernel/core/sched.c, kernel/core/pcb.c,
 * kernel/syscall/uaccess.c, and kernel/lib/string.c.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/ipc.h>
#include <myos/procstate.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/pcb.h"
#include "core/procevent.h"
#include "ipc/ipc.h"
#include "stubs/kernel_stubs.h"
#include "uaccess.h"

#define TEST_USPACE_BYTES (USER_CODE_OFFSET + 4096U)

typedef void (*test_sched_hook_t)(void);
static test_sched_hook_t s_sched_hook = NULL;
static uint32_t s_sched_calls = 0U;

void sched(void)
{
    s_sched_calls++;
    if (s_sched_hook != NULL) {
        s_sched_hook();
    }
}

static struct uspace make_host_uspace(uint8_t buf[TEST_USPACE_BYTES])
{
    memset(buf, 0, TEST_USPACE_BYTES);
    return (struct uspace){
        .base = (uintptr_t)buf,
        .low = (uintptr_t)USER_CODE_OFFSET,
        .high = (uintptr_t)TEST_USPACE_BYTES
    };
}

static void reset_env(void)
{
    test_stubs_reset();
    proc_init();
    ipc_init();
    s_sched_hook = NULL;
    s_sched_calls = 0U;
}

static struct pcb *make_running_proc(const char *name)
{
    struct pcb *const p = proc_alloc(name, 0U);
    assert(p != NULL);
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    proc_set_current(p);
    return p;
}

/* 1-2. Structure layout, channel init, empty & invalid port */
static void test_layout_init_and_bounds(void)
{
    static uint8_t ubuf[TEST_USPACE_BYTES];
    struct ipc_msg out;

    assert(sizeof(struct ipc_msg) == 32U);
    assert(offsetof(struct ipc_msg, sender_pid) == 0U);
    assert(offsetof(struct ipc_msg, len) == 4U);
    assert(offsetof(struct ipc_msg, flags) == 6U);
    assert(offsetof(struct ipc_msg, data) == 8U);

    reset_env();
    const struct ipc_channel *const ch = ipc_test_channel(IPC_DEFAULT_PORT);
    assert(ch != NULL);
    assert(ch->magic == IPC_CHANNEL_MAGIC);
    assert(ch->initialized);
    assert((ch->head == 0U) && (ch->tail == 0U) && (ch->count == 0U));
    assert((ch->send_q.len == 0U) && (ch->recv_q.len == 0U));
    assert(ipc_test_channel(1U) == NULL);

    /* Kernel PID 0 cannot use IPC channel */
    const struct uspace sp = make_host_uspace(ubuf);
    memcpy(ubuf + USER_CODE_OFFSET, "hi", 2U);
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, USER_CODE_OFFSET, 2U, IPC_FLAG_NONBLOCK) == -EPERM);
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, USER_CODE_OFFSET, sizeof(out), IPC_FLAG_NONBLOCK) == -EPERM);

    (void)make_running_proc("p1");
    assert(ipc_send(1U, &sp, USER_CODE_OFFSET, 2U, IPC_FLAG_NONBLOCK) == -ENOENT);
    assert(ipc_recv(99U, &sp, USER_CODE_OFFSET, sizeof(out), IPC_FLAG_NONBLOCK) == -ENOENT);

    /* Case 3 & 11: Empty queue & nonblocking empty receive -> -EAGAIN */
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, USER_CODE_OFFSET, sizeof(out),
                    IPC_FLAG_NONBLOCK) == -EAGAIN);
    assert(ch->count == 0U);
}

/* 4-10, 18-19: FIFO, sender PID, len bounds, zeroed tail, wrap, full nonblock, flags, len=0 */
static void test_ring_fifo_validation_wrap_and_zero_len(void)
{
    static uint8_t ubuf[TEST_USPACE_BYTES];
    struct uspace sp = make_host_uspace(ubuf);
    const uintptr_t tx_off = USER_CODE_OFFSET;
    const uintptr_t rx_off = USER_CODE_OFFSET + 256U;

    reset_env();
    struct pcb *const p1 = make_running_proc("p1");
    struct pcb *const p2 = proc_alloc("p2", 0U);
    assert(p2 != NULL);
    (void)proc_apply_event(p2, PROC_EV_ADMIT);
    const struct ipc_channel *const ch = ipc_test_channel(IPC_DEFAULT_PORT);

    /* Case 18: Invalid flags */
    ubuf[tx_off] = 0xAAU;
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, 1U, 2U) == -EINVAL);
    assert(ipc_send_ex(IPC_DEFAULT_PORT, &sp, tx_off, 1U, 1U, IPC_FLAG_NONBLOCK) == -EINVAL);
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg), 0x80U) == -EINVAL);

    /* Case 7: Payload length and dst_size validation */
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, IPC_MAX_PAYLOAD + 1U, IPC_FLAG_NONE) == -EINVAL);
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, 0x10000U, IPC_FLAG_NONE) == -EINVAL);
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg) - 1U,
                    IPC_FLAG_NONBLOCK) == -EINVAL);

    /* Invalid user pointers fail cleanly without mutating ring state */
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, 0U, 4U, IPC_FLAG_NONBLOCK) == -EFAULT);
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, TEST_USPACE_BYTES - 2U, 4U,
                    IPC_FLAG_NONBLOCK) == -EFAULT);
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, 0U, sizeof(struct ipc_msg),
                    IPC_FLAG_NONBLOCK) == -EFAULT);
    assert(ch->count == 0U);

    /* Case 19: Zero-length message allowed even with NULL user pointer */
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, 0U, 0U, IPC_FLAG_NONBLOCK) == 0);
    assert(ipc_send(IPC_DEFAULT_PORT, NULL, 0xDEADBEEFU, 0U, IPC_FLAG_NONBLOCK) == 0);
    assert(ch->count == 2U);

    /* Poison user rx buffer first to prove kernel zero-fills unused bytes */
    memset(ubuf + rx_off, 0xFFU, sizeof(struct ipc_msg));
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg),
                    IPC_FLAG_NONBLOCK) == 0);
    struct ipc_msg rx;
    memcpy(&rx, ubuf + rx_off, sizeof(rx));
    assert((rx.sender_pid == p1->pid) && (rx.len == 0U) && (rx.flags == 0U));
    for (uint32_t b = 0U; b < IPC_MAX_PAYLOAD; b++) {
        assert(rx.data[b] == 0U);
    }
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg),
                    IPC_FLAG_NONBLOCK) == 0);
    assert(ch->count == 0U);

    /* Case 8: Partial payload deterministically zeroed in unused bytes */
    const uint8_t msg5[5] = {10U, 20U, 30U, 40U, 50U};
    memcpy(ubuf + tx_off, msg5, sizeof(msg5));
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, 5U, IPC_FLAG_NONBLOCK) == 0);
    memset(ubuf + rx_off, 0xCCU, sizeof(struct ipc_msg));
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg),
                    IPC_FLAG_NONBLOCK) == 0);
    memcpy(&rx, ubuf + rx_off, sizeof(rx));
    assert((rx.sender_pid == p1->pid) && (rx.len == 5U));
    for (uint32_t b = 0U; b < 5U; b++) {
        assert(rx.data[b] == msg5[b]);
    }
    for (uint32_t b = 5U; b < IPC_MAX_PAYLOAD; b++) {
        assert(rx.data[b] == 0U);
    }

    /* Case 4, 5, 6, 10: Fill all 16 slots alternately by PID 1 and PID 2, verify full -EAGAIN */
    for (uint32_t i = 0U; i < IPC_RING_CAP; i++) {
        if ((i % 2U) == 0U) {
            if (proc_current() != p1) {
                (void)proc_apply_event(p2, PROC_EV_PREEMPT);
                (void)proc_apply_event(p1, PROC_EV_DISPATCH);
                proc_set_current(p1);
            }
        } else {
            (void)proc_apply_event(p1, PROC_EV_PREEMPT);
            (void)proc_apply_event(p2, PROC_EV_DISPATCH);
            proc_set_current(p2);
        }
        uint8_t payload[IPC_MAX_PAYLOAD];
        memset(payload, (int)(0x20U + i), IPC_MAX_PAYLOAD);
        memcpy(ubuf + tx_off, payload, IPC_MAX_PAYLOAD);
        assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, IPC_MAX_PAYLOAD, IPC_FLAG_NONBLOCK) == 0);
    }
    assert(ch->count == IPC_RING_CAP);
    assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, 4U, IPC_FLAG_NONBLOCK) == -EAGAIN);
    assert(ch->count == IPC_RING_CAP);

    /* Switch back to p1 as RUNNING receiver */
    (void)proc_apply_event(p2, PROC_EV_PREEMPT);
    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    proc_set_current(p1);

    /* Case 4.6: Copy-to-user failure must preserve queued message */
    assert(ipc_recv(IPC_DEFAULT_PORT, &sp, TEST_USPACE_BYTES - 8U,
                    sizeof(struct ipc_msg), IPC_FLAG_NONBLOCK) == -EFAULT);
    assert(ch->count == IPC_RING_CAP);

    /* Drain 16 packets and check FIFO + kernel-assigned sender_pid */
    for (uint32_t i = 0U; i < IPC_RING_CAP; i++) {
        assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg),
                        IPC_FLAG_NONBLOCK) == 0);
        memcpy(&rx, ubuf + rx_off, sizeof(rx));
        const uint32_t exp_pid = ((i % 2U) == 0U) ? p1->pid : p2->pid;
        assert((rx.sender_pid == exp_pid) && (rx.len == IPC_MAX_PAYLOAD));
        assert(rx.data[0] == (uint8_t)(0x20U + i));
    }
    assert(ch->count == 0U);

    /* Case 9: Wraparound across 50 total messages with partial-full ring state */
    for (uint32_t seq = 0U; seq < 10U; seq++) {
        ubuf[tx_off] = (uint8_t)(seq + 1U);
        assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, 1U, IPC_FLAG_NONBLOCK) == 0);
    }
    for (uint32_t seq = 10U; seq < 50U; seq++) {
        ubuf[tx_off] = (uint8_t)(seq + 1U);
        assert(ipc_send(IPC_DEFAULT_PORT, &sp, tx_off, 1U, IPC_FLAG_NONBLOCK) == 0);
        assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg),
                        IPC_FLAG_NONBLOCK) == 0);
        memcpy(&rx, ubuf + rx_off, sizeof(rx));
        assert((rx.len == 1U) && (rx.data[0] == (uint8_t)(seq - 10U + 1U)));
    }
    for (uint32_t seq = 40U; seq < 50U; seq++) {
        assert(ipc_recv(IPC_DEFAULT_PORT, &sp, rx_off, sizeof(struct ipc_msg),
                        IPC_FLAG_NONBLOCK) == 0);
        memcpy(&rx, ubuf + rx_off, sizeof(rx));
        assert((rx.len == 1U) && (rx.data[0] == (uint8_t)(seq + 1U)));
    }
    assert((ch->count == 0U) && (ch->head == ch->tail));
}

/* 12-17: Wait queue FIFO, duplicate rejection, stale/invalid identity, slot reuse, exit cleanup */
static void test_waitq_identity_reuse_and_exit_cleanup(void)
{
    reset_env();

    struct pcb *const p1 = proc_alloc("w1", 0U);
    struct pcb *const p2 = proc_alloc("w2", 0U);
    struct pcb *const p3 = proc_alloc("w3", 0U);
    assert((p1 != NULL) && (p2 != NULL) && (p3 != NULL));

    (void)proc_apply_event(p1, PROC_EV_ADMIT);
    (void)proc_apply_event(p2, PROC_EV_ADMIT);
    (void)proc_apply_event(p3, PROC_EV_ADMIT);

    struct kwaitq *const send_q = ipc_test_waitq(IPC_DEFAULT_PORT, true);
    assert(send_q != NULL);

    /* Case 13: Duplicate & invalid push prevention */
    assert(!kwaitq_push(send_q, 0U, 1U));
    assert(!kwaitq_push(send_q, MAX_PROCS, 1U));
    assert(!kwaitq_push(send_q, 1U, 0U));
    assert(kwaitq_push(send_q, p1->slot, p1->pid));
    assert(!kwaitq_push(send_q, p1->slot, p1->pid));
    assert(send_q->len == 1U);
    assert(kwaitq_push(send_q, p2->slot, p2->pid));
    assert(kwaitq_push(send_q, p3->slot, p3->pid));
    assert(send_q->len == 3U);

    /* Case 12: Removing middle entry preserves FIFO order p1 -> p3 */
    assert(kwaitq_remove(send_q, p2->slot, p2->pid));
    assert(!kwaitq_remove(send_q, p2->slot, p2->pid));
    assert(send_q->len == 2U);

    /* Block p1 and p3 on IPC_SEND */
    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    p1->wait_reason = (uint32_t)PROC_WAIT_IPC_SEND;
    (void)proc_apply_event(p1, PROC_EV_BLOCK);

    (void)proc_apply_event(p3, PROC_EV_DISPATCH);
    p3->wait_reason = (uint32_t)PROC_WAIT_IPC_SEND;
    (void)proc_apply_event(p3, PROC_EV_BLOCK);

    assert(kwaitq_wake_one(send_q, PROC_WAIT_IPC_SEND, NULL));
    assert(p1->state == (uint32_t)PROC_READY);
    assert(p3->state == (uint32_t)PROC_BLOCKED);
    assert(kwaitq_wake_one(send_q, PROC_WAIT_IPC_SEND, NULL));
    assert(p3->state == (uint32_t)PROC_READY);
    assert(!kwaitq_wake_one(send_q, PROC_WAIT_IPC_SEND, NULL));

    /* Case 14 & 15: Inject invalid slot, wrong state, wrong wait_reason, and stale PID */
    assert(kwaitq_push(send_q, p2->slot, 9999U)); /* Stale PID for slot 2 */
    send_q->entries[send_q->len++] = (struct kwaitq_entry){0U, 1U}; /* Invalid slot 0 */
    send_q->entries[send_q->len++] = (struct kwaitq_entry){MAX_PROCS + 2U, 1U}; /* OOB */
    assert(kwaitq_push(send_q, p1->slot, p1->pid)); /* READY, not BLOCKED */
    assert(!kwaitq_wake_one(send_q, PROC_WAIT_IPC_SEND, NULL));
    assert((send_q->len == 0U) && (p1->state == (uint32_t)PROC_READY));
    assert(p2->state == (uint32_t)PROC_READY);

    /* Case 16: PCB slot reuse safety */
    (void)proc_apply_event(p2, PROC_EV_DISPATCH);
    p2->wait_reason = (uint32_t)PROC_WAIT_IPC_SEND;
    (void)proc_apply_event(p2, PROC_EV_BLOCK);
    const uint32_t old_slot = p2->slot;
    const uint32_t old_pid = p2->pid;
    (void)proc_apply_event(p2, PROC_EV_KILL);
    proc_free(p2);

    /* Allocate new process reusing same slot, block on SLEEP */
    struct pcb *const reused = proc_alloc("reused", 0U);
    assert((reused != NULL) && (reused->slot == old_slot) && (reused->pid != old_pid));
    (void)proc_apply_event(reused, PROC_EV_ADMIT);
    (void)proc_apply_event(reused, PROC_EV_DISPATCH);
    reused->wait_reason = (uint32_t)PROC_WAIT_SLEEP;
    reused->wake_tick = 77U;
    (void)proc_apply_event(reused, PROC_EV_BLOCK);

    /* Even if stale {old_slot, old_pid} remained queued, wake_one must reject it */
    assert(kwaitq_push(send_q, old_slot, old_pid));
    assert(!kwaitq_wake_one(send_q, PROC_WAIT_IPC_SEND, NULL));
    assert(reused->state == (uint32_t)PROC_BLOCKED);

    /* Wrong wait_reason check (IPC_RECV vs IPC_SEND) even with matching PID */
    assert(kwaitq_push(send_q, reused->slot, reused->pid));
    assert(!kwaitq_wake_one(send_q, PROC_WAIT_IPC_SEND, NULL));
    assert(reused->state == (uint32_t)PROC_BLOCKED);

    /* Case 17: Process exit (PROC_EV_KILL -> ZOMBIE & proc_free) auto-cleans wait queues */
    (void)proc_apply_event(p1, PROC_EV_DISPATCH);
    p1->wait_reason = (uint32_t)PROC_WAIT_IPC_SEND;
    (void)proc_apply_event(p1, PROC_EV_BLOCK);
    assert(kwaitq_push(send_q, p1->slot, p1->pid));
    assert(kwaitq_contains(send_q, p1->slot, p1->pid));

    struct kwaitq *const recv_q = ipc_test_waitq(IPC_DEFAULT_PORT, false);
    assert(kwaitq_push(recv_q, reused->slot, reused->pid));

    (void)proc_apply_event(p1, PROC_EV_KILL);
    assert(!kwaitq_contains(send_q, p1->slot, p1->pid));
    assert(send_q->len == 0U);

    (void)proc_apply_event(reused, PROC_EV_KILL);
    assert(recv_q->len == 0U);

    /* Invariant I3 rejects unknown wait_reason or IPC waiter with wait_pid != 0 */
    (void)proc_apply_event(p3, PROC_EV_DISPATCH);
    proc_set_current(proc_find(0U));
    p3->wait_reason = 99U;
    proc_test_force_state(p3, PROC_BLOCKED);
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I3") != NULL);

    p3->wait_reason = (uint32_t)PROC_WAIT_IPC_RECV;
    p3->wait_pid = 5;
    EXPECT_PANIC(proc_check_invariants());
    assert(strstr(g_test_panic_msg, "I3") != NULL);
}

/* Blocking send/recv + full-queue wakeup + stolen-slot recheck via sched() hook */
static uint8_t s_rx_buf[TEST_USPACE_BYTES];
static uint8_t s_tx_buf[TEST_USPACE_BYTES];
static uint8_t s_thief_buf[TEST_USPACE_BYTES];
static struct pcb *g_rx = NULL;
static struct pcb *g_tx = NULL;
static struct pcb *g_thief = NULL;
static struct pcb *g_tx2 = NULL;

static void hook_block_recv_wake(void)
{
    assert(g_rx->state == (uint32_t)PROC_BLOCKED);
    assert(g_rx->wait_reason == (uint32_t)PROC_WAIT_IPC_RECV);

    const struct uspace tsp = {
        .base = (uintptr_t)s_tx_buf,
        .low = USER_CODE_OFFSET,
        .high = TEST_USPACE_BYTES
    };
    (void)proc_apply_event(g_tx, PROC_EV_DISPATCH);
    proc_set_current(g_tx);
    s_tx_buf[USER_CODE_OFFSET] = 0xB1U;
    s_tx_buf[USER_CODE_OFFSET + 1U] = 0xB2U;
    assert(ipc_send(IPC_DEFAULT_PORT, &tsp, USER_CODE_OFFSET, 2U, IPC_FLAG_NONBLOCK) == 0);
    assert(g_rx->state == (uint32_t)PROC_READY);

    (void)proc_apply_event(g_tx, PROC_EV_PREEMPT);
    (void)proc_apply_event(g_rx, PROC_EV_DISPATCH);
    proc_set_current(g_rx);
}

static void hook_block_send_wake(void)
{
    assert(g_tx->state == (uint32_t)PROC_BLOCKED);
    assert(g_tx->wait_reason == (uint32_t)PROC_WAIT_IPC_SEND);

    const struct uspace rsp = {
        .base = (uintptr_t)s_rx_buf,
        .low = USER_CODE_OFFSET,
        .high = TEST_USPACE_BYTES
    };
    (void)proc_apply_event(g_rx, PROC_EV_DISPATCH);
    proc_set_current(g_rx);
    assert(ipc_recv(IPC_DEFAULT_PORT, &rsp, USER_CODE_OFFSET,
                    sizeof(struct ipc_msg), IPC_FLAG_NONBLOCK) == 0);
    struct ipc_msg m;
    memcpy(&m, s_rx_buf + USER_CODE_OFFSET, sizeof(m));
    assert((m.len == 1U) && (m.data[0] == 0U));
    assert(g_tx->state == (uint32_t)PROC_READY);

    (void)proc_apply_event(g_rx, PROC_EV_PREEMPT);
    (void)proc_apply_event(g_tx, PROC_EV_DISPATCH);
    proc_set_current(g_tx);
}

static void hook_stolen_wakeup_recheck(void)
{
    assert(g_rx->state == (uint32_t)PROC_BLOCKED);
    assert(g_rx->wait_reason == (uint32_t)PROC_WAIT_IPC_RECV);

    if (s_sched_calls == 1U) {
        /* Call 1: g_tx sends 0x66 (waking g_rx -> READY), then g_thief steals it! */
        const struct uspace tsp = {
            .base = (uintptr_t)s_tx_buf,
            .low = USER_CODE_OFFSET,
            .high = TEST_USPACE_BYTES
        };
        (void)proc_apply_event(g_tx, PROC_EV_DISPATCH);
        proc_set_current(g_tx);
        s_tx_buf[USER_CODE_OFFSET] = 0x66U;
        assert(ipc_send(IPC_DEFAULT_PORT, &tsp, USER_CODE_OFFSET, 1U, IPC_FLAG_NONBLOCK) == 0);
        assert(g_rx->state == (uint32_t)PROC_READY);
        (void)proc_apply_event(g_tx, PROC_EV_PREEMPT);

        const struct uspace thsp = {
            .base = (uintptr_t)s_thief_buf,
            .low = USER_CODE_OFFSET,
            .high = TEST_USPACE_BYTES
        };
        (void)proc_apply_event(g_thief, PROC_EV_DISPATCH);
        proc_set_current(g_thief);
        assert(ipc_recv(IPC_DEFAULT_PORT, &thsp, USER_CODE_OFFSET,
                        sizeof(struct ipc_msg), IPC_FLAG_NONBLOCK) == 0);
        struct ipc_msg stolen;
        memcpy(&stolen, s_thief_buf + USER_CODE_OFFSET, sizeof(stolen));
        assert((stolen.len == 1U) && (stolen.data[0] == 0x66U));
        (void)proc_apply_event(g_thief, PROC_EV_PREEMPT);

        /* Resume g_rx on empty queue -> ipc_recv MUST recheck and block a 2nd time! */
        (void)proc_apply_event(g_rx, PROC_EV_DISPATCH);
        proc_set_current(g_rx);
        return;
    }

    assert(s_sched_calls == 2U);
    const struct uspace t2sp = {
        .base = (uintptr_t)s_tx_buf,
        .low = USER_CODE_OFFSET,
        .high = TEST_USPACE_BYTES
    };
    (void)proc_apply_event(g_tx2, PROC_EV_DISPATCH);
    proc_set_current(g_tx2);
    s_tx_buf[USER_CODE_OFFSET] = 0x77U;
    assert(ipc_send(IPC_DEFAULT_PORT, &t2sp, USER_CODE_OFFSET, 1U, IPC_FLAG_NONBLOCK) == 0);
    assert(g_rx->state == (uint32_t)PROC_READY);
    (void)proc_apply_event(g_tx2, PROC_EV_PREEMPT);

    (void)proc_apply_event(g_rx, PROC_EV_DISPATCH);
    proc_set_current(g_rx);
}

static void test_blocking_sched_and_recheck(void)
{
    reset_env();
    memset(s_rx_buf, 0, sizeof(s_rx_buf));
    memset(s_tx_buf, 0, sizeof(s_tx_buf));

    const struct uspace rsp = {
        .base = (uintptr_t)s_rx_buf,
        .low = USER_CODE_OFFSET,
        .high = TEST_USPACE_BYTES
    };
    const struct uspace tsp = {
        .base = (uintptr_t)s_tx_buf,
        .low = USER_CODE_OFFSET,
        .high = TEST_USPACE_BYTES
    };

    g_rx = proc_alloc("receiver", 0U);
    g_tx = proc_alloc("sender", 0U);
    assert((g_rx != NULL) && (g_tx != NULL));
    (void)proc_apply_event(g_rx, PROC_EV_ADMIT);
    (void)proc_apply_event(g_tx, PROC_EV_ADMIT);

    /* 1. Blocking receive on empty queue wakes cleanly when sender posts */
    (void)proc_apply_event(g_rx, PROC_EV_DISPATCH);
    proc_set_current(g_rx);
    s_sched_hook = hook_block_recv_wake;
    assert(ipc_recv(IPC_DEFAULT_PORT, &rsp, USER_CODE_OFFSET,
                    sizeof(struct ipc_msg), IPC_FLAG_NONE) == 0);
    assert(s_sched_calls == 1U);
    struct ipc_msg m;
    memcpy(&m, s_rx_buf + USER_CODE_OFFSET, sizeof(m));
    assert((m.sender_pid == g_tx->pid) && (m.len == 2U) &&
           (m.data[0] == 0xB1U) && (m.data[1] == 0xB2U));
    (void)proc_apply_event(g_rx, PROC_EV_PREEMPT);

    /* 2. Blocking send on full queue wakes cleanly when receiver consumes */
    (void)proc_apply_event(g_tx, PROC_EV_DISPATCH);
    proc_set_current(g_tx);
    s_sched_hook = hook_block_send_wake;
    for (uint32_t i = 0U; i < IPC_RING_CAP + 1U; i++) {
        s_tx_buf[USER_CODE_OFFSET] = (uint8_t)i;
        assert(ipc_send(IPC_DEFAULT_PORT, &tsp, USER_CODE_OFFSET, 1U, IPC_FLAG_NONE) == 0);
    }
    assert(s_sched_calls == 2U);
    assert(ipc_test_channel(IPC_DEFAULT_PORT)->count == IPC_RING_CAP);
    (void)proc_apply_event(g_tx, PROC_EV_PREEMPT);

    /* 3. Stolen-wakeup race recheck: wait_rx woken on empty queue reblocks until tx2 sends */
    reset_env();
    memset(s_rx_buf, 0, sizeof(s_rx_buf));
    memset(s_tx_buf, 0, sizeof(s_tx_buf));
    memset(s_thief_buf, 0, sizeof(s_thief_buf));

    g_rx = proc_alloc("wait_rx", 0U);
    g_tx = proc_alloc("tx1", 0U);
    g_thief = proc_alloc("thief_rx", 0U);
    g_tx2 = proc_alloc("tx2", 0U);
    assert((g_rx != NULL) && (g_tx != NULL) && (g_thief != NULL) && (g_tx2 != NULL));
    (void)proc_apply_event(g_rx, PROC_EV_ADMIT);
    (void)proc_apply_event(g_tx, PROC_EV_ADMIT);
    (void)proc_apply_event(g_thief, PROC_EV_ADMIT);
    (void)proc_apply_event(g_tx2, PROC_EV_ADMIT);

    (void)proc_apply_event(g_rx, PROC_EV_DISPATCH);
    proc_set_current(g_rx);
    s_sched_hook = hook_stolen_wakeup_recheck;
    assert(ipc_recv(IPC_DEFAULT_PORT, &rsp, USER_CODE_OFFSET,
                    sizeof(struct ipc_msg), IPC_FLAG_NONE) == 0);
    assert(s_sched_calls == 2U);
    memcpy(&m, s_rx_buf + USER_CODE_OFFSET, sizeof(m));
    assert((m.sender_pid == g_tx2->pid) && (m.len == 1U) && (m.data[0] == 0x77U));
    assert(ipc_test_channel(IPC_DEFAULT_PORT)->count == 0U);
}

int main(void)
{
    test_layout_init_and_bounds();
    test_ring_fifo_validation_wrap_and_zero_len();
    test_waitq_identity_reuse_and_exit_cleanup();
    test_blocking_sched_and_recheck();

    printf("test_ipc: ALL PASS\n");
    return 0;
}
