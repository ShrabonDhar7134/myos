/*
 * MyOS User-Mode Linker Script (Flat Segment-Relative Binary)
 *
 * Linked at offset 0x1000 (USER_CODE_OFFSET) within the 1 MiB user segment
 * (base = USER_BASE = 0x00400000, per ADR-013). Offset 0..0xFFF is left
 * unused as a NULL-guard region.
 */

ENTRY(_start)

SECTIONS
{
    . = 0x00001000;
    __user_start = .;

    .text : {
        *(.text.entry)
        *(.text .text.*)
    }

    .rodata ALIGN(4096) : {
        *(.rodata .rodata.*)
    }

    .data ALIGN(4096) : {
        *(.data .data.*)
    }

    .bss ALIGN(4) : {
        __bss_start = .;
        *(COMMON)
        *(.bss .bss.*)
        __bss_end = .;
    }

    __user_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
