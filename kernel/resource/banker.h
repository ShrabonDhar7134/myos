/*
 * MyOS Kernel-Private Banker's Algorithm Resource Manager (Experiment 12)
 *
 * Manages three abstract resource classes (R0, R1, R2) across up to 15 user
 * processes (PCB slots 1..15; kernel PID 0 never participates). Uses IF=0
 * uniprocessor mutual exclusion (ADR-022), generic kwaitq waiters with
 * explicit pre-grant state, and checked arithmetic via ksafe.h.
 */

#ifndef MYOS_RESOURCE_BANKER_H
#define MYOS_RESOURCE_BANKER_H

#include "core/pcb.h"
#include "core/waitq.h"
#include <myos/resource.h>
#include <stdbool.h>
#include <stdint.h>

#define BANKER_MAGIC            0x424E4B30U /* "BNK0" */
#define BANKER_DEFAULT_TOTAL_R0 6U
#define BANKER_DEFAULT_TOTAL_R1 4U
#define BANKER_DEFAULT_TOTAL_R2 4U

enum banker_req_state {
    BANKER_REQ_NONE    = 0U,
    BANKER_REQ_WAITING = 1U,
    BANKER_REQ_GRANTED = 2U
};

struct banker_proc {
    bool     registered;
    uint32_t pid;
    uint32_t max[BANKER_NUM_RESOURCES];
    uint32_t allocation[BANKER_NUM_RESOURCES];
    uint32_t need[BANKER_NUM_RESOURCES];
    uint32_t req_state;
    uint32_t pending_pid;
    uint32_t pending_req[BANKER_NUM_RESOURCES];
};

struct banker_state {
    uint32_t           magic;
    bool               initialized;
    uint32_t           total[BANKER_NUM_RESOURCES];
    uint32_t           available[BANKER_NUM_RESOURCES];
    struct banker_proc procs[MAX_PROCS];
    struct kwaitq      waiters;
};

void banker_init(void);
void banker_on_proc_exec(uint32_t slot, uint32_t pid);
void banker_on_proc_exit(uint32_t slot, uint32_t pid);

int32_t banker_register(const uint32_t max_vec[BANKER_NUM_RESOURCES]);
int32_t banker_request(const uint32_t req_vec[BANKER_NUM_RESOURCES], uint32_t flags);
int32_t banker_release(const uint32_t rel_vec[BANKER_NUM_RESOURCES]);
int32_t banker_query(struct banker_query *out);

#ifdef TEST_BUILD
struct uspace;

int32_t banker_test_op(uint32_t op, const struct uspace *space,
                       uint32_t arg1, uint32_t arg2);
void banker_test_set_phase_kernel(uint32_t phase);
const struct banker_state *banker_test_state(void);
int32_t banker_test_set_totals(const uint32_t total[BANKER_NUM_RESOURCES]);
bool banker_test_is_safe(uint32_t seq_pids_out[MAX_PROCS], uint32_t *seq_len_out);
#endif

#endif /* MYOS_RESOURCE_BANKER_H */
