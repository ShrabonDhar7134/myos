/*
 * MyOS Stage 2 Stub (throwaway - replaced in Experiment 4)
 * 512 bytes, 16-bit real mode, AT&T syntax (GAS)
 *
 * Loaded at 0x0000:0x7E00 by stage 1.
 * First 2 bytes = magic 0x594D ('M','Y' little-endian)
 * Code entry at 0x7E02.
 *
 * Receives boot drive in DL from stage 1.
 * Prints "Stage 2 reached (16-bit)\r\n" and the boot drive,
 * then halts.
 *
 * This is a TEMPORARY placeholder for Experiment 3.
 * Experiment 4 will replace this with protected-mode transition code.
 */

#include "boot.inc"

.code16
.section .text
.global _stage2_start

/* ============================================================
 * STAGE 2 ENTRY POINT
 * Loaded at 0x0000:0x7E00, magic at 0x7E00-0x7E01,
 * code starts at 0x7E02
 * ============================================================ */
_stage2_start:
    /* Magic word - must match STAGE2_MAGIC (0x594D) */
#ifdef BAD_MAGIC
    .word 0x0000
#else
    .word STAGE2_MAGIC
#endif

    /* --------------------------------------------------------
     * ENTRY: DL = boot drive (passed from stage 1)
     * Save it immediately before any BIOS call clobbers it
     * -------------------------------------------------------- */
    movb %dl, stage2_boot_drive

    /* Normalize segments (stage 1 left DS=0, but be safe) */
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7E00, %sp          /* Stack below stage 2 */
    sti
    cld

    /* --------------------------------------------------------
     * INITIALIZE COM1 (same as stage 1)
     * -------------------------------------------------------- */
    call com1_init

    /* --------------------------------------------------------
     * CLEAR SCREEN
     * -------------------------------------------------------- */
    movb $VIDEO_CLEAR_SCREEN, %al
    movb $0x00, %ah
    int $INT_VIDEO

    /* --------------------------------------------------------
     * PRINT STAGE 2 BANNER
     * -------------------------------------------------------- */
    movw $stage2_banner, %si
    call puts

    /* --------------------------------------------------------
     * PRINT BOOT DRIVE FROM STAGE 1
     * -------------------------------------------------------- */
    movw $stage2_drive_msg, %si
    call puts
    movb stage2_boot_drive, %al
    call put_hex8
    movw $crlf, %si
    call puts

    /* --------------------------------------------------------
     * HALT
     * -------------------------------------------------------- */
#ifdef TEST_BUILD
    /* Write success code to debug exit port */
    movw $DEBUG_EXIT_PORT, %dx
    movb $DEBUG_EXIT_SUCCESS, %al
    outb %al, %dx
#endif

halt_loop:
    cli
    hlt
    jmp halt_loop

/* ============================================================
 * COM1 INITIALIZATION (duplicate from stage 1 - no code sharing yet)
 * ============================================================ */
com1_init:
    movb $0x80, %al
    movw $0x3FB, %dx      /* LCR (Line Control Register) */
    outb %al, %dx
    movb $0x01, %al
    movw $0x3F8, %dx        /* DLL (Divisor Latch Low) */
    outb %al, %dx
    movb $0x00, %al
    movw $0x3F9, %dx      /* DLH (Divisor Latch High) */
    outb %al, %dx
    movb $0x03, %al
    movw $0x3FB, %dx      /* LCR */
    outb %al, %dx
    movb $0x01, %al
    movw $0x3FA, %dx      /* FCR (FIFO Control Register) */
    outb %al, %dx
    ret

/* ============================================================
 * PUTS: Print null-terminated string at DS:SI
 * Output to BOTH screen (INT 10h AH=0x0E) and COM1 serial
 * ============================================================ */
puts:
    pushw %ax
    pushw %bx
    pushw %si
puts_loop:
    lodsb
    testb %al, %al
    jz puts_done
    /* Save character for serial output */
    pushw %ax
    movb $VIDEO_TELETYPE, %ah
    movb $0x00, %bh
    movb $0x07, %bl
    int $INT_VIDEO
    popw %ax
    call com1_putc
    jmp puts_loop
puts_done:
    popw %si
    popw %bx
    popw %ax
    ret

com1_putc:
    pushw %dx
    pushw %ax             /* Save character in AL */
    movw $0x3FD, %dx      /* LSR (Line Status Register) */
com1_wait:
    inb %dx, %al
    testb $COM1_LSR_THRE, %al
    jz com1_wait
    popw %ax              /* Restore character in AL */
    movw $0x3F8, %dx
    outb %al, %dx
    popw %dx
    ret

put_hex8:
    pushw %ax
    pushw %bx
    movb %al, %bl
    shrb $4, %al
    call put_nibble
    movb %bl, %al
    andb $0x0F, %al
    call put_nibble
    popw %bx
    popw %ax
    ret

put_nibble:
    cmpb $10, %al
    jl put_digit
    addb $'A' - 10, %al
    jmp put_char
put_digit:
    addb $'0', %al
put_char:
    /* Screen: INT 10h AH=0x0E, BH=page, BL=color */
    pushw %ax
    pushw %bx             /* Save BL/BH (clobbered by video call) */
    movb $VIDEO_TELETYPE, %ah
    movb $0x00, %bh
    movb $0x07, %bl
    int $INT_VIDEO
    /* Serial */
    call com1_putc
    popw %bx              /* Restore BL/BH */
    popw %ax
    ret

/* ============================================================
 * DATA (placed in .text section, before .org 510)
 * ============================================================ */

stage2_boot_drive: .byte 0

stage2_banner: .asciz "Stage 2 reached (16-bit)\r\n"
stage2_drive_msg: .asciz "Boot drive (from stage 1): 0x"
crlf: .asciz "\r\n"

/* ============================================================
 * PADDING AND BOOT SIGNATURE (not a boot sector, but keep 512 bytes)
 * ============================================================ */
.org 510
.word 0x0000   /* Not a boot sector, but pad to 512 bytes */
