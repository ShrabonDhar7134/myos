/*
 * Host unit tests for kernel/arch/x86/trapframe.h layout and assembly offsets.
 */

#include <assert.h>
#include <stddef.h>
#include <stdio.h>

#include "arch/x86/trapframe.h"

int main(void)
{
    assert(sizeof(struct trapframe) == TF_SIZE);
    assert(sizeof(struct trapframe) == 76U);

    assert(offsetof(struct trapframe, gs) == TF_OFF_GS);
    assert(offsetof(struct trapframe, fs) == TF_OFF_FS);
    assert(offsetof(struct trapframe, es) == TF_OFF_ES);
    assert(offsetof(struct trapframe, ds) == TF_OFF_DS);
    assert(offsetof(struct trapframe, edi) == TF_OFF_EDI);
    assert(offsetof(struct trapframe, esi) == TF_OFF_ESI);
    assert(offsetof(struct trapframe, ebp) == TF_OFF_EBP);
    assert(offsetof(struct trapframe, esp_dummy) == TF_OFF_ESP_DUMMY);
    assert(offsetof(struct trapframe, ebx) == TF_OFF_EBX);
    assert(offsetof(struct trapframe, edx) == TF_OFF_EDX);
    assert(offsetof(struct trapframe, ecx) == TF_OFF_ECX);
    assert(offsetof(struct trapframe, eax) == TF_OFF_EAX);
    assert(offsetof(struct trapframe, vector) == TF_OFF_VECTOR);
    assert(offsetof(struct trapframe, error_code) == TF_OFF_ERROR_CODE);
    assert(offsetof(struct trapframe, eip) == TF_OFF_EIP);
    assert(offsetof(struct trapframe, cs) == TF_OFF_CS);
    assert(offsetof(struct trapframe, eflags) == TF_OFF_EFLAGS);
    assert(offsetof(struct trapframe, useresp) == TF_OFF_USERESP);
    assert(offsetof(struct trapframe, ss) == TF_OFF_SS);

    printf("test_trapframe: ALL PASS\n");
    return 0;
}
