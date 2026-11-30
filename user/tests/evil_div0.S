/* Hostile ring-3 test 7: divide by zero -> #DE (vector 0) */
.code32
.section .text.entry

.global _start
_start:
    movl $1, %eax
    xorl %edx, %edx
    xorl %ecx, %ecx
.global fault_site
fault_site:
    divl %ecx

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
