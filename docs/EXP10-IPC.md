# Experiment 10 — IPC Kernel Core & Syscall Integration (Milestones 10a + 10b)

> **Status:** Milestone 10a (kernel core) and Milestone 10b (`SYS_IPC_SEND = 12`, `SYS_IPC_RECV = 13`, `syscall4()`, `libmyos` user wrappers, and QEMU tests) implemented. Dynamic channel lifecycle and capability/permission enforcement remain deferred.

---

## 1. Fixed 32-Byte Message Structure (`include/myos/ipc.h`)

```c
struct ipc_msg {
    uint32_t sender_pid;
    uint16_t len;
    uint16_t flags;
    uint8_t  data[24];
};
```

- Verified at compile time via `_Static_assert`: total size `32` bytes, `sender_pid` at `0`, `len` at `4`, `flags` at `6`, naturally aligned `data[24]` at `8`.
- **Kernel-assigned identity:** `ipc_send_ex()` unconditionally sets `sender_pid` from `proc_current()->pid`; user input can never spoof another PID.
- **Bounds & zeroing:** `len` must satisfy `0 <= len <= IPC_MAX_PAYLOAD (24U)` (`-EINVAL` otherwise). Unused payload bytes `[len..24)` are deterministically zeroed in the staged packet, and consumed ring slots are zeroed on dequeue.
- **Flags:** Operation flags allow only `IPC_FLAG_NONE (0U)` and `IPC_FLAG_NONBLOCK (1U)`; `struct ipc_msg.flags` allows only `IPC_MSG_FLAGS_NONE (0U)` in 10a. Unsupported flag bits return `-EINVAL`.

---

## 2. Channel & Ring-Buffer Design (`kernel/ipc/ipc.h`, `kernel/ipc/ipc.c`)

- **Single shared channel (`port 0`):** Milestone 10a statically pre-initializes one global shared channel (`IPC_DEFAULT_PORT = 0U`, `IPC_MAX_CHANNELS = 1U`) at kernel boot (`ipc_init()`). Invalid ports return `-ENOENT`. No dynamic allocation is used.
- **Packet-slot ring buffer:** Holds `IPC_RING_CAP = 16U` fixed `struct ipc_msg` slots indexed by `head`, `tail`, and explicit `count` (`0..16`), eliminating empty/full ambiguity and wrapping modulo `IPC_RING_CAP` in FIFO order.
- **Synchronization:** Channel checks, staging insertion, dequeue/wake, wait-queue edits, and `proc_ipc_block()` execute under `hal_irq_save()` / `hal_irq_restore()` (`IF=0`, uniprocessor model per `ADR-022`). `volatile` is never used for synchronization.

---

## 3. Blocking, Staging, Receive, and Zero-Length Semantics

- **Zero-length messages (`len == 0`):** Permitted. `stage_ipc_message()` does **not** dereference `user_data` or call `copy_from_user()` (which rejects `NULL`) when `len == 0`, while still validating `port`, caller privilege, `op_flags`, and `msg_flags`.
- **Pre-block staging:** When `len > 0`, `ipc_send_ex()` copies the payload via `copy_from_user()` into a 32-byte `struct ipc_msg` on the sender's exclusively owned 8 KiB kernel stack *before* blocking. Unchecked user pointers are never kept across `sched()`.
- **Nonblocking mode (`IPC_FLAG_NONBLOCK`):** Full send and empty receive return `-EAGAIN` immediately without blocking.
- **Copy-before-consume receive (`ipc_recv()`):** Upfront validation checks `dst_size == sizeof(struct ipc_msg)` (`-EINVAL`) and `uaccess_translate()` (`-EFAULT`). When dequeuing, `copy_to_user()` writes to user memory **before** advancing `head` or decrementing `count`, so a failed copy preserves the queued packet intact.

---

## 4. Wait Queues, Identity Validation, and Exit Cleanup

- Bounded FIFO `struct ipc_wait_queue` arrays (`MAX_PROCS = 16U` capacity for up to `15` user processes) store `(slot, pid)` pairs for `send_q` (`PROC_WAIT_IPC_SEND`) and `recv_q` (`PROC_WAIT_IPC_RECV`). Duplicate `(slot, pid)` insertion is rejected.
- Before waking a queued waiter, `ipc_waitq_wake_one()` verifies that `slot` is a live user PCB (`PCB_MAGIC`, matching `slot`, matching monotonic `pid`, `PROC_BLOCKED`, and expected `wait_reason`). Stale entries are discarded cleanly.
- `proc_apply_event_one()` invokes `ipc_on_proc_exit(slot, pid)` whenever a PCB enters `PROC_ZOMBIE` or `PROC_UNUSED`, purging exited/killed processes from all IPC wait queues without disturbing parent/child links or zombie reaping.

---

## 5. System Call & Userland ABI (Milestone 10b)

- **Syscall numbers (`<myos/syscall.h>`):**
  - `SYS_IPC_SEND = 12U`: `sys_ipc_send(uint32_t port, const void *data, size_t len, uint32_t flags)`
  - `SYS_IPC_RECV = 13U`: `sys_ipc_recv(uint32_t port, struct ipc_msg *message, size_t message_size, uint32_t flags)`
  - `SYS_MAX = 14U`
- **Register mapping (`syscall4` via `int 0x80`):**
  - `EAX`: syscall number (`12` or `13`), return value (`0` or negative `-errno`)
  - `EBX`: `port` (`arg[0]`)
  - `ECX`: user buffer pointer `data` / `message` (`arg[1]`)
  - `EDX`: byte length `len` / `message_size` (`arg[2]`)
  - `ESI`: operation flags `flags` (`arg[3]`)
- **User API naming (`user/include/myos.h`):** Exposed as `sys_ipc_send()` and `sys_ipc_recv()` to match every existing `sys_*` wrapper in `libmyos` and avoid symbol collisions with kernel-internal `ipc_send()` / `ipc_recv()` across shared `-I` include paths.
- **Privilege check:** Both syscall handlers validate `ctx->from_user`, non-kernel `pid > 0`, and `PROC_RUNNING` (`-EPERM` from kernel/ring 0), then bind `caller_uspace(ctx)` into `ipc_send()` / `ipc_recv()`.

---

## 6. Known Limitations

- **Fairness limitation:** Waking the FIFO head waiter moves it to `PROC_READY`, but another runnable process scheduled first may consume the freed slot/message before the woken process resumes. Callers loop and recheck (`for (;;)`), reblocking cleanly if needed; strict FIFO turn-passing and starvation freedom are not guaranteed.
- **Scope:** Single global channel (`IPC_DEFAULT_PORT = 0U`), fixed `IPC_RING_CAP = 16U`, max payload `IPC_MAX_PAYLOAD = 24U`. Dynamic channel creation/destruction (`-EPIPE`), capabilities, and per-process permissions remain deferred.
