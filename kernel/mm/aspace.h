/*
 * MyOS Per-Process Virtual Address-Space Manager (Exp 13 M3.2)
 *
 * Standalone manager for private 1 MiB Ring-3 address spaces (0x00400000..0x004FFFFF)
 * backed by PMM-owned USER_PD, USER_PT, and USER_DATA frames and shared
 * supervisor-only kernel mappings (PDE[0] and KERNEL_VBASE direct map).
 */

#ifndef MYOS_MM_ASPACE_H
#define MYOS_MM_ASPACE_H

#include "mm.h"
#include "mm/paging.h"
#include <myos/usermode.h>
#include <stdbool.h>
#include <stdint.h>

struct user_image;

#define ASPACE_USER_BASE        USER_BASE
#define ASPACE_USER_SIZE        USER_SIZE
#define ASPACE_USER_PD_INDEX    1U
#define ASPACE_USER_PT_FIRST    1U
#define ASPACE_USER_PT_PAGES    ((USER_SIZE / PAGE_SIZE) - 1U)

struct proc_aspace {
    paddr_t  pd_pa;             /* FRAME_ROLE_USER_PD physical address */
    paddr_t  user_pt_pa;        /* FRAME_ROLE_USER_PT physical address (PDE[1]) */
    uint32_t user_base;         /* ASPACE_USER_BASE (0x00400000U) */
    uint32_t user_size;         /* ASPACE_USER_SIZE (0x00100000U) */
    uint32_t entry_offset;      /* Entry EIP offset within user space */
    uint32_t initial_user_esp;  /* Initial Ring-3 stack pointer offset */
    uint32_t mapped_pages;      /* Count of mapped USER_DATA pages (255 when live) */
    uint8_t  owner_slot;        /* PCB slot [1..MAX_PROCS-1] */
    bool     valid;             /* True iff fully constructed and verified */
};

_Static_assert(ASPACE_USER_PT_PAGES == 255U,
               "ASPACE_USER_PT_PAGES must be 255 (1 MiB minus null-guard page)");

int aspace_create(struct proc_aspace *as,
                  uint8_t owner_slot,
                  paddr_t kernel_pd_pa,
                  const struct paging_ops *ops);

int aspace_destroy(struct proc_aspace *as,
                   paddr_t kernel_pd_pa,
                   const struct paging_ops *ops);

int aspace_clone(struct proc_aspace *dst,
                 const struct proc_aspace *src,
                 uint8_t dst_slot,
                 paddr_t kernel_pd_pa,
                 const struct paging_ops *ops);

int aspace_load_image(struct proc_aspace *as,
                      const struct user_image *img,
                      const struct paging_ops *ops);

int aspace_verify_invariants(const struct proc_aspace *as,
                             paddr_t kernel_pd_pa,
                             const struct paging_ops *ops);

#ifdef TEST_BUILD
void aspace_test_reset_state(void);
uint32_t aspace_test_live_slot_mask(void);
#endif

#endif /* MYOS_MM_ASPACE_H */
