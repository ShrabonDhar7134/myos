/*
 * Host unit tests for kernel/arch/x86/tss.h layout with ASan/UBSan.
 */

#include <assert.h>
#include <stddef.h>
#include <stdio.h>

#include "arch/x86/tss.h"

int main(void)
{
    assert(sizeof(struct tss) == 104U);
    assert(offsetof(struct tss, prev_tss) == 0U);
    assert(offsetof(struct tss, esp0) == 4U);
    assert(offsetof(struct tss, ss0) == 8U);
    assert(offsetof(struct tss, iomap_base) == 102U);
    assert(TSS_KERNEL_STACK_SIZE == 8192U);

    printf("test_tss: ALL PASS\n");
    return 0;
}
