/*
 * MyOS Shared Inter-Process Communication (IPC) ABI Definitions (Milestone 10a)
 *
 * Defines the fixed 32-byte IPC packet format and bounded ring-buffer constants
 * shared between kernel and future syscall layers per ADR-005 / ADR-006.
 */

#ifndef MYOS_IPC_H
#define MYOS_IPC_H

#include <stddef.h>
#include <stdint.h>

#define IPC_DEFAULT_PORT    0U
#define IPC_MAX_CHANNELS    1U
#define IPC_RING_CAP        16U
#define IPC_MAX_PAYLOAD     24U

/* Operation flags accepted by ipc_send / ipc_recv */
#define IPC_FLAG_NONE       0U
#define IPC_FLAG_NONBLOCK   1U
#define IPC_OP_FLAGS_MASK   IPC_FLAG_NONBLOCK

/* Message metadata flags in struct ipc_msg.flags (none defined in 10a) */
#define IPC_MSG_FLAGS_NONE  0U
#define IPC_MSG_FLAGS_MASK  0U

/*
 * Fixed 32-byte IPC packet layout:
 *   sender_pid: kernel-assigned sender PID (never trusted from user input)
 *   len:        payload byte count in [0, IPC_MAX_PAYLOAD] (0 allowed)
 *   flags:      message metadata flags (supported bits via IPC_MSG_FLAGS_MASK)
 *   data[24]:   payload bytes; unused bytes [len..IPC_MAX_PAYLOAD) zero-filled
 */
struct ipc_msg {
    uint32_t sender_pid;
    uint16_t len;
    uint16_t flags;
    uint8_t  data[IPC_MAX_PAYLOAD];
};

_Static_assert(sizeof(struct ipc_msg) == 32U, "struct ipc_msg must be 32 bytes");
_Static_assert(offsetof(struct ipc_msg, sender_pid) == 0U, "ipc_msg.sender_pid offset");
_Static_assert(offsetof(struct ipc_msg, len) == 4U, "ipc_msg.len offset");
_Static_assert(offsetof(struct ipc_msg, flags) == 6U, "ipc_msg.flags offset");
_Static_assert(offsetof(struct ipc_msg, data) == 8U, "ipc_msg.data offset");

#endif /* MYOS_IPC_H */
