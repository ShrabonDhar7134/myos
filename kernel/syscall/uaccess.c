/*
 * MyOS User Memory Access Validation, Translation & Copy Implementation
 *
 * All pointer arguments arriving via int 0x80 MUST be validated through
 * uaccess_translate() / uaccess_range_ok() and copied via copy_from_user() or
 * copy_to_user(). Direct dereference of user-supplied addresses outside these
 * helpers is forbidden.
 */

#include "uaccess.h"
#include "ksafe.h"
#include <myos/errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

int uaccess_translate(const struct uspace *space, uintptr_t addr, size_t len,
                      uintptr_t *linear)
{
    uintptr_t lin = 0U;
    uintptr_t lin_end = 0U;

    if ((space == NULL) || (linear == NULL)) {
        return -EFAULT;
    }
    if (!uaccess_range_ok(addr, len, space->low, space->high)) {
        return -EFAULT;
    }
    if (ksafe_add_uptr(space->base, (size_t)addr, &lin)) {
        return -EFAULT;
    }
    if ((len > 0U) && ksafe_add_uptr(lin, len, &lin_end)) {
        return -EFAULT;
    }

    *linear = lin;
    return 0;
}

int32_t copy_from_user(const struct uspace *space, void *dst, size_t dst_size,
                       uintptr_t user_src, size_t n)
{
    uintptr_t linear = 0U;

    if ((dst == NULL) || (n > dst_size)) {
        return -EINVAL;
    }
    if (uaccess_translate(space, user_src, n, &linear) != 0) {
        return -EFAULT;
    }
    if (n == 0U) {
        return 0;
    }

    const void *src_ptr = (const void *)linear;
    if (kmemcpy_checked(dst, dst_size, src_ptr, n) != KSAFE_OK) {
        return -EINVAL;
    }
    return 0;
}

int32_t copy_str_from_user(const struct uspace *space, char *dst, size_t dst_size,
                           uintptr_t user_src, size_t *len_out)
{
    if ((dst == NULL) || (dst_size == 0U)) {
        return -EINVAL;
    }

    for (size_t i = 0U; i < dst_size; i++) {
        uintptr_t byte_addr = 0U;
        uintptr_t linear = 0U;

        if (ksafe_add_uptr(user_src, i, &byte_addr) ||
            (uaccess_translate(space, byte_addr, 1U, &linear) != 0)) {
            dst[0] = '\0';
            return -EFAULT;
        }

        const char ch = *(const char *)linear;
        dst[i] = ch;
        if (ch == '\0') {
            if (len_out != NULL) {
                *len_out = i;
            }
            return 0;
        }
    }

    dst[0] = '\0';
    return -EINVAL;
}

int32_t copy_to_user(const struct uspace *space, uintptr_t user_dst,
                     const void *src, size_t n)
{
    uintptr_t linear = 0U;

    if (src == NULL) {
        return -EINVAL;
    }
    if (uaccess_translate(space, user_dst, n, &linear) != 0) {
        return -EFAULT;
    }
    if (n == 0U) {
        return 0;
    }

    void *dst_ptr = (void *)linear;
    if (kmemcpy_checked(dst_ptr, n, src, n) != KSAFE_OK) {
        return -EINVAL;
    }
    return 0;
}
