#include "i3_session.h"

#include <string.h>

#define SNAPSHOT_COALESCE_MS 50U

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
