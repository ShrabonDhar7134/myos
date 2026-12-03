/*
 * MyOS Physical Memory Manager (PMM) and E820 Normalization
 * Ref: Intel 64 and IA-32 SDM Vol. 3A Section 4.1 (4 KiB paging frames),
 *      ACPI Specification Section 15 (INT 15h E820h System Address Map).
 */

#include "mm/pmm.h"
#include "arch/hal.h"
#include "core/pcb.h"
#include "ksafe.h"
#include "kstring.h"
#include "panic.h"
#include <myos/errno.h>
#include <stddef.h>

static uint32_t s_resv_bitmap[PMM_BITMAP_WORDS];
static uint32_t s_alloc_bitmap[PMM_BITMAP_WORDS];
static uint8_t  s_frame_meta[PMM_MAX_FRAMES];

_Static_assert(sizeof(s_frame_meta[0]) == 1U, "s_frame_meta entry must be 1 byte");
_Static_assert(PMM_MAX_FRAMES == 229376U, "PMM_MAX_FRAMES must match 896 MiB");
_Static_assert(MAX_PROCS <= 16U, "MAX_PROCS must fit in 4-bit owner_slot");

static uint32_t s_total_frames = 0U;
static uint32_t s_free_frames = 0U;
static uint32_t s_allocated_frames = 0U;
static uint32_t s_reserved_frames = 0U;
static bool     s_pmm_initialized = false;

static inline uint8_t pmm_meta_pack(uint8_t role, uint8_t owner_slot, bool user_mapped)
{
    return (uint8_t)((((uint32_t)role & 0x07U) << FRAME_META_ROLE_SHIFT) |
                     (((uint32_t)owner_slot & 0x0FU) << FRAME_META_OWNER_SHIFT) |
                     (user_mapped ? FRAME_META_USER_MAPPED : 0U));
}

static inline uint8_t pmm_meta_role(uint8_t meta)
{
    return (uint8_t)((meta & FRAME_META_ROLE_MASK) >> FRAME_META_ROLE_SHIFT);
}

static inline uint8_t pmm_meta_owner(uint8_t meta)
{
    return (uint8_t)((meta & FRAME_META_OWNER_MASK) >> FRAME_META_OWNER_SHIFT);
}

static inline bool pmm_meta_is_user_mapped(uint8_t meta)
{
    return (meta & FRAME_META_USER_MAPPED) != 0U;
}

static inline bool pmm_bitmap_test(const uint32_t *bmp, uint32_t pfn)
{
    return (bmp[pfn >> 5U] & (1U << (pfn & 31U))) != 0U;
}

static inline void pmm_bitmap_set(uint32_t *bmp, uint32_t pfn)
{
    bmp[pfn >> 5U] |= (1U << (pfn & 31U));
}

static inline void pmm_bitmap_clear(uint32_t *bmp, uint32_t pfn)
{
    bmp[pfn >> 5U] &= ~(1U << (pfn & 31U));
}

static bool pmm_role_owner_valid(uint8_t role, uint8_t owner_slot)
{
    switch (role) {
    case FRAME_ROLE_NONE:
    case FRAME_ROLE_RESERVED:
    case FRAME_ROLE_KERNEL_PT:
    case FRAME_ROLE_KERNEL_STACK:
    case FRAME_ROLE_PMM_META:
        return owner_slot == PMM_OWNER_KERNEL;

    case FRAME_ROLE_USER_DATA:
    case FRAME_ROLE_USER_PT:
    case FRAME_ROLE_USER_PD:
        return (owner_slot >= 1U) && (owner_slot < MAX_PROCS);

    default:
        return false;
    }
}

static bool pmm_is_allocatable_role(uint8_t role)
{
    return (role >= FRAME_ROLE_USER_DATA) && (role <= FRAME_ROLE_PMM_META);
}

static bool pmm_state_meta_valid(enum pmm_frame_state state, uint8_t meta)
{
    const uint8_t role = pmm_meta_role(meta);
    const uint8_t owner = pmm_meta_owner(meta);
    const bool user_mapped = pmm_meta_is_user_mapped(meta);

    if (!pmm_role_owner_valid(role, owner)) {
        return false;
    }
    switch (state) {
    case PMM_STATE_FREE:
        return meta == 0x00U;
    case PMM_STATE_RESERVED:
        return (role == FRAME_ROLE_RESERVED) &&
               (owner == PMM_OWNER_KERNEL) &&
               !user_mapped;
    case PMM_STATE_ALLOCATED:
        if (!pmm_is_allocatable_role(role)) {
            return false;
        }
        if (user_mapped && (role != FRAME_ROLE_USER_DATA)) {
            return false;
        }
        return true;
    default:
        return false;
    }
}

static enum pmm_frame_state pmm_decode_and_verify(uint32_t pfn)
{
    if (pfn >= s_total_frames) {
        PANIC("pmm: pfn out of range");
    }
    const bool r = pmm_bitmap_test(s_resv_bitmap, pfn);
    const bool a = pmm_bitmap_test(s_alloc_bitmap, pfn);
    const uint8_t m = s_frame_meta[pfn];

    if (r && a) {
        PANIC("pmm: invalid frame state (resv=1, alloc=1)");
    }
    const enum pmm_frame_state state =
        r ? PMM_STATE_RESERVED : (a ? PMM_STATE_ALLOCATED : PMM_STATE_FREE);
    if (!pmm_state_meta_valid(state, m)) {
        PANIC("pmm: frame metadata invariant violation");
    }
    return state;
}

static void pmm_check_counters_locked(void)
{
    uint32_t sum = 0U;
    if (ksafe_add_u32(s_free_frames, s_allocated_frames, &sum) ||
        ksafe_add_u32(sum, s_reserved_frames, &sum) ||
        (sum != s_total_frames)) {
        PANIC("pmm: frame counter conservation violated");
    }
}

static void pmm_check_invariants_locked(void)
{
    KASSERT(s_pmm_initialized);
    KASSERT(s_total_frames <= PMM_MAX_FRAMES);

    uint32_t free_cnt = 0U;
    uint32_t alloc_cnt = 0U;
    uint32_t resv_cnt = 0U;

    for (uint32_t pfn = 0U; pfn < s_total_frames; pfn++) {
        const enum pmm_frame_state st = pmm_decode_and_verify(pfn);
        if (st == PMM_STATE_FREE) {
            free_cnt++;
        } else if (st == PMM_STATE_RESERVED) {
            resv_cnt++;
        } else {
            alloc_cnt++;
        }
    }

    const uint8_t resv_meta = pmm_meta_pack(FRAME_ROLE_RESERVED, PMM_OWNER_KERNEL, false);
    for (uint32_t pfn = s_total_frames; pfn < PMM_MAX_FRAMES; pfn++) {
        if (!pmm_bitmap_test(s_resv_bitmap, pfn) ||
            pmm_bitmap_test(s_alloc_bitmap, pfn) ||
            (s_frame_meta[pfn] != resv_meta)) {
            PANIC("pmm: out-of-bounds tail frame modified");
        }
    }

    if ((free_cnt != s_free_frames) ||
        (alloc_cnt != s_allocated_frames) ||
        (resv_cnt != s_reserved_frames)) {
        PANIC("pmm: bitmap/counter mismatch");
    }
    pmm_check_counters_locked();
}

static void pmm_mark_free_to_reserved(uint32_t pfn)
{
    if (pmm_decode_and_verify(pfn) != PMM_STATE_FREE) {
        PANIC("pmm: expected FREE frame");
    }
    if (s_free_frames == 0U) {
        PANIC("pmm: s_free_frames underflow");
    }
    pmm_bitmap_set(s_resv_bitmap, pfn);
    s_frame_meta[pfn] = pmm_meta_pack(FRAME_ROLE_RESERVED, PMM_OWNER_KERNEL, false);
    s_free_frames--;
    s_reserved_frames++;
}

static void pmm_mark_free_to_allocated(uint32_t pfn, uint8_t role, uint8_t owner_slot)
{
    if (!pmm_is_allocatable_role(role) || !pmm_role_owner_valid(role, owner_slot)) {
        PANIC("pmm: invalid alloc role or owner");
    }
    if (pmm_decode_and_verify(pfn) != PMM_STATE_FREE) {
        PANIC("pmm: expected FREE frame for allocation");
    }
    if (s_free_frames == 0U) {
        PANIC("pmm: s_free_frames underflow on alloc");
    }
    pmm_bitmap_set(s_alloc_bitmap, pfn);
    s_frame_meta[pfn] = pmm_meta_pack(role, owner_slot, false);
    s_free_frames--;
    s_allocated_frames++;
}

static void pmm_mark_allocated_to_free(uint32_t pfn, uint8_t expected_role, uint8_t expected_owner)
{
    if (pmm_decode_and_verify(pfn) != PMM_STATE_ALLOCATED) {
        PANIC("pmm: free of non-ALLOCATED frame");
    }
    const uint8_t m = s_frame_meta[pfn];
    if ((pmm_meta_role(m) != expected_role) || (pmm_meta_owner(m) != expected_owner)) {
        PANIC("pmm: free role/owner mismatch");
    }
    if (pmm_meta_is_user_mapped(m)) {
        PANIC("pmm: freeing still-mapped FRAME_USER_DATA frame");
    }
    if (s_allocated_frames == 0U) {
        PANIC("pmm: s_allocated_frames underflow on free");
    }
    pmm_bitmap_clear(s_alloc_bitmap, pfn);
    s_frame_meta[pfn] = 0x00U;
    s_allocated_frames--;
    s_free_frames++;
}

static bool pmm_align_up_u64(uint64_t val, uint64_t *out)
{
    uint64_t tmp = 0ULL;
    if (ksafe_add_u64(val, (uint64_t)PAGE_OFFSET_MASK, &tmp)) {
        return true;
    }
    *out = tmp & ~(uint64_t)PAGE_OFFSET_MASK;
    return false;
}

static bool e820_entry_bounds(const struct myos_bootinfo *bi, uint32_t idx,
                              uint64_t *base_out, uint64_t *end_out,
                              bool *usable_out)
{
    const uint8_t sz = bi->e820_entry_sizes[idx];
    if ((sz < MYOS_E820_MIN_SIZE) || (sz > MYOS_E820_MAX_SIZE)) {
        return false;
    }

    const struct myos_e820_entry *const e = &bi->entries[idx];
    if (e->length == 0ULL) {
        return false;
    }

    uint64_t end64 = 0ULL;
    if (ksafe_add_u64(e->base, e->length, &end64)) {
        return false;
    }
    if (e->base >= (uint64_t)PMM_MAX_PHYS_MEM) {
        return false;
    }
    if (end64 > (uint64_t)PMM_MAX_PHYS_MEM) {
        end64 = (uint64_t)PMM_MAX_PHYS_MEM;
    }

    const bool disabled = (sz == MYOS_E820_MAX_SIZE) && ((e->acpi_ext & 1U) == 0U);
    *base_out = e->base;
    *end_out = end64;
    *usable_out = (e->type == MYOS_E820_TYPE_USABLE) && !disabled;
    return true;
}

static void pmm_mark_usable_pfns(uint32_t pfn_start, uint32_t pfn_end)
{
    for (uint32_t pfn = pfn_start; pfn < pfn_end; pfn++) {
        pmm_bitmap_clear(s_resv_bitmap, pfn);
        s_frame_meta[pfn] = 0x00U;
    }
}

static void pmm_mark_reserved_pfns(uint32_t pfn_start, uint32_t pfn_end)
{
    const uint8_t resv_meta = pmm_meta_pack(FRAME_ROLE_RESERVED, PMM_OWNER_KERNEL, false);
    for (uint32_t pfn = pfn_start; pfn < pfn_end; pfn++) {
        pmm_bitmap_set(s_resv_bitmap, pfn);
        s_frame_meta[pfn] = resv_meta;
    }
}

static void pmm_reserve_range_locked(paddr_t phys_start, paddr_t phys_end)
{
    if (!s_pmm_initialized) {
        PANIC("pmm_reserve_range: pmm not initialized");
    }
    if ((phys_start >= phys_end) || (s_total_frames == 0U)) {
        return;
    }

    const uint64_t managed_limit = (uint64_t)s_total_frames << PAGE_SHIFT;
    if ((uint64_t)phys_start >= managed_limit) {
        return;
    }

    const uint32_t pfn_start = paddr_to_pfn(phys_start);
    const uint64_t clamped_end = ((uint64_t)phys_end > managed_limit)
                                     ? managed_limit
                                     : (uint64_t)phys_end;
    const uint64_t pfn_end_u64 = (clamped_end + (uint64_t)PAGE_SIZE - 1ULL) >> PAGE_SHIFT;
    const uint32_t pfn_end = (pfn_end_u64 > (uint64_t)s_total_frames)
                                 ? s_total_frames
                                 : (uint32_t)pfn_end_u64;

    for (uint32_t pfn = pfn_start; pfn < pfn_end; pfn++) {
        const enum pmm_frame_state st = pmm_decode_and_verify(pfn);
        if (st == PMM_STATE_FREE) {
            pmm_mark_free_to_reserved(pfn);
        } else if (st == PMM_STATE_RESERVED) {
            /* Idempotent for overlapping or already-reserved frames */
        } else {
            PANIC("pmm_reserve_range: cannot reserve active ALLOCATED frame");
        }
    }

    pmm_check_counters_locked();
}

static uint32_t pmm_apply_e820_pass1_usable(const struct myos_bootinfo *bootinfo, uint32_t max_pfn)
{
    for (uint32_t i = 0U; (i < bootinfo->e820_count) && (i < MYOS_E820_MAX_ENTRIES); i++) {
        uint64_t base = 0ULL;
        uint64_t end = 0ULL;
        bool usable = false;
        if (!e820_entry_bounds(bootinfo, i, &base, &end, &usable) || !usable) {
            continue;
        }
        uint64_t sb = 0ULL;
        if (pmm_align_up_u64(base, &sb)) {
            continue;
        }
        const uint64_t se = end & ~(uint64_t)PAGE_OFFSET_MASK;
        if (sb < se) {
            const uint32_t pfn_s = (uint32_t)(sb >> PAGE_SHIFT);
            const uint32_t pfn_e = (uint32_t)(se >> PAGE_SHIFT);
            if (pfn_e > max_pfn) {
                max_pfn = pfn_e;
            }
            pmm_mark_usable_pfns(pfn_s, pfn_e);
        }
    }
    return max_pfn;
}

static uint32_t pmm_apply_e820_pass2_reserved(const struct myos_bootinfo *bootinfo, uint32_t max_pfn)
{
    for (uint32_t i = 0U; (i < bootinfo->e820_count) && (i < MYOS_E820_MAX_ENTRIES); i++) {
        uint64_t base = 0ULL;
        uint64_t end = 0ULL;
        bool usable = false;
        if (!e820_entry_bounds(bootinfo, i, &base, &end, &usable) || usable) {
            continue;
        }
        const uint64_t sb = base & ~(uint64_t)PAGE_OFFSET_MASK;
        uint64_t se = 0ULL;
        if (pmm_align_up_u64(end, &se) || (se > (uint64_t)PMM_MAX_PHYS_MEM)) {
            se = (uint64_t)PMM_MAX_PHYS_MEM;
        }
        if (sb < se) {
            const uint32_t pfn_s = (uint32_t)(sb >> PAGE_SHIFT);
            const uint32_t pfn_e = (uint32_t)(se >> PAGE_SHIFT);
            if (pfn_e > max_pfn) {
                max_pfn = pfn_e;
            }
            pmm_mark_reserved_pfns(pfn_s, pfn_e);
        }
    }
    return max_pfn;
}

void pmm_init(const struct myos_bootinfo *bootinfo, paddr_t kernel_phys_end)
{
    const uint32_t irq_flags = hal_irq_save();

    if ((bootinfo == NULL) || (bootinfo->magic != MYOS_BOOTINFO_MAGIC)) {
        PANIC("pmm_init: invalid bootinfo");
    }

    s_pmm_initialized = false;
    s_total_frames = 0U;
    s_free_frames = 0U;
    s_allocated_frames = 0U;
    s_reserved_frames = 0U;

    const uint8_t resv_meta = pmm_meta_pack(FRAME_ROLE_RESERVED, PMM_OWNER_KERNEL, false);
    (void)kmemset(s_resv_bitmap, (struct kmem_fill){.byte = 0xFFU, .len = sizeof(s_resv_bitmap)});
    (void)kmemset(s_alloc_bitmap, (struct kmem_fill){.byte = 0x00U, .len = sizeof(s_alloc_bitmap)});
    (void)kmemset(s_frame_meta, (struct kmem_fill){.byte = resv_meta, .len = sizeof(s_frame_meta)});

    uint32_t max_pfn = pmm_apply_e820_pass1_usable(bootinfo, 0U);
    max_pfn = pmm_apply_e820_pass2_reserved(bootinfo, max_pfn);
    if (max_pfn > PMM_MAX_FRAMES) {
        max_pfn = PMM_MAX_FRAMES;
    }
    s_total_frames = max_pfn;

    for (uint32_t pfn = 0U; pfn < s_total_frames; pfn++) {
        if (pmm_bitmap_test(s_resv_bitmap, pfn)) {
            s_reserved_frames++;
        } else {
            s_free_frames++;
        }
    }

    s_pmm_initialized = true;
    pmm_reserve_range_locked(0U, PMM_LOW_MEM_LIMIT);
    pmm_reserve_range_locked(PMM_KERNEL_PHYS_BASE, kernel_phys_end);
    pmm_check_invariants_locked();

    hal_irq_restore(irq_flags);
}

void pmm_reserve_range(paddr_t phys_start, paddr_t phys_end)
{
    const uint32_t irq_flags = hal_irq_save();
    pmm_reserve_range_locked(phys_start, phys_end);
    hal_irq_restore(irq_flags);
}

int pmm_alloc_frame(uint8_t role, uint8_t owner_slot, paddr_t *pa_out)
{
    if (pa_out == NULL) {
        return -EINVAL;
    }
    *pa_out = 0U;

    if (!pmm_is_allocatable_role(role) || !pmm_role_owner_valid(role, owner_slot)) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    if (!s_pmm_initialized) {
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }
    if (s_free_frames == 0U) {
        hal_irq_restore(irq_flags);
        return -ENOMEM;
    }

    const uint32_t word_limit = (s_total_frames + 31U) >> 5U;
    for (uint32_t w = 0U; w < word_limit; w++) {
        const uint32_t used = s_resv_bitmap[w] | s_alloc_bitmap[w];
        if (used == 0xFFFFFFFFU) {
            continue;
        }
        const uint32_t base_pfn = w << 5U;
        for (uint32_t bit = 0U; bit < 32U; bit++) {
            const uint32_t pfn = base_pfn + bit;
            if (pfn >= s_total_frames) {
                break;
            }
            if ((used & (1U << bit)) == 0U) {
                pmm_mark_free_to_allocated(pfn, role, owner_slot);
                *pa_out = pfn_to_paddr(pfn);
                pmm_check_counters_locked();
                hal_irq_restore(irq_flags);
                return 0;
            }
        }
    }

    PANIC("pmm_alloc_frame: s_free_frames out of sync with bitmaps");
}

int pmm_free_frame(paddr_t pa, uint8_t expected_role, uint8_t expected_owner)
{
    if (!paddr_is_aligned(pa) ||
        !pmm_is_allocatable_role(expected_role) ||
        !pmm_role_owner_valid(expected_role, expected_owner)) {
        return -EINVAL;
    }

    const uint32_t irq_flags = hal_irq_save();
    const uint32_t pfn = paddr_to_pfn(pa);
    if (!s_pmm_initialized || (pfn >= s_total_frames)) {
        hal_irq_restore(irq_flags);
        return -EINVAL;
    }

    pmm_mark_allocated_to_free(pfn, expected_role, expected_owner);
    pmm_check_counters_locked();
    hal_irq_restore(irq_flags);
    return 0;
}

enum pmm_frame_state pmm_frame_state(paddr_t pa)
{
    const uint32_t irq_flags = hal_irq_save();
    if (!s_pmm_initialized || !paddr_is_aligned(pa)) {
        PANIC("pmm_frame_state: uninitialized or unaligned address");
    }
    const enum pmm_frame_state st = pmm_decode_and_verify(paddr_to_pfn(pa));
    hal_irq_restore(irq_flags);
    return st;
}

bool pmm_is_frame_reserved(paddr_t pa)
{
    const uint32_t irq_flags = hal_irq_save();
    if (!s_pmm_initialized) {
        hal_irq_restore(irq_flags);
        return true;
    }
    const uint32_t pfn = paddr_to_pfn(pa);
    if (pfn >= s_total_frames) {
        hal_irq_restore(irq_flags);
        return true;
    }
    const bool resv = (pmm_decode_and_verify(pfn) == PMM_STATE_RESERVED);
    hal_irq_restore(irq_flags);
    return resv;
}

bool pmm_frame_has_role(paddr_t pa, uint8_t role, uint8_t owner_slot)
{
    if (!paddr_is_aligned(pa) ||
        !pmm_is_allocatable_role(role) ||
        !pmm_role_owner_valid(role, owner_slot)) {
        return false;
    }

    const uint32_t irq_flags = hal_irq_save();
    const uint32_t pfn = paddr_to_pfn(pa);
    if (!s_pmm_initialized || (pfn >= s_total_frames)) {
        hal_irq_restore(irq_flags);
        return false;
    }

    const enum pmm_frame_state st = pmm_decode_and_verify(pfn);
    const uint8_t m = s_frame_meta[pfn];
    const bool match = (st == PMM_STATE_ALLOCATED) &&
                       (pmm_meta_role(m) == role) &&
                       (pmm_meta_owner(m) == owner_slot);
    hal_irq_restore(irq_flags);
    return match;
}

static bool pmm_check_user_data_mapped(paddr_t pa, uint8_t owner_slot, bool expected_mapped)
{
    if (!paddr_is_aligned(pa) || !pmm_role_owner_valid(FRAME_ROLE_USER_DATA, owner_slot)) {
        return false;
    }

    const uint32_t irq_flags = hal_irq_save();
    const uint32_t pfn = paddr_to_pfn(pa);
    if (!s_pmm_initialized || (pfn >= s_total_frames)) {
        hal_irq_restore(irq_flags);
        return false;
    }

    const enum pmm_frame_state st = pmm_decode_and_verify(pfn);
    const uint8_t m = s_frame_meta[pfn];
    const bool ok = (st == PMM_STATE_ALLOCATED) &&
                    (pmm_meta_role(m) == FRAME_ROLE_USER_DATA) &&
                    (pmm_meta_owner(m) == owner_slot) &&
                    (pmm_meta_is_user_mapped(m) == expected_mapped);
    hal_irq_restore(irq_flags);
    return ok;
}

static void pmm_set_user_mapped(paddr_t pa, uint8_t owner_slot, bool mapped)
{
    const uint32_t irq_flags = hal_irq_save();
    if (!s_pmm_initialized ||
        !paddr_is_aligned(pa) ||
        !pmm_role_owner_valid(FRAME_ROLE_USER_DATA, owner_slot)) {
        PANIC("pmm: invalid user_mapped arguments");
    }

    const uint32_t pfn = paddr_to_pfn(pa);
    if (pmm_decode_and_verify(pfn) != PMM_STATE_ALLOCATED) {
        PANIC("pmm: user_mapped frame not ALLOCATED");
    }

    const uint8_t m = s_frame_meta[pfn];
    if ((pmm_meta_role(m) != FRAME_ROLE_USER_DATA) ||
        (pmm_meta_owner(m) != owner_slot)) {
        PANIC("pmm: user_mapped role/owner mismatch");
    }
    if (pmm_meta_is_user_mapped(m) == mapped) {
        PANIC(mapped ? "pmm: already user-mapped" : "pmm: frame not user-mapped");
    }

    s_frame_meta[pfn] = pmm_meta_pack(FRAME_ROLE_USER_DATA, owner_slot, mapped);
    hal_irq_restore(irq_flags);
}

bool pmm_frame_can_map_user(paddr_t pa, uint8_t owner_slot)
{
    return pmm_check_user_data_mapped(pa, owner_slot, false);
}

bool pmm_frame_is_user_mapped(paddr_t pa, uint8_t owner_slot)
{
    return pmm_check_user_data_mapped(pa, owner_slot, true);
}

void pmm_frame_mark_user_mapped(paddr_t pa, uint8_t owner_slot)
{
    pmm_set_user_mapped(pa, owner_slot, true);
}

void pmm_frame_clear_user_mapped(paddr_t pa, uint8_t owner_slot)
{
    pmm_set_user_mapped(pa, owner_slot, false);
}

void pmm_get_stats(struct pmm_stats *out)
{
    if (out == NULL) {
        return;
    }
    const uint32_t irq_flags = hal_irq_save();
    out->total_frames = s_total_frames;
    out->free_frames = s_free_frames;
    out->allocated_frames = s_allocated_frames;
    out->reserved_frames = s_reserved_frames;
    hal_irq_restore(irq_flags);
}

uint32_t pmm_free_frames(void)
{
    const uint32_t irq_flags = hal_irq_save();
    const uint32_t free_cnt = s_free_frames;
    hal_irq_restore(irq_flags);
    return free_cnt;
}

void pmm_check_invariants(void)
{
    const uint32_t irq_flags = hal_irq_save();
    pmm_check_invariants_locked();
    hal_irq_restore(irq_flags);
}

#ifdef TEST_BUILD
void pmm_test_corrupt_frame(paddr_t pa, bool resv_bit, bool alloc_bit, uint8_t meta)
{
    const uint32_t pfn = paddr_to_pfn(pa);
    KASSERT(s_pmm_initialized && (pfn < s_total_frames));
    if (resv_bit) {
        pmm_bitmap_set(s_resv_bitmap, pfn);
    } else {
        pmm_bitmap_clear(s_resv_bitmap, pfn);
    }
    if (alloc_bit) {
        pmm_bitmap_set(s_alloc_bitmap, pfn);
    } else {
        pmm_bitmap_clear(s_alloc_bitmap, pfn);
    }
    s_frame_meta[pfn] = meta;
}

void pmm_test_force_counts(uint32_t free_cnt, uint32_t alloc_cnt, uint32_t resv_cnt)
{
    s_free_frames = free_cnt;
    s_allocated_frames = alloc_cnt;
    s_reserved_frames = resv_cnt;
}

uint8_t pmm_test_read_meta(paddr_t pa)
{
    const uint32_t pfn = paddr_to_pfn(pa);
    KASSERT(s_pmm_initialized && (pfn < s_total_frames));
    return s_frame_meta[pfn];
}
#endif
