/*
 * MyOS Kernel User-Mode Program Spawner & Compatibility Runner (Experiment 8a)
 */

#ifndef MYOS_USER_H
#define MYOS_USER_H

#define USER_MAX_TICKS    50U

#ifndef __ASSEMBLER__

#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "mm.h"
#include "uaccess.h"
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct user_image {
    const uint8_t *data;
    size_t size;
    uint32_t entry_offset;
    const char *name;
};

bool user_image_valid(const struct user_image *img);
int32_t user_image_lookup(const char *name, const struct user_image **img_out);
const struct user_image *user_image_find(const char *name);

int32_t proc_load_user_image(struct pcb *pcb, const struct user_image *img,
                             void *dst_mem, size_t dst_bytes);
struct paging_ops;

struct pcb *proc_spawn_user(const struct user_image *img, uint32_t ppid);
struct pcb *proc_spawn_user_aspace(const struct user_image *img,
                                    uint32_t ppid,
                                    paddr_t kernel_pd_pa,
                                    const struct paging_ops *ops);
int32_t proc_fork_impl(const struct trapframe *parent_tf,
                       void *dst_mem, const void *src_mem, size_t mem_bytes,
                       struct pcb **child_out);
int32_t proc_fork_current(const struct trapframe *parent_tf);
int32_t proc_exec_impl(struct trapframe *tf, const struct user_image *img,
                       void *dst_mem, size_t dst_bytes);
int32_t proc_exec_current(struct trapframe *tf, const char *name);
int32_t proc_wait_impl(int32_t pid, const struct uspace *space, uintptr_t user_status,
                       int *kstatus_out, int options);
int user_run(const struct user_image *img);
#ifdef TEST_USER_SUITE
int user_run_keep_zombie(const struct user_image *img, struct pcb **pcb_out);
#endif

const struct user_image *user_hello_image(void);
const struct user_image *user_psdemo_image(void);
const struct user_image *user_statedemo_image(void);
#ifdef TEST_USER_SUITE
const struct user_image *user_evil_images(size_t *count_out);
#endif
#ifdef TEST_SCHED_IMAGES
const struct user_image *user_yielder_image(void);
const struct user_image *user_sleeper_image(void);
#endif
#ifdef TEST_FORK_IMAGES
const struct user_image *user_forkdemo_image(void);
const struct user_image *user_fork_stress_image(void);
#endif
#ifdef TEST_EXEC_IMAGES
const struct user_image *user_execdemo_image(void);
const struct user_image *user_exec_target_image(void);
#endif
#ifdef TEST_WAIT_IMAGES
const struct user_image *user_waitdemo_image(void);
#endif
#ifdef TEST_PREEMPT_IMAGES
const struct user_image *user_preempt_worker_image(void);
const struct user_image *user_preempt_mix_image(void);
const struct user_image *user_preempt_hog_image(void);
#endif
#ifdef TEST_IPC_IMAGES
const struct user_image *user_ipcdemo_image(void);
const struct user_image *user_ipc_victim_image(void);
#endif
#ifdef TEST_SYNC_IMAGES
const struct user_image *user_syncdemo_image(void);
const struct user_image *user_synccleanup_image(void);
#endif
#ifdef TEST_BANKER_IMAGES
const struct user_image *user_bankerdemo_image(void);
const struct user_image *user_bankercleanup_image(void);
#endif
#ifdef TEST_PF_IMAGES
const struct user_image *user_pf_probe_image(void);
#endif
#ifdef TEST_BUILD
void user_images_set_test_override(const struct user_image *img);
#endif

#endif /* __ASSEMBLER__ */

#endif /* MYOS_USER_H */
