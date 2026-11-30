/*
 * MyOS Safe Arithmetic & Bounded Copy Helpers
 *
 * All overflow helpers return true on overflow (matching __builtin_*_overflow).
 */

#ifndef MYOS_KSAFE_H
#define MYOS_KSAFE_H

#include "kstring.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KSAFE_OK        0
#define KSAFE_ERR_INVAL (-22)
#define KSAFE_ERR_RANGE (-34)

static inline bool ksafe_add_u32(uint32_t a, uint32_t b, uint32_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_add_overflow(a, b, out);
}

static inline bool ksafe_sub_u32(uint32_t a, uint32_t b, uint32_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_sub_overflow(a, b, out);
}

static inline bool ksafe_mul_u32(uint32_t a, uint32_t b, uint32_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_mul_overflow(a, b, out);
}

static inline bool ksafe_add_u64(uint64_t a, uint64_t b, uint64_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_add_overflow(a, b, out);
}

static inline bool ksafe_sub_u64(uint64_t a, uint64_t b, uint64_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_sub_overflow(a, b, out);
}

static inline bool ksafe_mul_u64(uint64_t a, uint64_t b, uint64_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_mul_overflow(a, b, out);
}

static inline bool ksafe_add_size(size_t a, size_t b, size_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_add_overflow(a, b, out);
}

static inline bool ksafe_sub_size(size_t a, size_t b, size_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_sub_overflow(a, b, out);
}

static inline bool ksafe_mul_size(size_t a, size_t b, size_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_mul_overflow(a, b, out);
}

static inline bool ksafe_add_uptr(uintptr_t a, size_t b, uintptr_t *out)
{
    if (out == NULL) {
        return true;
    }
    return __builtin_add_overflow(a, b, out);
}

static inline int kmemcpy_checked(void *dst, size_t dst_size,
                                  const void *src, size_t n)
{
    if ((dst == NULL) || (src == NULL)) {
        return KSAFE_ERR_INVAL;
    }
    if (n > dst_size) {
        return KSAFE_ERR_RANGE;
    }
    if (n > 0U) {
        (void)kmemcpy(dst, (struct kmem_cregion){.ptr = src, .len = n});
    }
    return KSAFE_OK;
}

#endif /* MYOS_KSAFE_H */
