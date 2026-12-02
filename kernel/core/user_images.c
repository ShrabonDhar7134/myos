/*
 * MyOS Embedded User Program Image Table (Experiments 5b + 6)
 *
 * Production kernels expose only `hello` and `psdemo`. Hostile test images
 * exist ONLY when compiled with -DTEST_USER_SUITE.
 */

#include "user.h"
#include <stddef.h>
#include <stdint.h>

extern const uint8_t user_img_hello_data[];
extern const uint32_t user_img_hello_size;
extern const uint8_t user_img_psdemo_data[];
extern const uint32_t user_img_psdemo_size;
extern const uint8_t user_img_statedemo_data[];
extern const uint32_t user_img_statedemo_size;

static struct user_image s_hello_image;
static struct user_image s_psdemo_image;
static struct user_image s_statedemo_image;

const struct user_image *user_hello_image(void)
{
    s_hello_image.data = user_img_hello_data;
    s_hello_image.size = (size_t)user_img_hello_size;
    s_hello_image.entry_offset = 0U;
    s_hello_image.name = "hello";
    return &s_hello_image;
}

const struct user_image *user_psdemo_image(void)
{
    s_psdemo_image.data = user_img_psdemo_data;
    s_psdemo_image.size = (size_t)user_img_psdemo_size;
    s_psdemo_image.entry_offset = 0U;
    s_psdemo_image.name = "psdemo";
    return &s_psdemo_image;
}

const struct user_image *user_statedemo_image(void)
{
    s_statedemo_image.data = user_img_statedemo_data;
    s_statedemo_image.size = (size_t)user_img_statedemo_size;
    s_statedemo_image.entry_offset = 0U;
    s_statedemo_image.name = "statedemo";
    return &s_statedemo_image;
}

#ifdef TEST_USER_SUITE

#define DECLARE_EVIL_SYM(name) \
    extern const uint8_t user_img_##name##_data[]; \
    extern const uint32_t user_img_##name##_size

DECLARE_EVIL_SYM(evil_cli);
DECLARE_EVIL_SYM(evil_out);
DECLARE_EVIL_SYM(evil_seg);
DECLARE_EVIL_SYM(evil_kmem);
DECLARE_EVIL_SYM(evil_edge);
DECLARE_EVIL_SYM(evil_int21);
DECLARE_EVIL_SYM(evil_div0);
DECLARE_EVIL_SYM(evil_stack);
DECLARE_EVIL_SYM(evil_loop);
DECLARE_EVIL_SYM(evil_syscalls);
DECLARE_EVIL_SYM(evil_procinfo);
DECLARE_EVIL_SYM(evil_sleep);
#ifdef TEST_FPU_SUITE
DECLARE_EVIL_SYM(evil_fpu);
DECLARE_EVIL_SYM(evil_sse);
#endif

#ifdef TEST_FPU_SUITE
#define EVIL_IMAGE_COUNT 14U
#else
#define EVIL_IMAGE_COUNT 12U
#endif

static struct user_image s_evil_images[EVIL_IMAGE_COUNT];

#define INIT_EVIL_ENTRY(idx, sym, label) \
    do { \
        s_evil_images[(idx)].data = user_img_##sym##_data; \
        s_evil_images[(idx)].size = (size_t)user_img_##sym##_size; \
        s_evil_images[(idx)].entry_offset = 0U; \
        s_evil_images[(idx)].name = (label); \
    } while (0)

const struct user_image *user_evil_images(size_t *count_out)
{
    INIT_EVIL_ENTRY(0U, evil_cli, "evil_cli");
    INIT_EVIL_ENTRY(1U, evil_out, "evil_out");
    INIT_EVIL_ENTRY(2U, evil_seg, "evil_seg");
    INIT_EVIL_ENTRY(3U, evil_kmem, "evil_kmem");
    INIT_EVIL_ENTRY(4U, evil_edge, "evil_edge");
    INIT_EVIL_ENTRY(5U, evil_int21, "evil_int21");
    INIT_EVIL_ENTRY(6U, evil_div0, "evil_div0");
    INIT_EVIL_ENTRY(7U, evil_stack, "evil_stack");
    INIT_EVIL_ENTRY(8U, evil_loop, "evil_loop");
    INIT_EVIL_ENTRY(9U, evil_syscalls, "evil_syscalls");
    INIT_EVIL_ENTRY(10U, evil_procinfo, "evil_procinfo");
    INIT_EVIL_ENTRY(11U, evil_sleep, "evil_sleep");
#ifdef TEST_FPU_SUITE
    INIT_EVIL_ENTRY(12U, evil_fpu, "evil_fpu");
    INIT_EVIL_ENTRY(13U, evil_sse, "evil_sse");
#endif

    if (count_out != NULL) {
        *count_out = EVIL_IMAGE_COUNT;
    }
    return s_evil_images;
}

#endif /* TEST_USER_SUITE */

#ifdef TEST_SCHED_IMAGES

extern const uint8_t user_img_yielder_data[];
extern const uint32_t user_img_yielder_size;
extern const uint8_t user_img_sleeper_data[];
extern const uint32_t user_img_sleeper_size;

static struct user_image s_yielder_image;
static struct user_image s_sleeper_image;

const struct user_image *user_yielder_image(void)
{
    s_yielder_image.data = user_img_yielder_data;
    s_yielder_image.size = (size_t)user_img_yielder_size;
    s_yielder_image.entry_offset = 0U;
    s_yielder_image.name = "yielder";
    return &s_yielder_image;
}

const struct user_image *user_sleeper_image(void)
{
    s_sleeper_image.data = user_img_sleeper_data;
    s_sleeper_image.size = (size_t)user_img_sleeper_size;
    s_sleeper_image.entry_offset = 0U;
    s_sleeper_image.name = "sleeper";
    return &s_sleeper_image;
}

#endif /* TEST_SCHED_IMAGES */

#ifdef TEST_FORK_IMAGES

extern const uint8_t user_img_forkdemo_data[];
extern const uint32_t user_img_forkdemo_size;
extern const uint8_t user_img_fork_stress_data[];
extern const uint32_t user_img_fork_stress_size;

static struct user_image s_forkdemo_image;
static struct user_image s_fork_stress_image;

const struct user_image *user_forkdemo_image(void)
{
    s_forkdemo_image.data = user_img_forkdemo_data;
    s_forkdemo_image.size = (size_t)user_img_forkdemo_size;
    s_forkdemo_image.entry_offset = 0U;
    s_forkdemo_image.name = "forkdemo";
    return &s_forkdemo_image;
}

const struct user_image *user_fork_stress_image(void)
{
    s_fork_stress_image.data = user_img_fork_stress_data;
    s_fork_stress_image.size = (size_t)user_img_fork_stress_size;
    s_fork_stress_image.entry_offset = 0U;
    s_fork_stress_image.name = "fork_stress";
    return &s_fork_stress_image;
}

#endif /* TEST_FORK_IMAGES */
