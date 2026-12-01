/*
 * Host unit tests for struct cpu_ctx size and field offsets (ASan + UBSan).
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "arch/x86/swtch.h"

int main(void)
{
    assert(sizeof(struct cpu_ctx) == 20U);
    assert(offsetof(struct cpu_ctx, edi) == 0U);
    assert(offsetof(struct cpu_ctx, esi) == 4U);
    assert(offsetof(struct cpu_ctx, ebx) == 8U);
    assert(offsetof(struct cpu_ctx, ebp) == 12U);
    assert(offsetof(struct cpu_ctx, eip) == 16U);

    assert(CPU_CTX_OFF_EDI == 0);
    assert(CPU_CTX_OFF_ESI == 4);
    assert(CPU_CTX_OFF_EBX == 8);
    assert(CPU_CTX_OFF_EBP == 12);
    assert(CPU_CTX_OFF_EIP == 16);
    assert(CPU_CTX_SIZE == 20);

    printf("test_cpu_ctx: ALL PASS\n");
    return 0;
}
