#!/bin/bash
# MyOS Environment Check Script
# Verifies all required tools are available and prints versions.
# Exits non-zero if any required tool is missing.

set -euo pipefail

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

REQUIRED_TOOLS=(
    "gcc"
    "as"
    "ld"
    "objcopy"
    "qemu-system-i386"
    "gdb"
    "make"
    "dd"
    "stat"
    "bash"
    "xxd"
)

OPTIONAL_TOOLS=(
    "cppcheck"
    "clang-tidy"
    "clang"
)

missing=0

echo "=== MyOS Environment Check ==="
echo

for tool in "${REQUIRED_TOOLS[@]}"; do
    if command -v "$tool" >/dev/null 2>&1; then
        # Avoid SIGPIPE from head -1 under pipefail: use process substitution
        if [ "$tool" = "xxd" ]; then
            # xxd --version prints to stderr, just say "present"
            version="present"
        else
            IFS= read -r version < <("$tool" --version 2>/dev/null) || version="unknown"
        fi
        printf "${GREEN}✓${NC} %-20s %s\n" "$tool" "$version"
    else
        printf "${RED}✗${NC} %-20s ${RED}MISSING (required)${NC}\n" "$tool"
        missing=1
    fi
done

echo
echo "Optional tools (for linting):"
for tool in "${OPTIONAL_TOOLS[@]}"; do
    if command -v "$tool" >/dev/null 2>&1; then
        IFS= read -r version < <("$tool" --version 2>/dev/null) || version="unknown"
        printf "${GREEN}✓${NC} %-20s %s\n" "$tool" "$version"
    else
        printf "${YELLOW}⚠${NC} %-20s ${YELLOW}not installed${NC}\n" "$tool"
    fi
done

# Probe: compile AND link a tiny freestanding program
echo
echo "Freestanding toolchain probe:"
probe_src='void _start(void){for(;;);}'
if printf '%s' "$probe_src" | gcc -m32 -x c -std=c11 -ffreestanding -nostdlib \
    -fno-pic -fno-pie -fno-stack-protector -fcf-protection=none \
    -fno-asynchronous-unwind-tables -mgeneral-regs-only \
    -U_FORTIFY_SOURCE \
    -no-pie -Wl,-m,elf_i386 -static -o /dev/null - 2>/dev/null; then
    printf "${GREEN}✓${NC} %-20s %s\n" "freestanding probe" "compile+link OK"
else
    printf "${RED}✗${NC} %-20s ${RED}FAILED${NC}\n" "freestanding probe" "compile or link failed"
    missing=1
fi

echo
if [ $missing -eq 0 ]; then
    echo -e "${GREEN}All required tools present.${NC}"
    exit 0
else
    echo -e "${RED}Some required tools are missing or probe failed.${NC}"
    exit 1
fi
