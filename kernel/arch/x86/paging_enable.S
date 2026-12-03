/*
 * MyOS x86 Paging Hardware Activation Routine (AT&T syntax per ADR-003)
 *
 * int paging_enable_asm(paddr_t pd_phys);
 *
 * Calling convention (SysV i386 cdecl):
 *   - Stack on entry:
 *       [esp + 4]  pd_phys (32-bit physical address of 4 KiB page directory)
 *       [esp + 0]  return EIP
 *   - Preserves callee-saved registers (EBX, ESI, EDI, EBP, ESP).
 *   - Uses only caller-saved EAX and ECX.
 *   - Must be called with EFLAGS.IF=0 (verified before touching CR3/CR4/CR0).
 *   - Returns 0 on success, -1 on precondition failure.
 *
 * Transition sequence rationale:
 *   1. Verify pd_phys is non-NULL, 4 KiB aligned, inside [0x00100000, 0x00200000),
 *      EFLAGS.IF == 0, and CR0.PG == 0.
 *   2. Clear CR4.PSE and CR4.PAE while preserving unrelated CR4 bits so 32-bit
 *      non-PAE 4 KiB paging is guaranteed.
 *   3. Load CR3 with pd_phys before enabling CR0.PG so the CPU never fetches
 *      from an uninitialized page-directory base.
 *   4. Set CR0.PG and CR0.WP while preserving all unrelated CR0 bits.
 *   5. Execute an absolute far jump (`ljmp $GDT_KERNEL_CS, $.L_paging_enabled`)
 *      to flush the instruction prefetch queue and serialize CS/EIP fetch
 *      under the newly active identity-mapped page tables, then return via
 *      the existing identity-mapped kernel stack.
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A:
 *   - Section 4.1.2 (Paging-Mode Enabling)
 *   - Section 4.3   (32-Bit Paging)
 *   - Section 9.9.1 (Switching to Protected Mode / CR0.PG serialization)
 */

#include "arch/x86/gdt.h"
#include "mm.h"
#include "mm/paging.h"

.code32
.section .text

.global paging_enable_asm
paging_enable_asm:
    movl 4(%esp), %eax

    /* Non-NULL and 4 KiB page-aligned */
    testl %eax, %eax
    jz .L_paging_fail
    testl $PAGE_OFFSET_MASK, %eax
    jnz .L_paging_fail

    /* Must reside in the approved M2.1 pre-2 MiB kernel paging-frame window */
    cmpl $PAGING_KERNEL_PHYS_BASE, %eax
    jb .L_paging_fail
    cmpl $PAGING_UACCESS_PHYS_START, %eax
    jae .L_paging_fail

    /* Interrupts must remain disabled across activation (EFLAGS.IF == 0) */
    pushfl
    popl %ecx
    testl $X86_EFLAGS_IF, %ecx
    jnz .L_paging_fail

    /* Paging must not already be enabled */
    movl %cr0, %ecx
    testl $CR0_PG, %ecx
    jnz .L_paging_fail

    /* Ensure 4 MiB PSE and PAE are disabled while preserving other CR4 bits */
    movl %cr4, %ecx
    andl $~(CR4_PSE | CR4_PAE), %ecx
    movl %ecx, %cr4

    /* Load PDBR before turning on paging */
    movl %eax, %cr3

    /* Enable Paging (PG) and Supervisor Write Protect (WP) */
    movl %cr0, %ecx
    orl $(CR0_PG | CR0_WP), %ecx
    movl %ecx, %cr0

    /* Far control transfer serializes instruction fetch under active paging */
    ljmp $GDT_KERNEL_CS, $.L_paging_enabled
.L_paging_enabled:
    xorl %eax, %eax
    ret

.L_paging_fail:
    movl $-1, %eax
    ret

.section .note.GNU-stack,"",@progbits
