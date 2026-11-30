/*
 * Host unit tests for uaccess_translate(), copy_from_user(), and copy_to_user()
 * with ASan/UBSan.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "uaccess.h"

int main(void)
{
    const struct uspace user_sp = {
        .base = (uintptr_t)USER_BASE,
        .low = (uintptr_t)USER_CODE_OFFSET,
        .high = (uintptr_t)USER_SIZE
    };
    uintptr_t linear = 0U;

    /* NULL space or NULL linear output */
    assert(uaccess_translate(NULL, user_sp.low, 4U, &linear) == -EFAULT);
    assert(uaccess_translate(&user_sp, user_sp.low, 4U, NULL) == -EFAULT);

    /* addr == low */
    linear = 0U;
    assert(uaccess_translate(&user_sp, user_sp.low, 16U, &linear) == 0);
    assert(linear == (uintptr_t)(USER_BASE + USER_CODE_OFFSET));

    /* addr + len == high */
    linear = 0U;
    assert(uaccess_translate(&user_sp, user_sp.low,
                             (size_t)(user_sp.high - user_sp.low), &linear) == 0);
    assert(linear == (uintptr_t)(USER_BASE + USER_CODE_OFFSET));
    assert(uaccess_translate(&user_sp, user_sp.high - 4U, 4U, &linear) == 0);
    assert(linear == (uintptr_t)(USER_BASE + USER_SIZE - 4U));

    /* addr + len == high + 1 */
    assert(uaccess_translate(&user_sp, user_sp.low,
                             (size_t)(user_sp.high - user_sp.low + 1U), &linear) == -EFAULT);
    assert(uaccess_translate(&user_sp, user_sp.high - 4U, 5U, &linear) == -EFAULT);
    assert(uaccess_translate(&user_sp, user_sp.high, 1U, &linear) == -EFAULT);

    /* Below low / NULL */
    assert(uaccess_translate(&user_sp, 0U, 4U, &linear) == -EFAULT);
    assert(uaccess_translate(&user_sp, user_sp.low - 1U, 1U, &linear) == -EFAULT);

    /* addr + len overflow wrap */
    assert(uaccess_translate(&user_sp, UINTPTR_MAX - 0x0FU, 0x20U, &linear) == -EFAULT);
    assert(uaccess_translate(&user_sp, user_sp.low, SIZE_MAX, &linear) == -EFAULT);

    /* len == 0 at high (valid) and high + 1 (invalid) */
    linear = 0U;
    assert(uaccess_translate(&user_sp, user_sp.high, 0U, &linear) == 0);
    assert(linear == (uintptr_t)(USER_BASE + USER_SIZE));
    assert(uaccess_translate(&user_sp, user_sp.high + 1U, 0U, &linear) == -EFAULT);

    /* base + addr overflow and base + addr + len overflow */
    const struct uspace wrap_base_sp = {
        .base = UINTPTR_MAX - 0x101U,
        .low = 0x100U,
        .high = 0x1000U
    };
    assert(uaccess_translate(&wrap_base_sp, 0x200U, 1U, &linear) == -EFAULT);
    assert(uaccess_translate(&wrap_base_sp, 0x200U, 0U, &linear) == -EFAULT);
    assert(uaccess_translate(&wrap_base_sp, 0x100U, 1U, &linear) == 0);
    assert(linear == UINTPTR_MAX - 1U);
    assert(uaccess_translate(&wrap_base_sp, 0x100U, 2U, &linear) == -EFAULT);

    /* Misconfigured uspace: low >= high */
    const struct uspace eq_sp = {.base = 0U, .low = 0x1000U, .high = 0x1000U};
    const struct uspace inv_sp = {.base = 0U, .low = 0x2000U, .high = 0x1000U};
    assert(uaccess_translate(&eq_sp, 0x1000U, 0U, &linear) == -EFAULT);
    assert(uaccess_translate(&eq_sp, 0x1000U, 1U, &linear) == -EFAULT);
    assert(uaccess_translate(&inv_sp, 0x1500U, 1U, &linear) == -EFAULT);

    /* copy_to_user and copy_from_user round-trip on host-backed sandbox buffer */
    uint8_t host_sandbox[256];
    memset(host_sandbox, 0, sizeof(host_sandbox));
    const struct uspace host_sp = {
        .base = (uintptr_t)host_sandbox,
        .low = 0x20U,
        .high = sizeof(host_sandbox)
    };
    const char msg[] = "ring3-safe";
    char roundtrip[16];

    assert(copy_to_user(&host_sp, 0x40U, msg, sizeof(msg)) == 0);
    assert(memcmp(&host_sandbox[0x40U], msg, sizeof(msg)) == 0);
    assert(copy_from_user(&host_sp, roundtrip, sizeof(roundtrip), 0x40U, sizeof(msg)) == 0);
    assert(memcmp(roundtrip, msg, sizeof(msg)) == 0);

    /* copy_to_user error cases */
    assert(copy_to_user(&host_sp, 0x40U, NULL, 4U) == -EINVAL);
    assert(copy_to_user(&host_sp, 0x10U, msg, 4U) == -EFAULT);
    assert(copy_to_user(&host_sp, sizeof(host_sandbox) - 2U, msg, 4U) == -EFAULT);
    assert(copy_to_user(&host_sp, sizeof(host_sandbox), msg, 0U) == 0);

    printf("test_uaccess_translate: ALL PASS\n");
    return 0;
}
