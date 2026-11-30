/* Hostile ring-3 test 3: load kernel data selector 0x10 into DS -> #GP(0x10) */
.code32
.section .text.entry

.global _start
_start:
    movw $0x10, %ax
.global fault_site
fault_site:
    movw %ax, %ds

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
