/*
 * MyOS Kernel Linker Script
 * Physical flat link address: 0x00100000 (1 MiB, per ADR-010).
 * Stage 2 copies kernel.bin to 0x100000 and jumps directly to offset 0 (_kentry).
 */

ENTRY(_kentry)

SECTIONS
{
    . = 0x00100000;

    /* Page-aligned .text (4 KiB boundary prepares RX vs RO/RW W^X permissions in Exp 13).
     * .text.boot MUST be first so physical 0x00100000 executes _kentry. */
    .text ALIGN(4096) : {
        kernel_text_start = .;
        *(.text.boot)
        *(.text .text.*)
        kernel_text_end = .;
    }

    /* Page-aligned .rodata so read-only data can be mapped non-executable/read-only in Exp 13. */
    .rodata ALIGN(4096) : {
        kernel_rodata_start = .;
        *(.rodata .rodata.*)
        kernel_rodata_end = .;
    }

    /* Page-aligned .data so writable data sits on separate pages from .rodata/.text. */
    .data ALIGN(4096) : {
        kernel_data_start = .;
        *(.data .data.*)
    }

    /* .bss is not stored in the flat binary; _kentry zeros [__bss_start, __bss_end).
     * 4-byte alignment keeps rep stosl aligned; no 4 KiB pad needed before __bss_start. */
    .bss ALIGN(4) : {
        __bss_start = .;
        *(COMMON)
        *(.bss .bss.*)
        __bss_end = .;
    }

    kernel_end_sym = .;

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
