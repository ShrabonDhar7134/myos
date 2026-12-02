/*
 * MyOS User Memory Access Validation, Translation & Copy Interface
 *
 * Ring-0 self-tests use window [UACCESS_LOW, UACCESS_HIGH] with base=0.
 * Ring-3 callers use segment-relative offsets [USER_CODE_OFFSET, USER_SIZE]
 * with base=USER_BASE (ADR-013).
 */

#ifndef MYOS_UACCESS_H
#define MYOS_UACCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UACCESS_LOW     0x00200000U
#define UACCESS_HIGH    0x00300000U

struct uspace {
    uintptr_t base;
    uintptr_t low;
    uintptr_t high;
};

bool uaccess_range_ok(uintptr_t addr, size_t len, uintptr_t low, uintptr_t high);
int uaccess_translate(const struct uspace *space, uintptr_t addr, size_t len,
                      uintptr_t *linear);
int32_t copy_from_user(const struct uspace *space, void *dst, size_t dst_size,
                       uintptr_t user_src, size_t n);
int32_t copy_str_from_user(const struct uspace *space, char *dst, size_t dst_size,
                           uintptr_t user_src, size_t *len_out);
int32_t copy_to_user(const struct uspace *space, uintptr_t user_dst,
                     const void *src, size_t n);

#endif /* MYOS_UACCESS_H */
