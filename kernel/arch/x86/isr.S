/*
 * MyOS x86 Interrupt Service Routine (ISR) Stubs (AT&T syntax per ADR-003)
 *
 * Exception error-code classification per:
 *   Intel 64 and IA-32 Architectures Software Developer's Manual, Vol. 3A,
 *   Table 6-1 ("Protected-Mode Exceptions and Interrupts"):
 *   Vectors that push a CPU error code: 8 (#DF), 10 (#TS), 11 (#NP),
 *   12 (#SS), 13 (#GP), 14 (#PF), 17 (#AC), 21 (#CP), and 30 (#SX).
 *   All other exceptions, IRQs (32..47), and int 0x80 do NOT push an error code,
 *   so the stub pushes a dummy $0 to keep struct trapframe uniform.
 */

#include "arch/x86/trapframe.h"

.code32
.section .text

.extern isr_dispatch

/* Stub for vectors without a hardware-pushed error code */
.macro ISR_NOERR vec
.global isr_stub_\vec
isr_stub_\vec:
    pushl $0                /* Dummy error_code at TF_OFF_ERROR_CODE */
    pushl $\vec             /* Interrupt vector at TF_OFF_VECTOR */
    jmp isr_common_stub
.endm

/* Stub for vectors where the CPU already pushed an error code */
.macro ISR_ERR vec
.global isr_stub_\vec
isr_stub_\vec:
    pushl $\vec             /* Interrupt vector at TF_OFF_VECTOR */
    jmp isr_common_stub
.endm

/* CPU Exceptions 0..31 */
ISR_NOERR 0     /* #DE: Divide Error */
ISR_NOERR 1     /* #DB: Debug */
ISR_NOERR 2     /* NMI: Non-Maskable Interrupt */
ISR_NOERR 3     /* #BP: Breakpoint */
ISR_NOERR 4     /* #OF: Overflow */
ISR_NOERR 5     /* #BR: BOUND Range Exceeded */
ISR_NOERR 6     /* #UD: Invalid Opcode */
ISR_NOERR 7     /* #NM: Device Not Available */
ISR_ERR   8     /* #DF: Double Fault (pushes error code 0) */
ISR_NOERR 9     /* Coprocessor Segment Overrun */
ISR_ERR   10    /* #TS: Invalid TSS */
ISR_ERR   11    /* #NP: Segment Not Present */
ISR_ERR   12    /* #SS: Stack-Segment Fault */
ISR_ERR   13    /* #GP: General Protection */
ISR_ERR   14    /* #PF: Page Fault */
ISR_NOERR 15    /* Reserved */
ISR_NOERR 16    /* #MF: x87 FPU Floating-Point Error */
ISR_ERR   17    /* #AC: Alignment Check (pushes error code 0) */
ISR_NOERR 18    /* #MC: Machine Check */
ISR_NOERR 19    /* #XM: SIMD Floating-Point Exception */
ISR_NOERR 20    /* #VE: Virtualization Exception */
ISR_ERR   21    /* #CP: Control Protection Exception */
ISR_NOERR 22    /* Reserved */
ISR_NOERR 23    /* Reserved */
ISR_NOERR 24    /* Reserved */
ISR_NOERR 25    /* Reserved */
ISR_NOERR 26    /* Reserved */
ISR_NOERR 27    /* Reserved */
ISR_NOERR 28    /* Reserved */
ISR_NOERR 29    /* Reserved */
ISR_ERR   30    /* #SX: Security Exception */
ISR_NOERR 31    /* Reserved */

/* Hardware IRQs 0..15 remapped to IDT vectors 32..47 */
ISR_NOERR 32
ISR_NOERR 33
ISR_NOERR 34
ISR_NOERR 35
ISR_NOERR 36
ISR_NOERR 37
ISR_NOERR 38
ISR_NOERR 39
ISR_NOERR 40
ISR_NOERR 41
ISR_NOERR 42
ISR_NOERR 43
ISR_NOERR 44
ISR_NOERR 45
ISR_NOERR 46
ISR_NOERR 47

/* Software system call trap vector 0x80 (128) */
.global isr_stub_0x80
isr_stub_0x80:
    pushl $0                /* Dummy error_code */
    pushl $0x80             /* Syscall vector */
    jmp isr_common_stub

/*
 * Common interrupt/exception/syscall entry and exit trampoline:
 *   1. Save all general-purpose registers (pushal -> edi..eax).
 *   2. Save data segment selectors (ds, es, fs, gs).
 *   3. Load kernel data segment (TF_KERNEL_DS = 0x10) into ds/es/fs/gs.
 *   4. Clear direction flag (cld) as required by SysV i386 ABI.
 *   5. Save struct trapframe *tf in callee-saved %ebx, align %esp to 16 bytes
 *      before pushing tf so %esp % 16 == 0 at `call isr_dispatch`.
 *   6. Call C dispatcher `isr_dispatch(struct trapframe *tf)`.
 *   7. Clean argument (addl $4, %esp) and restore exact frame %esp from %ebx.
 *   8. Restore segment registers (gs, fs, es, ds) and general registers (popal).
 *   9. Skip vector + error_code (TF_OFF_EIP - TF_OFF_VECTOR = 8 bytes) and iret.
 */
isr_common_stub:
    pushal
    pushl %ds
    pushl %es
    pushl %fs
    pushl %gs

    movw $TF_KERNEL_DS, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs

    cld

    movl %esp, %ebx         /* %ebx = pointer to struct trapframe */
    andl $-16, %esp         /* align stack down to 16-byte boundary */
    subl $12, %esp          /* reserve 12 bytes so pushl %ebx lands on 16B boundary */
    pushl %ebx              /* arg0: struct trapframe *tf */
    call isr_dispatch
    addl $4, %esp
    movl %ebx, %esp         /* restore stack pointer back to trapframe base */

.global isr_return
isr_return:
    popl %gs
    popl %fs
    popl %es
    popl %ds
    popal

    addl $(TF_OFF_EIP - TF_OFF_VECTOR), %esp
    iret

.section .rodata
.global isr_stub_table
isr_stub_table:
    .long isr_stub_0,  isr_stub_1,  isr_stub_2,  isr_stub_3
    .long isr_stub_4,  isr_stub_5,  isr_stub_6,  isr_stub_7
    .long isr_stub_8,  isr_stub_9,  isr_stub_10, isr_stub_11
    .long isr_stub_12, isr_stub_13, isr_stub_14, isr_stub_15
    .long isr_stub_16, isr_stub_17, isr_stub_18, isr_stub_19
    .long isr_stub_20, isr_stub_21, isr_stub_22, isr_stub_23
    .long isr_stub_24, isr_stub_25, isr_stub_26, isr_stub_27
    .long isr_stub_28, isr_stub_29, isr_stub_30, isr_stub_31
    .long isr_stub_32, isr_stub_33, isr_stub_34, isr_stub_35
    .long isr_stub_36, isr_stub_37, isr_stub_38, isr_stub_39
    .long isr_stub_40, isr_stub_41, isr_stub_42, isr_stub_43
    .long isr_stub_44, isr_stub_45, isr_stub_46, isr_stub_47

.global isr_stub_syscall_addr
isr_stub_syscall_addr:
    .long isr_stub_0x80

.section .note.GNU-stack,"",@progbits
