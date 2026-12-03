/*
 * MyOS Boot Info Assembly Constants
 *
 * IMPORTANT: Keep in sync with include/myos/bootinfo.h!
 * Every offset and size below must match struct myos_bootinfo and
 * struct myos_e820_entry in include/myos/bootinfo.h.
 */

#ifndef BOOTINFO_INC
#define BOOTINFO_INC

#define BOOTINFO_ADDR            0x0500
#define BOOTINFO_MAGIC           0x4F594D42  /* 'B','M','Y','O' */

#define BOOTINFO_OFF_MAGIC       0
#define BOOTINFO_OFF_BOOT_DRIVE  4
#define BOOTINFO_OFF_E820_COUNT  8
#define BOOTINFO_OFF_RESERVED    12
#define BOOTINFO_OFF_ENTRIES     16

#define E820_MAX_ENTRIES         64
#define E820_ENTRY_SIZE          24
#define E820_MIN_ENTRY_SIZE      20
#define BOOTINFO_OFF_ENTRY_SIZES (BOOTINFO_OFF_ENTRIES + (E820_MAX_ENTRIES * E820_ENTRY_SIZE))

#define E820_OFF_BASE            0
#define E820_OFF_LENGTH          8
#define E820_OFF_TYPE            16
#define E820_OFF_ACPI            20

#define E820_TYPE_USABLE         1
#define E820_SMAP_MAGIC          0x534D4150  /* 'SMAP' */
#define INT_SYSTEM               0x15
#define E820_FUNC                0xE820
#define MIN_HIGH_MEM_ADDR        0x00100000  /* 1 MiB */

/* Kernel entry protocol constants (must match docs/BOOT-PROTOCOL.md) */
#ifndef KERNEL_LBA
#define KERNEL_LBA               17
#endif
#ifndef KERNEL_LOAD_BUF
#define KERNEL_LOAD_BUF          0x10000
#endif
#ifndef KERNEL_PHYS
#define KERNEL_PHYS              0x100000
#endif
#ifndef KERNEL_MAX_SECTORS
#define KERNEL_MAX_SECTORS       512
#endif

#endif /* BOOTINFO_INC */
