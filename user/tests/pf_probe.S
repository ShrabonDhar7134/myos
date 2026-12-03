/*
 * Exp 13 M2.3 Ring-3 #PF probe: write dword at user-segment offset 0x00090000
 * (linear address proc_user_base(pcb) + 0x00090000).
 * Triggers #PF (vector 14) when PTE_P or PTE_U is cleared for that page.
 */
.code32
.section .text.entry

.global _start
_start:
    movl $0x00090000, %eax
    movl $0x12345678, %ecx
.global pf_user_fault_site
pf_user_fault_site:
    movl %ecx, (%eax)

    /* Unreachable fallback if write unexpectedly succeeded: sys_exit(1) */
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    jmp .

.section .note.GNU-stack,"",@progbits
