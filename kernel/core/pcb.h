/*
 * MyOS Process Control Block (PCB) & Process Table Interface (Experiment 6)
 */

#ifndef MYOS_CORE_PCB_H
#define MYOS_CORE_PCB_H

#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <stdbool.h>
#include <stdint.h>

#define MAX_PROCS       16U
#define KSTACK_SIZE     8192U
#define PCB_MAGIC       0x50434230U     /* "PCB0" */
#define KSTACK_CANARY   0x4B53544BU     /* "KSTK" */
#define CAP_NONE        0U
#define PROC_NO_IDX     (-1)

/*
 * Per-process address-space descriptor (segmented 1 MiB slot until Exp 13 paging).
 */
struct aspace {
    uint32_t base;              /* Physical base of user segment (Exp 6/13) */
    uint32_t size;              /* Segment/address-space size in bytes (Exp 6/13) */
    uint32_t entry_offset;      /* Initial user EIP offset within segment (Exp 6/8) */
    uint32_t initial_user_esp;  /* Initial ring-3 stack pointer offset (Exp 6/8) */
};

/*
 * Saved kernel-mode CPU context for software context switching (Exp 9).
 */
struct cpu_ctx {
    uint32_t esp;               /* Saved kernel ESP across context switch (Exp 9) */
};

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
    struct cpu_ctx cpu_ctx;     /* Saved kernel context for scheduler switch (Exp 9) */
    uintptr_t kstack_base;      /* Lowest address of kernel stack; holds KSTACK_CANARY (Exp 6+) */
    uintptr_t kstack_top;       /* Top of kernel stack loaded into TSS.esp0 (Exp 6+) */
    uint32_t created_tick;      /* PIT tick counter when proc_alloc() created PCB (Exp 6+) */
    uint32_t cpu_ticks;         /* PIT ticks accrued while current; accounting & watchdog (Exp 6/9) */
    uint32_t priority;          /* Scheduling priority, default 0 (reserved for Exp 9) */
    uint32_t time_slice;        /* Remaining scheduler quantum, default 0 (reserved for Exp 9) */
    int32_t  wait_pid;          /* Target child PID while blocked in wait (reserved for Exp 7/10) */
    int32_t  parent;            /* Slot index of parent PCB, -1 if none (Exp 6/8/10) */
    int32_t  first_child;       /* Slot index of first child PCB, -1 if none (Exp 6/8/10) */
    int32_t  next_sibling;      /* Slot index of next sibling PCB, -1 if none (Exp 6/8/10) */
};

void proc_init(void);
struct pcb *proc_alloc(const char *name, uint32_t ppid);
void proc_free(struct pcb *p);

struct pcb *proc_find(uint32_t pid);
struct pcb *proc_current(void);
void proc_set_current(struct pcb *p);
void proc_set_state(struct pcb *p, enum proc_state state);
uint32_t proc_user_base(const struct pcb *p);
void proc_check_canary(const struct pcb *p);
void proc_account_tick(void);

void proc_fill_info(const struct pcb *p, struct proc_info *out);
void proc_dump(void);

uint32_t proc_created_count(void);
uint32_t proc_next_pid(void);

#endif /* MYOS_CORE_PCB_H */
