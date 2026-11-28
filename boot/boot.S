/*
 * MyOS Stage 1 Bootloader
 * 512-byte BIOS boot sector, 16-bit real mode, AT&T syntax (GAS)
 *
 * Boot process:
 *   1. BIOS loads this sector at 0x0000:0x7C00 (or 0x07C0:0x0000)
 *   2. Normalize CS:IP with far jump
 *   3. Set up segments (DS=ES=SS=0), stack at 0x7C00
 *   4. Save boot drive from DL (passed by BIOS)
 *   5. Initialize COM1 serial (115200 8N1)
 *   6. Clear screen (INT 10h AH=0x00 AL=0x03)
 *   7. Print banner + boot drive
 *   8. Load stage 2 from LBA 1 to 0x0000:0x7E00
 *      - Check INT 13h extensions ONCE at startup
 *      - If supported, use AH=0x42 (LBA) for all retries
 *      - If not supported, use CHS (AH=0x02) for all retries
 *      - Retry up to 3 times with disk reset between attempts
 *   9. Verify stage 2 magic (0x594D = 'M','Y')
 *  10. Jump to stage 2 at 0x0000:0x7E02, pass boot drive in DL
 *
 * References:
 *   - BIOS Boot Specification (BBS)
 *   - INT 13h: BIOS Disk Services (Ralf Brown's Interrupt List)
 *   - INT 10h: BIOS Video Services
 *   - UART 16550: COM1 at 0x3F8
 */

#include "boot.inc"

.code16
.section .text
.global _start

/* ============================================================
 * ENTRY POINT: BIOS loads us at physical 0x7C00
 * Some BIOSes enter as 0x07C0:0x0000, others as 0x0000:0x7C00
 * Normalize with far jump to 0x0000:start_real
 * ============================================================ */
_start:
    cli                         /* Disable interrupts while setting up segments */
    ljmp $BOOT_LOAD_SEG, $start_real  /* Far jump to normalize CS=0, IP=start_real */

start_real:
    /* --------------------------------------------------------
     * Segment setup: DS=ES=SS=0, stack at 0x7C00 (grows down)
     * Stack must be valid before any CALL/INT/PUSH
     * -------------------------------------------------------- */
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $STACK_TOP, %sp
    sti                         /* Re-enable interrupts */
    cld                         /* String ops increment (forward) */

    /* --------------------------------------------------------
     * SAVE BOOT DRIVE IMMEDIATELY
     * BIOS passes boot drive in DL (0x00=floppy, 0x80=first HDD)
     * Any INT call can clobber DL, so save it FIRST.
     * -------------------------------------------------------- */
    movb %dl, boot_drive

    /* --------------------------------------------------------
     * INITIALIZE COM1 SERIAL PORT (0x3F8)
     * 115200 baud, 8 data bits, no parity, 1 stop bit (8N1)
     * Divisor = 1843200/(16*baud) = 1 for 115200
     * Ref: UART 16550 datasheet, INT 14h not used (direct port I/O)
     * -------------------------------------------------------- */
    call com1_init

    /* --------------------------------------------------------
     * CLEAR SCREEN: INT 10h AH=0x00 AL=0x03 (80x25 text mode)
     * Also homes cursor to (0,0)
     * -------------------------------------------------------- */
    movb $VIDEO_CLEAR_SCREEN, %al
    movb $0x00, %ah
    int $INT_VIDEO

    /* --------------------------------------------------------
     * PRINT BANNER + BOOT DRIVE
     * -------------------------------------------------------- */
    movw $banner_msg, %si
    call puts
    movw $boot_drive_msg, %si
    call puts
    movb boot_drive, %al
    call put_hex8
    movw $crlf, %si
    call puts

    /* --------------------------------------------------------
     * CHECK INT 13h EXTENSIONS SUPPORT ONCE AT STARTUP
     * AH=0x41, BX=0x55AA, DL=boot_drive
     * On success: CF=0, BX=0xAA55, use LBA (AH=0x42)
     * On failure: CF=1, use CHS (AH=0x02)
     * Result stored in use_lba (1 byte)
     * -------------------------------------------------------- */
    movw $0x55AA, %bx
    movb $INT_DISK_EXT, %ah
    movb boot_drive, %dl
    BIOS_INT13
    jc use_chs
    /* Extensions supported */
    movb $1, use_lba
    jmp retry_init

use_chs:
    /* Extensions not supported */
    movb $0, use_lba

retry_init:
    /* Initialize retry counter in memory (not in register!) */
    movb $MAX_RETRIES, retry_left

try_read:
#ifdef TEST_BUILD
    /* Print one dot per read attempt */
    pushw %ax
    movb $'.', %al
    call com1_putc
    popw %ax
#endif

    /* Choose read path based on use_lba */
    cmpb $1, use_lba
    je try_read_lba

try_read_chs:
    call read_chs
    jnc verify_stage2
    jmp read_failed_retry

try_read_lba:
    call read_lba
    jnc verify_stage2

read_failed_retry:
    /* Disk read failed: reset disk and retry */
    decb retry_left
    jz read_failed                 /* No retries left */

    /* Reset disk controller (AH=0x00) */
    movb $INT_DISK_RESET, %ah
    movb boot_drive, %dl
    BIOS_INT13
    jmp try_read

read_failed:
    /* --------------------------------------------------------
     * DISK READ ERROR: print status from AH and halt
     * -------------------------------------------------------- */
    movw $disk_error_msg, %si
    call puts
    /* AH contains error code from last INT 13h call */
    movb %ah, %al
    call put_hex8
    movw $crlf, %si
    call puts
    jmp halt_failure

verify_stage2:
    /* --------------------------------------------------------
     * VALIDATE STAGE 2 MAGIC
     * First word at 0x7E00 must be 0x594D ('M','Y' little-endian)
     * -------------------------------------------------------- */
    movw $STAGE2_LOAD_SEG, %ax
    movw %ax, %ds
    cmpw $STAGE2_MAGIC, STAGE2_LOAD_OFF
    jne bad_magic

    /* --------------------------------------------------------
     * SUCCESS: Print message and jump to stage 2
     * Stage 2 code starts at 0x7E02 (after 2-byte magic)
     * Pass boot drive in DL
     * -------------------------------------------------------- */
    movw $stage2_ok_msg, %si
    call puts

    movb boot_drive, %dl
    ljmp $STAGE2_LOAD_SEG, $STAGE2_ENTRY_OFF

bad_magic:
    /* Restore DS=0 for our data segment */
    xorw %ax, %ax
    movw %ax, %ds
    movw $bad_magic_msg, %si
    call puts
    jmp halt_failure

halt_failure:
#ifdef TEST_BUILD
    /* Write failure code to debug exit port */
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
 * COM1 INITIALIZATION: 115200 8N1
 * Ref: UART 16550 datasheet
 *   DLAB=1 -> divisor registers at 0x3F8/0x3F9
 *   Divisor = 1843200 / (16 * baud) = 1 for 115200
 *   LCR=0x03: 8N1, DLAB=0
 *   FCR=0x01: Enable FIFO
 * ============================================================ */
com1_init:
    /* Set DLAB=1 to access divisor registers */
    movb $0x80, %al
    movw $0x3FB, %dx          /* LCR (Line Control Register) */
    outb %al, %dx

    /* Divisor low byte = 1 */
    movb $0x01, %al
    movw $0x3F8, %dx            /* DLL (Divisor Latch Low) */
    outb %al, %dx

    /* Divisor high byte = 0 */
    movb $0x00, %al
    movw $0x3F9, %dx          /* DLH (Divisor Latch High) */
    outb %al, %dx

    /* LCR: 8 data bits, no parity, 1 stop bit, DLAB=0 */
    movb $0x03, %al
    movw $0x3FB, %dx
    outb %al, %dx

    /* FCR: Enable FIFO, clear TX/RX queues */
    movb $0x01, %al
    movw $0x3FA, %dx          /* FCR (FIFO Control Register) */
    outb %al, %dx

    ret

/* ============================================================
 * PUTS: Print null-terminated string at DS:SI
 * Output to BOTH screen (INT 10h AH=0x0E) and COM1 serial
 * Register contract:
 *   Input:  DS:SI = pointer to null-terminated string
 *   Output: none
 *   Clobbers: AX, BX, SI (all saved/restored)
 * ============================================================ */
puts:
    pushw %ax
    pushw %bx
    pushw %si
puts_loop:
    lodsb                       /* Load byte from DS:SI into AL, increment SI */
    testb %al, %al
    jz puts_done
    /* Save character for serial output */
    pushw %ax
    /* Screen: INT 10h AH=0x0E, BH=page, BL=color */
    movb $VIDEO_TELETYPE, %ah
    movb $0x00, %bh
    movb $0x07, %bl
    int $INT_VIDEO
    /* Serial: poll LSR THRE bit, then write to THR */
    popw %ax
    call com1_putc
    jmp puts_loop
puts_done:
    popw %si
    popw %bx
    popw %ax
    ret

/* ============================================================
 * COM1_PUTC: Write AL to COM1 (polling THRE)
 * Register contract:
 *   Input:  AL = character to write
 *   Output: none
 *   Clobbers: AX, DX (saved/restored)
 * ============================================================ */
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

/* ============================================================
 * PUT_HEX8: Print AL as two hex digits
 * Register contract:
 *   Input:  AL = byte to print
 *   Output: none
 *   Clobbers: AX, BX (saved/restored)
 * ============================================================ */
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
 * READ_LBA: Read 1 sector from LBA 1 using INT 13h AH=0x42
 * Uses Disk Address Packet (DAP) at dap_buffer
 * Register contract:
 *   Input:  DL = boot drive
 *   Output: CF=0 on success, CF=1 on error (AH=error code)
 *   Clobbers: AX, SI, DI, flags
 * ============================================================ */
read_lba:
    /* Build DAP at dap_buffer */
    movb $DAP_SIZE, dap_buffer       /* Packet size (16 bytes) */
    movb $DAP_RESERVED, dap_buffer+1 /* Reserved */
    movw $STAGE2_SECTORS, dap_buffer+2 /* Sector count = STAGE2_SECTORS */
    movw $STAGE2_LOAD_OFF, dap_buffer+4  /* Offset = 0x7E00 */
    movw $STAGE2_LOAD_SEG, dap_buffer+6  /* Segment = 0x0000 */
    /* LBA = 1 (64-bit, little-endian) */
    movl $1, dap_buffer+8
    movl $0, dap_buffer+12

    /* AH=0x42 Extended Read, SI=DAP, DL=drive */
    movb $INT_DISK_READ_EXT, %ah
    movw $dap_buffer, %si
    movb boot_drive, %dl
    BIOS_INT13
    ret

/* ============================================================
 * READ_CHS: Read 1 sector using CHS (INT 13h AH=0x02)
 * LBA 1 -> Cylinder 0, Sector 2, Head 0
 * Register contract:
 *   Input:  DL = boot drive
 *   Output: CF=0 on success, CF=1 on error (AH=error code)
 *   Clobbers: AX, BX, ES, flags
 * ============================================================ */
read_chs:
    movb $INT_DISK_READ_CHS, %ah    /* AH=0x02 Read sectors */
    movb $STAGE2_SECTORS, %al       /* AL=STAGE2_SECTORS sectors */
    movb $0, %ch                    /* CH=0 cylinder low */
    movb $2, %cl                    /* CL=2 sector (1-based, bits 0-5) */
    movb $0, %dh                    /* DH=0 head */
    movb boot_drive, %dl            /* DL=drive */
    movw $STAGE2_LOAD_SEG, %bx      /* ES:BX = destination */
    movw %bx, %es
    movw $STAGE2_LOAD_OFF, %bx
    BIOS_INT13
    ret

/* ============================================================
 * DATA (placed in .text section, before .org 510)
 * ============================================================ */

boot_drive: .byte 0
use_lba:    .byte 0          /* 1 = use LBA (AH=0x42), 0 = use CHS (AH=0x02) */
retry_left: .byte 0          /* Retry counter (memory, not register!) */

.align 2
dap_buffer: .zero DAP_SIZE

/* Messages - kept short to fit in 510 bytes */
banner_msg: .asciz "MyOS v0.1\r\n"
boot_drive_msg: .asciz "Boot drv: 0x"
crlf: .asciz "\r\n"
disk_error_msg: .asciz "Disk err: 0x"
bad_magic_msg: .asciz "Bad stage2 magic\r\n"
stage2_ok_msg: .asciz "Stage2 OK\r\n"

/* ============================================================
 * PADDING AND BOOT SIGNATURE
 * Must be exactly 512 bytes total, with 0x55AA at bytes 510-511
 * ============================================================ */
.org 510
.word BOOT_SIGNATURE
