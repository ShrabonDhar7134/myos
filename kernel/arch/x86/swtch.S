/*
 * MyOS x86 Context Switch & First-Entry Trampoline (AT&T syntax per ADR-003)
 *
 * void swtch(struct cpu_ctx **old, struct cpu_ctx *new);
 *
 * Calling convention (SysV i386 cdecl):
 *   - Caller already assumes EAX, ECX, EDX are caller-saved (volatile across a
 *     function call), so swtch() only needs to save and restore the callee-saved
 *     registers (EBP, EBX, ESI, EDI) plus the return EIP already pushed by `call`.
 *   - Must be called with IF=0 (ADR-022 K4).
 *
 * Stack layout across swtch(old, new):
 *
 *   On entry (old kernel stack):             After 4 pushes (saved into *old):
 *     [esp + 8]  new  (struct cpu_ctx *)       [esp + 24] new
 *     [esp + 4]  old  (struct cpu_ctx **)      [esp + 20] old
 *     [esp + 0]  ret EIP                       [esp + 16] eip  (CPU_CTX_OFF_EIP)
 *                                              [esp + 12] ebp  (CPU_CTX_OFF_EBP)
 *                                              [esp + 8]  ebx  (CPU_CTX_OFF_EBX)
 *                                              [esp + 4]  esi  (CPU_CTX_OFF_ESI)
 *                                    *old -->  [esp + 0]  edi  (CPU_CTX_OFF_EDI)
 *
 *   After `movl %edx, %esp` (new kernel stack):
 *     - Pops edi, esi, ebx, ebp from new struct cpu_ctx.
 *     - `ret` pops eip and resumes the target context.
 *
 * First-entry trick (proc_first_entry):
 *   For a newly spawned user process, proc_spawn_user() fabricates the top of
 *   the process's 8 KiB kernel stack as:
 *     [kstack_top - 76 .. kstack_top): struct trapframe (ring-3 SS, ESP, EFLAGS=0x202,
 *                                      CS=0x1B, EIP=entry, zero GPRs, DS..GS=0x23)
 *     [kstack_top - 96 .. kstack_top - 76): struct cpu_ctx (edi=esi=ebx=ebp=0,
 *                                           eip=proc_first_entry)
 *   When sched_run() first calls swtch(&g_sched_ctx, p->ctx):
 *     1. swtch pops the 4 zeroed callee-saved GPRs, leaving %esp pointing at
 *        `eip = proc_first_entry`.
 *     2. `ret` pops `proc_first_entry` into %eip, leaving %esp pointing directly
 *        at the fabricated struct trapframe (kstack_top - 76), with IF=0.
 *     3. proc_first_entry jumps to isr_return (exported from isr.S), which pops
 *        gs/fs/es/ds, popal, skips vector+error_code (+8), and executes `iret`,
 *        atomically dropping to CPL=3 with EFLAGS.IF=1 and an empty kernel stack.
 */

#include "arch/x86/swtch.h"

.code32
.section .text

.extern isr_return

.global swtch
swtch:
    movl 4(%esp), %eax      /* %eax = old (struct cpu_ctx **) */
    movl 8(%esp), %edx      /* %edx = new (struct cpu_ctx *) */

    /* Save old callee-saved registers in reverse struct cpu_ctx order */
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi

    /* Switch kernel stacks */
    movl %esp, (%eax)       /* *old = current ESP (points to struct cpu_ctx) */
    movl %edx, %esp         /* ESP = new (points to target struct cpu_ctx) */

    /* Restore new callee-saved registers and return into target EIP */
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

.global proc_first_entry
proc_first_entry:
    /* %esp already points at the fabricated struct trapframe (with IF=0). */
    jmp isr_return

.section .note.GNU-stack,"",@progbits
