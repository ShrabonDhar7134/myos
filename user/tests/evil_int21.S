/* Hostile ring-3 test 6: software int $0x21 (IDT DPL=0) -> #GP(0x10A) */
.code32
.section .text.entry

.global _start
_start:
.global fault_site
fault_site:
    int $0x21

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
