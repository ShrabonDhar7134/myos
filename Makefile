# MyOS Makefile
SHELL := /bin/bash
.SHELLFLAGS := -o pipefail -c

# Cross-friendly toolchain variables
CC      ?= gcc
AS      ?= as
LD      ?= ld
OBJCOPY ?= objcopy
QEMU    ?= qemu-system-i386
GDB     ?= gdb
CPPCHECK ?= cppcheck
CLANG_TIDY ?= clang-tidy

# Architecture flags & include paths (per ADR-006)
ARCH            := i386
KERNEL_INCLUDES := -Ikernel -Ikernel/include -Iinclude -Iuser/include

# CFLAGS with explanations for each flag (Ubuntu 24.04 GCC 13 defaults)
# -m32                  : Generate 32-bit code
# -std=c11              : C11 standard
# -ffreestanding        : No standard library, no built-in assumptions
# -nostdlib             : Don't link standard library
# -fno-pic              : No position-independent code (bare metal)
# -fno-pie              : No position-independent executable
# -fno-stack-protector  : Disable stack canaries (breaks bare metal)
# -fcf-protection=none  : Disable CET endbr32 (Ubuntu 24.04 enables by default, breaks bare metal)
# -fno-asynchronous-unwind-tables : Disable .eh_frame (breaks bare metal)
# -mgeneral-regs-only   : Only use general registers (no SSE/AVX in kernel)
# -U_FORTIFY_SOURCE     : Disable FORTIFY_SOURCE (Ubuntu enables, breaks bare metal)
# -Wall -Wextra -Werror : Strict warnings as errors
# -O2 -g                : Optimize + debug info
CFLAGS   := -m32 -std=c11 -ffreestanding -nostdlib -fno-pic -fno-pie \
            -fno-stack-protector -fcf-protection=none \
            -fno-asynchronous-unwind-tables -mgeneral-regs-only \
            -U_FORTIFY_SOURCE -Wall -Wextra -Werror -O2 -g
KERNEL_CFLAGS := $(CFLAGS) $(KERNEL_INCLUDES)

ASFLAGS  := --32

# Linker flags: -no-pie to disable PIE (Ubuntu default enables PIE)
# --fatal-warnings to treat linker warnings as errors
LDFLAGS  := -m elf_i386 -nostdlib -no-pie --fatal-warnings

# Directories
BUILD_DIR  := build
BOOT_DIR   := boot
KERNEL_DIR := kernel
USER_DIR   := user
TESTS_DIR  := tests
SCRIPTS_DIR := scripts
DOCS_DIR   := docs

# isa-debug-exit port (QEMU exits with status = (value << 1) | 1)
DEBUG_EXIT_PORT := 0xf4

# Targets
IMAGE      := $(BUILD_DIR)/os.img
IMAGE_FAIL := $(BUILD_DIR)/os_fail.img
SERIAL_LOG := $(BUILD_DIR)/serial.log
QEMU_LOG   := $(BUILD_DIR)/qemu.log

# Smoke test objects (positive: writes 0x10 -> exit status 33 = PASS)
SMOKE_SRC  := $(BOOT_DIR)/smoke.S
SMOKE_BIN  := $(BUILD_DIR)/smoke.bin

# Smoke test objects (negative: writes 0x11 -> exit status 35 = FAIL)
SMOKE_FAIL_SRC := $(BOOT_DIR)/smoke_fail.S
SMOKE_FAIL_BIN := $(BUILD_DIR)/smoke_fail.bin

# ============================================================
# Bootloader Stage 1 & Stage 2
# ============================================================
STAGE2_SECTORS    := 16
STAGE2_MAX_BYTES  := 8192

EXP03_STAGE1_SRC  := $(BOOT_DIR)/boot.S
EXP03_STAGE1_BIN  := $(BUILD_DIR)/boot.bin
EXP03_STAGE2_STUB_SRC := $(BOOT_DIR)/stage2_stub.S
EXP03_STAGE2_STUB_BIN := $(BUILD_DIR)/stage2_stub.bin

STAGE2_SRC        := $(BOOT_DIR)/stage2.S
STAGE2_BIN        := $(BUILD_DIR)/stage2.bin

# Kernel build paths (defined before stage2 prerequisite expansion)
KERNEL_MAX_SECTORS := 512
KERNEL_MAX_BYTES   := 262144
KERNEL_LDS         := $(KERNEL_DIR)/linker.ld
KERNEL_ELF         := $(BUILD_DIR)/kernel.elf
KERNEL_BIN         := $(BUILD_DIR)/kernel.bin
KERNEL_SIZE_INC    := $(BUILD_DIR)/kernel_size.inc

# Production image (no TEST_BUILD, real stage1 + real stage2)
EXP03_IMAGE       := $(BUILD_DIR)/myos.img

# Exp03 test images (with TEST_BUILD + stage2_stub for exp03 regression tests)
EXP03_TEST_IMAGE       := $(BUILD_DIR)/myos_test.img
EXP03_NOSTAGE2_IMAGE   := $(BUILD_DIR)/myos_nostage2.img
EXP03_BADMAGIC_IMAGE   := $(BUILD_DIR)/myos_badmagic.img
EXP03_TRUNCATED_IMAGE  := $(BUILD_DIR)/myos_truncated.img
EXP03_RETRY_IMAGE      := $(BUILD_DIR)/myos_retry.img

# Exp04 test images (with TEST_BUILD + real stage2.S)
EXP04_TEST_IMAGE       := $(BUILD_DIR)/myos_exp04_test.img
EXP04_A20_FORCED_IMAGE := $(BUILD_DIR)/myos_exp04_a20_forced.img
EXP04_NO_E820_IMAGE    := $(BUILD_DIR)/myos_exp04_no_e820.img
EXP04_A20_FAIL_IMAGE   := $(BUILD_DIR)/myos_exp04_a20_fail.img

# Exp04b test images (with TEST_BUILD + real stage2.S + real kernel)
EXP04B_TEST_IMAGE      := $(BUILD_DIR)/myos_exp04b_test.img
EXP04B_POISON_IMAGE    := $(BUILD_DIR)/myos_exp04b_poison.img
EXP04B_BAD_MAGIC_IMAGE := $(BUILD_DIR)/myos_exp04b_bad_magic.img
EXP04B_PANIC_IMAGE     := $(BUILD_DIR)/myos_exp04b_panic.img

# Exp05a test images (exception trigger hooks)
EXP05A_DIVZERO_IMAGE   := $(BUILD_DIR)/myos_exp05a_divzero.img
EXP05A_GP_IMAGE        := $(BUILD_DIR)/myos_exp05a_gp.img

# Exp05b test images (hostile user-mode isolation suite)
EXP05B_SUITE_IMAGE     := $(BUILD_DIR)/myos_exp05b_suite.img

# Exp06 test images (PCB slots, kstack smash, NMI)
EXP06_SUITE_IMAGE      := $(BUILD_DIR)/myos_exp06_suite.img
EXP06_KSTACK_IMAGE     := $(BUILD_DIR)/myos_exp06_kstack.img
EXP06_NMI_IMAGE        := $(BUILD_DIR)/myos_exp06_nmi.img

# Exp07 test images (state trace, illegal transition, invariant break, reap running)
EXP07_SUITE_IMAGE        := $(BUILD_DIR)/myos_exp07_suite.img
EXP07_ILLEGAL_IMAGE      := $(BUILD_DIR)/myos_exp07_illegal.img
EXP07_INVARIANT_IMAGE    := $(BUILD_DIR)/myos_exp07_invariant.img
EXP07_REAP_RUNNING_IMAGE := $(BUILD_DIR)/myos_exp07_reap_running.img

# Exp08a test images (yielder, sleep_yield, stack_canary, fpu/sse suite)
EXP08A_YIELD_IMAGE        := $(BUILD_DIR)/myos_exp08a_yield.img
EXP08A_SLEEP_YIELD_IMAGE  := $(BUILD_DIR)/myos_exp08a_sleep_yield.img
EXP08A_STACK_CANARY_IMAGE := $(BUILD_DIR)/myos_exp08a_stack_canary.img
EXP08A_SUITE_IMAGE        := $(BUILD_DIR)/myos_exp08a_suite.img

# Exp08b.1 test images (forkdemo, fork_stress)
EXP08B1_FORKDEMO_IMAGE    := $(BUILD_DIR)/myos_exp08b1_forkdemo.img
EXP08B1_FORKSTRESS_IMAGE  := $(BUILD_DIR)/myos_exp08b1_forkstress.img

# Exp08b.2 test images (execdemo)
EXP08B2_EXECDEMO_IMAGE    := $(BUILD_DIR)/myos_exp08b2_execdemo.img

# Exp08b.3 test images (waitdemo)
EXP08B3_WAITDEMO_IMAGE    := $(BUILD_DIR)/myos_exp08b3_waitdemo.img

# Exp09 test images (preempt, preempt_mix)
EXP09_PREEMPT_IMAGE       := $(BUILD_DIR)/myos_exp09_preempt.img
EXP09_MIX_IMAGE           := $(BUILD_DIR)/myos_exp09_mix.img

# Exp10 test images (ipcdemo, cleanup)
EXP10_IPCDEMO_IMAGE       := $(BUILD_DIR)/myos_exp10_ipcdemo.img
EXP10_CLEANUP_IMAGE       := $(BUILD_DIR)/myos_exp10_cleanup.img

# Exp11 test images (syncdemo, synccleanup)
EXP11_SYNCDEMO_IMAGE      := $(BUILD_DIR)/myos_exp11_syncdemo.img
EXP11_CLEANUP_IMAGE       := $(BUILD_DIR)/myos_exp11_synccleanup.img

# Exp12 test images (bankerdemo, bankercleanup)
EXP12_BANKERDEMO_IMAGE    := $(BUILD_DIR)/myos_exp12_bankerdemo.img
EXP12_CLEANUP_IMAGE       := $(BUILD_DIR)/myos_exp12_bankercleanup.img

# Exp13 M2.3 test image (#PF / CR0.WP verification)
EXP13_PF_IMAGE            := $(BUILD_DIR)/myos_exp13_pf.img

# Default target
.PHONY: all
all: $(EXP03_IMAGE)

# Ensure build directory exists and initialize build log
$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)
	@echo "Build started at $$(date)" > $(BUILD_DIR)/build.log

# Build helper: compile .S -> .o -> binary with ld --oformat binary
# Assemble through C preprocessor to inject DEBUG_EXIT_PORT
# Verify: exactly 512 bytes AND bytes 510-511 == 0x55 0xAA
define BUILD_BOOT_SECTOR
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -o $(BUILD_DIR)/$(notdir $(basename $@)).o $< 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7C00 -o $@ $(BUILD_DIR)/$(notdir $(basename $@)).o 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(SCRIPTS_DIR)/check-boot-sector.sh $@ boot
endef

# Build helper for real stage 2 (linked at 0x7E00, fail if > STAGE2_MAX_BYTES, pad to STAGE2_MAX_BYTES)
define BUILD_STAGE2
	$(CC) -m32 $(2) -I$(BUILD_DIR) -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -o $(BUILD_DIR)/$(notdir $(basename $(1))).o $< 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7E00 -e _stage2_start -o $(1) $(BUILD_DIR)/$(notdir $(basename $(1))).o 2>&1 | tee -a $(BUILD_DIR)/build.log
	@sz=$$(stat -c%s $(1)); \
	if [ $$sz -gt $(STAGE2_MAX_BYTES) ]; then \
		echo "Error: $(1) is $$sz bytes, exceeds $(STAGE2_MAX_BYTES) ($(STAGE2_SECTORS) sectors)"; \
		exit 1; \
	fi
	truncate -s $(STAGE2_MAX_BYTES) $(1)
	$(SCRIPTS_DIR)/check-boot-sector.sh $(1) stage2 $(STAGE2_MAX_BYTES)
endef

# ============================================================
# Smoke test (Experiment 1-2) - kept for compatibility
# ============================================================
$(SMOKE_BIN): $(SMOKE_SRC) | $(BUILD_DIR)
	$(call BUILD_BOOT_SECTOR)

$(SMOKE_FAIL_BIN): $(SMOKE_FAIL_SRC) | $(BUILD_DIR)
	$(call BUILD_BOOT_SECTOR)

# Create disk image (512-byte boot sector + padding to 1.44MB floppy size)
.PHONY: image
image: $(IMAGE)

$(IMAGE): $(SMOKE_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(SMOKE_BIN) of=$@ conv=notrunc status=none

# Create negative test disk image
.PHONY: image-fail
image-fail: $(IMAGE_FAIL)

$(IMAGE_FAIL): $(SMOKE_FAIL_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(SMOKE_FAIL_BIN) of=$@ conv=notrunc status=none

# ============================================================
# Experiment 3: Bootloader build targets
# ============================================================

# Build stage 1 (boot sector at 0x7C00, with boot signature)
$(EXP03_STAGE1_BIN): $(EXP03_STAGE1_SRC) | $(BUILD_DIR)
	$(call BUILD_BOOT_SECTOR)

# Build real stage 2 (at 0x7E00, 8 KiB padded, with STAGE2_MAGIC)
$(STAGE2_BIN): $(STAGE2_SRC) $(KERNEL_SIZE_INC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,)

# Build stage 2 stub (for exp03 regression tests)
$(EXP03_STAGE2_STUB_BIN): $(EXP03_STAGE2_STUB_SRC) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -o $(BUILD_DIR)/stage2_stub.o $< 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7E00 -e _stage2_start -o $@ $(BUILD_DIR)/stage2_stub.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(SCRIPTS_DIR)/check-boot-sector.sh $@ stage2_stub

# Production image: stage 1 at LBA 0, real stage 2 at LBA 1..16, kernel at LBA 17.., padded to 1.44MB
.PHONY: exp03-image exp04-image exp04b-image
exp03-image: $(EXP03_IMAGE)
exp04-image: $(EXP03_IMAGE)
exp04b-image: $(EXP03_IMAGE)

$(EXP03_IMAGE): $(EXP03_STAGE1_BIN) $(STAGE2_BIN) $(KERNEL_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP03_STAGE1_BIN) of=$@ conv=notrunc status=none
	dd if=$(STAGE2_BIN) of=$@ seek=1 conv=notrunc status=none
	dd if=$(KERNEL_BIN) of=$@ seek=17 conv=notrunc status=none

# Test images (built with TEST_BUILD for debug exit)
# Positive test: normal stage 1 + stage 2 stub (exp03 regression)
$(EXP03_TEST_IMAGE): $(EXP03_STAGE1_BIN) $(EXP03_STAGE2_STUB_BIN) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -o $(BUILD_DIR)/boot_test.o $(EXP03_STAGE1_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7C00 -o $(BUILD_DIR)/boot_test.bin $(BUILD_DIR)/boot_test.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -o $(BUILD_DIR)/stage2_test.o $(EXP03_STAGE2_STUB_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7E00 -e _stage2_start -o $(BUILD_DIR)/stage2_test.bin $(BUILD_DIR)/stage2_test.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(BUILD_DIR)/boot_test.bin of=$@ conv=notrunc status=none
	dd if=$(BUILD_DIR)/stage2_test.bin of=$@ seek=1 conv=notrunc status=none

# Negative test: no stage 2 (zeros after stage 1)
$(EXP03_NOSTAGE2_IMAGE): $(EXP03_STAGE1_BIN) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -o $(BUILD_DIR)/boot_test.o $(EXP03_STAGE1_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7C00 -o $(BUILD_DIR)/boot_test.bin $(BUILD_DIR)/boot_test.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(BUILD_DIR)/boot_test.bin of=$@ conv=notrunc status=none

# Negative test: stage 2 with bad magic (modify magic to 0x0000)
$(EXP03_BADMAGIC_IMAGE): $(EXP03_STAGE1_BIN) $(EXP03_STAGE2_STUB_SRC) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -o $(BUILD_DIR)/boot_test.o $(EXP03_STAGE1_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7C00 -o $(BUILD_DIR)/boot_test.bin $(BUILD_DIR)/boot_test.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -DBAD_MAGIC -o $(BUILD_DIR)/stage2_bad.o $(EXP03_STAGE2_STUB_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7E00 -e _stage2_start -o $(BUILD_DIR)/stage2_bad.bin $(BUILD_DIR)/stage2_bad.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(BUILD_DIR)/boot_test.bin of=$@ conv=notrunc status=none
	dd if=$(BUILD_DIR)/stage2_bad.bin of=$@ seek=1 conv=notrunc status=none

# Negative test: truncated image (only 1 sector = stage 1 only, no room for stage 2)
$(EXP03_TRUNCATED_IMAGE): $(EXP03_STAGE1_BIN) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -o $(BUILD_DIR)/boot_test.o $(EXP03_STAGE1_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7C00 -o $(BUILD_DIR)/boot_test.bin $(BUILD_DIR)/boot_test.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	dd if=/dev/zero of=$@ bs=512 count=1 status=none
	dd if=$(BUILD_DIR)/boot_test.bin of=$@ conv=notrunc status=none

# Retry test image (forced disk error via TEST_FORCE_DISK_ERROR, 10 sectors with stage 2 at LBA 1)
EXP03_RETRY_STAGE1_BIN := $(BUILD_DIR)/boot_retry.bin
EXP03_RETRY_STAGE2_BIN := $(BUILD_DIR)/stage2_retry.bin

$(EXP03_RETRY_STAGE1_BIN): $(EXP03_STAGE1_SRC) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -DTEST_FORCE_DISK_ERROR -o $(BUILD_DIR)/boot_retry.o $(EXP03_STAGE1_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7C00 -o $@ $(BUILD_DIR)/boot_retry.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(SCRIPTS_DIR)/check-boot-sector.sh $@ boot

$(EXP03_RETRY_STAGE2_BIN): $(EXP03_STAGE2_STUB_SRC) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -o $(BUILD_DIR)/stage2_retry.o $(EXP03_STAGE2_STUB_SRC) 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7E00 -e _stage2_start -o $(BUILD_DIR)/stage2_retry.bin $(BUILD_DIR)/stage2_retry.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(SCRIPTS_DIR)/check-boot-sector.sh $@ stage2_stub

EXP03_RETRY_IMAGE := $(BUILD_DIR)/myos_retry.img

$(EXP03_RETRY_IMAGE): $(EXP03_RETRY_STAGE1_BIN) $(EXP03_RETRY_STAGE2_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=10 status=none
	dd if=$(EXP03_RETRY_STAGE1_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP03_RETRY_STAGE2_BIN) of=$@ seek=1 conv=notrunc status=none

# ============================================================
# Experiment 4a: Protected mode test images (real stage2.S)
# ============================================================
EXP04_STAGE1_TEST_BIN := $(BUILD_DIR)/boot_exp04_test.bin
EXP04_STAGE2_TEST_BIN := $(BUILD_DIR)/stage2_exp04_test.bin
EXP04_STAGE2_A20_BIN  := $(BUILD_DIR)/stage2_exp04_a20.bin
EXP04_STAGE2_E820_BIN := $(BUILD_DIR)/stage2_exp04_no_e820.bin
EXP04_STAGE2_A20F_BIN := $(BUILD_DIR)/stage2_exp04_a20_fail.bin

$(EXP04_STAGE1_TEST_BIN): $(EXP03_STAGE1_SRC) | $(BUILD_DIR)
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -o $(BUILD_DIR)/boot_exp04_test.o $< 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(LD) $(LDFLAGS) --oformat binary -Ttext 0x7C00 -o $@ $(BUILD_DIR)/boot_exp04_test.o 2>&1 | tee -a $(BUILD_DIR)/build.log
	$(SCRIPTS_DIR)/check-boot-sector.sh $@ boot

$(EXP04_STAGE2_TEST_BIN): $(STAGE2_SRC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-DTEST_BUILD -DTEST_STOP_AFTER_PM)

$(EXP04_STAGE2_A20_BIN): $(STAGE2_SRC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-DTEST_BUILD -DTEST_STOP_AFTER_PM -DTEST_DISABLE_A20)

$(EXP04_STAGE2_E820_BIN): $(STAGE2_SRC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-DTEST_BUILD -DTEST_STOP_AFTER_PM -DTEST_FORCE_NO_E820)

$(EXP04_STAGE2_A20F_BIN): $(STAGE2_SRC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-DTEST_BUILD -DTEST_STOP_AFTER_PM -DTEST_FORCE_A20_FAIL)

$(EXP04_TEST_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04_STAGE2_TEST_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04_STAGE2_TEST_BIN) of=$@ seek=1 conv=notrunc status=none

$(EXP04_A20_FORCED_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04_STAGE2_A20_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04_STAGE2_A20_BIN) of=$@ seek=1 conv=notrunc status=none

$(EXP04_NO_E820_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04_STAGE2_E820_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04_STAGE2_E820_BIN) of=$@ seek=1 conv=notrunc status=none

$(EXP04_A20_FAIL_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04_STAGE2_A20F_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04_STAGE2_A20F_BIN) of=$@ seek=1 conv=notrunc status=none

# ============================================================
# Userland & Embedded Binaries (Experiment 5b)
# ============================================================
USER_INCLUDES      := -Iinclude -Iuser/include
USER_CFLAGS        := $(CFLAGS) $(USER_INCLUDES)
USER_LDS           := $(USER_DIR)/user.ld
USER_BUILD         := $(BUILD_DIR)/user
USER_CRT0_OBJ      := $(USER_BUILD)/libmyos/crt0.o
USER_LIB_OBJ       := $(USER_BUILD)/libmyos/syscall.o
USER_LIB_OBJS      := $(USER_CRT0_OBJ) $(USER_LIB_OBJ)

USER_HELLO_ELF     := $(USER_BUILD)/hello.elf
USER_HELLO_BIN     := $(USER_BUILD)/hello.bin
USER_PSDEMO_ELF    := $(USER_BUILD)/psdemo.elf
USER_PSDEMO_BIN    := $(USER_BUILD)/psdemo.bin
USER_STATEDEMO_ELF := $(USER_BUILD)/statedemo.elf
USER_STATEDEMO_BIN := $(USER_BUILD)/statedemo.bin
USER_EMBED_PROD_INC  := $(USER_BUILD)/user_embed_prod.inc
USER_EMBED_SUITE_INC := $(USER_BUILD)/user_embed_suite.inc
USER_EMBED_FPU_INC   := $(USER_BUILD)/user_embed_fpu.inc
USER_EMBED_SCHED_INC := $(USER_BUILD)/user_embed_sched.inc
USER_EMBED_FORK_INC  := $(USER_BUILD)/user_embed_fork.inc
USER_EMBED_EXEC_INC    := $(USER_BUILD)/user_embed_exec.inc
USER_EMBED_WAIT_INC    := $(USER_BUILD)/user_embed_wait.inc
USER_EMBED_PREEMPT_INC := $(USER_BUILD)/user_embed_preempt.inc
USER_EMBED_IPC_INC     := $(USER_BUILD)/user_embed_ipc.inc
USER_EMBED_SYNC_INC    := $(USER_BUILD)/user_embed_sync.inc
USER_EMBED_BANKER_INC  := $(USER_BUILD)/user_embed_banker.inc
USER_EMBED_PF_INC      := $(USER_BUILD)/user_embed_pf.inc

USER_ASM_EVIL_NAMES := evil_cli evil_out evil_seg evil_kmem evil_edge \
                       evil_int21 evil_div0 evil_stack evil_loop
USER_FPU_NAMES      := evil_fpu evil_sse
USER_SCHED_NAMES    := yielder sleeper
USER_FORK_NAMES     := forkdemo fork_stress
USER_EXEC_NAMES     := execdemo exec_target
USER_WAIT_NAMES     := waitdemo
USER_PREEMPT_NAMES  := preempt_worker preempt_mix preempt_hog
USER_IPC_NAMES      := ipcdemo ipc_victim
USER_SYNC_NAMES     := syncdemo synccleanup
USER_BANKER_NAMES   := bankerdemo bankercleanup
USER_PF_NAMES       := pf_probe
USER_EVIL_NAMES     := $(USER_ASM_EVIL_NAMES) evil_syscalls evil_procinfo evil_sleep
USER_EVIL_ELFS      := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_EVIL_NAMES) $(USER_FPU_NAMES))
USER_EVIL_BINS      := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_EVIL_NAMES) $(USER_FPU_NAMES))
USER_SCHED_ELFS     := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_SCHED_NAMES))
USER_SCHED_BINS     := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_SCHED_NAMES))
USER_FORK_ELFS      := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_FORK_NAMES))
USER_FORK_BINS      := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_FORK_NAMES))
USER_EXEC_ELFS      := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_EXEC_NAMES))
USER_EXEC_BINS      := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_EXEC_NAMES))
USER_WAIT_ELFS      := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_WAIT_NAMES))
USER_WAIT_BINS      := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_WAIT_NAMES))
USER_PREEMPT_ELFS   := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_PREEMPT_NAMES))
USER_PREEMPT_BINS   := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_PREEMPT_NAMES))
USER_IPC_ELFS       := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_IPC_NAMES))
USER_IPC_BINS       := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_IPC_NAMES))
USER_SYNC_ELFS      := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_SYNC_NAMES))
USER_SYNC_BINS      := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_SYNC_NAMES))
USER_BANKER_ELFS    := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_BANKER_NAMES))
USER_BANKER_BINS    := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_BANKER_NAMES))
USER_PF_ELFS        := $(patsubst %,$(USER_BUILD)/%.elf,$(USER_PF_NAMES))
USER_PF_BINS        := $(patsubst %,$(USER_BUILD)/%.bin,$(USER_PF_NAMES))

.SECONDARY: $(USER_HELLO_ELF) $(USER_PSDEMO_ELF) $(USER_STATEDEMO_ELF) $(USER_EVIL_ELFS) $(USER_SCHED_ELFS) $(USER_FORK_ELFS) $(USER_EXEC_ELFS) $(USER_WAIT_ELFS) $(USER_PREEMPT_ELFS) $(USER_IPC_ELFS) $(USER_SYNC_ELFS) $(USER_BANKER_ELFS) $(USER_PF_ELFS)

$(USER_CRT0_OBJ): $(USER_DIR)/libmyos/crt0.S | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) -m32 $(USER_INCLUDES) -c -x assembler-with-cpp $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_LIB_OBJ): $(USER_DIR)/libmyos/syscall.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/hello.o: $(USER_DIR)/init/hello.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_HELLO_ELF): $(USER_LIB_OBJS) $(USER_BUILD)/hello.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/hello.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_HELLO_BIN): $(USER_HELLO_ELF) | $(BUILD_DIR)
	$(OBJCOPY) -O binary $< $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/psdemo.o: $(USER_DIR)/init/psdemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_PSDEMO_ELF): $(USER_LIB_OBJS) $(USER_BUILD)/psdemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/psdemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_PSDEMO_BIN): $(USER_PSDEMO_ELF) | $(BUILD_DIR)
	$(OBJCOPY) -O binary $< $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/statedemo.o: $(USER_DIR)/init/statedemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_STATEDEMO_ELF): $(USER_LIB_OBJS) $(USER_BUILD)/statedemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/statedemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_STATEDEMO_BIN): $(USER_STATEDEMO_ELF) | $(BUILD_DIR)
	$(OBJCOPY) -O binary $< $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/evil_syscalls.o: $(USER_DIR)/tests/evil_syscalls.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/evil_syscalls.elf: $(USER_LIB_OBJS) $(USER_BUILD)/evil_syscalls.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/evil_syscalls.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/evil_procinfo.o: $(USER_DIR)/tests/evil_procinfo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/evil_procinfo.elf: $(USER_LIB_OBJS) $(USER_BUILD)/evil_procinfo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/evil_procinfo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/evil_sleep.o: $(USER_DIR)/tests/evil_sleep.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/evil_sleep.elf: $(USER_LIB_OBJS) $(USER_BUILD)/evil_sleep.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/evil_sleep.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/yielder.o: $(USER_DIR)/tests/yielder.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/yielder.elf: $(USER_LIB_OBJS) $(USER_BUILD)/yielder.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/yielder.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/sleeper.o: $(USER_DIR)/tests/sleeper.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/sleeper.elf: $(USER_LIB_OBJS) $(USER_BUILD)/sleeper.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/sleeper.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/forkdemo.o: $(USER_DIR)/init/forkdemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/forkdemo.elf: $(USER_LIB_OBJS) $(USER_BUILD)/forkdemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/forkdemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/fork_stress.o: $(USER_DIR)/tests/fork_stress.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/fork_stress.elf: $(USER_LIB_OBJS) $(USER_BUILD)/fork_stress.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/fork_stress.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/execdemo.o: $(USER_DIR)/init/execdemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/execdemo.elf: $(USER_LIB_OBJS) $(USER_BUILD)/execdemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/execdemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/exec_target.o: $(USER_DIR)/tests/exec_target.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/exec_target.elf: $(USER_LIB_OBJS) $(USER_BUILD)/exec_target.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/exec_target.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/waitdemo.o: $(USER_DIR)/init/waitdemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/waitdemo.elf: $(USER_LIB_OBJS) $(USER_BUILD)/waitdemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/waitdemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/preempt_worker.o: $(USER_DIR)/tests/preempt_worker.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/preempt_worker.elf: $(USER_LIB_OBJS) $(USER_BUILD)/preempt_worker.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/preempt_worker.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/preempt_mix.o: $(USER_DIR)/tests/preempt_mix.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/preempt_mix.elf: $(USER_LIB_OBJS) $(USER_BUILD)/preempt_mix.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/preempt_mix.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/ipcdemo.o: $(USER_DIR)/tests/ipcdemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/ipcdemo.elf: $(USER_LIB_OBJS) $(USER_BUILD)/ipcdemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/ipcdemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/ipc_victim.o: $(USER_DIR)/tests/ipc_victim.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/ipc_victim.elf: $(USER_LIB_OBJS) $(USER_BUILD)/ipc_victim.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/ipc_victim.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/syncdemo.o: $(USER_DIR)/tests/syncdemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/syncdemo.elf: $(USER_LIB_OBJS) $(USER_BUILD)/syncdemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/syncdemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/synccleanup.o: $(USER_DIR)/tests/synccleanup.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/synccleanup.elf: $(USER_LIB_OBJS) $(USER_BUILD)/synccleanup.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/synccleanup.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/bankerdemo.o: $(USER_DIR)/tests/bankerdemo.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/bankerdemo.elf: $(USER_LIB_OBJS) $(USER_BUILD)/bankerdemo.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/bankerdemo.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/bankercleanup.o: $(USER_DIR)/tests/bankercleanup.c $(USER_DIR)/include/myos.h include/myos/*.h | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/bankercleanup.elf: $(USER_LIB_OBJS) $(USER_BUILD)/bankercleanup.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $(USER_LIB_OBJS) $(USER_BUILD)/bankercleanup.o 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/%.o: $(USER_DIR)/tests/%.S | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) -m32 $(USER_INCLUDES) -c -x assembler-with-cpp $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/%.elf: $(USER_BUILD)/%.o $(USER_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(USER_LDS) -o $@ $< 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_BUILD)/%.bin: $(USER_BUILD)/%.elf | $(BUILD_DIR)
	$(OBJCOPY) -O binary $< $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(USER_EMBED_PROD_INC): $(USER_HELLO_BIN) $(USER_PSDEMO_BIN) $(USER_STATEDEMO_BIN) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@printf 'EMBED_USER_IMG hello, "%s"\n' "$(USER_HELLO_BIN)" > $@
	@printf 'EMBED_USER_IMG psdemo, "%s"\n' "$(USER_PSDEMO_BIN)" >> $@
	@printf 'EMBED_USER_IMG statedemo, "%s"\n' "$(USER_STATEDEMO_BIN)" >> $@

$(USER_EMBED_SUITE_INC): $(patsubst %,$(USER_BUILD)/%.bin,$(USER_EVIL_NAMES)) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_EVIL_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_FPU_INC): $(patsubst %,$(USER_BUILD)/%.bin,$(USER_FPU_NAMES)) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_FPU_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_SCHED_INC): $(USER_SCHED_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_SCHED_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_FORK_INC): $(USER_FORK_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_FORK_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_EXEC_INC): $(USER_EXEC_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_EXEC_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_WAIT_INC): $(USER_WAIT_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_WAIT_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_PREEMPT_INC): $(USER_PREEMPT_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_PREEMPT_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_IPC_INC): $(USER_IPC_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_IPC_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_SYNC_INC): $(USER_SYNC_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_SYNC_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_BANKER_INC): $(USER_BANKER_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_BANKER_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

$(USER_EMBED_PF_INC): $(USER_PF_BINS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@: > $@
	@for name in $(USER_PF_NAMES); do \
		printf 'EMBED_USER_IMG %s, "%s/%s.bin"\n' "$$name" "$(USER_BUILD)" "$$name" >> $@; \
	done

# ============================================================
# Kernel Build (Experiment 4b)
# ============================================================

KERNEL_ASM_SRCS := $(KERNEL_DIR)/arch/x86/entry.S \
                   $(KERNEL_DIR)/arch/x86/gdt_flush.S \
                   $(KERNEL_DIR)/arch/x86/isr.S \
                   $(KERNEL_DIR)/arch/x86/paging_enable.S \
                   $(KERNEL_DIR)/arch/x86/swtch.S \
                   $(KERNEL_DIR)/arch/x86/wp_probe.S \
                   $(KERNEL_DIR)/arch/x86/user_images.S
KERNEL_C_SRCS   := $(KERNEL_DIR)/core/main.c \
                   $(KERNEL_DIR)/core/panic.c \
                   $(KERNEL_DIR)/core/exception.c \
                   $(KERNEL_DIR)/core/pcb.c \
                   $(KERNEL_DIR)/core/waitq.c \
                   $(KERNEL_DIR)/core/sched.c \
                   $(KERNEL_DIR)/core/user.c \
                   $(KERNEL_DIR)/core/user_images.c \
                   $(KERNEL_DIR)/ipc/ipc.c \
                   $(KERNEL_DIR)/mm/pmm.c \
                   $(KERNEL_DIR)/mm/paging.c \
                   $(KERNEL_DIR)/mm/aspace.c \
                   $(KERNEL_DIR)/resource/banker.c \
                   $(KERNEL_DIR)/sync/sync.c \
                   $(KERNEL_DIR)/arch/x86/hal.c \
                   $(KERNEL_DIR)/arch/x86/gdt.c \
                   $(KERNEL_DIR)/arch/x86/tss.c \
                   $(KERNEL_DIR)/arch/x86/idt.c \
                   $(KERNEL_DIR)/arch/x86/irq.c \
                   $(KERNEL_DIR)/drivers/vga.c \
                   $(KERNEL_DIR)/drivers/serial.c \
                   $(KERNEL_DIR)/drivers/pic.c \
                   $(KERNEL_DIR)/drivers/pit.c \
                   $(KERNEL_DIR)/syscall/uaccess.c \
                   $(KERNEL_DIR)/syscall/syscall.c \
                   $(KERNEL_DIR)/lib/printf.c \
                   $(KERNEL_DIR)/lib/string.c \
                   $(KERNEL_DIR)/lib/compiler_support.c

KERNEL_LIB_OBJS := $(BUILD_DIR)/kernel/lib/string.o $(BUILD_DIR)/kernel/lib/compiler_support.o
KERNEL_OBJS     := $(BUILD_DIR)/kernel/arch/x86/entry.o \
                   $(BUILD_DIR)/kernel/arch/x86/gdt_flush.o \
                   $(BUILD_DIR)/kernel/arch/x86/isr.o \
                   $(BUILD_DIR)/kernel/arch/x86/paging_enable.o \
                   $(BUILD_DIR)/kernel/arch/x86/swtch.o \
                   $(BUILD_DIR)/kernel/arch/x86/wp_probe.o \
                   $(BUILD_DIR)/kernel/arch/x86/user_images.o \
                   $(BUILD_DIR)/kernel/core/main.o \
                   $(BUILD_DIR)/kernel/core/panic.o \
                   $(BUILD_DIR)/kernel/core/exception.o \
                   $(BUILD_DIR)/kernel/core/pcb.o \
                   $(BUILD_DIR)/kernel/core/waitq.o \
                   $(BUILD_DIR)/kernel/core/sched.o \
                   $(BUILD_DIR)/kernel/core/user.o \
                   $(BUILD_DIR)/kernel/core/user_images.o \
                   $(BUILD_DIR)/kernel/ipc/ipc.o \
                   $(BUILD_DIR)/kernel/mm/pmm.o \
                   $(BUILD_DIR)/kernel/mm/paging.o \
                   $(BUILD_DIR)/kernel/mm/aspace.o \
                   $(BUILD_DIR)/kernel/resource/banker.o \
                   $(BUILD_DIR)/kernel/sync/sync.o \
                   $(BUILD_DIR)/kernel/arch/x86/hal.o \
                   $(BUILD_DIR)/kernel/arch/x86/gdt.o \
                   $(BUILD_DIR)/kernel/arch/x86/tss.o \
                   $(BUILD_DIR)/kernel/arch/x86/idt.o \
                   $(BUILD_DIR)/kernel/arch/x86/irq.o \
                   $(BUILD_DIR)/kernel/drivers/vga.o \
                   $(BUILD_DIR)/kernel/drivers/serial.o \
                   $(BUILD_DIR)/kernel/drivers/pic.o \
                   $(BUILD_DIR)/kernel/drivers/pit.o \
                   $(BUILD_DIR)/kernel/syscall/uaccess.o \
                   $(BUILD_DIR)/kernel/syscall/syscall.o \
                   $(BUILD_DIR)/kernel/lib/printf.o \
                   $(KERNEL_LIB_OBJS)

KERNEL_HDRS     := $(wildcard $(KERNEL_DIR)/core/*.h $(KERNEL_DIR)/ipc/*.h $(KERNEL_DIR)/mm/*.h $(KERNEL_DIR)/resource/*.h $(KERNEL_DIR)/sync/*.h $(KERNEL_DIR)/include/*.h $(KERNEL_DIR)/arch/*.h $(KERNEL_DIR)/arch/x86/*.h include/myos/*.h)

# string.c and compiler_support.c MUST disable tree-loop-distribute-patterns so GCC
# cannot rewrite their byte loops into recursive calls to memcpy/memset/memmove/memcmp.
$(BUILD_DIR)/kernel/lib/string.o: $(KERNEL_DIR)/lib/string.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -fno-tree-loop-distribute-patterns -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel/lib/compiler_support.o: $(KERNEL_DIR)/lib/compiler_support.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -fno-tree-loop-distribute-patterns -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel/%.o: $(KERNEL_DIR)/%.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel/%.o: $(KERNEL_DIR)/%.S $(BOOT_DIR)/boot.inc $(BOOT_DIR)/bootinfo.inc $(KERNEL_HDRS) $(USER_EMBED_PROD_INC) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) -m32 -I$(BOOT_DIR) -I$(USER_BUILD) $(KERNEL_INCLUDES) -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(KERNEL_ELF): $(KERNEL_OBJS) $(KERNEL_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(KERNEL_LDS) -o $@ $(KERNEL_OBJS) 2>&1 | tee -a $(BUILD_DIR)/build.log

$(KERNEL_BIN): $(KERNEL_ELF) | $(BUILD_DIR)
	$(OBJCOPY) -O binary $< $@ 2>&1 | tee -a $(BUILD_DIR)/build.log
	@sz=$$(stat -c%s $@); \
	if [ $$sz -gt $(KERNEL_MAX_BYTES) ]; then \
		echo "Error: $@ is $$sz bytes, exceeds $(KERNEL_MAX_BYTES) ($(KERNEL_MAX_SECTORS) sectors)"; \
		exit 1; \
	fi

$(KERNEL_SIZE_INC): $(KERNEL_BIN) | $(BUILD_DIR)
	@sz=$$(stat -c%s $<); \
	secs=$$(( (sz + 511) / 512 )); \
	printf "/* Auto-generated from %s (%s bytes) */\n#define KERNEL_SECTORS %s\n" "$<" "$$sz" "$$secs" > $@

# ============================================================
# Experiment 4b Test Kernels & Disk Images
# ============================================================

KERNEL_TEST_OBJS     := $(patsubst $(BUILD_DIR)/kernel/%,$(BUILD_DIR)/kernel_test/%,$(KERNEL_OBJS))
KERNEL_TEST_ELF      := $(BUILD_DIR)/kernel_test.elf
KERNEL_TEST_BIN      := $(BUILD_DIR)/kernel_test.bin
KERNEL_TEST_SIZE_INC := $(BUILD_DIR)/exp04b_test/kernel_size.inc

KERNEL_PANIC_OBJS     := $(patsubst $(BUILD_DIR)/kernel/%,$(BUILD_DIR)/kernel_panic/%,$(KERNEL_OBJS))
KERNEL_PANIC_ELF      := $(BUILD_DIR)/kernel_panic.elf
KERNEL_PANIC_BIN      := $(BUILD_DIR)/kernel_panic.bin
KERNEL_PANIC_SIZE_INC := $(BUILD_DIR)/exp04b_panic/kernel_size.inc

$(BUILD_DIR)/kernel_test/lib/string.o: $(KERNEL_DIR)/lib/string.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DTEST_BUILD -fno-tree-loop-distribute-patterns -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_test/lib/compiler_support.o: $(KERNEL_DIR)/lib/compiler_support.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DTEST_BUILD -fno-tree-loop-distribute-patterns -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_test/%.o: $(KERNEL_DIR)/%.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DTEST_BUILD -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_test/%.o: $(KERNEL_DIR)/%.S $(BOOT_DIR)/boot.inc $(BOOT_DIR)/bootinfo.inc $(KERNEL_HDRS) $(USER_EMBED_PROD_INC) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) -m32 -I$(BOOT_DIR) -I$(USER_BUILD) $(KERNEL_INCLUDES) -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(KERNEL_TEST_ELF): $(KERNEL_TEST_OBJS) $(KERNEL_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(KERNEL_LDS) -o $@ $(KERNEL_TEST_OBJS) 2>&1 | tee -a $(BUILD_DIR)/build.log

$(KERNEL_TEST_BIN): $(KERNEL_TEST_ELF) | $(BUILD_DIR)
	$(OBJCOPY) -O binary $< $@ 2>&1 | tee -a $(BUILD_DIR)/build.log
	@sz=$$(stat -c%s $@); \
	if [ $$sz -gt $(KERNEL_MAX_BYTES) ]; then \
		echo "Error: $@ is $$sz bytes, exceeds $(KERNEL_MAX_BYTES) ($(KERNEL_MAX_SECTORS) sectors)"; \
		exit 1; \
	fi

$(KERNEL_TEST_SIZE_INC): $(KERNEL_TEST_BIN) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@sz=$$(stat -c%s $<); \
	secs=$$(( (sz + 511) / 512 )); \
	printf "/* Auto-generated from %s (%s bytes) */\n#define KERNEL_SECTORS %s\n" "$<" "$$sz" "$$secs" > $@

$(BUILD_DIR)/kernel_panic/lib/string.o: $(KERNEL_DIR)/lib/string.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DTEST_BUILD -DTEST_PANIC -fno-tree-loop-distribute-patterns -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_panic/lib/compiler_support.o: $(KERNEL_DIR)/lib/compiler_support.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DTEST_BUILD -DTEST_PANIC -fno-tree-loop-distribute-patterns -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_panic/%.o: $(KERNEL_DIR)/%.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(KERNEL_CFLAGS) -DTEST_BUILD -DTEST_PANIC -c $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_panic/%.o: $(KERNEL_DIR)/%.S $(BOOT_DIR)/boot.inc $(BOOT_DIR)/bootinfo.inc $(KERNEL_HDRS) $(USER_EMBED_PROD_INC) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) -m32 -I$(BOOT_DIR) -I$(USER_BUILD) $(KERNEL_INCLUDES) -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -DTEST_BUILD -DTEST_PANIC $< -o $@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(KERNEL_PANIC_ELF): $(KERNEL_PANIC_OBJS) $(KERNEL_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(KERNEL_LDS) -o $@ $(KERNEL_PANIC_OBJS) 2>&1 | tee -a $(BUILD_DIR)/build.log

$(KERNEL_PANIC_BIN): $(KERNEL_PANIC_ELF) | $(BUILD_DIR)
	$(OBJCOPY) -O binary $< $@ 2>&1 | tee -a $(BUILD_DIR)/build.log
	@sz=$$(stat -c%s $@); \
	if [ $$sz -gt $(KERNEL_MAX_BYTES) ]; then \
		echo "Error: $@ is $$sz bytes, exceeds $(KERNEL_MAX_BYTES) ($(KERNEL_MAX_SECTORS) sectors)"; \
		exit 1; \
	fi

$(KERNEL_PANIC_SIZE_INC): $(KERNEL_PANIC_BIN) | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@sz=$$(stat -c%s $<); \
	secs=$$(( (sz + 511) / 512 )); \
	printf "/* Auto-generated from %s (%s bytes) */\n#define KERNEL_SECTORS %s\n" "$<" "$$sz" "$$secs" > $@

EXP04B_STAGE2_TEST_BIN      := $(BUILD_DIR)/stage2_exp04b_test.bin
EXP04B_STAGE2_POISON_BIN    := $(BUILD_DIR)/stage2_exp04b_poison.bin
EXP04B_STAGE2_BAD_MAGIC_BIN := $(BUILD_DIR)/stage2_exp04b_bad_magic.bin
EXP04B_STAGE2_PANIC_BIN     := $(BUILD_DIR)/stage2_exp04b_panic.bin

$(EXP04B_STAGE2_TEST_BIN): $(STAGE2_SRC) $(KERNEL_TEST_SIZE_INC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-I$(BUILD_DIR)/exp04b_test -DTEST_BUILD)

$(EXP04B_STAGE2_POISON_BIN): $(STAGE2_SRC) $(KERNEL_TEST_SIZE_INC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-I$(BUILD_DIR)/exp04b_test -DTEST_BUILD -DTEST_POISON_RAM)

$(EXP04B_STAGE2_BAD_MAGIC_BIN): $(STAGE2_SRC) $(KERNEL_TEST_SIZE_INC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-I$(BUILD_DIR)/exp04b_test -DTEST_BUILD -DTEST_BAD_BOOT_MAGIC)

$(EXP04B_STAGE2_PANIC_BIN): $(STAGE2_SRC) $(KERNEL_PANIC_SIZE_INC) | $(BUILD_DIR)
	$(call BUILD_STAGE2,$@,-I$(BUILD_DIR)/exp04b_panic -DTEST_BUILD)

$(EXP04B_TEST_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04B_STAGE2_TEST_BIN) $(KERNEL_TEST_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04B_STAGE2_TEST_BIN) of=$@ seek=1 conv=notrunc status=none
	dd if=$(KERNEL_TEST_BIN) of=$@ seek=17 conv=notrunc status=none

$(EXP04B_POISON_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04B_STAGE2_POISON_BIN) $(KERNEL_TEST_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04B_STAGE2_POISON_BIN) of=$@ seek=1 conv=notrunc status=none
	dd if=$(KERNEL_TEST_BIN) of=$@ seek=17 conv=notrunc status=none

$(EXP04B_BAD_MAGIC_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04B_STAGE2_BAD_MAGIC_BIN) $(KERNEL_TEST_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04B_STAGE2_BAD_MAGIC_BIN) of=$@ seek=1 conv=notrunc status=none
	dd if=$(KERNEL_TEST_BIN) of=$@ seek=17 conv=notrunc status=none

$(EXP04B_PANIC_IMAGE): $(EXP04_STAGE1_TEST_BIN) $(EXP04B_STAGE2_PANIC_BIN) $(KERNEL_PANIC_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$@ conv=notrunc status=none
	dd if=$(EXP04B_STAGE2_PANIC_BIN) of=$@ seek=1 conv=notrunc status=none
	dd if=$(KERNEL_PANIC_BIN) of=$@ seek=17 conv=notrunc status=none

# ============================================================
# Experiment 5a Test Kernels & Disk Images (divzero, gp)
# ============================================================
define EXP05A_KERNEL_RULES
KERNEL_$(1)_OBJS     := $$(patsubst $(BUILD_DIR)/kernel/%,$(BUILD_DIR)/kernel_$(1)/%,$(KERNEL_OBJS))
KERNEL_$(1)_ELF      := $(BUILD_DIR)/kernel_$(1).elf
KERNEL_$(1)_BIN      := $(BUILD_DIR)/kernel_$(1).bin
KERNEL_$(1)_SIZE_INC := $(BUILD_DIR)/exp05a_$(1)/kernel_size.inc
EXP05A_$(1)_STAGE2   := $(BUILD_DIR)/stage2_exp05a_$(1).bin

$(BUILD_DIR)/kernel_$(1)/lib/string.o: $(KERNEL_DIR)/lib/string.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $$(dir $$@)
	$(CC) $(KERNEL_CFLAGS) $(2) -fno-tree-loop-distribute-patterns -c $$< -o $$@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_$(1)/lib/compiler_support.o: $(KERNEL_DIR)/lib/compiler_support.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $$(dir $$@)
	$(CC) $(KERNEL_CFLAGS) $(2) -fno-tree-loop-distribute-patterns -c $$< -o $$@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_$(1)/%.o: $(KERNEL_DIR)/%.c $(KERNEL_HDRS) | $(BUILD_DIR)
	@mkdir -p $$(dir $$@)
	$(CC) $(KERNEL_CFLAGS) $(2) -c $$< -o $$@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$(BUILD_DIR)/kernel_$(1)/%.o: $(KERNEL_DIR)/%.S $(BOOT_DIR)/boot.inc $(BOOT_DIR)/bootinfo.inc $(KERNEL_HDRS) $(USER_EMBED_PROD_INC) | $(BUILD_DIR)
	@mkdir -p $$(dir $$@)
	$(CC) -m32 -I$(BOOT_DIR) -I$(USER_BUILD) $(KERNEL_INCLUDES) -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) $(2) $$< -o $$@ 2>&1 | tee -a $(BUILD_DIR)/build.log

$$(KERNEL_$(1)_ELF): $$(KERNEL_$(1)_OBJS) $(KERNEL_LDS) | $(BUILD_DIR)
	$(LD) $(LDFLAGS) -T $(KERNEL_LDS) -o $$@ $$(KERNEL_$(1)_OBJS) 2>&1 | tee -a $(BUILD_DIR)/build.log

$$(KERNEL_$(1)_BIN): $$(KERNEL_$(1)_ELF) | $(BUILD_DIR)
	$(OBJCOPY) -O binary $$< $$@ 2>&1 | tee -a $(BUILD_DIR)/build.log
	@sz=$$$$(stat -c%s $$@); \
	if [ $$$$sz -gt $(KERNEL_MAX_BYTES) ]; then \
		echo "Error: $$@ is $$$$sz bytes, exceeds $(KERNEL_MAX_BYTES) ($(KERNEL_MAX_SECTORS) sectors)"; \
		exit 1; \
	fi

$$(KERNEL_$(1)_SIZE_INC): $$(KERNEL_$(1)_BIN) | $(BUILD_DIR)
	@mkdir -p $$(dir $$@)
	@sz=$$$$(stat -c%s $$<); \
	secs=$$$$(( (sz + 511) / 512 )); \
	printf "/* Auto-generated from %s (%s bytes) */\n#define KERNEL_SECTORS %s\n" "$$<" "$$$$sz" "$$$$secs" > $$@

$$(EXP05A_$(1)_STAGE2): $(STAGE2_SRC) $$(KERNEL_$(1)_SIZE_INC) | $(BUILD_DIR)
	$$(call BUILD_STAGE2,$$@,-I$(BUILD_DIR)/exp05a_$(1) -DTEST_BUILD)

$(BUILD_DIR)/myos_exp05a_$(1).img: $(EXP04_STAGE1_TEST_BIN) $$(EXP05A_$(1)_STAGE2) $$(KERNEL_$(1)_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$$@ bs=512 count=2880 status=none
	dd if=$(EXP04_STAGE1_TEST_BIN) of=$$@ conv=notrunc status=none
	dd if=$$(EXP05A_$(1)_STAGE2) of=$$@ seek=1 conv=notrunc status=none
	dd if=$$(KERNEL_$(1)_BIN) of=$$@ seek=17 conv=notrunc status=none
endef

$(eval $(call EXP05A_KERNEL_RULES,divzero,-DTEST_BUILD -DTEST_TRIGGER_DIVZERO))
$(eval $(call EXP05A_KERNEL_RULES,gp,-DTEST_BUILD -DTEST_TRIGGER_GP))
$(eval $(call EXP05A_KERNEL_RULES,user_suite,-DTEST_BUILD -DTEST_USER_SUITE))
$(eval $(call EXP05A_KERNEL_RULES,exp06_suite,-DTEST_BUILD -DTEST_USER_SUITE -DTEST_PCB_SLOTS))
$(eval $(call EXP05A_KERNEL_RULES,exp06_kstack,-DTEST_BUILD -DTEST_KSTACK_SMASH))
$(eval $(call EXP05A_KERNEL_RULES,exp06_nmi,-DTEST_BUILD -DTEST_TRIGGER_NMI))
$(eval $(call EXP05A_KERNEL_RULES,exp07_suite,-DTEST_BUILD -DTEST_USER_SUITE -DTEST_PCB_SLOTS -DTEST_STATE_TRACE))
$(eval $(call EXP05A_KERNEL_RULES,exp07_illegal,-DTEST_BUILD -DTEST_ILLEGAL_TRANSITION))
$(eval $(call EXP05A_KERNEL_RULES,exp07_invariant,-DTEST_BUILD -DTEST_BREAK_INVARIANT))
$(eval $(call EXP05A_KERNEL_RULES,exp07_reap_running,-DTEST_BUILD -DTEST_REAP_RUNNING))
$(eval $(call EXP05A_KERNEL_RULES,exp08a_suite,-DTEST_BUILD -DTEST_USER_SUITE -DTEST_PCB_SLOTS -DTEST_STATE_TRACE -DTEST_FPU_SUITE))
$(eval $(call EXP05A_KERNEL_RULES,exp08a_yield,-DTEST_BUILD -DTEST_SCHED_YIELD -DTEST_SCHED_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp08a_sleep_yield,-DTEST_BUILD -DTEST_SCHED_SLEEP_YIELD -DTEST_SCHED_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp08a_stack_canary,-DTEST_BUILD -DTEST_SCHED_SMASH -DTEST_SCHED_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp08b1_forkdemo,-DTEST_BUILD -DTEST_FORK_DEMO -DTEST_FORK_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp08b1_forkstress,-DTEST_BUILD -DTEST_FORK_STRESS -DTEST_FORK_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp08b2_execdemo,-DTEST_BUILD -DTEST_EXEC_DEMO -DTEST_EXEC_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp08b3_waitdemo,-DTEST_BUILD -DTEST_WAIT_DEMO -DTEST_WAIT_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp09_preempt,-DTEST_BUILD -DTEST_PREEMPT_DEMO -DTEST_PREEMPT_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp09_mix,-DTEST_BUILD -DTEST_PREEMPT_MIX -DTEST_PREEMPT_IMAGES -DTEST_SCHED_IMAGES -DTEST_EXEC_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp10_ipcdemo,-DTEST_BUILD -DTEST_IPC_DEMO -DTEST_IPC_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp10_cleanup,-DTEST_BUILD -DTEST_IPC_CLEANUP -DTEST_IPC_IMAGES -DTEST_SCHED_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp11_syncdemo,-DTEST_BUILD -DTEST_SYNC_DEMO -DTEST_SYNC_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp11_synccleanup,-DTEST_BUILD -DTEST_SYNC_CLEANUP -DTEST_SYNC_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp12_bankerdemo,-DTEST_BUILD -DTEST_BANKER_DEMO -DTEST_BANKER_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp12_cleanup,-DTEST_BUILD -DTEST_BANKER_CLEANUP -DTEST_BANKER_IMAGES))
$(eval $(call EXP05A_KERNEL_RULES,exp13_pf,-DTEST_BUILD -DTEST_EXP13_PF -DTEST_PF_IMAGES))

$(BUILD_DIR)/kernel_user_suite/arch/x86/user_images.o: $(USER_EMBED_SUITE_INC)
$(BUILD_DIR)/kernel_exp06_suite/arch/x86/user_images.o: $(USER_EMBED_SUITE_INC)
$(BUILD_DIR)/kernel_exp07_suite/arch/x86/user_images.o: $(USER_EMBED_SUITE_INC)
$(BUILD_DIR)/kernel_exp08a_suite/arch/x86/user_images.o: $(USER_EMBED_SUITE_INC) $(USER_EMBED_FPU_INC)
$(BUILD_DIR)/kernel_exp08a_yield/arch/x86/user_images.o: $(USER_EMBED_SCHED_INC)
$(BUILD_DIR)/kernel_exp08a_sleep_yield/arch/x86/user_images.o: $(USER_EMBED_SCHED_INC)
$(BUILD_DIR)/kernel_exp08a_stack_canary/arch/x86/user_images.o: $(USER_EMBED_SCHED_INC)
$(BUILD_DIR)/kernel_exp08a_suite/arch/x86/user_images.o: $(USER_EMBED_SUITE_INC) $(USER_EMBED_FPU_INC)
$(BUILD_DIR)/kernel_exp08b1_forkdemo/arch/x86/user_images.o: $(USER_EMBED_FORK_INC)
$(BUILD_DIR)/kernel_exp08b1_forkstress/arch/x86/user_images.o: $(USER_EMBED_FORK_INC)
$(BUILD_DIR)/kernel_exp08b2_execdemo/arch/x86/user_images.o: $(USER_EMBED_EXEC_INC)
$(BUILD_DIR)/kernel_exp08b3_waitdemo/arch/x86/user_images.o: $(USER_EMBED_WAIT_INC)
$(BUILD_DIR)/kernel_exp09_preempt/arch/x86/user_images.o: $(USER_EMBED_PREEMPT_INC)
$(BUILD_DIR)/kernel_exp09_mix/arch/x86/user_images.o: $(USER_EMBED_PREEMPT_INC) $(USER_EMBED_SCHED_INC) $(USER_EMBED_EXEC_INC)
$(BUILD_DIR)/kernel_exp10_ipcdemo/arch/x86/user_images.o: $(USER_EMBED_IPC_INC)
$(BUILD_DIR)/kernel_exp10_cleanup/arch/x86/user_images.o: $(USER_EMBED_IPC_INC) $(USER_EMBED_SCHED_INC)
$(BUILD_DIR)/kernel_exp11_syncdemo/arch/x86/user_images.o: $(USER_EMBED_SYNC_INC)
$(BUILD_DIR)/kernel_exp11_synccleanup/arch/x86/user_images.o: $(USER_EMBED_SYNC_INC)
$(BUILD_DIR)/kernel_exp12_bankerdemo/arch/x86/user_images.o: $(USER_EMBED_BANKER_INC)
$(BUILD_DIR)/kernel_exp12_cleanup/arch/x86/user_images.o: $(USER_EMBED_BANKER_INC)
$(BUILD_DIR)/kernel_exp13_pf/arch/x86/user_images.o: $(USER_EMBED_PF_INC)

$(EXP05B_SUITE_IMAGE): $(BUILD_DIR)/myos_exp05a_user_suite.img
	cp $< $@

$(EXP06_SUITE_IMAGE): $(BUILD_DIR)/myos_exp05a_exp06_suite.img
	cp $< $@

$(EXP06_KSTACK_IMAGE): $(BUILD_DIR)/myos_exp05a_exp06_kstack.img
	cp $< $@

$(EXP06_NMI_IMAGE): $(BUILD_DIR)/myos_exp05a_exp06_nmi.img
	cp $< $@

$(EXP07_SUITE_IMAGE): $(BUILD_DIR)/myos_exp05a_exp07_suite.img
	cp $< $@

$(EXP07_ILLEGAL_IMAGE): $(BUILD_DIR)/myos_exp05a_exp07_illegal.img
	cp $< $@

$(EXP07_INVARIANT_IMAGE): $(BUILD_DIR)/myos_exp05a_exp07_invariant.img
	cp $< $@

$(EXP07_REAP_RUNNING_IMAGE): $(BUILD_DIR)/myos_exp05a_exp07_reap_running.img
	cp $< $@

$(EXP08A_YIELD_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08a_yield.img
	cp $< $@

$(EXP08A_SLEEP_YIELD_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08a_sleep_yield.img
	cp $< $@

$(EXP08A_STACK_CANARY_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08a_stack_canary.img
	cp $< $@

$(EXP08A_SUITE_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08a_suite.img
	cp $< $@

$(EXP08B1_FORKDEMO_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08b1_forkdemo.img
	cp $< $@

$(EXP08B1_FORKSTRESS_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08b1_forkstress.img
	cp $< $@

$(EXP08B2_EXECDEMO_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08b2_execdemo.img
	cp $< $@

$(EXP08B3_WAITDEMO_IMAGE): $(BUILD_DIR)/myos_exp05a_exp08b3_waitdemo.img
	cp $< $@

$(EXP09_PREEMPT_IMAGE): $(BUILD_DIR)/myos_exp05a_exp09_preempt.img
	cp $< $@

$(EXP09_MIX_IMAGE): $(BUILD_DIR)/myos_exp05a_exp09_mix.img
	cp $< $@

$(EXP10_IPCDEMO_IMAGE): $(BUILD_DIR)/myos_exp05a_exp10_ipcdemo.img
	cp $< $@

$(EXP10_CLEANUP_IMAGE): $(BUILD_DIR)/myos_exp05a_exp10_cleanup.img
	cp $< $@

$(EXP11_SYNCDEMO_IMAGE): $(BUILD_DIR)/myos_exp05a_exp11_syncdemo.img
	cp $< $@

$(EXP11_CLEANUP_IMAGE): $(BUILD_DIR)/myos_exp05a_exp11_synccleanup.img
	cp $< $@

$(EXP12_BANKERDEMO_IMAGE): $(BUILD_DIR)/myos_exp05a_exp12_bankerdemo.img
	cp $< $@

$(EXP12_CLEANUP_IMAGE): $(BUILD_DIR)/myos_exp05a_exp12_cleanup.img
	cp $< $@

$(EXP13_PF_IMAGE): $(BUILD_DIR)/myos_exp05a_exp13_pf.img
	cp $< $@

.PHONY: kernel kernel-skeleton
kernel: $(KERNEL_ELF) $(KERNEL_BIN) $(KERNEL_SIZE_INC)
kernel-skeleton: $(KERNEL_LIB_OBJS)

# ============================================================
# Run targets
# ============================================================

# Run QEMU with serial stdio (production image: stage1 + stage2 + kernel)
.PHONY: run
run: $(EXP03_IMAGE)
	$(QEMU) \
		-m 128M \
		-drive format=raw,file=$(EXP03_IMAGE) \
		-serial stdio \
		-no-reboot \
		-no-shutdown \
		-d int,cpu_reset \
		-D $(QEMU_LOG)

# Run smoke test (headless, with debug exit)
.PHONY: run-smoke
run-smoke: $(IMAGE)
	$(QEMU) \
		-drive format=raw,file=$(IMAGE) \
		-serial stdio \
		-no-reboot \
		-no-shutdown \
		-d int,cpu_reset \
		-D $(QEMU_LOG)

# Run QEMU headless with serial log and debug exit
.PHONY: run-headless
run-headless: $(EXP03_IMAGE)
	$(QEMU) \
		-drive format=raw,file=$(EXP03_IMAGE) \
		-display none \
		-serial file:$(SERIAL_LOG) \
		-device isa-debug-exit,iobase=$(DEBUG_EXIT_PORT),iosize=0x01 \
		-no-reboot \
		-no-shutdown

# Run QEMU paused for GDB attachment
.PHONY: debug
debug: $(EXP03_IMAGE)
	$(QEMU) \
		-m 128M \
		-drive format=raw,file=$(EXP03_IMAGE) \
		-serial stdio \
		-no-reboot \
		-no-shutdown \
		-d int,cpu_reset \
		-D $(QEMU_LOG) \
		-s -S

# Run gdb from repo root with scripts/gdb-init
.PHONY: gdb
gdb:
	$(GDB) -x $(SCRIPTS_DIR)/gdb-init

# ============================================================
# Host Unit Tests (ASan + UBSan)
# ============================================================
HOST_CC     ?= gcc
HOST_CFLAGS := -std=c11 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
               -Wall -Wextra -Werror -I$(KERNEL_DIR) -I$(KERNEL_DIR)/include -Iinclude
UNIT_DIR    := $(TESTS_DIR)/unit
UNIT_BUILD  := $(BUILD_DIR)/unit
UNIT_BINS   := $(UNIT_BUILD)/test_printf $(UNIT_BUILD)/test_string $(UNIT_BUILD)/test_ksafe \
               $(UNIT_BUILD)/test_uaccess $(UNIT_BUILD)/test_uaccess_translate \
               $(UNIT_BUILD)/test_syscall_table \
               $(UNIT_BUILD)/test_idt_encode $(UNIT_BUILD)/test_trapframe \
               $(UNIT_BUILD)/test_gdt_user $(UNIT_BUILD)/test_tss \
               $(UNIT_BUILD)/test_user_status $(UNIT_BUILD)/test_pcb \
               $(UNIT_BUILD)/test_procstate $(UNIT_BUILD)/test_cpu_ctx \
               $(UNIT_BUILD)/test_sched $(UNIT_BUILD)/test_fork \
               $(UNIT_BUILD)/test_exec $(UNIT_BUILD)/test_wait \
               $(UNIT_BUILD)/test_preempt $(UNIT_BUILD)/test_ipc \
               $(UNIT_BUILD)/test_sync $(UNIT_BUILD)/test_banker \
               $(UNIT_BUILD)/test_pmm $(UNIT_BUILD)/test_paging $(UNIT_BUILD)/test_aspace

$(UNIT_BUILD)/test_printf: $(UNIT_DIR)/test_printf.c $(KERNEL_DIR)/lib/printf.c $(KERNEL_DIR)/lib/string.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_string: $(UNIT_DIR)/test_string.c $(KERNEL_DIR)/lib/string.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_ksafe: $(UNIT_DIR)/test_ksafe.c $(KERNEL_DIR)/lib/string.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_uaccess: $(UNIT_DIR)/test_uaccess.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/lib/string.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_uaccess_translate: $(UNIT_DIR)/test_uaccess_translate.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/lib/string.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_syscall_table: $(UNIT_DIR)/test_syscall_table.c $(KERNEL_DIR)/syscall/syscall.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/resource/banker.c $(KERNEL_DIR)/sync/sync.c $(KERNEL_DIR)/core/waitq.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_SYNC_LINKED -DTEST_BANKER_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_idt_encode: $(UNIT_DIR)/test_idt_encode.c $(KERNEL_DIR)/arch/x86/idt.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_trapframe: $(UNIT_DIR)/test_trapframe.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_gdt_user: $(UNIT_DIR)/test_gdt_user.c $(KERNEL_DIR)/arch/x86/gdt.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_tss: $(UNIT_DIR)/test_tss.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_user_status: $(UNIT_DIR)/test_user_status.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_pcb: $(UNIT_DIR)/test_pcb.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/arch/x86/gdt.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_procstate: $(UNIT_DIR)/test_procstate.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_cpu_ctx: $(UNIT_DIR)/test_cpu_ctx.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(UNIT_BUILD)/test_sched: $(UNIT_DIR)/test_sched.c $(KERNEL_DIR)/core/sched.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_fork: $(UNIT_DIR)/test_fork.c $(KERNEL_DIR)/core/user.c $(KERNEL_DIR)/syscall/syscall.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/core/sched.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_FORK_LINKED -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_exec: $(UNIT_DIR)/test_exec.c $(KERNEL_DIR)/core/user.c $(KERNEL_DIR)/core/user_images.c $(KERNEL_DIR)/syscall/syscall.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/core/sched.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_EXEC_LINKED -DTEST_EXEC_IMAGES_LINKED -DTEST_FORK_LINKED -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_wait: $(UNIT_DIR)/test_wait.c $(KERNEL_DIR)/core/user.c $(KERNEL_DIR)/syscall/syscall.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_WAIT_LINKED -DTEST_FORK_LINKED -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_preempt: $(UNIT_DIR)/test_preempt.c $(KERNEL_DIR)/drivers/pit.c $(KERNEL_DIR)/arch/x86/irq.c $(KERNEL_DIR)/core/sched.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/core/user.c $(KERNEL_DIR)/syscall/syscall.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_PIT_LINKED -DTEST_SCHED_LINKED -DTEST_FORK_LINKED -DTEST_EXEC_LINKED -DTEST_WAIT_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_ipc: $(UNIT_DIR)/test_ipc.c $(KERNEL_DIR)/ipc/ipc.c $(KERNEL_DIR)/core/waitq.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_IPC_LINKED -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_sync: $(UNIT_DIR)/test_sync.c $(KERNEL_DIR)/sync/sync.c $(KERNEL_DIR)/syscall/syscall.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/core/waitq.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_SYNC_LINKED -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_banker: $(UNIT_DIR)/test_banker.c $(KERNEL_DIR)/resource/banker.c $(KERNEL_DIR)/core/user.c $(KERNEL_DIR)/core/user_images.c $(KERNEL_DIR)/syscall/syscall.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/core/waitq.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_BANKER_LINKED -DTEST_SCHED_LINKED -DTEST_FORK_LINKED -DTEST_EXEC_LINKED -DTEST_EXEC_IMAGES_LINKED -DTEST_WAIT_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_pmm: $(UNIT_DIR)/test_pmm.c $(KERNEL_DIR)/mm/pmm.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_paging: $(UNIT_DIR)/test_paging.c $(KERNEL_DIR)/mm/paging.c $(KERNEL_DIR)/mm/pmm.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_PAGING_LINKED -DTEST_SCHED_LINKED -Itests/unit $^ -o $@

$(UNIT_BUILD)/test_aspace: $(UNIT_DIR)/test_aspace.c $(KERNEL_DIR)/mm/aspace.c $(KERNEL_DIR)/core/pcb.c $(KERNEL_DIR)/core/user.c $(KERNEL_DIR)/syscall/uaccess.c $(KERNEL_DIR)/mm/paging.c $(KERNEL_DIR)/mm/pmm.c $(KERNEL_DIR)/lib/string.c $(UNIT_DIR)/stubs/kernel_stubs.c | $(BUILD_DIR)
	@mkdir -p $(UNIT_BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -DTEST_BUILD -DTEST_PAGING_LINKED -DTEST_ASPACE_LINKED -DTEST_FORK_LINKED -Itests/unit $^ -o $@

.PHONY: unit
unit: $(UNIT_BINS)
	@echo "=== Running host unit tests (ASan + UBSan) ==="
	@$(UNIT_BUILD)/test_printf
	@$(UNIT_BUILD)/test_string
	@$(UNIT_BUILD)/test_ksafe
	@$(UNIT_BUILD)/test_uaccess
	@$(UNIT_BUILD)/test_uaccess_translate
	@$(UNIT_BUILD)/test_syscall_table
	@$(UNIT_BUILD)/test_idt_encode
	@$(UNIT_BUILD)/test_trapframe
	@$(UNIT_BUILD)/test_gdt_user
	@$(UNIT_BUILD)/test_tss
	@$(UNIT_BUILD)/test_user_status
	@$(UNIT_BUILD)/test_pcb
	@$(UNIT_BUILD)/test_procstate
	@$(UNIT_BUILD)/test_cpu_ctx
	@$(UNIT_BUILD)/test_sched
	@$(UNIT_BUILD)/test_fork
	@$(UNIT_BUILD)/test_exec
	@$(UNIT_BUILD)/test_wait
	@$(UNIT_BUILD)/test_preempt
	@$(UNIT_BUILD)/test_ipc
	@$(UNIT_BUILD)/test_sync
	@$(UNIT_BUILD)/test_banker
	@$(UNIT_BUILD)/test_pmm
	@$(UNIT_BUILD)/test_paging
	@$(UNIT_BUILD)/test_aspace

# ============================================================
# Test targets
# ============================================================

# Run all tests (unit + smoke + exp03 + exp04 + exp04b + exp05a + exp05b + exp06 + exp07 + exp08a + exp08b1 + exp08b2 + exp08b3 + exp09 + exp10 + exp11 + exp12)
.PHONY: test
test: unit $(IMAGE) $(IMAGE_FAIL) $(EXP03_TEST_IMAGE) $(EXP03_NOSTAGE2_IMAGE) $(EXP03_BADMAGIC_IMAGE) $(EXP03_RETRY_IMAGE) $(EXP04_TEST_IMAGE) $(EXP04_A20_FORCED_IMAGE) $(EXP04_NO_E820_IMAGE) $(EXP04_A20_FAIL_IMAGE) $(EXP04B_TEST_IMAGE) $(EXP04B_POISON_IMAGE) $(EXP04B_BAD_MAGIC_IMAGE) $(EXP04B_PANIC_IMAGE) $(EXP05A_DIVZERO_IMAGE) $(EXP05A_GP_IMAGE) $(EXP05B_SUITE_IMAGE) $(EXP06_SUITE_IMAGE) $(EXP06_KSTACK_IMAGE) $(EXP06_NMI_IMAGE) $(EXP07_SUITE_IMAGE) $(EXP07_ILLEGAL_IMAGE) $(EXP07_INVARIANT_IMAGE) $(EXP07_REAP_RUNNING_IMAGE) $(EXP08A_YIELD_IMAGE) $(EXP08A_SLEEP_YIELD_IMAGE) $(EXP08A_STACK_CANARY_IMAGE) $(EXP08A_SUITE_IMAGE) $(EXP08B1_FORKDEMO_IMAGE) $(EXP08B1_FORKSTRESS_IMAGE) $(EXP08B2_EXECDEMO_IMAGE) $(EXP08B3_WAITDEMO_IMAGE) $(EXP09_PREEMPT_IMAGE) $(EXP09_MIX_IMAGE) $(EXP10_IPCDEMO_IMAGE) $(EXP10_CLEANUP_IMAGE) $(EXP11_SYNCDEMO_IMAGE) $(EXP11_CLEANUP_IMAGE) $(EXP12_BANKERDEMO_IMAGE) $(EXP12_CLEANUP_IMAGE) $(EXP13_PF_IMAGE) $(KERNEL_ELF) $(USER_EVIL_ELFS) $(USER_SCHED_ELFS) $(USER_FORK_ELFS) $(USER_EXEC_ELFS) $(USER_WAIT_ELFS) $(USER_PREEMPT_ELFS) $(USER_IPC_ELFS) $(USER_SYNC_ELFS) $(USER_BANKER_ELFS) $(USER_PF_ELFS)
	@$(SCRIPTS_DIR)/check-eof-newline.sh
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" $(SCRIPTS_DIR)/check-env.sh || { echo "Environment check failed"; exit 1; }
	@echo "=== Running smoke tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/smoke.sh $(IMAGE) 33
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/smoke.sh $(IMAGE_FAIL) 35
	@echo "=== Running exp03 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp03.sh
	@echo "=== Running exp04 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp04.sh
	@echo "=== Running exp04b tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp04b.sh
	@echo "=== Running exp05a tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp05a.sh
	@echo "=== Running exp05b tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp05b.sh
	@echo "=== Running exp06 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp06.sh
	@echo "=== Running exp07 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp07.sh
	@echo "=== Running exp08a tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp08a.sh
	@echo "=== Running exp08b1 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp08b1.sh
	@echo "=== Running exp08b2 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp08b2.sh
	@echo "=== Running exp08b3 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp08b3.sh
	@echo "=== Running exp09 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp09.sh
	@echo "=== Running exp10 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp10.sh
	@echo "=== Running exp11 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp11.sh
	@echo "=== Running exp12 tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp12.sh
	@echo "=== Running exp13 M2.3 page-fault tests ==="
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/exp13_pf.sh
	@# Check for warnings or errors in the build log
	@if grep -qiE "warning:|error:" $(BUILD_DIR)/build.log 2>/dev/null; then \
		echo "ERROR: Build produced warnings or errors"; \
		grep -iE "warning:|error:" $(BUILD_DIR)/build.log; \
		exit 1; \
	fi

# Lint C sources (fails on warnings when sources exist)
.PHONY: lint
lint:
	@$(SCRIPTS_DIR)/check-eof-newline.sh
	@$(SCRIPTS_DIR)/check-state-writes.sh
	@$(SCRIPTS_DIR)/check-sched-rules.sh
	@if find $(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) -name '*.c' 2>/dev/null | grep -q .; then \
		command -v $(CPPCHECK) >/dev/null 2>&1 || { echo "ERROR: cppcheck not found but C sources exist"; exit 1; }; \
		command -v $(CLANG_TIDY) >/dev/null 2>&1 || { echo "ERROR: clang-tidy not found but C sources exist"; exit 1; }; \
		$(CPPCHECK) --error-exitcode=1 --enable=warning,style,performance,portability --inline-suppr \
			--std=c11 \
			-Ikernel -Ikernel/include -Iinclude -Iuser/include -Iboot \
			$(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) && \
		find $(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) -name '*.c' 2>/dev/null | sort | \
			xargs -P4 -I{} $(CLANG_TIDY) --quiet {} \
			-- -m32 -std=c11 -ffreestanding -nostdlib \
			-Ikernel -Ikernel/include -Iinclude -Iuser/include -Iboot; \
	else \
		echo "No C sources to lint"; \
	fi

# Clean build artifacts
.PHONY: clean
clean:
	rm -rf $(BUILD_DIR)

# Help
.PHONY: help
help:
	@echo "MyOS Build Targets:"
	@echo "  make all          - Build everything (default: exp03-image)"
	@echo "  make image        - Create build/os.img (smoke test)"
	@echo "  make image-fail   - Create build/os_fail.img (negative smoke test)"
	@echo "  make exp03-image  - Create build/myos.img (exp03 production)"
	@echo "  make run          - QEMU with serial stdio (exp03 production)"
	@echo "  make run-smoke    - QEMU with serial stdio (smoke image)"
	@echo "  make run-headless - QEMU headless with serial log + debug exit (exp03)"
	@echo "  make debug        - QEMU paused for GDB (attach with: gdb -x scripts/gdb-init)"
	@echo "  make gdb          - Run gdb from repo root with scripts/gdb-init"
	@echo "  make test         - Run all tests (smoke + exp03)"
	@echo "  make lint         - cppcheck + clang-tidy on C sources"
	@echo "  make clean        - Remove build/"
