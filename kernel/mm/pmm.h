/*
 * MyOS Physical Memory Manager (PMM) Interface
 */

#ifndef MYOS_MM_PMM_H
#define MYOS_MM_PMM_H

#include "mm.h"
#include <myos/bootinfo.h>
#include <stdbool.h>
#include <stdint.h>

#define PMM_MAX_PHYS_MEM         0x38000000U
#define PMM_MAX_FRAMES           (PMM_MAX_PHYS_MEM / PAGE_SIZE)
#define PMM_LOW_MEM_LIMIT        0x00100000U
#define PMM_KERNEL_PHYS_BASE     0x00100000U
#define PMM_BITMAP_WORDS         ((PMM_MAX_FRAMES + 31U) / 32U)

/* Bits 0..3: owner_slot (0 = kernel/unowned, 1..MAX_PROCS-1 = user PCB slot 1..15) */
#define FRAME_META_OWNER_SHIFT   0U
#define FRAME_META_OWNER_MASK    0x0FU
#define PMM_OWNER_KERNEL         0U

/* Bits 4..6: frame role (3 bits, values 0..7) */
#define FRAME_META_ROLE_SHIFT    4U
#define FRAME_META_ROLE_MASK     0x70U

#define FRAME_ROLE_NONE          0U   /* FREE frames only */
#define FRAME_ROLE_USER_DATA     1U   /* ALLOCATED user code/data/stack */
#define FRAME_ROLE_USER_PT       2U   /* ALLOCATED user page table */
#define FRAME_ROLE_USER_PD       3U   /* ALLOCATED user page directory */
#define FRAME_ROLE_KERNEL_PT     4U   /* ALLOCATED kernel page table / PD */
#define FRAME_ROLE_KERNEL_STACK  5U   /* ALLOCATED KSTACK_VBASE stack page */
#define FRAME_ROLE_PMM_META      6U   /* ALLOCATED dynamic/reserved PMM metadata */
#define FRAME_ROLE_RESERVED      7U   /* RESERVED frames only */

/* Bit 7: user PTE presence bit (tracks user-half P=1,U=1 mappings ONLY; excludes direct map) */
#define FRAME_META_USER_MAPPED   0x80U

enum pmm_frame_state {
    PMM_STATE_FREE      = 0,
    PMM_STATE_RESERVED  = 1,
    PMM_STATE_ALLOCATED = 2
};

struct pmm_stats {
    uint32_t total_frames;
    uint32_t free_frames;
    uint32_t allocated_frames;
    uint32_t reserved_frames;
};

void pmm_init(const struct myos_bootinfo *bootinfo, paddr_t kernel_phys_end);
void pmm_reserve_range(paddr_t phys_start, paddr_t phys_end);
int  pmm_alloc_frame(uint8_t role, uint8_t owner_slot, paddr_t *pa_out);
int  pmm_free_frame(paddr_t pa, uint8_t expected_role, uint8_t expected_owner);

enum pmm_frame_state pmm_frame_state(paddr_t pa);
bool pmm_is_frame_reserved(paddr_t pa);
bool pmm_frame_has_role(paddr_t pa, uint8_t role, uint8_t owner_slot);
bool pmm_frame_can_map_user(paddr_t pa, uint8_t owner_slot);
bool pmm_frame_is_user_mapped(paddr_t pa, uint8_t owner_slot);
void pmm_frame_mark_user_mapped(paddr_t pa, uint8_t owner_slot);
void pmm_frame_clear_user_mapped(paddr_t pa, uint8_t owner_slot);

void     pmm_get_stats(struct pmm_stats *out);
uint32_t pmm_free_frames(void);
void     pmm_check_invariants(void);

#ifdef TEST_BUILD
void    pmm_test_corrupt_frame(paddr_t pa, bool resv_bit, bool alloc_bit, uint8_t meta);
void    pmm_test_force_counts(uint32_t free_cnt, uint32_t alloc_cnt, uint32_t resv_cnt);
uint8_t pmm_test_read_meta(paddr_t pa);
#endif

#endif /* MYOS_MM_PMM_H */
