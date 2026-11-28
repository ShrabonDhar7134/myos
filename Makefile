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
CFLAGS   := -m32 -ffreestanding -nostdlib -fno-pie -Wall -Wextra -Werror -O2 -g
ASFLAGS  := --32
LDFLAGS  := -m elf_i386 -nostdlib
SMOKE_LDFLAGS := -m elf_i386 -nostdlib -Ttext=0x7C00

# Directories
BUILD_DIR  := build
BOOT_DIR   := boot
KERNEL_DIR := kernel
TESTS_DIR  := tests
SCRIPTS_DIR := scripts
DOCS_DIR   := docs

# Targets
IMAGE      := $(BUILD_DIR)/os.img
SERIAL_LOG := $(BUILD_DIR)/serial.log
QEMU_LOG   := $(BUILD_DIR)/qemu.log

# Smoke test objects
SMOKE_SRC  := $(BOOT_DIR)/smoke.S
SMOKE_BIN  := $(BUILD_DIR)/smoke.bin

# Default target
.PHONY: all
all: image

# Ensure build directory exists
$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

# Build smoke boot sector
$(SMOKE_BIN): $(SMOKE_SRC) | $(BUILD_DIR)
	$(AS) $(ASFLAGS) -o $(BUILD_DIR)/smoke.o $(SMOKE_SRC)
	$(LD) $(SMOKE_LDFLAGS) -o $(BUILD_DIR)/smoke.elf $(BUILD_DIR)/smoke.o
	$(OBJCOPY) -O binary $(BUILD_DIR)/smoke.elf $(SMOKE_BIN)
	@# Verify it's exactly 512 bytes
	@size=$$(stat -c%s $(SMOKE_BIN)); \
	if [ $$size -ne 512 ]; then \
		echo "Error: Boot sector is $$size bytes, expected 512"; \
		exit 1; \
	fi

# Create disk image (512-byte boot sector + padding to 1.44MB floppy size)
.PHONY: image
image: $(IMAGE)

$(IMAGE): $(SMOKE_BIN) | $(BUILD_DIR)
	dd if=/dev/zero of=$(IMAGE) bs=512 count=2880 status=none
	dd if=$(SMOKE_BIN) of=$(IMAGE) conv=notrunc status=none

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
		-device isa-debug-exit,iobase=0x501,iosize=0x02 \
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

# Run smoke test (headless, checks serial log)
.PHONY: test
test: $(IMAGE)
	@$(SCRIPTS_DIR)/check-env.sh >/dev/null 2>&1 || { echo "Environment check failed"; exit 1; }
	@bash $(TESTS_DIR)/boot/smoke.sh

# Lint C sources (non-failing if no sources)
.PHONY: lint
lint:
	@find $(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) -name '*.c' -o -name '*.h' 2>/dev/null | head -1 | grep -q . && \
		($(CPPCHECK) --enable=all --std=c11 --suppress=missingIncludeSystem \
			-Ikernel/include -Iboot -Iuser/include \
			$(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) 2>&1 || true) && \
		($(CLANG_TIDY) -checks='*' -warnings-as-errors='*' \
			$(shell find $(KERNEL_DIR) $(BOOT_DIR) $(USER_DIR) -name '*.c' 2>/dev/null) \
			-- -m32 -ffreestanding -nostdlib 2>&1 || true) || \
		echo "No C sources to lint"

# Clean build artifacts
.PHONY: clean
clean:
	rm -rf $(BUILD_DIR)

# Help
.PHONY: help
help:
	@echo "MyOS Build Targets:"
	@echo "  make all          - Build everything (default: image)"
	@echo "  make image        - Create build/os.img"
	@echo "  make run          - QEMU with serial stdio"
	@echo "  make run-headless - QEMU headless with serial log + debug exit"
	@echo "  make debug        - QEMU paused for GDB (attach with: gdb -x scripts/gdb-init)"
	@echo "  make test         - Run smoke test (headless, PASS/FAIL)"
	@echo "  make lint         - cppcheck + clang-tidy on C sources"
	@echo "  make clean        - Remove build/"