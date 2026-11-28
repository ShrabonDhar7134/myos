/*
 * MyOS Boot Constants
 * Shared between stage 1 (boot.S) and stage 2 (stage2_stub.S)
 * AT&T syntax (GAS default) per ADR-003
 * Uses #define for C preprocessor compatibility
 */

/* Boot sector magic and layout */
#define BOOT_SECTOR_SIZE 512
#define BOOT_SIGNATURE 0xAA55
#define BOOT_LOAD_SEG 0x0000
#define BOOT_LOAD_OFF 0x7C00

/* Stage 2 */
#define STAGE2_LOAD_SEG 0x0000
#define STAGE2_LOAD_OFF 0x7E00
#define STAGE2_ENTRY_OFF 0x7E02  /* After 2-byte magic */
#define STAGE2_MAGIC 0x594D       /* 'M','Y' little-endian */
#define STAGE2_SECTORS 16        /* 16 * 512 = 8 KiB (0x7E00..0x9DFF) */
#if STAGE2_SECTORS > 17
#error "STAGE2_SECTORS must be <= 17 so CHS floppy read stays within one track"
#endif

/* Kernel disk layout & bounce buffer (Experiment 4b) */
#define KERNEL_LBA         17          /* Starts right after LBA 0 + 16 stage-2 sectors */
#define KERNEL_LOAD_BUF    0x10000     /* Real-mode bounce buffer (64 KiB mark) */
#define KERNEL_LOAD_SEG    0x1000      /* Real-mode segment for 0x10000 */
#define KERNEL_PHYS        0x100000    /* Kernel physical load/link address (1 MiB) */
#define KERNEL_MAX_SECTORS 512         /* 256 KiB max -> buffer 0x10000..0x4FFFF */
#define KERNEL_CHUNK_SECS  64          /* Max 64 sectors (32 KiB) per INT 13h call */

/* BIOS interrupts */
#define INT_VIDEO 0x10
#define INT_DISK 0x13
#define INT_DISK_EXT 0x41
#define INT_DISK_READ_EXT 0x42
#define INT_DISK_RESET 0x00
#define INT_DISK_READ_CHS 0x02

/* Test hook for INT 13h disk services */
#ifdef TEST_FORCE_DISK_ERROR
#define BIOS_INT13 movb $0x20, %ah; stc
#else
#define BIOS_INT13 int $0x13
#endif

/* Video modes */
#define VIDEO_MODE_TEXT 0x03
#define VIDEO_TELETYPE 0x0E
#define VIDEO_CLEAR_SCREEN 0x00

/* Serial port (COM1) */
#define COM1_PORT 0x3F8
#define COM1_LSR 0x3FD
#define COM1_LSR_THRE 0x20  /* Transmitter Holding Register Empty */

/* Disk Address Packet (DAP) for INT 13h AH=0x42 */
#define DAP_SIZE 16
#define DAP_RESERVED 0
#define DAP_COUNT_OFFSET 2
#define DAP_ADDR_OFFSET 4
#define DAP_LBA_OFFSET 8

/* Debug exit port (QEMU isa-debug-exit) - must be defined by Makefile */
#ifndef DEBUG_EXIT_PORT
#error "DEBUG_EXIT_PORT must be defined by the Makefile"
#endif
#define DEBUG_EXIT_SUCCESS 0x10
#define DEBUG_EXIT_FAILURE 0x11

/* Error codes */
#define MAX_RETRIES 3

/* Stack */
#define STACK_TOP 0x7C00
#define PM_STACK_TOP 0x90000

/* Protected mode & GDT selectors */
#define KERNEL_CS 0x08
#define KERNEL_DS 0x10
#define CR0_PE    0x00000001

/* Video buffer (protected mode VGA text) */
#define VGA_TEXT_ADDR 0xB8000
#define VGA_ATTR_WHITE 0x0F

/* A20 & KBC I/O ports */
#define PORT_FAST_A20 0x92
#define PORT_KBC_DATA 0x60
#define PORT_KBC_STAT 0x64
#define PORT_KBC_CMD  0x64
#define KBC_TIMEOUT   65535
#define COM1_TIMEOUT  65535
