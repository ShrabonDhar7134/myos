# MyOS Makefile

# Cross-friendly toolchain variables
CC      ?= gcc
AS      ?= as
LD      ?= ld
OBJCOPY ?= objcopy
QEMU    ?= qemu-system-i386
GDB     ?= gdb
CPPCHECK ?= cppcheck
CLANG_TIDY ?= clang-tidy

# Architecture flags
ARCH     := i386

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

ASFLAGS  := --32

# Linker flags: -no-pie to disable PIE (Ubuntu default enables PIE)
LDFLAGS  := -m elf_i386 -nostdlib -no-pie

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

# Default target
.PHONY: all
all: image

# Ensure build directory exists
$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

# Build helper: compile .S -> .o -> binary with ld --oformat binary
# Assemble through C preprocessor to inject DEBUG_EXIT_PORT
# Verify: exactly 512 bytes AND bytes 510-511 == 0x55 0xAA
define BUILD_BOOT_SECTOR
	$(CC) -m32 -c -x assembler-with-cpp -DDEBUG_EXIT_PORT=$(DEBUG_EXIT_PORT) -o $(BUILD_DIR)/$(notdir $(basename $@)).o $<
	$(LD) -m elf_i386 --oformat binary -Ttext 0x7C00 -o $@ $(BUILD_DIR)/$(notdir $(basename $@)).o
	@size=$$(stat -c%s $@); \
	if [ $$size -ne 512 ]; then \
		echo "Error: Boot sector $@ is $$size bytes, expected 512"; \
		exit 1; \
	fi
	@sig=$$(od -An -tx1 -j 510 -N 2 $@ | tr -d ' \n'); \
	if [ "$$sig" != "55aa" ]; then \
		echo "Error: Boot signature in $@ is 0x$$sig, expected 0x55aa"; \
		exit 1; \
	fi
endef

# Build positive smoke boot sector
$(SMOKE_BIN): $(SMOKE_SRC) | $(BUILD_DIR)
	$(call BUILD_BOOT_SECTOR)

# Build negative smoke boot sector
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

# Run QEMU with serial stdio and logging
.PHONY: run
run: $(IMAGE)
	$(QEMU) \
		-drive format=raw,file=$(IMAGE) \
		-serial stdio \
		-no-reboot \
		-no-shutdown \
		-d int,cpu_reset \
		-D $(QEMU_LOG)

# Run QEMU headless with serial log and debug exit
.PHONY: run-headless
run-headless: $(IMAGE)
	$(QEMU) \
		-drive format=raw,file=$(IMAGE) \
		-display none \
		-serial file:$(SERIAL_LOG) \
		-device isa-debug-exit,iobase=$(DEBUG_EXIT_PORT),iosize=0x01 \
		-no-reboot \
		-no-shutdown

# Run QEMU paused for GDB attachment
.PHONY: debug
debug: $(IMAGE)
	$(QEMU) \
		-drive format=raw,file=$(IMAGE) \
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

# Run smoke test (headless, checks serial log and exit code)
# Exports QEMU and DEBUG_EXIT_PORT for the test script
# Does NOT redirect check-env.sh output on failure
.PHONY: test
test: $(IMAGE) $(IMAGE_FAIL)
	@$(SCRIPTS_DIR)/check-eof-newline.sh
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" $(SCRIPTS_DIR)/check-env.sh || { echo "Environment check failed"; exit 1; }
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/smoke.sh $(IMAGE) 33
	@QEMU="$(QEMU)" DEBUG_EXIT_PORT="$(DEBUG_EXIT_PORT)" bash $(TESTS_DIR)/boot/smoke.sh $(IMAGE_FAIL) 35

# Lint C sources (fails on warnings when sources exist)
.PHONY: lint
lint:
	@$(SCRIPTS_DIR)/check-eof-newline.sh
	@if find $(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) -name '*.c' 2>/dev/null | grep -q .; then \
		command -v $(CPPCHECK) >/dev/null 2>&1 || { echo "ERROR: cppcheck not found but C sources exist"; exit 1; }; \
		command -v $(CLANG_TIDY) >/dev/null 2>&1 || { echo "ERROR: clang-tidy not found but C sources exist"; exit 1; }; \
		$(CPPCHECK) --error-exitcode=1 --enable=warning,style,performance,portability --inline-suppr \
			--std=c11 \
			-Ikernel -Ikernel/include -Iinclude -Iuser/include -Iboot \
			$(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR); \
		$(CLANG_TIDY) -checks='-*,bugprone-*,clang-analyzer-*,cert-*,misc-*' \
			-warnings-as-errors='*' \
			$(shell find $(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) -name '*.c' 2>/dev/null) \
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
	@echo "  make all          - Build everything (default: image)"
	@echo "  make image        - Create build/os.img (positive test)"
	@echo "  make image-fail   - Create build/os_fail.img (negative test)"
	@echo "  make run          - QEMU with serial stdio"
	@echo "  make run-headless - QEMU headless with serial log + debug exit"
	@echo "  make debug        - QEMU paused for GDB (attach with: gdb -x scripts/gdb-init)"
	@echo "  make gdb          - Run gdb from repo root with scripts/gdb-init"
	@echo "  make test         - Run smoke tests (positive PASS, negative FAIL)"
	@echo "  make lint         - cppcheck + clang-tidy on C sources"
	@echo "  make clean        - Remove build/"
