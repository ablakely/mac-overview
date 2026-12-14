#include "i3_session.h"

#include <json-glib/json-glib.h>
#include <string.h>

#define SNAPSHOT_COALESCE_MS 50U
#define I3_COMMAND_MAX_BYTES 4096U
#define I3_COMMAND_REPLY_MAX_BYTES (64U * 1024U)

struct i3_workspace_session {
    gint references;
    gint stopped;
    gchar *socket_path;
    GMainContext *context;
    struct i3_ipc_event_session *events;
    GIOStream *control;
    GCancellable *control_cancel;
    GSource *retry_source;
    GSource *snapshot_source;
    guint retry_index;
    guint64 revision;
    gboolean event_ready;
    gboolean connecting;
    gboolean syncing;
    gboolean dirty;
    i3_workspace_snapshot_callback snapshot_callback;
    i3_workspace_session_error_callback error_callback;
    i3_workspace_session_state_callback state_callback;
    gpointer user_data;
};

struct snapshot_task {
    struct i3_workspace_session *session;
    guint64 revision;
    struct i3_tree_node *tree;
    GPtrArray *workspaces;
};

struct command_task {
    struct i3_workspace_session *session;
    i3_workspace_command_callback callback;
    gpointer user_data;
};

static GBytes *encode_workspace_command(const gchar *prefix, const gchar *name,
                                        GError **error)
{
    if (!name || !name[0] || strlen(name) > I3_COMMAND_MAX_BYTES ||
        !g_utf8_validate(name, -1, NULL)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "workspace name is empty, invalid UTF-8, or too long");
        return NULL;
    }
    GString *command = g_string_sized_new(strlen(name) + strlen(prefix) + 2U);
    g_string_append(command, prefix);
    for (const guchar *p = (const guchar *)name; *p; p++) {
        if (*p < 0x20U || *p == 0x7fU) {
            g_string_free(command, TRUE);
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "workspace name contains a control character");
            return NULL;
        }
        if (*p == '\\' || *p == '"') g_string_append_c(command, '\\');
        g_string_append_c(command, (gchar)*p);
    }
    g_string_append_c(command, '"');
    gsize length = command->len;
    gchar *data = g_string_free(command, FALSE);
    return g_bytes_new_take(data, length);
}

static struct i3_workspace_session *session_ref(struct i3_workspace_session *s)
{
    g_atomic_int_inc(&s->references);
    return s;
}

static void session_unref(struct i3_workspace_session *s)
{
    if (!g_atomic_int_dec_and_test(&s->references)) return;
    g_free(s->socket_path);
    g_clear_pointer(&s->context, g_main_context_unref);
    g_free(s);
}

static void report_error(struct i3_workspace_session *s, const GError *error)
{
    if (!g_atomic_int_get(&s->stopped) && s->error_callback)
        s->error_callback(error, s->user_data);
}

static void source_clear(GSource **slot)
{
    if (!*slot) return;
    GSource *source = *slot;
    *slot = NULL;
    g_source_destroy(source);
    g_source_unref(source);
}

static void schedule_snapshot(struct i3_workspace_session *s, guint delay_ms);
static void connect_control(struct i3_workspace_session *s);
static void begin_snapshot(struct i3_workspace_session *s);

static gboolean retry_control(gpointer data)
{
    struct i3_workspace_session *s = data;
    GSource *source = s->retry_source;
    s->retry_source = NULL;
    if (source) g_source_unref(source);
    connect_control(s);
    return G_SOURCE_REMOVE;
}

static void schedule_control_retry(struct i3_workspace_session *s)
{
    if (g_atomic_int_get(&s->stopped) || !s->event_ready || s->retry_source)
        return;
    guint delay = i3_ipc_retry_delay_ms(s->retry_index);
    if (s->retry_index < G_MAXUINT) s->retry_index++;
    GSource *source = g_timeout_source_new(delay);
    g_source_set_callback(source, retry_control, session_ref(s),
                          (GDestroyNotify)session_unref);
    s->retry_source = g_source_ref(source);
    g_source_attach(source, s->context);
    g_source_unref(source);
}

static void close_control(struct i3_workspace_session *s)
{
    if (s->control_cancel) g_cancellable_cancel(s->control_cancel);
    g_clear_object(&s->control_cancel);
    if (s->control) {
        g_io_stream_close_async(s->control, G_PRIORITY_DEFAULT, NULL, NULL, NULL);
        g_clear_object(&s->control);
    }
    s->connecting = FALSE;
    s->syncing = FALSE;
    s->dirty = TRUE;
}

static void query_workspaces_done(GObject *source, GAsyncResult *result,
                                  gpointer user_data)
{
    struct snapshot_task *task = user_data;
    struct i3_workspace_session *s = task->session;
    GError *error = NULL;
    struct i3_ipc_message *reply = i3_ipc_query_finish(G_IO_STREAM(source), result, &error);
    if (reply) {
        gsize length = 0;
        const guint8 *data = g_bytes_get_data(reply->payload, &length);
        task->workspaces = i3_workspaces_parse(data, length, &error);
        i3_ipc_message_free(reply);
    }
    s->syncing = FALSE;
    if (!g_atomic_int_get(&s->stopped) && s->control && !error &&
        task->tree && task->workspaces) {
        if (task->revision == s->revision && s->snapshot_callback) {
            s->dirty = FALSE;
            s->snapshot_callback(task->tree, task->workspaces, s->user_data);
            if (s->state_callback && !g_atomic_int_get(&s->stopped))
                s->state_callback(I3_WORKSPACE_SESSION_ONLINE, s->user_data);
        }
        if (s->dirty) schedule_snapshot(s, SNAPSHOT_COALESCE_MS);
    } else if (!g_atomic_int_get(&s->stopped)) {
        if (error) report_error(s, error);
        close_control(s);
        schedule_control_retry(s);
    }
    g_clear_error(&error);
    i3_tree_node_free(task->tree);
    g_clear_pointer(&task->workspaces, g_ptr_array_unref);
    session_unref(task->session);
    g_free(task);
}

static void query_tree_done(GObject *source, GAsyncResult *result,
                            gpointer user_data)
{
    struct snapshot_task *task = user_data;
    GError *error = NULL;
    struct i3_ipc_message *reply = i3_ipc_query_finish(G_IO_STREAM(source), result, &error);
    if (reply) {
        gsize length = 0;
        const guint8 *data = g_bytes_get_data(reply->payload, &length);
        task->tree = i3_tree_parse(data, length, &error);
        i3_ipc_message_free(reply);
    }
    if (!task->tree) {
        struct i3_workspace_session *s = task->session;
        s->syncing = FALSE;
        if (!g_atomic_int_get(&s->stopped)) {
            if (error) report_error(s, error);
            close_control(s);
            schedule_control_retry(s);
        }
        g_clear_error(&error);
        session_unref(task->session);
        g_free(task);
        return;
    }
    g_clear_error(&error);
    i3_ipc_query_async(G_IO_STREAM(source), I3_IPC_GET_WORKSPACES, NULL, 0,
                       task->session->control_cancel, query_workspaces_done, task);
}

static void begin_snapshot(struct i3_workspace_session *s)
{
    if (g_atomic_int_get(&s->stopped) || !s->event_ready || !s->control ||
        s->syncing) return;
    s->syncing = TRUE;
    struct snapshot_task *task = g_try_malloc0(sizeof(*task));
    if (!task) {
        s->syncing = FALSE;
        GError *error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                             "unable to allocate i3 snapshot state");
        report_error(s, error);
        g_error_free(error);
        return;
    }
    task->session = session_ref(s);
    task->revision = s->revision;
    i3_ipc_query_async(s->control, I3_IPC_GET_TREE, NULL, 0, s->control_cancel,
                       query_tree_done, task);
}

static gboolean snapshot_ready(gpointer data)
{
    struct i3_workspace_session *s = data;
    GSource *source = s->snapshot_source;
    s->snapshot_source = NULL;
    if (source) g_source_unref(source);
    begin_snapshot(s);
    return G_SOURCE_REMOVE;
}

static void schedule_snapshot(struct i3_workspace_session *s, guint delay_ms)
{
    if (s->revision < G_MAXUINT64) s->revision++;
    s->dirty = TRUE;
    if (g_atomic_int_get(&s->stopped) || !s->event_ready || !s->control ||
        s->snapshot_source || s->syncing) return;
    GSource *source = g_timeout_source_new(delay_ms);
    g_source_set_callback(source, snapshot_ready, session_ref(s),
                          (GDestroyNotify)session_unref);
    s->snapshot_source = g_source_ref(source);
    g_source_attach(source, s->context);
    g_source_unref(source);
}

static void control_connected(GObject *source, GAsyncResult *result,
                              gpointer user_data)
{
    (void)source;
    struct i3_workspace_session *s = user_data;
    GError *error = NULL;
    GSocketConnection *connection = i3_ipc_connect_unix_finish(result, &error);
    s->connecting = FALSE;
    g_clear_object(&s->control_cancel);
    if (g_atomic_int_get(&s->stopped) || !s->event_ready) {
        g_clear_object(&connection);
        g_clear_error(&error);
        session_unref(s);
        return;
    }
    if (!connection) {
        if (error) report_error(s, error);
        g_clear_error(&error);
        schedule_control_retry(s);
        session_unref(s);
        return;
    }
    s->control = G_IO_STREAM(connection);
    s->retry_index = 0;
    schedule_snapshot(s, 0);
    session_unref(s);
}

static void connect_control(struct i3_workspace_session *s)
{
    if (g_atomic_int_get(&s->stopped) || !s->event_ready || s->control ||
        s->connecting) return;
    s->connecting = TRUE;
    s->control_cancel = g_cancellable_new();
    i3_ipc_connect_unix_async(s->socket_path, s->control_cancel,
                              control_connected, session_ref(s));
}

static void event_state_changed(enum i3_ipc_event_session_state state,
                                gpointer user_data)
{
    struct i3_workspace_session *s = user_data;
    if (g_atomic_int_get(&s->stopped)) return;
    if (state == I3_IPC_EVENT_SESSION_OFFLINE) {
        s->event_ready = FALSE;
        if (s->state_callback)
            s->state_callback(I3_WORKSPACE_SESSION_OFFLINE, s->user_data);
        source_clear(&s->retry_source);
        source_clear(&s->snapshot_source);
        close_control(s);
        return;
    }
    s->event_ready = TRUE;
    if (s->state_callback)
        s->state_callback(I3_WORKSPACE_SESSION_SYNCING, s->user_data);
    s->retry_index = 0;
    connect_control(s);
}

static void event_received(const struct i3_ipc_message *message, gpointer user_data)
{
    struct i3_workspace_session *s = user_data;
    guint type = message->message_type & ~I3_IPC_EVENT_MASK;
    if (type == 0 || type == 1 || type == 3 || type == 6)
        schedule_snapshot(s, SNAPSHOT_COALESCE_MS);
}

static void event_error(const GError *error, gpointer user_data)
{
    report_error(user_data, error);
}

static gboolean command_reply_succeeded(const guint8 *json, gsize length,
                                         GError **error)
{
    if (!json || length == 0 || length > I3_COMMAND_REPLY_MAX_BYTES) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "i3 command reply is empty or oversized");
        return FALSE;
    }
    JsonParser *parser = json_parser_new();
    GError *parse_error = NULL;
    if (!json_parser_load_from_data(parser, (const gchar *)json, (gssize)length,
                                    &parse_error)) {
        g_propagate_prefixed_error(error, parse_error,
                                   "invalid i3 command reply: ");
        g_object_unref(parser);
        return FALSE;
    }
    JsonNode *root = json_parser_get_root(parser);
    gboolean success = FALSE;
    if (JSON_NODE_HOLDS_ARRAY(root) &&
        json_array_get_length(json_node_get_array(root)) == 1U) {
        JsonNode *entry = json_array_get_element(json_node_get_array(root), 0);
        if (JSON_NODE_HOLDS_OBJECT(entry)) {
            JsonObject *object = json_node_get_object(entry);
            JsonNode *member = json_object_get_member(object, "success");
            if (member && JSON_NODE_HOLDS_VALUE(member) &&
                json_node_get_value_type(member) == G_TYPE_BOOLEAN)
                success = json_node_get_boolean(member);
            if (!success) {
                JsonNode *message = json_object_get_member(object, "error");
                if (message && JSON_NODE_HOLDS_VALUE(message) &&
                    json_node_get_value_type(message) == G_TYPE_STRING)
                    g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "i3 rejected workspace command: %s",
                                json_node_get_string(message));
            }
        }
    }
    if (!success && (!error || !*error))
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "i3 command reply has no single successful result");
    g_object_unref(parser);
    return success;
}

static void command_query_done(GObject *source, GAsyncResult *result,
                               gpointer user_data)
{
    struct command_task *task = user_data;
    GError *error = NULL;
    struct i3_ipc_message *reply = i3_ipc_query_finish(G_IO_STREAM(source),
                                                       result, &error);
    gboolean success = FALSE;
    if (reply) {
        gsize length = 0;
        const guint8 *data = g_bytes_get_data(reply->payload, &length);
        success = command_reply_succeeded(data, length, &error);
        i3_ipc_message_free(reply);
    }
    if (task->callback)
        task->callback(success, error, task->user_data);
    if (error) {
        report_error(task->session, error);
        g_error_free(error);
    }
    session_unref(task->session);
    g_free(task);
}

static void workspace_command_async(struct i3_workspace_session *s,
    const gchar *prefix, const gchar *workspace_name,
    i3_workspace_command_callback callback, gpointer user_data)
{
    if (!callback) return;
    GError *error = NULL;
    if (!s || g_atomic_int_get(&s->stopped) || !s->event_ready || !s->control) {
        g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
                            "i3 workspace session is not online");
    }
    GBytes *command = error ? NULL : encode_workspace_command(
        prefix, workspace_name, &error);
    if (!command) {
        callback(FALSE, error, user_data);
        g_clear_error(&error);
        return;
    }
    struct command_task *task = g_try_malloc0(sizeof(*task));
    if (!task) {
        g_bytes_unref(command);
        g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                            "unable to allocate i3 command state");
        callback(FALSE, error, user_data);
        g_clear_error(&error);
        return;
    }
    task->session = session_ref(s);
    task->callback = callback;
    task->user_data = user_data;
    gsize length = 0;
    const guint8 *data = g_bytes_get_data(command, &length);
    i3_ipc_query_async(s->control, I3_IPC_RUN_COMMAND, data, length,
        s->control_cancel, command_query_done, task);
    g_bytes_unref(command);
}

static void workspace_node_floating_async(struct i3_workspace_session *s,
    gint64 node_id, gboolean floating,
    i3_workspace_command_callback callback, gpointer user_data)
{
    if (!callback) return;
    GError *error = NULL;
    if (!s || node_id <= 0 || g_atomic_int_get(&s->stopped) ||
        !s->event_ready || !s->control) {
        g_set_error_literal(&error, G_IO_ERROR,
            node_id <= 0 ? G_IO_ERROR_INVALID_ARGUMENT :
                           G_IO_ERROR_NOT_CONNECTED,
            "a positive container ID and online i3 session are required");
    }
    gchar *command_text = error ? NULL : g_strdup_printf(
        "[con_id=\"%" G_GINT64_FORMAT "\"] floating %s", node_id,
        floating ? "enable" : "disable");
    GBytes *command = command_text
        ? g_bytes_new_take(command_text, strlen(command_text)) : NULL;
    if (!command) {
        callback(FALSE, error, user_data);
        g_clear_error(&error);
        return;
    }
    struct command_task *task = g_try_malloc0(sizeof(*task));
    if (!task) {
        g_bytes_unref(command);
        g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                            "unable to allocate i3 float command state");
        callback(FALSE, error, user_data);
        g_clear_error(&error);
        return;
    }
    task->session = session_ref(s);
    task->callback = callback;
    task->user_data = user_data;
    gsize length = 0U;
    const guint8 *bytes = g_bytes_get_data(command, &length);
    i3_ipc_query_async(s->control, I3_IPC_RUN_COMMAND, bytes, length,
        s->control_cancel, command_query_done, task);
    g_bytes_unref(command);
}

void i3_workspace_session_float_node_async(struct i3_workspace_session *s,
    gint64 node_id, i3_workspace_command_callback callback, gpointer user_data)
{
    workspace_node_floating_async(s, node_id, TRUE, callback, user_data);
}

void i3_workspace_session_tile_node_async(struct i3_workspace_session *s,
    gint64 node_id, i3_workspace_command_callback callback, gpointer user_data)
{
    workspace_node_floating_async(s, node_id, FALSE, callback, user_data);
}

void i3_workspace_session_focus_async(struct i3_workspace_session *s,
    const gchar *workspace_name, i3_workspace_command_callback callback,
    gpointer user_data)
{
    workspace_command_async(s, "workspace \"", workspace_name, callback,
                            user_data);
}

void i3_workspace_session_create_async(struct i3_workspace_session *s,
    const gchar *workspace_name, i3_workspace_command_callback callback,
    gpointer user_data)
{
    /* i3 creates the named workspace when focusing a name that does not exist. */
    workspace_command_async(s, "workspace \"", workspace_name, callback,
                            user_data);
}

void i3_workspace_session_rename_current_async(struct i3_workspace_session *s,
    const gchar *workspace_name, i3_workspace_command_callback callback,
    gpointer user_data)
{
    workspace_command_async(s, "rename workspace to \"", workspace_name,
                            callback, user_data);
}

void i3_workspace_session_focus_node_async(struct i3_workspace_session *s,
    gint64 node_id, i3_workspace_command_callback callback, gpointer user_data)
{
    if (!callback) return;
    GError *error = NULL;
    if (node_id <= 0) {
        error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                    "i3 container ID must be positive");
    } else if (!s || g_atomic_int_get(&s->stopped) || !s->event_ready ||
               !s->control) {
        error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
                                    "i3 workspace session is not online");
    }
    if (error) {
        callback(FALSE, error, user_data);
        g_error_free(error);
        return;
    }
    gchar *text = g_strdup_printf("[con_id=\"%" G_GINT64_FORMAT "\"] focus",
                                  node_id);
    if (!text) {
        error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                    "unable to allocate i3 focus command");
        callback(FALSE, error, user_data);
        g_error_free(error);
        return;
    }
    GBytes *command = g_bytes_new_take(text, strlen(text));
    struct command_task *task = g_try_malloc0(sizeof(*task));
    if (!task) {
        g_bytes_unref(command);
        error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                    "unable to allocate i3 command state");
        callback(FALSE, error, user_data);
        g_error_free(error);
        return;
    }
    task->session = session_ref(s);
    task->callback = callback;
    task->user_data = user_data;
    gsize length = 0;
    const guint8 *data = g_bytes_get_data(command, &length);
    i3_ipc_query_async(s->control, I3_IPC_RUN_COMMAND, data, length,
        s->control_cancel, command_query_done, task);
    g_bytes_unref(command);
}

void i3_workspace_session_move_node_async(struct i3_workspace_session *s,
    gint64 node_id, const gchar *workspace_name,
    i3_workspace_command_callback callback, gpointer user_data)
{
    if (!callback) return;
    if (node_id <= 0) {
        GError *error = g_error_new_literal(G_IO_ERROR,
            G_IO_ERROR_INVALID_ARGUMENT, "i3 container ID must be positive");
        callback(FALSE, error, user_data);
        g_error_free(error);
        return;
    }
    gchar *prefix = g_strdup_printf(
        "[con_id=\"%" G_GINT64_FORMAT "\"] move container to workspace \"",
        node_id);
    if (!prefix) {
        GError *error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                            "unable to allocate i3 command");
        callback(FALSE, error, user_data);
        g_error_free(error);
        return;
    }
    workspace_command_async(s, prefix, workspace_name, callback, user_data);
    g_free(prefix);
}

struct i3_workspace_session *i3_workspace_session_start(
    const gchar *socket_path, i3_workspace_snapshot_callback snapshot_callback,
    i3_workspace_session_error_callback error_callback,
    i3_workspace_session_state_callback state_callback, gpointer user_data)
{
    if (!socket_path || !socket_path[0] || !snapshot_callback) return NULL;
    struct i3_workspace_session *s = g_try_malloc0(sizeof(*s));
    if (!s) return NULL;
    s->references = 1;
    s->socket_path = g_strdup(socket_path);
    s->context = g_main_context_ref_thread_default();
    s->snapshot_callback = snapshot_callback;
    s->error_callback = error_callback;
    s->state_callback = state_callback;
    s->user_data = user_data;
    if (!s->socket_path) { session_unref(s); return NULL; }
    s->events = i3_ipc_event_session_start_full(socket_path, event_received,
        event_error, event_state_changed, s);
    if (!s->events) { session_unref(s); return NULL; }
    if (s->state_callback)
        s->state_callback(I3_WORKSPACE_SESSION_SYNCING, s->user_data);
    return s;
}

void i3_workspace_session_stop(struct i3_workspace_session *s)
{
    if (!s || !g_atomic_int_compare_and_exchange(&s->stopped, FALSE, TRUE)) return;
    source_clear(&s->retry_source);
    source_clear(&s->snapshot_source);
    if (s->control_cancel) g_cancellable_cancel(s->control_cancel);
    close_control(s);
    if (s->events) i3_ipc_event_session_stop(s->events);
}

void i3_workspace_session_free(struct i3_workspace_session *s)
{
    if (!s) return;
    i3_workspace_session_stop(s);
    if (s->events) {
        i3_ipc_event_session_free(s->events);
        s->events = NULL;
    }
    session_unref(s);
}
