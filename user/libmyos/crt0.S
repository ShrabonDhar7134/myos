/*
 * MyOS User-Mode C Runtime Entry (crt0.S, AT&T syntax)
 *
 * Zeroes [.bss (__bss_start, __bss_end)], calls main(), and passes its
 * return value to sys_exit(). User programs never return off the stack.
 */

.code32
.section .text.entry

.global _start
.extern main
.extern sys_exit
.extern __bss_start
.extern __bss_end

_start:
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    jbe 1f
    xorl %eax, %eax
    cld
    rep stosb
1:
    andl $-16, %esp
    call main

    subl $12, %esp
    pushl %eax
    call sys_exit

2:
    jmp 2b

.section .note.GNU-stack,"",@progbits
