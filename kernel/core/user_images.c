/*
 * MyOS Embedded User Program Image Table (Experiments 5b + 6)
 *
 * Production kernels expose only `hello` and `psdemo`. Hostile test images
 * exist ONLY when compiled with -DTEST_USER_SUITE.
 */

#include "user.h"
#include "kstring.h"
#include <myos/errno.h>
#include <stdbool.h>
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

#ifdef TEST_EXEC_IMAGES

extern const uint8_t user_img_execdemo_data[];
extern const uint32_t user_img_execdemo_size;
extern const uint8_t user_img_exec_target_data[];
extern const uint32_t user_img_exec_target_size;

static struct user_image s_execdemo_image;
static struct user_image s_exec_target_image;

const struct user_image *user_execdemo_image(void)
{
    s_execdemo_image.data = user_img_execdemo_data;
    s_execdemo_image.size = (size_t)user_img_execdemo_size;
    s_execdemo_image.entry_offset = 0U;
    s_execdemo_image.name = "execdemo";
    return &s_execdemo_image;
}

const struct user_image *user_exec_target_image(void)
{
    s_exec_target_image.data = user_img_exec_target_data;
    s_exec_target_image.size = (size_t)user_img_exec_target_size;
    s_exec_target_image.entry_offset = 0U;
    s_exec_target_image.name = "exec_target";
    return &s_exec_target_image;
}

#endif /* TEST_EXEC_IMAGES */

#ifdef TEST_WAIT_IMAGES

extern const uint8_t user_img_waitdemo_data[];
extern const uint32_t user_img_waitdemo_size;

static struct user_image s_waitdemo_image;

const struct user_image *user_waitdemo_image(void)
{
    s_waitdemo_image.data = user_img_waitdemo_data;
    s_waitdemo_image.size = (size_t)user_img_waitdemo_size;
    s_waitdemo_image.entry_offset = 0U;
    s_waitdemo_image.name = "waitdemo";
    return &s_waitdemo_image;
}

#endif /* TEST_WAIT_IMAGES */

#ifdef TEST_PREEMPT_IMAGES

extern const uint8_t user_img_preempt_worker_data[];
extern const uint32_t user_img_preempt_worker_size;
extern const uint8_t user_img_preempt_mix_data[];
extern const uint32_t user_img_preempt_mix_size;
extern const uint8_t user_img_preempt_hog_data[];
extern const uint32_t user_img_preempt_hog_size;

static struct user_image s_preempt_worker_image;
static struct user_image s_preempt_mix_image;
static struct user_image s_preempt_hog_image;

const struct user_image *user_preempt_worker_image(void)
{
    s_preempt_worker_image.data = user_img_preempt_worker_data;
    s_preempt_worker_image.size = (size_t)user_img_preempt_worker_size;
    s_preempt_worker_image.entry_offset = 0U;
    s_preempt_worker_image.name = "preempt_worker";
    return &s_preempt_worker_image;
}

const struct user_image *user_preempt_mix_image(void)
{
    s_preempt_mix_image.data = user_img_preempt_mix_data;
    s_preempt_mix_image.size = (size_t)user_img_preempt_mix_size;
    s_preempt_mix_image.entry_offset = 0U;
    s_preempt_mix_image.name = "preempt_mix";
    return &s_preempt_mix_image;
}

const struct user_image *user_preempt_hog_image(void)
{
    s_preempt_hog_image.data = user_img_preempt_hog_data;
    s_preempt_hog_image.size = (size_t)user_img_preempt_hog_size;
    s_preempt_hog_image.entry_offset = 0U;
    s_preempt_hog_image.name = "preempt_hog";
    return &s_preempt_hog_image;
}

#endif /* TEST_PREEMPT_IMAGES */

#ifdef TEST_IPC_IMAGES

extern const uint8_t user_img_ipcdemo_data[];
extern const uint32_t user_img_ipcdemo_size;
extern const uint8_t user_img_ipc_victim_data[];
extern const uint32_t user_img_ipc_victim_size;

static struct user_image s_ipcdemo_image;
static struct user_image s_ipc_victim_image;

const struct user_image *user_ipcdemo_image(void)
{
    s_ipcdemo_image.data = user_img_ipcdemo_data;
    s_ipcdemo_image.size = (size_t)user_img_ipcdemo_size;
    s_ipcdemo_image.entry_offset = 0U;
    s_ipcdemo_image.name = "ipcdemo";
    return &s_ipcdemo_image;
}

const struct user_image *user_ipc_victim_image(void)
{
    s_ipc_victim_image.data = user_img_ipc_victim_data;
    s_ipc_victim_image.size = (size_t)user_img_ipc_victim_size;
    s_ipc_victim_image.entry_offset = 0U;
    s_ipc_victim_image.name = "ipc_victim";
    return &s_ipc_victim_image;
}

#endif /* TEST_IPC_IMAGES */

#ifdef TEST_SYNC_IMAGES

extern const uint8_t user_img_syncdemo_data[];
extern const uint32_t user_img_syncdemo_size;
extern const uint8_t user_img_synccleanup_data[];
extern const uint32_t user_img_synccleanup_size;

static struct user_image s_syncdemo_image;
static struct user_image s_synccleanup_image;

const struct user_image *user_syncdemo_image(void)
{
    s_syncdemo_image.data = user_img_syncdemo_data;
    s_syncdemo_image.size = (size_t)user_img_syncdemo_size;
    s_syncdemo_image.entry_offset = 0U;
    s_syncdemo_image.name = "syncdemo";
    return &s_syncdemo_image;
}

const struct user_image *user_synccleanup_image(void)
{
    s_synccleanup_image.data = user_img_synccleanup_data;
    s_synccleanup_image.size = (size_t)user_img_synccleanup_size;
    s_synccleanup_image.entry_offset = 0U;
    s_synccleanup_image.name = "synccleanup";
    return &s_synccleanup_image;
}

#endif /* TEST_SYNC_IMAGES */

#ifdef TEST_BANKER_IMAGES

extern const uint8_t user_img_bankerdemo_data[];
extern const uint32_t user_img_bankerdemo_size;
extern const uint8_t user_img_bankercleanup_data[];
extern const uint32_t user_img_bankercleanup_size;

static struct user_image s_bankerdemo_image;
static struct user_image s_bankercleanup_image;

const struct user_image *user_bankerdemo_image(void)
{
    s_bankerdemo_image.data = user_img_bankerdemo_data;
    s_bankerdemo_image.size = (size_t)user_img_bankerdemo_size;
    s_bankerdemo_image.entry_offset = 0U;
    s_bankerdemo_image.name = "bankerdemo";
    return &s_bankerdemo_image;
}

const struct user_image *user_bankercleanup_image(void)
{
    s_bankercleanup_image.data = user_img_bankercleanup_data;
    s_bankercleanup_image.size = (size_t)user_img_bankercleanup_size;
    s_bankercleanup_image.entry_offset = 0U;
    s_bankercleanup_image.name = "bankercleanup";
    return &s_bankercleanup_image;
}

#endif /* TEST_BANKER_IMAGES */

#ifdef TEST_PF_IMAGES

extern const uint8_t user_img_pf_probe_data[];
extern const uint32_t user_img_pf_probe_size;

static struct user_image s_pf_probe_image;

const struct user_image *user_pf_probe_image(void)
{
    s_pf_probe_image.data = user_img_pf_probe_data;
    s_pf_probe_image.size = (size_t)user_img_pf_probe_size;
    s_pf_probe_image.entry_offset = 0U;
    s_pf_probe_image.name = "pf_probe";
    return &s_pf_probe_image;
}

#endif /* TEST_PF_IMAGES */

#ifdef TEST_BUILD
static const struct user_image *s_test_image_override = NULL;

void user_images_set_test_override(const struct user_image *img)
{
    s_test_image_override = img;
}
#endif

static bool image_name_matches(const char *a, const char *b)
{
    if ((a == NULL) || (b == NULL)) {
        return false;
    }
    const size_t la = kstrlen(a);
    const size_t lb = kstrlen(b);
    if ((la == 0U) || (la != lb)) {
        return false;
    }
    return kmemcmp((struct kmem_pair){.a = a, .b = b, .len = la}) == 0;
}

typedef const struct user_image *(*user_image_getter_t)(void);

static const struct user_image *user_image_lookup_raw(const char *name)
{
    static const user_image_getter_t s_builtin_getters[] = {
        user_hello_image,
        user_psdemo_image,
        user_statedemo_image,
#ifdef TEST_EXEC_IMAGES
        user_execdemo_image,
        user_exec_target_image,
#endif
#ifdef TEST_WAIT_IMAGES
        user_waitdemo_image,
#endif
#ifdef TEST_FORK_IMAGES
        user_forkdemo_image,
        user_fork_stress_image,
#endif
#ifdef TEST_SCHED_IMAGES
        user_yielder_image,
        user_sleeper_image,
#endif
#ifdef TEST_PREEMPT_IMAGES
        user_preempt_worker_image,
        user_preempt_mix_image,
        user_preempt_hog_image,
#endif
#ifdef TEST_IPC_IMAGES
        user_ipcdemo_image,
        user_ipc_victim_image,
#endif
#ifdef TEST_SYNC_IMAGES
        user_syncdemo_image,
        user_synccleanup_image,
#endif
#ifdef TEST_BANKER_IMAGES
        user_bankerdemo_image,
        user_bankercleanup_image,
#endif
#ifdef TEST_PF_IMAGES
        user_pf_probe_image,
#endif
    };

#ifdef TEST_BUILD
    if ((s_test_image_override != NULL) &&
        image_name_matches(s_test_image_override->name, name)) {
        return s_test_image_override;
    }
#endif

    const size_t n = sizeof(s_builtin_getters) / sizeof(s_builtin_getters[0]);
    for (size_t i = 0U; i < n; i++) {
        const struct user_image *const img = s_builtin_getters[i]();
        if ((img != NULL) && image_name_matches(img->name, name)) {
            return img;
        }
    }

#ifdef TEST_USER_SUITE
    size_t evil_count = 0U;
    const struct user_image *const evil = user_evil_images(&evil_count);
    for (size_t i = 0U; i < evil_count; i++) {
        if (image_name_matches(evil[i].name, name)) {
            return &evil[i];
        }
    }
#endif

    return NULL;
}

int32_t user_image_lookup(const char *name, const struct user_image **img_out)
{
    if (img_out != NULL) {
        *img_out = NULL;
    }
    if ((name == NULL) || (name[0] == '\0')) {
        return -EINVAL;
    }

    const struct user_image *const raw = user_image_lookup_raw(name);
    if (raw == NULL) {
        return -ENOENT;
    }
    if (!user_image_valid(raw)) {
        return -EINVAL;
    }
    if (img_out != NULL) {
        *img_out = raw;
    }
    return 0;
}

const struct user_image *user_image_find(const char *name)
{
    const struct user_image *img = NULL;
    if (user_image_lookup(name, &img) != 0) {
        return NULL;
    }
    return img;
}
