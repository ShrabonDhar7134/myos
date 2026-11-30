/*
 * MyOS User Memory Access Validation & Copy Interface
 *
 * Until ring-3 user mode and paging are introduced (Exp 5b / Exp 13), user
 * buffers passed through int 0x80 are restricted to the dedicated test window
 * [UACCESS_LOW, UACCESS_HIGH]. Exp 5b will redefine this window to match the
 * user-mode address segments.
 */

#ifndef MYOS_UACCESS_H
#define MYOS_UACCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UACCESS_LOW     0x00200000U
#define UACCESS_HIGH    0x00300000U

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- required uaccess_range_ok(addr, len, low, high) validation API
bool uaccess_range_ok(uintptr_t addr, size_t len, uintptr_t low, uintptr_t high);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- required copy_from_user(dst, dst_size, user_src, n) API
int32_t copy_from_user(void *dst, size_t dst_size, uintptr_t user_src, size_t n);

#endif /* MYOS_UACCESS_H */
