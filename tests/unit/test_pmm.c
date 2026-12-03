/*
 * Host unit tests for kernel/mm/pmm.c (PMM dual bitmaps, metadata, role/owner
 * compatibility, E820 normalization, OOM, and invariants) with ASan/UBSan.
 */

#include <assert.h>
#include <myos/bootinfo.h>
#include <myos/errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/pcb.h"
#include "mm/pmm.h"
#include "stubs/kernel_stubs.h"

static void bootinfo_init(struct myos_bootinfo *bi)
{
    memset(bi, 0, sizeof(*bi));
    bi->magic = MYOS_BOOTINFO_MAGIC;
    bi->boot_drive = 0x80U;
}

static void bootinfo_add(struct myos_bootinfo *bi, uint64_t base, uint64_t len,
                         uint32_t type, uint32_t acpi_ext, uint8_t size)
{
    const uint32_t idx = bi->e820_count;
    assert(idx < MYOS_E820_MAX_ENTRIES);
    bi->entries[idx].base = base;
    bi->entries[idx].length = len;
    bi->entries[idx].type = type;
    bi->entries[idx].acpi_ext = acpi_ext;
    bi->e820_entry_sizes[idx] = size;
    bi->e820_count = idx + 1U;
}

static void check_conservation(const struct pmm_stats *st)
{
    assert((st->free_frames + st->allocated_frames + st->reserved_frames) == st->total_frames);
    pmm_check_invariants();
}

static void test_bootinfo_layout_and_basic_e820(void)
{
    assert(sizeof(struct myos_e820_entry) == 24U);
    assert(sizeof(struct myos_bootinfo) == 1616U);

    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);

    /* Standard QEMU-like E820 map: 4 MiB total, kernel ends at 0x00120400 */
    bootinfo_add(&bi, 0x00000000ULL, 0x0009FC00ULL, MYOS_E820_TYPE_USABLE, 1U, 20U);
    bootinfo_add(&bi, 0x0009FC00ULL, 0x00000400ULL, MYOS_E820_TYPE_RESV, 1U, 20U);
    bootinfo_add(&bi, 0x000F0000ULL, 0x00010000ULL, MYOS_E820_TYPE_RESV, 1U, 20U);
    bootinfo_add(&bi, 0x00100000ULL, 0x00300000ULL, MYOS_E820_TYPE_USABLE, 0U, 20U);
    bootinfo_add(&bi, 0xFFFC0000ULL, 0x00040000ULL, MYOS_E820_TYPE_RESV, 1U, 20U);

    pmm_init(&bi, 0x00120400U);

    struct pmm_stats st;
    pmm_get_stats(&st);
    assert(st.total_frames == 1024U);       /* 4 MiB */
    assert(st.allocated_frames == 0U);
    /* Low mem [0..1 MiB) = 256 frames + kernel [0x100000..0x121000) = 33 frames => 289 */
    assert(st.reserved_frames == 289U);
    assert(st.free_frames == (1024U - 289U));
    assert(pmm_free_frames() == st.free_frames);
    check_conservation(&st);

    /* Low memory and rounded-up kernel frames are reserved; next frame is free */
    assert(pmm_is_frame_reserved(0x00000000U));
    assert(pmm_is_frame_reserved(0x000FF000U));
    assert(pmm_is_frame_reserved(0x00100000U));
    assert(pmm_is_frame_reserved(0x00120000U));
    assert(!pmm_is_frame_reserved(0x00121000U));
    assert(pmm_frame_state(0x00120000U) == PMM_STATE_RESERVED);
    assert(pmm_frame_state(0x00121000U) == PMM_STATE_FREE);
    assert(pmm_is_frame_reserved(0x00400000U)); /* Outside managed total_frames */
}

static void test_e820_sizes_acpi_overflow_alignment_overlap(void)
{
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);

    /* 1. Invalid entry sizes (<20 and >24) must be ignored */
    bootinfo_add(&bi, 0x00100000ULL, 0x00100000ULL, MYOS_E820_TYPE_USABLE, 1U, 19U);
    bootinfo_add(&bi, 0x00100000ULL, 0x00100000ULL, MYOS_E820_TYPE_USABLE, 1U, 25U);
    bootinfo_add(&bi, 0x00100000ULL, 0x00100000ULL, MYOS_E820_TYPE_USABLE, 1U, 0U);

    /* 2. Overflowing base + length must be ignored */
    bootinfo_add(&bi, 0xFFFFFFFFFFFFF000ULL, 0x00002000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    bootinfo_add(&bi, 0x00100000ULL, UINT64_MAX, MYOS_E820_TYPE_USABLE, 1U, 24U);

    /* 3. Zero-length entry ignored */
    bootinfo_add(&bi, 0x00100000ULL, 0ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);

    /* 4. size == 20 usable with acpi_ext == 0 MUST still be usable (never read acpi_ext!) */
    bootinfo_add(&bi, 0x00100000ULL, 0x00010000ULL, MYOS_E820_TYPE_USABLE, 0U, 20U);

    /* 5. size == 24 usable with acpi_ext bit 0 == 0 MUST be disabled (reserved outward) */
    bootinfo_add(&bi, 0x00102800ULL, 0x00001000ULL, MYOS_E820_TYPE_USABLE, 0U, 24U);

    /* 6. Unaligned usable range [0x00120800, 0x00123800) -> inward [0x00121000, 0x00123000) */
    bootinfo_add(&bi, 0x00120800ULL, 0x00003000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);

    /* 7. Sub-page usable range [0x00124100, 0x00124900) -> 0 free frames */
    bootinfo_add(&bi, 0x00124100ULL, 0x00000800ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);

    /* 8. Overlap: usable [0x00130000, 0x00134000), unknown/non-usable [0x00131800, 0x00132200)
     *    Outward-aligned reserved covers [0x00131000, 0x00133000) regardless of order. */
    bootinfo_add(&bi, 0x00131800ULL, 0x00000A00ULL, 99U, 1U, 24U);
    bootinfo_add(&bi, 0x00130000ULL, 0x00004000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);

    /* 9. Invalid size (>24) on a reserved entry must also be ignored */
    bootinfo_add(&bi, 0x00130000ULL, 0x00001000ULL, MYOS_E820_TYPE_RESV, 1U, 28U);

    pmm_init(&bi, 0x00101000U);

    struct pmm_stats st;
    pmm_get_stats(&st);
    check_conservation(&st);

    /* Entry 4: [0x100000, 0x110000) = 16 frames, minus kernel [0x100000, 0x101000) (1)
     * and entry 5 disabled outward [0x102000, 0x104000) (2) => 13 free in 0x100..0x110 */
    assert(pmm_frame_state(0x00100000U) == PMM_STATE_RESERVED);
    assert(pmm_frame_state(0x00101000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00102000U) == PMM_STATE_RESERVED);
    assert(pmm_frame_state(0x00103000U) == PMM_STATE_RESERVED);
    assert(pmm_frame_state(0x00104000U) == PMM_STATE_FREE);

    /* Entry 6: inward alignment */
    assert(pmm_frame_state(0x00120000U) == PMM_STATE_RESERVED);
    assert(pmm_frame_state(0x00121000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00122000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00123000U) == PMM_STATE_RESERVED);

    /* Entry 7: sub-page usable -> reserved */
    assert(pmm_frame_state(0x00124000U) == PMM_STATE_RESERVED);

    /* Entry 8 & 9: reserved precedence & outward alignment */
    assert(pmm_frame_state(0x00130000U) == PMM_STATE_FREE);
    assert(pmm_frame_state(0x00131000U) == PMM_STATE_RESERVED);
    assert(pmm_frame_state(0x00132000U) == PMM_STATE_RESERVED);
    assert(pmm_frame_state(0x00133000U) == PMM_STATE_FREE);

    /* Expected free count: 13 + 2 + 2 = 17 */
    assert(st.free_frames == 17U);
}

static void test_e820_clamping_to_896mib(void)
{
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);

    /* 2 GiB usable starting at 1 MiB -> must clamp to 896 MiB (0x38000000) */
    bootinfo_add(&bi, 0x00100000ULL, 0x80000000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00110000U);

    struct pmm_stats st;
    pmm_get_stats(&st);
    assert(st.total_frames == PMM_MAX_FRAMES);
    assert(st.reserved_frames == 272U); /* [0..0x110000) */
    assert(st.free_frames == (PMM_MAX_FRAMES - 272U));
    check_conservation(&st);

    /* Last managed frame (896 MiB - 4 KiB) is free; at 896 MiB is outside/reserved */
    assert(pmm_frame_state(PMM_MAX_PHYS_MEM - PAGE_SIZE) == PMM_STATE_FREE);
    assert(pmm_is_frame_reserved(PMM_MAX_PHYS_MEM));
}

static void test_role_owner_compatibility_and_queries(void)
{
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00020000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00101000U);

    paddr_t pa = 0U;

    /* Invalid pa_out or roles */
    assert(pmm_alloc_frame(FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL, NULL) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_NONE, PMM_OWNER_KERNEL, &pa) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_RESERVED, PMM_OWNER_KERNEL, &pa) == -EINVAL);
    assert(pmm_alloc_frame(9U, PMM_OWNER_KERNEL, &pa) == -EINVAL);

    /* Kernel roles MUST reject nonzero owners */
    assert(pmm_alloc_frame(FRAME_ROLE_KERNEL_PT, 1U, &pa) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_KERNEL_STACK, 1U, &pa) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_PMM_META, MAX_PROCS - 1U, &pa) == -EINVAL);

    /* User roles MUST reject owner 0 and owner >= MAX_PROCS */
    assert(pmm_alloc_frame(FRAME_ROLE_USER_DATA, PMM_OWNER_KERNEL, &pa) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_PT, PMM_OWNER_KERNEL, &pa) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_PD, PMM_OWNER_KERNEL, &pa) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_DATA, MAX_PROCS, &pa) == -EINVAL);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_PT, 255U, &pa) == -EINVAL);

    /* Valid kernel allocations */
    paddr_t kpt = 0U;
    paddr_t kstk = 0U;
    paddr_t pmeta = 0U;
    assert(pmm_alloc_frame(FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL, &kpt) == 0);
    assert(pmm_alloc_frame(FRAME_ROLE_KERNEL_STACK, PMM_OWNER_KERNEL, &kstk) == 0);
    assert(pmm_alloc_frame(FRAME_ROLE_PMM_META, PMM_OWNER_KERNEL, &pmeta) == 0);
    assert(pmm_frame_has_role(kpt, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL));
    assert(pmm_frame_has_role(kstk, FRAME_ROLE_KERNEL_STACK, PMM_OWNER_KERNEL));
    assert(pmm_frame_has_role(pmeta, FRAME_ROLE_PMM_META, PMM_OWNER_KERNEL));
    assert(!pmm_frame_can_map_user(kpt, 1U));
    assert(!pmm_frame_can_map_user(kpt, 0U));

    /* Valid user allocations for slots 1 and 15 */
    paddr_t udata = 0U;
    paddr_t upt = 0U;
    paddr_t upd = 0U;
    assert(pmm_alloc_frame(FRAME_ROLE_USER_DATA, 1U, &udata) == 0);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_PT, 1U, &upt) == 0);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_PD, MAX_PROCS - 1U, &upd) == 0);

    assert(pmm_test_read_meta(udata) == ((FRAME_ROLE_USER_DATA << FRAME_META_ROLE_SHIFT) | 1U));
    assert(pmm_frame_has_role(udata, FRAME_ROLE_USER_DATA, 1U));
    assert(!pmm_frame_has_role(udata, FRAME_ROLE_USER_DATA, 2U));
    assert(!pmm_frame_has_role(udata, FRAME_ROLE_USER_DATA, 0U));
    assert(!pmm_frame_has_role(udata, FRAME_ROLE_KERNEL_PT, 1U));

    /* User mapping checks: ONLY USER_DATA with matching slot 1..15 */
    assert(pmm_frame_can_map_user(udata, 1U));
    assert(!pmm_frame_can_map_user(udata, 2U));
    assert(!pmm_frame_can_map_user(udata, 0U));
    assert(!pmm_frame_can_map_user(upt, 1U));
    assert(!pmm_frame_can_map_user(upd, MAX_PROCS - 1U));
    assert(!pmm_frame_is_user_mapped(udata, 1U));

    pmm_frame_mark_user_mapped(udata, 1U);
    assert(!pmm_frame_can_map_user(udata, 1U));
    assert(pmm_frame_is_user_mapped(udata, 1U));
    assert(!pmm_frame_is_user_mapped(udata, 2U));
    assert((pmm_test_read_meta(udata) & FRAME_META_USER_MAPPED) != 0U);

    /* Double-mark and wrong-owner mark/clear must PANIC */
    EXPECT_PANIC(pmm_frame_mark_user_mapped(udata, 1U));
    EXPECT_PANIC(pmm_frame_mark_user_mapped(upt, 1U));
    EXPECT_PANIC(pmm_frame_mark_user_mapped(udata, 0U));
    EXPECT_PANIC(pmm_frame_clear_user_mapped(udata, 2U));

    /* Freeing still-mapped frame must PANIC */
    EXPECT_PANIC(pmm_free_frame(udata, FRAME_ROLE_USER_DATA, 1U));

    pmm_frame_clear_user_mapped(udata, 1U);
    assert(pmm_frame_can_map_user(udata, 1U));
    EXPECT_PANIC(pmm_frame_clear_user_mapped(udata, 1U));

    /* Free invalid args return -EINVAL */
    assert(pmm_free_frame(udata + 1U, FRAME_ROLE_USER_DATA, 1U) == -EINVAL);
    assert(pmm_free_frame(udata, FRAME_ROLE_USER_DATA, 0U) == -EINVAL);
    assert(pmm_free_frame(udata, FRAME_ROLE_KERNEL_PT, 1U) == -EINVAL);
    assert(pmm_free_frame(udata, FRAME_ROLE_NONE, 0U) == -EINVAL);
    assert(pmm_free_frame(0x10000000U, FRAME_ROLE_USER_DATA, 1U) == -EINVAL);

    /* Ownership/role mismatch on free must PANIC */
    EXPECT_PANIC(pmm_free_frame(udata, FRAME_ROLE_USER_DATA, 2U));
    EXPECT_PANIC(pmm_free_frame(udata, FRAME_ROLE_USER_PT, 1U));

    /* Clean frees restore exact zero metadata and FREE state */
    assert(pmm_free_frame(udata, FRAME_ROLE_USER_DATA, 1U) == 0);
    assert(pmm_frame_state(udata) == PMM_STATE_FREE);
    assert(pmm_test_read_meta(udata) == 0x00U);

    /* Double-free and reserved-frame free must PANIC */
    EXPECT_PANIC(pmm_free_frame(udata, FRAME_ROLE_USER_DATA, 1U));
    EXPECT_PANIC(pmm_free_frame(0x00100000U, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL));
    EXPECT_PANIC(pmm_free_frame(0x00000000U, FRAME_ROLE_USER_DATA, 1U));

    assert(pmm_free_frame(upt, FRAME_ROLE_USER_PT, 1U) == 0);
    assert(pmm_free_frame(upd, FRAME_ROLE_USER_PD, MAX_PROCS - 1U) == 0);
    assert(pmm_free_frame(kpt, FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL) == 0);
    assert(pmm_free_frame(kstk, FRAME_ROLE_KERNEL_STACK, PMM_OWNER_KERNEL) == 0);
    assert(pmm_free_frame(pmeta, FRAME_ROLE_PMM_META, PMM_OWNER_KERNEL) == 0);
    pmm_check_invariants();
}

static void test_oom_reserve_idempotence_and_conservation(void)
{
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00010000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00102000U); /* 16 frames total above 1M, 2 kernel -> 14 free */

    struct pmm_stats st;
    pmm_get_stats(&st);
    assert(st.total_frames == 272U);
    assert(st.reserved_frames == 258U);
    assert(st.free_frames == 14U);

    /* Idempotent reservation of already-reserved low/kernel range and unaligned range */
    pmm_reserve_range(0x00000000U, 0x00102000U);
    pmm_reserve_range(0x00101800U, 0x00102800U); /* Reserves 0x102000 (1 frame) + idempotent 0x101000 */
    pmm_get_stats(&st);
    assert(st.reserved_frames == 259U);
    assert(st.free_frames == 13U);
    check_conservation(&st);

    /* Empty / reversed / out-of-range reserve calls are no-ops */
    pmm_reserve_range(0x00105000U, 0x00105000U);
    pmm_reserve_range(0x00106000U, 0x00105000U);
    pmm_reserve_range(0x20000000U, 0x30000000U);
    pmm_get_stats(&st);
    assert(st.free_frames == 13U);

    /* Exhaust all 13 free frames */
    paddr_t frames[13];
    for (size_t i = 0U; i < 13U; i++) {
        assert(pmm_alloc_frame(FRAME_ROLE_USER_DATA, 3U, &frames[i]) == 0);
    }
    pmm_get_stats(&st);
    assert(st.free_frames == 0U);
    assert(st.allocated_frames == 13U);
    check_conservation(&st);

    /* OOM returns -ENOMEM and leaves counters intact */
    paddr_t oom_pa = 0xDEADBEEFU;
    assert(pmm_alloc_frame(FRAME_ROLE_KERNEL_PT, PMM_OWNER_KERNEL, &oom_pa) == -ENOMEM);
    assert(oom_pa == 0U);
    pmm_get_stats(&st);
    assert(st.free_frames == 0U);
    assert(st.allocated_frames == 13U);
    check_conservation(&st);

    /* Attempting to reserve an active ALLOCATED frame must PANIC */
    EXPECT_PANIC(pmm_reserve_range(frames[0], frames[0] + PAGE_SIZE));

    /* Free a subset, reserve half, allocate remaining */
    assert(pmm_free_frame(frames[0], FRAME_ROLE_USER_DATA, 3U) == 0);
    assert(pmm_free_frame(frames[1], FRAME_ROLE_USER_DATA, 3U) == 0);
    pmm_reserve_range(frames[0], frames[0] + PAGE_SIZE);
    paddr_t realloc_pa = 0U;
    assert(pmm_alloc_frame(FRAME_ROLE_USER_PT, 4U, &realloc_pa) == 0);
    assert(realloc_pa == frames[1]);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_PT, 4U, &oom_pa) == -ENOMEM);

    /* Free all remaining allocated frames */
    assert(pmm_free_frame(realloc_pa, FRAME_ROLE_USER_PT, 4U) == 0);
    for (size_t i = 2U; i < 13U; i++) {
        assert(pmm_free_frame(frames[i], FRAME_ROLE_USER_DATA, 3U) == 0);
    }
    pmm_get_stats(&st);
    assert(st.allocated_frames == 0U);
    assert(st.free_frames == 12U);
    assert(st.reserved_frames == 260U);
    check_conservation(&st);
}

static void init_small_pmm_for_corruption(paddr_t *free_pa_out, paddr_t *alloc_pa_out)
{
    test_stubs_reset();
    struct myos_bootinfo bi;
    bootinfo_init(&bi);
    bootinfo_add(&bi, 0x00100000ULL, 0x00010000ULL, MYOS_E820_TYPE_USABLE, 1U, 24U);
    pmm_init(&bi, 0x00101000U);

    assert(pmm_alloc_frame(FRAME_ROLE_USER_DATA, 2U, alloc_pa_out) == 0);
    assert(pmm_alloc_frame(FRAME_ROLE_USER_DATA, 2U, free_pa_out) == 0);
    assert(pmm_free_frame(*free_pa_out, FRAME_ROLE_USER_DATA, 2U) == 0);
}

static void test_corruption_and_invalid_metadata(void)
{
    paddr_t free_pa = 0U;
    paddr_t alloc_pa = 0U;

    /* 1. Invalid bitmap state: resv=1, alloc=1 -> PANIC */
    init_small_pmm_for_corruption(&free_pa, &alloc_pa);
    pmm_test_corrupt_frame(free_pa, true, true, 0x00U);
    EXPECT_PANIC(pmm_check_invariants());
    EXPECT_PANIC((void)pmm_frame_state(free_pa));
    EXPECT_PANIC((void)pmm_is_frame_reserved(free_pa));
    EXPECT_PANIC((void)pmm_free_frame(free_pa, FRAME_ROLE_USER_DATA, 2U));

    /* 2. FREE frame with nonzero metadata -> PANIC */
    init_small_pmm_for_corruption(&free_pa, &alloc_pa);
    pmm_test_corrupt_frame(free_pa, false, false, 0x01U);
    EXPECT_PANIC(pmm_check_invariants());
    pmm_test_corrupt_frame(free_pa, false, false, FRAME_META_USER_MAPPED);
    EXPECT_PANIC(pmm_check_invariants());
    pmm_test_corrupt_frame(free_pa, false, false, (uint8_t)(FRAME_ROLE_KERNEL_PT << FRAME_META_ROLE_SHIFT));
    EXPECT_PANIC(pmm_check_invariants());

    /* 3. RESERVED frame with nonzero owner, wrong role, or USER_MAPPED -> PANIC */
    init_small_pmm_for_corruption(&free_pa, &alloc_pa);
    pmm_test_corrupt_frame(0x00100000U, true, false,
                           (uint8_t)((FRAME_ROLE_RESERVED << FRAME_META_ROLE_SHIFT) | 1U));
    EXPECT_PANIC(pmm_check_invariants());
    pmm_test_corrupt_frame(0x00100000U, true, false,
                           (uint8_t)(FRAME_ROLE_KERNEL_PT << FRAME_META_ROLE_SHIFT));
    EXPECT_PANIC(pmm_check_invariants());
    pmm_test_corrupt_frame(0x00100000U, true, false,
                           (uint8_t)((FRAME_ROLE_RESERVED << FRAME_META_ROLE_SHIFT) | FRAME_META_USER_MAPPED));
    EXPECT_PANIC(pmm_check_invariants());

    /* 4. ALLOCATED frame with invalid (role, owner) or USER_MAPPED on non-USER_DATA -> PANIC */
    init_small_pmm_for_corruption(&free_pa, &alloc_pa);
    /* USER_DATA owned by kernel (0) */
    pmm_test_corrupt_frame(alloc_pa, false, true,
                           (uint8_t)(FRAME_ROLE_USER_DATA << FRAME_META_ROLE_SHIFT));
    EXPECT_PANIC(pmm_check_invariants());
    /* KERNEL_PT owned by user slot 1 */
    pmm_test_corrupt_frame(alloc_pa, false, true,
                           (uint8_t)((FRAME_ROLE_KERNEL_PT << FRAME_META_ROLE_SHIFT) | 1U));
    EXPECT_PANIC(pmm_check_invariants());
    /* USER_PT with USER_MAPPED bit set */
    pmm_test_corrupt_frame(alloc_pa, false, true,
                           (uint8_t)((FRAME_ROLE_USER_PT << FRAME_META_ROLE_SHIFT) | 1U | FRAME_META_USER_MAPPED));
    EXPECT_PANIC(pmm_check_invariants());
    /* ALLOCATED with ROLE_NONE or ROLE_RESERVED */
    pmm_test_corrupt_frame(alloc_pa, false, true, 0x00U);
    EXPECT_PANIC(pmm_check_invariants());
    pmm_test_corrupt_frame(alloc_pa, false, true,
                           (uint8_t)(FRAME_ROLE_RESERVED << FRAME_META_ROLE_SHIFT));
    EXPECT_PANIC(pmm_check_invariants());

    /* 5. Counter conservation corruption -> PANIC */
    init_small_pmm_for_corruption(&free_pa, &alloc_pa);
    struct pmm_stats st;
    pmm_get_stats(&st);
    pmm_test_force_counts(st.free_frames + 1U, st.allocated_frames, st.reserved_frames);
    EXPECT_PANIC(pmm_check_invariants());
}

int main(void)
{
    test_bootinfo_layout_and_basic_e820();
    test_e820_sizes_acpi_overflow_alignment_overlap();
    test_e820_clamping_to_896mib();
    test_role_owner_compatibility_and_queries();
    test_oom_reserve_idempotence_and_conservation();
    test_corruption_and_invalid_metadata();

    printf("test_pmm: ALL PASS\n");
    return 0;
}

