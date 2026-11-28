/*
 * MyOS Smoke Test Boot Sector (negative test)
 * 512 bytes, writes marker 'M' to COM1 (0x3F8), exits via isa-debug-exit with value 0x11
 * Expected QEMU exit status: (0x11 << 1) | 1 = 35 (FAIL)
 * DEBUG_EXIT_PORT is injected via -DDEBUG_EXIT_PORT from Makefile
 */

.code16
.section .text
.global _start
_start:

/* BIOS loads us at 0x7C00:0x0000 (CS=0, IP=0x7C00) */
/* Set up segments */
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7C00, %sp

/* Initialize COM1 (0x3F8) - 115200 8N1 */
    movw $0x3FB, %dx
    movb $0x80, %al        /* DLAB = 1 */
    outb %al, %dx          /* Line Control Register */
    movw $0x3F8, %dx
    movb $0x01, %al        /* Divisor low byte (115200) */
    outb %al, %dx          /* Divisor Latch Low */
    movw $0x3F9, %dx
    movb $0x00, %al        /* Divisor high byte */
    outb %al, %dx          /* Divisor Latch High */
    movw $0x3FB, %dx
    movb $0x03, %al        /* 8 bits, no parity, 1 stop bit */
    outb %al, %dx          /* Line Control Register */
    movw $0x3F9, %dx
    movb $0x00, %al        /* No interrupts */
    outb %al, %dx          /* Interrupt Enable Register */
    movw $0x3FA, %dx
    movb $0x07, %al        /* Enable FIFO, clear, 14-byte threshold */
    outb %al, %dx          /* FIFO Control Register */

/* Wait for transmitter holding register empty */
1:
    movw $0x3FD, %dx
    inb %dx, %al           /* Line Status Register */
    testb $0x20, %al       /* THRE bit */
    jz 1b

/* Write marker 'M' (0x4D) to COM1 */
    movw $0x3F8, %dx
    movb $0x4D, %al
    outb %al, %dx

/* Wait for transmission complete */
2:
    movw $0x3FD, %dx
    inb %dx, %al
    testb $0x40, %al       /* TEMT bit */
    jz 2b

/* Exit QEMU via isa-debug-exit (port DEBUG_EXIT_PORT) with value 0x11 (failure) */
/* QEMU exit status = (value << 1) | 1 = (0x11 << 1) | 1 = 0x23 = 35 */
    movw $DEBUG_EXIT_PORT, %dx
    movb $0x11, %al
    outb %al, %dx

/* Halt (should not reach here if isa-debug-exit works) */
3:
    hlt
    jmp 3b

/* Pad to 510 bytes + boot signature (0x55AA) */
.org 0x1FE
.word 0xAA55
