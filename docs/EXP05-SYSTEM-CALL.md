# Experiment 5a: Interrupts, Exceptions, Timer, and System Call Dispatcher

## Lab Requirement
> "Experiment 5. System Call: Implement first system call to expand the functionalities of MyOS."

Experiment 5a builds the kernel's interrupt and system call foundation at ring 0: an x86 IDT (`256` gates, `49` active), macro-generated AT&T ISR stubs and `struct trapframe`, a CPU exception handler with decoded `#GP`/`#PF` diagnostics and full register dump, remapped 8259A PICs (`0x20`/`0x28`), a `100 Hz` 8254 PIT tick, and an `int $0x80` system call dispatcher with overflow-safe `uaccess` validation (`sys_write`, `sys_getpid`, `sys_ticks`). Ring 3 user mode, TSS, and user binaries follow in Experiment 5b.

---

## 1. Interrupts vs. Exceptions vs. Traps (and Faults vs. Aborts)

| Mechanism | Trigger | Synchronous? | Saved `EIP` Points To | Example |
|-----------|---------|--------------|------------------------|---------|
| **Interrupt (IRQ)** | External hardware signal (PIC/APIC) or NMI | Asynchronous | Next instruction to execute | IRQ0 PIT timer (`vector 32`) |
| **Fault (Exception)** | CPU detects error *before* or *during* instruction | Synchronous | The **faulting instruction** (restartable) | `#DE` divide error (`0`), `#GP` (`13`), `#PF` (`14`) |
| **Trap (Exception / `int`)** | Programmatic trap or instruction completing | Synchronous | The **next instruction** after the trap | `#BP` `int3` (`3`), `int $0x80` syscall (`0x80`) |
| **Abort (Exception)** | Severe unrecoverable hardware/nested failure | Synchronous | Imprecise / cannot reliably restart | `#DF` Double Fault (`8`), `#MC` Machine Check (`18`) |

---

## 2. IDT Gate Descriptor Layout & Vector `0x80` Worked Example

Per Intel SDM Vol. 3A, Section 6.11, each 32-bit IDT gate descriptor is 8 bytes (no bitfields; encoded explicitly in `idt_encode_gate()` in `kernel/arch/x86/idt.c`):

```
63                                  48 47 46 45 44 43       40 39       32
+-------------------------------------+--+-----+--+-----------+-----------+
|           offset[31:16]             |P | DPL |0 | GateType  |   zero    |
+-------------------------------------+--+-----+--+-----------+-----------+
31                                  16 15                                0
+-------------------------------------+-----------------------------------+
|         segment selector            |           offset[15:0]            |
+-------------------------------------+-----------------------------------+
```

- `P` (bit 47): Present (`1` for active gates, `0` for unused vectors).
- `DPL` (bits 46..45): Descriptor Privilege Level (`0` for hardware exceptions/IRQs `0..47`, `3` for `int $0x80` so ring 3 user code in Exp 5b can invoke it).
- `S` (bit 44): Always `0` for system/gate descriptors.
- `GateType` (bits 43..40): `0xE` (`1110b`) = 32-bit Interrupt Gate; `0xF` (`1111b`) = 32-bit Trap Gate.

### Worked Byte Computation for Vector `0x80` (Sample Address `0x00101234`, Selector `0x08`, DPL `3`)

1. `offset_low` = `0x00101234 & 0xFFFF` = `0x1234` -> little-endian bytes `34 12`
2. `selector` = `GDT_KERNEL_CS` = `0x0008` -> little-endian bytes `08 00`
3. `zero` = `0x00` -> byte `00`
4. `type_attr` = `(P=1 << 7) | (DPL=3 << 5) | (S=0 << 4) | 0xE` = `0x80 | 0x60 | 0x0E` = `0xEE` -> byte `EE`
5. `offset_high` = `(0x00101234 >> 16) & 0xFFFF` = `0x0010` -> little-endian bytes `10 00`

Resulting 8 bytes in memory (verified by `tests/unit/test_idt_encode.c`):
`34 12 08 00 00 EE 10 00`

---

## 3. Interrupt Gate vs. Trap Gate (`IF` Handling)

- **Interrupt Gate (`0xE`)**: When the CPU vectors through an interrupt gate, it automatically **clears `EFLAGS.IF` (`IF = 0`)** after pushing the old `EFLAGS` onto the stack. External maskable IRQs cannot preempt early stub entry before segment registers and the trapframe are saved. `iret` pops the saved `EFLAGS`, restoring `IF`.
- **Trap Gate (`0xF`)**: Leaves `EFLAGS.IF` unchanged on entry.

MyOS uses **32-bit Interrupt Gates** for all `49` active entries (`0..47` with `0x8E`, `0x80` with `0xEE`) so every trap enters `isr_common_stub` deterministically with interrupts disabled (`IF = 0`).

---

## 4. Protected-Mode Exceptions (Vectors `0..31`) & Error Codes

Per Intel SDM Vol. 3A, Table 6-1 ("Protected-Mode Exceptions and Interrupts"), vectors `8, 10, 11, 12, 13, 14, 17, 21, 30` push a 32-bit CPU error code automatically. For all other vectors, `ISR_NOERR` in `kernel/arch/x86/isr.S` pushes a dummy `0` so `struct trapframe` is identical everywhere.

| Vector | Mnemonic & Name | Type | Error Code? | Source |
|--------|-----------------|------|-------------|--------|
| 0 | `#DE` Divide Error | Fault | No | `ISR_NOERR 0` |
| 1 | `#DB` Debug Exception | Fault/Trap | No | `ISR_NOERR 1` |
| 2 | NMI Interrupt | Interrupt | No | `ISR_NOERR 2` |
| 3 | `#BP` Breakpoint | Trap | No | `ISR_NOERR 3` |
| 4 | `#OF` Overflow | Trap | No | `ISR_NOERR 4` |
| 5 | `#BR` BOUND Range Exceeded | Fault | No | `ISR_NOERR 5` |
| 6 | `#UD` Invalid Opcode | Fault | No | `ISR_NOERR 6` |
| 7 | `#NM` Device Not Available | Fault | No | `ISR_NOERR 7` |
| 8 | `#DF` Double Fault | Abort | **Yes** (`0`) | `ISR_ERR 8` |
| 9 | Coprocessor Segment Overrun | Fault | No | `ISR_NOERR 9` |
| 10 | `#TS` Invalid TSS | Fault | **Yes** | `ISR_ERR 10` |
| 11 | `#NP` Segment Not Present | Fault | **Yes** | `ISR_ERR 11` |
| 12 | `#SS` Stack-Segment Fault | Fault | **Yes** | `ISR_ERR 12` |
| 13 | `#GP` General Protection | Fault | **Yes** | `ISR_ERR 13` |
| 14 | `#PF` Page Fault | Fault | **Yes** | `ISR_ERR 14` |
| 15 | Reserved | — | No | `ISR_NOERR 15` |
| 16 | `#MF` x87 FPU Floating-Point Error | Fault | No | `ISR_NOERR 16` |
| 17 | `#AC` Alignment Check | Fault | **Yes** (`0`) | `ISR_ERR 17` |
| 18 | `#MC` Machine Check | Abort | No | `ISR_NOERR 18` |
| 19 | `#XM` SIMD Floating-Point Exception | Fault | No | `ISR_NOERR 19` |
| 20 | `#VE` Virtualization Exception | Fault | No | `ISR_NOERR 20` |
| 21 | `#CP` Control Protection Exception | Fault | **Yes** | `ISR_ERR 21` |
| 22–29 | Reserved | — | No | `ISR_NOERR 22..29` |
| 30 | `#SX` Security Exception | Fault | **Yes** | `ISR_ERR 30` |
| 31 | Reserved | — | No | `ISR_NOERR 31` |

---

## 5. Trap Frame Layout & Exception Dump Format

Defined once in `kernel/arch/x86/trapframe.h` and shared with `kernel/arch/x86/isr.S`:

```
Low Address [ESP]
  +0x00 ( 0) : gs           <-- pushed by isr_common_stub
  +0x04 ( 4) : fs
  +0x08 ( 8) : es
  +0x0C (12) : ds
  +0x10 (16) : edi          <-- pushed by pushal
  +0x14 (20) : esi
  +0x18 (24) : ebp
  +0x1C (28) : esp_dummy    (ESP right before pushal = frame + 48)
  +0x20 (32) : ebx
  +0x24 (36) : edx
  +0x28 (40) : ecx
  +0x2C (44) : eax
  +0x30 (48) : vector       <-- pushed by ISR_NOERR / ISR_ERR stub
  +0x34 (52) : error_code   <-- CPU or stub dummy $0
  +0x38 (56) : eip          <-- CPU hardware frame
  +0x3C (60) : cs
  +0x40 (64) : eflags
  +0x44 (68) : useresp      <-- CPU ONLY on ring 3 -> ring 0 trap (5b)
  +0x48 (72) : ss           <-- CPU ONLY on ring 3 -> ring 0 trap (5b)
High Address (total 76 bytes; 68 bytes active on ring 0 traps)
```

### Exception Output Format (`kernel/core/exception.c`)

Printed in white-on-red on VGA and mirrored over COM1 serial:
1. `*** CPU EXCEPTION ***`
2. `Vector: <num> (<name>)`
3. `Error code: 0x<8-hex>`
4. Optional decode line:
   - For `#GP` (13): `#GP decode: index=0x<4-hex> table=<GDT|LDT|IDT> ext=<0|1>`
   - For `#PF` (14): `#PF decode: cr2=0x<8-hex> present=<0|1> write=<0|1> user=<0|1> reserved=<0|1> fetch=<0|1>`
5. Fixed-order register dump (`NAME=0x%08x`, where `ESP` is `tf->esp_dummy`, the frame stack pointer):
   - Line 1: `EAX=0x... EBX=0x... ECX=0x... EDX=0x...`
   - Line 2: `ESI=0x... EDI=0x... EBP=0x... ESP=0x...`
   - Line 3: `EIP=0x... CS=0x... EFLAGS=0x...`
   - Line 4: `DS=0x... ES=0x... FS=0x... GS=0x...`
   - Line 5: `CR0=0x... CR2=0x... CR3=0x... CR4=0x...`
6. `System halted.` (in `TEST_BUILD`, calls `ktest_exit(0x11)` -> exit `35`, then `hal_halt()`).

---

## 6. Full Path of `int $0x80`

1. **Caller (`syscall_call.h`)**: Loads `EAX = syscall_num`, `EBX..EDX = args 1..3`, executes `int $0x80`.
2. **CPU Hardware**: Checks `IDT[0x80]` (`DPL = 3 >= CPL`), pushes `EFLAGS`, `CS`, `EIP` (plus `SS`/`ESP` on ring 3 traps in 5b), clears `EFLAGS.IF` (interrupt gate), and jumps to `isr_stub_0x80`.
3. **ISR Stub (`isr.S`)**: Pushes dummy `error_code = 0`, pushes `vector = 0x80`, jumps to `isr_common_stub`, which pushes `pushal` + `ds/es/fs/gs`, loads `KERNEL_DS` (`0x10`), executes `cld`, saves `struct trapframe *tf` in `%ebx`, aligns `%esp` to 16 bytes, pushes `%ebx`, and calls `isr_dispatch(tf)`.
4. **Dispatcher (`irq.c` -> `syscall.c`)**: `isr_dispatch` routes `tf->vector == 0x80` to `syscall_dispatch(tf)`. `syscall_dispatch` bounds-checks `tf->eax`, packs `{ebx, ecx, edx, esi, edi, ebp}`, calls the table handler, and stores the return value (or `-errno`) in `tf->eax`.
5. **Return (`isr.S`)**: Restores `%esp = %ebx`, pops `gs, fs, es, ds`, executes `popal` (picking up the new `EAX` return value while restoring all other GPRs), skips `vector + error_code` (`addl $8, %esp`), and executes `iret`, restoring `EIP`, `CS`, and `EFLAGS` (`IF`).

---

## 7. 8259A PIC Remapping, EOI, and Spurious IRQs

- **Why remap**: IBM PC BIOS initializes Master PIC at vector base `0x08` (`IRQ 0..7 -> vectors 8..15`). In protected mode, vectors `8..15` collide with Intel CPU exceptions (`#DF`, `#TS`, `#NP`, `#SS`, `#GP`, `#PF`). `pic_init()` runs the full `ICW1..ICW4` sequence with `io_wait()` (writes `0` to diagnostic port `0x80` for a ~`1 us` ISA delay) to remap Master `IRQ 0..7 -> 0x20..0x27` and Slave `IRQ 8..15 -> 0x28..0x2F` (cascaded on `IRQ2`), and masks all lines except `IRQ0` (`0xFE` / `0xFF`).
- **EOI**: Normal `IRQ 0..7` sends `0x20` to Master (`0x20`). Slave `IRQ 8..15` sends `0x20` to Slave (`0xA0`) first, then Master (`0x20`).
- **Spurious IRQs**: If an IRQ glitches before the CPU acknowledges it, the 8259A reports `IRQ7` (master) or `IRQ15` (slave) with the corresponding bit `7` (`0x80`) **clear** in its In-Service Register (`OCW3 = 0x0B`):
  - Spurious `IRQ7`: do **not** send EOI.
  - Spurious `IRQ15`: send EOI **only** to Master (because Master saw cascade `IRQ2` assert), not to Slave.

---

## 8. 8254 PIT Math & Why `sti` Is Enabled Last

- **PIT Math (`kernel/drivers/pit.c`)**: Base oscillator is `1,193,182 Hz` (`14.31818 MHz / 12`). For `100 Hz`:
  `divisor = round(1193182 / 100) = 11932` (`0x2E9C`) -> actual frequency = `1193182 / 11932 = 99.9985 Hz`.
  Channel `0` runs in Mode `3` (square wave, command `0x36`), incrementing `volatile uint32_t g_ticks` on `IRQ0` before `irq_dispatch` sends EOI.
- **Why `sti` only at the end**: Enabling interrupts before `idt_init()`, `pic_init()`, and `pit_init()` complete would send the first PIT/BIOS IRQ through an uninitialized IDT or unremapped PIC (triple fault or misrouted exception vector). Interrupts remain disabled (`IF=0`) until all three are initialized, then `hal_irq_enable()` (`sti`) runs and `wait_for_timer_ticks(10)` uses `sti; hlt` in a bounded loop.

---

## 9. System Call ABI, `uaccess`, `errno`, and `copy_from_user` Rules

- **Linux-style i386 ABI**: `int $0x80`, `EAX = syscall number`, `EBX..EBP = args 1..6`, return value in `EAX` (`-errno` on error), all other registers preserved. Chosen because register arguments avoid reading unvalidated user stack pointers on entry.
- **`errno` Design (`<myos/errno.h>`)**: Syscalls return non-negative values on success and negative POSIX codes (`-EPERM`, `-EBADF`, `-EFAULT`, `-EINVAL`, `-ENOSYS`, etc.) on error, keeping kernel error returns compact and unambiguous in one 32-bit register.
- **Why Every User Pointer Must Be Validated**: Without validation, a user caller can trick the kernel into acting as a **confused deputy** — passing a kernel address (e.g. `0x100000` or kernel secrets) to `sys_write` to disclose kernel memory, or passing an unmapped/kernel address to a write syscall to corrupt kernel state.
- **The `addr + len` Integer Overflow Trap**: Checking `addr >= low && addr + len <= high` naively fails when `addr = 0xFFFFFFF0, len = 0x20` wraps around 32-bit `0x100000010 -> 0x10` (`<= high`)! `uaccess_range_ok()` rejects `NULL`, `low >= high`, `addr < low`, `addr > high`, handles `len == 0` explicitly (allowed iff `addr` lies in `[low, high]`), and computes `addr + len` with `ksafe_add_uptr()` (`__builtin_add_overflow`).
- **Rules for `copy_from_user`**:
  1. Never dereference a user-supplied pointer outside `copy_from_user()`.
  2. Reject `dst == NULL` or `n > dst_size` with `-EINVAL`.
  3. Validate `[user_src, user_src + n)` against `[UACCESS_LOW, UACCESS_HIGH]` (`0x200000..0x300000` test window in 5a; redefined for user segments in 5b) returning `-EFAULT` on failure.
  4. `sys_write(fd, buf, len)` copies via a `256`-byte kernel stack buffer in chunks up to `MAX_WRITE_LEN = 4096`. For the `4096`-byte validation case in `kmain`, we chose to call real `sys_write(1, 0x200000, 4096)` (a 64-line `'='` pattern) rather than adding a `#ifdef TEST_BUILD` silent fd so production `syscall.c` needs zero test-only branches.

---

## 10. Known Limitations (Experiment 5a)

1. **Double-fault (`#DF`, vector 8) runs on the current kernel stack**: A kernel stack overflow will triple-fault; deferred to the hardening phase (guard pages + task gate / separate TSS).
2. **Ring-0 only until Experiment 5b**: `kmain` exercises `int $0x80` from ring 0 against the `[0x200000, 0x300000]` test window. Real ring-3 execution, TSS `ESP0`, and user segments arrive in Exp 5b.
3. **Console `fd 1` and `fd 2` share VGA + COM1**: `stderr` (`fd = 2`) prints to the same console until a VFS/fd table is added.

---

## 11. `TEST_*` Compile-Time Blocks Inventory

| Macro | Location | Purpose |
|-------|----------|---------|
| `TEST_BUILD` | `boot/*.S`, `kernel/arch/x86/entry.S`, `kernel/arch/hal.h`, `kernel/arch/x86/hal.c`, `kernel/core/main.c`, `kernel/core/panic.c`, `kernel/core/exception.c` | Enables `ktest_exit` (`isa-debug-exit` `0x10->33`, `0x11->35`); zero symbols in production `build/kernel.elf` |
| `TEST_PANIC` | `kernel/core/main.c` | Triggers `PANIC("test panic %d", 42)` (`exp04b_panic`) |
| `TEST_TRIGGER_DIVZERO` | `kernel/core/main.c` | Loads deterministic registers + `test_fault_stack` and executes `divl %ecx` (`ECX=0`) at `test_fault_site_div` (`exp05a_divzero`) |
| `TEST_TRIGGER_GP` | `kernel/core/main.c` | Loads deterministic registers + `test_fault_stack` and loads invalid selector `0x58` into `%ds` at `test_fault_site_gp` (`exp05a_gp`) |
| `TEST_POISON_RAM`, `TEST_BAD_BOOT_MAGIC`, `TEST_STOP_AFTER_PM`, `TEST_DISABLE_A20`, `TEST_FORCE_NO_E820`, `TEST_FORCE_A20_FAIL` | `boot/stage2.S` | Exp 4a/4b stage-2 negative and poison test hooks |
| `TEST_FORCE_DISK_ERROR` | `boot/boot.inc` | Exp 3 disk retry failure hook |

---

## 12. Bugs Found and Fixed During Experiment 5a

1. **Blanket `NOLINT` and missing `--header-filter` in lint**: `kernel/lib/compiler_support.c:15` had an untyped blanket `/* NOLINT: ... */` comment, and `Makefile` invoked `clang-tidy` without `--header-filter`, silently skipping checks on project headers. Removed the blanket `NOLINT`, added `--header-filter='(^|/)(kernel|include|user)/'`, and documented every narrow suppression in [docs/LINT-SUPPRESSIONS.md](LINT-SUPPRESSIONS.md).
2. **`clang-tidy` `misc-include-cleaner` and `bugprone-easily-swappable-parameters` findings**:
   - `kernel/arch/x86/idt.c` initially omitted `<stddef.h>` for `NULL`.
   - `print_pf_decode(uint32_t err, uint32_t cr2)` in `exception.c`, `pic_read_masks(uint8_t *, uint8_t *)` in `pic.c`, and `sys_write_impl(int32_t, uintptr_t, size_t)` in `syscall.c` were refactored to pass `const struct trapframe *`, return `struct pic_masks`, and read `const struct syscall_args *` so no suppressions were needed.
3. **`cppcheck` `unreachableCode` on `noreturn` test triggers**: Marking `trigger_divzero_test`/`trigger_gp_test` as `noreturn` at the end of `kmain` caused `cppcheck` 2.13 to warn on `kmain`'s `#elif` structure; removing `noreturn` from those test-only wrappers (keeping `hal_halt()` inside them and `#else` around normal exit) eliminated the warning.
4. **Bash `&` precedence in early GDB helper command**: `make all && qemu ... & gdb ...` backgrounded `make all` alongside `qemu`, causing `gdb` to start before `build/kernel.elf` existed. Fixed by running `make all` synchronously first and starting only `qemu` in the background with `timeout 60 gdb -batch -x ...`.

---

## 13. Viva Study Q&A (15 Questions)

1. **What is the difference between a fault, a trap, and an interrupt?**
   An interrupt is asynchronous (external hardware via PIC), saving the next `EIP`. Faults and traps are synchronous exceptions: a fault saves the faulting instruction's `EIP` so it can be retried (`#DE`, `#GP`, `#PF`), while a trap saves the next `EIP` (`#BP`, `int $0x80`).
2. **Why is `vector 0x80` encoded with `DPL = 3` (`0xEE`) while `0..47` use `DPL = 0` (`0x8E`)?**
   The CPU compares `CPL <= gate.DPL` on software `int $n`. Hardware interrupts and exceptions ignore `DPL`, so `0..47` stay `DPL=0` (preventing ring-3 code from faking `int $0x20` or `int $0x0E`, which would `#GP`). `int $0x80` must be callable from ring 3 in Exp 5b, so it gets `DPL=3`.
3. **Why does MyOS use an Interrupt Gate (`0xE`) instead of a Trap Gate (`0xF`) for `int $0x80`?**
   An Interrupt Gate clears `EFLAGS.IF` automatically on entry, guaranteeing that a timer IRQ cannot preempt the stub before kernel segments and `struct trapframe` are set up.
4. **Why do `ISR_NOERR` stubs push a dummy `$0` error code?**
   Only 9 x86 exceptions (`8, 10, 11, 12, 13, 14, 17, 21, 30`) push an error code. Pushing a dummy `0` for all other vectors gives `isr_common_stub` and `struct trapframe` one uniform 76-byte stack layout.
5. **Why does `isr_common_stub` reload `DS/ES/FS/GS` with `0x10` (`KERNEL_DS`) and execute `cld`?**
   When user mode arrives in Exp 5b, data segments will hold user selectors (`DPL=3`), and user code might have set `DF=1` (`std`). Kernel C code requires flat kernel data segments (`0x10`) and `DF=0` per the System V i386 ABI.
6. **How does `isr_common_stub` guarantee 16-byte stack alignment at `call isr_dispatch`?**
   Even if the interrupted ring-0 code was mid-function with an unaligned `%esp`, `isr_common_stub` saves `tf` in callee-saved `%ebx`, masks `%esp` down with `andl $-16, %esp`, subtracts `12`, and pushes `%ebx` (4 bytes), so `%esp % 16 == 0` right at `call isr_dispatch`.
7. **Why can't we leave the 8259 PIC at its BIOS default offsets (`0x08`/`0x70`)?**
   Vectors `0x08..0x0F` overlap protected-mode CPU exceptions `#DF` (`8`) through `#PF` (`14`) and reserved vector `15`. An IRQ0 timer tick would look indistinguishable from a `#DF` Double Fault! Remapping to `0x20..0x2F` clears all 32 reserved CPU exception vectors.
8. **Why does `pic_init` write to port `0x80` between PIC commands?**
   Legacy 8259A controllers need a short recovery delay between consecutive `outb` writes. Writing `0` to the harmless BIOS POST diagnostic port `0x80` inserts one ISA bus cycle (~`1 us`) without affecting active hardware.
9. **How do we handle a spurious `IRQ7` vs. a spurious `IRQ15`?**
   Read the PIC's In-Service Register (`OCW3 = 0x0B`). If bit 7 (`0x80`) is 0, the IRQ was spurious: for master `IRQ7`, return without sending EOI; for slave `IRQ15`, send EOI only to the master PIC (which latched cascade `IRQ2`), not to the slave.
10. **Why is the PIT divisor `11932` for `100 Hz`, and why is `g_ticks` declared `volatile`?**
    The PIT input clock is `1,193,182 Hz`, so `1193182 / 100 = 11931.82 ≈ 11932` (`99.9985 Hz`). `g_ticks` is `volatile` because `pit_irq_handler` updates it asynchronously from interrupt context while `kmain` polls it in a loop; without `volatile`, `-O2` could hoist the read out of the loop and hang forever.
11. **Why must `sti` only run after `idt_init()`, `pic_init()`, and `pit_init()`?**
    Enabling `IF=1` earlier would let a pending PIT or BIOS IRQ arrive before the IDT or remapped PIC is ready, causing a triple fault or spurious exception.
12. **Why does `hal_wait_for_interrupt()` execute `sti; hlt` together?**
    By x86 architecture definition, `sti` delays enabling interrupts until *after* the next instruction completes, so `sti; hlt` atomically enables interrupts and enters sleep with no window for a lost wakeup before `hlt`.
13. **What is the `addr + len` integer overflow trap in pointer validation, and how does `uaccess_range_ok` prevent it?**
    A malicious caller passing `addr = 0xFFFFFFF0, len = 0x20` causes `addr + len` in 32-bit unsigned arithmetic to wrap around to `0x10`, bypassing naive `addr + len <= UACCESS_HIGH` checks. `uaccess_range_ok()` uses `ksafe_add_uptr()` (`__builtin_add_overflow`) to reject any wraparound.
14. **Why does `sys_write` copy user data in `256`-byte chunks into a kernel stack buffer?**
    It avoids both trusting/dereferencing user pointers directly during device I/O and allocating a `4096`-byte buffer on the 16 KiB kernel stack (preventing stack overflow).
15. **What happens if a kernel stack overflow occurs in Experiment 5a?**
    When the stack hits unmapped/invalid space or overflows into adjacent data, the CPU faults and tries to push the `#PF`/`#SS` frame onto the same broken stack, triggering `#DF` (Double Fault). Because `#DF` currently shares the kernel stack rather than using a hardware task gate / separate TSS, `#DF` also fails and the CPU triple-faults and resets.
