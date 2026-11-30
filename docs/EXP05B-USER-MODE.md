# Experiment 5b: Ring-3 User Mode, TSS, Segmented Sandbox, and Fault Containment

## Lab Requirement
> "Experiment 5. System Call: Implement first system call to expand the functionalities of MyOS."

Experiment 5a built the kernel-side IDT, PIC/PIT timer, exception handler, and `int $0x80` syscall dispatcher at ring 0. Experiment 5b isolates untrusted user programs at **ring 3 (`CPL=3`)** inside a segmented 1 MiB sandbox (`0x00400000..0x004FFFFF`), switches to a dedicated 8 KiB kernel stack via the x86 **Task State Segment (TSS)** on every trap/interrupt/syscall, translates and bounds-checks user offsets in `copy_from_user()`/`copy_to_user()`, enforces a PIT watchdog against infinite loops, and contains hostile user faults without crashing the kernel.

---

## 1. Privilege Rings, CPL / RPL / DPL, and Access Check Rules

IA-32 protected mode provides four privilege rings (`0` = highest / kernel, `3` = lowest / user). MyOS uses ring 0 (`CPL=0`) for the kernel and ring 3 (`CPL=3`) for user programs.

- **CPL (Current Privilege Level)**: Low 2 bits of `CS` (`CS & 3`) and `SS`. Holds `0` in kernel mode and `3` in user mode.
- **DPL (Descriptor Privilege Level)**: 2-bit privilege level encoded in a GDT/LDT segment descriptor or IDT gate descriptor.
- **RPL (Requested Privilege Level)**: Low 2 bits of a segment selector (`selector & 3`), e.g. `USER_CS = 0x18 | 3 = 0x1B`, `USER_DS = 0x20 | 3 = 0x23`.

### Hardware Access Checks (Intel SDM Vol. 3A, Sections 5.3, 5.5, 6.12.1.1)
1. **Data segment load (`DS`, `ES`, `FS`, `GS`, `SS`)**:
   - For `DS/ES/FS/GS`: CPU requires `max(CPL, RPL) <= DPL`. Thus ring-3 code (`CPL=3`) cannot load kernel data selector `0x10` (`DPL=0`), even if `RPL=0` (`max(3,0) = 3 > 0` -> `#GP(0x10)`).
   - For `SS`: CPU requires `CPL == RPL == DPL`.
2. **Code segment transfer (`CS`)**:
   - Non-conforming code segment: `CPL == DPL` for direct jumps/returns; privilege transitions happen only via call/interrupt/trap gates or `iret`.
3. **Software `int $n` via IDT**:
   - CPU requires `CPL <= IDT[n].DPL`. Hardware exceptions and external PIC IRQs bypass `IDT[n].DPL` so `0..47` use `DPL=0` (preventing ring-3 code from spoofing `int $0x21` -> `#GP`), while `int $0x80` uses `DPL=3` (`0xEE`).
4. **Privileged instructions & I/O**:
   - Instructions such as `cli`, `sti`, `hlt`, `lgdt`, `lidt`, `ltr`, and `mov %cr0` require `CPL == 0` (or `CPL <= IOPL` for `cli`/`sti` and `in`/`out`, where `EFLAGS.IOPL = 0` and TSS I/O permission bitmap denies all ports). Executing them at `CPL=3` raises `#GP(0)`.

---

## 2. Segmentation as a Sandbox (`USER_BASE`, `USER_SIZE`, Offset 0, Straddling Accesses)

Per ADR-013 (until paging in Experiment 13), MyOS isolates user programs using 32-bit segmentation:
- `USER_BASE = 0x00400000` (4 MiB physical, well above kernel `0x00100000` and Exp 5a window `0x00200000..0x00300000`).
- `USER_SIZE = 0x00100000` (1 MiB). With byte granularity (`G=0`) and `limit = 0x000FFFFF`, valid byte offsets within user `CS`/`DS`/`SS` are `[0x00000000, 0x000FFFFF]`.
- **Segment-relative user addresses**: All user pointers, `EIP`, and `ESP` are **offsets** within `[0, USER_SIZE)`, not flat physical addresses. The CPU hardware adds `USER_BASE` (`0x00400000`) to every user instruction fetch, data access, and stack push/pop.
- **Why offset `0` is left unused**: `USER_CODE_OFFSET = 0x1000` (first 4 KiB left empty and rejected by `uaccess_range_ok` / `uaccess_translate`) ensures user `NULL` (`0`) never aliases valid user code or data, and `uaccess` rejects `[0, 0x1000)` cleanly with `-EFAULT`.
- **Image cap & stack top**: `USER_MAX_IMAGE = 0x80000` (512 KiB) keeps user code/data far below `USER_STACK_TOP = USER_SIZE - 16` (`0x000FFFF0`, 16-byte aligned).
- **Why a straddling access faults**: Per Intel SDM Vol. 3A, Section 5.4, a multi-byte memory access of `k` bytes at offset `off` checks `off + (k - 1) <= limit`. Reading a 4-byte `dword` at `0x000FFFFE` touches bytes `0xFFFFE, 0xFFFFF, 0x100000, 0x100001`; `0x100001 > 0x000FFFFF`, so hardware raises `#GP(0)`.

---

## 3. Descriptor-Byte Derivation (User Segments & TSS)

Per Intel SDM Vol. 3A, Section 3.4.5 (Figure 3-8) and Section 7.2.2 (Figure 7-4), an 8-byte descriptor stores:
- Bytes `0..1`: `limit[15:0]` (LE)
- Bytes `2..3`: `base[15:0]` (LE)
- Byte `4`: `base[23:16]`
- Byte `5`: Access `[P(7) | DPL(6:5) | S(4) | Type(3:0)]`
- Byte `6`: `[G(7) | D/B(6) | L(5) | AVL(4) | limit[19:16](3:0)]`
- Byte `7`: `base[31:24]`

### User Code (`GDT[3]`, selector `0x18`, RPL 3 -> `0x1B`)
- `base = 0x00400000`: `base[15:0]=00 00`, `base[23:16]=40`, `base[31:24]=00`
- `limit = 0x000FFFFF`: `limit[15:0]=ff ff`, `limit[19:16]=0f`
- `access`: `P=1, DPL=3 (11b), S=1, Type=1010b (exec/read)` = `0xFA`
- `flags`: `G=0 (byte), D/B=1 (32-bit), L=0, AVL=0` = `0x40` -> byte 6 = `0x40 | 0x0F = 0x4F`
- **Resulting bytes**: `ff ff 00 00 40 fa 4f 00`

### User Data (`GDT[4]`, selector `0x20`, RPL 3 -> `0x23`)
- Same `base` (`0x00400000`), `limit` (`0x000FFFFF`), and `flags` (`0x40 -> 4f`)
- `access`: `P=1, DPL=3 (11b), S=1, Type=0010b (read/write)` = `0xF2`
- **Resulting bytes**: `ff ff 00 00 40 f2 4f 00`

### Sample TSS Descriptor (`GDT[5]`, selector `0x28`, sample `base = 0x00118800`, `limit = 0x67`)
- `limit = 0x0067` (`sizeof(struct tss) - 1 = 103`): `limit[15:0]=67 00`, `limit[19:16]=0`
- `base = 0x00118800`: `base[15:0]=00 88`, `base[23:16]=11`, `base[31:24]=00`
- `access`: `P=1, DPL=0, S=0 (system), Type=1001b (32-bit Available TSS)` = `0x89` (CPU sets busy bit to `0x8B` on `ltr`)
- `flags`: `G=0, D/B=0, L=0, AVL=0` = `0x00` -> byte 6 = `0x00`
- **Resulting bytes**: `67 00 00 88 11 89 00 00`

---

## 4. The Task State Segment (TSS)

Implemented in `kernel/arch/x86/tss.h` and `kernel/arch/x86/tss.c` (`struct tss`, 104 bytes):
- **Which fields matter**: MyOS uses software context switching (not hardware task switching), so only three fields are functionally consulted by the CPU on ring-3 -> ring-0 traps:
  1. `esp0` (offset `4`): Ring-0 stack pointer loaded on privilege-changing trap/IRQ/syscall (points to the top of the dedicated 8 KiB, 16-byte-aligned `tss_kernel_stack` in `.bss`).
  2. `ss0` (offset `8`): Ring-0 stack segment selector (`GDT_KERNEL_DS = 0x10`).
  3. `iomap_base` (offset `102`): Offset from TSS base to the I/O Permission Bitmap.
- **Why `esp0`**: The user `ESP` (`SS:ESP = 0x23:useresp`) cannot be trusted or used by the kernel on trap entry (it could be `0`, unmapped, or raced by user code). Loading `TSS.ss0:TSS.esp0` guarantees the CPU switches to a clean, kernel-owned ring-0 stack before pushing anything.
- **Why `iomap_base = sizeof(struct tss)` (`104`) denies port I/O**: Per Intel SDM Vol. 3A, Section 19.5.2, when `CPL > IOPL` (`3 > 0`), the CPU checks `TSS.iomap_base` against the TSS segment limit (`103`). Because `104 > 103` (beyond the limit), there is no valid permission bitmap, so every `in`/`out`/`ins`/`outs` at ring 3 immediately raises `#GP(0)`.

---

## 5. Privilege-Changing Interrupts, `iret` Entry, and Segment Registers

### What the CPU Pushes on Ring 3 -> Ring 0 Trap
When an interrupt, exception, or `int $0x80` occurs while `CPL=3`:
1. The CPU reads `TSS.ss0` (`0x10`) and `TSS.esp0` (`tss_kernel_stack` top) and switches to the kernel stack.
2. Onto that **new ring-0 stack** (`tss_kernel_stack`), the CPU pushes 5 dwords (20 bytes) — or 6 dwords (24 bytes) for error-code exceptions:
   `SS` (user `0x23`), `ESP` (user `ESP`), `EFLAGS`, `CS` (user `0x1B`), `EIP` (user offset), and (for vectors `8, 10, 11, 12, 13, 14, 17, 21, 30`) `error_code`.
3. `isr_common_stub` pushes `vector`, `pushal`, and `ds/es/fs/gs`, reloads `0x10` (`KERNEL_DS`), runs `cld`, and calls `isr_dispatch(tf)`.

### How `iret` Enters Ring 3 (`kernel/arch/x86/usermode.S`)
With interrupts disabled (`cli`), `usermode_enter_asm()` pushes the exact 5-dword frame onto the current ring-0 stack:
1. `SS = USER_DS (0x23)`
2. `ESP = USER_STACK_TOP (0x000FFFF0)`
3. `EFLAGS = 0x00000202` (`IF=1` so timer interrupts preempt user code; `IOPL=0` so ring 3 cannot run `cli`/`sti` or I/O; bit `1` reserved always-`1`)
4. `CS = USER_CS (0x1B)`
5. `EIP = USER_CODE_OFFSET + entry_offset (0x1000)`

Executing `iret` sees `(CS_on_stack & 3) > CPL` (`3 > 0`), pops all 5 dwords atomically, and begins executing at ring 3.

### Why `DS`, `ES`, `FS`, `GS` Must Be Loaded
`iret` only pops `CS` and `SS` (plus `EIP`, `EFLAGS`, `ESP`); it does **not** reload `DS/ES/FS/GS`. If left holding `KERNEL_DS` (`0x10`, `DPL=0`), the CPU automatically zeroes any data segment register whose `DPL < CPL` on return to ring 3, or any dereference in ring 3 would fault with a null selector. Loading `USER_DS` (`0x23`) into `DS/ES/FS/GS` before `iret` gives user code access to its 1 MiB data sandbox. Conversely, `isr_common_stub` saves user `DS/ES/FS/GS` and loads `KERNEL_DS` (`0x10`) on ring-0 entry, and `usermode_return_asm` reloads `KERNEL_DS` on `user_exit()`.

---

## 6. Full Life of a User System Call (`int $0x80`)

1. User code (`hello.c` via `user/libmyos/syscall.c`) places `SYS_WRITE` (`1`) in `EAX`, `fd=1` in `EBX`, segment-relative buffer offset in `ECX`, and `len` in `EDX`, then executes `int $0x80`.
2. CPU verifies `CPL (3) <= IDT[0x80].DPL (3)`, switches stack to `TSS.ss0:TSS.esp0` (`0x10:tss_kernel_stack_top`), pushes `SS, USERESP, EFLAGS, CS, EIP`, clears `IF` (Interrupt Gate), and jumps to `isr_stub_0x80`.
3. `isr_stub_0x80` pushes dummy `error_code = 0` and `vector = 0x80`; `isr_common_stub` saves GPRs and user segment selectors, loads `KERNEL_DS`, aligns `%esp`, and calls `isr_dispatch(tf)`.
4. `syscall_dispatch(tf)` checks `tf->cs & 3 == 3`, sets `ctx.from_user = true`, and invokes `sys_write_handler(&ctx, &args)`.
5. `sys_write_handler` selects `uspace { base=USER_BASE, low=USER_CODE_OFFSET, high=USER_SIZE }`, validates `fd`, `len <= MAX_WRITE_LEN`, calls `uaccess_translate()` / `copy_from_user()` in 256-byte stack chunks (computing `USER_BASE + user_offset` with overflow-checked arithmetic), prints to VGA + COM1, and stores bytes written (or `-errno`) in `tf->eax`.
6. `isr_common_stub` restores user `gs..ds` and GPRs (returning `tf->eax` in `EAX`), skips `vector + error_code`, and `iret` restores ring-3 `EIP, CS, EFLAGS, ESP, SS`.

---

## 7. `setjmp`-Like Kernel Context (`g_kernel_ctx`) and Safety

`user_run()` (`kernel/core/user.c`) uses a single-user `setjmp`/`longjmp`-style context (`g_kernel_ctx` in `kernel/include/user.h` + `kernel/arch/x86/usermode.S`):
1. `user_run()` validates `img`, zeroes the entire 1 MiB `[USER_BASE, USER_BASE + USER_SIZE)` sandbox (preventing residual data leaks), copies `img->data` to `USER_BASE + USER_CODE_OFFSET`, arms `tss_set_kernel_stack(tss_kernel_stack_top())` and `g_user_deadline`, and calls `usermode_enter_asm()`.
2. `usermode_enter_asm()` records `EFLAGS` (before `cli`), callee-saved registers (`ebx, esi, edi, ebp`), and `%esp` (on the 16 KiB boot `kernel_stack`, whose top `[%esp]` holds the return address back to `user_run()`) into `g_kernel_ctx`, then `iret`s to ring 3.
3. **Why it is safe (stack discipline)**: All traps while ring 3 executes run on the **separate** 8 KiB `tss_kernel_stack` via `TSS.esp0`, so `kernel_stack` below `g_kernel_ctx.esp` is untouched. When `sys_exit`, an exception, or the watchdog calls `user_exit(status)`, `usermode_return_asm(status)` disables interrupts, clears `g_user_running`, restores `KERNEL_DS`, restores `ebx..ebp` and `esp = g_kernel_ctx.esp`, restores `EFLAGS` (including `IF`), places `status` in `%eax`, and executes `ret` to return directly out of `usermode_enter_asm()` to `user_run()`'s caller.

---

## 8. PIT Watchdog and Preemption from Ring 3

User `EFLAGS` has `IF=1` (`0x202`) and `IOPL=0`, so user code cannot execute `cli` to block timer interrupts. At `100 Hz`, IRQ0 fires every `10 ms`, switching the CPU from ring 3 onto `tss_kernel_stack` and calling `pit_irq_handler(tf)`:
1. `pit_irq_handler` increments `g_ticks`.
2. If `user_is_running() && ((tf->cs & 3U) == 3U) && (next > user_deadline())` (where `g_user_deadline = start_ticks + USER_MAX_TICKS`, `50` ticks = `0.5 s`):
   - It sends EOI (`pic_send_eoi(PIT_IRQ)`) **first** because `user_exit()` never returns to `dispatch_hardware_irq()` (without EOI here, IRQ0 would remain masked/in-service forever!).
   - Prints `"USER KILLED: CPU time limit exceeded\n"`.
   - Calls `user_exit(USER_STATUS_WATCHDOG)` (`0x200`).

---

## 9. Hostile Suite Error Code Derivations (Intel SDM)

| Program | Faulting Instruction | Vector | Error Code | Intel SDM Derivation & Exit Status |
|---------|----------------------|--------|------------|------------------------------------|
| `evil_cli` | `cli` | `13` (`#GP`) | `0x00000000` | SDM Vol. 2 (`CLI`): `CPL (3) > IOPL (0)` raises `#GP(0)`. Status `0x100 \| 13 = 0x10d`. |
| `evil_out` | `outb %al, %dx` (`0x3F8`) | `13` (`#GP`) | `0x00000000` | SDM Vol. 3A §19.5: `CPL (3) > IOPL (0)` and `TSS.iomap_base (104) > limit (103)` raises `#GP(0)`. Status `0x10d`. |
| `evil_seg` | `movw %ax, %ds` (`0x10`) | `13` (`#GP`) | `0x00000010` | SDM Vol. 3A §5.3 & Fig. 6-7: `max(CPL=3, RPL=0) > DPL(0)` for GDT[2] (`0x10`) pushes selector error code `Index=2, TI=0, IDT=0, EXT=0` -> `(2 << 3) = 0x0010`. Status `0x10d`. |
| `evil_kmem` | `movl (%eax), %ebx` (`0x00100000`) | `13` (`#GP`) | `0x00000000` | SDM Vol. 3A §5.4 & Table 6-1: `DS` limit is `0xFFFFF` (`G=0`); accessing `[0x100000..0x100003]` exceeds limit -> `#GP(0)`. Status `0x10d`. |
| `evil_edge` | `movl (%eax), %ebx` (`0x000FFFFE`) | `13` (`#GP`) | `0x00000000` | SDM Vol. 3A §5.4: 4-byte read at `0xFFFFE` spans `0xFFFFE..0x100001`; high byte `0x100001 > 0xFFFFF` -> `#GP(0)`. Status `0x10d`. |
| `evil_int21` | `int $0x21` | `13` (`#GP`) | `0x0000010a` | SDM Vol. 3A §6.12.1.1 & Fig. 6-7: `IDT[0x21]` has `DPL=0 < CPL=3`; error code has `Index=0x21`, `IDT=1 (bit 1 = 2)`, `EXT=0` -> `(0x21 << 3) \| 2 = 0x010A`. Status `0x10d`. |
| `evil_div0` | `divl %ecx` (`ECX=0`) | `0` (`#DE`) | `0x00000000` | SDM Vol. 3A Table 6-1: Divide Error pushes no hardware error code (stub pushes dummy `0`). Status `0x100 \| 0 = 0x100`. |
| `evil_stack` | `pushl $0` (`ESP=0`) | `12` (`#SS`) | `0x00000000` | SDM Vol. 3A Table 6-1: `ESP` wraps to `0xFFFFFFFC > SS.limit (0xFFFFF)` -> `#SS(0)`. Status `0x100 \| 12 = 0x10c`. |
| `evil_loop` | `jmp .` | — (IRQ0) | — | Preempted by PIT watchdog when `g_ticks > g_user_deadline` (`50` ticks). Status `0x200`. |
| `evil_syscalls` | `int $0x80` bad args | — | — | Kernel rejects `-EBADF`, `-EFAULT` (NULL, `0x100000`, wrap `0xFFFFFFF0+0x20`), `-EINVAL` (`4097`), `-ENOSYS` (`0`, `5`, `0xFFFFFFFF`); exits `0x0`. |

---

## 10. Threat Model Update (Experiment 5b)

- **Mitigated in Experiment 5b**:
  - Ring-3 isolation (`CPL=3`): user code can no longer execute privileged CPU instructions (`cli`, `hlt`, `lgdt`, `lidt`), read/write arbitrary I/O ports (`0x3F8`, `0xF4` debug-exit, PIC/PIT), load ring-0 segment selectors (`0x08`/`0x10`), or spoof privileged interrupts (`int $0x21`).
  - Hardware memory containment: user accesses are confined to `[0x00400000, 0x00500000)`, and `uaccess_translate()` translates segment offsets to physical addresses with overflow checks while rejecting `[0, USER_CODE_OFFSET)` (`NULL` guard).
  - CPU DoS containment: `50`-tick (`0.5 s`) PIT watchdog terminates infinite loops (`USER_STATUS_WATCHDOG`).
  - Fault containment: ring-3 exceptions return control cleanly via `user_exit(0x100 | vec)` instead of panicking/halting the kernel.
- **Remaining Gaps (Deferred to Future Experiments)**:
  - **Single contiguous region / no paging**: Segmentation gives one 1 MiB region without per-page permissions (no `W^X`, no read-only `.rodata`, no guard page between user data and user stack) -> Experiment 13.
  - **Code and data share the same physical window**: Writable `USER_DS` and executable `USER_CS` cover the same `[USER_BASE, USER_BASE + USER_SIZE)` region -> Experiment 13.
  - **No per-process isolation yet**: Only one user program runs at a time in the single sandbox; multi-process PCBs, virtual address spaces, and scheduling arrive in Experiments 6–9 & 13.
  - **`#DF` (vector 8) runs on the current kernel stack**: Kernel stack overflow will still triple-fault until a separate `#DF` TSS / guard pages are added in hardening.

---

## 11. `TEST_*` Compile-Time Blocks Inventory

| Macro | Location | Purpose |
|-------|----------|---------|
| `TEST_BUILD` | `boot/*.S`, `kernel/arch/x86/entry.S`, `kernel/arch/hal.h`, `kernel/arch/x86/hal.c`, `kernel/core/main.c`, `kernel/core/panic.c`, `kernel/core/exception.c` | Enables `ktest_exit` (`isa-debug-exit` `0x10->33`, `0x11->35`); zero symbols in production `build/kernel.elf`. |
| `TEST_USER_SUITE` | `kernel/arch/x86/user_images.S`, `kernel/core/user_images.c`, `kernel/include/user.h`, `kernel/core/main.c` | Embeds the 10 hostile user images (`evil_*`) and runs `run_user_isolation_suite()` + canary check (`0x00300000`) sequentially, exiting `33`. Production `build/kernel.elf` has `0` `evil` symbols. |
| `TEST_PANIC` | `kernel/core/main.c` | Triggers `PANIC("test panic %d", 42)` (`exp04b_panic`). |
| `TEST_TRIGGER_DIVZERO` | `kernel/core/main.c` | Ring-0 `#DE` exception dump test (`exp05a_divzero`). |
| `TEST_TRIGGER_GP` | `kernel/core/main.c` | Ring-0 `#GP` exception dump test (`exp05a_gp`). |
| `TEST_POISON_RAM`, `TEST_BAD_BOOT_MAGIC`, `TEST_STOP_AFTER_PM`, `TEST_DISABLE_A20`, `TEST_FORCE_NO_E820`, `TEST_FORCE_A20_FAIL` | `boot/stage2.S` | Exp 4a/4b stage-2 negative and poison test hooks. |
| `TEST_FORCE_DISK_ERROR` | `boot/boot.inc` | Exp 3 disk retry failure hook. |

---

## 12. Bugs Found and Fixed During Experiment 5b

1. **QEMU 8.2.2 TCG skips 32-bit `DS`/`SS` segment-limit checks**: Running `evil_kmem`, `evil_edge`, and `evil_stack` under software QEMU TCG (`qemu32`, `pentium3`, `coreduo`) allowed reads at `0x100000`, straddling `0xFFFFE`, and `push` at `ESP=0` without raising `#GP`/`#SS` (hitting the `sys_exit(1)` fallback), even though GDB confirmed `DS`/`SS` limits were `0x000FFFFF`. Verified against real x86 hardware via `-enable-kvm`, where all three fault with the exact Intel SDM vectors (`#GP(0)`, `#GP(0)`, `#SS(0)`). Configured `tests/boot/exp05b.sh` to run `exp05b_suite` with `-enable-kvm` (with its 7-entry KVM E820 header in `exp05b_suite.tmpl`) while keeping `exp05b_kernel` and `exp04b`/`exp05a` in TCG.
2. **Broken `_Static_assert` and reserved `__` identifiers in `include/myos/types.h`**: When `user/libmyos/syscall.c` became the first translation unit to `#include <myos/types.h>`, GCC failed on `_Static_assert(sizeof(struct rusage) == 160)` (the struct has 2×16B `timespec` + 14×8B `int64_t` = **144** bytes, not 160), and `clang-tidy` flagged `__pad*`/`__unused` under `bugprone-reserved-identifier`/`cert-dcl37-c`. Fixed `struct rusage` assertion to `144` and renamed padding fields (`pad`, `pad1..3`, `unused`) in `include/myos/types.h` and `docs/SYSCALLS.md`.
3. **Masked `cppcheck` exit code in `Makefile` `lint` target**: `Makefile` separated `cppcheck` and `clang-tidy` with `;` instead of `&&`, allowing `make lint` to exit `0` even when `cppcheck` flagged `[constParameterCallback]` on `pit_irq_handler`. Fixed `Makefile` to use `&&` and updated `irq_handler_t` to take `const struct trapframe *`.
4. **32-bit `ljmp` inline asm in `gdt.c` broke 64-bit host unit test compilation**: Compiling `kernel/arch/x86/gdt.c` directly with host `gcc` for `test_gdt_user` failed on `ljmp` inside `gdt_load_and_reload()`. Extracted `gdt_flush()` into `kernel/arch/x86/gdt_flush.S` (matching the existing pattern of `isr_stub_table` in `isr.S`) with a stub in `test_gdt_user.c`.
5. **Line-number shift in `main.c` broke `exp04b_panic` golden**: Adding headers/defines at the top of `kernel/core/main.c` shifted `PANIC("test panic %d", 42)` from line `260` to `265`, breaking `exp04b_panic.txt`'s `Location: kernel/core/main.c:260`. Moved `CANARY_*` macros into the `#ifdef TEST_USER_SUITE` section and kept `PANIC` at line `260`.
6. **GNU Make deleting `.elf` intermediates and `uaccess_translate` `UINTPTR_MAX` edge case**: Marked `USER_HELLO_ELF` and `USER_EVIL_ELFS` `.SECONDARY` in `Makefile` so `nm` can inspect `fault_site` after `.bin` generation; adjusted `test_uaccess_translate.c` `wrap_base_sp` test to `UINTPTR_MAX - 0x101U` so `lin + len == UINTPTR_MAX` is valid while `lin + 2` catches overflow.

---

## 13. Viva Study Q&A (15 Questions)

1. **What is the difference between CPL, RPL, and DPL?**
   `CPL` is the CPU's current privilege level (`CS & 3`: `0` kernel, `3` user). `DPL` is the privilege level stored in a segment or gate descriptor. `RPL` is the requested privilege level in bits `1:0` of a selector (`0x1B` has `RPL=3`), used to prevent confused-deputy selector loading via `max(CPL, RPL) <= DPL`.
2. **How does MyOS isolate user memory before paging exists?**
   GDT entries 3 and 4 (`USER_CS`, `USER_DS`) set `base = 0x00400000` and `limit = 0x000FFFFF` with `G=0` (byte granularity). Every ring-3 instruction fetch, data access, and stack operation is hardware-offset by `0x00400000` and bounds-checked against `1 MiB`.
3. **Why does accessing a 4-byte `dword` at user offset `0x000FFFFE` trigger `#GP(0)`?**
   Even though offset `0x000FFFFE <= 0x000FFFFF`, the 4-byte access covers offsets `0x000FFFFE..0x00100001`. The upper two bytes exceed the segment limit `0x000FFFFF`, failing the x86 segment limit check and raising `#GP(0)`.
4. **Why is the first 4 KiB of the user segment (`0x0000..0x0FFF`) left unused?**
   Linking user code at `USER_CODE_OFFSET = 0x1000` ensures `NULL` (`0`) never aliases valid user code or data, and `uaccess_range_ok()`/`uaccess_translate()` reject pointers below `0x1000` with `-EFAULT`.
5. **Which TSS fields does MyOS use, and why?**
   Only `ss0` (`0x10`), `esp0` (top of `tss_kernel_stack`), and `iomap_base` (`104`). Because MyOS switches tasks in software rather than hardware TSS task gates, the register save fields in the TSS are unused, while `ss0:esp0` provides a safe ring-0 stack on traps and `iomap_base > limit` blocks port I/O.
6. **How does `iomap_base = sizeof(struct tss)` (`104`) block ring-3 `outb`?**
   When `CPL (3) > IOPL (0)`, the CPU looks up the I/O permission bitmap at `TSS_base + iomap_base`. Because `iomap_base` (`104`) exceeds the TSS descriptor limit (`103`), no bitmap exists and all ports are denied, raising `#GP(0)`.
7. **What happens on the stack during a privilege-changing interrupt vs. a ring-0 interrupt?**
   On ring 0 -> ring 0, the CPU stays on the current stack and pushes `EFLAGS, CS, EIP` (12 bytes). On ring 3 -> ring 0, the CPU switches stacks to `TSS.ss0:TSS.esp0` first and pushes `SS, USERESP, EFLAGS, CS, EIP` (20 bytes) onto `tss_kernel_stack`.
8. **Why must `usermode_enter_asm()` load `USER_DS` into `DS/ES/FS/GS` before `iret`?**
   `iret` restores only `CS` and `SS` (plus `EIP`, `EFLAGS`, `ESP`). Leaving `DS/ES/FS/GS` at `KERNEL_DS` (`DPL=0`) causes the CPU to null them out on CPL transition to 3, which would fault on the first data access.
9. **Why does the `iret` frame set `EFLAGS = 0x202`?**
   Bit 9 (`0x200`, `IF=1`) ensures external interrupts (specifically the 100 Hz PIT timer) remain enabled so the kernel can preempt runaway user code; bits 13:12 (`IOPL=0`) prevent ring 3 from executing `cli`/`sti` or I/O; bit 1 (`0x002`) is architecturally reserved as `1`.
10. **Why is saving `g_kernel_ctx` safe in `user_run()`, and why does `user_exit()` not corrupt the stack?**
    `user_run()` runs on the 16 KiB boot `kernel_stack`, while all ring-3 traps run on the separate 8 KiB `tss_kernel_stack`. Thus `kernel_stack` below `g_kernel_ctx.esp` is never touched during user execution, so `user_exit()` can restore `g_kernel_ctx.esp` and `ret` cleanly back into `user_run()`.
11. **Why must `pit_irq_handler()` call `pic_send_eoi()` BEFORE calling `user_exit(USER_STATUS_WATCHDOG)`?**
    `user_exit()` is `noreturn` and unwinds back to `user_run()`, bypassing the normal `pic_send_eoi()` at the end of `dispatch_hardware_irq()`. Without sending EOI first, IRQ0 would remain marked in-service in the 8259 PIC and all future timer ticks would stop.
12. **What error code does `mov $0x10, %ax; mov %ax, %ds` at ring 3 push, and why?**
    `#GP` (vector 13) with error code `0x00000010`: loading selector `0x10` (GDT index `2`, `DPL=0`) from `CPL=3` fails `max(3,0) <= 0`, so the CPU pushes the selector error code `(2 << 3) | TI=0 | IDT=0 | EXT=0 = 0x10`.
13. **What error code does `int $0x21` at ring 3 push, and why?**
    `#GP` (vector 13) with error code `0x0000010A`: `IDT[0x21]` has `DPL=0 < CPL=3`, so the CPU pushes `(0x21 << 3) | IDT_bit(2) = 0x108 + 2 = 0x10A`.
14. **Why do user pointers have to go through `uaccess_translate()` instead of simply checking `< USER_SIZE`?**
    User pointers are segment-relative offsets (`0..0xFFFFF`), whereas kernel pointers are flat physical addresses. `uaccess_translate()` validates `[USER_CODE_OFFSET, USER_SIZE]` against `addr + len` wraparound AND computes `USER_BASE + addr` with overflow-checked arithmetic before `copy_from_user()`/`copy_to_user()` accesses physical memory.
15. **What security gaps remain after Experiment 5b?**
    Segmentation provides only one shared 1 MiB region without per-page `R/W/X` permissions (`W^X`), no guard page between code/data and the user stack, only one user program at a time (no PCB/scheduler/multi-process isolation until Exps 6–9 & 13), and `#DF` still runs on the current kernel stack.
