/* Hostile ring-3 test 2: port I/O outb to COM1 (0x3F8) -> #GP(0) */
.code32
.section .text.entry

.global _start
_start:
    movw $0x03F8, %dx
    movb $'X', %al
.global fault_site
fault_site:
    outb %al, %dx

    /* Unreachable fallback: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
