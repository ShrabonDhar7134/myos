/*
 * MyOS Cooperative Round-Robin Scheduler Core (Experiment 8a)
 *
 * Implements xv6-style scheduler context switching (ADR-021),
 * interrupt-disabled concurrency (ADR-022), and deterministic
 * slot-order dispatch (ADR-023).
 */

#ifndef MYOS_CORE_SCHED_H
#define MYOS_CORE_SCHED_H

#include "core/pcb.h"
#include <stdbool.h>
#include <stdint.h>

struct cpu_ctx;

extern struct cpu_ctx *g_sched_ctx;

int sched_pick_next(const struct pcb *table, uint32_t nslots, uint32_t last_slot);
void sched_run(void);
void sched(void);

bool sched_take_exit_status(uint32_t pid, int *status_out);

#ifdef TEST_USER_SUITE
void sched_set_keep_zombie(uint32_t slot, bool keep);
#endif
#ifdef TEST_SCHED_SMASH
void sched_arm_smash_test(void);
#endif

#endif /* MYOS_CORE_SCHED_H */
