/*
 * MyOS Kernel Memory Types, Paging Constants, and Address Helpers
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 2.5 (Control Registers),
 *      Section 4.3 (32-Bit Paging), Tables 4-4 and 4-6.
 */

#ifndef MYOS_MM_H
#define MYOS_MM_H

#ifndef __ASSEMBLER__
#include "ksafe.h"
#include <stdbool.h>
#include <stdint.h>

typedef uint32_t paddr_t;
typedef uint32_t pde_t;
typedef uint32_t pte_t;
_Static_assert(sizeof(paddr_t) == 4U, "paddr_t must be 32-bit");
_Static_assert(sizeof(pde_t) == 4U, "pde_t must be 32-bit");
_Static_assert(sizeof(pte_t) == 4U, "pte_t must be 32-bit");
#endif /* __ASSEMBLER__ */

#define PAGE_SHIFT          12U
#define PAGE_SIZE           4096U
#define PAGE_OFFSET_MASK    0x00000FFFU
#define PAGE_FRAME_MASK     0xFFFFF000U
#define PTE_ADDR_MASK       PAGE_FRAME_MASK
#define PDE_ADDR_MASK       PAGE_FRAME_MASK

#define PD_SHIFT            22U
#define PD_ENTRIES          1024U
#define PT_ENTRIES          1024U
#define PD_SPAN             (1U << PD_SHIFT)
#define PDE_INDEX_MASK      0x3FFU
#define PTE_INDEX_MASK      0x3FFU

#define KERNEL_VBASE        0xC0000000U
#define KSTACK_VBASE        0xF8400000U

/* 32-bit non-PAE PDE/PTE flags (Intel SDM Vol. 3A Tables 4-4 & 4-6) */
#define PTE_P               (1U << 0U)
#define PTE_W               (1U << 1U)
#define PTE_U               (1U << 2U)
#define PTE_PWT             (1U << 3U)
#define PTE_PCD             (1U << 4U)
#define PTE_A               (1U << 5U)
#define PTE_D               (1U << 6U)
#define PTE_PAT             (1U << 7U)
#define PTE_PS              (1U << 7U)
#define PTE_G               (1U << 8U)

#define PDE_P               PTE_P
#define PDE_W               PTE_W
#define PDE_U               PTE_U
#define PDE_PWT             PTE_PWT
#define PDE_PCD             PTE_PCD
#define PDE_A               PTE_A
#define PDE_PS              PTE_PS
#define PDE_G               PTE_G

/* x86 Control Register and EFLAGS bits for paging and write protection */
#define CR0_WP              (1U << 16U)
#define CR0_PG              (1U << 31U)
#define CR4_PSE             (1U << 4U)
#define CR4_PAE             (1U << 5U)
#define X86_EFLAGS_IF       (1U << 9U)

#ifndef __ASSEMBLER__

struct page_directory {
    pde_t entries[PD_ENTRIES];
} __attribute__((aligned(PAGE_SIZE)));

struct page_table {
    pte_t entries[PT_ENTRIES];
} __attribute__((aligned(PAGE_SIZE)));

_Static_assert(sizeof(struct page_directory) == PAGE_SIZE,
               "page_directory must be 4 KiB");
_Static_assert(sizeof(struct page_table) == PAGE_SIZE,
               "page_table must be 4 KiB");

static inline paddr_t pde_frame_addr(pde_t entry)
{
    return (paddr_t)(entry & PDE_ADDR_MASK);
}

static inline uint32_t pde_flags(pde_t entry)
{
    return entry & PAGE_OFFSET_MASK;
}

static inline pde_t pde_make(paddr_t pt_pa, uint32_t flags)
{
    return (pt_pa & PDE_ADDR_MASK) | (flags & PAGE_OFFSET_MASK);
}

static inline paddr_t pte_frame_addr(pte_t entry)
{
    return (paddr_t)(entry & PTE_ADDR_MASK);
}

static inline uint32_t pte_flags(pte_t entry)
{
    return entry & PAGE_OFFSET_MASK;
}

static inline pte_t pte_make(paddr_t pa, uint32_t flags)
{
    return (pa & PTE_ADDR_MASK) | (flags & PAGE_OFFSET_MASK);
}

static inline uint32_t va_pd_index(uint32_t va)
{
    return va >> PD_SHIFT;
}

static inline uint32_t va_pt_index(uint32_t va)
{
    return (va >> PAGE_SHIFT) & PTE_INDEX_MASK;
}

static inline uint32_t va_page_offset(uint32_t va)
{
    return va & PAGE_OFFSET_MASK;
}

static inline uint32_t pd_pt_to_va(uint32_t pd_idx, uint32_t pt_idx)
{
    return ((pd_idx & PDE_INDEX_MASK) << PD_SHIFT) |
           ((pt_idx & PTE_INDEX_MASK) << PAGE_SHIFT);
}

static inline uint32_t paddr_to_pfn(paddr_t pa)
{
    return pa >> PAGE_SHIFT;
}

static inline paddr_t pfn_to_paddr(uint32_t pfn)
{
    return (paddr_t)(pfn << PAGE_SHIFT);
}

static inline bool paddr_is_aligned(paddr_t pa)
{
    return (pa & PAGE_OFFSET_MASK) == 0U;
}

static inline bool va_is_aligned(uint32_t va)
{
    return (va & PAGE_OFFSET_MASK) == 0U;
}

static inline uint32_t page_align_down(uint32_t addr)
{
    return addr & PAGE_FRAME_MASK;
}

static inline bool page_align_up_checked(uint32_t addr, uint32_t *out)
{
    uint32_t tmp = 0U;
    if ((out == NULL) || ksafe_add_u32(addr, PAGE_OFFSET_MASK, &tmp)) {
        return true;
    }
    *out = tmp & PAGE_FRAME_MASK;
    return false;
}

#endif /* __ASSEMBLER__ */

#endif /* MYOS_MM_H */
