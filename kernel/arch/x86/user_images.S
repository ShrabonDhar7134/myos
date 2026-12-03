/*
 * MyOS Embedded User-Mode Flat Binaries (.incbin)
 *
 * Production kernels embed ONLY the `hello` program.
 * TEST_USER_SUITE test kernels additionally embed the hostile test suite.
 */

.section .rodata

.macro EMBED_USER_IMG name, path
.global user_img_\name\()_data
.global user_img_\name\()_size
.align 4
user_img_\name\()_data:
    .incbin "\path"
.Luser_img_\name\()_end:
.align 4
user_img_\name\()_size:
    .long .Luser_img_\name\()_end - user_img_\name\()_data
.endm

#include "user_embed_prod.inc"

#ifdef TEST_USER_SUITE
#include "user_embed_suite.inc"
#endif

#ifdef TEST_FPU_SUITE
#include "user_embed_fpu.inc"
#endif

#ifdef TEST_SCHED_IMAGES
#include "user_embed_sched.inc"
#endif

#ifdef TEST_FORK_IMAGES
#include "user_embed_fork.inc"
#endif

#ifdef TEST_EXEC_IMAGES
#include "user_embed_exec.inc"
#endif

#ifdef TEST_WAIT_IMAGES
#include "user_embed_wait.inc"
#endif

#ifdef TEST_PREEMPT_IMAGES
#include "user_embed_preempt.inc"
#endif

#ifdef TEST_IPC_IMAGES
#include "user_embed_ipc.inc"
#endif

#ifdef TEST_SYNC_IMAGES
#include "user_embed_sync.inc"
#endif

#ifdef TEST_BANKER_IMAGES
#include "user_embed_banker.inc"
#endif

#ifdef TEST_PF_IMAGES
#include "user_embed_pf.inc"
#endif

.section .note.GNU-stack,"",@progbits
