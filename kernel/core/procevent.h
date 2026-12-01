/*
 * MyOS Kernel-Private Process State Machine Event Definitions (Experiment 7)
 *
 * Defines the events that drive transitions in next_state[6][10].
 * Kernel-private header: included as "core/procevent.h" per ADR-006.
 */

#ifndef MYOS_CORE_PROCEVENT_H
#define MYOS_CORE_PROCEVENT_H

#include <stdint.h>

enum proc_event {
    PROC_EV_ALLOC    = 0U,  /* UNUSED  -> NEW */
    PROC_EV_ADMIT    = 1U,  /* NEW     -> READY */
    PROC_EV_DISPATCH = 2U,  /* READY   -> RUNNING */
    PROC_EV_PREEMPT  = 3U,  /* RUNNING -> READY */
    PROC_EV_BLOCK    = 4U,  /* RUNNING -> BLOCKED */
    PROC_EV_WAKE     = 5U,  /* BLOCKED -> READY */
    PROC_EV_EXIT     = 6U,  /* RUNNING -> ZOMBIE */
    PROC_EV_KILL     = 7U,  /* READY/RUNNING/BLOCKED -> ZOMBIE */
    PROC_EV_REAP     = 8U,  /* ZOMBIE  -> UNUSED */
    PROC_EV_ABORT    = 9U   /* NEW     -> UNUSED */
};

#define PROC_EVENT_COUNT 10U

static inline const char *proc_event_name(uint32_t ev)
{
    switch (ev) {
    case PROC_EV_ALLOC:
        return "ALLOC";
    case PROC_EV_ADMIT:
        return "ADMIT";
    case PROC_EV_DISPATCH:
        return "DISPATCH";
    case PROC_EV_PREEMPT:
        return "PREEMPT";
    case PROC_EV_BLOCK:
        return "BLOCK";
    case PROC_EV_WAKE:
        return "WAKE";
    case PROC_EV_EXIT:
        return "EXIT";
    case PROC_EV_KILL:
        return "KILL";
    case PROC_EV_REAP:
        return "REAP";
    case PROC_EV_ABORT:
        return "ABORT";
    default:
        return "UNKNOWN";
    }
}

#endif /* MYOS_CORE_PROCEVENT_H */
