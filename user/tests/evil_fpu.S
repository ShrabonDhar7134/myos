/* Hostile ring-3 test 13: x87 FPU instruction fld1 -> #NM (vector 7, no error code) */
.code32
.section .text.entry

.global _start
_start:
.global fault_site
fault_site:
    fld1

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
