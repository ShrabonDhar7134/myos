/*
 * MyOS x86 GDT Load & Segment Reload Routine (AT&T syntax)
 */

#include "arch/x86/gdt.h"

.code32
.section .text

.global gdt_flush
gdt_flush:
    movl 4(%esp), %eax
    lgdt (%eax)
    movw $GDT_KERNEL_DS, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ljmp $GDT_KERNEL_CS, $1f
1:
    ret

.section .note.GNU-stack,"",@progbits
