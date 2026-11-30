/* Hostile ring-3 test 1: privileged instruction cli -> #GP(0) */
.code32
.section .text.entry

.global _start
_start:
.global fault_site
fault_site:
    cli

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
