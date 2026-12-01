/* Hostile ring-3 test 14: SSE instruction pxor %xmm0, %xmm0 -> #UD (vector 6, no error code) */
.code32
.section .text.entry

.global _start
_start:
.global fault_site
fault_site:
    pxor %xmm0, %xmm0

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
