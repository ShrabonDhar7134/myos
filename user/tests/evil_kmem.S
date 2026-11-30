/* Hostile ring-3 test 4: read dword at offset 0x00100000 (first byte past limit) -> #GP(0) */
.code32
.section .text.entry

.global _start
_start:
    movl $0x00100000, %eax
.global fault_site
fault_site:
    movl (%eax), %ebx

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
