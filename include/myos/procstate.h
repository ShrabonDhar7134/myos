/*
 * MyOS Shared Process State Definitions (ABI v1)
 *
 * Included as <myos/procstate.h> by both kernel and userland (ADR-005 / ADR-006).
 */

#ifndef MYOS_PROCSTATE_H
#define MYOS_PROCSTATE_H

#include <stdint.h>

enum proc_state {
    PROC_UNUSED  = 0U,
    PROC_NEW     = 1U,
    PROC_READY   = 2U,
    PROC_RUNNING = 3U,
    PROC_BLOCKED = 4U,
    PROC_ZOMBIE  = 5U
};

#define PROC_STATE_COUNT 6U

static inline const char *proc_state_name(uint32_t state)
{
    switch (state) {
    case PROC_UNUSED:
        return "UNUSED";
    case PROC_NEW:
        return "NEW";
    case PROC_READY:
        return "READY";
    case PROC_RUNNING:
        return "RUNNING";
    case PROC_BLOCKED:
        return "BLOCKED";
    case PROC_ZOMBIE:
        return "ZOMBIE";
    default:
        return "UNKNOWN";
    }
}

#endif /* MYOS_PROCSTATE_H */
