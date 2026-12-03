# Experiment 11 — Synchronization Kernel Core & User-Space Syscalls (Milestones 11a + 11b)

> **Status:** Kernel synchronization core (11a) and `int 0x80` user-space integration (11b) complete. Global handles are shared across Ring-3 processes without per-process ACLs until Phase B capability enforcement.

---

## 1. Shared Generic Wait Queue (`kernel/core/waitq.h`, `kernel/core/waitq.c`)

- **Shared infrastructure:** Both `kernel/ipc/ipc.c` and `kernel/sync/sync.c` use `struct kwaitq`, storing `{slot, pid}` identities up to `MAX_PROCS = 16U` entries (exceeding the `15` user PCB slots).
- **Safety & FIFO:** Duplicate `{slot, pid}` pushes are rejected (`false`), overflow beyond `MAX_PROCS` panics loudly (`PANIC("wait queue overflow")`), middle removals shift left preserving FIFO order, and `kwaitq_wake_one()` / `kwaitq_wake_all()` verify live `PCB_MAGIC`, `slot`, monotonic `pid`, `PROC_BLOCKED`, and `expected_reason` before transitioning `BLOCKED -> READY`.
- **Scheduler compliance:** Wait queues and `kernel/sync/` never mutate `p->state` directly or call `sched()`; all blocking enters `proc_block_current()` in `kernel/core/pcb.c` (`check-state-writes.sh`, `check-sched-rules.sh`), with `PROC_WAIT_MUTEX` (`5`) and `PROC_WAIT_SEM` (`6`) enforcing `wait_pid == 0` under invariant `I3`.

---

## 2. System Call ABI (`include/myos/syscall.h`, `kernel/syscall/syscall.c`)

All synchronization syscalls invoke `int 0x80` with syscall number in `EAX`, arguments in `EBX`/`ECX`/`EDX`, and return value (or `-errno`) in `EAX` (`SYS_MAX = 25`):

| Number | Constant | Arguments | Return / Error Codes |
|---:|---|---|---|
| 14 | `SYS_MUTEX_CREATE` | `EBX = uint32_t *handle_out` | `0` or `-EPERM`, `-EFAULT`, `-ENOMEM` |
| 15 | `SYS_MUTEX_DESTROY` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL`, `-EBUSY` |
| 16 | `SYS_MUTEX_LOCK` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL`, `-EDEADLK`, `-EOWNERDEAD` |
| 17 | `SYS_MUTEX_TRYLOCK` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL`, `-EDEADLK`, `-EBUSY`, `-EOWNERDEAD` |
| 18 | `SYS_MUTEX_UNLOCK` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL`, `-EOWNERDEAD` |
| 19 | `SYS_SEM_CREATE` | `EBX = uint32_t *handle_out`, `ECX = initial_count` | `0` or `-EPERM`, `-EFAULT`, `-EINVAL`, `-ENOMEM` |
| 20 | `SYS_SEM_DESTROY` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL`, `-EBUSY` |
| 21 | `SYS_SEM_WAIT` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL` |
| 22 | `SYS_SEM_TRYWAIT` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL`, `-EAGAIN` |
| 23 | `SYS_SEM_POST` | `EBX = uint32_t handle` | `0` or `-EPERM`, `-EINVAL`, `-EOVERFLOW` |
| 24 | `SYS_SYNC_TEST_OP` | `EBX = op`, `ECX = arg1`, `EDX = arg2` | `TEST_BUILD` only; production returns `-ENOSYS` |

Every synchronization handler validates non-null `ctx`, non-null `ctx->tf`, Ring-3 caller (`ctx->from_user`), non-zero caller `pid`, and `PROC_RUNNING` state. Create calls validate the 4-byte user output range with `uaccess_translate()` *before* slot allocation and call `sync_mutex_rollback()` / `sync_sem_rollback()` if `copy_to_user()` fails, advancing generation and leaking zero table slots.

---

## 3. User-Space Library (`user/include/myos.h`, `user/libmyos/syscall.c`)

`libmyos` exposes C wrappers (`mutex_create`, `mutex_destroy`, `mutex_lock`, `mutex_trylock`, `mutex_unlock`, `sem_create`, `sem_destroy`, `sem_wait`, `sem_trywait`, `sem_post`) plus matching `sys_mutex_*` / `sys_sem_*` aliases, all routed uniformly through `int 0x80`.

---

## 4. Opaque Handles, Blocking, Mutex & Semaphore Semantics

- **Opaque handles (`include/myos/sync.h`):** `SYNC_MAX_MUTEXES = 16U` and `SYNC_MAX_SEMS = 16U`, encoded as `[31:28]` type (`1`/`2`), `[27:8]` generation (`1..0xFFFFFU`), `[7:0]` slot (`0U = SYNC_INVALID_HANDLE`). Exhausting `SYNC_MAX_GEN` permanently retires the slot (`-ENOMEM` when exhausted).
- **Blocking & wakeup:** Contended `mutex_lock()` / `sem_wait()` enter `PROC_BLOCKED` via `proc_block_current()`, yielding on `swtch()` across per-process 8 KiB kernel stacks; when woken to `PROC_READY` and re-dispatched by `sched_pick_next()`, kernel execution resumes inside the `for (;;)` check loop and returns the status in `tf->eax` across `iret`.
- **Mutex handoff & owner death (`-EOWNERDEAD`):** `kmutex_unlock()` performs direct FIFO ownership handoff under `IF=0` with zero barging gap (`-EDEADLK` on recursion, `-EPERM` on non-owner). If an owner dies while `RUNNING` or post-handoff `READY`, `sync_on_proc_exit()` marks `m->poisoned = true`, clears lock/ownership, wakes blocked waiters into `m->pending`, and returns `-EOWNERDEAD` permanently until `mutex_destroy()` runs with empty queues (no silent reset/recovery API is provided).
- **Counting semaphores (`S1–S3` pending-reservation model):**
  - **S1:** `s->pending.len <= s->count`
  - **S2:** `(s->waiters.len > 0U) ==> (s->count == s->pending.len)`
  - **S3:** Newcomers in `trywait`/`wait` consume only when `s->count > s->pending.len`.
  - On exit/kill, removing a `READY` waiter from `s->pending` triggers `kwaitq_wake_one()` iff `was_pending && s->count > s->pending.len && s->waiters.len > 0U`, giving exact-once token redistribution.

---

## 5. `TEST_BUILD` Demonstration Infrastructure & QEMU Results

- **Syscall 24 (`SYS_SYNC_TEST_OP`, `TEST_BUILD` only):** Maintains a test-only shared `counter`, `active`/`max_active` semaphore concurrency gauge, and 32-entry FIFO log across ops `RESET`, `READ`, `WRITE`, `SEM_ENTER`, `SEM_LEAVE`, `LOG_PUSH`, `LOG_READ` without using kernel mutexes or semaphores internally. Completely omitted from production builds (where syscall 24 returns `-ENOSYS`).
- **Kernel cleanup hooks (`TEST_SYNC_CLEANUP` only):** Scoped scheduler hooks in `kernel/core/sched.c` terminate blocked mutex waiters, blocked semaphore waiters, or post-wake `PROC_READY` pending semaphore waiters (`USER_STATUS_WATCHDOG`) without exposing any user kill syscall.
- **Verified Ring-3 QEMU Results (`tests/boot/exp11.sh`):**
  - `exp11_syncdemo` (`27` processes): verified deterministic lost update (`< 20`), mutex protection (`== 20`), semaphore concurrency limit (`max_active == 2` across 4 workers), FIFO mutex handoff (`[1, 2, 3]`), error matrix (`-EINVAL`, `-EFAULT`, `-EBUSY`, `-EAGAIN`, `-EDEADLK`, `-EPERM`, `-EOVERFLOW`), owner-death poisoning (`-EOWNERDEAD`), timer-preempted token preservation (`12 == 12`), and deterministic semaphore/mutex anti-barging.
  - `exp11_synccleanup` (`10` processes): verified blocked mutex waiter death + slot reuse (`P1`), blocked semaphore waiter death + slot reuse + surviving waiter token consumption (`P2`), and `PROC_READY` pending waiter death + exact-once token redistribution (`P3`).

---

## 6. Production & Security Limitations

- **No per-process handle access control (Phase A limitation):** All valid mutex and semaphore handles reside in global kernel tables with **no per-process ACLs or capability enforcement**. Any Ring-3 process that knows or guesses a valid `{type, generation, slot}` handle can wait, post, lock, unlock, or destroy it. MyOS does **not** yet provide a complete capability security model for synchronization objects; per-process handle tables / capability ACLs belong to Phase B.
- **Fixed capacity & slot retirement:** Tables hold at most `16` mutexes and `16` semaphores concurrently; slots whose generation reaches `0xFFFFFU` retire permanently (`-ENOMEM`).
- **Uniprocessor `IF=0` concurrency:** Kernel mutual exclusion relies on uniprocessor interrupt masking (`ADR-022`); SMP/spinlocks are out of scope.
