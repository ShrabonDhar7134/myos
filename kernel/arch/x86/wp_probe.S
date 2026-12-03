/*
 * MyOS Ring-0 Write-Protection (CR0.WP) Probe (Exp 13 M2.3, TEST_BUILD only)
 *
 * Provides a dedicated 4 KiB-aligned kernel probe page and a single-instruction
 * store routine with exact fault-site and resume-site symbols for deterministic
 * Ring-0 #PF recovery verification. Excluded completely from production builds.
 */

#ifdef TEST_BUILD

.code32

.section .bss
.balign 4096
.global wp_probe_page
wp_probe_page:
    .space 4096

.section .text
.global wp_probe_write
.global wp_probe_fault_site
.global wp_probe_resume_site

/* void wp_probe_write(volatile uint32_t *target, uint32_t val) */
wp_probe_write:
    movl 4(%esp), %edx
    movl 8(%esp), %eax
wp_probe_fault_site:
    movl %eax, (%edx)
wp_probe_resume_site:
    ret

#endif /* TEST_BUILD */

.section .note.GNU-stack,"",@progbits
