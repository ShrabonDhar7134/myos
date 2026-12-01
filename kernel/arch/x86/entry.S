/*
 * MyOS 32-bit Kernel Entry (_kentry)
 * Linked first at 0x00100000 via .text.boot (kernel/linker.ld).
 *
 * Entry contract (docs/BOOT-PROTOCOL.md):
 *   - 32-bit protected mode, flat segments (CS=0x08, DS=ES=SS=0x10)
 *   - IF=0 (interrupts disabled)
 *   - EAX = BOOTINFO_MAGIC (0x4F594D42)
 *   - EBX = physical pointer to struct myos_bootinfo (0x0500)
 *   - ESP undefined -> set to 16-byte aligned top of 16 KiB kernel_stack
 */

#include "boot.inc"
#include "bootinfo.inc"

.code32
.section .text.boot, "ax", @progbits
.global _kentry
.global kernel_stack_bottom
.global kernel_stack_top

_kentry:
    cli
    cld

    /* Verify EAX == BOOTINFO_MAGIC before touching console or stack */
    cmpl $BOOTINFO_MAGIC, %eax
    jne bad_boot_magic

    /* Save EBX (bootinfo physical pointer) in ESI across stack/BSS setup */
    movl %ebx, %esi

    /* Set ESP to 16-byte aligned top of 16 KiB kernel_stack in .bss.
     * SysV i386 cdecl expects ESP % 16 == 0 right before a 'call' instruction. */
    movl $kernel_stack_top, %esp

    /* Clear EFLAGS (DF=0, NT=0, IOPL=0, IF=0) to a known state */
    pushl $0
    popfl

    /* Zero .bss [__bss_start, __bss_end) safely for any byte length */
    movl $__bss_end, %ecx
    subl $__bss_start, %ecx
    movl $__bss_start, %edi
    xorl %eax, %eax
    movl %ecx, %edx
    shrl $2, %ecx
    rep stosl
    movl %edx, %ecx
    andl $3, %ecx
    rep stosb

    /* Call kearly_entry(const struct myos_bootinfo *raw_bootinfo).
     * Align stack to 16 bytes before call: sub 12, push arg (4) -> 16 bytes. */
    subl $12, %esp
    pushl %esi
    call kearly_entry
    addl $16, %esp

halt_forever:
    cli
    hlt
    jmp halt_forever

/* Bad magic handler before console exists: write "BM" to COM1 and VGA cell 0/1 */
bad_boot_magic:
    /* VGA cell 0 = 'B' (white on red 0x4F), cell 1 = 'M' */
    movw $0x4F42, VGA_TEXT_ADDR
    movw $0x4F4D, VGA_TEXT_ADDR + 2

    /* COM1: wait for THRE (bounded) and send "BM\r\n" */
    movb $'B', %al
    call early_com1_putc
    movb $'M', %al
    call early_com1_putc
    movb $'\r', %al
    call early_com1_putc
    movb $'\n', %al
    call early_com1_putc

#ifdef TEST_BUILD
    movw $DEBUG_EXIT_PORT, %dx
    movb $DEBUG_EXIT_FAILURE, %al
    outb %al, %dx
#endif
    jmp halt_forever

early_com1_putc:
    pushl %eax
    pushl %ecx
    pushl %edx
    pushl %eax
    movl $COM1_TIMEOUT, %ecx
    movw $COM1_LSR, %dx
1:
    inb %dx, %al
    testb $COM1_LSR_THRE, %al
    jnz 2f
    loop 1b
2:
    popl %eax
    movw $COM1_PORT, %dx
    outb %al, %dx
    popl %edx
    popl %ecx
    popl %eax
    ret

/* 16 KiB kernel stack in .bss, 16-byte aligned per cdecl ABI */
.section .bss
.align 16
kernel_stack_bottom:
    .space 16384
kernel_stack_top:

.section .note.GNU-stack,"",@progbits
