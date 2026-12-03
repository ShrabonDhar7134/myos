/*
 * MyOS Process Control Block (PCB), Process Table & State Machine (Experiments 6 + 7)
 */

#ifndef MYOS_CORE_PCB_H
#define MYOS_CORE_PCB_H

#include "core/procevent.h"
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_PROCS       16U
#define KSTACK_SIZE     8192U
#define PCB_MAGIC       0x50434230U     /* "PCB0" */
#define KSTACK_CANARY   0x4B53544BU     /* "KSTK" */
#define CAP_NONE        0U
#define PROC_NO_IDX     (-1)
#define PROC_TRACE_CAP  32U

enum proc_wait_reason {
    PROC_WAIT_NONE           = 0U,
    PROC_WAIT_SLEEP          = 1U,
    PROC_WAIT_CHILD          = 2U,
    PROC_WAIT_CHILD_RESERVED = PROC_WAIT_CHILD,
    PROC_WAIT_IPC_SEND       = 3U,
    PROC_WAIT_IPC_RECV       = 4U,
    PROC_WAIT_MUTEX          = 5U,
    PROC_WAIT_SEM            = 6U,
    PROC_WAIT_BANKER         = 7U
};

/*
 * Per-process address-space descriptor (segmented 1 MiB slot until Exp 13 paging).
 */
struct aspace {
    uint32_t base;              /* Physical base of user segment (Exp 6/13) */
    uint32_t size;              /* Segment/address-space size in bytes (Exp 6/13) */
    uint32_t entry_offset;      /* Initial user EIP offset within segment (Exp 6/8) */
    uint32_t initial_user_esp;  /* Initial ring-3 stack pointer offset (Exp 6/8) */
};

struct cpu_ctx;

/*
 * Kernel-private Process Control Block (one per process slot in proc_table).
 */
struct pcb {
    uint32_t magic;             /* PCB_MAGIC while live, 0 when free; detects corruption (Exp 6+) */
    uint32_t pid;               /* Monotonic unique Process ID, never reused (Exp 6+) */
    uint32_t ppid;              /* Parent Process ID for hierarchy & getppid (Exp 6/8/10) */
    uint32_t state;             /* enum proc_state stored as u32; lifecycle state (Exp 6/7+) */
    char     name[PROC_NAME_LEN]; /* NUL-padded process name for diagnostics/ps (Exp 6+) */
    int32_t  exit_status;       /* Encoded exit/fault status for reaping & wait (Exp 6/8/10) */
    uint32_t caps;              /* Capability bitmask (CAP_NONE=0; enforced in Phase B) */
    uint32_t slot;              /* Index [0..MAX_PROCS-1] in proc_table (Exp 6+) */
    struct aspace aspace;       /* Process memory window / page-dir info (Exp 6/13) */
    struct cpu_ctx *ctx;        /* Saved kernel context pointer on kstack (Exp 8a+) */
    uintptr_t kstack_base;      /* Lowest address of kernel stack; holds KSTACK_CANARY (Exp 6+) */
    uintptr_t kstack_top;       /* Top of kernel stack loaded into TSS.esp0 (Exp 6+) */
    uint32_t created_tick;      /* PIT tick counter when proc_alloc() created PCB (Exp 6+) */
    uint32_t cpu_ticks;         /* PIT ticks accrued while RUNNING; accounting & watchdog (Exp 6/7/9) */
    uint32_t priority;          /* Scheduling priority, default 0 (reserved for Exp 9) */
    uint32_t time_slice;        /* Remaining scheduler quantum, default 0 (reserved for Exp 9) */
    uint32_t wake_tick;         /* PIT tick deadline when wait_reason == PROC_WAIT_SLEEP (Exp 7+) */
    uint32_t wait_reason;       /* enum proc_wait_reason stored as u32 (Exp 7+) */
    int32_t  wait_pid;          /* Target child PID while blocked in wait (reserved for Exp 8/10) */
    int32_t  parent;            /* Slot index of parent PCB, -1 if none (Exp 6/8/10) */
    int32_t  first_child;       /* Slot index of first child PCB, -1 if none (Exp 6/8/10) */
    int32_t  next_sibling;      /* Slot index of next sibling PCB, -1 if none (Exp 6/8/10) */
};

struct proc_trace_entry {
    uint32_t seq;               /* Global 1-based monotonic transition sequence number */
    uint32_t pid;               /* PID of transitioning process */
    uint32_t from;              /* Source enum proc_state */
    uint32_t to;                /* Destination enum proc_state */
    uint32_t event;             /* Triggering enum proc_event */
};

_Static_assert(offsetof(struct pcb, state) == 12, "pcb.state offset");
_Static_assert(offsetof(struct pcb, aspace) == 44, "pcb.aspace offset");
#if defined(__i386__)
_Static_assert(offsetof(struct pcb, ctx) == 60, "pcb.ctx offset on i386");
_Static_assert(offsetof(struct pcb, kstack_base) == 64, "pcb.kstack_base offset on i386");
_Static_assert(sizeof(struct pcb) == 112, "struct pcb must be 112 bytes on i386");
_Static_assert(offsetof(struct pcb, wake_tick) == 88, "pcb.wake_tick offset on i386");
_Static_assert(offsetof(struct pcb, wait_reason) == 92, "pcb.wait_reason offset on i386");
_Static_assert(offsetof(struct pcb, wait_pid) == 96, "pcb.wait_pid offset on i386");
#endif
_Static_assert(sizeof(struct proc_trace_entry) == 20, "struct proc_trace_entry must be 20 bytes");

void proc_init(void);
struct pcb *proc_alloc(const char *name, uint32_t ppid);
void proc_set_name(struct pcb *p, const char *name);
void proc_free(struct pcb *p);
void proc_wait_block(struct pcb *p, int32_t target_pid);
void proc_ipc_block(struct pcb *p, enum proc_wait_reason reason);
void proc_block_current(struct pcb *p, enum proc_wait_reason reason, int32_t wait_pid);
__attribute__((noreturn)) void proc_exit_current(int status);

int proc_apply_event(struct pcb *p, enum proc_event ev);
void proc_check_invariants(void);
void proc_wake_expired(void);

struct pcb *proc_find(uint32_t pid);
struct pcb *proc_current(void);
void proc_set_current(struct pcb *p);
const struct pcb *proc_table_raw(void);
struct pcb *proc_slot(uint32_t slot);
uint32_t proc_user_base(const struct pcb *p);
void proc_check_canary(const struct pcb *p);
void proc_account_tick(void);

void proc_fill_info(const struct pcb *p, struct proc_info *out);
void proc_dump(void);

void proc_trace_dump_pid(uint32_t pid);
uint32_t proc_trace_count(void);

uint32_t proc_created_count(void);
uint32_t proc_next_pid(void);

#ifdef TEST_BUILD
void proc_test_force_state(struct pcb *p, enum proc_state state);
void proc_test_set_next_pid(uint32_t next_pid);
#endif

#endif /* MYOS_CORE_PCB_H */
