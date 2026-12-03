/*
 * MyOS Shared Resource Allocation (Banker's Algorithm) ABI Definitions
 * (Experiment 12)
 *
 * Defines the three abstract resource classes (R0, R1, R2), blocking flags,
 * production query struct, and TEST_BUILD-only diagnostic snapshot layout
 * shared between kernel and userland per ADR-005 / ADR-006.
 */

#ifndef MYOS_RESOURCE_H
#define MYOS_RESOURCE_H

#include <stddef.h>
#include <stdint.h>

#define BANKER_NUM_RESOURCES    3U
#define BANKER_MAX_PROCS        16U

#define BANKER_FLAG_NONE        0U
#define BANKER_FLAG_BLOCK       1U
#define BANKER_FLAGS_MASK       BANKER_FLAG_BLOCK

/*
 * Production query output returned by SYS_RES_QUERY (syscall 28).
 * Exposes global Total/Available and ONLY the caller's own state.
 */
struct banker_query {
    uint32_t pid;
    uint32_t registered;
    uint32_t total[BANKER_NUM_RESOURCES];
    uint32_t available[BANKER_NUM_RESOURCES];
    uint32_t max[BANKER_NUM_RESOURCES];
    uint32_t allocation[BANKER_NUM_RESOURCES];
    uint32_t need[BANKER_NUM_RESOURCES];
};

_Static_assert(sizeof(struct banker_query) == 68U,
               "struct banker_query must be 68 bytes");
_Static_assert(offsetof(struct banker_query, pid) == 0U,
               "banker_query.pid offset");
_Static_assert(offsetof(struct banker_query, total) == 8U,
               "banker_query.total offset");
_Static_assert(offsetof(struct banker_query, available) == 20U,
               "banker_query.available offset");
_Static_assert(offsetof(struct banker_query, max) == 32U,
               "banker_query.max offset");
_Static_assert(offsetof(struct banker_query, allocation) == 44U,
               "banker_query.allocation offset");
_Static_assert(offsetof(struct banker_query, need) == 56U,
               "banker_query.need offset");

/*
 * TEST_BUILD-only sub-operations and snapshot types for SYS_RES_TEST_OP (29).
 * Production kernels always return -ENOSYS for SYS_RES_TEST_OP.
 */
#define RES_TEST_OP_SNAPSHOT    1U /* (struct banker_snapshot *out, size_t len) -> 0 */
#define RES_TEST_OP_RESET       2U /* (const uint32_t *total_opt, size_t count) -> 0 */
#define RES_TEST_OP_GET_PHASE   3U /* (uint32_t *phase_out, 0) -> 0 */

#define BANKER_SNAP_REQ_NONE    0U
#define BANKER_SNAP_REQ_WAITING 1U
#define BANKER_SNAP_REQ_GRANTED 2U

struct banker_proc_snapshot {
    uint32_t pid;
    uint32_t registered;
    uint32_t req_state;
    uint32_t max[BANKER_NUM_RESOURCES];
    uint32_t allocation[BANKER_NUM_RESOURCES];
    uint32_t need[BANKER_NUM_RESOURCES];
    uint32_t pending_req[BANKER_NUM_RESOURCES];
};

struct banker_snapshot {
    uint32_t total[BANKER_NUM_RESOURCES];
    uint32_t available[BANKER_NUM_RESOURCES];
    uint32_t safe;
    uint32_t safe_seq_len;
    uint32_t safe_seq_pids[BANKER_MAX_PROCS];
    uint32_t waiter_count;
    struct banker_proc_snapshot procs[BANKER_MAX_PROCS];
};

_Static_assert(sizeof(struct banker_proc_snapshot) == 60U,
               "struct banker_proc_snapshot must be 60 bytes");
_Static_assert(sizeof(struct banker_snapshot) == 1060U,
               "struct banker_snapshot must be 1060 bytes");

#endif /* MYOS_RESOURCE_H */
