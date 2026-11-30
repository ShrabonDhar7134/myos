/*
 * MyOS Ring-3 Entry and Kernel-Context Return Trampolines (AT&T syntax)
 *
 * Design: setjmp/longjmp-like single-user kernel context (`g_kernel_ctx`).
 *   1. usermode_enter_asm(entry_eip, user_esp) is called from C user_run().
 *      At entry, (%esp) holds the return address back into user_run() on the
 *      16 KiB boot/kernel stack (`kernel_stack`).
 *   2. It records EFLAGS (before cli) and callee-saved registers + %esp into
 *      `g_kernel_ctx`, switches DS/ES/FS/GS to USER_DS, builds the 5-dword
 *      privilege-changing iret frame (SS, ESP, EFLAGS=0x202, CS, EIP), and
 *      executes iret to drop to CPL=3.
 *   3. While ring 3 executes, traps/IRQs/syscalls switch via TSS.esp0 onto the
 *      separate 8 KiB `tss_kernel_stack`, leaving `kernel_stack` below
 *      `g_kernel_ctx.esp` completely untouched.
 *   4. usermode_return_asm(status) reloads kernel data segments, restores
 *      callee-saved GPRs and `g_kernel_ctx.esp`, restores EFLAGS (IF), places
 *      `status` in %eax, and `ret` returns directly to user_run()'s call site.
 */

#include <myos/usermode.h>
#include "arch/x86/gdt.h"
#include "user.h"

.code32
.section .text

.extern g_kernel_ctx

.global usermode_enter_asm
usermode_enter_asm:
    pushfl
    popl %eax
    cli
    movl %eax, g_kernel_ctx + KCTX_OFF_EFLAGS
    movl %ebx, g_kernel_ctx + KCTX_OFF_EBX
    movl %esi, g_kernel_ctx + KCTX_OFF_ESI
    movl %edi, g_kernel_ctx + KCTX_OFF_EDI
    movl %ebp, g_kernel_ctx + KCTX_OFF_EBP
    movl %esp, g_kernel_ctx + KCTX_OFF_ESP
    movl (%esp), %eax
    movl %eax, g_kernel_ctx + KCTX_OFF_EIP

    movl 4(%esp), %ecx          /* arg0: user entry EIP (offset in user segment) */
    movl 8(%esp), %edx          /* arg1: user stack top ESP */

    movw $USER_DS, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs

    /* Privilege-changing iret frame (Intel SDM Vol. 3A, Section 6.12.1) */
    pushl $USER_DS              /* SS (0x23) */
    pushl %edx                  /* ESP (USER_STACK_TOP = USER_SIZE - 16) */
    pushl $0x00000202           /* EFLAGS: IF=1 (bit 9), IOPL=0, reserved bit 1=1 */
    pushl $USER_CS              /* CS (0x1B) */
    pushl %ecx                  /* EIP (USER_CODE_OFFSET + entry_offset) */
    iret

.global usermode_return_asm
usermode_return_asm:
    movl 4(%esp), %eax          /* return value for user_run() */

    movw $GDT_KERNEL_DS, %dx
    movw %dx, %ds
    movw %dx, %es
    movw %dx, %fs
    movw %dx, %gs

    movl g_kernel_ctx + KCTX_OFF_EBX, %ebx
    movl g_kernel_ctx + KCTX_OFF_ESI, %esi
    movl g_kernel_ctx + KCTX_OFF_EDI, %edi
    movl g_kernel_ctx + KCTX_OFF_EBP, %ebp
    movl g_kernel_ctx + KCTX_OFF_ESP, %esp

    /* Restore EFLAGS (including IF state saved on entry) without clobbering %eax */
    pushl g_kernel_ctx + KCTX_OFF_EFLAGS
    popfl
    ret

.section .note.GNU-stack,"",@progbits
