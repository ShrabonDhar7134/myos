/* Preemption watchdog test image: tight ring-3 loop -> killed by CPU watchdog */
.code32
.section .text.entry

.global _start
_start:
.global fault_site
fault_site:
    jmp .

.section .note.GNU-stack,"",@progbits
