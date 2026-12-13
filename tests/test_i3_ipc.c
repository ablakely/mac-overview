#include "i3_ipc.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <gio/gunixsocketaddress.h>
#include <sys/un.h>

static void write_native32(uint8_t *bytes, uint32_t value)
{
    memcpy(bytes, &value, sizeof(value));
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
    write_native32(header + 6, 17);
    write_native32(header + 10, 4);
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
    write_native32(header + 6, I3_IPC_MAX_PAYLOAD + 1U);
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
    write_native32(frame + 6, 3);
    write_native32(frame + 10, 7);
    g_assert_cmpint(i3_ipc_decode_frame(frame, sizeof(frame) - 1, &decoded), ==, 0);
}

static void test_complete_payload(void)
{
    uint8_t frame[I3_IPC_HEADER_SIZE + 3] = {0};
    struct i3_ipc_frame decoded;
    memcpy(frame, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_native32(frame + 6, 3);
    write_native32(frame + 10, 7);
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
    write_native32(frames + 6, 0);
    write_native32(frames + 10, 4);
    memcpy(frames + I3_IPC_HEADER_SIZE, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_native32(frames + I3_IPC_HEADER_SIZE + 6, 0);
    write_native32(frames + I3_IPC_HEADER_SIZE + 10, 7);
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

static void test_retry_backoff_bounds(void)
{
    g_assert_cmpuint(i3_ipc_retry_delay_ms(0), ==, 250);
    g_assert_cmpuint(i3_ipc_retry_delay_ms(1), ==, 500);
    g_assert_cmpuint(i3_ipc_retry_delay_ms(2), ==, 1000);
    g_assert_cmpuint(i3_ipc_retry_delay_ms(6), ==, 16000);
    g_assert_cmpuint(i3_ipc_retry_delay_ms(7), ==, I3_IPC_RETRY_MAX_MS);
    g_assert_cmpuint(i3_ipc_retry_delay_ms(G_MAXUINT), ==, I3_IPC_RETRY_MAX_MS);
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

struct async_test_context {
    GMainLoop *loop;
    struct i3_ipc_message *message;
    GError *error;
    gboolean write_ok;
};

static void async_read_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct async_test_context *context = user_data;
    context->message = i3_ipc_read_message_finish(G_INPUT_STREAM(source), result,
                                                  &context->error);
    g_main_loop_quit(context->loop);
}

static void async_write_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct async_test_context *context = user_data;
    context->write_ok = i3_ipc_write_request_finish(G_OUTPUT_STREAM(source), result,
                                                    &context->error);
    g_main_loop_quit(context->loop);
}

static void test_async_io(void)
{
    struct async_test_context context = {0};
    context.loop = g_main_loop_new(NULL, FALSE);
    GBytes *encoded = i3_ipc_encode_request(1, (const uint8_t *)"[]", 2);
    GInputStream *input = g_memory_input_stream_new_from_bytes(encoded);
    i3_ipc_read_message_async(input, G_PRIORITY_DEFAULT, NULL, async_read_done, &context);
    g_main_loop_run(context.loop);
    g_assert_no_error(context.error); g_assert_nonnull(context.message);
    g_assert_cmpuint(context.message->message_type, ==, 1);
    gsize payload_length = 0;
    const gchar *payload = g_bytes_get_data(context.message->payload, &payload_length);
    g_assert_cmpuint(payload_length, ==, 2); g_assert_cmpmem(payload, payload_length, "[]", 2);
    i3_ipc_message_free(context.message); context.message = NULL;
    g_object_unref(input); g_bytes_unref(encoded);

    GOutputStream *output = g_memory_output_stream_new_resizable();
    i3_ipc_write_request_async(output, 4, (const uint8_t *)"tree", 4,
                               G_PRIORITY_DEFAULT, NULL, async_write_done, &context);
    g_main_loop_run(context.loop);
    g_assert_true(context.write_ok); g_assert_no_error(context.error);
    gsize written = g_memory_output_stream_get_data_size(G_MEMORY_OUTPUT_STREAM(output));
    struct i3_ipc_frame frame;
    g_assert_cmpint(i3_ipc_decode_frame(g_memory_output_stream_get_data(
        G_MEMORY_OUTPUT_STREAM(output)), written, &frame), ==, 1);
    g_assert_cmpuint(frame.message_type, ==, 4);
    g_assert_cmpmem(frame.payload, frame.payload_length, "tree", 4);
    g_object_unref(output);

    guint8 short_header[] = {'i','3','-','i','p','c'};
    input = g_memory_input_stream_new_from_data(short_header, sizeof(short_header), NULL);
    i3_ipc_read_message_async(input, G_PRIORITY_DEFAULT, NULL, async_read_done, &context);
    g_main_loop_run(context.loop);
    g_assert_null(context.message); g_assert_error(context.error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT);
    g_clear_error(&context.error); g_object_unref(input);

    guint8 short_body[I3_IPC_HEADER_SIZE + 2] = {0};
    memcpy(short_body, I3_IPC_MAGIC, I3_IPC_MAGIC_SIZE);
    write_native32(short_body + I3_IPC_MAGIC_SIZE, 4);
    write_native32(short_body + I3_IPC_MAGIC_SIZE + sizeof(uint32_t), 4);
    memcpy(short_body + I3_IPC_HEADER_SIZE, "ab", 2);
    input = g_memory_input_stream_new_from_data(short_body, sizeof(short_body), NULL);
    i3_ipc_read_message_async(input, G_PRIORITY_DEFAULT, NULL, async_read_done, &context);
    g_main_loop_run(context.loop);
    g_assert_null(context.message); g_assert_error(context.error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT);
    g_clear_error(&context.error); g_object_unref(input); g_main_loop_unref(context.loop);
}

struct connect_test_context {
    GMainLoop *loop;
    GSocketConnection *client;
    GSocketConnection *accepted;
    GError *error;
    guint completed;
};

static void connect_test_maybe_quit(struct connect_test_context *context)
{
    if (++context->completed == 2) g_main_loop_quit(context->loop);
}

static void connect_client_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    (void)source;
    struct connect_test_context *context = user_data;
    context->client = i3_ipc_connect_unix_finish(result, &context->error);
    connect_test_maybe_quit(context);
}

static void connect_expected_error_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    (void)source;
    struct connect_test_context *context = user_data;
    context->client = i3_ipc_connect_unix_finish(result, &context->error);
    g_main_loop_quit(context->loop);
}

static void accept_client_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct connect_test_context *context = user_data;
    context->accepted = g_socket_listener_accept_finish(G_SOCKET_LISTENER(source), result,
                                                         NULL, &context->error);
    connect_test_maybe_quit(context);
}

static void test_async_unix_connect(void)
{
    GError *error = NULL;
    gchar *directory = g_dir_make_tmp("mac-overview-ipc-XXXXXX", &error);
    g_assert_no_error(error); g_assert_nonnull(directory);
    gchar *path = g_build_filename(directory, "i3.sock", NULL);
    GSocketListener *listener = g_socket_listener_new();
    GSocketAddress *address = g_unix_socket_address_new(path);
    gboolean listening = g_socket_listener_add_address(listener, address, G_SOCKET_TYPE_STREAM,
        G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, &error);
    g_assert_no_error(error); g_assert_true(listening);
    struct connect_test_context context = {0};
    context.loop = g_main_loop_new(NULL, FALSE);
    g_socket_listener_accept_async(listener, NULL, accept_client_done, &context);
    i3_ipc_connect_unix_async(path, NULL, connect_client_done, &context);
    g_main_loop_run(context.loop);
    g_assert_no_error(context.error);
    g_assert_nonnull(context.client); g_assert_nonnull(context.accepted);

    g_io_stream_close(G_IO_STREAM(context.client), NULL, NULL);
    g_io_stream_close(G_IO_STREAM(context.accepted), NULL, NULL);
    g_object_unref(context.client); g_object_unref(context.accepted);
    g_object_unref(address); g_object_unref(listener);
    g_unlink(path);
    i3_ipc_connect_unix_async(path, NULL, connect_expected_error_done, &context);
    g_main_loop_run(context.loop);
    g_assert_null(context.client); g_assert_nonnull(context.error); g_clear_error(&context.error);
    gchar *too_long = g_strnfill(sizeof(((struct sockaddr_un *)0)->sun_path), 'x');
    i3_ipc_connect_unix_async(too_long, NULL, connect_expected_error_done, &context);
    g_main_loop_run(context.loop);
    g_assert_null(context.client); g_assert_error(context.error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_clear_error(&context.error); g_free(too_long);
    g_main_loop_unref(context.loop);
    g_rmdir(directory); g_free(path); g_free(directory);
}

struct query_test_context {
    GMainLoop *loop;
    struct i3_ipc_message *message;
    GError *error;
};

static void query_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct query_test_context *context = user_data;
    context->message = i3_ipc_query_finish(G_IO_STREAM(source), result, &context->error);
    g_main_loop_quit(context->loop);
}

static GIOStream *memory_connection_from_reply(uint32_t type, const gchar *payload)
{
    GBytes *reply = i3_ipc_encode_request(type, (const uint8_t *)payload, strlen(payload));
    GInputStream *input = g_memory_input_stream_new_from_bytes(reply);
    GOutputStream *output = g_memory_output_stream_new_resizable();
    GIOStream *connection = g_simple_io_stream_new(input, output);
    g_object_unref(input); g_object_unref(output); g_bytes_unref(reply);
    return connection;
}

static void test_serialized_query(void)
{
    struct query_test_context context = {0};
    context.loop = g_main_loop_new(NULL, FALSE);
    GIOStream *connection = memory_connection_from_reply(4, "{}\n");
    i3_ipc_query_async(connection, 4, NULL, 0, NULL, query_done, &context);
    g_main_loop_run(context.loop);
    g_assert_no_error(context.error); g_assert_nonnull(context.message);
    g_assert_cmpuint(context.message->message_type, ==, 4);
    i3_ipc_message_free(context.message); context.message = NULL;
    GOutputStream *output = g_io_stream_get_output_stream(connection);
    gsize request_length = g_memory_output_stream_get_data_size(G_MEMORY_OUTPUT_STREAM(output));
    struct i3_ipc_frame request;
    g_assert_cmpint(i3_ipc_decode_frame(g_memory_output_stream_get_data(
        G_MEMORY_OUTPUT_STREAM(output)), request_length, &request), ==, 1);
    g_assert_cmpuint(request.message_type, ==, 4);
    g_object_unref(connection);

    connection = memory_connection_from_reply(1, "[]");
    i3_ipc_query_async(connection, 4, NULL, 0, NULL, query_done, &context);
    g_main_loop_run(context.loop);
    g_assert_null(context.message);
    g_assert_error(context.error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
    g_clear_error(&context.error); g_object_unref(connection);
    g_main_loop_unref(context.loop);
}

struct concurrent_query_context {
    GMainLoop *loop;
    guint completions;
    struct i3_ipc_message *first_message;
    GError *first_error;
    GError *second_error;
};

static void concurrent_query_finish(GObject *source, GAsyncResult *result,
                                    gpointer user_data)
{
    struct concurrent_query_context *context = user_data;
    GError *error = NULL;
    struct i3_ipc_message *message = i3_ipc_query_finish(G_IO_STREAM(source), result, &error);
    if (message) context->first_message = message;
    else if (error && error->code == G_IO_ERROR_PENDING) context->second_error = error;
    else context->first_error = error;
    if (++context->completions == 2) g_main_loop_quit(context->loop);
}

static void test_concurrent_query_rejected(void)
{
    struct concurrent_query_context context = {0};
    context.loop = g_main_loop_new(NULL, FALSE);
    GIOStream *connection = memory_connection_from_reply(4, "{}\n");
    i3_ipc_query_async(connection, 4, NULL, 0, NULL, concurrent_query_finish, &context);
    i3_ipc_query_async(connection, 1, NULL, 0, NULL, concurrent_query_finish, &context);
    g_main_loop_run(context.loop);
    g_assert_nonnull(context.first_message);
    g_assert_cmpuint(context.first_message->message_type, ==, 4);
    g_assert_error(context.second_error, G_IO_ERROR, G_IO_ERROR_PENDING);
    g_assert_null(context.first_error);
    i3_ipc_message_free(context.first_message); g_clear_error(&context.second_error);
    g_object_unref(connection); g_main_loop_unref(context.loop);
}

static void test_event_classification_and_subscription_ack(void)
{
    struct i3_ipc_message message = {.message_type = I3_IPC_GET_TREE};
    g_assert_false(i3_ipc_message_is_event(&message));
    message.message_type = I3_IPC_EVENT_MASK | 3U;
    g_assert_true(i3_ipc_message_is_event(&message));
    g_assert_false(i3_ipc_message_is_event(NULL));

    GError *error = NULL;
    const gchar *accepted = "{\"success\":true}";
    g_assert_true(i3_ipc_subscription_succeeded((const uint8_t *)accepted,
                                                strlen(accepted), &error));
    g_assert_no_error(error);
    const gchar *denied = "{\"success\":false}";
    g_assert_false(i3_ipc_subscription_succeeded((const uint8_t *)denied,
                                                 strlen(denied), &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_FAILED); g_clear_error(&error);
    const gchar *malformed = "[]";
    g_assert_false(i3_ipc_subscription_succeeded((const uint8_t *)malformed,
                                                 strlen(malformed), &error));
    g_assert_nonnull(error); g_clear_error(&error);
}

struct subscribe_test_context {
    GMainLoop *loop;
    gboolean success;
    GError *error;
};

static void subscribe_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct subscribe_test_context *context = user_data;
    context->success = i3_ipc_subscribe_events_finish(G_IO_STREAM(source), result,
                                                       &context->error);
    g_main_loop_quit(context->loop);
}

static void test_async_event_subscription(void)
{
    struct subscribe_test_context context = {0};
    context.loop = g_main_loop_new(NULL, FALSE);
    GIOStream *connection = memory_connection_from_reply(I3_IPC_SUBSCRIBE,
                                                          "{\"success\":true}");
    i3_ipc_subscribe_events_async(connection, NULL, subscribe_done, &context);
    g_main_loop_run(context.loop);
    g_assert_true(context.success); g_assert_no_error(context.error);
    GOutputStream *output = g_io_stream_get_output_stream(connection);
    struct i3_ipc_frame request;
    g_assert_cmpint(i3_ipc_decode_frame(g_memory_output_stream_get_data(
        G_MEMORY_OUTPUT_STREAM(output)), g_memory_output_stream_get_data_size(
        G_MEMORY_OUTPUT_STREAM(output)), &request), ==, 1);
    g_assert_cmpuint(request.message_type, ==, I3_IPC_SUBSCRIBE);
    g_assert_cmpmem(request.payload, request.payload_length,
        "[\"workspace\",\"output\",\"window\",\"shutdown\",\"tick\"]",
        strlen("[\"workspace\",\"output\",\"window\",\"shutdown\",\"tick\"]"));
    g_object_unref(connection);

    connection = memory_connection_from_reply(I3_IPC_SUBSCRIBE, "{\"success\":false}");
    i3_ipc_subscribe_events_async(connection, NULL, subscribe_done, &context);
    g_main_loop_run(context.loop);
    g_assert_false(context.success); g_assert_error(context.error, G_IO_ERROR, G_IO_ERROR_FAILED);
    g_clear_error(&context.error); g_object_unref(connection); g_main_loop_unref(context.loop);
}

struct event_watch_test_context {
    GMainLoop *loop;
    struct i3_ipc_event_watch *watch;
    guint events;
    GError *error;
};

static void watched_event(const struct i3_ipc_message *message, gpointer user_data)
{
    struct event_watch_test_context *context = user_data;
    g_assert_true(i3_ipc_message_is_event(message));
    context->events++;
    if (context->events == 2) {
        i3_ipc_event_watch_stop(context->watch);
        g_main_loop_quit(context->loop);
    }
}

static void watched_event_error(const GError *error, gpointer user_data)
{
    struct event_watch_test_context *context = user_data;
    context->error = g_error_copy(error);
    g_main_loop_quit(context->loop);
}

static void test_continuous_event_reader(void)
{
    GBytes *one = i3_ipc_encode_request(I3_IPC_EVENT_MASK, (const uint8_t *)"{}", 2);
    GBytes *two = i3_ipc_encode_request(I3_IPC_EVENT_MASK | 1U,
                                        (const uint8_t *)"{}", 2);
    gsize one_size = 0, two_size = 0;
    gconstpointer one_data = g_bytes_get_data(one, &one_size);
    gconstpointer two_data = g_bytes_get_data(two, &two_size);
    GByteArray *frames = g_byte_array_sized_new(one_size + two_size);
    g_byte_array_append(frames, one_data, (guint)one_size);
    g_byte_array_append(frames, two_data, (guint)two_size);
    GBytes *combined = g_byte_array_free_to_bytes(frames);
    GInputStream *input = g_memory_input_stream_new_from_bytes(combined);
    GOutputStream *output = g_memory_output_stream_new_resizable();
    GIOStream *connection = g_simple_io_stream_new(input, output);
    struct event_watch_test_context context = {0};
    context.loop = g_main_loop_new(NULL, FALSE);
    context.watch = i3_ipc_event_watch_start(connection, watched_event,
                                              watched_event_error, &context);
    g_assert_nonnull(context.watch);
    g_main_loop_run(context.loop);
    g_assert_cmpuint(context.events, ==, 2); g_assert_no_error(context.error);
    i3_ipc_event_watch_free(context.watch);
    g_main_loop_unref(context.loop);
    g_object_unref(connection); g_object_unref(input); g_object_unref(output);
    g_bytes_unref(combined); g_bytes_unref(one); g_bytes_unref(two);
}

struct session_test_context {
    GMainLoop *loop;
    GSocketListener *listener;
    GSocketConnection *server;
    struct i3_ipc_event_session *session;
    GBytes *write_buffer;
    guint accepted;
    guint events;
    guint subscription_denials;
    guint disconnect_errors;
    guint ready_states;
    guint offline_states;
    guint timeout_source;
    GError *error;
};

static gboolean session_test_timeout(gpointer user_data)
{
    struct session_test_context *context = user_data;
    context->timeout_source = 0;
    g_set_error_literal(&context->error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                        "event session fixture timed out");
    g_main_loop_quit(context->loop);
    return G_SOURCE_REMOVE;
}

static void session_test_event(const struct i3_ipc_message *message, gpointer user_data)
{
    struct session_test_context *context = user_data;
    g_assert_true(i3_ipc_message_is_event(message));
    if (++context->events == 3) {
        i3_ipc_event_session_stop(context->session);
        g_main_loop_quit(context->loop);
    }
}

static void session_test_error(const GError *error, gpointer user_data)
{
    struct session_test_context *context = user_data;
    if (context->accepted == 1 && error->code == G_IO_ERROR_FAILED) {
        context->subscription_denials++;
        return;
    }
    if (context->accepted == 2) {
        context->disconnect_errors++;
        return;
    }
    if (!context->error) context->error = g_error_copy(error);
    g_main_loop_quit(context->loop);
}

static void session_test_state(enum i3_ipc_event_session_state state,
                               gpointer user_data)
{
    struct session_test_context *context = user_data;
    if (state == I3_IPC_EVENT_SESSION_READY)
        context->ready_states++;
    else if (state == I3_IPC_EVENT_SESSION_OFFLINE)
        context->offline_states++;
}

static void session_server_accept(GObject *source, GAsyncResult *result, gpointer user_data);

static void session_server_write_done(GObject *source, GAsyncResult *result,
                                      gpointer user_data)
{
    struct session_test_context *context = user_data;
    gsize written = 0;
    GError *error = NULL;
    gboolean ok = g_output_stream_write_all_finish(G_OUTPUT_STREAM(source), result,
                                                    &written, &error);
    if (!ok || written != g_bytes_get_size(context->write_buffer)) {
        if (!error) g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT,
                                        "fixture failed to write complete reply frames");
        g_clear_pointer(&context->write_buffer, g_bytes_unref);
        if (!context->error) context->error = error;
        else g_clear_error(&error);
        g_main_loop_quit(context->loop);
        return;
    }
    g_clear_pointer(&context->write_buffer, g_bytes_unref);
    if (context->accepted < 3) {
        g_io_stream_close(G_IO_STREAM(context->server), NULL, NULL);
        g_clear_object(&context->server);
        g_socket_listener_accept_async(context->listener, NULL,
                                       session_server_accept, context);
    }
}

static void session_server_request_read(GObject *source, GAsyncResult *result,
                                        gpointer user_data)
{
    struct session_test_context *context = user_data;
    GError *error = NULL;
    struct i3_ipc_message *request = i3_ipc_read_message_finish(
        G_INPUT_STREAM(source), result, &error);
    if (!request || request->message_type != I3_IPC_SUBSCRIBE) {
        if (request) i3_ipc_message_free(request);
        if (!context->error) context->error = error ? error :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                "event session sent an unexpected request");
        else g_clear_error(&error);
        g_main_loop_quit(context->loop);
        return;
    }
    i3_ipc_message_free(request);
    const gchar *ack = context->accepted == 1
        ? "{\"success\":false}" : "{\"success\":true}";
    GBytes *response = i3_ipc_encode_request(I3_IPC_SUBSCRIBE,
        (const guint8 *)ack, strlen(ack));
    GByteArray *frames = g_byte_array_new();
    gsize length = 0;
    gconstpointer bytes = g_bytes_get_data(response, &length);
    g_byte_array_append(frames, bytes, (guint)length);
    if (context->accepted > 1) {
        GBytes *event1 = i3_ipc_encode_request(I3_IPC_EVENT_MASK,
                                               (const guint8 *)"{}", 2);
        bytes = g_bytes_get_data(event1, &length);
        g_byte_array_append(frames, bytes, (guint)length);
        g_bytes_unref(event1);
        if (context->accepted > 2) {
            GBytes *event2 = i3_ipc_encode_request(I3_IPC_EVENT_MASK | 1U,
                                                   (const guint8 *)"{}", 2);
            bytes = g_bytes_get_data(event2, &length);
            g_byte_array_append(frames, bytes, (guint)length);
            g_bytes_unref(event2);
        }
    }
    context->write_buffer = g_byte_array_free_to_bytes(frames);
    gsize frame_bytes = 0;
    gconstpointer frame_data = g_bytes_get_data(context->write_buffer, &frame_bytes);
    g_output_stream_write_all_async(g_io_stream_get_output_stream(
        G_IO_STREAM(context->server)), frame_data, frame_bytes, G_PRIORITY_DEFAULT,
        NULL, session_server_write_done, context);
    g_bytes_unref(response);
}

static void session_server_accept(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct session_test_context *context = user_data;
    GError *error = NULL;
    context->server = g_socket_listener_accept_finish(G_SOCKET_LISTENER(source), result,
                                                       NULL, &error);
    if (!context->server) {
        if (!context->error) context->error = error;
        else g_clear_error(&error);
        g_main_loop_quit(context->loop);
        return;
    }
    context->accepted++;
    i3_ipc_read_message_async(g_io_stream_get_input_stream(G_IO_STREAM(context->server)),
        G_PRIORITY_DEFAULT, NULL, session_server_request_read, context);
}

static void test_event_session_reconnect(void)
{
    GError *error = NULL;
    gchar *directory = g_dir_make_tmp("mac-overview-session-XXXXXX", &error);
    g_assert_no_error(error); g_assert_nonnull(directory);
    gchar *path = g_build_filename(directory, "i3.sock", NULL);
    GSocketListener *listener = g_socket_listener_new();
    GSocketAddress *address = g_unix_socket_address_new(path);
    g_assert_true(g_socket_listener_add_address(listener, address, G_SOCKET_TYPE_STREAM,
        G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, &error));
    g_assert_no_error(error);
    struct session_test_context context = {0};
    context.loop = g_main_loop_new(NULL, FALSE);
    context.listener = listener;
    g_socket_listener_accept_async(listener, NULL, session_server_accept, &context);
    context.session = i3_ipc_event_session_start_full(path, session_test_event,
        session_test_error, session_test_state, &context);
    g_assert_nonnull(context.session);
    context.timeout_source = g_timeout_add_seconds(5, session_test_timeout, &context);
    g_main_loop_run(context.loop);
    if (context.timeout_source) g_source_remove(context.timeout_source);
    g_assert_no_error(context.error);
    g_assert_cmpuint(context.accepted, ==, 3);
    g_assert_cmpuint(context.subscription_denials, ==, 1);
    g_assert_cmpuint(context.disconnect_errors, ==, 1);
    g_assert_cmpuint(context.events, ==, 3);
    g_assert_cmpuint(context.ready_states, ==, 2);
    g_assert_cmpuint(context.offline_states, ==, 1);
    i3_ipc_event_session_free(context.session);
    if (context.server) g_io_stream_close(G_IO_STREAM(context.server), NULL, NULL);
    g_clear_object(&context.server); g_object_unref(address); g_object_unref(listener);
    g_clear_pointer(&context.write_buffer, g_bytes_unref);
    g_main_loop_unref(context.loop); g_unlink(path); g_rmdir(directory);
    g_free(path); g_free(directory);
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
    g_test_add_func("/i3-ipc/retry-backoff", test_retry_backoff_bounds);
    g_test_add_func("/i3-ipc/stream-split-coalesced", test_stream_split_and_coalesced);
    g_test_add_func("/i3-ipc/stream-errors", test_stream_rejects_bad_frame_and_overflow);
    g_test_add_func("/i3-ipc/async-io", test_async_io);
    g_test_add_func("/i3-ipc/async-unix-connect", test_async_unix_connect);
    g_test_add_func("/i3-ipc/serialized-query", test_serialized_query);
    g_test_add_func("/i3-ipc/concurrent-query-rejected", test_concurrent_query_rejected);
    g_test_add_func("/i3-ipc/event-subscription", test_event_classification_and_subscription_ack);
    g_test_add_func("/i3-ipc/async-subscribe", test_async_event_subscription);
    g_test_add_func("/i3-ipc/event-watch", test_continuous_event_reader);
    g_test_add_func("/i3-ipc/event-session-reconnect", test_event_session_reconnect);
    return g_test_run();
}
