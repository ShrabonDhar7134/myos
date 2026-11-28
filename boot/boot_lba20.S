/*
 * MyOS Stage 1 Bootloader - LBA 20 Read Test Variant
 * Reads LBA 20 (beyond end of 10-sector image) to trigger real BIOS read error
 * 512-byte BIOS boot sector, 16-bit real mode, AT&T syntax (GAS)
 */

#include "boot.inc"

.code16
.section .text
.global _start

/* ============================================================
 * ENTRY POINT: BIOS loads us at physical 0x7C00
 * ============================================================ */
_start:
    cli
    ljmp $BOOT_LOAD_SEG, $start_real

start_real:
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $STACK_TOP, %sp
    sti
    cld

    /* Save boot drive immediately */
    movb %dl, boot_drive

    /* Initialize COM1 */
    call com1_init

    /* Clear screen */
    movb $VIDEO_CLEAR_SCREEN, %al
    movb $0x00, %ah
    int $INT_VIDEO

    /* Print banner + boot drive */
    movw $banner_msg, %si
    call puts
    movw $boot_drive_msg, %si
    call puts
    movb boot_drive, %al
    call put_hex8
    movw $crlf, %si
    call puts

    /* Load from LBA 20 (beyond end of 10-sector image) */
    movb $MAX_RETRIES, %cl

try_read:
    /* Check for INT 13h extensions support */
    movw $0x55AA, %bx
    movb $INT_DISK_EXT, %ah
    movb boot_drive, %dl
    int $INT_DISK
    jc try_chs

    /* Extensions supported: use AH=0x42 with DAP for LBA 20 */
    call read_lba20
    jnc verify_stage2

try_chs:
    call read_chs
    jnc verify_stage2

    /* Read failed: reset disk and retry */
    decb %cl
    jz read_failed

#ifdef TEST_BUILD
    /* Print dot for each retry attempt */
    pushw %ax
    movb $'.', %al
    call com1_putc
    popw %ax
#endif

    movb $INT_DISK_RESET, %ah
    movb boot_drive, %dl
    int $INT_DISK
    jmp try_read

read_failed:
    movw $disk_error_msg, %si
    call puts
    movb %ah, %al
    call put_hex8
    movw $crlf, %si
    call puts
    jmp halt_failure

verify_stage2:
    movw $STAGE2_LOAD_SEG, %ax
    movw %ax, %ds
    cmpw $STAGE2_MAGIC, STAGE2_LOAD_OFF
    jne bad_magic

    movw $stage2_ok_msg, %si
    call puts

    movb boot_drive, %dl
    ljmp $STAGE2_LOAD_SEG, $STAGE2_ENTRY_OFF

bad_magic:
    xorw %ax, %ax
    movw %ax, %ds
    movw $bad_magic_msg, %si
    call puts
    jmp halt_failure

halt_failure:
#ifdef TEST_BUILD
    movw $DEBUG_EXIT_PORT, %dx
    movb $DEBUG_EXIT_FAILURE, %al
    outb %al, %dx
#endif
    jmp halt_loop

halt_loop:
    cli
    hlt
    jmp halt_loop

/* ============================================================
 * READ_LBA20: Read 1 sector from LBA 20 using INT 13h AH=0x42
 * ============================================================ */
read_lba20:
    movb $DAP_SIZE, dap_buffer
    movb $DAP_RESERVED, dap_buffer+1
    movw $1, dap_buffer+2
    movw $STAGE2_LOAD_OFF, dap_buffer+4
    movw $STAGE2_LOAD_SEG, dap_buffer+6
    movl $20, dap_buffer+8
    movl $0, dap_buffer+12

    movb $INT_DISK_READ_EXT, %ah
    movw $dap_buffer, %si
    movb boot_drive, %dl
    int $INT_DISK
    ret

read_chs:
    movb $INT_DISK_READ_CHS, %ah
    movb $1, %al
    movb $0, %ch
    movb $2, %cl
    movb $0, %dh
    movb boot_drive, %dl
    movw $STAGE2_LOAD_SEG, %bx
    movw %bx, %es
    movw $STAGE2_LOAD_OFF, %bx
    int $INT_DISK
    ret

com1_init:
    movb $0x80, %al
    movw $0x3FB, %dx
    outb %al, %dx
    movb $0x01, %al
    movw $0x3F8, %dx
    outb %al, %dx
    movb $0x00, %al
    movw $0x3F9, %dx
    outb %al, %dx
    movb $0x03, %al
    movw $0x3FB, %dx
    outb %al, %dx
    movb $0x01, %al
    movw $0x3FA, %dx
    outb %al, %dx
    ret

puts:
    pushw %ax
    pushw %bx
    pushw %si
puts_loop:
    lodsb
    testb %al, %al
    jz puts_done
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
    pushw %ax
    movw $0x3FD, %dx
com1_wait:
    inb %dx, %al
    testb $COM1_LSR_THRE, %al
    jz com1_wait
    popw %ax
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
    pushw %ax
    pushw %bx
    movb $VIDEO_TELETYPE, %ah
    movb $0x00, %bh
    movb $0x07, %bl
    int $INT_VIDEO
    call com1_putc
    popw %bx
    popw %ax
    ret

/* ============================================================
 * DATA (placed in .text section before .org 510)
 * ============================================================ */

boot_drive: .byte 0

.align 2
dap_buffer: .zero DAP_SIZE

banner_msg: .asciz "MyOS v0.1\r\n"
boot_drive_msg: .asciz "Boot drv: 0x"
crlf: .asciz "\r\n"
disk_error_msg: .asciz "Disk err: 0x"
bad_magic_msg: .asciz "Bad stage2 magic\r\n"
stage2_ok_msg: .asciz "Stage2 OK\r\n"

.org 510
.word BOOT_SIGNATURE
