#ifndef MAC_OVERVIEW_I3_IPC_H
#define MAC_OVERVIEW_I3_IPC_H

#include <glib.h>
#include <stddef.h>
#include <stdint.h>

#define I3_IPC_MAGIC "i3-ipc"
#define I3_IPC_MAGIC_SIZE 6U
#define I3_IPC_HEADER_SIZE 14U
#define I3_IPC_MAX_PAYLOAD (8U * 1024U * 1024U)

struct i3_ipc_frame
{
    uint32_t message_type;
    uint32_t payload_length;
    const uint8_t *payload;
    size_t frame_length;
};

/* 1: complete valid header, 0: more bytes are needed, -1: invalid header. */
int i3_ipc_decode_header(const uint8_t *bytes, size_t length,
                         uint32_t *message_type, uint32_t *payload_length);

/* 1: complete frame, 0: more bytes are needed, -1: invalid frame. */
int i3_ipc_decode_frame(const uint8_t *bytes, size_t length,
                        struct i3_ipc_frame *frame);

/* i3 specifies host-native integer byte order in IPC headers. */
GBytes *i3_ipc_encode_request(uint32_t message_type,
                              const uint8_t *payload, size_t payload_length);

#endif
