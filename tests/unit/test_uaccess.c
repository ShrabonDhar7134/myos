/*
 * Host unit tests for kernel/syscall/uaccess.c with ASan/UBSan.
 */

#include <assert.h>
#include <myos/errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "uaccess.h"

int main(void)
{
    const uintptr_t low = (uintptr_t)UACCESS_LOW;
    const uintptr_t high = (uintptr_t)UACCESS_HIGH;
    const size_t win_len = (size_t)(high - low);
    const struct uspace win = {.base = 0U, .low = low, .high = high};

    /* NULL pointer rejected regardless of length */
    assert(!uaccess_range_ok(0U, 0U, low, high));
    assert(!uaccess_range_ok(0U, 1U, low, high));
    assert(!uaccess_range_ok(0U, 4096U, low, high));

    /* Zero-length edge cases: OK only inside [low, high] */
    assert(uaccess_range_ok(low, 0U, low, high));
    assert(uaccess_range_ok(low + 128U, 0U, low, high));
    assert(uaccess_range_ok(high, 0U, low, high));
    assert(!uaccess_range_ok(low - 1U, 0U, low, high));
    assert(!uaccess_range_ok(high + 1U, 0U, low, high));

    /* Non-zero boundary cases */
    assert(uaccess_range_ok(low, 1U, low, high));
    assert(uaccess_range_ok(low, win_len, low, high));
    assert(!uaccess_range_ok(low, win_len + 1U, low, high));
    assert(!uaccess_range_ok(low - 1U, 1U, low, high));
    assert(!uaccess_range_ok(high, 1U, low, high));
    assert(!uaccess_range_ok(high + 1U, 1U, low, high));
    assert(!uaccess_range_ok(high - 4U, 8U, low, high));

    /* Integer overflow / wraparound cases */
    assert(!uaccess_range_ok(UINTPTR_MAX - 0x0FU, 0x20U, low, high));
    assert(!uaccess_range_ok((uintptr_t)0xFFFFFFF0U, 0x20U, low, high));
    assert(!uaccess_range_ok(low, SIZE_MAX, low, high));
    assert(!uaccess_range_ok(1U, SIZE_MAX, low, high));
    assert(!uaccess_range_ok(low, SIZE_MAX, 1U, UINTPTR_MAX));

    /* Misconfigured window: low >= high must fail */
    assert(!uaccess_range_ok(low, 1U, low, low));
    assert(!uaccess_range_ok(low, 0U, low, low));
    assert(!uaccess_range_ok(low, 1U, high, low));
    assert(!uaccess_range_ok(low, 0U, high, low));

    /* copy_from_user error checks (without dereferencing QEMU physical window) */
    uint8_t kbuf[16];
    assert(copy_from_user(&win, NULL, sizeof(kbuf), low, 4U) == -EINVAL);
    assert(copy_from_user(&win, kbuf, sizeof(kbuf), low, sizeof(kbuf) + 1U) == -EINVAL);
    assert(copy_from_user(NULL, kbuf, sizeof(kbuf), low, 4U) == -EFAULT);
    assert(copy_from_user(&win, kbuf, sizeof(kbuf), 0U, 4U) == -EFAULT);
    assert(copy_from_user(&win, kbuf, sizeof(kbuf), low - 1U, 4U) == -EFAULT);
    assert(copy_from_user(&win, kbuf, sizeof(kbuf), high, 4U) == -EFAULT);
    assert(copy_from_user(&win, kbuf, sizeof(kbuf), low, 0U) == 0);

    printf("test_uaccess: ALL PASS\n");
    return 0;
}
