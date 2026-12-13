#include "i3_ipc.h"

#include <json-glib/json-glib.h>
#include <sys/un.h>
#include <string.h>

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
    GDestroyNotify user_data_destroy;
};

struct i3_ipc_event_session {
    gint references;
    gint stopped;
    gchar *socket_path;
    guint retry_index;
    GSource *retry_source;
    GMainContext *context;
    GCancellable *connect_cancellable;
    GSocketConnection *connection;
    struct i3_ipc_event_watch *watch;
    i3_ipc_event_callback event_callback;
    i3_ipc_event_error_callback error_callback;
    i3_ipc_event_session_state_callback state_callback;
    gpointer user_data;
    gboolean ready;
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
    if (watch->user_data_destroy) watch->user_data_destroy(watch->user_data);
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
    return i3_ipc_event_watch_start_full(event_connection, event_callback,
                                        error_callback, user_data, NULL);
}

struct i3_ipc_event_watch *i3_ipc_event_watch_start_full(
    GIOStream *event_connection, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback, gpointer user_data,
    GDestroyNotify user_data_destroy)
{
    g_return_val_if_fail(G_IS_IO_STREAM(event_connection), NULL);
    struct i3_ipc_event_watch *watch = g_try_malloc0(sizeof(*watch));
    if (!watch) {
        if (user_data_destroy) user_data_destroy(user_data);
        return NULL;
    }
    watch->references = 1;
    watch->connection = g_object_ref(event_connection);
    watch->cancellable = g_cancellable_new();
    watch->event_callback = event_callback;
    watch->error_callback = error_callback;
    watch->user_data = user_data;
    watch->user_data_destroy = user_data_destroy;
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

static struct i3_ipc_event_session *event_session_ref(
    struct i3_ipc_event_session *session)
{
    g_atomic_int_inc(&session->references);
    return session;
}

static void event_session_unref(struct i3_ipc_event_session *session)
{
    if (!g_atomic_int_dec_and_test(&session->references)) return;
    g_clear_object(&session->connect_cancellable);
    g_clear_object(&session->connection);
    g_clear_pointer(&session->context, g_main_context_unref);
    g_free(session->socket_path);
    g_free(session);
}

static void close_stream_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    (void)user_data;
    GError *error = NULL;
    g_io_stream_close_finish(G_IO_STREAM(source), result, &error);
    g_clear_error(&error);
}

static void event_session_disconnect(struct i3_ipc_event_session *session)
{
    if (session->ready) {
        session->ready = FALSE;
        if (session->state_callback && !g_atomic_int_get(&session->stopped))
            session->state_callback(I3_IPC_EVENT_SESSION_OFFLINE, session->user_data);
    }
    if (session->watch) {
        struct i3_ipc_event_watch *watch = session->watch;
        session->watch = NULL;
        i3_ipc_event_watch_free(watch);
    }
    if (session->connection) {
        GSocketConnection *connection = session->connection;
        session->connection = NULL;
        g_io_stream_close_async(G_IO_STREAM(connection), G_PRIORITY_DEFAULT,
                                NULL, close_stream_done, NULL);
        g_object_unref(connection);
    }
}

static gboolean event_session_retry_ready(gpointer user_data);
static void event_session_connect(struct i3_ipc_event_session *session);

static void event_session_schedule_retry(struct i3_ipc_event_session *session)
{
    if (g_atomic_int_get(&session->stopped) || session->retry_source) return;
    guint delay = i3_ipc_retry_delay_ms(session->retry_index);
    if (session->retry_index < G_MAXUINT) session->retry_index++;
    GSource *source = g_timeout_source_new(delay);
    g_source_set_priority(source, G_PRIORITY_DEFAULT);
    g_source_set_callback(source, event_session_retry_ready,
        event_session_ref(session), (GDestroyNotify)event_session_unref);
    session->retry_source = g_source_ref(source);
    g_source_attach(source, session->context);
    g_source_unref(source);
}

static void event_session_report_error(struct i3_ipc_event_session *session,
                                       const GError *error)
{
    if (session->error_callback && !g_atomic_int_get(&session->stopped))
        session->error_callback(error, session->user_data);
}

static void event_session_event(const struct i3_ipc_message *message,
                                gpointer user_data)
{
    struct i3_ipc_event_session *session = user_data;
    if (!g_atomic_int_get(&session->stopped) && session->event_callback)
        session->event_callback(message, session->user_data);
}

static void event_session_watch_error(const GError *error, gpointer user_data)
{
    struct i3_ipc_event_session *session = user_data;
    event_session_report_error(session, error);
    if (g_atomic_int_get(&session->stopped)) return;
    event_session_disconnect(session);
    event_session_schedule_retry(session);
}

static void event_session_subscribed(GObject *source, GAsyncResult *result,
                                     gpointer user_data)
{
    struct i3_ipc_event_session *session = user_data;
    GError *error = NULL;
    gboolean success = i3_ipc_subscribe_events_finish(
        G_IO_STREAM(source), result, &error);
    if (g_atomic_int_get(&session->stopped)) {
        g_clear_error(&error);
        event_session_unref(session);
        return;
    }
    if (!success) {
        event_session_report_error(session, error);
        g_clear_error(&error);
        event_session_disconnect(session);
        event_session_schedule_retry(session);
        event_session_unref(session);
        return;
    }
    session->watch = i3_ipc_event_watch_start_full(
        G_IO_STREAM(session->connection), event_session_event,
        event_session_watch_error, event_session_ref(session),
        (GDestroyNotify)event_session_unref);
    if (!session->watch) {
        GError *allocation_error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
            "unable to allocate i3 event stream reader");
        event_session_report_error(session, allocation_error);
        g_error_free(allocation_error);
        event_session_disconnect(session);
        event_session_schedule_retry(session);
    } else {
        session->retry_index = 0;
        session->ready = TRUE;
        if (session->state_callback)
            session->state_callback(I3_IPC_EVENT_SESSION_READY, session->user_data);
    }
    event_session_unref(session);
}

static void event_session_connected(GObject *source, GAsyncResult *result,
                                    gpointer user_data)
{
    (void)source;
    struct i3_ipc_event_session *session = user_data;
    GError *error = NULL;
    GSocketConnection *connection = i3_ipc_connect_unix_finish(result, &error);
    g_clear_object(&session->connect_cancellable);
    if (g_atomic_int_get(&session->stopped)) {
        if (connection) g_object_unref(connection);
        g_clear_error(&error);
        event_session_unref(session);
        return;
    }
    if (!connection) {
        event_session_report_error(session, error);
        g_clear_error(&error);
        event_session_schedule_retry(session);
        event_session_unref(session);
        return;
    }
    session->connection = connection;
    i3_ipc_subscribe_events_async(G_IO_STREAM(connection), NULL,
                                  event_session_subscribed,
                                  event_session_ref(session));
    event_session_unref(session);
}

static void event_session_connect(struct i3_ipc_event_session *session)
{
    if (g_atomic_int_get(&session->stopped) || session->connect_cancellable ||
        session->connection) return;
    session->connect_cancellable = g_cancellable_new();
    i3_ipc_connect_unix_async(session->socket_path, session->connect_cancellable,
                              event_session_connected, event_session_ref(session));
}

static gboolean event_session_retry_ready(gpointer user_data)
{
    struct i3_ipc_event_session *session = user_data;
    GSource *source = session->retry_source;
    session->retry_source = NULL;
    if (source) g_source_unref(source);
    event_session_connect(session);
    return G_SOURCE_REMOVE;
}

struct i3_ipc_event_session *i3_ipc_event_session_start(
    const gchar *socket_path, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback, gpointer user_data)
{
    return i3_ipc_event_session_start_full(socket_path, event_callback,
        error_callback, NULL, user_data);
}

struct i3_ipc_event_session *i3_ipc_event_session_start_full(
    const gchar *socket_path, i3_ipc_event_callback event_callback,
    i3_ipc_event_error_callback error_callback,
    i3_ipc_event_session_state_callback state_callback, gpointer user_data)
{
    if (!socket_path || !socket_path[0] ||
        strlen(socket_path) >= sizeof(((struct sockaddr_un *)0)->sun_path))
        return NULL;
    struct i3_ipc_event_session *session = g_try_malloc0(sizeof(*session));
    if (!session) return NULL;
    session->references = 1;
    session->socket_path = g_strdup(socket_path);
    session->context = g_main_context_ref_thread_default();
    session->event_callback = event_callback;
    session->error_callback = error_callback;
    session->state_callback = state_callback;
    session->user_data = user_data;
    event_session_connect(session);
    return session;
}

void i3_ipc_event_session_stop(struct i3_ipc_event_session *session)
{
    if (!session || !g_atomic_int_compare_and_exchange(&session->stopped, FALSE, TRUE))
        return;
    if (session->retry_source) {
        GSource *source = session->retry_source;
        session->retry_source = NULL;
        g_source_destroy(source);
        g_source_unref(source);
    }
    if (session->connect_cancellable)
        g_cancellable_cancel(session->connect_cancellable);
    event_session_disconnect(session);
}

void i3_ipc_event_session_free(struct i3_ipc_event_session *session)
{
    if (!session) return;
    i3_ipc_event_session_stop(session);
    event_session_unref(session);
}
