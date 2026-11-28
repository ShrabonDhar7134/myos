/*
 * MyOS Kernel Entry C Setup & Self-Tests (Experiment 4b)
 */

#include <myos/bootinfo.h>
#include <stdint.h>
#include <stddef.h>
#include "arch/hal.h"
#include "arch/x86/gdt.h"
#include "kprintf.h"
#include "ksafe.h"
#include "kstring.h"
#include "panic.h"

#define KIB_SHIFT 10U
#define HIGH_MEM_BASE 0x00100000ULL
#define TEST_BSS_BYTES 65536U
#define TEST_DATA_MAGIC 0xCAFEBABEU

static struct myos_bootinfo k_bootinfo;

/* Probes used to prove .bss zeroing (with TEST_POISON_RAM) and .data preservation.
 * Marked volatile so GCC -O2 cannot constant-fold or elide the arrays/checks. */
static volatile uint8_t s_bss_probe[TEST_BSS_BYTES];
static volatile uint32_t s_data_probe = TEST_DATA_MAGIC;

_Static_assert(sizeof(struct myos_bootinfo) == 1552,
               "myos_bootinfo size mismatch");

static const char *e820_type_name(uint32_t type)
{
    switch (type) {
    case MYOS_E820_TYPE_USABLE:
        return "usable";
    case MYOS_E820_TYPE_RESV:
        return "reserved";
    case MYOS_E820_TYPE_ACPI:
        return "ACPI reclaim";
    case MYOS_E820_TYPE_NVS:
        return "ACPI NVS";
    case MYOS_E820_TYPE_BAD:
        return "bad memory";
    default:
        return "unknown";
    }
}

static uint64_t compute_usable_ram_above_1m_kib(const struct myos_bootinfo *bi)
{
    uint64_t total_bytes = 0ULL;

    for (uint32_t i = 0U; (i < bi->e820_count) && (i < MYOS_E820_MAX_ENTRIES); i++) {
        const struct myos_e820_entry *e = &bi->entries[i];
        uint64_t end = 0ULL;
        uint64_t contrib = 0ULL;

        if (e->type != MYOS_E820_TYPE_USABLE) {
            continue;
        }
        if (ksafe_add_u64(e->base, e->length, &end)) {
            continue;
        }
        if (end <= HIGH_MEM_BASE) {
            continue;
        }
        if (e->base >= HIGH_MEM_BASE) {
            contrib = e->length;
        } else {
            (void)ksafe_sub_u64(end, HIGH_MEM_BASE, &contrib);
        }
        if (ksafe_add_u64(total_bytes, contrib, &total_bytes)) {
            PANIC("RAM sum overflow");
        }
    }
    return total_bytes >> KIB_SHIFT;
}

static void run_kernel_selftests(void)
{
    uint32_t sum_out = 0U;
    uint8_t buf[8];
    const uint8_t src[4] = {1U, 2U, 3U, 4U};

    for (size_t i = 0U; i < sizeof(s_bss_probe); i++) {
        KASSERT(s_bss_probe[i] == 0U);
    }
    KASSERT(s_data_probe == TEST_DATA_MAGIC);
    kprintf("bss/data OK\n");

    KASSERT(!ksafe_add_u32(10U, 20U, &sum_out));
    KASSERT(sum_out == 30U);
    KASSERT(ksafe_add_u32(0xFFFFFFFFU, 1U, &sum_out));
    KASSERT(kmemcpy_checked(buf, sizeof(buf), src, sizeof(src)) == KSAFE_OK);
    KASSERT(kmemcpy_checked(buf, 2U, src, sizeof(src)) != KSAFE_OK);
    KASSERT(kstrlen("MyOS") == 4U);
    KASSERT(kmemcmp((struct kmem_pair){.a = buf, .b = src, .len = sizeof(src)}) == 0);
}

void kmain(const struct myos_bootinfo *bootinfo);
void kearly_entry(const struct myos_bootinfo *raw_bootinfo);

void kearly_entry(const struct myos_bootinfo *raw_bootinfo)
{
    hal_serial_init();
    hal_vga_init();

    if (raw_bootinfo == NULL) {
        PANIC("NULL bootinfo pointer");
    }
    if (kmemcpy_checked(&k_bootinfo, sizeof(k_bootinfo),
                        raw_bootinfo, sizeof(struct myos_bootinfo)) != KSAFE_OK) {
        PANIC("Failed to copy bootinfo");
    }
    if (k_bootinfo.magic != MYOS_BOOTINFO_MAGIC) {
        PANIC("Invalid bootinfo magic: 0x%08x", k_bootinfo.magic);
    }

    kmain(&k_bootinfo);
}

void kmain(const struct myos_bootinfo *bootinfo)
{
    uint64_t usable_kib = 0ULL;

    KASSERT(bootinfo != NULL);
    KASSERT(bootinfo->magic == MYOS_BOOTINFO_MAGIC);

    kprintf("MyOS kernel v0.1\n");

#if defined(TEST_BUILD) && defined(TEST_PANIC)
    PANIC("test panic %d", 42);
#endif

    kprintf("Boot info OK (drive 0x%02x)\n", (unsigned int)(bootinfo->boot_drive & 0xFFU));

    for (uint32_t i = 0U; (i < bootinfo->e820_count) && (i < MYOS_E820_MAX_ENTRIES); i++) {
        const struct myos_e820_entry *e = &bootinfo->entries[i];
        kprintf("E820[%u]: base=0x%08x%08x len=0x%08x%08x type=%s\n",
                (unsigned int)i,
                (unsigned int)(e->base >> 32U),
                (unsigned int)(e->base & 0xFFFFFFFFU),
                (unsigned int)(e->length >> 32U),
                (unsigned int)(e->length & 0xFFFFFFFFU),
                e820_type_name(e->type));
    }

    usable_kib = compute_usable_ram_above_1m_kib(bootinfo);
    kprintf("Usable RAM above 1 MiB: %u KiB\n", (unsigned int)usable_kib);

    gdt_init();
    kprintf("GDT loaded (CS=0x08 DS=0x10)\n");

    run_kernel_selftests();
    kprintf("Self-tests: PASS\n");
    kprintf("Kernel halted.\n");

#ifdef TEST_BUILD
    ktest_exit(0x10U);
#endif
    hal_halt();
}
