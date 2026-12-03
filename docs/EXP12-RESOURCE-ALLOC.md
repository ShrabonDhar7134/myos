# Experiment 12 — Resource Allocation Safety via Banker's Algorithm (`exp12-resource-alloc`)

> **Status:** Kernel Banker subsystem (`kernel/resource/banker.[ch]`), `int 0x80` syscalls (`25..29`), `libmyos` wrappers, host ASan/UBSan unit tests (`test_banker`), and Ring-3 QEMU verification (`exp12_bankerdemo`, `exp12_bankercleanup`) complete.

---

## 1. Theory & Resource Model

Dijkstra's **Banker's Algorithm** is a deadlock-avoidance policy that evaluates every resource request before committing it: a grant is permitted only if there exists at least one execution sequence (**safe sequence**) in which all currently registered processes can eventually obtain their declared maximum needs and release all held resources.

MyOS models `BANKER_NUM_RESOURCES = 3` abstract resource classes (`R0`, `R1`, `R2`) shared across up to `15` user processes (PCB slots `1..15` in `proc_table[MAX_PROCS]`; kernel slot `0` / PID `0` never participates). The initial system capacity is configured as:

$$
\text{Total} = [6, 4, 4]
$$

### State Vectors and Matrices

| Symbol | Dimensions | Meaning |
|---|---|---|
| `Total[3]` | `1 × 3` | Total system units of each resource class `R0, R1, R2` |
| `Available[3]` | `1 × 3` | Currently unallocated units available for immediate grant |
| `Max[16][3]` | `N × 3` | Immutable per-slot maximum claim declared at registration |
| `Allocation[16][3]` | `N × 3` | Units currently held by each registered process |
| `Need[16][3]` | `N × 3` | Remaining possible request per slot (`Max[i][r] - Allocation[i][r]`) |

### Mandatory Invariants

1. `Allocation[i][r] <= Max[i][r]` for every slot `i` and resource `r`.
2. `Need[i][r] == Max[i][r] - Allocation[i][r]` (no underflow; checked with `ksafe_sub_u32()`).
3. `Available[r] + sum_{i=1..15} Allocation[i][r] == Total[r]` (resource conservation; checked with `ksafe_add_u32()`).
4. Unregistered slots have `pid == 0`, `req_state == BANKER_REQ_NONE`, and all-zero `Max`, `Allocation`, `Need`, and `pending_req`.
5. Kernel slot `0` (`pid == 0`) never registers, requests, releases, or participates in safety checks.
6. Every registered entry and every queued waiter is bound to its exact `(slot, pid)` pair.

---

## 2. Safety Algorithm (`banker_is_safe_locked`)

The safety checker is strictly non-mutating and operates on stack-local `work[3]` and `finish[16]` arrays inside an `IF=0` critical section:

1. Initialize `work[r] = Available[r]` for `r = 0..2`.
2. Set `finish[0] = true`, and for `i = 1..15` set `finish[i] = !procs[i].registered` (unregistered processes are treated as already finished).
3. Scan `i = 1..15` for an unfinished registered slot whose `Need[i][r] <= work[r]` for all `r = 0..2`.
4. If found, add `Allocation[i][r]` to `work[r]` (using `ksafe_add_u32()`), set `finish[i] = true`, append `procs[i].pid` to the optional diagnostic safe sequence, and repeat from step 3.
5. When no further progress is possible, return `true` (safe) iff `finish[i] == true` for every slot `i = 1..15`; otherwise return `false` (unsafe).

---

## 3. Request Transaction, Rollback, and Release Semantics

### Request Validation (`banker_request`)

1. **Invalid arguments / caller:** Ring-0 or PID `0` returns `-EPERM`; unknown flags (`flags & ~BANKER_FLAG_BLOCK`) or wrong vector count (`!= 3`) or unregistered caller return `-EINVAL`; bad user pointer returns `-EFAULT`.
2. **Exceeds Need (`req[r] > Need[slot][r]`):** Immediately rejected with `-EINVAL`, even when `BANKER_FLAG_BLOCK` is set (never blocks).
3. **Zero request (`[0, 0, 0]`):** Succeeds immediately (`0`) for any registered caller, even when `Available == [0, 0, 0]`.
4. **Exceeds Available (`req[r] > Available[r]`):**
   - Without `BANKER_FLAG_BLOCK`: returns `-EAGAIN`.
   - With `BANKER_FLAG_BLOCK`: queues the kernel-copied request and blocks in `PROC_WAIT_BANKER`.
5. **Speculative Allocation & Exact Rollback:**
   - Subtracts `req` from `Available`, adds `req` to `Allocation[slot]`, and subtracts `req` from `Need[slot]`.
   - Invokes `banker_is_safe_locked()`.
   - If safe: commits the allocation and returns `0`.
   - If unsafe: restores `Available`, `Allocation[slot]`, and `Need[slot]` to their exact pre-request values:
     - Without `BANKER_FLAG_BLOCK`: returns `-EDEADLK`.
     - With `BANKER_FLAG_BLOCK`: queues the kernel-copied request and blocks in `PROC_WAIT_BANKER`.

### Release (`banker_release`)

Every component `rel[r]` is validated against `Allocation[slot][r]` **before** any matrix element is modified. If any `rel[r] > Allocation[slot][r]`, the entire release fails with `-EINVAL` with zero partial release. Otherwise `Allocation[slot]` decreases, `Need[slot]` and `Available` increase atomically, conservation invariants are verified, and selective FIFO waiter retry runs.

---

## 4. Blocking, Pre-Grant, and Selective FIFO Retry

Blocked Banker waiters use the shared generic `struct kwaitq` (`kernel/core/waitq.[ch]`) storing `{slot, pid}` pairs and transition through `proc_block_current(self, PROC_WAIT_BANKER, 0)` in `kernel/core/pcb.c`.

To avoid both lost-state user pointers and double-allocation upon wakeup:

- Each `struct banker_proc` stores a kernel-owned `pending_req[3]`, `pending_pid`, and an explicit three-state `enum banker_req_state`:
  - `BANKER_REQ_NONE` (0): no active blocked request.
  - `BANKER_REQ_WAITING` (1): queued in `s_banker.waiters` awaiting resources.
  - `BANKER_REQ_GRANTED` (2): pre-granted inside `banker_retry_waiters_locked()` and woken to `PROC_READY`, awaiting syscall return.
- **Selective FIFO retry (`banker_retry_waiters_locked`):** On `banker_release()`, process exit/kill, or successful `exec()`, the manager walks `s_banker.waiters` from index `0` (`IF=0`):
  1. Discards any stale waiter whose `(slot, pid)` no longer matches a live `PROC_BLOCKED` (`PROC_WAIT_BANKER`) registered PCB.
  2. Skips (leaving queued) requests that exceed current `Available` or fail the speculative safety check.
  3. For the oldest eligible safe request: commits the allocation immediately, sets `req_state = BANKER_REQ_GRANTED`, removes `{slot, pid}` from `s_banker.waiters`, wakes the process via `proc_apply_event(p, PROC_EV_WAKE)`, and **continues scanning subsequent waiters against the newly reduced `Available`**.
- **Critical wakeup rule:** When the woken process resumes inside `banker_request_locked()`, it detects `req_state == BANKER_REQ_GRANTED && pending_pid == caller_pid`, clears `pending_req` / `req_state`, and returns `0` without allocating a second time. If a `PROC_READY` pre-granted process is killed before returning to user mode, `banker_on_proc_exit()` reclaims its entire `Allocation` (including the pre-granted units) exactly once.

---

## 5. Process Lifecycle Integration

- **Registration (`SYS_RES_REGISTER`):** Explicit, immutable maximum claim (`Max[r] <= Total[r]`; `sum(Max)` across processes may exceed `Total`). A second registration by the same process returns `-EBUSY`.
- **Fork (`proc_fork_impl`):** A forked child begins completely unregistered (`registered == false`, zero `Max`, `Allocation`, `Need`) and must register its own claims independently.
- **Exec (`proc_exec_impl`):** Only *after* `proc_load_user_image()` succeeds, `banker_on_proc_exec(cur->slot, cur->pid)` releases any held allocation, removes any pending request, clears registration, and retries waiting processes. If `exec()` fails, original Banker state is preserved.
- **Exit / Termination (`proc_apply_event_one`):** Transitions to `PROC_ZOMBIE` and `PROC_UNUSED` both invoke `banker_on_proc_exit(slot, pid)`. Cleanup validates `(slot, pid)`, removes pending queue entries, reclaims `Allocation` to `Available`, clears per-slot Banker state, retries eligible waiters, and is idempotent if invoked more than once.

---

## 6. System Call ABI & `libmyos` Wrappers

Defined in `<myos/syscall.h>` and `<myos/resource.h>`, wrapped in `user/include/myos.h` / `user/libmyos/syscall.c`:

| Number | Constant | Signature | Error Codes |
|---:|---|---|---|
| 25 | `SYS_RES_REGISTER` | `int res_register(const uint32_t *max_vec, size_t count)` | `-EPERM`, `-EINVAL`, `-EFAULT`, `-EBUSY` |
| 26 | `SYS_RES_REQUEST` | `int res_request(const uint32_t *req_vec, size_t count, uint32_t flags)` | `-EPERM`, `-EINVAL`, `-EFAULT`, `-EAGAIN`, `-EDEADLK`, `-EBUSY` |
| 27 | `SYS_RES_RELEASE` | `int res_release(const uint32_t *rel_vec, size_t count)` | `-EPERM`, `-EINVAL`, `-EFAULT` |
| 28 | `SYS_RES_QUERY` | `int res_query(struct banker_query *out, size_t buf_len)` | `-EPERM`, `-EINVAL`, `-EFAULT` |
| 29 | `SYS_RES_TEST_OP` | `TEST_BUILD` snapshot / reset / phase op | `-ENOSYS` in production; `-EPERM`, `-EINVAL`, `-EFAULT`, `-EBUSY` in `TEST_BUILD` |

`SYS_RES_QUERY` returns `struct banker_query` (`68` bytes): `pid`, `registered`, global `total[3]`, global `available[3]`, and **only** the caller's own `max[3]`, `allocation[3]`, and `need[3]` (preserving privacy of other processes).

---

## 7. Three-Process Numerical Demonstration (`Total = [6, 4, 4]`)

Executed in Ring 3 by `user/tests/bankerdemo.c`:

### Initial State

| Process | Max | Allocation | Need |
|---|---|---|---|
| `P0` | `[4, 3, 2]` | `[1, 1, 0]` | `[3, 2, 2]` |
| `P1` | `[3, 2, 2]` | `[2, 0, 1]` | `[1, 2, 1]` |
| `P2` | `[5, 1, 3]` | `[2, 1, 1]` | `[3, 0, 2]` |

- `Available = [6,4,4] - ([1,1,0] + [2,0,1] + [2,1,1]) = [1, 2, 2]`.
- Initial safe sequence: `<P1, P2, P0>` (`P1` finishes -> `Work=[3,2,3]` -> `P2` finishes -> `Work=[5,3,4]` -> `P0` finishes -> `Work=[6,4,4]`).

### Demonstrated Cases

1. **Case 1 (Safe request):** `P1` requests `[1, 0, 1]` -> **granted** (`0`). `Available` becomes `[0, 2, 1]`, `Allocation[P1] = [3, 0, 2]`, `Need[P1] = [0, 2, 0]` (safe).
2. **Case 2 (Unsafe request + rollback):** `P0` requests `[0, 1, 1]` (non-blocking). Speculatively `Available = [0, 1, 0]`, which satisfies none of `Need[P0]=[3,1,1]`, `Need[P1]=[0,2,0]`, `Need[P2]=[3,0,2]` -> **rejected with `-EDEADLK`** and all matrices rolled back byte-for-byte.
3. **Case 3 (Exceeds Need):** `P2` requests `[0, 1, 0]` (`> Need[P2][1] == 0`) -> **rejected with `-EINVAL`**.
4. **Case 4 (Exceeds Available):** `P2` requests `[1, 0, 0]` (`> Available[0] == 0`) -> **rejected with `-EAGAIN`**.
5. **Case 5 (Blocking & pre-grant):**
   - `P0` requests `[0, 1, 1]` with `BANKER_FLAG_BLOCK` -> blocks in `PROC_WAIT_BANKER`.
   - `P1` requests remaining Need `[0, 2, 0]` (`0`, `Allocation[P1]=[3,2,2]`, `Available=[0,0,1]`), then releases `[3, 2, 2]`.
   - `Available` rises to `[3, 2, 3]`, triggering `banker_retry_waiters_locked()`, which **pre-grants `P0`'s `[0, 1, 1]`** (`Available=[3,1,2]`, `Allocation[P0]=[1,2,1]`, `Need[P0]=[3,1,1]`) and wakes `P0`.
   - `P0` resumes without double-allocation. Because `P1` remains registered (`Allocation=[0,0,0]`, `Need=[3,2,2]`), all three processes remain in the safe sequence (`<P0, P2, P1>` / `<P0, P1, P2>`).

---

## 8. Verification Evidence

- **Host ASan + UBSan unit suite (`tests/unit/test_banker.c`, `test_syscall_table.c`, `test_procstate.c`):** Covers initial safe/unsafe states, safe sequences, exact rollback, Need/Available/zero/partial/full/over-release, 15-process registration limits, double registration, unregistered callers, PID/slot identity, slot reuse, exit/exec/fork lifecycle hooks, blocked-waiter kill, pre-grant kill before Ring-3 return, no double allocation, smaller-behind-larger queueing, FIFO ordering, `UINT32_MAX` overflow/underflow checks, syscall argument/pointer validation, and production `-ENOSYS` for `SYS_RES_TEST_OP`.
- **QEMU Ring-3 tests (`tests/boot/exp12.sh`):**
  - `exp12_bankerdemo`: Executes the 3-process `[6,4,4]` scenario end-to-end across Cases 1..5, verifies rollback, query privacy, pre-grant without double allocation, and full cleanup on exit.
  - `exp12_bankercleanup`: Verifies `#DE` fault crash while holding `[6,4,4]` unblocks waiting process, `fork()` child isolation, failed/successful `exec()` behavior, blocked-waiter kill + PCB slot reuse without stale wakeups or double return, and pre-granted `PROC_READY` waiter kill with exact-once reclaim.

---

## 9. Limitations

- **Scope limited to three abstract resources (`R0..R2`):** This subsystem enforces deadlock avoidance *only* for explicit Banker allocations via `SYS_RES_*`. It does **not** track or prevent deadlocks involving unrelated kernel mutexes, semaphores, IPC channels, `waitpid()`, or other blocking primitives.
- **Potential starvation of large requests:** Selective FIFO retry allows smaller safe requests queued behind an unsafe or unavailable larger request to proceed immediately. Under a continuous stream of smaller requests, a larger blocked request can experience starvation (explicitly documented; absolute starvation freedom is not claimed).
- **Single-CPU `IF=0` exclusion (`ADR-022`):** Assumes uniprocessor interrupt masking; SMP support would require spinlock synchronization.
- **Static resource capacity:** `Total = [6, 4, 4]` is fixed at initialization without dynamic hardware discovery or per-process capability ACLs (`Phase B`).
