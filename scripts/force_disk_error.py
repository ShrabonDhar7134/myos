#!/usr/bin/env python3
"""
Patch boot sector to force disk read errors for testing retry logic.
Replaces 'int $0x13' with 'stc' (set carry flag) to simulate disk errors.
"""

import sys
import os

def patch_boot_sector(input_file, output_file):
    with open(input_file, 'rb') as f:
        data = bytearray(f.read())
    
    if len(data) != 512:
        raise ValueError(f"Expected 512 bytes, got {len(data)}")
    
    # Find all occurrences of 'cd 13' (int $0x13) and replace with 'f9' (stc) + '90' (nop)
    # The instruction is 2 bytes: cd 13
    # Replace with: f9 90 (stc; nop)
    count = 0
    i = 0
    while i < len(data) - 1:
        if data[i] == 0xcd and data[i+1] == 0x13:
            data[i] = 0xf9  # stc
            data[i+1] = 0x90  # nop
            count += 1
            i += 2
        else:
            i += 1
    
    print(f"Patched {count} INT 13h instructions")
    
    with open(output_file, 'wb') as f:
        f.write(data)

if __name__ == '__main__':
    if len(sys.argv) != 3:
        print("Usage: force_disk_error.py <input> <output>")
        sys.exit(1)
    patch_boot_sector(sys.argv[1], sys.argv[2])
