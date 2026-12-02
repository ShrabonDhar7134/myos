/*
 * MyOS Shared User-Mode Sandbox & ABI Definitions (Experiment 5b)
 *
 * Defines the segmented ring-3 sandbox layout (ADR-013), GDT/TSS selectors,
 * and user_run() exit-status encoding shared between kernel, userland, and tests.
 * Included as <myos/usermode.h> per ADR-006.
 */

#ifndef MYOS_USERMODE_H
#define MYOS_USERMODE_H

/* Segmented 1 MiB user sandbox (until paging in Experiment 13, per ADR-013) */
#define USER_BASE               0x00400000U
#define USER_SIZE               0x00100000U
#define USER_SEG_LIMIT          0x000FFFFFU
#define USER_CODE_OFFSET        0x00001000U
#define USER_STACK_TOP          (USER_SIZE - 16U)
#define USER_MAX_IMAGE          0x00080000U

/* Ring-3 and TSS selectors (GDT indices 3, 4, 5) */
#define USER_CS                 0x1BU   /* GDT[3] (0x18) | RPL 3 */
#define USER_DS                 0x23U   /* GDT[4] (0x20) | RPL 3 */
#define TSS_SELECTOR            0x28U   /* GDT[5] (0x28) | RPL 0 */
#define USER_INITIAL_EFLAGS     0x00000202U /* IF=1, IOPL=0, reserved bit 1=1 */

/* waitpid() option flags */
#define WNOHANG                 1

/* user_run() exit status encoding */
#define USER_STATUS_EXIT_MASK   0x00FF
#define USER_STATUS_FAULT_BASE  0x0100
#define USER_STATUS_FAULT(vec)  ((int)(USER_STATUS_FAULT_BASE | ((unsigned int)(vec) & 0xFFU)))
#define USER_STATUS_WATCHDOG    0x0200

#ifndef __ASSEMBLER__

#include <stdbool.h>
#include <stdint.h>

static inline int user_status_encode_exit(int code)
{
    return (int)((unsigned int)code & (unsigned int)USER_STATUS_EXIT_MASK);
}

static inline int user_status_encode_fault(uint32_t vector)
{
    return (int)((unsigned int)USER_STATUS_FAULT_BASE | (vector & (unsigned int)USER_STATUS_EXIT_MASK));
}

static inline bool user_status_is_normal(int status)
{
    return (status >= 0) && (status <= USER_STATUS_EXIT_MASK);
}

static inline int user_status_exit_code(int status)
{
    return (int)((unsigned int)status & (unsigned int)USER_STATUS_EXIT_MASK);
}

static inline bool user_status_is_fault(int status)
{
    return (status >= USER_STATUS_FAULT_BASE) &&
           (status <= (USER_STATUS_FAULT_BASE | USER_STATUS_EXIT_MASK));
}

static inline uint32_t user_status_fault_vector(int status)
{
    return (uint32_t)status & (uint32_t)USER_STATUS_EXIT_MASK;
}

static inline bool user_status_is_watchdog(int status)
{
    return status == USER_STATUS_WATCHDOG;
}

#endif /* __ASSEMBLER__ */

#endif /* MYOS_USERMODE_H */
