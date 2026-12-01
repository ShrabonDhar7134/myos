# Experiment 6: Process Control Block (PCB), Process Table, and `sys_procinfo`

## Lab Requirement
> "Experiment 6. Process Control Block: Design the Process Control Block structure for MyOS."

Experiment 6 upgrades MyOS from a single anonymous user sandbox into a real process model backed by a 16-slot **Process Control Block (PCB)** table (`kernel/core/pcb.c`, `kernel/core/pcb.h`). Every user program now runs with a unique monotonic **PID**, parent PID (`ppid`), its own **1 MiB segmented memory slot** (`0x00400000 + (slot - 1) * 0x100000`), its own **8 KiB kernel stack** protected by a bottom canary (`KSTACK_CANARY = 0x4B53544B`), PIT tick accounting, and two new system calls (`sys_getppid`, `sys_procinfo`) exposing sanitized process metadata.

---

## 1. What a Process and a PCB Are

- **Program vs. Process**: A *program* is passive machine code and static data on disk or embedded in `.rodata` (`hello.bin`, `psdemo.bin`). A *process* is an active execution instance of a program, owning an identity (`pid`, `ppid`), lifecycle state (`NEW`, `RUNNING`, `ZOMBIE`, ...), an address-space window (`struct aspace`), CPU/kernel stack context (`kstack_base..kstack_top`, `struct cpu_ctx`), resource accounting (`created_tick`, `cpu_ticks`), and security/capability metadata (`caps`).
- **Process Control Block (`struct pcb`)**: The kernel's authoritative per-process record in `proc_table[MAX_PROCS]`. User space never holds a pointer to `struct pcb`; instead, user programs refer to processes by integer `pid` and receive only sanitized copies (`struct proc_info`, 40 bytes) via `sys_procinfo()`.

---

## 2. PCB Layout & Field-by-Field Reference (`sizeof(struct pcb) == 104` on i386)

```
+-------------------------------------------------------------------------+
| struct pcb (104 bytes on i386, kernel-private in kernel/core/pcb.h)     |
+-------------------+-----------------------------------------------------+
| magic       (u32) | PCB_MAGIC (0x50434230 "PCB0") live; 0 when free     |
| pid         (u32) | Monotonic unique Process ID, never reused           |
| ppid        (u32) | Parent PID (0 for kernel-launched processes)        |
| state       (u32) | enum proc_state (0=UNUSED .. 5=ZOMBIE)              |
| name     (char[16])| NUL-terminated, zero-padded process name           |
| exit_status (i32) | Encoded exit / fault / watchdog status              |
| caps        (u32) | Capability bitmask (CAP_NONE=0; Phase B)            |
| slot        (u32) | Index [0..15] in proc_table                         |
+-------------------+-----------------------------------------------------+
| aspace (16B): base, size, entry_offset, initial_user_esp                |
| cpu_ctx (4B): esp (saved kernel ESP for Exp 9 context switch)           |
+-------------------------------------------------------------------------+
| kstack_base (uptr)| Lowest word of kernel stack (holds KSTACK_CANARY)   |
| kstack_top  (uptr)| Top of 8 KiB kernel stack (loaded into TSS.esp0)    |
| created_tick(u32) | PIT tick at proc_alloc()                            |
| cpu_ticks   (u32) | PIT ticks accumulated while current                 |
| priority    (u32) | Scheduling priority (default 0, Exp 9)              |
| time_slice  (u32) | Remaining scheduler quantum (default 0, Exp 9)      |
| wait_pid    (i32) | Target PID for wait() blocking (Exp 7/10)           |
| parent      (i32) | Parent slot index (-1 if none)                      |
| first_child (i32) | First child slot index (-1 if none)                 |
| next_sibling(i32) | Next sibling slot index (-1 if none)                |
+-------------------------------------------------------------------------+
```

| Field | Type | Why It Exists | Used Starting In |
|-------|------|---------------|------------------|
| `magic` | `uint32_t` | Detects wild writes, use-after-free, or uninitialized PCB access (`PANIC` on mismatch) | Exp 6+ |
| `pid` | `uint32_t` | Unique monotonic process identity (`0` = kernel, `1+` = user) | Exp 6+ |
| `ppid` | `uint32_t` | Records parent PID for `sys_getppid()`, `ps`, and orphan handling | Exp 6, 8, 10 |
| `state` | `uint32_t` | Tracks process lifecycle (`UNUSED`, `NEW`, `READY`, `RUNNING`, `BLOCKED`, `ZOMBIE`) | Exp 6, 7+ |
| `name` | `char[16]` | Human-readable label for `proc_dump()` and `sys_procinfo()` | Exp 6+ |
| `exit_status` | `int32_t` | Preserves exit/fault/watchdog code between exit (`ZOMBIE`) and reaping | Exp 6, 8, 10 |
| `caps` | `uint32_t` | Capability bitmask (`CAP_NONE = 0` in Exp 6; enforced in Phase B) | Exp 6 (field), Phase B |
| `slot` | `uint32_t` | Own index `[0..15]` in `proc_table`; drives physical memory slot & stack lookup | Exp 6+ |
| `aspace` | `struct aspace` | Segmented slot `base`, `size`, `entry_offset`, `initial_user_esp` (later CR3 page dir) | Exp 6, 8, 13 |
| `cpu_ctx` | `struct cpu_ctx` | Saved kernel `esp` for cooperative/preemptive `switch_to` | Exp 9 |
| `kstack_base` | `uintptr_t` | Lowest address of kernel stack; checked for `KSTACK_CANARY` (`0x4B53544B`) | Exp 6+ |
| `kstack_top` | `uintptr_t` | Top of kernel stack programmed into `TSS.esp0` before entering ring 3 | Exp 6+ |
| `created_tick` | `uint32_t` | Boot PIT tick when process was allocated | Exp 6+ |
| `cpu_ticks` | `uint32_t` | PIT IRQ0 tick count accrued while `proc_current() == pcb` | Exp 6, 9 |
| `priority` | `uint32_t` | Scheduler priority (`0` in Exp 6) | Exp 9 |
| `time_slice` | `uint32_t` | Scheduler quantum (`0` in Exp 6) | Exp 9 |
| `wait_pid` | `int32_t` | Target child PID when blocked in `wait` (`0` in Exp 6) | Exp 7, 10 |
| `parent` | `int32_t` | Slot index of parent (`-1` for kernel) | Exp 6, 8, 10 |
| `first_child` | `int32_t` | Slot index of head of children list (`-1` if none) | Exp 6, 8, 10 |
| `next_sibling` | `int32_t` | Slot index of next sibling under same parent (`-1` if tail) | Exp 6, 8, 10 |

---

## 3. Comparison With Real Operating System PCBs

| Dimension | MyOS `struct pcb` (Exp 6) | xv6 `struct proc` | Linux `struct task_struct` |
|-----------|---------------------------|-------------------|----------------------------|
| **Storage** | Static array `proc_table[16]` | Static array `proc[64]` | Dynamically slab-allocated (`kmem_cache`) |
| **Tree links** | Bounded `int32_t` slot indices (`-1` = none) | `struct proc *parent` pointer | Doubly-linked `struct list_head children/sibling` + RCU |
| **Memory descriptor** | Embedded `struct aspace` (1 MiB segment slot) | `pagetable_t` + `sz` | `struct mm_struct *mm` (shared across threads) |
| **Kernel stack** | Static `proc_kstacks[16][8192]` + bottom canary | `kstack` page per proc + guard page | `thread_info` / `vmalloc` stack (`16 KiB` on x86_64) + guard page |
| **CPU context** | `struct cpu_ctx` (`esp`) | `struct context` (`ra, sp, s0..s11`) | `struct thread_struct thread` (FPU, TLS, SP) |
| **Security / Integrity** | `magic` (`PCB_MAGIC`), `caps` bitmask | None | `cred`, capabilities, seccomp, LSM, stackprotector |
| **Approximate size** | `104 bytes` | ~`250 bytes` | ~`9–10 KiB` |

---

## 4. Process Table Design & Architectural Rationale (ADR-016 & ADR-017)

1. **Static 16-slot table (`MAX_PROCS = 16`)**: Dynamic heap allocation (`kmalloc`) does not exist until Experiment 12. A fixed `.bss` array guarantees deterministic memory usage and zero allocation failure paths inside the process table itself.
2. **Slot indices (`int32_t`) instead of pointers**: `parent`, `first_child`, and `next_sibling` store indices `[0..15]` (or `-1`). Indices cannot become wild kernel pointers, are trivially bounds-checked (`0 <= idx < MAX_PROCS`), and are easy to inspect in GDB/unit tests.
3. **Monotonic, never-reused PIDs**: `s_next_pid` starts at `1` and increments only on successful `proc_alloc()`. When a slot is freed and reused (lowest-free-first), the new process receives a fresh PID rather than reusing the old PID. If `s_next_pid` would wrap past `UINT32_MAX` (where `0` is reserved for the kernel), `proc_alloc()` returns `NULL` (mapped to `-ENOMEM` in `user_run()`), preventing PID aliasing.
4. **Kernel as PID 0 (`ADR-017`)**: `proc_init()` populates `proc_table[0]` with `pid = 0`, `ppid = 0`, `state = PROC_RUNNING`, `name = "kernel"`, `parent = -1`, using the boot `kernel_stack` (`16 KiB`). Thus `proc_current()` is never `NULL`, `sys_procinfo(0, ...)` works uniformly, and user processes spawned by the kernel have a real parent (`ppid = 0`).
5. **Per-process segmented memory slots**: Until Experiment 13 paging, slot `k` (`1 <= k <= 15`) owns `[0x00400000 + (k - 1) * 0x100000, +1 MiB)`. `proc_alloc()` selects the lowest free slot, so PID 1 always gets `0x00400000`, while multiple coexisting zombies/suspended processes (`TEST_PCB_SLOTS`) occupy disjoint physical megabytes (`0x00400000`, `0x00500000`, ...).
6. **Per-process 8 KiB kernel stack**: Each user slot `1..15` gets its own `proc_kstacks[slot][8192]` (`TSS.esp0 = kstack_top`), isolating trap/syscall stacks between processes and keeping the 16 KiB boot `kernel_stack` clean for `user_run()`'s `g_kernel_ctx` unwind.

---

## 5. Process Lifecycle in Experiment 6 vs. Experiment 7

```
   [UNUSED] ---proc_alloc()---> [NEW] ---user_run()---> [RUNNING]
      ^                                                     |
      |                                   sys_exit / fault / watchdog
      |                                                     v
      +------------------ proc_free() (reap) ---------- [ZOMBIE]
```

- **Experiment 6**: `proc_set_state()` is the single state mutator and validates that the target state is a valid `enum proc_state` (`1..5`) and never `PROC_UNUSED` directly (`proc_free()` clears the struct). `user_run()` allocates (`NEW`), enters ring 3 (`RUNNING`), records exit status on exit (`ZOMBIE`), and immediately reaps (`proc_free()` -> `UNUSED`) as a stand-in for `wait()`. Kernel PID 0 stays `RUNNING` permanently in Exp 6.
- **Experiment 7 (`exp07-state-machine`, see [EXP07-STATE-MACHINE](EXP07-STATE-MACHINE.md))**: Replaced `proc_set_state()` with the table-driven `proc_apply_event()` state machine (`next_state[6][10]`, `I1..I6` invariants, 32-entry trace ring, `scripts/check-state-writes.sh`), added `wake_tick` and `wait_reason` to `struct pcb` (`112` bytes on i386 in Exp 7), and implemented `READY`/`BLOCKED` transitions via `sys_sleep` and `sys_yield`.

---

## 6. Physical Memory Map With Per-Process Slots

| Range | Owner / Purpose | Notes |
|-------|-----------------|-------|
| `0x00000000 – 0x000FFFFF` | Low 1 MiB (IVT, BDA, BootInfo `0x0500`, Stage 1/2, VGA `0xB8000`, BIOS) | Real-mode & hardware regions |
| `0x00100000 – __kernel_end` | Kernel image + `.bss` (`kernel_stack`, `proc_table`, `proc_kstacks[16][8192]`) | ~248 KiB total (`< 0x00140000`) |
| `0x00200000 – 0x002FFFFF` | Exp 5a ring-0 `uaccess` self-test window (`1 MiB`) | `base = 0` |
| `0x00300000 – 0x00300FFF` | `TEST_USER_SUITE` kernel integrity canary (`4 KiB`) | Checked after hostile suite |
| `0x00400000 – 0x004FFFFF` | Process slot `1` (`1 MiB`) | `USER_BASE + 0 * USER_SIZE` |
| `0x00500000 – 0x005FFFFF` | Process slot `2` (`1 MiB`) | `USER_BASE + 1 * USER_SIZE` |
| `...` | Process slots `3..14` (`1 MiB` each) | `USER_BASE + (slot - 1) * USER_SIZE` |
| `0x01200000 – 0x012FFFFF` | Process slot `15` (`1 MiB`) | `USER_BASE + 14 * USER_SIZE` |

`gdt_set_user_base(slot_base)` rewrites GDT entries 3 (`USER_CS`) and 4 (`USER_DS`) with interrupts disabled (`hal_irq_save`/`hal_irq_restore`), and `usermode_enter_asm()` reloads `DS/ES/FS/GS` and `CS/SS` (via `iret`) so the hardware latches the new descriptor base before executing ring-3 code.

---

## 7. Kernel Stack Canary (`KSTACK_CANARY = 0x4B53544B`)

- **How it works**: `proc_init()` (for boot `kernel_stack_bottom`) and `proc_alloc()` (for `&proc_kstacks[slot][0]`) write `0x4B53544B` (`"KSTK"`) at `kstack_base`, the lowest word of the downward-growing stack. `proc_check_canary()` is called on every PIT IRQ0 tick (`proc_account_tick()`), on `user_run()` exit, and on `proc_free()`, panicking with `"kernel stack overflow detected (pid %u)"` if overwritten.
- **What it detects**: Downward kernel stack exhaustion that reaches the bottom 4 bytes of the 8 KiB stack (by recursion, deep call chains, or large stack buffers) before or at reap/tick time.
- **What it cannot detect**:
  1. **Large stack skips / jumping past the canary**: An array allocation or `alloca` > 8 KiB that writes below `kstack_base` without touching the bottom 4 bytes leaves the canary intact while corrupting the adjacent `proc_kstacks[slot - 1]` or `.bss`.
  2. **Intra-frame buffer overflows**: Overwriting local variables or return addresses *above* `kstack_base` (mitigated later by compiler `-fstack-protector-strong` in Phase B).
  3. **Real-time synchronous trap before tick**: A runaway stack overflow that hits the bottom and keeps going into invalid/corrupted frames before IRQ0 fires still risks triple-faulting (`#DF` runs on the current stack).
- **Why paging guard pages come later (Experiment 13)**: With paging enabled (`CR0.PG = 1`), placing an unmapped (`P = 0`) 4 KiB guard page directly below every kernel stack—together with a separate `#DF` TSS task gate—causes *any* out-of-bounds stack push or large skip to fault immediately at the exact offending instruction instead of relying on periodic polling of a 4-byte canary.
- **Why `proc_free()` does not zero the whole 8 KiB stack**: Kernel stacks are never mapped or exposed to user space, stack frames are overwritten on the next ring-3 trap, and `proc_alloc()` re-arms `kstack_base` with `KSTACK_CANARY`. Zeroing 8 KiB on every process exit would burn ~2000 cycles unnecessarily; clearing the 104-byte `struct pcb` (including `magic = 0`) suffices.

---

## 8. The Info-Leak Lesson (`proc_fill_info` & Buffer Poisoning)

Exporting raw kernel structs—or even copying a `struct proc_info` without first zeroing padding/tail bytes—can leak kernel memory or stale PCB contents across process boundaries:
1. **`proc_fill_info()` zeroes first**: `kmemset(out, 0, sizeof(*out))` runs *before* any field is populated, `reserved0` is explicitly `0`, and `kstrnlen(p->name, PROC_NAME_LEN - 1U)` copies only up to the first NUL byte. Even if `p->name` held stale non-zero bytes after its NUL terminator in the PCB, those bytes remain `0` in `out->name`.
2. **Why `test_pcb` and `evil_procinfo` poison with `0xAA`**: If `proc_fill_info()` or `sys_procinfo()` skipped zeroing `reserved0` or the tail of `name[16]`, a buffer pre-filled with `0xAA` would still contain `0xAA` in uninitialized bytes (and `evil_procinfo` additionally verifies bytes `40..63` of its 64-byte buffer remain `0xAA`, proving `copy_to_user` wrote no more than `sizeof(struct proc_info)` = 40 bytes, and verifies error calls leave all 64 bytes untouched).

---

## 9. `sys_procinfo` ABI & Error Table

```c
int sys_procinfo(pid_t pid, struct proc_info *buf, size_t buf_len); /* SYS_PROCINFO = 6 */
```

Validation order in `sys_procinfo_handler()`:
1. `buf_len != sizeof(struct proc_info)` (`40`) -> **`-EINVAL`**
2. `uaccess_translate(&space, user_buf, buf_len, &linear) != 0` (NULL, `< USER_CODE_OFFSET`, `>= USER_SIZE`, or straddling end) -> **`-EFAULT`**
3. `proc_find(pid) == NULL` -> **`-ESRCH`**
4. Populate stack `struct proc_info` via `proc_fill_info()` and `copy_to_user()` -> **`0`**

On any error, `copy_to_user()` is not invoked and the user buffer remains completely unchanged.

---

## 10. Threat Model Additions (Experiment 6)

- **Mitigated / Added**:
  - **PCB corruption detection**: `PCB_MAGIC` + slot-pointer cross-checks on every PCB accessor (`PANIC` on tampering).
  - **Kernel stack overflow detection**: Per-process 8 KiB kernel stack with `KSTACK_CANARY` checked on PIT ticks, exit, and `proc_free()`.
  - **Per-process slot isolation**: Disjoint 1 MiB segmented physical slots (`0x00400000 + (k-1)*0x100000`) plus per-slot zeroing before image load (`TEST_PCB_SLOTS`).
  - **Sanitized `sys_procinfo` export**: Zero-filled 40-byte ABI struct; strict `buf_len == 40`, `uaccess_translate()` before lookup, and `-ESRCH`/`-EINVAL`/`-EFAULT` without modifying user buffer.
  - **Hardware NMI resilience**: Vector 2 handled before ring check (`iret`), so a hardware NMI cannot kill a user process or panic the kernel.
- **Pending / Accepted Risks (Deferred)**:
  - **Information disclosure via `sys_procinfo`**: Experiment 6 permits any ring-3 process to query any live PID (`0..N`) for its `ppid`, `state`, `cpu_ticks`, `created_tick`, and `name`. Deferred to Phase B capability checks (`CAP_PROC_INFO` / same-UID / parent-child policy).
  - **Unmapped kernel stack guard pages & `#DF` TSS** (Experiment 13 / Hardening).
  - **Paging / per-page `W^X` / multi-process concurrent execution** (Experiments 9 & 13).

---

## 11. `TEST_*` Compile-Time Blocks Inventory

| Macro | Location | Purpose |
|-------|----------|---------|
| `TEST_BUILD` | `boot/*.S`, `kernel/arch/x86/entry.S`, `kernel/arch/hal.h`, `kernel/arch/x86/hal.c`, `kernel/core/main.c`, `kernel/core/panic.c`, `kernel/core/exception.c` | Enables `ktest_exit` (`isa-debug-exit` `0x10->33`, `0x11->35`); absent from production `build/kernel.elf`. |
| `CONFIG_BOOT_SELFTESTS` | `kernel/include/config.h`, `kernel/core/main.c` | ADR-015 switch (`1` during Phase A development; set `0` in Phase B hardening builds). |
| `TEST_USER_SUITE` | `kernel/arch/x86/user_images.S`, `kernel/core/user_images.c`, `kernel/include/user.h`, `kernel/core/user.c`, `kernel/core/main.c` | Embeds the 11 hostile user programs (`evil_cli..evil_syscalls, evil_procinfo`) and enables `user_run_keep_zombie()`. |
| `TEST_PCB_SLOTS` | `kernel/core/main.c` | Keeps process A as a zombie in slot 1 (`0x00400000`), paints `0xA5` in its unused upper region, runs process B in slot 2 (`0x00500000`), verifies A's pattern intact, then reaps both (`exp06_suite`). |
| `TEST_KSTACK_SMASH` | `kernel/core/main.c` | Allocates a PCB, overwrites `kstack_base` canary with `0xDEADBEEF`, calls `proc_free()`, and verifies `"kernel stack overflow detected (pid 3)"` panic (`exp06_kstack`). |
| `TEST_TRIGGER_NMI` | `kernel/core/main.c` | Executes `int $2` at ring 0 after self-tests and verifies `"NMI received (ignored)"` followed by `"Kernel halted."` (`exp06_nmi`). |
| `TEST_PANIC`, `TEST_TRIGGER_DIVZERO`, `TEST_TRIGGER_GP` | `kernel/core/main.c` | Exp 4b/5a kernel panic and ring-0 exception dump hooks. |
| `TEST_POISON_RAM`, `TEST_BAD_BOOT_MAGIC`, `TEST_STOP_AFTER_PM`, `TEST_DISABLE_A20`, `TEST_FORCE_NO_E820`, `TEST_FORCE_A20_FAIL`, `TEST_FORCE_DISK_ERROR` | `boot/stage2.S`, `boot/boot.inc` | Exp 3/4a/4b bootloader negative and poison test hooks. |

---

## 12. Bugs Found and Fixed During Experiment 6

1. **64-bit host `size_t` collision in `<myos/types.h>`**: `<myos/types.h>` defines `typedef uint32_t size_t;` for the 32-bit i386 ABI, which clashes with 64-bit `<stddef.h>` when host ASan/UBSan unit tests include kernel headers. Kept `<myos/procinfo.h>` and `<myos/procstate.h>` dependent only on `<stdint.h>` and `<stddef.h>`, and removed the duplicate `ESRCH` macro from `<myos/types.h>` after promoting `ESRCH = 3` into `<myos/errno.h>`.
2. **`kstack_base` / `kstack_top` pointer truncation on 64-bit host unit tests**: Storing kernel stack pointers as `uint32_t` would truncate 64-bit `.bss` addresses when running `test_pcb` under ASan/UBSan on x86_64. Used `uintptr_t` for `kstack_base` and `kstack_top` in `struct pcb` (32-bit on i386, 64-bit on x86_64 host).
3. **`pkill -f qemu-system-i386` self-matching the invoking shell**: Combining `pkill -f qemu-system-i386` in the same `bash -c` command line that spawns or references `qemu-system-i386` kills the parent shell. Separated QEMU cleanup or used bracket-escaped/separate invocation.
4. **Preserve `exp04b_panic` line 260 in `kernel/core/main.c`**: Adding `#include "config.h"` and `#include "core/pcb.h"` at the top of `main.c` shifted `PANIC("test panic %d", 42)` off line 260; balanced blank lines above `kmain()` so line 260 stayed exact.

---

## 13. Viva Study Q&A (15 Questions)

1. **What is the difference between a program and a process?**
   A program is passive code and static data (`hello.bin`), whereas a process is an active running instance represented by a `struct pcb` with its own PID, state, memory slot, kernel stack, and CPU accounting.
2. **Why does MyOS use a static 16-entry `proc_table` instead of `malloc`?**
   Kernel dynamic memory allocation (`kmalloc`) does not exist until Experiment 12. A fixed `.bss` array (`MAX_PROCS = 16`) gives deterministic memory usage and cannot fail due to heap fragmentation.
3. **Why do `parent`, `first_child`, and `next_sibling` store integer indices instead of `struct pcb *` pointers?**
   Slot indices (`[-1, 15]`) are trivially bounds-checked, cannot become dangling kernel pointers if a slot is reallocated, and are easy to audit and serialize in debugging dumps.
4. **Why are PIDs monotonic and never reused even when slots are reused lowest-free-first?**
   Reusing a PID immediately after `proc_free()` causes stale-PID aliasing (e.g., a parent signaling or querying an old PID and hitting an unrelated new process). Slot reuse keeps memory bounded while monotonic PIDs keep identity unambiguous.
5. **What happens if the 32-bit PID counter would wrap?**
   `proc_alloc()` checks `s_next_pid == 0U` (set after `UINT32_MAX` is consumed) and returns `NULL` instead of wrapping to PID `0` (reserved for the kernel) or aliasing live PIDs; `user_run()` returns `-ENOMEM`.
6. **Why is the kernel represented as PID 0 in `proc_table[0]`?**
   Making the kernel process `0` (`"kernel"`, `PROC_RUNNING`) guarantees `proc_current()` is never `NULL` after `proc_init()`, provides a valid parent (`ppid = 0`) for user processes, and lets `sys_procinfo(0, ...)` work uniformly.
7. **How does MyOS isolate two processes' memory slots in Experiment 6 without paging?**
   Slot `k` (`1..15`) maps to physical `[0x00400000 + (k - 1) * 0x100000, +1 MiB)`. Before `usermode_enter_asm()` executes `iret`, `gdt_set_user_base(slot_base)` updates GDT entries 3 and 4 (`USER_CS`, `USER_DS`), and `usermode_enter_asm()` reloads segment registers to latch the new base.
8. **Why must `gdt_set_user_base()` disable interrupts while updating GDT entries 3 and 4?**
   An IRQ arriving halfway between updating `GDT[3]` and `GDT[4]` (or racing with another update) could observe inconsistent user code/data descriptor bases. `hal_irq_save()`/`hal_irq_restore()` makes the two-entry rewrite atomic on uniprocessor x86.
9. **Why does each user process need its own 8 KiB kernel stack instead of sharing one global `tss_kernel_stack`?**
   When concurrency/context switching arrives (Exp 9), a process blocked or preempted inside a syscall has live ring-0 frames on its kernel stack. Giving each PCB its own `proc_kstacks[slot][8192]` and setting `TSS.esp0 = kstack_top` prepares per-process trap stacks now.
10. **What does `KSTACK_CANARY = 0x4B53544B` detect, and what can bypass it?**
    It detects downward stack growth reaching the lowest 4 bytes of the 8 KiB kernel stack (checked on PIT ticks, exit, and `proc_free()`). It cannot detect a huge stack frame allocation that jumps past `kstack_base` without touching the canary word, nor intra-frame buffer overflows above `kstack_base` — which is why Experiment 13 adds unmapped paging guard pages.
11. **Why does `proc_free()` wipe `struct pcb` with `kmemset` but NOT zero the 8 KiB kernel stack?**
    Kernel stacks are never mapped into user space (no info leak to userland), stack frames are overwritten on subsequent traps, and `proc_alloc()` re-writes `KSTACK_CANARY` at `kstack_base`. Clearing the 104-byte PCB (`magic = 0`) is enough to invalidate the slot cheaply.
12. **Why does `proc_fill_info()` zero the entire `struct proc_info` first and copy `name` only up to the first NUL?**
    Zeroing first ensures `reserved0` and every byte after the first NUL in `name[16]` are `0`, preventing stale PCB bytes or kernel stack garbage from leaking to user space (verified by poisoning test buffers with `0xAA`).
13. **What is the validation order in `sys_procinfo()`, and why does order matter?**
    It checks `buf_len == 40` (`-EINVAL`), then `uaccess_translate()` (`-EFAULT`), then `proc_find(pid)` (`-ESRCH`), before `proc_fill_info()` and `copy_to_user()`. Validating the user buffer *before* touching PCB state or copying ensures an invalid buffer cannot crash the kernel, probe PCB existence, or get partially overwritten.
14. **Why does `exception_handler()` handle NMI (vector 2) before checking `tf->cs & 3`?**
    An NMI is an asynchronous external hardware interrupt, not a fault caused by the interrupted code. If an NMI arrives while ring-3 code happens to be running, killing the user program as a `USER FAULT` would be wrong; printing `"NMI received (ignored)\n"` and returning via `iret` resumes whatever ring was interrupted.
15. **What happens in `user_run()` when a user process exits, and what replaces that in Experiment 8?**
    `user_run()` sets state to `PROC_ZOMBIE`, records `exit_status`, restores `proc_current()` to kernel PID 0, checks the stack canary, and immediately calls `proc_free()` to reap the slot. In Experiment 8 (`sys_fork`/`sys_wait`), the process remains `ZOMBIE` after exit until its parent explicitly reaps it via `wait()`.
