#include "i3_ipc.h"

#include <gio/gunixsocketaddress.h>
#include <string.h>
#include <sys/un.h>

static char connect_task_tag;
static char query_task_tag;
static const gchar query_busy_key[] = "mac-overview-i3-query-busy";
static GMutex query_busy_mutex;

struct read_context {
    GTask *task;
    uint8_t header[I3_IPC_HEADER_SIZE];
    uint32_t message_type;
    uint32_t payload_length;
    uint8_t *payload;
};

static void read_context_fail(struct read_context *context, GError *error)
{
    g_task_return_error(context->task, error);
    g_object_unref(context->task);
    g_free(context->payload);
    g_free(context);
}

static void read_payload_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct read_context *context = user_data;
    gsize bytes_read = 0;
    GError *error = NULL;
    gboolean ok = g_input_stream_read_all_finish(G_INPUT_STREAM(source), result,
                                                  &bytes_read, &error);
    if (!ok || bytes_read != context->payload_length) {
        if (!error) g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT,
                                        "i3 IPC payload ended before its declared length");
        read_context_fail(context, error);
        return;
    }

    struct i3_ipc_message *message = g_try_malloc0(sizeof(*message));
    if (!message) {
        read_context_fail(context, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                                       "unable to allocate i3 IPC message"));
        return;
    }
    message->message_type = context->message_type;
    message->payload = g_bytes_new_take(context->payload, context->payload_length);
    context->payload = NULL;
    g_task_return_pointer(context->task, message, (GDestroyNotify)i3_ipc_message_free);
    g_object_unref(context->task);
    g_free(context);
}

static void read_header_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct read_context *context = user_data;
    gsize bytes_read = 0;
    GError *error = NULL;
    gboolean ok = g_input_stream_read_all_finish(G_INPUT_STREAM(source), result,
                                                  &bytes_read, &error);
    if (!ok || bytes_read != I3_IPC_HEADER_SIZE) {
        if (!error) g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT,
                                        "i3 IPC stream ended before a complete header");
        read_context_fail(context, error);
        return;
    }
    if (i3_ipc_decode_header(context->header, sizeof(context->header),
                             &context->message_type, &context->payload_length) != 1) {
        read_context_fail(context, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                                       "invalid i3 IPC response header"));
        return;
    }
    if (context->payload_length == 0) {
        struct i3_ipc_message *message = g_try_malloc0(sizeof(*message));
        if (!message) {
            read_context_fail(context, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                                           "unable to allocate i3 IPC message"));
            return;
        }
        message->message_type = context->message_type;
        message->payload = g_bytes_new(NULL, 0);
        g_task_return_pointer(context->task, message, (GDestroyNotify)i3_ipc_message_free);
        g_object_unref(context->task);
        g_free(context);
        return;
    }
    context->payload = g_try_malloc(context->payload_length);
    if (!context->payload) {
        read_context_fail(context, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                                       "unable to allocate i3 IPC payload"));
        return;
    }
    g_input_stream_read_all_async(G_INPUT_STREAM(source), context->payload,
                                  context->payload_length,
                                  g_task_get_priority(context->task),
                                  g_task_get_cancellable(context->task),
                                  read_payload_ready, context);
}

void i3_ipc_read_message_async(GInputStream *input, int priority,
                              GCancellable *cancellable,
                              GAsyncReadyCallback callback, gpointer user_data)
{
    g_return_if_fail(G_IS_INPUT_STREAM(input));
    struct read_context *context = g_try_malloc0(sizeof(*context));
    GTask *task = g_task_new(input, cancellable, callback, user_data);
    g_task_set_priority(task, priority);
    if (!context) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                "unable to allocate i3 IPC read state");
        g_object_unref(task);
        return;
    }
    context->task = task;
    g_input_stream_read_all_async(input, context->header, sizeof(context->header), priority,
                                  cancellable, read_header_ready, context);
}

struct i3_ipc_message *i3_ipc_read_message_finish(GInputStream *input,
                                                 GAsyncResult *result,
                                                 GError **error)
{
    g_return_val_if_fail(g_task_is_valid(result, input), NULL);
    return g_task_propagate_pointer(G_TASK(result), error);
}

struct write_context { GTask *task; GBytes *frame; };

static void write_request_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct write_context *context = user_data;
    gsize bytes_written = 0;
    GError *error = NULL;
    gboolean ok = g_output_stream_write_all_finish(G_OUTPUT_STREAM(source), result,
                                                    &bytes_written, &error);
    if (!ok) g_task_return_error(context->task, error);
    else g_task_return_boolean(context->task, TRUE);
    g_bytes_unref(context->frame);
    g_object_unref(context->task);
    g_free(context);
}

void i3_ipc_write_request_async(GOutputStream *output, uint32_t message_type,
                                const uint8_t *payload, size_t payload_length,
                                int priority, GCancellable *cancellable,
                                GAsyncReadyCallback callback, gpointer user_data)
{
    g_return_if_fail(G_IS_OUTPUT_STREAM(output));
    GTask *task = g_task_new(output, cancellable, callback, user_data);
    g_task_set_priority(task, priority);
    GBytes *frame = i3_ipc_encode_request(message_type, payload, payload_length);
    if (!frame) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "invalid or oversized i3 IPC request");
        g_object_unref(task);
        return;
    }
    struct write_context *context = g_try_malloc(sizeof(*context));
    if (!context) {
        g_bytes_unref(frame);
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                "unable to allocate i3 IPC write state");
        g_object_unref(task);
        return;
    }
    context->task = task;
    context->frame = frame;
    gsize length = 0;
    gconstpointer data = g_bytes_get_data(frame, &length);
    g_output_stream_write_all_async(output, data, length, priority, cancellable,
                                    write_request_ready, context);
}

gboolean i3_ipc_write_request_finish(GOutputStream *output,
                                    GAsyncResult *result, GError **error)
{
    g_return_val_if_fail(g_task_is_valid(result, output), FALSE);
    return g_task_propagate_boolean(G_TASK(result), error);
}

static void connect_unix_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    GTask *task = G_TASK(user_data);
    GError *error = NULL;
    GSocketConnection *connection = g_socket_client_connect_finish(
        G_SOCKET_CLIENT(source), result, &error);
    if (connection)
        g_task_return_pointer(task, connection, g_object_unref);
    else
        g_task_return_error(task, error);
    g_object_unref(task);
}

void i3_ipc_connect_unix_async(const gchar *path, GCancellable *cancellable,
                               GAsyncReadyCallback callback, gpointer user_data)
{
    GSocketClient *client = g_socket_client_new();
    g_socket_client_set_timeout(client, 5);
    GTask *task = g_task_new(client, cancellable, callback, user_data);
    g_task_set_source_tag(task, &connect_task_tag);
    gsize path_length = path ? strlen(path) : 0;
    if (path_length == 0 || path_length >= sizeof(((struct sockaddr_un *)0)->sun_path)) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "i3 Unix socket path is empty or too long");
        g_object_unref(task);
        g_object_unref(client);
        return;
    }
    GSocketAddress *address = g_unix_socket_address_new(path);
    g_socket_client_connect_async(client, G_SOCKET_CONNECTABLE(address), cancellable,
                                  connect_unix_ready, task);
    g_object_unref(address);
    g_object_unref(client);
}

GSocketConnection *i3_ipc_connect_unix_finish(GAsyncResult *result, GError **error)
{
    g_return_val_if_fail(G_IS_TASK(result), NULL);
    g_return_val_if_fail(g_task_get_source_tag(G_TASK(result)) ==
                         &connect_task_tag, NULL);
    return g_task_propagate_pointer(G_TASK(result), error);
}

guint i3_ipc_retry_delay_ms(guint retry_index)
{
    guint delay = I3_IPC_RETRY_INITIAL_MS;
    while (retry_index > 0 && delay < I3_IPC_RETRY_MAX_MS) {
        delay = delay > I3_IPC_RETRY_MAX_MS / 2U
            ? I3_IPC_RETRY_MAX_MS : delay * 2U;
        retry_index--;
    }
    return delay;
}

struct query_context {
    GTask *task;
    uint32_t expected_type;
};

static void query_complete(struct query_context *context,
                           struct i3_ipc_message *message, GError *error)
{
    GIOStream *connection = G_IO_STREAM(g_task_get_source_object(context->task));
    g_mutex_lock(&query_busy_mutex);
    g_object_set_data(G_OBJECT(connection), query_busy_key, NULL);
    g_mutex_unlock(&query_busy_mutex);
    if (error) g_task_return_error(context->task, error);
    else g_task_return_pointer(context->task, message,
                               (GDestroyNotify)i3_ipc_message_free);
    g_object_unref(context->task);
    g_free(context);
}

static void query_read_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct query_context *context = user_data;
    GError *error = NULL;
    struct i3_ipc_message *message = i3_ipc_read_message_finish(G_INPUT_STREAM(source),
                                                               result, &error);
    if (!message) {
        query_complete(context, NULL, error);
        return;
    }
    if (message->message_type != context->expected_type) {
        i3_ipc_message_free(message);
        query_complete(context, NULL, g_error_new_literal(G_IO_ERROR,
            G_IO_ERROR_INVALID_DATA, "i3 IPC reply type does not match request"));
        return;
    }
    query_complete(context, message, NULL);
}

static void query_write_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    struct query_context *context = user_data;
    GError *error = NULL;
    if (!i3_ipc_write_request_finish(G_OUTPUT_STREAM(source), result, &error)) {
        query_complete(context, NULL, error);
        return;
    }
    GIOStream *connection = G_IO_STREAM(g_task_get_source_object(context->task));
    i3_ipc_read_message_async(g_io_stream_get_input_stream(connection),
                              G_PRIORITY_DEFAULT,
                              g_task_get_cancellable(context->task),
                              query_read_done, context);
}

void i3_ipc_query_async(GIOStream *connection, uint32_t message_type,
                        const uint8_t *payload, size_t payload_length,
                        GCancellable *cancellable, GAsyncReadyCallback callback,
                        gpointer user_data)
{
    g_return_if_fail(G_IS_IO_STREAM(connection));
    GTask *task = g_task_new(connection, cancellable, callback, user_data);
    g_task_set_source_tag(task, &query_task_tag);
    g_mutex_lock(&query_busy_mutex);
    gboolean busy = g_object_get_data(G_OBJECT(connection), query_busy_key) != NULL;
    if (!busy) g_object_set_data(G_OBJECT(connection), query_busy_key, GINT_TO_POINTER(1));
    g_mutex_unlock(&query_busy_mutex);
    if (busy) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_PENDING,
                                "another i3 IPC query is already pending");
        g_object_unref(task);
        return;
    }
    struct query_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        g_mutex_lock(&query_busy_mutex);
        g_object_set_data(G_OBJECT(connection), query_busy_key, NULL);
        g_mutex_unlock(&query_busy_mutex);
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                "unable to allocate i3 IPC query state");
        g_object_unref(task);
        return;
    }
    context->task = task;
    context->expected_type = message_type;
    i3_ipc_write_request_async(g_io_stream_get_output_stream(connection), message_type,
                               payload, payload_length, G_PRIORITY_DEFAULT, cancellable,
                               query_write_done, context);
}

struct i3_ipc_message *i3_ipc_query_finish(GIOStream *connection,
                                          GAsyncResult *result, GError **error)
{
    g_return_val_if_fail(g_task_is_valid(result, connection), NULL);
    g_return_val_if_fail(g_task_get_source_tag(G_TASK(result)) == &query_task_tag, NULL);
    return g_task_propagate_pointer(G_TASK(result), error);
}
