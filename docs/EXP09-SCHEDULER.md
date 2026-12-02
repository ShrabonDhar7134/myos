# Experiment 9: Timer-Driven Preemptive Round-Robin Scheduler

## Goal
Extend the Experiment 8a/8b cooperative scheduler (`sched_run()` / `sched()` / `swtch()`) with **timer-driven Ring-3 preemption** so CPU-bound user processes share the CPU fairly without calling `yield()`, while preserving kernel `IF=0` simplicity (`ADR-022`), exact single PIC EOI ordering, and the per-process CPU watchdog (`ADR-019`).

---

## 1. Architecture: Deferred Interrupt-Return Preemption (`ADR-025`)

Switching processes directly from inside `pit_irq_handler()` is unsafe under `dispatch_hardware_irq()` because PIC EOI is sent **after** the IRQ handler returns, and PID `0` (`idle sti; hlt`) must never call `sched()`. Experiment 9 separates **accounting/request** from **switching**:

1. **PIT IRQ0 (`kernel/drivers/pit.c`):**
   - Increments `g_ticks`, runs `proc_account_tick()`, wakes expired sleepers (`proc_wake_expired()`), and enforces `USER_MAX_TICKS = 50U` (`USER_STATUS_WATCHDOG` sends early EOI and exits because `proc_exit_current()` never returns).
   - Calls `sched_account_quantum_tick(tf)`: only when `(tf->cs & 3U) == 3U`, `cur->pid != 0U`, and `cur->state == PROC_RUNNING`, decrements `cur->time_slice` (never underflowing `0U`) and sets `s_need_resched = true` when `time_slice == 0U`.
2. **PIC Acknowledgement (`kernel/arch/x86/irq.c`):**
   - `pit_irq_handler()` returns normally so `dispatch_hardware_irq()` executes `pic_send_eoi(PIT_IRQ)` **exactly once**, before any context switch.
3. **Deferred Return Hook (`isr_dispatch()` -> `sched_maybe_preempt(tf)`):**
   - Executed at the end of `isr_dispatch()` with `IF=0`.
   - Returns immediately unless `(tf->cs & 3U) == 3U` and `s_need_resched` is set.
   - Consumes `s_need_resched = false` immediately so requests cannot remain stale.
   - Verifies `cur` is a `PROC_RUNNING` user process (`pid != 0U`).
   - Checks `sched_pick_next(proc_table_raw(), MAX_PROCS, s_last_slot)`:
     - If no other `PROC_READY` process exists (`<= 0`), reloads `cur->time_slice = SCHED_QUANTUM_TICKS` in-place and returns without calling `sched()`.
     - Otherwise applies `PROC_EV_PREEMPT` (`RUNNING -> READY`) and calls `sched()`, switching through `g_sched_ctx` in `sched_run()`.
4. **Resumption (`isr_return` -> `iret`):**
   - When `cur` is next dispatched, `sched()` returns to `sched_maybe_preempt()` -> `isr_dispatch()` -> `isr_common_stub` -> `isr_return`, popping `cur`'s exact Ring-3 `trapframe` (`EAX..EDI`, `DS..GS`, `EIP`, `CS`, `EFLAGS`, `USERESP`, `SS`) and resuming via `iret`.

---

## 2. Quantum Policy (`SCHED_QUANTUM_TICKS = 3U`)

- **Quantum length:** `SCHED_QUANTUM_TICKS = 3U` (~30 ms at 100 Hz PIT frequency).
- **Equal-priority round-robin:** `pcb.priority` remains `0U` and unused; dispatch order continues via `sched_pick_next()` (`ADR-023`).
- **Lifecycle rules:**
  - `proc_alloc()` initializes `time_slice = SCHED_QUANTUM_TICKS` for newly spawned and `fork()`ed child PCBs.
  - `proc_activate()` centralizes reloading `time_slice = SCHED_QUANTUM_TICKS` and clearing `s_need_resched = false` on every dispatch (newly admitted, preempted, yielded, or woken from `sleep()`/`waitpid()`).
  - `fork()` leaves the parent `PROC_RUNNING` with its remaining quantum untouched.
  - `exec()` preserves the caller's remaining quantum.
  - Watchdog (`USER_MAX_TICKS = 50U`) remains enforced cumulatively per process.

---

## 3. Verification Coverage

- **Host unit suite (`tests/unit/test_preempt.c` under ASan + UBSan):**
  - Verifies quantum initialization, decrement, expiration, underflow prevention, Ring-0 / PID 0 / `BLOCKED` / `ZOMBIE` non-preemptibility, sole-runner reload without `swtch()`, multi-process round-robin with EOI-before-switch ordering, `fork()`/`exec()`/`yield()`/`sleep()`/`waitpid()` quantum rules, and pending-flag cleanup.
- **QEMU boot suite (`tests/boot/exp09.sh`):**
  - `exp09_preempt`: Two finite CPU-bound `preempt_worker` processes without `yield()`/`sleep()`/`waitpid()` interleave phases, preserve all GPRs/flags/user stack words across interrupts, record `RUNNING -> READY (PREEMPT)` transitions, and exit cleanly.
  - `exp09_mix`: Verifies sleeping alongside a CPU-bound worker, sole sleeper `sti; hlt` idle behavior under IRQ0, `fork`/`waitpid`/`exec` regression, and watchdog termination (`USER_STATUS_WATCHDOG = 0x200`) on a sole infinite spinner.
