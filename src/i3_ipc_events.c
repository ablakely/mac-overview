#include "i3_ipc.h"

#include <json-glib/json-glib.h>

#define I3_IPC_MAX_ACK_SIZE (64U * 1024U)
static char subscribe_task_tag;

struct i3_ipc_event_watch {
    gint references;
    gint stopping;
    GIOStream *connection;
    GCancellable *cancellable;
    i3_ipc_event_callback event_callback;
    i3_ipc_event_error_callback error_callback;
    gpointer user_data;
};

static struct i3_ipc_event_watch *event_watch_ref(struct i3_ipc_event_watch *watch)
{
    g_atomic_int_inc(&watch->references);
    return watch;
}

static void event_watch_unref(struct i3_ipc_event_watch *watch)
{
    if (!g_atomic_int_dec_and_test(&watch->references)) return;
    g_object_unref(watch->connection);
    g_object_unref(watch->cancellable);
    g_free(watch);
}

static void event_watch_read_done(GObject *source, GAsyncResult *result,
                                  gpointer user_data);

static void event_watch_schedule_read(struct i3_ipc_event_watch *watch)
{
    if (g_atomic_int_get(&watch->stopping)) return;
    event_watch_ref(watch);
    i3_ipc_read_message_async(g_io_stream_get_input_stream(watch->connection),
        G_PRIORITY_DEFAULT, watch->cancellable, event_watch_read_done, watch);
}

static void event_watch_read_done(GObject *source, GAsyncResult *result,
                                  gpointer user_data)
{
    struct i3_ipc_event_watch *watch = user_data;
    GError *error = NULL;
    struct i3_ipc_message *message = i3_ipc_read_message_finish(
        G_INPUT_STREAM(source), result, &error);
    if (g_atomic_int_get(&watch->stopping)) {
        if (message) i3_ipc_message_free(message);
        g_clear_error(&error);
        event_watch_unref(watch);
        return;
    }
    if (!message) {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) &&
            watch->error_callback)
            watch->error_callback(error, watch->user_data);
        g_clear_error(&error);
        g_atomic_int_set(&watch->stopping, TRUE);
        event_watch_unref(watch);
        return;
    }
    if (!i3_ipc_message_is_event(message)) {
        GError *protocol_error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
            "non-event message received on i3 event stream");
        if (watch->error_callback) watch->error_callback(protocol_error, watch->user_data);
        g_error_free(protocol_error);
        i3_ipc_message_free(message);
        g_atomic_int_set(&watch->stopping, TRUE);
        event_watch_unref(watch);
        return;
    }
    if (watch->event_callback) watch->event_callback(message, watch->user_data);
    i3_ipc_message_free(message);
    if (!g_atomic_int_get(&watch->stopping)) event_watch_schedule_read(watch);
    event_watch_unref(watch);
}

struct i3_ipc_event_watch *i3_ipc_event_watch_start(
    GIOStream *event_connection, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback, gpointer user_data)
{
    g_return_val_if_fail(G_IS_IO_STREAM(event_connection), NULL);
    struct i3_ipc_event_watch *watch = g_try_malloc0(sizeof(*watch));
    if (!watch) return NULL;
    watch->references = 1;
    watch->connection = g_object_ref(event_connection);
    watch->cancellable = g_cancellable_new();
    watch->event_callback = event_callback;
    watch->error_callback = error_callback;
    watch->user_data = user_data;
    event_watch_schedule_read(watch);
    return watch;
}

void i3_ipc_event_watch_stop(struct i3_ipc_event_watch *watch)
{
    if (!watch) return;
    if (g_atomic_int_compare_and_exchange(&watch->stopping, FALSE, TRUE))
        g_cancellable_cancel(watch->cancellable);
}

void i3_ipc_event_watch_free(struct i3_ipc_event_watch *watch)
{
    if (!watch) return;
    i3_ipc_event_watch_stop(watch);
    event_watch_unref(watch);
}

gboolean i3_ipc_message_is_event(const struct i3_ipc_message *message)
{
    return message && (message->message_type & I3_IPC_EVENT_MASK) != 0;
}

gboolean i3_ipc_subscription_succeeded(const uint8_t *json, size_t length,
                                        GError **error)
{
    if (!json || length == 0 || length > I3_IPC_MAX_ACK_SIZE) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "i3 subscription reply is empty or oversized");
        return FALSE;
    }
    JsonParser *parser = json_parser_new();
    GError *parse_error = NULL;
    if (!json_parser_load_from_data(parser, (const gchar *)json, (gssize)length,
                                    &parse_error)) {
        g_propagate_prefixed_error(error, parse_error, "invalid i3 subscription reply: ");
        g_object_unref(parser);
        return FALSE;
    }
    JsonNode *root = json_parser_get_root(parser);
    JsonNode *success = JSON_NODE_HOLDS_OBJECT(root)
        ? json_object_get_member(json_node_get_object(root), "success") : NULL;
    gboolean valid = success && JSON_NODE_HOLDS_VALUE(success) &&
        json_node_get_value_type(success) == G_TYPE_BOOLEAN &&
        json_node_get_boolean(success);
    if (!valid)
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "i3 rejected or malformed event subscription");
    g_object_unref(parser);
    return valid;
}

static void subscribe_query_done(GObject *source, GAsyncResult *result,
                                gpointer user_data)
{
    GTask *task = G_TASK(user_data);
    GError *error = NULL;
    struct i3_ipc_message *reply = i3_ipc_query_finish(G_IO_STREAM(source), result, &error);
    if (!reply) {
        g_task_return_error(task, error);
        g_object_unref(task);
        return;
    }
    gsize length = 0;
    const guint8 *data = g_bytes_get_data(reply->payload, &length);
    gboolean success = i3_ipc_subscription_succeeded(data, length, &error);
    i3_ipc_message_free(reply);
    if (success) g_task_return_boolean(task, TRUE);
    else g_task_return_error(task, error);
    g_object_unref(task);
}

void i3_ipc_subscribe_events_async(GIOStream *event_connection,
                                   GCancellable *cancellable,
                                   GAsyncReadyCallback callback, gpointer user_data)
{
    g_return_if_fail(G_IS_IO_STREAM(event_connection));
    static const guint8 subscriptions[] =
        "[\"workspace\",\"output\",\"window\",\"shutdown\",\"tick\"]";
    GTask *task = g_task_new(event_connection, cancellable, callback, user_data);
    g_task_set_source_tag(task, &subscribe_task_tag);
    i3_ipc_query_async(event_connection, I3_IPC_SUBSCRIBE, subscriptions,
                       sizeof(subscriptions) - 1U, cancellable,
                       subscribe_query_done, task);
}

gboolean i3_ipc_subscribe_events_finish(GIOStream *event_connection,
                                        GAsyncResult *result, GError **error)
{
    g_return_val_if_fail(g_task_is_valid(result, event_connection), FALSE);
    g_return_val_if_fail(g_task_get_source_tag(G_TASK(result)) == &subscribe_task_tag, FALSE);
    return g_task_propagate_boolean(G_TASK(result), error);
}
