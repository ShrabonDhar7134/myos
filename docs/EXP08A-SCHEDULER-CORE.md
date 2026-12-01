# Experiment 8a: Cooperative Scheduler Core, Context Switch, and FPU/SIMD Isolation

## Lab Context
> "Experiment 8. Process Creation: Expand the functionalities of MyOS by implementing Process Creation system call."

Experiment 8a builds the multi-process execution foundation required before `fork()`/`exec()`/`wait()` (Experiment 8b). It replaces Experiment 5b–7's single-run `setjmp`/`longjmp` launcher (`user_run` + `g_kernel_ctx` + `usermode_enter_asm`/`usermode_return_asm` + `user_exit`) and Experiment 7's in-syscall sleep `hlt` loop (ADR-020) with an **xv6-style cooperative scheduler loop (`sched_run()` on `g_sched_ctx`)**, per-process kernel stack context switching (**`swtch()`**), **`proc_spawn_user()`**, **`proc_exit_current()`**, deterministic slot-order round-robin dispatch (**ADR-023**), and ring-3 FPU/SIMD isolation (**ADR-024**).

---

## 1. What a Context Switch Is, What Is Saved, and Why

A **context switch** transfers CPU execution from one kernel execution thread (a user process's 8 KiB kernel stack `proc_kstacks[slot]`, or the kernel scheduler loop on the 16 KiB boot `kernel_stack`) to another by saving the outgoing thread's processor state and loading the incoming thread's saved state.

### Why `swtch()` Saves Only Callee-Saved Registers (`struct cpu_ctx`, 20 bytes)
Under the **i386 SysV / cdecl ABI**, registers are partitioned into:
- **Caller-saved (scratch)**: `EAX`, `ECX`, `EDX`. Any C function calling `swtch(old, new)` already assumes the callee may overwrite `EAX`, `ECX`, and `EDX`, so the compiler saves live values before the `call` if needed.
- **Callee-saved**: `EBX`, `ESI`, `EDI`, `EBP`, plus the stack pointer `ESP` and return address `EIP` pushed onto the stack by `call swtch`.

`struct cpu_ctx` (`kernel/arch/x86/swtch.h`) mirrors the exact 20-byte frame on top of a switched-out kernel stack:

| Offset | Size | Field | Purpose |
|--------|------|-------|---------|
| `0x00` (`0`) | 4 | `edi` | Callee-saved general register (pushed last) |
| `0x04` (`4`) | 4 | `esi` | Callee-saved general register |
| `0x08` (`8`) | 4 | `ebx` | Callee-saved general register |
| `0x0C` (`12`) | 4 | `ebp` | Callee-saved frame pointer (pushed first) |
| `0x10` (`16`) | 4 | `eip` | Return address pushed by `call swtch` |

Ring-3 user registers (`EAX..EDI`, `DS..GS`, `EIP`, `CS`, `EFLAGS`, `USERESP`, `SS`) are **already** saved on the process's kernel stack inside `struct trapframe` (76 bytes) when the CPU trapped into ring 0 (`int $0x80` or IRQ0). `swtch()` therefore switches only between kernel stacks!

---

## 2. Stack Diagram Before and After `swtch(old, new)`

```
void swtch(struct cpu_ctx **old, struct cpu_ctx *new);

BEFORE `movl %edx, %esp` (on outgoing kernel stack):
  High addr
  +---------------------------+
  | arg1: new                 | [esp + 24]
  | arg0: old                 | [esp + 20]
  | ret EIP (caller of swtch) | [esp + 16]  <-- cpu_ctx.eip
  | saved EBP                 | [esp + 12]  <-- cpu_ctx.ebp
  | saved EBX                 | [esp + 8]   <-- cpu_ctx.ebx
  | saved ESI                 | [esp + 4]   <-- cpu_ctx.esi
  | saved EDI                 | [esp + 0]   <-- cpu_ctx.edi  <-- *old = %esp
  +---------------------------+
  Low addr

AFTER `movl %edx, %esp` (on incoming kernel stack):
  %esp = new  -->  pops EDI, ESI, EBX, EBP  -->  `ret` pops EIP and resumes target!
```

1. `movl 4(%esp), %eax` loads `old` (`&g_sched_ctx` or `&p->ctx`).
2. `movl 8(%esp), %edx` loads `new` (`p->ctx` or `g_sched_ctx`).
3. `pushl %ebp; pushl %ebx; pushl %esi; pushl %edi` builds `struct cpu_ctx` on the outgoing stack.
4. `movl %esp, (%eax)` writes the outgoing stack pointer into `*old`.
5. `movl %edx, %esp` pivots `ESP` onto the incoming kernel stack.
6. `popl %edi; popl %esi; popl %ebx; popl %ebp; ret` restores the incoming thread's callee-saved registers and returns to its saved `EIP`.

---

## 3. The First-Entry Trick (`proc_spawn_user` -> `proc_first_entry` -> `isr_return`)

A newly spawned user process has never called `sched()` before, so it has no real saved `swtch()` call frame. `proc_spawn_user()` (`kernel/core/user.c`) fabricates one at the top of `p->kstack_top`:

```
  p->kstack_top (16-byte aligned, e.g. 0x001208F0 for slot 1)
  +---------------------------------------------------------------+ <- kstack_top
  | struct trapframe (76 bytes, kstack_top - 76 .. kstack_top):   |
  |   ss = USER_DS (0x23), useresp = USER_STACK_TOP (0x000FFFF0)  |
  |   eflags = 0x00000202 (IF=1, IOPL=0, reserved bit 1=1)        |
  |   cs = USER_CS (0x1B), eip = entry_offset (0x00001000)        |
  |   vector = 0, error_code = 0, eax..edi = 0 (no info leak)     |
  |   ds = es = fs = gs = USER_DS (0x23)                          |
  +---------------------------------------------------------------+ <- kstack_top - 76
  | struct cpu_ctx (20 bytes, kstack_top - 96 .. kstack_top - 76):|
  |   eip = proc_first_entry                                      |
  |   ebp = 0, ebx = 0, esi = 0, edi = 0                          |
  +---------------------------------------------------------------+ <- p->ctx (kstack_top - 96)
```

Step-by-step trace on first dispatch:
1. `sched_run()` sets `TSS.esp0 = p->kstack_top`, updates GDT user segments to `p->aspace.base`, and calls `swtch(&g_sched_ctx, p->ctx)` with `IF=0`.
2. `swtch()` loads `ESP = p->ctx`, pops the four zeroed GPRs (`EDI=ESI=EBX=EBP=0`), leaving `ESP` at `kstack_top - 80` (pointing at `proc_first_entry`).
3. `ret` pops `proc_first_entry` into `EIP`, leaving `ESP` pointing **directly** at the fabricated `struct trapframe` (`kstack_top - 76`), still with `IF=0`.
4. `proc_first_entry` (`kernel/arch/x86/swtch.S`) jumps directly to `isr_return` (exported from `kernel/arch/x86/isr.S`).
5. `isr_return` executes `popl %gs; popl %fs; popl %es; popl %ds; popal; addl $8, %esp; iret`, popping the ring-3 segment selectors, zeroed GPRs, and 5-dword `iret` frame (`EIP`, `CS=0x1B`, `EFLAGS=0x202`, `USERESP`, `SS=0x23`), dropping cleanly to ring 3 with `IF=1` and leaving `p`'s kernel stack completely empty at `p->kstack_top`.

---

## 4. Scheduler Loop (`sched_run`) and Why Processes Never Switch Directly

`sched_run()` (`kernel/core/sched.c`) runs on kernel PID `0`'s 16 KiB boot stack (`g_sched_ctx`). A user process gives up the CPU **only** by applying a state transition out of `PROC_RUNNING` (`PREEMPT`, `BLOCK`, `EXIT`, or `KILL`) and calling `sched()`, which switches to `g_sched_ctx`:

```
  [Process A] --sched()--> swtch(&A->ctx, g_sched_ctx) --> [sched_run() on PID 0]
                                                               |
  [Process B] <--swtch(&g_sched_ctx, B->ctx)-------------------+
```

**Why processes switch to `sched_run()` instead of directly to each other**:
1. **Safe zombie reaping**: An exiting process (`proc_exit_current()`) cannot free its own active kernel stack (`proc_free()`) while running on it. Switching back to `g_sched_ctx` lets `sched_run()` safely check `p`'s stack canary and reap `ZOMBIE` kernel children (`ppid == 0`) from the boot stack.
2. **Stack canary verification on every switch**: `sched_run()` verifies `proc_check_canary(p)` both immediately before dispatching `p` and immediately after `p` switches back.
3. **Central idle handling**: When all user processes are `BLOCKED`, there is no `B` to switch to; `sched_run()` holds the central `sti; hlt; cli` idle loop on PID `0`.
4. **Clean `I2` / `I7` invariant enforcement**: Whenever the scheduler loop runs or idles, `proc_current()` is PID `0` (`I2`), and `g_sched_ctx` is non-`NULL` while any user process is active in the scheduler (`I7`).

---

## 5. Deterministic Dispatch Rule (ADR-023) & Hand-Derived `yielder` Trace

`sched_pick_next(table, nslots, last_slot)` scans `table` starting at `(last_slot + 1) % nslots` for `nslots` steps, **skipping kernel slot `0`** and all non-`PROC_READY` slots (`UNUSED`, `NEW`, `RUNNING`, `BLOCKED`, `ZOMBIE`), and returns the smallest slot index `> last_slot` (wrapping around past `0`) that is `PROC_READY`, or `-1` if none exists.

**Slot index vs. PID consequence**: Because freed slots are reused lowest-free-first while PIDs increment monotonically (ADR-016), dispatch order follows **slot index**, not PID. If slot `1` exits and a new process (say PID `5`) is spawned into slot `1`, PID `5` will be visited ahead of an older process (say PID `2`) residing in slot `3` whenever scanning wraps past `0`.

### Hand-Derived Trace of `exp08a_yield` (`yielder` PID 1 in Slot 1, `yielder` PID 2 in Slot 2)

| Step | `s_last_slot` Before | Scan Order | Picked Slot (PID) | Action / Serial Output | State After |
|------|----------------------|------------|-------------------|------------------------|-------------|
| 0 | — | — | — | `proc_spawn_user` x2 | Slot 1 (PID 1) `READY`, Slot 2 (PID 2) `READY` |
| 1 | `0` | `1..15` | `1` (PID 1) | `DISPATCH`, prints `yielder pid=1 step 1`, `sys_yield()` -> `PREEMPT` | Slot 1 `READY`, Slot 2 `READY` |
| 2 | `1` | `2..15, 1` | `2` (PID 2) | `DISPATCH`, prints `yielder pid=2 step 1`, `sys_yield()` -> `PREEMPT` | Slot 1 `READY`, Slot 2 `READY` |
| 3 | `2` | `3..15, 1, 2` | `1` (PID 1) | `DISPATCH`, prints `yielder pid=1 step 2`, `sys_yield()` -> `PREEMPT` | Slot 1 `READY`, Slot 2 `READY` |
| 4 | `1` | `2..15, 1` | `2` (PID 2) | `DISPATCH`, prints `yielder pid=2 step 2`, `sys_yield()` -> `PREEMPT` | Slot 1 `READY`, Slot 2 `READY` |
| 5 | `2` | `3..15, 1, 2` | `1` (PID 1) | `DISPATCH`, prints `yielder pid=1 step 3`, `sys_yield()` -> `PREEMPT` | Slot 1 `READY`, Slot 2 `READY` |
| 6 | `1` | `2..15, 1` | `2` (PID 2) | `DISPATCH`, prints `yielder pid=2 step 3`, `sys_yield()` -> `PREEMPT` | Slot 1 `READY`, Slot 2 `READY` |
| 7 | `2` | `3..15, 1, 2` | `1` (PID 1) | Resumes from `sys_yield()`, calls `sys_exit(0)` -> `EXIT` -> `sched()` -> `REAP` | Slot 1 `UNUSED`, Slot 2 `READY` |
| 8 | `1` | `2..15, 1` | `2` (PID 2) | Resumes from `sys_yield()`, calls `sys_exit(0)` -> `EXIT` -> `sched()` -> `REAP` | Slot 1 `UNUSED`, Slot 2 `UNUSED` |
| 9 | `2` | `3..15, 1, 2` | `-1` | No `READY` and no `BLOCKED` -> `sched_run()` returns; `proc_dump()` prints only PID `0` and `Processes created: 2 (next pid 3)` | Kernel only |

---

## 6. Interrupts-Off Concurrency Rules (`K1..K6`) & Lost-Wakeup Proof

Per **ADR-022**, single-CPU mutual exclusion is enforced by keeping `IF=0` across all kernel state accesses:
- **K1**: All kernel data (`proc_table`, `s_trace_ring`, `g_ticks`, `cpu_ticks`) is accessed only with `IF=0` (or inside IRQ0, which enters via an IDT Interrupt Gate with `IF=0`).
- **K2**: User processes run at ring 3 with `IF=1` (`EFLAGS = 0x202`).
- **K3**: `sched_run()` runs with `IF=0` except for the single `sti; hlt` idle pair (`hal_wait_for_interrupt()`), immediately followed by `cli` (`hal_irq_disable()`).
- **K4**: `swtch()` is always called with `IF=0`.
- **K5**: A process blocks only by transitioning state with `proc_apply_event()` and calling `sched()` with `IF=0`.
- **K6**: No kernel function returns to user mode with `IF=0` incorrectly; every return to ring 3 uses `iret`, which restores user `EFLAGS` (`IF=1`).

### Why `(K3)`'s `sti; hlt` Has No Lost-Wakeup Race
Per Intel SDM Vol. 2B (`STI`), `sti` enables maskable interrupts **only after the following instruction (`hlt`) executes** (the one-instruction interrupt shadow). Because `sched_pick_next()` and `has_blocked_process()` ran with `IF=0`, no timer IRQ could have woken a `BLOCKED` process between the check and `sti`. Hardware guarantees no interrupt is delivered between `sti` and `hlt`; any pending or future IRQ0 wakes the CPU directly out of `hlt`, runs `pit_irq_handler()` with `IF=0`, and returns to `cli` right after `hlt`.

---

## 7. What Changed From ADR-020

- **Removed (`git rm kernel/arch/x86/usermode.S`)**: `g_kernel_ctx`, `struct kernel_ctx`, `usermode_enter_asm()`, `usermode_return_asm()`, `user_exit()`, `g_user_running`, `user_is_running()`, and the in-syscall `while (PROC_BLOCKED) { sti; hlt; }` loop in `sys_sleep_handler()`.
- **Replaced with**: `proc_spawn_user()` + `sched_run()` + `sched()` + `swtch()` + `proc_exit_current()`.
- **`user_run()` preserved**: Remains as a compatibility wrapper spawning with `ppid = 0`, calling `sched_run()`, and returning the exit status recorded before `REAP`, keeping all `exp03..exp07` outputs byte-identical.
- **Static lint enforcement (`scripts/check-sched-rules.sh`)**: Enforces `(a)` `swtch` called only in `kernel/core/sched.c`, `(b)` `sched()` called only in `kernel/core/sched.c`, `kernel/core/pcb.c`, and `kernel/syscall/syscall.c`, and `(c)` `g_sched_ctx` written only in `kernel/core/sched.c`.

---

## 8. Comparison With xv6 and Linux

| Concept | MyOS (Experiment 8a) | xv6 (x86-32) | Linux (x86) |
|---------|----------------------|--------------|-------------|
| Scheduler loop | `sched_run()` on PID 0 (`kernel_stack`) | `scheduler()` on per-CPU `c->scheduler` | `schedule()` on current task's stack |
| Context switch | `swtch(&old, new)` (callee-saved `EDI..EBP` + `EIP`) | `swtch(&old, new)` (`EDI..EBP` + `EIP`) | `switch_to(prev, next, last)` (`__switch_to_asm`) |
| Process yield/block entry | `sched()` -> `swtch(&p->ctx, g_sched_ctx)` | `sched()` -> `swtch(&p->context, c->scheduler)` | `schedule()` switches directly `prev -> next` |
| First user entry | `proc_first_entry` -> `isr_return` -> `iret` | `forkret` -> `trapret` -> `iret` | `ret_from_fork` -> `iret` / `sysret` |
| Idle mechanism | `sched_run()` `sti; hlt; cli` when no `READY` | `scheduler()` loops with `sti`/`hlt` or polling | Per-CPU `swapper` idle task (`do_idle` / `hlt`) |

---

## 9. FPU/SIMD Isolation Policy (ADR-024) & Intel SDM Fault Derivations

### Why FPU/SIMD Is Disabled Until Lazy FPU Switching
`swtch()` saves only integer GPRs (`EDI`, `ESI`, `EBX`, `EBP`, `EIP`, `ESP`) — not x87 (`ST0..ST7`), MMX, or SSE (`XMM0..XMM7`) registers. If ring-3 code could execute FPU/SSE instructions without per-process `FXSAVE`/`FXRSTOR`, a malicious process could read residual floating-point/SIMD registers left behind by another process (**covert channel / confidentiality leak**) or silently corrupt another process's arithmetic across a yield/sleep.

Accordingly:
1. The kernel is compiled with `-mgeneral-regs-only` so kernel C code never touches x87/MMX/SSE registers.
2. During `sched_run()`, `hal_disable_fpu_simd()` sets `CR0.EM` (bit 2) and `CR0.TS` (bit 3) and clears `CR4.OSFXSR` (bit 9) and `CR4.OSXMMEXCPT` (bit 10) (restoring saved `CR0`/`CR4` when `sched_run()` returns so ring-0 `exp05a` exception register dumps keep `CR0=0x00000011`).

### Intel SDM Derivations for `evil_fpu` and `evil_sse`

| Program | Instruction | Expected Vector | Error Code | Intel SDM Derivation & Exit Status |
|---------|-------------|-----------------|------------|------------------------------------|
| `evil_fpu` | `fld1` (`D9 E8`) | **`7` (`#NM`, Device Not Available)** | `0x00000000` (none pushed; stub dummy `0`) | **Intel SDM Vol. 3A §2.5 & Table 2-2** (*x87 FPU and SIMD Floating-Point Control Bits*): When `CR0.EM=1` or `CR0.TS=1`, any x87 FPU instruction raises `#NM` (vector 7). **Table 6-1**: `#NM` pushes **no** hardware error code (`err=0`). Status `0x100 \| 7 = 0x107`. |
| `evil_sse` | `pxor %xmm0, %xmm0` (`66 0F EF C0`) | **`6` (`#UD`, Invalid Opcode)** | `0x00000000` (none pushed; stub dummy `0`) | **Intel SDM Vol. 3A §2.5, §13.1.4 & Vol. 2B (`PXOR`)**: When `CR0.EM=1` or `CR4.OSFXSR=0`, SSE/SSE2 instructions operating on `XMM` registers raise `#UD` (vector 6). **Table 6-1**: `#UD` pushes **no** hardware error code (`err=0`). Status `0x100 \| 6 = 0x106`. |

---

## 10. Threat Model Additions (Experiment 8a)

- **Mitigated / Added**:
  - **Cross-process FPU/SIMD covert-channel removal (ADR-024)**: Disabling `CR0.EM`/`CR0.TS` and `CR4.OSFXSR`/`CR4.OSXMMEXCPT` during user execution guarantees ring-3 x87/MMX/SSE attempts fail loudly (`#NM`/`#UD`), preventing register leakage across context switches.
  - **Kernel-stack canary verification on every context switch (`sched_run`)**: `proc_check_canary(p)` runs both right before `swtch(&g_sched_ctx, p->ctx)` (catching corruption while `BLOCKED`/`READY`, tested by `exp08a_stack_canary`) and right after `swtch` returns (catching overflow during syscall/trap execution).
  - **Static scheduler-encapsulation enforcement**: `scripts/check-sched-rules.sh` rejects direct `swtch()` calls, unauthorized `sched()` calls, and external writes to `g_sched_ctx`.
  - **Sleep-hold DoS mitigated**: `sys_sleep()` now yields the CPU via `sched()` instead of blocking other `READY` processes inside an in-syscall `hlt` loop.
- **Remaining / Future**:
  - **No timer-driven preemption yet (Exp 9)**: Cooperative `sys_yield`/`sys_sleep` only; a CPU-bound process runs until it yields, sleeps, exits, or hits the 50-tick watchdog (`USER_MAX_TICKS`).
  - **No `fork()` / `exec()` / `wait()` yet (Exp 8b)**: Multiple processes are currently spawned only by the kernel.
  - **No lazy FPU switching yet (Hardening)**: User programs cannot use floating-point/SIMD until lazy `TS` + `FXSAVE`/`FXRSTOR` is added.
  - **Single CPU only**: Interrupt-disabling concurrency (`ADR-022`) assumes a uniprocessor; SMP requires spinlocks.

---

## 11. `TEST_*` Compile-Time Blocks Inventory

| Macro | Location | Purpose |
|-------|----------|---------|
| `TEST_BUILD` | `boot/*.S`, `kernel/arch/x86/entry.S`, `kernel/arch/hal.h`, `kernel/arch/x86/hal.c`, `kernel/core/pcb.h`, `kernel/core/pcb.c`, `kernel/core/main.c`, `kernel/core/panic.c`, `kernel/core/exception.c` | Enables `ktest_exit` (`0x10->33`, `0x11->35`) and `proc_test_force_state()`. Absent from production `build/kernel.elf`. |
| `CONFIG_BOOT_SELFTESTS` | `kernel/include/config.h`, `kernel/core/main.c` | ADR-015 Phase A self-test switch (`1` in dev, `0` in Phase B). |
| `TEST_USER_SUITE` | `kernel/arch/x86/user_images.S`, `kernel/core/user_images.c`, `kernel/include/user.h`, `kernel/core/user.c`, `kernel/core/sched.c`, `kernel/core/main.c` | Embeds the 12 hostile programs (`evil_cli..evil_sleep`), enables `user_run_keep_zombie()` and `sched_set_keep_zombie()`. |
| `TEST_FPU_SUITE` | `kernel/arch/x86/user_images.S`, `kernel/core/user_images.c` | Appends `evil_fpu` (`#NM`) and `evil_sse` (`#UD`) to `user_evil_images()` for `exp08a_suite` without altering `exp05b..exp07` suites. |
| `TEST_SCHED_IMAGES` | `kernel/arch/x86/user_images.S`, `kernel/core/user_images.c`, `kernel/include/user.h` | Embeds `yielder.bin` and `sleeper.bin` for `exp08a` QEMU scheduler tests only; absent from production `build/kernel.elf`. |
| `TEST_SCHED_YIELD` | `kernel/core/main.c` | Spawns two `yielder` instances (PIDs 1 & 2), runs `sched_run()`, dumps `proc_dump()` (`exp08a_yield`). |
| `TEST_SCHED_SLEEP_YIELD` | `kernel/core/main.c` | Spawns `sleeper` (PID 1) and `yielder` (PID 2), verifies `sleeper` state trace (`exp08a_sleep_yield`). |
| `TEST_SCHED_SMASH` | `kernel/core/main.c`, `kernel/core/sched.c`, `kernel/core/sched.h` | Arms `smash_first_blocked_canary()` to corrupt a `BLOCKED` process's `kstack_base` canary and trigger `PANIC` on next dispatch (`exp08a_stack_canary`). |
| `TEST_PCB_SLOTS`, `TEST_STATE_TRACE` | `kernel/core/main.c` | Zombie slot isolation check (`exp06_suite+`) and trace dumps for `evil_cli`/`evil_loop` (`exp07_suite+`). |
| `TEST_ILLEGAL_TRANSITION`, `TEST_BREAK_INVARIANT`, `TEST_REAP_RUNNING` | `kernel/core/main.c` | Exp 7 state-machine negative panic hooks. |
| `TEST_KSTACK_SMASH`, `TEST_TRIGGER_NMI`, `TEST_PANIC`, `TEST_TRIGGER_DIVZERO`, `TEST_TRIGGER_GP` | `kernel/core/main.c` | Exp 4b/5a/6 panic, stack-smash, NMI, and exception hooks. |
| `TEST_POISON_RAM`, `TEST_BAD_BOOT_MAGIC`, `TEST_STOP_AFTER_PM`, `TEST_DISABLE_A20`, `TEST_FORCE_NO_E820`, `TEST_FORCE_A20_FAIL`, `TEST_FORCE_DISK_ERROR` | `boot/stage2.S`, `boot/boot.inc` | Exp 3/4a/4b bootloader negative and poison test hooks. |

---

## 12. Bugs Found and Fixed During Experiment 8a

1. **`CR0=0x0000001d` broke `exp05a_divzero.tmpl` and `exp05a_gp.tmpl` (`CR0=0x00000011`)**: Setting `CR0.EM`/`CR0.TS` unconditionally at boot left `CR0=0x1D` during post-self-test ring-0 exception dumps in `exp05a_divzero` and `exp05a_gp`. Fixed by scoping `hal_disable_fpu_simd()` / `hal_restore_fpu_simd()` to `sched_run()` entry and exit so all ring-3 execution runs with FPU/SIMD disabled while ring-0 `exp05a` tests preserve `CR0=0x00000011`.
2. **`TEST_SCHED_SMASH` triggered on `statedemo` (PID 3) instead of `sleeper` (PID 4)**: Initially `smash_first_blocked_canary()` fired on the first `BLOCKED` process, catching `statedemo` (`sys_sleep(60)`) during boot self-tests. Added `sched_arm_smash_test()` armed only after `Self-tests: PASS` so `sleeper` (PID 4) is the victim.
3. **BRE vs. ERE `\(` bug in `scripts/check-sched-rules.sh`**: Using `grep -v` (BRE) with `\(` caused `grep: Unmatched ( or \(` which `|| true` masked, letting Rule (a) pass silently when proven. Fixed by switching all exclusion filters to `grep -vE` and separating `|| true` cleanly from regex matching, then re-proving all three rules fail.
4. **`main.c:260` line shift, `cppcheck` `constVariablePointer`, and `test_sched` `sched()` stub collision**: Rebalanced blank lines above line 260 in `kernel/core/main.c` so `exp04b_panic.txt` passed; marked `TEST_SCHED_*` PCB pointers `const struct pcb *const` for `cppcheck`; guarded `kernel_stubs.c`'s `sched()` stub with `#ifndef TEST_SCHED_LINKED` so `test_sched` links real `kernel/core/sched.c`.

---

## 13. Viva Study Q&A (15 Questions)

1. **What is a context switch, and why does `swtch()` save only `EDI, ESI, EBX, EBP, EIP, ESP`?**
   Under i386 cdecl, `EAX`, `ECX`, and `EDX` are caller-saved scratch registers, and ring-3 registers are already saved inside `struct trapframe` on the process's kernel stack upon entering ring 0. `swtch()` only switches between kernel-mode call chains, so saving/restoring the 4 callee-saved GPRs plus `ESP` and return `EIP` (`struct cpu_ctx`, 20 bytes) is sufficient.
2. **Why does `swtch(struct cpu_ctx **old, struct cpu_ctx *new)` take a double pointer for `old` and a single pointer for `new`?**
   `swtch()` writes the outgoing stack's saved `ESP` (the address of the newly pushed `struct cpu_ctx`) back into `*old` (`&g_sched_ctx` or `&p->ctx`), whereas it only reads `new` (`p->ctx` or `g_sched_ctx`) to load `%esp`.
3. **Explain the first-entry trick (`proc_first_entry`) step by step.**
   `proc_spawn_user()` places a fabricated 76-byte ring-3 `struct trapframe` at `kstack_top - 76` and a 20-byte `struct cpu_ctx` (`edi..ebp=0`, `eip=proc_first_entry`) at `kstack_top - 96`. On first `swtch()`, `swtch` pops the four zeroed GPRs and `ret`s into `proc_first_entry` with `ESP` pointing directly at the trapframe; `proc_first_entry` jumps to `isr_return`, which pops `gs..ds`, `popal`, skips 8 bytes, and `iret`s to ring 3 with `IF=1`.
4. **Why do processes switch to `g_sched_ctx` (`sched_run`) instead of directly from Process A to Process B?**
   Switching back to PID `0`'s `sched_run()` loop lets the kernel check `A`'s stack canary after exit, reap `ZOMBIE` kernel children safely without running on their freed kernel stack, reprogram `GDT` user base and `TSS.esp0` in one place, and run `sti; hlt; cli` when all processes are `BLOCKED`.
5. **What happens if `sched()` is called without first leaving `PROC_RUNNING` via `proc_apply_event()`?**
   `sched()` explicitly asserts `p->state != PROC_RUNNING` and panics (`"sched() called while process still RUNNING"`), catching missing `PREEMPT`/`BLOCK`/`EXIT`/`KILL` transitions immediately.
6. **How does `sched_pick_next()` choose the next process, and why can a higher PID run before a lower PID?**
   It scans `proc_table` starting at `(last_slot + 1) % MAX_PROCS`, skipping slot `0` and non-`READY` slots, returning the next `READY` **slot index**. Because slots are reused lowest-free-first while PIDs increase monotonically, a newly spawned higher-PID process in slot `1` precedes an older lower-PID process in slot `3` after wrap-around.
7. **Why does `sched_run()`'s `sti; hlt; cli` sequence have no lost-wakeup race?**
   By Intel SDM Vol. 2B (`STI`), `sti` delays enabling maskable interrupts until after the immediately following `hlt` begins executing (a 1-instruction interrupt shadow). Because `sched_pick_next()` and `has_blocked_process()` ran with `IF=0`, no IRQ0 `WAKE` can sneak in between the check and `hlt`.
8. **What happens in `sys_sleep(ticks)` now compared to Experiment 7 (ADR-020)?**
   Experiment 7's in-syscall `while (PROC_BLOCKED) { sti; hlt; }` loop is deleted. `sys_sleep()` now sets `wait_reason = PROC_WAIT_SLEEP` and `wake_tick`, applies `PROC_EV_BLOCK`, and calls `sched()`, letting `sched_run()` run other `READY` processes (e.g., `yielder`) until PIT IRQ0 calls `proc_wake_expired()` and `sched_run()` dispatches the sleeper back to `sched()`.
9. **Why must `pit_irq_handler()` send EOI *before* calling `proc_exit_current(USER_STATUS_WATCHDOG)`?**
   `proc_exit_current()` is `noreturn`: it applies `PROC_EV_KILL` and calls `sched()`, switching to `g_sched_ctx` and never returning to `dispatch_hardware_irq()`. Without sending EOI first, IRQ0 would remain marked in-service in the 8259 PIC and freeze all future timer ticks.
10. **What is Invariant `I7`, and why does `I2` still hold with `sched_run()`?**
    `I7` requires `g_sched_ctx != NULL` whenever a user process is active in the scheduler loop (`sched()` panics if `g_sched_ctx == NULL`). `I2` still holds because `proc_apply_event()` resets `proc_current()` to kernel PID `0` on `PREEMPT`/`BLOCK`/`EXIT`/`KILL`, and `sched_run()` keeps `proc_current() == kernel` across the entire loop and `hlt` idle.
11. **Why does `TEST_PCB_SLOTS` need `sched_set_keep_zombie()` in Experiment 8a?**
    Because `sched_run()` automatically reaps `ZOMBIE` children of kernel PID `0`. `TEST_PCB_SLOTS` specifically keeps process A (`ppid = 0`) as a `ZOMBIE` in slot `1` while spawning process B into slot `2`, so `user_run_keep_zombie()` marks the test slot to skip auto-reaping until `TEST_PCB_SLOTS` verifies slot `1`'s `0xA5` canary and calls `proc_free()`.
12. **How does MyOS prevent FPU/SIMD covert channels across context switches without saving 512-byte `FXSAVE` state?**
    The kernel builds with `-mgeneral-regs-only`, and `hal_disable_fpu_simd()` sets `CR0.EM=1`, `CR0.TS=1` and clears `CR4.OSFXSR`, `CR4.OSXMMEXCPT` during `sched_run()`, causing any ring-3 x87/MMX (`fld1` -> `#NM`) or SSE (`pxor %xmm0, %xmm0` -> `#UD`) instruction to fault and terminate immediately.
13. **Why does `evil_fpu` (`fld1`) raise vector 7 (`#NM`) while `evil_sse` (`pxor %xmm0, %xmm0`) raises vector 6 (`#UD`)?**
    Per Intel SDM Vol. 3A Table 2-2, `CR0.EM=1` or `CR0.TS=1` routes x87 FPU instructions to `#NM` (vector 7, no error code), whereas `CR0.EM=1` or `CR4.OSFXSR=0` routes SSE/SSE2 instructions to `#UD` (vector 6, no error code).
14. **Why is `exp08a_sleep_yield` verified as a state-trace template rather than a fixed-output golden test?**
    The interleaving between `yielder`'s console writes and `sleeper`'s 3-tick timer wakeup depends on QEMU host scheduling speed and cannot guarantee whether `sleeper: awake` prints before or after `yielder`'s steps. Comparing `sleeper`'s state-transition sequence (`ALLOC, ADMIT, DISPATCH, BLOCK, WAKE, DISPATCH, EXIT, REAP`) with strictly increasing sequence numbers is 100% deterministic.
15. **What does `scripts/check-sched-rules.sh` enforce in `make lint`?**
    It statically rejects `(a)` any `swtch()` call outside `kernel/core/sched.c`, `(b)` any `sched()` call outside `{kernel/core/sched.c, kernel/core/pcb.c, kernel/syscall/syscall.c}`, and `(c)` any write to `g_sched_ctx` outside `kernel/core/sched.c`.
