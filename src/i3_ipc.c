#include "i3_ipc.h"

#include <string.h>

static GQuark stream_error_quark(void)
{
    return g_quark_from_static_string("i3-ipc-stream-error");
}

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

void i3_ipc_stream_init(struct i3_ipc_stream *stream)
{
    if (!stream) return;
    stream->buffer = g_byte_array_new();
    stream->failed = stream->buffer == NULL;
}

void i3_ipc_stream_clear(struct i3_ipc_stream *stream)
{
    if (!stream) return;
    if (stream->buffer) g_byte_array_unref(stream->buffer);
    stream->buffer = NULL;
    stream->failed = TRUE;
}

gboolean i3_ipc_stream_feed(struct i3_ipc_stream *stream,
                            const uint8_t *bytes, size_t length, GError **error)
{
    const size_t capacity = I3_IPC_HEADER_SIZE + I3_IPC_MAX_PAYLOAD;
    if (!stream || !stream->buffer || stream->failed || (length && !bytes)) {
        g_set_error_literal(error, stream_error_quark(), 0, "i3 IPC stream is unavailable");
        return FALSE;
    }
    if (length > capacity - stream->buffer->len) {
        stream->failed = TRUE;
        g_set_error_literal(error, stream_error_quark(), 1, "i3 IPC receive buffer exceeds limit");
        return FALSE;
    }
    if (length) g_byte_array_append(stream->buffer, bytes, (guint)length);
    return TRUE;
}

int i3_ipc_stream_next(struct i3_ipc_stream *stream,
                       struct i3_ipc_message **message, GError **error)
{
    if (message) *message = NULL;
    if (!stream || !stream->buffer || stream->failed || !message) {
        g_set_error_literal(error, stream_error_quark(), 0, "i3 IPC stream is unavailable");
        return -1;
    }
    struct i3_ipc_frame frame;
    int result = i3_ipc_decode_frame(stream->buffer->data, stream->buffer->len, &frame);
    if (result == 0) return 0;
    if (result < 0) {
        stream->failed = TRUE;
        g_set_error_literal(error, stream_error_quark(), 2, "invalid i3 IPC frame");
        return -1;
    }
    struct i3_ipc_message *decoded = g_try_malloc0(sizeof(*decoded));
    if (!decoded) {
        stream->failed = TRUE;
        g_set_error_literal(error, stream_error_quark(), 3, "out of memory");
        return -1;
    }
    decoded->message_type = frame.message_type;
    decoded->payload = g_bytes_new(frame.payload, frame.payload_length);
    g_byte_array_remove_range(stream->buffer, 0, (guint)frame.frame_length);
    *message = decoded;
    return 1;
}

void i3_ipc_message_free(struct i3_ipc_message *message)
{
    if (!message) return;
    if (message->payload) g_bytes_unref(message->payload);
    g_free(message);
}
