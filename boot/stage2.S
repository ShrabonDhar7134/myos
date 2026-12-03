/*
 * MyOS Stage 2 Bootloader (Experiment 4a: Protected Mode Activation)
 * Linked at 0x7E00, padded to STAGE2_SECTORS * 512 = 8192 bytes.
 * 16-bit real mode -> E820 memory map -> A20 enable/verify -> GDT -> 32-bit PM.
 * AT&T syntax (GAS default) per ADR-003.
 *
 * GDT Flat Model Descriptor Bit Layout (64 bits, little-endian in memory):
 *   Bits 63..56 : Base[31:24]  (0x00)
 *   Bit  55     : G (Granularity: 1 = 4 KiB pages -> 4 GiB max)
 *   Bit  54     : D/B (1 = 32-bit default operand/address size)
 *   Bit  53     : L (0 = not 64-bit long mode)
 *   Bit  52     : AVL (0 = available for OS)
 *   Bits 51..48 : Limit[19:16] (0xF -> 0xFFFFF total limit)
 *   Bit  47     : P (Present = 1)
 *   Bits 46..45 : DPL (Descriptor Privilege Level = 00, ring 0)
 *   Bit  44     : S (1 = code/data segment)
 *   Bits 43..40 : Type (0xA = 1010b code exec/read; 0x2 = 0010b data r/w)
 *   Bits 39..16 : Base[23:0]   (0x000000)
 *   Bits 15..0  : Limit[15:0]  (0xFFFF)
 *
 *   Code descriptor (0x08): 0x00CF9A000000FFFF -> bytes: ff ff 00 00 00 9a cf 00
 *   Data descriptor (0x10): 0x00CF92000000FFFF -> bytes: ff ff 00 00 00 92 cf 00
 */

#include "boot.inc"
#include "bootinfo.inc"

#ifndef TEST_STOP_AFTER_PM
#include "kernel_size.inc"
#if KERNEL_SECTORS > KERNEL_MAX_SECTORS
#error "KERNEL_SECTORS exceeds KERNEL_MAX_SECTORS (512)"
#endif
#endif

.code16
.section .text
.global _stage2_start

/* ============================================================
 * STAGE 2 HEADER & ENTRY POINT
 * Loaded at 0x0000:0x7E00; magic 'MY' at 0x7E00, code entry at 0x7E02.
 * ============================================================ */
_stage2_start:
#ifdef BAD_MAGIC
    .word 0x0000
#else
    .word STAGE2_MAGIC
#endif

stage2_entry:
    /* 1. Set DS=ES=SS=0, SP=0x7C00 (grows down below stage 1), cld.
     *    Save DL (boot drive) immediately after setting DS=0. */
    cli
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $STACK_TOP, %sp
    sti
    cld
    movb %dl, boot_drive_rm

    /* 2. Print Stage 2 banner and boot drive (COM1 already initialized by stage 1) */
    movw $msg_stage2_banner, %si
    call rm_puts
    movw $msg_boot_drv, %si
    call rm_puts
    movb boot_drive_rm, %al
    call rm_put_hex8
    movw $msg_crlf, %si
    call rm_puts

    /* 3. Collect E820 memory map into BOOTINFO_ADDR (0x0500) */
    call detect_e820
    testw %ax, %ax
    jnz e820_ok
    movw $msg_e820_fail, %si
    call rm_puts
    jmp rm_halt_failure

e820_ok:
    movw $msg_e820_ok, %si
    call rm_puts

    /* 4. Optional test hook (TEST_BUILD only): disable A20 before testing */
#if defined(TEST_BUILD) && defined(TEST_DISABLE_A20)
    call test_disable_a20
#endif

    /* Check A20; enable if disabled */
    call enable_a20
    cmpw $0, %ax
    je a20_fail_path
    cmpw $1, %ax
    je a20_already_on
    movw $msg_a20_enabled, %si
    call rm_puts
    jmp after_a20

a20_already_on:
    movw $msg_a20_on, %si
    call rm_puts
    jmp after_a20

a20_fail_path:
    movw $msg_a20_fail, %si
    call rm_puts
    jmp rm_halt_failure

after_a20:
#ifndef TEST_STOP_AFTER_PM
    call load_kernel
#endif

    /* 5. Load GDT and switch to 32-bit protected mode */
setup_pm:
    cli                         /* No IDT in PM: any interrupt would triple-fault */
    movw $msg_entering_pm, %si
    call rm_puts
    cli                         /* Re-assert IF=0 in case BIOS INT 10h touched flags */

    lgdt gdt_desc

    movl %cr0, %eax
    orl $CR0_PE, %eax           /* Set CR0.PE (bit 0) */
    movl %eax, %cr0
    ljmp $KERNEL_CS, $pm_entry  /* Flush pipeline and load CS=0x08 */

/* ============================================================
 * RM_HALT_FAILURE: Halt (or exit 35 via isa-debug-exit in TEST_BUILD)
 * Register contract:
 *   Input:  none
 *   Output: does not return
 *   Clobbers: AX, DX
 * ============================================================ */
rm_halt_failure:
#ifdef TEST_BUILD
    movw $DEBUG_EXIT_PORT, %dx
    movb $DEBUG_EXIT_FAILURE, %al
    outb %al, %dx
#endif
rm_halt_loop:
    cli
    hlt
    jmp rm_halt_loop

/* ============================================================
 * RM_PUTC: Print AL to VGA (INT 10h AH=0x0E) and COM1 (polling THRE)
 * Register contract:
 *   Input:  AL = character to print
 *   Output: none
 *   Clobbers: none (saves/restores AX, BX, CX, DX)
 * ============================================================ */
rm_putc:
    pushw %ax
    pushw %bx
    pushw %cx
    pushw %dx

    /* Screen: INT 10h AH=0x0E, BH=0, BL=0x07 (save/restore AX across BIOS call) */
    pushw %ax
    movb $VIDEO_TELETYPE, %ah
    movb $0x00, %bh
    movb $0x07, %bl
    int $INT_VIDEO
    popw %ax

    /* Serial: bounded wait for COM1 LSR THRE bit (bit 5) */
    pushw %ax
    movw $COM1_TIMEOUT, %cx
    movw $COM1_LSR, %dx
rm_putc_wait:
    inb %dx, %al
    testb $COM1_LSR_THRE, %al
    jnz rm_putc_ready
    loop rm_putc_wait
rm_putc_ready:
    popw %ax
    movw $COM1_PORT, %dx
    outb %al, %dx

    popw %dx
    popw %cx
    popw %bx
    popw %ax
    ret

/* ============================================================
 * RM_PUTS: Print null-terminated string at DS:SI
 * Register contract:
 *   Input:  DS:SI = pointer to null-terminated string
 *   Output: none
 *   Clobbers: none (saves/restores AX, SI)
 * ============================================================ */
rm_puts:
    pushw %ax
    pushw %si
rm_puts_loop:
    lodsb
    testb %al, %al
    jz rm_puts_done
    call rm_putc
    jmp rm_puts_loop
rm_puts_done:
    popw %si
    popw %ax
    ret

/* ============================================================
 * RM_PUT_HEX8: Print AL as two uppercase hex digits
 * Register contract:
 *   Input:  AL = byte to print
 *   Output: none
 *   Clobbers: none (saves/restores AX, BX)
 * ============================================================ */
rm_put_hex8:
    pushw %ax
    pushw %bx
    movb %al, %bl
    shrb $4, %al
    call rm_put_nibble
    movb %bl, %al
    andb $0x0F, %al
    call rm_put_nibble
    popw %bx
    popw %ax
    ret

/* ============================================================
 * RM_PUT_NIBBLE: Print low 4 bits of AL as one hex char
 * Register contract:
 *   Input:  AL = nibble (0..15)
 *   Output: none
 *   Clobbers: AL
 * ============================================================ */
rm_put_nibble:
    cmpb $10, %al
    jl rm_put_digit
    addb $('A' - 10), %al
    jmp rm_putc
rm_put_digit:
    addb $'0', %al
    jmp rm_putc

/* ============================================================
 * DETECT_E820: Populate struct myos_bootinfo at 0x0500 via INT 15h E820
 * Validates: count >= 1 and >= 1 usable (type 1) entry with base=0x100000,
 *            length >= 0x100000.
 * Register contract:
 *   Input:  DS=0, ES=0
 *   Output: AX = 1 on success, AX = 0 on failure
 *   Clobbers: EAX, EBX, ECX, EDX, DI, SI, flags (saves/restores BP)
 * ============================================================ */
detect_e820:
    pushw %bp

    /* Initialize bootinfo header at 0x0500 */
    movl $BOOTINFO_MAGIC, BOOTINFO_ADDR + BOOTINFO_OFF_MAGIC
    movzbl boot_drive_rm, %eax
    movl %eax, BOOTINFO_ADDR + BOOTINFO_OFF_BOOT_DRIVE
    movl $0, BOOTINFO_ADDR + BOOTINFO_OFF_E820_COUNT
    movl $0, BOOTINFO_ADDR + BOOTINFO_OFF_RESERVED

    /* Zero e820_entry_sizes[0..63] (16 dwords) */
    movw $(BOOTINFO_ADDR + BOOTINFO_OFF_ENTRY_SIZES), %di
    movw $(E820_MAX_ENTRIES / 4), %cx
    xorl %eax, %eax
    cld
    rep stosl

    xorl %ebx, %ebx
    xorw %bp, %bp
    movw $(BOOTINFO_ADDR + BOOTINFO_OFF_ENTRIES), %di

e820_loop:
    cmpw $E820_MAX_ENTRIES, %bp
    jge e820_done

    /* Zero entire 24-byte E820 entry buffer before BIOS call (acpi_ext starts at 0) */
    movl $0, %es:0(%di)
    movl $0, %es:4(%di)
    movl $0, %es:8(%di)
    movl $0, %es:12(%di)
    movl $0, %es:16(%di)
    movl $0, %es:20(%di)

    movl $E820_FUNC, %eax
    movl $E820_SMAP_MAGIC, %edx
    movl $E820_ENTRY_SIZE, %ecx
#if defined(TEST_BUILD) && defined(TEST_FORCE_NO_E820)
    stc
#else
    int $INT_SYSTEM
#endif
    jc e820_carry_set

    cmpl $E820_SMAP_MAGIC, %eax
    jne e820_fail

    /* Accept only 20..24-byte E820 responses; reject <20 or >24 */
    cmpl $E820_MIN_ENTRY_SIZE, %ecx
    jb e820_next_check
    cmpl $E820_ENTRY_SIZE, %ecx
    ja e820_next_check

    /* Record exact BIOS-returned entry size in e820_entry_sizes[bp] */
    movw %bp, %si
    movb %cl, BOOTINFO_ADDR + BOOTINFO_OFF_ENTRY_SIZES(%si)

    incw %bp
    addw $E820_ENTRY_SIZE, %di

e820_next_check:
    testl %ebx, %ebx
    jz e820_done
    jmp e820_loop

e820_carry_set:
    /* CF=1 on first call -> E820 unsupported; CF=1 after >=1 entry -> end of list */
    testw %bp, %bp
    jz e820_fail

e820_done:
    movzwl %bp, %eax
    movl %eax, BOOTINFO_ADDR + BOOTINFO_OFF_E820_COUNT
    testw %bp, %bp
    jz e820_fail

    /* Validate: >=1 entry with type=1, base=0x100000, length>=0x100000 */
    movw $(BOOTINFO_ADDR + BOOTINFO_OFF_ENTRIES), %si
    movw %bp, %cx
e820_validate_loop:
    cmpl $E820_TYPE_USABLE, E820_OFF_TYPE(%si)
    jne e820_validate_next
    cmpl $0, E820_OFF_BASE+4(%si)
    jne e820_validate_next
    cmpl $MIN_HIGH_MEM_ADDR, E820_OFF_BASE(%si)
    jne e820_validate_next
    /* Length >= 0x100000 (either high dword > 0 or low dword >= 0x100000) */
    cmpl $0, E820_OFF_LENGTH+4(%si)
    ja e820_valid_found
    cmpl $MIN_HIGH_MEM_ADDR, E820_OFF_LENGTH(%si)
    jae e820_valid_found
e820_validate_next:
    addw $E820_ENTRY_SIZE, %si
    loop e820_validate_loop

e820_fail:
    xorw %ax, %ax
    popw %bp
    ret

e820_valid_found:
    movw $1, %ax
    popw %bp
    ret

/* ============================================================
 * A20_CHECK: Test A20 using 0000:0500 vs FFFF:0510 wrap-around
 * Saves and restores original bytes at both addresses.
 * Register contract:
 *   Input:  none
 *   Output: AX = 1 if A20 enabled, AX = 0 if disabled
 *   Clobbers: AX (saves/restores BX, DS, ES, flags)
 * ============================================================ */
a20_check:
#if defined(TEST_BUILD) && defined(TEST_FORCE_A20_FAIL)
    xorw %ax, %ax
    ret
#else
    pushf
    cli
    pushw %bx
    pushw %ds
    pushw %es

    xorw %ax, %ax
    movw %ax, %ds
    movw $0xFFFF, %ax
    movw %ax, %es

    /* Save original bytes */
    movb %ds:0x0500, %bl
    movb %es:0x0510, %bh

    /* Write distinct values */
    movb $0x00, %ds:0x0500
    movb $0xFF, %es:0x0510

    /* If DS:0500 became 0xFF, address wrapped -> A20 disabled */
    cmpb $0xFF, %ds:0x0500
    je a20_is_off
    movw $1, %ax
    jmp a20_restore

a20_is_off:
    xorw %ax, %ax

a20_restore:
    movb %bh, %es:0x0510
    movb %bl, %ds:0x0500

    popw %es
    popw %ds
    popw %bx
    popf
    ret
#endif

#if defined(TEST_BUILD) && defined(TEST_DISABLE_A20)
/* ============================================================
 * TEST_DISABLE_A20: Disable A20 via port 0x92 (TEST_BUILD only)
 * Clears bit 1 (A20) and ensures bit 0 (fast reset) is 0, preserving bits 2..7.
 * Register contract:
 *   Input:  none
 *   Output: none
 *   Clobbers: AX
 * ============================================================ */
test_disable_a20:
    inb $PORT_FAST_A20, %al
    andb $0xFC, %al
    outb %al, $PORT_FAST_A20
    ret
#endif

/* ============================================================
 * ENABLE_A20: Check A20 and enable via BIOS / Fast A20 / KBC
 * Register contract:
 *   Input:  none
 *   Output: AX = 1 if already on, AX = 2 if enabled, AX = 0 if failed
 *   Clobbers: AX, BX, CX
 * ============================================================ */
enable_a20:
    call a20_check
    testw %ax, %ax
    jz try_a20_bios
    movw $1, %ax                /* Already on */
    ret

try_a20_bios:
    movw $0x2401, %ax
    int $INT_SYSTEM
    call a20_check
    testw %ax, %ax
    jz try_a20_fast
    movw $2, %ax
    ret

try_a20_fast:
    inb $PORT_FAST_A20, %al
    testb $0x02, %al
    jnz try_a20_kbc
    orb $0x02, %al
    andb $0xFE, %al             /* Preserve other bits; never set bit 0 (reset) */
    outb %al, $PORT_FAST_A20
    call a20_check
    testw %ax, %ax
    jz try_a20_kbc
    movw $2, %ax
    ret

try_a20_kbc:
    call kbc_enable_a20
    call a20_check
    testw %ax, %ax
    jz a20_all_failed
    movw $2, %ax
    ret

a20_all_failed:
    xorw %ax, %ax
    ret

/* ============================================================
 * KBC_ENABLE_A20: Enable A20 via 8042 controller (0x64/0x60)
 * All waits bounded by KBC_TIMEOUT.
 * Register contract:
 *   Input:  none
 *   Output: none (fails silently; caller verifies via a20_check)
 *   Clobbers: AX, BX, CX
 * ============================================================ */
kbc_enable_a20:
    call kbc_wait_in
    jc kbc_done
    movb $0xAD, %al             /* Disable keyboard */
    outb %al, $PORT_KBC_CMD

    call kbc_wait_in
    jc kbc_done
    movb $0xD0, %al             /* Read output port */
    outb %al, $PORT_KBC_CMD

    call kbc_wait_out
    jc kbc_done
    inb $PORT_KBC_DATA, %al
    movb %al, %bl

    call kbc_wait_in
    jc kbc_done
    movb $0xD1, %al             /* Write output port */
    outb %al, $PORT_KBC_CMD

    call kbc_wait_in
    jc kbc_done
    movb %bl, %al
    orb $0x02, %al              /* Set A20 bit */
    outb %al, $PORT_KBC_DATA

    call kbc_wait_in
    jc kbc_done
    movb $0xAE, %al             /* Enable keyboard */
    outb %al, $PORT_KBC_CMD

    call kbc_wait_in
kbc_done:
    ret

/* Bounded wait for KBC input buffer empty (status bit 1 == 0) */
kbc_wait_in:
    movw $KBC_TIMEOUT, %cx
kbc_wait_in_loop:
    inb $PORT_KBC_STAT, %al
    testb $0x02, %al
    jz kbc_wait_ok
    loop kbc_wait_in_loop
    stc
    ret
kbc_wait_ok:
    clc
    ret

/* Bounded wait for KBC output buffer full (status bit 0 == 1) */
kbc_wait_out:
    movw $KBC_TIMEOUT, %cx
kbc_wait_out_loop:
    inb $PORT_KBC_STAT, %al
    testb $0x01, %al
    jnz kbc_wait_ok
    loop kbc_wait_out_loop
    stc
    ret

#ifndef TEST_STOP_AFTER_PM
/* ============================================================
 * LOAD_KERNEL: Check INT 13h extensions and read KERNEL_SECTORS from KERNEL_LBA
 * into KERNEL_LOAD_BUF (0x10000) in chunks of <= 64 sectors.
 * Register contract:
 *   Input:  DS=0, ES=0, boot_drive_rm set
 *   Output: returns on success; halts (exit 35 in TEST_BUILD) on failure
 *   Clobbers: AX, BX, CX, DX, SI
 * ============================================================ */
load_kernel:
    /* 1. Check INT 13h extensions (AH=0x41) */
    movw $0x55AA, %bx
    movb $INT_DISK_EXT, %ah
    movb boot_drive_rm, %dl
    int $INT_DISK
    jc no_int13_ext
    cmpw $0xAA55, %bx
    jne no_int13_ext

    /* 2. Initialize chunked read state */
    movl $KERNEL_LBA, k_lba
    movw $KERNEL_SECTORS, k_secs_left
    movw $KERNEL_LOAD_SEG, k_seg

lk_chunk_loop:
    movw k_secs_left, %ax
    testw %ax, %ax
    jz lk_done
    cmpw $KERNEL_CHUNK_SECS, %ax
    jbe lk_chunk_ok
    movw $KERNEL_CHUNK_SECS, %ax
lk_chunk_ok:
    movw %ax, k_chunk
    movb $MAX_RETRIES, k_retry

lk_retry_loop:
    /* Build 16-byte DAP at k_dap */
    movb $DAP_SIZE, k_dap
    movb $DAP_RESERVED, k_dap + 1
    movw k_chunk, %ax
    movw %ax, k_dap + 2
    movw $0x0000, k_dap + 4
    movw k_seg, %ax
    movw %ax, k_dap + 6
    movl k_lba, %eax
    movl %eax, k_dap + 8
    movl $0, k_dap + 12

    movb $INT_DISK_READ_EXT, %ah
    movw $k_dap, %si
    movb boot_drive_rm, %dl
    int $INT_DISK
    jnc lk_chunk_done

    decb k_retry
    jz lk_read_err

    /* Reset disk controller before next attempt (AH preserved via push/pop? Wait: AH=0 is reset) */
    movb $INT_DISK_RESET, %ah
    movb boot_drive_rm, %dl
    int $INT_DISK
    jmp lk_retry_loop

lk_chunk_done:
    movzwl k_chunk, %eax
    addl %eax, k_lba
    subw %ax, k_secs_left
    /* Advance segment by k_chunk * (512 / 16) = k_chunk << 5 paragraphs */
    shlw $5, %ax
    addw %ax, k_seg
    jmp lk_chunk_loop

lk_done:
    movw $msg_kernel_loaded, %si
    call rm_puts
    ret

no_int13_ext:
    movw $msg_no_int13_ext, %si
    call rm_puts
    jmp rm_halt_failure

lk_read_err:
    pushw %ax
    movw $msg_kernel_err, %si
    call rm_puts
    popw %ax
    movb %ah, %al
    call rm_put_hex8
    movw $msg_crlf, %si
    call rm_puts
    jmp rm_halt_failure
#endif /* !TEST_STOP_AFTER_PM */

/* ============================================================
 * 32-BIT PROTECTED MODE ENTRY
 * ============================================================ */
.code32
pm_entry:
    /* 7. Reload all data/stack segments with KERNEL_DS (0x10), ESP=0x90000 */
    movw $KERNEL_DS, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $PM_STACK_TOP, %esp
    cld

    /* 8a. Write "Protected mode OK" to VGA text buffer (0xB8000, attr 0x0F) */
    movl $msg_pm_vga, %esi
    movl $VGA_TEXT_ADDR, %edi
    movb $VGA_ATTR_WHITE, %ah
vga_loop:
    lodsb
    testb %al, %al
    jz vga_done
    stosw
    jmp vga_loop
vga_done:

    /* 8b. Print "Protected mode OK\r\n" + CR0 + CS proofs to COM1 */
    movl $msg_pm_ok, %esi
    call pm_puts

    movl $msg_cr0_prefix, %esi
    call pm_puts
    movl %cr0, %eax
    call pm_put_hex32
    movl $msg_crlf_pm, %esi
    call pm_puts

    movl $msg_cs_prefix, %esi
    call pm_puts
    xorl %eax, %eax
    movw %cs, %ax
    call pm_put_hex16
    movl $msg_crlf_pm, %esi
    call pm_puts

#ifdef TEST_STOP_AFTER_PM
    /* Exp04a regression stop point: halt (or exit 33 in TEST_BUILD) */
#ifdef TEST_BUILD
    movw $DEBUG_EXIT_PORT, %dx
    movb $DEBUG_EXIT_SUCCESS, %al
    outb %al, %dx
#endif
pm_halt_loop:
    cli
    hlt
    jmp pm_halt_loop
#else
    /* Exp04b: copy kernel from bounce buffer 0x10000 to 0x100000 and jump */
    movl $msg_jumping_kernel, %esi
    call pm_puts

#if defined(TEST_BUILD) && defined(TEST_POISON_RAM)
    /* Fill 0x100000..0x200000 (1 MiB = 0x40000 dwords) with 0xAA */
    movl $KERNEL_PHYS, %edi
    movl $0xAAAAAAAA, %eax
    movl $0x40000, %ecx
    cld
    rep stosl
#endif

    /* Copy KERNEL_SECTORS * 512 bytes (128 dwords/sector) to KERNEL_PHYS */
    movl $KERNEL_LOAD_BUF, %esi
    movl $KERNEL_PHYS, %edi
    movl $(KERNEL_SECTORS * 128), %ecx
    cld
    rep movsl

    /* Set up kernel entry protocol: EBX = 0x500, EAX = BOOTINFO_MAGIC */
    movl $BOOTINFO_ADDR, %ebx
#if defined(TEST_BUILD) && defined(TEST_BAD_BOOT_MAGIC)
    movl $0xDEADBEEF, %eax
#else
    movl $BOOTINFO_MAGIC, %eax
#endif
    movl $KERNEL_PHYS, %ecx
    jmp *%ecx
#endif /* TEST_STOP_AFTER_PM */

/* ============================================================
 * PM_PUTC: Write AL to COM1 in 32-bit mode (polling LSR 0x3FD bit 5)
 * Register contract:
 *   Input:  AL = byte to transmit
 *   Output: none
 *   Clobbers: none (saves/restores EAX, ECX, EDX)
 * ============================================================ */
pm_putc:
    pushl %eax
    pushl %ecx
    pushl %edx

    pushl %eax
    movl $COM1_TIMEOUT, %ecx
    movw $COM1_LSR, %dx
pm_putc_wait:
    inb %dx, %al
    testb $COM1_LSR_THRE, %al
    jnz pm_putc_ready
    loop pm_putc_wait
pm_putc_ready:
    popl %eax
    movw $COM1_PORT, %dx
    outb %al, %dx

    popl %edx
    popl %ecx
    popl %eax
    ret

/* ============================================================
 * PM_PUTS: Print null-terminated string at ESI to COM1
 * Register contract:
 *   Input:  ESI = pointer to null-terminated string
 *   Output: none
 *   Clobbers: none (saves/restores EAX, ESI)
 * ============================================================ */
pm_puts:
    pushl %eax
    pushl %esi
pm_puts_loop:
    lodsb
    testb %al, %al
    jz pm_puts_done
    call pm_putc
    jmp pm_puts_loop
pm_puts_done:
    popl %esi
    popl %eax
    ret

/* ============================================================
 * PM_PUT_HEX32: Print EAX as 8 uppercase hex digits to COM1
 * Register contract:
 *   Input:  EAX = 32-bit value
 *   Output: none
 *   Clobbers: none (saves/restores EAX, EBX, ECX)
 * ============================================================ */
pm_put_hex32:
    pushl %eax
    pushl %ebx
    pushl %ecx
    movl %eax, %ebx
    movl $8, %ecx
pm_hex32_loop:
    roll $4, %ebx
    movl %ebx, %eax
    andb $0x0F, %al
    call pm_put_nibble
    loop pm_hex32_loop
    popl %ecx
    popl %ebx
    popl %eax
    ret

/* ============================================================
 * PM_PUT_HEX16: Print AX as 4 uppercase hex digits to COM1
 * Register contract:
 *   Input:  AX = 16-bit value
 *   Output: none
 *   Clobbers: none (saves/restores EAX, EBX, ECX)
 * ============================================================ */
pm_put_hex16:
    pushl %eax
    pushl %ebx
    pushl %ecx
    movw %ax, %bx
    movl $4, %ecx
pm_hex16_loop:
    rolw $4, %bx
    movw %bx, %ax
    andb $0x0F, %al
    call pm_put_nibble
    loop pm_hex16_loop
    popl %ecx
    popl %ebx
    popl %eax
    ret

/* ============================================================
 * PM_PUT_NIBBLE: Print low 4 bits of AL as hex char to COM1
 * Register contract:
 *   Input:  AL = nibble (0..15)
 *   Output: none
 *   Clobbers: AL
 * ============================================================ */
pm_put_nibble:
    cmpb $10, %al
    jl pm_put_digit
    addb $('A' - 10), %al
    jmp pm_putc
pm_put_digit:
    addb $'0', %al
    jmp pm_putc

/* ============================================================
 * GDT & DESCRIPTOR
 * ============================================================ */
.align 8
gdt_start:
    /* Entry 0 (0x00): Null descriptor */
    .quad 0x0000000000000000

    /* Entry 1 (0x08): 32-bit Flat Code Segment
     * Base=0, Limit=0xFFFFF (4 GiB), G=1, D/B=1, L=0, AVL=0, P=1, DPL=0, S=1, Type=0xA */
    .word 0xFFFF                /* Limit[15:0] */
    .word 0x0000                /* Base[15:0] */
    .byte 0x00                  /* Base[23:16] */
    .byte 0x9A                  /* Access: P=1 DPL=0 S=1 Type=1010 (exec/read) */
    .byte 0xCF                  /* Flags+Limit[19:16]: G=1 D/B=1 L=0 AVL=0 Limit=0xF */
    .byte 0x00                  /* Base[31:24] */

    /* Entry 2 (0x10): 32-bit Flat Data Segment
     * Base=0, Limit=0xFFFFF (4 GiB), G=1, D/B=1, L=0, AVL=0, P=1, DPL=0, S=1, Type=0x2 */
    .word 0xFFFF                /* Limit[15:0] */
    .word 0x0000                /* Base[15:0] */
    .byte 0x00                  /* Base[23:16] */
    .byte 0x92                  /* Access: P=1 DPL=0 S=1 Type=0010 (read/write) */
    .byte 0xCF                  /* Flags+Limit[19:16]: G=1 D/B=1 L=0 AVL=0 Limit=0xF */
    .byte 0x00                  /* Base[31:24] */
gdt_end:

gdt_desc:
    .word gdt_end - gdt_start - 1  /* 16-bit limit (23 = 0x0017) */
    .long gdt_start                /* 32-bit linear base address */

/* ============================================================
 * DATA & STRINGS
 * ============================================================ */
boot_drive_rm: .byte 0

msg_stage2_banner: .asciz "Stage 2 (16-bit)\r\n"
msg_boot_drv:      .asciz "Boot drv: 0x"
msg_crlf:          .asciz "\r\n"
msg_e820_ok:       .asciz "E820 ok\r\n"
msg_e820_fail:     .asciz "E820 failed\r\n"
msg_a20_on:        .asciz "A20 on\r\n"
msg_a20_enabled:   .asciz "A20 enabled\r\n"
msg_a20_fail:      .asciz "A20 failed\r\n"
msg_entering_pm:   .asciz "Entering protected mode\r\n"

msg_pm_vga:        .asciz "Protected mode OK"
msg_pm_ok:         .asciz "Protected mode OK\r\n"
msg_cr0_prefix:    .asciz "CR0=0x"
msg_cs_prefix:     .asciz "CS=0x"
msg_crlf_pm:       .asciz "\r\n"

#ifndef TEST_STOP_AFTER_PM
k_lba:             .long 0
k_secs_left:       .word 0
k_seg:             .word 0
k_chunk:           .word 0
k_retry:           .byte 0
.align 2
k_dap:             .zero DAP_SIZE

msg_no_int13_ext:  .asciz "No INT13 ext\r\n"
msg_kernel_err:    .asciz "Kernel read error: 0x"
msg_kernel_loaded: .asciz "Kernel loaded\r\n"
msg_jumping_kernel:.asciz "Jumping to kernel\r\n"
#endif
