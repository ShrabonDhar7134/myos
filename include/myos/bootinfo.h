/*
 * MyOS Shared Boot Info Structure
 * Populated by Stage 2 (real mode, boot/stage2.S) at physical 0x0500.
 * Consumed by the 32-bit kernel in Experiment 4b+.
 *
 * IMPORTANT: Keep all offsets, sizes, and constants in sync with boot/bootinfo.inc.
 *
 * Layout of struct myos_bootinfo (total 1616 bytes at 0x0500..0x0B4F):
 *   Offset  Size  Field            Description
 *   ------  ----  ---------------  -------------------------------------------
 *   0       4     magic            0x4F594D42 ('B','M','Y','O' little-endian)
 *   4       4     boot_drive       BIOS boot drive number from DL (0x00 / 0x80)
 *   8       4     e820_count       Number of valid E820 entries (1..64)
 *   12      4     reserved         Must be 0
 *   16      1536  entries[64]      Array of 64 x 24-byte E820 memory map entries
 *   1552    64    e820_entry_sizes Returned INT 15h E820 ECX size per entry (20..24)
 *
 * Layout of struct myos_e820_entry (24 bytes each):
 *   Offset  Size  Field       Description
 *   ------  ----  ----------  -------------------------------------------
 *   0       8     base        64-bit physical start address
 *   8       8     length      64-bit region length in bytes
 *   16      4     type        1=usable, 2=reserved, 3=ACPI reclaim, 4=NVS, 5=bad
 *   20      4     acpi_ext    ACPI 3.0 extended attributes (bit 0 = ignore-if-0)
 */

#ifndef MYOS_BOOTINFO_H
#define MYOS_BOOTINFO_H

#include <stdint.h>

#define MYOS_BOOTINFO_ADDR     0x0500U
#define MYOS_BOOTINFO_MAGIC    0x4F594D42U  /* 'BMYO' in little-endian memory */
#define MYOS_E820_MAX_ENTRIES  64U
#define MYOS_E820_MIN_SIZE     20U
#define MYOS_E820_MAX_SIZE     24U

#define MYOS_E820_TYPE_USABLE  1U
#define MYOS_E820_TYPE_RESV    2U
#define MYOS_E820_TYPE_ACPI    3U
#define MYOS_E820_TYPE_NVS     4U
#define MYOS_E820_TYPE_BAD     5U

struct __attribute__((packed)) myos_e820_entry {
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t acpi_ext;
};

struct __attribute__((packed)) myos_bootinfo {
    uint32_t magic;
    uint32_t boot_drive;
    uint32_t e820_count;
    uint32_t reserved;
    struct myos_e820_entry entries[MYOS_E820_MAX_ENTRIES];
    uint8_t  e820_entry_sizes[MYOS_E820_MAX_ENTRIES];
};

_Static_assert(sizeof(struct myos_e820_entry) == 24,
               "myos_e820_entry size must stay 24 bytes (sync boot/bootinfo.inc)");
_Static_assert(sizeof(struct myos_bootinfo) == 16 + (64 * 24) + 64,
               "myos_bootinfo size must stay 1616 bytes (sync boot/bootinfo.inc)");

#endif /* MYOS_BOOTINFO_H */
