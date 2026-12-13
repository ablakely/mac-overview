#include "i3_ipc.h"

#include <glib.h>
#include <string.h>

static void write_le32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static void test_incomplete_header(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    memcpy(header, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    g_assert_cmpint(i3_ipc_decode_header(header, I3_IPC_HEADER_SIZE - 1, &type, &size), ==, 0);
}

static void test_valid_header(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    memcpy(header, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(header + 6, 17);
    write_le32(header + 10, 4);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, &size), ==, 1);
    g_assert_cmpuint(size, ==, 17);
    g_assert_cmpuint(type, ==, 4);
}

static void test_bad_magic(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, &size), ==, -1);
}

static void test_oversized_payload(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    memcpy(header, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(header + 6, I3_IPC_MAX_PAYLOAD + 1U);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, &size), ==, -1);
}

static void test_null_arguments(void)
{
    uint8_t header[I3_IPC_HEADER_SIZE] = {0};
    uint32_t type = 0, size = 0;
    g_assert_cmpint(i3_ipc_decode_header(NULL, sizeof(header), &type, &size), ==, -1);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), NULL, &size), ==, -1);
    g_assert_cmpint(i3_ipc_decode_header(header, sizeof(header), &type, NULL), ==, -1);
}

static void test_incomplete_payload(void)
{
    uint8_t frame[I3_IPC_HEADER_SIZE + 3] = {0};
    struct i3_ipc_frame decoded;
    memcpy(frame, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(frame + 6, 3);
    write_le32(frame + 10, 7);
    g_assert_cmpint(i3_ipc_decode_frame(frame, sizeof(frame) - 1, &decoded), ==, 0);
}

static void test_complete_payload(void)
{
    uint8_t frame[I3_IPC_HEADER_SIZE + 3] = {0};
    struct i3_ipc_frame decoded;
    memcpy(frame, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(frame + 6, 3);
    write_le32(frame + 10, 7);
    memcpy(frame + I3_IPC_HEADER_SIZE, "abc", 3);
    g_assert_cmpint(i3_ipc_decode_frame(frame, sizeof(frame), &decoded), ==, 1);
    g_assert_cmpuint(decoded.message_type, ==, 7);
    g_assert_cmpuint(decoded.payload_length, ==, 3);
    g_assert_cmpuint(decoded.frame_length, ==, sizeof(frame));
    g_assert_cmpmem(decoded.payload, decoded.payload_length, "abc", 3);
}

static void test_coalesced_frames(void)
{
    uint8_t frames[I3_IPC_HEADER_SIZE * 2] = {0};
    struct i3_ipc_frame decoded;
    memcpy(frames, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(frames + 6, 0);
    write_le32(frames + 10, 4);
    memcpy(frames + I3_IPC_HEADER_SIZE, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_le32(frames + I3_IPC_HEADER_SIZE + 6, 0);
    write_le32(frames + I3_IPC_HEADER_SIZE + 10, 7);
    g_assert_cmpint(i3_ipc_decode_frame(frames, sizeof(frames), &decoded), ==, 1);
    g_assert_cmpuint(decoded.message_type, ==, 4);
    g_assert_cmpuint(decoded.frame_length, ==, I3_IPC_HEADER_SIZE);
    g_assert_cmpint(i3_ipc_decode_frame(frames + decoded.frame_length,
        sizeof(frames) - decoded.frame_length, &decoded), ==, 1);
    g_assert_cmpuint(decoded.message_type, ==, 7);
    g_assert_cmpuint(decoded.frame_length, ==, I3_IPC_HEADER_SIZE);
}

static void test_encode_request(void)
{
    static const uint8_t payload[] = {'{', '}'};
    GBytes *bytes = i3_ipc_encode_request(4, payload, sizeof(payload));
    g_assert_nonnull(bytes);
    gsize length = 0;
    const uint8_t *data = g_bytes_get_data(bytes, &length);
    g_assert_cmpuint(length, ==, I3_IPC_HEADER_SIZE + sizeof(payload));
    g_assert_cmpmem(data, I3_IPC_MAGIC_SIZE, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    uint32_t type = 0, size = 0;
    memcpy(&size, data + I3_IPC_MAGIC_SIZE, sizeof(size));
    memcpy(&type, data + I3_IPC_MAGIC_SIZE + sizeof(size), sizeof(type));
    g_assert_cmpuint(size, ==, sizeof(payload)); g_assert_cmpuint(type, ==, 4);
    g_assert_cmpmem(data + I3_IPC_HEADER_SIZE, sizeof(payload), payload, sizeof(payload));
    g_bytes_unref(bytes);
}

static void test_encode_bounds(void)
{
    g_assert_null(i3_ipc_encode_request(1, NULL, 1));
    g_assert_null(i3_ipc_encode_request(1, NULL, I3_IPC_MAX_PAYLOAD + 1U));
    GBytes *empty = i3_ipc_encode_request(4, NULL, 0);
    g_assert_nonnull(empty); g_assert_cmpuint(g_bytes_get_size(empty), ==, I3_IPC_HEADER_SIZE);
    g_bytes_unref(empty);
}

static void test_stream_split_and_coalesced(void)
{
    struct i3_ipc_stream stream;
    i3_ipc_stream_init(&stream);
    GBytes *first = i3_ipc_encode_request(4, (const uint8_t *)"tree", 4);
    GBytes *second = i3_ipc_encode_request(1, (const uint8_t *)"ws", 2);
    gsize first_size = 0, second_size = 0;
    const uint8_t *first_data = g_bytes_get_data(first, &first_size);
    const uint8_t *second_data = g_bytes_get_data(second, &second_size);
    GError *error = NULL;
    g_assert_true(i3_ipc_stream_feed(&stream, first_data, 5, &error));
    g_assert_no_error(error);
    struct i3_ipc_message *message = NULL;
    g_assert_cmpint(i3_ipc_stream_next(&stream, &message, &error), ==, 0);
    g_assert_null(message);
    g_assert_true(i3_ipc_stream_feed(&stream, first_data + 5, first_size - 5, &error));
    g_assert_true(i3_ipc_stream_feed(&stream, second_data, second_size, &error));
    g_assert_cmpint(i3_ipc_stream_next(&stream, &message, &error), ==, 1);
    g_assert_cmpuint(message->message_type, ==, 4);
    gsize payload_size = 0;
    const void *payload = g_bytes_get_data(message->payload, &payload_size);
    g_assert_cmpuint(payload_size, ==, 4);
    g_assert_cmpmem(payload, payload_size, "tree", 4);
    i3_ipc_message_free(message);
    g_assert_cmpint(i3_ipc_stream_next(&stream, &message, &error), ==, 1);
    g_assert_cmpuint(message->message_type, ==, 1);
    i3_ipc_message_free(message);
    g_assert_cmpint(i3_ipc_stream_next(&stream, &message, &error), ==, 0);
    g_assert_no_error(error);
    g_bytes_unref(first); g_bytes_unref(second); i3_ipc_stream_clear(&stream);
}

static void test_stream_rejects_bad_frame_and_overflow(void)
{
    struct i3_ipc_stream stream;
    i3_ipc_stream_init(&stream);
    const uint8_t bad[] = {'x','x','x','x','x','x',0,0,0,0,0,0,0,0};
    GError *error = NULL;
    g_assert_true(i3_ipc_stream_feed(&stream, bad, sizeof(bad), &error));
    struct i3_ipc_message *message = NULL;
    g_assert_cmpint(i3_ipc_stream_next(&stream, &message, &error), ==, -1);
    g_assert_nonnull(error); g_clear_error(&error);
    i3_ipc_stream_clear(&stream);

    i3_ipc_stream_init(&stream);
    uint8_t *too_big = g_malloc(I3_IPC_HEADER_SIZE + I3_IPC_MAX_PAYLOAD + 1U);
    g_assert_false(i3_ipc_stream_feed(&stream, too_big,
        I3_IPC_HEADER_SIZE + I3_IPC_MAX_PAYLOAD + 1U, &error));
    g_assert_nonnull(error); g_clear_error(&error); g_free(too_big);
    i3_ipc_stream_clear(&stream);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/i3-ipc/incomplete-header", test_incomplete_header);
    g_test_add_func("/i3-ipc/valid-header", test_valid_header);
    g_test_add_func("/i3-ipc/bad-magic", test_bad_magic);
    g_test_add_func("/i3-ipc/oversized-payload", test_oversized_payload);
    g_test_add_func("/i3-ipc/null-arguments", test_null_arguments);
    g_test_add_func("/i3-ipc/incomplete-payload", test_incomplete_payload);
    g_test_add_func("/i3-ipc/complete-payload", test_complete_payload);
    g_test_add_func("/i3-ipc/coalesced-frames", test_coalesced_frames);
    g_test_add_func("/i3-ipc/encode-request", test_encode_request);
    g_test_add_func("/i3-ipc/encode-bounds", test_encode_bounds);
    g_test_add_func("/i3-ipc/stream-split-coalesced", test_stream_split_and_coalesced);
    g_test_add_func("/i3-ipc/stream-errors", test_stream_rejects_bad_frame_and_overflow);
    return g_test_run();
}
