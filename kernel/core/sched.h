/*
 * MyOS Preemptive Round-Robin Scheduler Core (Experiments 8a + 9)
 *
 * Implements xv6-style scheduler context switching (ADR-021),
 * interrupt-disabled concurrency (ADR-022), deterministic
 * slot-order dispatch (ADR-023), and deferred Ring-3 timer preemption (Exp 9).
 */

#ifndef MYOS_CORE_SCHED_H
#define MYOS_CORE_SCHED_H

#include "core/pcb.h"
#include <stdbool.h>
#include <stdint.h>

/* Fixed per-dispatch time slice at 100 Hz PIT frequency (~30 ms). */
#define SCHED_QUANTUM_TICKS 3U

struct cpu_ctx;
struct trapframe;

extern struct cpu_ctx *g_sched_ctx;

int sched_pick_next(const struct pcb *table, uint32_t nslots, uint32_t last_slot);
void sched_run(void);
void sched(void);

void sched_request_resched(void);
bool sched_resched_pending(void);
void sched_account_quantum_tick(const struct trapframe *tf);
void sched_maybe_preempt(const struct trapframe *tf);

bool sched_take_exit_status(uint32_t pid, int *status_out);

#ifdef TEST_USER_SUITE
void sched_set_keep_zombie(uint32_t slot, bool keep);
#endif
#ifdef TEST_SCHED_SMASH
void sched_arm_smash_test(void);
#endif

#endif /* MYOS_CORE_SCHED_H */
