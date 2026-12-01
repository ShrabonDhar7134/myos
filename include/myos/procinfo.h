/*
 * MyOS Shared Process Information Structure (ABI v1)
 *
 * Exposed to userland via sys_procinfo(pid, buf, len). Contains only sanitized
 * user-visible metadata; kernel addresses, stack pointers, and magic values
 * are never exposed.
 * Included as <myos/procinfo.h> by both kernel and userland (ADR-005 / ADR-006).
 */

#ifndef MYOS_PROCINFO_H
#define MYOS_PROCINFO_H

#include <stddef.h>
#include <stdint.h>

#define PROC_NAME_LEN 16U

struct proc_info {
    uint32_t pid;
    uint32_t ppid;
    uint32_t state;
    uint32_t reserved0;
    uint32_t cpu_ticks;
    uint32_t created_tick;
    char     name[PROC_NAME_LEN];
};

_Static_assert(sizeof(struct proc_info) == 40, "struct proc_info must be 40 bytes");
_Static_assert(offsetof(struct proc_info, pid) == 0, "proc_info.pid offset");
_Static_assert(offsetof(struct proc_info, ppid) == 4, "proc_info.ppid offset");
_Static_assert(offsetof(struct proc_info, state) == 8, "proc_info.state offset");
_Static_assert(offsetof(struct proc_info, reserved0) == 12, "proc_info.reserved0 offset");
_Static_assert(offsetof(struct proc_info, cpu_ticks) == 16, "proc_info.cpu_ticks offset");
_Static_assert(offsetof(struct proc_info, created_tick) == 20, "proc_info.created_tick offset");
_Static_assert(offsetof(struct proc_info, name) == 24, "proc_info.name offset");

#endif /* MYOS_PROCINFO_H */
