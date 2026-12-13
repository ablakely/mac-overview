#include "i3_ipc.h"

#include <json-glib/json-glib.h>

#define I3_IPC_MAX_ACK_SIZE (64U * 1024U)
static char subscribe_task_tag;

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
