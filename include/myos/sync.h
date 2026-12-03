/*
 * MyOS Shared Synchronization ABI Definitions (Exercise 11)
 *
 * Defines opaque, generation- and type-tagged handle types and capacity/value
 * constants shared between kernel synchronization and future syscall layers.
 * Userland wrappers belong to Exercise 11b.
 */

#ifndef MYOS_SYNC_H
#define MYOS_SYNC_H

#include <stdint.h>

typedef uint32_t sync_handle_t;
typedef sync_handle_t mutex_t;
typedef sync_handle_t sem_t;

#define SYNC_INVALID_HANDLE 0U

#define SYNC_MAX_MUTEXES    16U
#define SYNC_MAX_SEMS       16U
#define SYNC_MAX_GEN        0x000FFFFFU

#define SYNC_TYPE_MUTEX     1U
#define SYNC_TYPE_SEM       2U

#define SYNC_SLOT_BITS      8U
#define SYNC_GEN_BITS       20U
#define SYNC_TYPE_SHIFT     (SYNC_SLOT_BITS + SYNC_GEN_BITS) /* 28 */
#define SYNC_GEN_SHIFT      SYNC_SLOT_BITS                   /* 8 */
#define SYNC_SLOT_MASK      0x000000FFU
#define SYNC_GEN_MASK       0x000FFFFFU
#define SYNC_TYPE_MASK      0x0000000FU

#define KSEM_VALUE_MAX      0x7FFFFFFFU

/*
 * TEST_BUILD-only sub-operations for SYS_SYNC_TEST_OP (syscall 24).
 * Production kernels always return -ENOSYS for SYS_SYNC_TEST_OP.
 */
#define SYNC_TEST_LOG_CAP      32U

#define SYNC_TEST_OP_RESET     1U /* (0, 0) -> 0 */
#define SYNC_TEST_OP_READ      2U /* (uint32_t *val_out, 0) -> 0 */
#define SYNC_TEST_OP_WRITE     3U /* (uint32_t val, 0) -> 0 */
#define SYNC_TEST_OP_SEM_ENTER 4U /* (uint32_t *active_out, 0) -> 0 */
#define SYNC_TEST_OP_SEM_LEAVE 5U /* (uint32_t *max_active_out, 0) -> 0 */
#define SYNC_TEST_OP_LOG_PUSH  6U /* (uint32_t entry, 0) -> 0 */
#define SYNC_TEST_OP_LOG_READ  7U /* (uint32_t *entries_out, uint32_t cap) -> count */

#endif /* MYOS_SYNC_H */
