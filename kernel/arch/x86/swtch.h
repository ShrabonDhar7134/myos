/*
 * MyOS x86 Kernel Context Switch Primitive (Experiment 8a)
 *
 * Defines struct cpu_ctx matching the stack frame pushed/popped by swtch()
 * (ADR-021), along with compile-time offset and size assertions.
 */

#ifndef MYOS_ARCH_X86_SWTCH_H
#define MYOS_ARCH_X86_SWTCH_H

#define CPU_CTX_OFF_EDI   0
#define CPU_CTX_OFF_ESI   4
#define CPU_CTX_OFF_EBX   8
#define CPU_CTX_OFF_EBP   12
#define CPU_CTX_OFF_EIP   16
#define CPU_CTX_SIZE      20

#ifndef __ASSEMBLER__

#include <stddef.h>
#include <stdint.h>

/*
 * Kernel stack layout saved by swtch() (low address [ESP] -> high address):
 *
 *   +0x00: edi   (pushed last by swtch)
 *   +0x04: esi
 *   +0x08: ebx
 *   +0x0C: ebp   (pushed first by swtch)
 *   +0x10: eip   (return address pushed by caller's `call swtch`)
 */
struct cpu_ctx {
    uint32_t edi;
    uint32_t esi;
    uint32_t ebx;
    uint32_t ebp;
    uint32_t eip;
};

_Static_assert(offsetof(struct cpu_ctx, edi) == CPU_CTX_OFF_EDI, "cpu_ctx.edi offset");
_Static_assert(offsetof(struct cpu_ctx, esi) == CPU_CTX_OFF_ESI, "cpu_ctx.esi offset");
_Static_assert(offsetof(struct cpu_ctx, ebx) == CPU_CTX_OFF_EBX, "cpu_ctx.ebx offset");
_Static_assert(offsetof(struct cpu_ctx, ebp) == CPU_CTX_OFF_EBP, "cpu_ctx.ebp offset");
_Static_assert(offsetof(struct cpu_ctx, eip) == CPU_CTX_OFF_EIP, "cpu_ctx.eip offset");
_Static_assert(sizeof(struct cpu_ctx) == CPU_CTX_SIZE, "struct cpu_ctx must be 20 bytes");

void swtch(struct cpu_ctx **old_ctx, struct cpu_ctx *new_ctx);
void proc_first_entry(void);

#endif /* __ASSEMBLER__ */

#endif /* MYOS_ARCH_X86_SWTCH_H */
