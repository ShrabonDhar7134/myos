/*
 * MyOS IPC Integration Test Suite (Milestone 10b)
 *
 * Exercises user-space int 0x80 IPC syscalls (sys_ipc_send / sys_ipc_recv)
 * across scenarios A through H:
 *   A. Basic transfer & FIFO ordering
 *   B. Non-blocking boundary (-EAGAIN on empty and full ring)
 *   C. Blocking receiver wake on send
 *   D. Blocking sender wake on recv
 *   E. Stolen-slot and stolen-message recheck under blocking wakeups
 *   F. Multi-producer / multi-consumer stress (16 unique messages)
 *   G. Scheduler interaction (yield, sleep, fork, waitpid, preemption)
 *   H. Error handling (ENOENT, EINVAL, EFAULT, zero-len, preserve queued msg)
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/ipc.h>
#include <myos/types.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TAG_FILL_B         0x40U
#define TAG_FILL_D         0x50U
#define TAG_FILL_E         0x60U
#define MPMC_PER_PROD      8U
#define MPMC_PROD0_BASE    1U
#define MPMC_PROD1_BASE    9U
#define MPMC_EXPECTED_SUM  136
#define SCHED_SLEEP_TICKS  2U
#define SCHED_SPIN_TICKS   5U
#define INVALID_PORT_LOW   1U
#define INVALID_PORT_HIGH  99U
#define INVALID_OP_FLAG    2U
#define BAD_KERNEL_ADDR    0xC0000000U

static __attribute__((noreturn)) void fail_step(const char *label, int code)
{
    user_puts("ipcdemo FAIL: ");
    user_puts(label);
    user_puts(" rc=");
    if (code < 0) {
        user_puts("-");
        user_put_u32((uint32_t)(-code));
    } else {
        user_put_u32((uint32_t)code);
    }
    user_puts("\n");
    sys_exit(code != 0 ? code : 1);
}

static bool bytes_match(const uint8_t *buf, const char *lit, size_t len)
{
    for (size_t i = 0U; i < len; i++) {
        if (buf[i] != (uint8_t)lit[i]) {
            return false;
        }
    }
    return true;
}

static bool tail_zeroed(const struct ipc_msg *msg, size_t len)
{
    for (size_t i = len; i < IPC_MAX_PAYLOAD; i++) {
        if (msg->data[i] != 0U) {
            return false;
        }
    }
    return true;
}

static void fill_tagged(uint32_t count, uint8_t tag, uint32_t op_flags)
{
    for (uint32_t i = 0U; i < count; i++) {
        const uint8_t pair[2] = {tag, (uint8_t)i};
        const int rc = sys_ipc_send(IPC_DEFAULT_PORT, pair, sizeof(pair), op_flags);
        if (rc != 0) {
            fail_step("fill_tagged", rc);
        }
    }
}

static void expect_tagged_one(uint8_t tag, uint8_t seq, uint32_t expected_pid)
{
    struct ipc_msg msg;
    const int rc = sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONBLOCK);
    if (rc != 0) {
        fail_step("expect_tagged_one recv", rc);
    }
    if ((msg.sender_pid != expected_pid) || (msg.len != 2U) ||
        (msg.data[0] != tag) || (msg.data[1] != seq)) {
        fail_step("expect_tagged_one mismatch", 1);
    }
}

static void expect_empty_nonblock(const char *label)
{
    struct ipc_msg msg;
    const int rc = sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONBLOCK);
    if (rc != -EAGAIN) {
        fail_step(label, rc);
    }
}

static void test_basic_transfer(void)
{
    const uint32_t me = (uint32_t)sys_getpid();
    if (sys_ipc_send(IPC_DEFAULT_PORT, "hello-ipc", 9U, IPC_FLAG_NONE) != 0) {
        fail_step("A send 1", 1);
    }
    if (sys_ipc_send(IPC_DEFAULT_PORT, "msg2", 4U, IPC_FLAG_NONE) != 0) {
        fail_step("A send 2", 2);
    }

    struct ipc_msg msg;
    if (sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE) != 0) {
        fail_step("A recv 1", 3);
    }
    if ((msg.sender_pid != me) || (msg.len != 9U) || (msg.flags != 0U) ||
        !bytes_match(msg.data, "hello-ipc", 9U) || !tail_zeroed(&msg, 9U)) {
        fail_step("A verify 1", 4);
    }
    if (sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE) != 0) {
        fail_step("A recv 2", 5);
    }
    if ((msg.len != 4U) || !bytes_match(msg.data, "msg2", 4U)) {
        fail_step("A verify 2", 6);
    }
    expect_empty_nonblock("A empty");
    user_puts("ipcdemo: A_basic_transfer ok\n");
}

static void test_nonblocking_boundary(void)
{
    const uint32_t me = (uint32_t)sys_getpid();
    expect_empty_nonblock("B initial empty");
    fill_tagged(IPC_RING_CAP, TAG_FILL_B, IPC_FLAG_NONBLOCK);

    const int full_rc = sys_ipc_send(IPC_DEFAULT_PORT, "ovf", 3U, IPC_FLAG_NONBLOCK);
    if (full_rc != -EAGAIN) {
        fail_step("B full eagain", full_rc);
    }

    expect_tagged_one(TAG_FILL_B, 0U, me);
    if (sys_ipc_send(IPC_DEFAULT_PORT, "slot16", 6U, IPC_FLAG_NONBLOCK) != 0) {
        fail_step("B refill", 1);
    }

    for (uint32_t i = 1U; i < IPC_RING_CAP; i++) {
        expect_tagged_one(TAG_FILL_B, (uint8_t)i, me);
    }

    struct ipc_msg msg;
    if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONBLOCK) != 0) ||
        (msg.len != 6U) || !bytes_match(msg.data, "slot16", 6U)) {
        fail_step("B verify slot16", 2);
    }
    expect_empty_nonblock("B end empty");
    user_puts("ipcdemo: B_nonblock_bounds ok\n");
}

static void test_blocking_recv(void)
{
    const uint32_t parent_pid = (uint32_t)sys_getpid();
    const pid_t child = sys_fork();
    if (child < 0) {
        fail_step("C fork", (int)child);
    }
    if (child == 0) {
        struct ipc_msg msg;
        const int rc = sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE);
        if ((rc != 0) || (msg.sender_pid != parent_pid) ||
            (msg.len != 9U) || !bytes_match(msg.data, "wake-recv", 9U)) {
            sys_exit(1);
        }
        sys_exit(0);
    }

    (void)sys_sleep(SCHED_SLEEP_TICKS);
    if (sys_ipc_send(IPC_DEFAULT_PORT, "wake-recv", 9U, IPC_FLAG_NONE) != 0) {
        fail_step("C send", 2);
    }
    int st = -1;
    if ((waitpid(child, &st, 0) != child) || (st != 0)) {
        fail_step("C waitpid", st);
    }
    user_puts("ipcdemo: C_blocking_recv ok\n");
}

static void test_blocking_send(void)
{
    const uint32_t me = (uint32_t)sys_getpid();
    fill_tagged(IPC_RING_CAP, TAG_FILL_D, IPC_FLAG_NONBLOCK);

    const pid_t child = sys_fork();
    if (child < 0) {
        fail_step("D fork", (int)child);
    }
    if (child == 0) {
        const int rc = sys_ipc_send(IPC_DEFAULT_PORT, "blocked-tx", 10U, IPC_FLAG_NONE);
        sys_exit(rc == 0 ? 0 : 1);
    }

    (void)sys_sleep(SCHED_SLEEP_TICKS);
    expect_tagged_one(TAG_FILL_D, 0U, me);
    int st = -1;
    if ((waitpid(child, &st, 0) != child) || (st != 0)) {
        fail_step("D waitpid", st);
    }

    for (uint32_t i = 1U; i < IPC_RING_CAP; i++) {
        expect_tagged_one(TAG_FILL_D, (uint8_t)i, me);
    }
    struct ipc_msg msg;
    if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONBLOCK) != 0) ||
        (msg.sender_pid != (uint32_t)child) || (msg.len != 10U) ||
        !bytes_match(msg.data, "blocked-tx", 10U)) {
        fail_step("D verify child msg", 2);
    }
    expect_empty_nonblock("D empty");
    user_puts("ipcdemo: D_blocking_send ok\n");
}

static void test_stolen_send_recheck(void)
{
    const uint32_t me = (uint32_t)sys_getpid();
    fill_tagged(IPC_RING_CAP, TAG_FILL_E, IPC_FLAG_NONBLOCK);

    const pid_t s1 = sys_fork();
    if (s1 < 0) {
        fail_step("E send fork", (int)s1);
    }
    if (s1 == 0) {
        const int rc = sys_ipc_send(IPC_DEFAULT_PORT, "s1-late", 7U, IPC_FLAG_NONE);
        sys_exit(rc == 0 ? 0 : 1);
    }

    (void)sys_sleep(SCHED_SLEEP_TICKS);
    expect_tagged_one(TAG_FILL_E, 0U, me);
    if (sys_ipc_send(IPC_DEFAULT_PORT, "steal-tx", 8U, IPC_FLAG_NONBLOCK) != 0) {
        fail_step("E steal slot", 2);
    }

    /* S1 is dispatched during sleep, sees ring full again, and must reblock. */
    (void)sys_sleep(SCHED_SLEEP_TICKS);
    for (uint32_t i = 1U; i < IPC_RING_CAP; i++) {
        expect_tagged_one(TAG_FILL_E, (uint8_t)i, me);
    }

    struct ipc_msg msg;
    if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE) != 0) ||
        (msg.len != 8U) || !bytes_match(msg.data, "steal-tx", 8U)) {
        fail_step("E verify steal-tx", 3);
    }
    if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE) != 0) ||
        (msg.sender_pid != (uint32_t)s1) || (msg.len != 7U) ||
        !bytes_match(msg.data, "s1-late", 7U)) {
        fail_step("E verify s1-late", 4);
    }

    int st = -1;
    if ((waitpid(s1, &st, 0) != s1) || (st != 0)) {
        fail_step("E send waitpid", st);
    }
}

static void test_stolen_recv_recheck(void)
{
    expect_empty_nonblock("E rx start");
    const pid_t r1 = sys_fork();
    if (r1 < 0) {
        fail_step("E recv fork", (int)r1);
    }
    if (r1 == 0) {
        struct ipc_msg msg;
        const int rc = sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE);
        if ((rc != 0) || (msg.len != 6U) || !bytes_match(msg.data, "for-r1", 6U)) {
            sys_exit(1);
        }
        sys_exit(0);
    }

    (void)sys_sleep(SCHED_SLEEP_TICKS);
    if (sys_ipc_send(IPC_DEFAULT_PORT, "steal-rx", 8U, IPC_FLAG_NONBLOCK) != 0) {
        fail_step("E send steal-rx", 5);
    }
    struct ipc_msg msg;
    if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONBLOCK) != 0) ||
        (msg.len != 8U) || !bytes_match(msg.data, "steal-rx", 8U)) {
        fail_step("E steal-rx", 6);
    }

    /* R1 wakes, sees queue empty again, and must reblock cleanly. */
    (void)sys_sleep(SCHED_SLEEP_TICKS);
    if (sys_ipc_send(IPC_DEFAULT_PORT, "for-r1", 6U, IPC_FLAG_NONE) != 0) {
        fail_step("E send for-r1", 7);
    }

    int st = -1;
    if ((waitpid(r1, &st, 0) != r1) || (st != 0)) {
        fail_step("E recv waitpid", st);
    }
    expect_empty_nonblock("E rx end");
    user_puts("ipcdemo: E_stolen_recheck ok\n");
}

static __attribute__((noreturn)) void run_mpmc_producer(uint8_t base_id)
{
    for (uint8_t i = 0U; i < MPMC_PER_PROD; i++) {
        const uint8_t payload[2] = {base_id, (uint8_t)(base_id + i)};
        if (sys_ipc_send(IPC_DEFAULT_PORT, payload, sizeof(payload), IPC_FLAG_NONE) != 0) {
            sys_exit(1);
        }
        (void)sys_yield();
    }
    sys_exit(0);
}

static __attribute__((noreturn)) void run_mpmc_consumer(void)
{
    int sum = 0;
    uint8_t prev0 = 0U;
    uint8_t prev1 = 0U;

    for (uint32_t i = 0U; i < MPMC_PER_PROD; i++) {
        struct ipc_msg msg;
        if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE) != 0) ||
            (msg.len != 2U)) {
            sys_exit(250);
        }
        const uint8_t id = msg.data[1];
        if (msg.data[0] == MPMC_PROD0_BASE) {
            if ((id <= prev0) || (id >= (MPMC_PROD0_BASE + MPMC_PER_PROD))) {
                sys_exit(251);
            }
            prev0 = id;
        } else if (msg.data[0] == MPMC_PROD1_BASE) {
            if ((id <= prev1) || (id >= (MPMC_PROD1_BASE + MPMC_PER_PROD))) {
                sys_exit(252);
            }
            prev1 = id;
        } else {
            sys_exit(253);
        }
        sum += (int)id;
    }
    sys_exit(sum);
}

static void test_mpmc(void)
{
    const pid_t c0 = sys_fork();
    if (c0 == 0) {
        run_mpmc_consumer();
    }
    const pid_t c1 = sys_fork();
    if (c1 == 0) {
        run_mpmc_consumer();
    }
    const pid_t p0 = sys_fork();
    if (p0 == 0) {
        run_mpmc_producer(MPMC_PROD0_BASE);
    }
    const pid_t p1 = sys_fork();
    if (p1 == 0) {
        run_mpmc_producer(MPMC_PROD1_BASE);
    }
    if ((c0 < 0) || (c1 < 0) || (p0 < 0) || (p1 < 0)) {
        fail_step("F fork", 1);
    }

    int st_p0 = -1;
    int st_p1 = -1;
    int st_c0 = -1;
    int st_c1 = -1;
    if ((waitpid(p0, &st_p0, 0) != p0) || (st_p0 != 0) ||
        (waitpid(p1, &st_p1, 0) != p1) || (st_p1 != 0) ||
        (waitpid(c0, &st_c0, 0) != c0) || (st_c0 > 240) ||
        (waitpid(c1, &st_c1, 0) != c1) || (st_c1 > 240) ||
        ((st_c0 + st_c1) != MPMC_EXPECTED_SUM)) {
        fail_step("F verify sum", st_c0 + st_c1);
    }
    expect_empty_nonblock("F end empty");
    user_puts("ipcdemo: F_mpmc ok\n");
}

static void spin_ticks(uint32_t ticks)
{
    const uint32_t start = sys_ticks();
    while ((sys_ticks() - start) < ticks) {
        __asm__ volatile("nop");
    }
}

static void test_scheduler_mix(void)
{
    const pid_t hog = sys_fork();
    if (hog < 0) {
        fail_step("G fork hog", (int)hog);
    }
    if (hog == 0) {
        spin_ticks(SCHED_SPIN_TICKS);
        sys_exit(0);
    }

    const pid_t echo = sys_fork();
    if (echo < 0) {
        fail_step("G fork echo", (int)echo);
    }
    if (echo == 0) {
        struct ipc_msg msg;
        for (uint8_t i = 0U; i < 4U; i++) {
            if (sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONE) != 0) {
                sys_exit(1);
            }
            (void)sys_yield();
            if (msg.data[0] != i) {
                sys_exit(2);
            }
        }
        sys_exit(0);
    }

    for (uint8_t i = 0U; i < 4U; i++) {
        (void)sys_sleep(1U);
        if (sys_ipc_send(IPC_DEFAULT_PORT, &i, 1U, IPC_FLAG_NONE) != 0) {
            fail_step("G send", 1);
        }
    }

    int st_hog = -1;
    int st_echo = -1;
    if ((waitpid(hog, &st_hog, 0) != hog) || (st_hog != 0) ||
        (waitpid(echo, &st_echo, 0) != echo) || (st_echo != 0)) {
        fail_step("G waitpid", 2);
    }
    expect_empty_nonblock("G end empty");
    user_puts("ipcdemo: G_sched_mix ok\n");
}

static void test_error_send_and_zero_len(void)
{
    const uint32_t me = (uint32_t)sys_getpid();
    const uint8_t sample = 0xAAU;
    uint8_t big[IPC_MAX_PAYLOAD + 1U];
    big[0] = 0U;

    if ((sys_ipc_send(INVALID_PORT_LOW, &sample, 1U, IPC_FLAG_NONE) != -ENOENT) ||
        (sys_ipc_send(INVALID_PORT_HIGH, &sample, 1U, IPC_FLAG_NONE) != -ENOENT)) {
        fail_step("H send invalid port", 1);
    }
    if (sys_ipc_send(IPC_DEFAULT_PORT, big, sizeof(big), IPC_FLAG_NONE) != -EINVAL) {
        fail_step("H send oversize", 2);
    }
    if (sys_ipc_send(IPC_DEFAULT_PORT, &sample, 1U, INVALID_OP_FLAG) != -EINVAL) {
        fail_step("H send bad flag", 3);
    }
    if ((sys_ipc_send(IPC_DEFAULT_PORT, NULL, 4U, IPC_FLAG_NONE) != -EFAULT) ||
        (sys_ipc_send(IPC_DEFAULT_PORT, (const void *)(uintptr_t)BAD_KERNEL_ADDR,
                      4U, IPC_FLAG_NONE) != -EFAULT)) {
        fail_step("H send efault", 4);
    }

    /* Zero-length sends are valid regardless of user_data pointer. */
    if ((sys_ipc_send(IPC_DEFAULT_PORT, &sample, 0U, IPC_FLAG_NONE) != 0) ||
        (sys_ipc_send(IPC_DEFAULT_PORT, NULL, 0U, IPC_FLAG_NONE) != 0)) {
        fail_step("H send zero len", 5);
    }
    for (uint32_t i = 0U; i < 2U; i++) {
        struct ipc_msg msg;
        if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONBLOCK) != 0) ||
            (msg.len != 0U) || (msg.sender_pid != me) || !tail_zeroed(&msg, 0U)) {
            fail_step("H recv zero len", 6);
        }
    }
}

static void test_error_recv_preserves_msg(void)
{
    struct ipc_msg msg;
    if ((sys_ipc_recv(INVALID_PORT_LOW, &msg, sizeof(msg), IPC_FLAG_NONBLOCK) != -ENOENT) ||
        (sys_ipc_recv(INVALID_PORT_HIGH, &msg, sizeof(msg), IPC_FLAG_NONBLOCK) != -ENOENT)) {
        fail_step("H recv invalid port", 7);
    }

    if (sys_ipc_send(IPC_DEFAULT_PORT, "preserve", 8U, IPC_FLAG_NONBLOCK) != 0) {
        fail_step("H send preserve", 8);
    }

    if ((sys_ipc_recv(IPC_DEFAULT_PORT, NULL, sizeof(msg), IPC_FLAG_NONBLOCK) != -EFAULT) ||
        (sys_ipc_recv(IPC_DEFAULT_PORT, (struct ipc_msg *)(uintptr_t)BAD_KERNEL_ADDR,
                      sizeof(msg), IPC_FLAG_NONBLOCK) != -EFAULT)) {
        fail_step("H recv efault", 9);
    }
    if (sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg) - 1U, IPC_FLAG_NONBLOCK) != -EINVAL) {
        fail_step("H recv small buf", 10);
    }
    if (sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), INVALID_OP_FLAG) != -EINVAL) {
        fail_step("H recv bad flag", 11);
    }

    if ((sys_ipc_recv(IPC_DEFAULT_PORT, &msg, sizeof(msg), IPC_FLAG_NONBLOCK) != 0) ||
        (msg.len != 8U) || !bytes_match(msg.data, "preserve", 8U)) {
        fail_step("H recv preserve intact", 12);
    }
    expect_empty_nonblock("H end empty");
    user_puts("ipcdemo: H_error_handling ok\n");
}

int main(void)
{
    test_basic_transfer();
    test_nonblocking_boundary();
    test_blocking_recv();
    test_blocking_send();
    test_stolen_send_recheck();
    test_stolen_recv_recheck();
    test_mpmc();
    test_scheduler_mix();
    test_error_send_and_zero_len();
    test_error_recv_preserves_msg();
    user_puts("ipcdemo: ALL PASS\n");
    return 0;
}
