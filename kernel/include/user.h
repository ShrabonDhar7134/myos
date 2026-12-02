/*
 * MyOS Kernel User-Mode Program Spawner & Compatibility Runner (Experiment 8a)
 */

#ifndef MYOS_USER_H
#define MYOS_USER_H

#define USER_MAX_TICKS    50U

#ifndef __ASSEMBLER__

#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

struct user_image {
    const uint8_t *data;
    size_t size;
    uint32_t entry_offset;
    const char *name;
};

struct pcb *proc_spawn_user(const struct user_image *img, uint32_t ppid);
int32_t proc_fork_impl(const struct trapframe *parent_tf,
                       void *dst_mem, const void *src_mem, size_t mem_bytes,
                       struct pcb **child_out);
int32_t proc_fork_current(const struct trapframe *parent_tf);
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

#endif /* __ASSEMBLER__ */

#endif /* MYOS_USER_H */
