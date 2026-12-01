/*
 * MyOS Kernel User-Mode Execution & Context Interface (Experiment 5b)
 */

#ifndef MYOS_USER_H
#define MYOS_USER_H

#define USER_MAX_TICKS    50U

#define KCTX_OFF_EBX      0
#define KCTX_OFF_ESI      4
#define KCTX_OFF_EDI      8
#define KCTX_OFF_EBP      12
#define KCTX_OFF_ESP      16
#define KCTX_OFF_EIP      20
#define KCTX_OFF_EFLAGS   24
#define KCTX_SIZE         28

#ifndef __ASSEMBLER__

#include "core/pcb.h"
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

/*
 * Saved kernel context (setjmp-like frame) used by user_run() / user_exit():
 *   - Callee-saved GPRs (ebx, esi, edi, ebp), kernel ESP at usermode_enter_asm()
 *     entry (whose top of stack holds the return EIP to user_run()), explicit
 *     return EIP, and saved EFLAGS (to restore IF state on exit).
 */
struct kernel_ctx {
    uint32_t ebx;
    uint32_t esi;
    uint32_t edi;
    uint32_t ebp;
    uint32_t esp;
    uint32_t eip;
    uint32_t eflags;
};

_Static_assert(offsetof(struct kernel_ctx, ebx) == KCTX_OFF_EBX, "kctx.ebx");
_Static_assert(offsetof(struct kernel_ctx, esi) == KCTX_OFF_ESI, "kctx.esi");
_Static_assert(offsetof(struct kernel_ctx, edi) == KCTX_OFF_EDI, "kctx.edi");
_Static_assert(offsetof(struct kernel_ctx, ebp) == KCTX_OFF_EBP, "kctx.ebp");
_Static_assert(offsetof(struct kernel_ctx, esp) == KCTX_OFF_ESP, "kctx.esp");
_Static_assert(offsetof(struct kernel_ctx, eip) == KCTX_OFF_EIP, "kctx.eip");
_Static_assert(offsetof(struct kernel_ctx, eflags) == KCTX_OFF_EFLAGS, "kctx.eflags");
_Static_assert(sizeof(struct kernel_ctx) == KCTX_SIZE, "struct kernel_ctx size");

extern struct kernel_ctx g_kernel_ctx;
extern volatile uint32_t g_user_deadline;
extern volatile bool g_user_running;

int user_run(const struct user_image *img);
#ifdef TEST_USER_SUITE
int user_run_keep_zombie(const struct user_image *img, struct pcb **pcb_out);
#endif
__attribute__((noreturn)) void user_exit(int status);
bool user_is_running(void);
uint32_t user_deadline(void);

const struct user_image *user_hello_image(void);
const struct user_image *user_psdemo_image(void);
#ifdef TEST_USER_SUITE
const struct user_image *user_evil_images(size_t *count_out);
#endif

int usermode_enter_asm(uint32_t entry_eip, uint32_t user_esp);
__attribute__((noreturn)) void usermode_return_asm(int status);

#endif /* __ASSEMBLER__ */

#endif /* MYOS_USER_H */
