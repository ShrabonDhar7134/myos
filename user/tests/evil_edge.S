/* Hostile ring-3 test 5: read dword straddling segment limit at 0x000FFFFE -> #GP(0) */
.code32
.section .text.entry

.global _start
_start:
    movl $0x000FFFFE, %eax
.global fault_site
fault_site:
    movl (%eax), %ebx

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
