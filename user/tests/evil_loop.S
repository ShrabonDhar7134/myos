/* Hostile ring-3 test 9: infinite loop -> killed by PIT watchdog (status 0x200) */
.code32
.section .text.entry

.global _start
_start:
.global fault_site
fault_site:
    jmp .

.section .note.GNU-stack,"",@progbits
