#include "i3_ipc.h"

#include <string.h>

static uint32_t read_le32(const uint8_t *bytes)
{
    uint32_t value;
    memcpy(&value, bytes, sizeof(value));
    return value;
}

int i3_ipc_decode_header(const uint8_t *bytes, size_t length,
                         uint32_t *message_type, uint32_t *payload_length)
{
    if (!bytes || !message_type || !payload_length)
        return -1;
    if (length < I3_IPC_HEADER_SIZE)
        return 0;
    if (memcmp(bytes, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE) != 0)
        return -1;

    uint32_t size = read_le32(bytes + I3_IPC_MAGIC_SIZE);
    if (size > I3_IPC_MAX_PAYLOAD)
        return -1;

    *payload_length = size;
    *message_type = read_le32(bytes + I3_IPC_MAGIC_SIZE + sizeof(uint32_t));
    return 1;
}

int i3_ipc_decode_frame(const uint8_t *bytes, size_t length,
                        struct i3_ipc_frame *frame)
{
    if (!frame)
        return -1;

    uint32_t message_type = 0;
    uint32_t payload_length = 0;
    int result = i3_ipc_decode_header(bytes, length, &message_type, &payload_length);
    if (result <= 0)
        return result;

    size_t frame_length = I3_IPC_HEADER_SIZE + (size_t)payload_length;
    if (length < frame_length)
        return 0;

    frame->message_type = message_type;
    frame->payload_length = payload_length;
    frame->payload = bytes + I3_IPC_HEADER_SIZE;
    frame->frame_length = frame_length;
    return 1;
}

GBytes *i3_ipc_encode_request(uint32_t message_type,
                              const uint8_t *payload, size_t payload_length)
{
    if (payload_length > I3_IPC_MAX_PAYLOAD ||
        (payload_length > 0 && !payload)) return NULL;
    size_t frame_length = I3_IPC_HEADER_SIZE + payload_length;
    uint8_t *frame = g_try_malloc(frame_length);
    if (!frame) return NULL;
    memcpy(frame, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    uint32_t size_field = (uint32_t)payload_length;
    memcpy(frame + I3_IPC_MAGIC_SIZE, &size_field, sizeof(size_field));
    memcpy(frame + I3_IPC_MAGIC_SIZE + sizeof(size_field), &message_type, sizeof(message_type));
    if (payload_length) memcpy(frame + I3_IPC_HEADER_SIZE, payload, payload_length);
    return g_bytes_new_take(frame, frame_length);
}
