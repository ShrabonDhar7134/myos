# Experiment 7: Process State Machine, Invariants, and `sys_sleep` / `sys_yield`

## Lab Requirement
> "Experiment 7. Process State Machine: Build the Process State Machine for the processes of MyOS."

Experiment 7 replaces Experiment 6's unconstrained `proc_set_state()` mutator with an enforced, **table-driven Process State Machine** (`next_state[6][10]` in `kernel/core/pcb.c`, events in `kernel/core/procevent.h`), post-transition **invariants (`I1..I6`)**, a **32-entry transition trace ring buffer**, a **single-writer lint check** (`scripts/check-state-writes.sh`), real `BLOCKED`/`READY` transitions through `sys_sleep` and `sys_yield`, and a **CPU-time watchdog** (ADR-019) that charges only `RUNNING` user ticks rather than wall-clock time.

---

## 1. Why a Process Has States

Without explicit process states, a kernel cannot tell whether a `struct pcb` slot is free, still being constructed, ready to execute, currently executing on the CPU, waiting for an external event (like a timer tick or child exit), or finished and awaiting parent cleanup. Explicit states separate three distinct concerns:

1. **Ownership & Lifetime**: Distinguishing `UNUSED` (zeroed free slot) from `NEW` (partially constructed PCB, unsafe to run) and `ZOMBIE` (exited/killed, waiting for `REAP`, cannot be scheduled again).
2. **CPU vs. Waiting Separation**: Distinguishing `READY` (runnable, waiting only for the CPU) from `BLOCKED` (not runnable until `WAKE` arrives, so a scheduler never wastes CPU cycles dispatching it).
3. **Fault & Watchdog Safety**: Allowing the kernel to charge CPU time *only* while `RUNNING`, reject illegal operations (`REAP` on a `RUNNING` process, `WAKE` on a `NEW` process), and verify invariants after every transition.

---

## 2. State Diagram

```
                        ALLOC                    ADMIT
  +--------+  (proc_alloc)  +-----+  (copied)  +-------+
  | UNUSED | -------------> | NEW | ---------> | READY |
  +--------+                +-----+            +-------+
     ^  ^                      |                |  ^  |
     |  |        ABORT         |                |  |  | KILL
     |  +----------------------+       DISPATCH |  |  +-----------+
     |        (setup fail)                      v  | PREEMPT      |
     |                                        +---------+         |
     |                                        | RUNNING |         |
     |                                        +---------+         |
     |                                         |   |   |          |
     |                                   BLOCK |   |   | EXIT/    |
     |                                         v   |   | KILL     |
     |                                  +---------+|   |          |
     |          REAP                    | BLOCKED ||   v          v
     +--------------------------------- +---------+| +--------+   |
               (proc_free)                 |   |   +-| ZOMBIE |<--+
                                      WAKE |   |     +--------+
                                           |   | KILL     ^
                                           v   +----------+
                                        (READY)
```

Every transition arrow is triggered by an explicit `enum proc_event` (`kernel/core/procevent.h`), never by writing a raw state number.

---

## 3. Exact Meaning of Each State in MyOS

| State | Value | Meaning in MyOS (Experiment 7) |
|-------|-------|--------------------------------|
| `PROC_UNUSED` | `0` | Free `proc_table[1..15]` slot; `magic == 0` and all 112 PCB bytes are `0` (`I5`). |
| `PROC_NEW` | `1` | Allocated by `proc_alloc()` (`ALLOC`) while `user_run()` copies and validates the binary image; not yet runnable. Fails cleanly to `UNUSED` via `ABORT` if setup fails. |
| `PROC_READY` | `2` | Image is loaded (`ADMIT`), or process was woken from `BLOCKED` (`WAKE`), or preempted/yielded (`PREEMPT`); eligible to be dispatched onto the CPU. |
| `PROC_RUNNING` | `3` | Currently executing on the CPU. Kernel PID `0` stays `RUNNING` permanently per ADR-017/ADR-018; at most one user process (`pid >= 1`) may be `RUNNING` (`I1`), and when one is, `proc_current()` points to it (`I2`). |
| `PROC_BLOCKED` | `4` | Suspended waiting for an event (`wait_reason != PROC_WAIT_NONE`, e.g., `PROC_WAIT_SLEEP` with non-zero `wake_tick` per `I3`). In Experiment 7, `sys_sleep()` idles inside its own kernel stack until IRQ0 fires `WAKE`. |
| `PROC_ZOMBIE` | `5` | Terminated normally (`EXIT`, status `< 0x100`) or killed by fault/watchdog (`KILL`, status `>= 0x100`), holding `exit_status` until reaped via `proc_free()` (`REAP`). Never `proc_current()` (`I4`). |

---

## 4. Specification Transition Table (`next_state[6][10]`)

Implemented as `static const int32_t s_next_state[PROC_STATE_COUNT][PROC_EVENT_COUNT]` in `kernel/core/pcb.c`, where `-1` marks every illegal `(state, event)` pair:

| State \ Event | `ALLOC` (0) | `ADMIT` (1) | `DISPATCH` (2) | `PREEMPT` (3) | `BLOCK` (4) | `WAKE` (5) | `EXIT` (6) | `KILL` (7) | `REAP` (8) | `ABORT` (9) |
|---------------|-------------|-------------|----------------|---------------|-------------|------------|------------|------------|------------|-------------|
| `UNUSED` (0) | **`NEW`** | -1 | -1 | -1 | -1 | -1 | -1 | -1 | -1 | -1 |
| `NEW` (1) | -1 | **`READY`** | -1 | -1 | -1 | -1 | -1 | -1 | -1 | **`UNUSED`** |
| `READY` (2) | -1 | -1 | **`RUNNING`** | -1 | -1 | -1 | -1 | **`ZOMBIE`** | -1 | -1 |
| `RUNNING` (3) | -1 | -1 | -1 | **`READY`** | **`BLOCKED`** | -1 | **`ZOMBIE`** | **`ZOMBIE`** | -1 | -1 |
| `BLOCKED` (4) | -1 | -1 | -1 | -1 | -1 | **`READY`** | -1 | **`ZOMBIE`** | -1 | -1 |
| `ZOMBIE` (5) | -1 | -1 | -1 | -1 | -1 | -1 | -1 | -1 | **`UNUSED`** | -1 |

Only **12** out of **60** pairs are legal. All **48** remaining pairs trigger:
```c
PANIC("illegal event %s in state %s (pid %u)", ...);
```

---

## 5. Why Table-Driven and Why Events Rather Than Raw States

- **Why table-driven rather than scattered `if`s**:
  1. **Single source of truth**: All 60 `(state, event)` cells are visible in one 6x10 matrix, directly auditable against the specification.
  2. **O(1) uniform dispatch**: `s_next_state[from][ev]` has no nested `if/else if` branches to drift out of sync as states or events grow.
  3. **Exhaustive testability**: `tests/unit/test_procstate.c` loops over all 60 combinations and checks every legal and illegal outcome against an independent table.
- **Why events rather than raw states**:
  - Passing a raw target state (e.g., `proc_set_state(p, PROC_READY)`) hides *why* the transition happened (`ADMIT`, `PREEMPT`, or `WAKE`) and lets callers skip intermediate states (`NEW -> ZOMBIE`, `ZOMBIE -> RUNNING`).
  - Passing an event (`PROC_EV_EXIT` vs `PROC_EV_KILL`, `PROC_EV_REAP` vs `PROC_EV_ABORT`) encodes intent in the trace log and lets the state machine reject invalid preconditions (`WAKE` in `NEW`, `REAP` in `RUNNING`).

---

## 6. The "Only One Writer" Rule and Static Lint Enforcement

Per **ADR-018**, `proc_apply_event()` in `kernel/core/pcb.c` is the **only** production code permitted to mutate `p->state` (aside from boot-time `proc_init()` setting PID `0`, `kmemset()` zeroing a reaped PCB to `PROC_UNUSED`, and `#ifdef TEST_BUILD` `proc_test_force_state()` used exclusively by `test_procstate` and `exp07_invariant`).

`scripts/check-state-writes.sh` (invoked on every `make lint`) scans `kernel/`, `include/`, `user/`, and `boot/` (excluding `kernel/core/pcb.c` and `tests/unit/`) for any assignment (`->state =`, `.state =`, `+=`, `++`, etc.) and fails the build immediately if a bypass is introduced.

---

## 7. Invariants `I1..I6` and the Bugs They Catch

`proc_check_invariants()` runs after **every** legal state transition and halts the kernel (`PANIC`) on any violation. Per **ADR-018**, kernel PID `0` stays permanently `PROC_RUNNING` (`parent == -1`) and is excluded from `I1..I6` except where explicitly named (`I2` and `I6`).

| Invariant | Exact Rule | Bug It Catches |
|-----------|------------|----------------|
| **I1** | At most one process with `pid >= 1` is `PROC_RUNNING`. | Two user processes marked `RUNNING` simultaneously (e.g., forgetting `PREEMPT`/`BLOCK` before dispatching another process). |
| **I2** | If a `pid >= 1` process is `RUNNING`, `proc_current()` is that process; otherwise `proc_current()` is the kernel (`pid 0`). | `s_current_slot` out of sync with `state` — e.g., IRQ0 tick accounting charging a `BLOCKED` process or kernel running under a user `pid`. |
| **I3** | A `BLOCKED` process has `wait_reason != PROC_WAIT_NONE` and, for `PROC_WAIT_SLEEP`, `wake_tick != 0`; a non-`BLOCKED` process has `wait_reason == PROC_WAIT_NONE`. | Blocking without setting a wake deadline (stuck forever), or waking/killing without clearing `wait_reason`/`wake_tick` (stale wakeups later). |
| **I4** | A `ZOMBIE` is never `proc_current()`. | Forgetting to switch `proc_current()` back to kernel PID `0` on `EXIT`/`KILL`, causing ticks/syscalls to access a dying PCB. |
| **I5** | `UNUSED` slots have `magic == 0` and a completely zeroed PCB. | Use-after-free or partial cleanup leaving stale `pid`, `caps`, `wake_tick`, or `PCB_MAGIC` in a freed slot. |
| **I6** | The `parent` index of every live `pid >= 1` process refers to a live process (`state != PROC_UNUSED`, `magic == PCB_MAGIC`). | Reaping a parent without reparenting its children (`reparent_children_to_kernel`), leaving dangling parent slot indices. |

---

## 8. `sys_sleep`, `sys_yield`, and Nested Interrupts Without a Scheduler

### How `sys_sleep` and `sys_yield` Work (ADR-020)

Experiment 7 has no multi-process scheduler (`switch_to()` arrives in Experiment 9), yet `sys_sleep(ticks)` and `sys_yield()` exercise real `BLOCKED`, `READY`, and `RUNNING` transitions:

- **`sys_yield()`**:
  1. Rejects ring-0 callers (`!ctx->from_user`) with `-EPERM`.
  2. Applies `PROC_EV_PREEMPT` (`RUNNING -> READY`, `proc_current()` temporarily reverts to kernel PID `0`).
  3. Immediately applies `PROC_EV_DISPATCH` (`READY -> RUNNING`) because there is only one runnable user process (`Experiment 9` replaces this immediate re-dispatch with `schedule()`).
- **`sys_sleep(ticks)`**:
  1. Rejects ring-0 callers with `-EPERM` and `ticks > MAX_SLEEP_TICKS` (`1000`) with `-EINVAL`.
  2. `ticks == 0` delegates directly to `sys_yield()` and returns `0`.
  3. Otherwise sets `wait_reason = PROC_WAIT_SLEEP`, `wake_tick = now + ticks` (clamping exact `0` wrap to `1` so `I3` sentinel `0` never false-triggers), and applies `PROC_EV_BLOCK` (`RUNNING -> BLOCKED`).
  4. Loops on the process's **own 8 KiB kernel stack**:
     ```c
     while (p->state == (uint32_t)PROC_BLOCKED) {
         hal_irq_enable();
         hal_wait_for_interrupt();
         __asm__ volatile("" : : : "memory");
     }
     hal_irq_disable();
     ```
  5. When PIT IRQ0 fires, `pit_irq_handler()` calls `proc_wake_expired()`, which scans `BLOCKED`/`SLEEP` PCBs and applies `PROC_EV_WAKE` (`BLOCKED -> READY`) once `ticks_after(now, p->wake_tick) || (now == p->wake_tick)` (wrap-safe across `0xFFFFFFFF -> 0`).
  6. The `while` loop exits, interrupts are disabled (`hal_irq_disable()`), `PROC_EV_DISPATCH` transitions `READY -> RUNNING`, and `sys_sleep` returns `0` via `iret`.

### Nested Interrupt on the Same Kernel Stack

```
  proc_kstacks[slot] (8 KiB, high -> low)
  +----------------------------------------------------------+ <- kstack_top (TSS.esp0)
  | Ring-3 syscall frame: SS=0x23, USERESP, EFLAGS(IF=1),    |
  |                       CS=0x1B, EIP, err=0, vec=0x80,     |  76 bytes (ring 3 -> 0)
  |                       pushal, ds/es/fs/gs                |
  +----------------------------------------------------------+
  | syscall_dispatch() -> sys_sleep_handler() locals & hlt   |
  +----------------------------------------------------------+
  | Nested IRQ0 frame: EFLAGS(IF=1), CS=0x08, EIP(hlt+...),  |  68 bytes (ring 0 -> 0;
  |                    err=0, vec=0x20, pushal, ds/es/fs/gs  |  NO TSS.esp0 switch!)
  +----------------------------------------------------------+
  | isr_dispatch() -> pit_irq_handler() -> proc_wake_expired |
  +----------------------------------------------------------+ <- $esp during wake
```

Because `sys_sleep_handler()` executes `sti; hlt` while already at **ring 0 (`CPL=0`)**, PIT IRQ0 does **not** reload `TSS.esp0` (which would have overwritten the sleeping syscall frame!). Instead, the x86 CPU pushes the 3-dword ring-0 frame (`EFLAGS`, `CS=0x08`, `EIP`) directly onto the same `proc_kstacks[slot]` below `sys_sleep_handler()`, runs `proc_wake_expired()`, sends EOI, and `iret`s back into `sys_sleep_handler()`.

**Why `hal_irq_disable()` is mandatory before returning**: `int $0x80` entered via an Interrupt Gate (`IF=0`), so `isr_common_stub`'s epilogue (`popl %gs..popal; addl $8, %esp; iret`) expects `IF=0` until `iret` atomically pops ring-3 `EFLAGS` (`IF=1`). Leaving `IF=1` after the sleep loop could let an IRQ interrupt `PROC_EV_DISPATCH` or trapframe restoration mid-unwind.

### What Changes in Experiment 8a / Experiment 9 (Scheduler)

> **Update (Experiment 8a)**: `ADR-020` was superseded by `ADR-021`, `ADR-022`, and `ADR-023` in [EXP08A-SCHEDULER-CORE](EXP08A-SCHEDULER-CORE.md). `sys_sleep()` and `sys_yield()` now call `sched()` -> `swtch(&p->ctx, g_sched_ctx)`, allowing other `READY` processes to run cooperatively while a caller sleeps, while `sched_run()` runs the single `sti; hlt; cli` idle loop on kernel PID `0`. Timer-driven preemption arrives in Experiment 9.

---

## 9. CPU-Time Watchdog vs. Wall-Clock Deadline (ADR-019)

In Experiment 5b/6, `pit_irq_handler()` killed any user process once wall-clock `g_ticks > g_user_deadline` (`start + 50`). That rule has a fatal bug once `sys_sleep()` exists: `statedemo` sleeps for `60` ticks (`> USER_MAX_TICKS = 50`), so a wall-clock watchdog would kill `statedemo` while it was asleep using ~0 CPU ticks!

Experiment 7 removes `g_user_deadline` and updates the accounting/watchdog rule:
- `proc_account_tick()` increments `cur->cpu_ticks++` **only** when `(cur->pid != 0U) && (cur->state == PROC_RUNNING)`.
- Time spent `BLOCKED` (while `proc_current()` is PID `0`) is never charged to the sleeping process.
- `pit_irq_handler()` kills with `user_exit(USER_STATUS_WATCHDOG)` (`0x200`) only when `user_is_running() && ((tf->cs & 3U) == 3U) && (cur->pid != 0U) && (cur->state == PROC_RUNNING) && (cur->cpu_ticks > USER_MAX_TICKS)`.
- Thus `statedemo` (`sys_sleep(60)`) finishes with `cpu_ticks == 0` (`< 50`) across `60+` wall-clock ticks, while `evil_loop` (`jmp .` at ring 3) accumulates 51 `RUNNING` ticks and is still killed (`status=0x200`).

---

## 10. Trace Ring Buffer and Sequence Number Derivation

`s_trace_ring[32]` (`struct proc_trace_entry`, 20 bytes each: `seq, pid, from, to, event`) records every transition in a circular buffer with a global 1-based monotonic `seq`:
- `proc_trace_count()` returns the number of entries currently stored (`0..32`).
- `proc_trace_dump_pid(pid)` walks oldest-to-newest and prints only entries matching `pid` in exact format:
  `"#%u pid=%u %s -> %s (%s)\n"`

### Derivation of `kmain()` Sequence Numbers (`statedemo` = PID 3)

1. `proc_init()` sets up kernel PID `0` directly (`ADR-018` exemption; 0 trace entries).
2. `hello` (PID `1`) runs `user_run()`: `ALLOC` (`#1`), `ADMIT` (`#2`), `DISPATCH` (`#3`), `EXIT` (`#4`), `REAP` (`#5`) -> **5 transitions**.
3. `psdemo` (PID `2`) runs `user_run()`: `ALLOC` (`#6`), `ADMIT` (`#7`), `DISPATCH` (`#8`), `EXIT` (`#9`), `REAP` (`#10`) -> **5 transitions**.
4. `statedemo` (PID `3`) runs `user_run()`, calls `sys_sleep(60)` and `sys_yield()`, and exits -> **10 transitions (`#11..#20`)**:
   - `#11 pid=3 UNUSED -> NEW (ALLOC)`
   - `#12 pid=3 NEW -> READY (ADMIT)`
   - `#13 pid=3 READY -> RUNNING (DISPATCH)`
   - `#14 pid=3 RUNNING -> BLOCKED (BLOCK)`
   - `#15 pid=3 BLOCKED -> READY (WAKE)`
   - `#16 pid=3 READY -> RUNNING (DISPATCH)`
   - `#17 pid=3 RUNNING -> READY (PREEMPT)`
   - `#18 pid=3 READY -> RUNNING (DISPATCH)`
   - `#19 pid=3 RUNNING -> ZOMBIE (EXIT)`
   - `#20 pid=3 ZOMBIE -> UNUSED (REAP)`

---

## 11. Comparison With Linux and xv6 Process States

| Concept | MyOS (`enum proc_state`) | xv6 (`enum procstate`) | Linux (`task_struct->__state`) |
|---------|--------------------------|------------------------|--------------------------------|
| Empty slot | `PROC_UNUSED` | `UNUSED` | (freed to slab cache) |
| Under construction | `PROC_NEW` | `EMBRYO` / `USED` | `TASK_NEW` |
| Runnable (queued) | `PROC_READY` | `RUNNABLE` | `TASK_RUNNING` (on runqueue) |
| Executing on CPU | `PROC_RUNNING` | `RUNNING` | `TASK_RUNNING` (current on CPU) |
| Waiting (interruptible/sleep) | `PROC_BLOCKED` | `SLEEPING` | `TASK_INTERRUPTIBLE` (`S`) / `TASK_UNINTERRUPTIBLE` (`D`) |
| Stopped / traced | (none yet) | (none) | `TASK_STOPPED` / `TASK_TRACED` (`T`) |
| Exited awaiting wait | `PROC_ZOMBIE` | `ZOMBIE` | `EXIT_ZOMBIE` (`Z`) |

Notice a classic difference: Linux combines `READY` and `RUNNING` under one `TASK_RUNNING` flag (distinguished by whether the task is currently on a CPU vs. sitting in the CFS runqueue), whereas MyOS and xv6 give `READY`/`RUNNABLE` and `RUNNING` distinct enum values so single-CPU `I1`/`I2` invariants can verify at most one user process is `RUNNING`.

---

## 12. Threat Model Additions (Experiment 7)

- **Mitigated / Added**:
  - **Enforced state-machine integrity**: Only 12 legal `(state, event)` transitions exist; any illegal transition or invariant `I1..I6` corruption immediately halts the kernel (`PANIC`) before corrupted scheduler/PCB state can execute.
  - **Single-writer static guarantee**: `scripts/check-state-writes.sh` prevents future drivers or syscalls from mutating `->state` directly.
  - **Sleep argument & kernel-blocking bounds**: `sys_sleep(ticks)` caps `ticks <= MAX_SLEEP_TICKS` (`1000`, `-EINVAL` above) and rejects ring-0 callers (`-EPERM` for both `sys_sleep` and `sys_yield`).
  - **Accurate CPU-time DoS accounting**: `BLOCKED` sleep ticks no longer count toward `cpu_ticks` (preventing false watchdog kills), while infinite CPU loops (`evil_loop`) still terminate at `51` CPU ticks (`0x200`).
- **Remaining / Future**:
  - **Unprivileged sleep-hold DoS (Exp 9)**: While `sys_sleep(1000)` is bounded to 10 s, without multi-process scheduling no other user process runs during that sleep. Experiment 9 removes this by switching to another `READY` process on `BLOCK`.
  - **Wait-based zombie reaping & fork bounds (Exp 8)**, **kernel stack guard pages & `#DF` TSS (Exp 13)**, and **capability-gated `sys_procinfo` (Phase B)**.

---

## 13. `TEST_*` Compile-Time Blocks Inventory

| Macro | Location | Purpose |
|-------|----------|---------|
| `TEST_BUILD` | `boot/*.S`, `kernel/arch/x86/entry.S`, `kernel/arch/hal.h`, `kernel/arch/x86/hal.c`, `kernel/core/pcb.h`, `kernel/core/pcb.c`, `kernel/core/main.c`, `kernel/core/panic.c`, `kernel/core/exception.c` | Enables `ktest_exit` (`0x10->33`, `0x11->35`) and `proc_test_force_state()`; absent from production `build/kernel.elf`. |
| `CONFIG_BOOT_SELFTESTS` | `kernel/include/config.h`, `kernel/core/main.c` | ADR-015 Phase A self-test switch (`1` in dev, `0` in Phase B). |
| `TEST_USER_SUITE` | `kernel/arch/x86/user_images.S`, `kernel/core/user_images.c`, `kernel/include/user.h`, `kernel/core/user.c`, `kernel/core/main.c` | Embeds all 12 hostile programs (`evil_cli..evil_sleep`) and enables `user_run_keep_zombie()`. |
| `TEST_PCB_SLOTS` | `kernel/core/main.c` | Keeps process A `ZOMBIE` in slot 1 while running B in slot 2 (`exp06_suite`, `exp07_suite`). |
| `TEST_STATE_TRACE` | `kernel/core/main.c` | Dumps state traces for `evil_cli` (PID 4) and `evil_loop` (PID 12) in `exp07_suite` proving `KILL -> REAP`. |
| `TEST_ILLEGAL_TRANSITION` | `kernel/core/main.c` | Allocates a `NEW` process and applies `PROC_EV_WAKE`, verifying `"illegal event WAKE in state NEW (pid 4)"` (`exp07_illegal`). |
| `TEST_BREAK_INVARIANT` | `kernel/core/main.c` | Forces two user PCBs `PROC_RUNNING` via `proc_test_force_state()` and verifies `I1` panic (`exp07_invariant`). |
| `TEST_REAP_RUNNING` | `kernel/core/main.c` | Calls `proc_free()` on a `RUNNING` process and verifies `"illegal event REAP in state RUNNING (pid 4)"` (`exp07_reap_running`). |
| `TEST_KSTACK_SMASH` | `kernel/core/main.c` | Corrupts `kstack_base` canary and calls `proc_free()` (`exp06_kstack`). |
| `TEST_TRIGGER_NMI` | `kernel/core/main.c` | Triggers ring-0 `int $2` (`exp06_nmi`). |
| `TEST_PANIC`, `TEST_TRIGGER_DIVZERO`, `TEST_TRIGGER_GP` | `kernel/core/main.c` | Exp 4b/5a panic and ring-0 exception hooks. |
| `TEST_POISON_RAM`, `TEST_BAD_BOOT_MAGIC`, `TEST_STOP_AFTER_PM`, `TEST_DISABLE_A20`, `TEST_FORCE_NO_E820`, `TEST_FORCE_A20_FAIL`, `TEST_FORCE_DISK_ERROR` | `boot/stage2.S`, `boot/boot.inc` | Exp 3/4a/4b bootloader test hooks. |

---

## 14. Bugs Found and Fixed During Experiment 7

1. **`Invalid range end` in `scripts/check-state-writes.sh` ERE character class**: Placing `\-` between `+` and `*` inside `[+\-*/%&|^]` caused GNU `grep -E` to parse `+` (ASCII 43) to `*` (ASCII 42) as a descending character range. Moved `-` to the end of the bracket expression (`[+*/%&|^-]`).
2. **GCC `-Werror=clobbered` in `tests/unit/test_procstate.c`**: Using `EXPECT_PANIC` (`setjmp`) directly inside `for (s) for (ev)` triggered `-Wclobbered` on loop variables `s` and `ev` at `-O1`. Extracted `check_single_transition(s, ev, exp)` so `setjmp` sits in a leaf helper.
3. **`wake_tick == 0` wrap boundary vs. `I3` sentinel**: Because `I3` checks `wake_tick != 0` for `PROC_WAIT_SLEEP` (`0` means unset), a 32-bit wrap where `now + ticks == 0` would trip `I3`. Clamped `wake == 0U` to `1U` in `sys_sleep_handler()` so `wake_tick` is never `0`.
4. **Compiler loop-hoisting guard in `sys_sleep_handler()`**: Added a compiler memory barrier (`__asm__ volatile("" : : : "memory")`) inside `while (p->state == (uint32_t)PROC_BLOCKED)` so `-O2` always reloads `p->state` after `hal_wait_for_interrupt()` wakes from IRQ0.

---

## 15. Viva Study Q&A (15 Questions)

1. **Why does MyOS represent transitions as `next_state[6][10]` indexed by `(state, event)` instead of `if/else` chains?**
   A single `6 x 10` matrix makes all 12 legal and 48 illegal transitions explicit in one place, executes in O(1), and can be exhaustively verified across all 60 combinations in `test_procstate`.
2. **Why do callers pass `enum proc_event` (`ALLOC`, `ADMIT`, `DISPATCH`, ...) instead of a target `enum proc_state`?**
   Multiple events can share a target state (`ADMIT`, `PREEMPT`, and `WAKE` all enter `READY`; `EXIT` and `KILL` both enter `ZOMBIE`). Events record *why* a transition occurred and allow the table to reject illegal source states (e.g., `WAKE` from `NEW`).
3. **What enforces the "only one writer of `->state`" rule?**
   `proc_set_state()` was deleted, leaving `proc_apply_event()` as the sole state-machine writer, and `scripts/check-state-writes.sh` fails `make lint` if any file outside `kernel/core/pcb.c` (and `tests/unit/`) assigns to `->state` or `.state`.
4. **Why is kernel PID 0 exempted from `proc_apply_event()` and most of `I1..I6`?**
   Per ADR-017/ADR-018, slot `0` (`"kernel"`) stays permanently `PROC_RUNNING` with `parent = -1`. Exempting it allows `I1` to enforce "at most one `pid >= 1` `RUNNING`" and `I2` to fall back to PID `0` whenever no user process is `RUNNING` (such as during `BLOCKED` sleep).
5. **What happens if someone calls `proc_free()` on a `RUNNING` process?**
   `proc_free()` maps `NEW` to `PROC_EV_ABORT` and everything else to `PROC_EV_REAP`, then delegates to `proc_apply_event()`. Since `next_state[RUNNING][REAP] == -1`, it halts with `PANIC("illegal event REAP in state RUNNING (pid %u)")`.
6. **When is `PROC_EV_ABORT` used instead of `PROC_EV_REAP`?**
   `ABORT` (`NEW -> UNUSED`) is used when process setup fails before `ADMIT` (e.g., image copy error in `user_run()`), so the process never ran and never became `ZOMBIE`. `REAP` (`ZOMBIE -> UNUSED`) frees a terminated process after `EXIT` or `KILL`.
7. **What bug does Invariant `I2` catch?**
   `I2` catches `s_current_slot` drifting out of sync with `p->state` — for example, forgetting to switch `proc_current()` back to kernel PID `0` when a user process enters `BLOCKED` or `ZOMBIE`, which would cause IRQ0 ticks to charge a non-running process.
8. **What bug does Invariant `I3` catch, and why does `BLOCKED -> READY` / `BLOCKED -> ZOMBIE` clear `wait_reason`?**
   `I3` guarantees `BLOCKED` processes always have a valid `wait_reason` (and non-zero `wake_tick` for `SLEEP`), and non-`BLOCKED` processes always have `wait_reason == NONE`. Clearing `wait_reason` and `wake_tick` inside `proc_apply_event()` on leaving `BLOCKED` prevents stale wakeup metadata from persisting.
9. **How does `sys_sleep(60)` survive the 50-tick watchdog limit?**
   Under ADR-019, `proc_account_tick()` increments `cpu_ticks` only when `cur->pid != 0 && cur->state == PROC_RUNNING`. While PID `3` is `BLOCKED` inside `sys_sleep(60)`, `proc_current()` is PID `0`, so PID `3`'s `cpu_ticks` stays `0` (`< 50`) even though `60+` wall-clock ticks pass.
10. **What bug did the Experiment 5b/6 wall-clock watchdog (`g_user_deadline`) have?**
    It compared `g_ticks` against `start_tick + 50`, which measured elapsed wall time instead of CPU time and would have killed any process that slept for more than `50` ticks.
11. **Why does PIT IRQ0 NOT overwrite the sleeping syscall's stack when interrupting `hlt` inside `sys_sleep()`?**
    Because `sys_sleep()` is already running at `CPL=0`, x86 hardware performs an intra-privilege interrupt (no `TSS.esp0` reload) and pushes only `EFLAGS`, `CS=0x08`, `EIP` onto the current `proc_kstacks[slot]` right below the syscall trapframe (`CS=0x1B`).
12. **Why must `sys_sleep()` call `hal_irq_disable()` after its `while (BLOCKED)` loop?**
    `int $0x80` uses an Interrupt Gate (`IF=0`), so `PROC_EV_DISPATCH` and `isr_common_stub`'s trapframe pop expect interrupts off until `iret` atomically restores ring-3 `EFLAGS` (`IF=1`).
13. **What does `sys_sleep(0)` do, and why are `sys_sleep` and `sys_yield` forbidden from ring 0?**
    `sys_sleep(0)` behaves like `sys_yield()` (`PREEMPT -> DISPATCH`) and returns `0`. Ring-0 calls return `-EPERM` because kernel PID `0` must remain `RUNNING` permanently and cannot block or yield.
14. **How does `proc_wake_expired()` handle 32-bit `g_ticks` wraparound (`0xFFFFFFFF -> 0`)?**
    It uses `(ticks_after(now, p->wake_tick) || (now == p->wake_tick))` where `ticks_after` computes `(int32_t)(now - deadline) > 0`, which remains exact across `0xFFFFFFFF` wraparound for intervals `< 2^31` ticks.
15. **How does the state-transition trace ring buffer work when more than 32 transitions occur?**
    `s_trace_ring[32]` overwrites the oldest slot modulo `32` (`s_trace_write_idx = (s_trace_write_idx + 1) % 32`) while `s_trace_next_seq` keeps incrementing monotonically, so `proc_trace_dump_pid()` always prints the newest `<= 32` matching entries in oldest-to-newest order.
