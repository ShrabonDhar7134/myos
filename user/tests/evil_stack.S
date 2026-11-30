/* Hostile ring-3 test 8: set ESP=0 and push -> #SS(0) (vector 12) */
.code32
.section .text.entry

.global _start
_start:
    xorl %esp, %esp
.global fault_site
fault_site:
    pushl $0

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
