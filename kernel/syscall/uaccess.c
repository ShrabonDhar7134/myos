/*
 * MyOS User Memory Access Validation & Safe Copy Implementation
 *
 * All pointer arguments arriving via int 0x80 MUST be validated through
 * uaccess_range_ok() and copied via copy_from_user(). Direct dereference of
 * user-supplied addresses outside copy_from_user() is forbidden.
 */

#include "uaccess.h"
#include "ksafe.h"
#include <myos/errno.h> /* NOLINT(misc-include-cleaner) -- freestanding <myos/errno.h> provides errno macros instead of hosted <errno.h> */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- required uaccess_range_ok(addr, len, low, high) validation API
bool uaccess_range_ok(uintptr_t addr, size_t len, uintptr_t low, uintptr_t high)
{
    uintptr_t end = 0U;

    if (addr == 0U) {
        return false;
    }
    if (low >= high) {
        return false;
    }
    if ((addr < low) || (addr > high)) {
        return false;
    }
    /* Explicit choice for len == 0: valid iff addr itself lies within [low, high]. */
    if (len == 0U) {
        return true;
    }
    if (ksafe_add_uptr(addr, len, &end)) {
        return false;
    }
    if (end > high) {
        return false;
    }
    return true;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- required copy_from_user(dst, dst_size, user_src, n) API
int32_t copy_from_user(void *dst, size_t dst_size, uintptr_t user_src, size_t n)
{
    if ((dst == NULL) || (n > dst_size)) {
        return -EINVAL; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if (!uaccess_range_ok(user_src, n, (uintptr_t)UACCESS_LOW, (uintptr_t)UACCESS_HIGH)) {
        return -EFAULT; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    if (n == 0U) {
        return 0;
    }

    const void *src_ptr = (const void *)user_src;
    if (kmemcpy_checked(dst, dst_size, src_ptr, n) != KSAFE_OK) {
        return -EINVAL; /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    }
    return 0;
}
