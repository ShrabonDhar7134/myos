/*
 * MyOS x86 Interrupt / Exception / Syscall Trap Frame
 *
 * Exact stack layout at the moment isr_common_stub calls isr_dispatch(tf).
 * Included by both C sources and assembly (kernel/arch/x86/isr.S) so offsets
 * are defined once and verified at compile time with _Static_assert.
 *
 * Trap Frame Layout (low address = [ESP] -> high address):
 *
 *   Offset | Size | Field      | Pushed by
 *   -------+------+------------+--------------------------------------------
 *   0x00   |  4   | gs         | isr_common_stub (pushl %gs)
 *   0x04   |  4   | fs         | isr_common_stub (pushl %fs)
 *   0x08   |  4   | es         | isr_common_stub (pushl %es)
 *   0x0C   |  4   | ds         | isr_common_stub (pushl %ds)
 *   0x10   |  4   | edi        | isr_common_stub (pushal)
 *   0x14   |  4   | esi        | isr_common_stub (pushal)
 *   0x18   |  4   | ebp        | isr_common_stub (pushal)
 *   0x1C   |  4   | esp_dummy  | isr_common_stub (pushal, pre-pushal ESP)
 *   0x20   |  4   | ebx        | isr_common_stub (pushal)
 *   0x24   |  4   | edx        | isr_common_stub (pushal)
 *   0x28   |  4   | ecx        | isr_common_stub (pushal)
 *   0x2C   |  4   | eax        | isr_common_stub (pushal)
 *   0x30   |  4   | vector     | ISR stub (pushl $vec)
 *   0x34   |  4   | error_code | CPU (for error vectors) or stub (pushl $0)
 *   0x38   |  4   | eip        | CPU hardware frame
 *   0x3C   |  4   | cs         | CPU hardware frame
 *   0x40   |  4   | eflags     | CPU hardware frame
 *   0x44   |  4   | useresp    | CPU hardware frame (ONLY on ring 3 -> 0 trap)
 *   0x48   |  4   | ss         | CPU hardware frame (ONLY on ring 3 -> 0 trap)
 *   -------+------+------------+--------------------------------------------
 *   Total  | 76   |            | (68 bytes present on ring 0 -> ring 0 traps)
 */

#ifndef MYOS_ARCH_X86_TRAPFRAME_H
#define MYOS_ARCH_X86_TRAPFRAME_H

#define TF_KERNEL_DS      0x10

#define TF_OFF_GS         0
#define TF_OFF_FS         4
#define TF_OFF_ES         8
#define TF_OFF_DS         12
#define TF_OFF_EDI        16
#define TF_OFF_ESI        20
#define TF_OFF_EBP        24
#define TF_OFF_ESP_DUMMY  28
#define TF_OFF_EBX        32
#define TF_OFF_EDX        36
#define TF_OFF_ECX        40
#define TF_OFF_EAX        44
#define TF_OFF_VECTOR     48
#define TF_OFF_ERROR_CODE 52
#define TF_OFF_EIP        56
#define TF_OFF_CS         60
#define TF_OFF_EFLAGS     64
#define TF_OFF_USERESP    68
#define TF_OFF_SS         72
#define TF_SIZE           76

#ifndef __ASSEMBLER__

#include <stddef.h>
#include <stdint.h>

struct trapframe {
    /* Segment registers pushed by isr_common_stub (32-bit slots on i386 stack) */
    uint32_t gs;
    uint32_t fs;
    uint32_t es;
    uint32_t ds;

    /* General-purpose registers pushed by pushal */
    uint32_t edi;
    uint32_t esi;
    uint32_t ebp;
    uint32_t esp_dummy;
    uint32_t ebx;
    uint32_t edx;
    uint32_t ecx;
    uint32_t eax;

    /* Vector and error code pushed by ISR stub / CPU */
    uint32_t vector;
    uint32_t error_code;

    /* Hardware-pushed iret frame */
    uint32_t eip;
    uint32_t cs;
    uint32_t eflags;

    /* Present ONLY on a privilege-level change (ring 3 -> ring 0 in Exp 5b) */
    uint32_t useresp;
    uint32_t ss;
};

_Static_assert(offsetof(struct trapframe, gs) == TF_OFF_GS, "tf.gs offset");
_Static_assert(offsetof(struct trapframe, fs) == TF_OFF_FS, "tf.fs offset");
_Static_assert(offsetof(struct trapframe, es) == TF_OFF_ES, "tf.es offset");
_Static_assert(offsetof(struct trapframe, ds) == TF_OFF_DS, "tf.ds offset");
_Static_assert(offsetof(struct trapframe, edi) == TF_OFF_EDI, "tf.edi offset");
_Static_assert(offsetof(struct trapframe, esi) == TF_OFF_ESI, "tf.esi offset");
_Static_assert(offsetof(struct trapframe, ebp) == TF_OFF_EBP, "tf.ebp offset");
_Static_assert(offsetof(struct trapframe, esp_dummy) == TF_OFF_ESP_DUMMY, "tf.esp_dummy offset");
_Static_assert(offsetof(struct trapframe, ebx) == TF_OFF_EBX, "tf.ebx offset");
_Static_assert(offsetof(struct trapframe, edx) == TF_OFF_EDX, "tf.edx offset");
_Static_assert(offsetof(struct trapframe, ecx) == TF_OFF_ECX, "tf.ecx offset");
_Static_assert(offsetof(struct trapframe, eax) == TF_OFF_EAX, "tf.eax offset");
_Static_assert(offsetof(struct trapframe, vector) == TF_OFF_VECTOR, "tf.vector offset");
_Static_assert(offsetof(struct trapframe, error_code) == TF_OFF_ERROR_CODE, "tf.error_code offset");
_Static_assert(offsetof(struct trapframe, eip) == TF_OFF_EIP, "tf.eip offset");
_Static_assert(offsetof(struct trapframe, cs) == TF_OFF_CS, "tf.cs offset");
_Static_assert(offsetof(struct trapframe, eflags) == TF_OFF_EFLAGS, "tf.eflags offset");
_Static_assert(offsetof(struct trapframe, useresp) == TF_OFF_USERESP, "tf.useresp offset");
_Static_assert(offsetof(struct trapframe, ss) == TF_OFF_SS, "tf.ss offset");
_Static_assert(sizeof(struct trapframe) == TF_SIZE, "struct trapframe size must be 76 bytes");

#endif /* __ASSEMBLER__ */

#endif /* MYOS_ARCH_X86_TRAPFRAME_H */
