#ifndef MAC_OVERVIEW_I3_IPC_H
#define MAC_OVERVIEW_I3_IPC_H

#include <stddef.h>
#include <stdint.h>

#define I3_IPC_MAGIC "i3-ipc"
#define I3_IPC_MAGIC_SIZE 6U
#define I3_IPC_HEADER_SIZE 14U
#define I3_IPC_MAX_PAYLOAD (8U * 1024U * 1024U)

/* 1: complete valid header, 0: more bytes are needed, -1: invalid header. */
int i3_ipc_decode_header(const uint8_t *bytes, size_t length,
                         uint32_t *message_type, uint32_t *payload_length);

#endif
