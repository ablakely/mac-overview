#include "i3_ipc.h"

#include <string.h>

static uint32_t read_le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] |
           (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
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
