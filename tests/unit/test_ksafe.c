/*
 * Host unit tests for kernel/include/ksafe.h with ASan/UBSan.
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ksafe.h"

int main(void)
{
    uint32_t u32 = 0U;
    uint64_t u64 = 0ULL;
    size_t sz = 0U;

    /* add/sub/mul no overflow */
    assert(!ksafe_add_u32(100U, 200U, &u32) && (u32 == 300U));
    assert(!ksafe_sub_u32(200U, 50U, &u32) && (u32 == 150U));
    assert(!ksafe_mul_u32(1000U, 2000U, &u32) && (u32 == 2000000U));

    /* add/sub/mul wrap/overflow */
    assert(ksafe_add_u32(UINT32_MAX, 1U, &u32));
    assert(ksafe_sub_u32(0U, 1U, &u32));
    assert(ksafe_mul_u32(0x10000U, 0x10000U, &u32));
    assert(ksafe_add_u32(1U, 2U, NULL));

    assert(!ksafe_add_u64(1ULL, 2ULL, &u64) && (u64 == 3ULL));
    assert(ksafe_add_u64(UINT64_MAX, 1ULL, &u64));
    assert(ksafe_sub_u64(5ULL, 6ULL, &u64));
    assert(ksafe_mul_u64(1ULL << 40U, 1ULL << 40U, &u64));

    assert(!ksafe_add_size(10U, 20U, &sz) && (sz == 30U));
    assert(ksafe_add_size(SIZE_MAX, 1U, &sz));
    assert(ksafe_sub_size(0U, 1U, &sz));
    assert(ksafe_mul_size(SIZE_MAX, 2U, &sz));

    /* kmemcpy_checked valid + rejections */
    char dst[8] = {0};
    const char src[6] = "hello";
    assert(kmemcpy_checked(dst, sizeof(dst), src, sizeof(src)) == KSAFE_OK);
    assert(strcmp(dst, "hello") == 0);
    assert(kmemcpy_checked(dst, 4U, src, sizeof(src)) == KSAFE_ERR_RANGE);
    assert(kmemcpy_checked(NULL, sizeof(dst), src, 4U) == KSAFE_ERR_INVAL);
    assert(kmemcpy_checked(dst, sizeof(dst), NULL, 4U) == KSAFE_ERR_INVAL);
    assert(kmemcpy_checked(dst, 0U, src, 0U) == KSAFE_OK);

    printf("test_ksafe: ALL PASS\n");
    return 0;
}
