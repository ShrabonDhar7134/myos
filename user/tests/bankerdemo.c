/*
 * MyOS Ring-3 Banker's Algorithm Laboratory Demonstration (Experiment 12)
 *
 * Implements the deterministic three-process demonstration with Total = [6,4,4]:
 *   P0: Max = [4,3,2], Initial Allocation = [1,1,0], Initial Need = [3,2,2]
 *   P1: Max = [3,2,2], Initial Allocation = [2,0,1], Initial Need = [1,2,1]
 *   P2: Max = [5,1,3], Initial Allocation = [2,1,1], Initial Need = [3,0,2]
 *   Initial Available = [1,2,2], Initial Safe Sequence: <P1, P2, P0>
 *
 * Verifies Cases 1..5, query privacy, error codes, exact rollback, blocking +
 * pre-grant without double allocation, and resource conservation.
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/resource.h>
#include <myos/sync.h>
#include <myos/syscall.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BAD_USER_PTR   0x00000100U
#define BAD_KERNEL_PTR 0xC0000000U
#define POLL_YIELD_MAX 500U

static __attribute__((noreturn)) void fail_step(const char *label, int rc)
{
    user_puts("bankerdemo FAIL: ");
    user_puts(label);
    user_puts(" rc=");
    if (rc < 0) {
        user_puts("-");
        user_put_u32((uint32_t)(-rc));
    } else {
        user_put_u32((uint32_t)rc);
    }
    user_puts("\n");
    sys_exit(1);
}

static int res_snapshot(struct banker_snapshot *out)
{
    return (int)syscall3(SYS_RES_TEST_OP, RES_TEST_OP_SNAPSHOT,
                         (uint32_t)(uintptr_t)out,
                         (uint32_t)sizeof(*out));
}

static void put_vec3(const uint32_t v[BANKER_NUM_RESOURCES])
{
    user_puts("[");
    user_put_u32(v[0]);
    user_puts(",");
    user_put_u32(v[1]);
    user_puts(",");
    user_put_u32(v[2]);
    user_puts("]");
}

static bool vec_eq3(const uint32_t a[BANKER_NUM_RESOURCES],
                    const uint32_t b[BANKER_NUM_RESOURCES])
{
    return (a[0] == b[0]) && (a[1] == b[1]) && (a[2] == b[2]);
}

static bool bytes_eq(const void *a, const void *b, size_t len)
{
    const uint8_t *const pa = (const uint8_t *)a;
    const uint8_t *const pb = (const uint8_t *)b;
    for (size_t i = 0U; i < len; i++) {
        if (pa[i] != pb[i]) {
            return false;
        }
    }
    return true;
}

static uint32_t find_slot_by_pid(const struct banker_snapshot *snap, pid_t pid)
{
    for (uint32_t i = 1U; i < BANKER_MAX_PROCS; i++) {
        if (snap->procs[i].registered && (snap->procs[i].pid == (uint32_t)pid)) {
            return i;
        }
    }
    return 0U;
}

static const char *label_for_pid(pid_t pid, pid_t p0, pid_t p1, pid_t p2)
{
    if (pid == p0) {
        return "P0";
    }
    if (pid == p1) {
        return "P1";
    }
    if (pid == p2) {
        return "P2";
    }
    return "?";
}

static void print_snapshot(const char *tag, const struct banker_snapshot *snap,
                           pid_t p0, pid_t p1, pid_t p2)
{
    user_puts("bankerdemo: ");
    user_puts(tag);
    user_puts(" Avail=");
    put_vec3(snap->available);
    user_puts(" Safe=");
    user_put_u32(snap->safe);
    if (snap->safe_seq_len > 0U) {
        user_puts(" Seq=<");
        for (uint32_t i = 0U; i < snap->safe_seq_len; i++) {
            if (i > 0U) {
                user_puts(", ");
            }
            user_puts(label_for_pid((pid_t)snap->safe_seq_pids[i], p0, p1, p2));
        }
        user_puts(">");
    }
    user_puts("\n");

    const pid_t pids[3] = {p0, p1, p2};
    const char *const names[3] = {"P0", "P1", "P2"};
    for (uint32_t k = 0U; k < 3U; k++) {
        const uint32_t slot = find_slot_by_pid(snap, pids[k]);
        if (slot == 0U) {
            continue;
        }
        const struct banker_proc_snapshot *const ps = &snap->procs[slot];
        user_puts("  ");
        user_puts(names[k]);
        user_puts("(pid=");
        user_put_u32(ps->pid);
        user_puts(") Max=");
        put_vec3(ps->max);
        user_puts(" Alloc=");
        put_vec3(ps->allocation);
        user_puts(" Need=");
        put_vec3(ps->need);
        user_puts("\n");
    }
}

static bool verify_sequence_valid(const struct banker_snapshot *snap,
                                  const pid_t order[3])
{
    uint32_t work[BANKER_NUM_RESOURCES];
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        work[r] = snap->available[r];
    }
    for (uint32_t k = 0U; k < 3U; k++) {
        const uint32_t slot = find_slot_by_pid(snap, order[k]);
        if (slot == 0U) {
            return false;
        }
        const struct banker_proc_snapshot *const ps = &snap->procs[slot];
        for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
            if (ps->need[r] > work[r]) {
                return false;
            }
            work[r] += ps->allocation[r];
        }
    }
    return true;
}

static void assert_conservation(const struct banker_snapshot *snap)
{
    for (uint32_t r = 0U; r < BANKER_NUM_RESOURCES; r++) {
        uint32_t sum = snap->available[r];
        for (uint32_t i = 1U; i < BANKER_MAX_PROCS; i++) {
            if (snap->procs[i].registered) {
                sum += snap->procs[i].allocation[r];
            }
        }
        if (sum != snap->total[r]) {
            fail_step("conservation", (int)r);
        }
    }
}

static void run_p0(uint32_t s_go, uint32_t s_done)
{
    const uint32_t max0[3] = {4U, 3U, 2U};
    const uint32_t init0[3] = {1U, 1U, 0U};
    const uint32_t req_unsafe[3] = {0U, 1U, 1U};

    if ((res_register(max0, BANKER_NUM_RESOURCES) != 0) ||
        (res_request(init0, BANKER_NUM_RESOURCES, BANKER_FLAG_NONE) != 0)) {
        fail_step("P0 init", 1);
    }
    if (res_register(max0, BANKER_NUM_RESOURCES) != -EBUSY) {
        fail_step("P0 double register", 2);
    }
    (void)sem_post(s_done);

    /* Case 2: non-blocking unsafe request -> -EDEADLK */
    if (sem_wait(s_go) != 0) {
        fail_step("P0 wait case2", 3);
    }
    const int rc_unsafe = res_request(req_unsafe, BANKER_NUM_RESOURCES, BANKER_FLAG_NONE);
    if (rc_unsafe != -EDEADLK) {
        fail_step("P0 case2 expected -EDEADLK", rc_unsafe);
    }
    (void)sem_post(s_done);

    /* Case 5: blocking request [0,1,1] -> blocks, then pre-granted without double alloc */
    if (sem_wait(s_go) != 0) {
        fail_step("P0 wait case5", 4);
    }
    const int rc_blk = res_request(req_unsafe, BANKER_NUM_RESOURCES, BANKER_FLAG_BLOCK);
    if (rc_blk != 0) {
        fail_step("P0 case5 block request", rc_blk);
    }
    struct banker_query q;
    if ((res_query(&q, sizeof(q)) != 0) || (q.registered != 1U) ||
        !vec_eq3(q.allocation, (const uint32_t[3]){1U, 2U, 1U}) ||
        !vec_eq3(q.need, (const uint32_t[3]){3U, 1U, 1U})) {
        fail_step("P0 post-wake query mismatch", 5);
    }
    (void)sem_post(s_done);

    /* Wait for coordinator signal before exiting */
    (void)sem_wait(s_go);
    sys_exit(0);
}

static void run_p1(uint32_t s_go, uint32_t s_done)
{
    const uint32_t max1[3] = {3U, 2U, 2U};
    const uint32_t init1[3] = {2U, 0U, 1U};
    const uint32_t req_safe[3] = {1U, 0U, 1U};
    const uint32_t req_rem[3] = {0U, 2U, 0U};
    const uint32_t rel_full[3] = {3U, 2U, 2U};

    if ((res_register(max1, BANKER_NUM_RESOURCES) != 0) ||
        (res_request(init1, BANKER_NUM_RESOURCES, BANKER_FLAG_NONE) != 0)) {
        fail_step("P1 init", 1);
    }
    (void)sem_post(s_done);

    /* Case 1: safe request [1,0,1] -> 0 */
    if (sem_wait(s_go) != 0) {
        fail_step("P1 wait case1", 2);
    }
    const int rc1 = res_request(req_safe, BANKER_NUM_RESOURCES, BANKER_FLAG_NONE);
    if (rc1 != 0) {
        fail_step("P1 case1 expected 0", rc1);
    }
    struct banker_query q;
    if ((res_query(&q, sizeof(q)) != 0) ||
        !vec_eq3(q.allocation, (const uint32_t[3]){3U, 0U, 2U}) ||
        !vec_eq3(q.need, (const uint32_t[3]){0U, 2U, 0U})) {
        fail_step("P1 case1 query mismatch", 3);
    }
    (void)sem_post(s_done);

    /* Case 5: request remaining [0,2,0], verify over-release rejected, then release full [3,2,2] */
    if (sem_wait(s_go) != 0) {
        fail_step("P1 wait case5", 4);
    }
    const int rc_rem = res_request(req_rem, BANKER_NUM_RESOURCES, BANKER_FLAG_NONE);
    if (rc_rem != 0) {
        fail_step("P1 case5 remaining request", rc_rem);
    }
    if (res_release((const uint32_t[3]){1U, 3U, 0U}, BANKER_NUM_RESOURCES) != -EINVAL) {
        fail_step("P1 over-release must fail", 5);
    }
    const int rc_rel = res_release(rel_full, BANKER_NUM_RESOURCES);
    if (rc_rel != 0) {
        fail_step("P1 full release", rc_rel);
    }
    (void)sem_post(s_done);

    /* Stay registered until coordinator completes snapshot verification */
    (void)sem_wait(s_go);
    sys_exit(0);
}

static void run_p2(uint32_t s_go, uint32_t s_done)
{
    const uint32_t max2[3] = {5U, 1U, 3U};
    const uint32_t init2[3] = {2U, 1U, 1U};

    if ((res_register(max2, BANKER_NUM_RESOURCES) != 0) ||
        (res_request(init2, BANKER_NUM_RESOURCES, BANKER_FLAG_NONE) != 0)) {
        fail_step("P2 init", 1);
    }
    (void)sem_post(s_done);

    /* Case 3: request [0,1,0] exceeding Need -> -EINVAL */
    if (sem_wait(s_go) != 0) {
        fail_step("P2 wait case3", 2);
    }
    const int rc3 = res_request((const uint32_t[3]){0U, 1U, 0U},
                                BANKER_NUM_RESOURCES, BANKER_FLAG_NONE);
    if (rc3 != -EINVAL) {
        fail_step("P2 case3 expected -EINVAL", rc3);
    }
    (void)sem_post(s_done);

    /* Case 4: request [1,0,0] exceeding Available -> -EAGAIN */
    if (sem_wait(s_go) != 0) {
        fail_step("P2 wait case4", 3);
    }
    const int rc4 = res_request((const uint32_t[3]){1U, 0U, 0U},
                                BANKER_NUM_RESOURCES, BANKER_FLAG_NONE);
    if (rc4 != -EAGAIN) {
        fail_step("P2 case4 expected -EAGAIN", rc4);
    }
    (void)sem_post(s_done);

    (void)sem_wait(s_go);
    sys_exit(0);
}

static void verify_syscall_validation_from_user(void)
{
    const uint32_t dummy[3] = {0U, 0U, 0U};
    struct banker_query q;

    if (res_register(dummy, 2U) != -EINVAL) {
        fail_step("bad count register", 1);
    }
    if (res_register((const uint32_t *)(uintptr_t)BAD_USER_PTR, BANKER_NUM_RESOURCES) != -EFAULT) {
        fail_step("bad low ptr register", 2);
    }
    if (res_register((const uint32_t *)(uintptr_t)BAD_KERNEL_PTR, BANKER_NUM_RESOURCES) != -EFAULT) {
        fail_step("bad kernel ptr register", 3);
    }
    if (res_request(dummy, BANKER_NUM_RESOURCES, 0x2U) != -EINVAL) {
        fail_step("bad flags request", 4);
    }
    if (res_query(&q, sizeof(q) - 1U) != -EINVAL) {
        fail_step("bad query len", 5);
    }
    if (res_query((struct banker_query *)(uintptr_t)BAD_USER_PTR, sizeof(q)) != -EFAULT) {
        fail_step("bad query ptr", 6);
    }
    if ((res_query(&q, sizeof(q)) != 0) || (q.registered != 0U) ||
        !vec_eq3(q.max, dummy) || !vec_eq3(q.allocation, dummy) || !vec_eq3(q.need, dummy)) {
        fail_step("unregistered query privacy", 7);
    }
}

int main(void)
{
    uint32_t s_p0_go = SYNC_INVALID_HANDLE;
    uint32_t s_p1_go = SYNC_INVALID_HANDLE;
    uint32_t s_p2_go = SYNC_INVALID_HANDLE;
    uint32_t s_done = SYNC_INVALID_HANDLE;
    if ((sem_create(&s_p0_go, 0U) != 0) || (sem_create(&s_p1_go, 0U) != 0) ||
        (sem_create(&s_p2_go, 0U) != 0) || (sem_create(&s_done, 0U) != 0)) {
        fail_step("sem_create", 1);
    }

    const pid_t p0 = sys_fork();
    if (p0 < 0) {
        fail_step("fork P0", (int)p0);
    }
    if (p0 == 0) {
        run_p0(s_p0_go, s_done);
    }
    (void)sem_wait(s_done);

    const pid_t p1 = sys_fork();
    if (p1 < 0) {
        fail_step("fork P1", (int)p1);
    }
    if (p1 == 0) {
        run_p1(s_p1_go, s_done);
    }
    (void)sem_wait(s_done);

    const pid_t p2 = sys_fork();
    if (p2 < 0) {
        fail_step("fork P2", (int)p2);
    }
    if (p2 == 0) {
        run_p2(s_p2_go, s_done);
    }
    (void)sem_wait(s_done);

    verify_syscall_validation_from_user();

    struct banker_snapshot snap;
    if (res_snapshot(&snap) != 0) {
        fail_step("initial snapshot", 1);
    }
    assert_conservation(&snap);
    if (!vec_eq3(snap.total, (const uint32_t[3]){6U, 4U, 4U}) ||
        !vec_eq3(snap.available, (const uint32_t[3]){1U, 2U, 2U}) ||
        (snap.safe != 1U) || (snap.safe_seq_len != 3U) ||
        !verify_sequence_valid(&snap, (const pid_t[3]){p1, p2, p0})) {
        fail_step("initial state check", 2);
    }
    print_snapshot("initial", &snap, p0, p1, p2);
    user_puts("bankerdemo: initial_safe_seq <P1, P2, P0> verified\n");

    /* Case 1: P1 safe request [1,0,1] */
    (void)sem_post(s_p1_go);
    (void)sem_wait(s_done);
    if (res_snapshot(&snap) != 0) {
        fail_step("case1 snapshot", 3);
    }
    assert_conservation(&snap);
    if (!vec_eq3(snap.available, (const uint32_t[3]){0U, 2U, 1U}) || (snap.safe != 1U)) {
        fail_step("case1 available check", 4);
    }
    print_snapshot("case1_after_P1_[1,0,1]", &snap, p0, p1, p2);
    user_puts("bankerdemo: case1_safe_request ok\n");

    /* Case 2: P0 unsafe request [0,1,1] -> -EDEADLK + exact rollback */
    struct banker_snapshot before_case2;
    if (res_snapshot(&before_case2) != 0) {
        fail_step("case2 before snapshot", 5);
    }
    (void)sem_post(s_p0_go);
    (void)sem_wait(s_done);
    if (res_snapshot(&snap) != 0) {
        fail_step("case2 after snapshot", 6);
    }
    if (!bytes_eq(&before_case2, &snap, sizeof(snap))) {
        fail_step("case2 rollback mismatch", 7);
    }
    user_puts("bankerdemo: case2_unsafe_rollback ok (-EDEADLK)\n");

    /* Case 3: P2 exceeds Need [0,1,0] -> -EINVAL */
    (void)sem_post(s_p2_go);
    (void)sem_wait(s_done);
    user_puts("bankerdemo: case3_exceed_need ok (-EINVAL)\n");

    /* Case 4: P2 exceeds Available [1,0,0] -> -EAGAIN */
    (void)sem_post(s_p2_go);
    (void)sem_wait(s_done);
    user_puts("bankerdemo: case4_exceed_avail ok (-EAGAIN)\n");

    /* Case 5: P0 blocks on [0,1,1], P1 requests [0,2,0] and releases [3,2,2], P0 pre-granted */
    (void)sem_post(s_p0_go);
    uint32_t p0_slot = find_slot_by_pid(&snap, p0);
    bool observed_blocked = false;
    for (uint32_t poll = 0U; poll < POLL_YIELD_MAX; poll++) {
        (void)sys_yield();
        if (res_snapshot(&snap) != 0) {
            fail_step("case5 poll snapshot", 8);
        }
        if ((snap.waiter_count == 1U) &&
            (snap.procs[p0_slot].req_state == BANKER_SNAP_REQ_WAITING)) {
            observed_blocked = true;
            break;
        }
    }
    if (!observed_blocked) {
        fail_step("case5 P0 did not block", 9);
    }
    user_puts("bankerdemo: case5_P0_blocked\n");

    (void)sem_post(s_p1_go);
    (void)sem_wait(s_done); /* P1 finished [0,2,0] + release [3,2,2] */
    (void)sem_wait(s_done); /* P0 woke, verified no double alloc, posted done */

    if (res_snapshot(&snap) != 0) {
        fail_step("case5 final snapshot", 10);
    }
    assert_conservation(&snap);
    const uint32_t s0 = find_slot_by_pid(&snap, p0);
    const uint32_t s1 = find_slot_by_pid(&snap, p1);
    const uint32_t s2 = find_slot_by_pid(&snap, p2);
    if ((s0 == 0U) || (s1 == 0U) || (s2 == 0U) ||
        (snap.waiter_count != 0U) || (snap.safe != 1U) || (snap.safe_seq_len != 3U) ||
        !vec_eq3(snap.available, (const uint32_t[3]){3U, 1U, 2U}) ||
        !vec_eq3(snap.procs[s0].allocation, (const uint32_t[3]){1U, 2U, 1U}) ||
        !vec_eq3(snap.procs[s1].allocation, (const uint32_t[3]){0U, 0U, 0U}) ||
        !vec_eq3(snap.procs[s1].need, (const uint32_t[3]){3U, 2U, 2U}) ||
        !vec_eq3(snap.procs[s2].allocation, (const uint32_t[3]){2U, 1U, 1U}) ||
        !verify_sequence_valid(&snap, (const pid_t[3]){p0, p2, p1})) {
        fail_step("case5 post-pregrant state mismatch", 11);
    }
    print_snapshot("case5_after_P0_pregrant", &snap, p0, p1, p2);
    user_puts("bankerdemo: case5_block_pregrant ok (<P0, P2, P1> verified)\n");

    /* Release P0, P1, P2 and reap */
    (void)sem_post(s_p0_go);
    (void)sem_post(s_p1_go);
    (void)sem_post(s_p2_go);
    int st0 = -1;
    int st1 = -1;
    int st2 = -1;
    if ((waitpid(p0, &st0, 0) != p0) || (st0 != 0) ||
        (waitpid(p1, &st1, 0) != p1) || (st1 != 0) ||
        (waitpid(p2, &st2, 0) != p2) || (st2 != 0)) {
        fail_step("reap children", 12);
    }

    (void)sem_destroy(s_p0_go);
    (void)sem_destroy(s_p1_go);
    (void)sem_destroy(s_p2_go);
    (void)sem_destroy(s_done);

    if (res_snapshot(&snap) != 0) {
        fail_step("final snapshot", 13);
    }
    assert_conservation(&snap);
    if (!vec_eq3(snap.available, (const uint32_t[3]){6U, 4U, 4U}) ||
        (snap.waiter_count != 0U)) {
        fail_step("final reclaim mismatch", 14);
    }
    user_puts("bankerdemo: ALL PASS\n");
    return 0;
}
