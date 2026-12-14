#include "i3_session.h"

#include <glib/gstdio.h>
#include <string.h>
#include <sys/un.h>

struct fixture {
    GSocketListener *listener;
    GMutex lock;
    GCond snapshot_ready;
    guint observed_snapshots;
    gchar *path;
    GError *server_error;
};

struct client_result {
    GMainLoop *loop;
    struct fixture *fixture;
    struct i3_workspace_session *session;
    guint snapshots;
    guint online;
    guint offline;
    guint reported_errors;
    guint focus_successes;
    guint focus_rejections;
    guint move_successes;
    guint invalid_moves;
    guint created_workspaces;
    guint renamed_workspaces;
    guint focused_nodes;
    guint floated_nodes;
    guint tiled_nodes;
    guint rejected_node_ids;
    guint rejected_workspace_names;
    guint timeout_source;
    GError *error;
};

static gboolean read_request(GIOStream *stream, guint32 *type, GError **error)
{
    guint8 header[I3_IPC_HEADER_SIZE];
    gsize n = 0;
    if (!g_input_stream_read_all(g_io_stream_get_input_stream(stream), header,
            sizeof(header), &n, NULL, error) || n != sizeof(header)) return FALSE;
    guint32 length = 0;
    if (i3_ipc_decode_header(header, sizeof(header), type, &length) != 1) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "invalid coordinator test request");
        return FALSE;
    }
    if (length > 65536U) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "oversized coordinator test request");
        return FALSE;
    }
    guint8 *payload = g_malloc(length ? length : 1U);
    gboolean ok = g_input_stream_read_all(g_io_stream_get_input_stream(stream),
        payload, length, &n, NULL, error) && n == length;
    g_free(payload);
    return ok;
}

static gboolean write_reply(GIOStream *stream, guint32 type, const gchar *json,
                            GError **error)
{
    GBytes *frame = i3_ipc_encode_request(type, (const guint8 *)json,
                                           strlen(json));
    if (!frame) return FALSE;
    gsize length = 0;
    gconstpointer bytes = g_bytes_get_data(frame, &length);
    gsize written = 0;
    gboolean ok = g_output_stream_write_all(g_io_stream_get_output_stream(stream),
        bytes, length, &written, NULL, error) && written == length;
    g_bytes_unref(frame);
    return ok;
}

static gboolean write_event(GIOStream *stream, guint32 type, const gchar *json,
                            GError **error)
{
    GBytes *frame = i3_ipc_encode_request(I3_IPC_EVENT_MASK | type,
        (const guint8 *)json, strlen(json));
    if (!frame) return FALSE;
    gsize length = 0;
    gconstpointer bytes = g_bytes_get_data(frame, &length);
    gsize written = 0;
    gboolean ok = g_output_stream_write_all(g_io_stream_get_output_stream(stream),
        bytes, length, &written, NULL, error) && written == length;
    g_bytes_unref(frame);
    return ok;
}

static gboolean read_command_payload(GIOStream *stream, const gchar *expected,
                                     GError **error)
{
    guint8 header[I3_IPC_HEADER_SIZE];
    gsize n = 0;
    guint32 type = 0, length = 0;
    if (!g_input_stream_read_all(g_io_stream_get_input_stream(stream), header,
            sizeof(header), &n, NULL, error) || n != sizeof(header) ||
        i3_ipc_decode_header(header, sizeof(header), &type, &length) != 1 ||
        type != I3_IPC_RUN_COMMAND || length != strlen(expected)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "unexpected i3 focus command frame");
        return FALSE;
    }
    gchar *actual = g_malloc((gsize)length + 1U);
    if (!g_input_stream_read_all(g_io_stream_get_input_stream(stream), actual,
            length, &n, NULL, error) || n != length ||
        memcmp(actual, expected, length) != 0) {
        g_free(actual);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "workspace name was not safely quoted");
        return FALSE;
    }
    g_free(actual);
    return TRUE;
}

static gpointer fixture_server(gpointer data)
{
    struct fixture *fixture = data;
    GError *error = NULL;
    GSocketConnection *events = g_socket_listener_accept(fixture->listener,
        NULL, NULL, &error);
    GSocketConnection *control = NULL;
    guint32 type = 0;
    if (!events || !read_request(G_IO_STREAM(events), &type, &error) || type != I3_IPC_SUBSCRIBE ||
        !write_reply(G_IO_STREAM(events), I3_IPC_SUBSCRIBE, "{\"success\":true}", &error))
        goto done;
    control = g_socket_listener_accept(fixture->listener, NULL, NULL, &error);
    if (!control || !read_request(G_IO_STREAM(control), &type, &error) || type != I3_IPC_GET_TREE ||
        !write_reply(G_IO_STREAM(control), I3_IPC_GET_TREE,
          "{\"id\":1,\"type\":\"root\",\"nodes\":[],\"floating_nodes\":[]}", &error) ||
        !read_request(G_IO_STREAM(control), &type, &error) || type != I3_IPC_GET_WORKSPACES ||
        !write_reply(G_IO_STREAM(control), I3_IPC_GET_WORKSPACES, "[]", &error)) {
        g_clear_object(&control);
        goto done;
    }
    g_mutex_lock(&fixture->lock);
    while (fixture->observed_snapshots < 1U)
        g_cond_wait(&fixture->snapshot_ready, &fixture->lock);
    g_mutex_unlock(&fixture->lock);
    if (!write_event(G_IO_STREAM(events), 0, "{\"change\":\"focus\"}", &error) ||
        !read_request(G_IO_STREAM(control), &type, &error) || type != I3_IPC_GET_TREE ||
        !write_reply(G_IO_STREAM(control), I3_IPC_GET_TREE,
          "{\"id\":2,\"type\":\"root\",\"nodes\":[],\"floating_nodes\":[]}", &error) ||
        !read_request(G_IO_STREAM(control), &type, &error) || type != I3_IPC_GET_WORKSPACES ||
        !write_reply(G_IO_STREAM(control), I3_IPC_GET_WORKSPACES, "[]", &error)) {
        g_clear_object(&control);
        goto done;
    }
    g_mutex_lock(&fixture->lock);
    while (fixture->observed_snapshots < 2U)
        g_cond_wait(&fixture->snapshot_ready, &fixture->lock);
    g_mutex_unlock(&fixture->lock);
    g_io_stream_close(G_IO_STREAM(control), NULL, NULL);
    g_object_unref(control);
    control = NULL;
    g_io_stream_close(G_IO_STREAM(events), NULL, NULL);
    g_object_unref(events);
    events = NULL;
    events = g_socket_listener_accept(fixture->listener, NULL, NULL, &error);
    if (!events || !read_request(G_IO_STREAM(events), &type, &error) || type != I3_IPC_SUBSCRIBE ||
        !write_reply(G_IO_STREAM(events), I3_IPC_SUBSCRIBE, "{\"success\":true}", &error))
        goto done;
    control = g_socket_listener_accept(fixture->listener, NULL, NULL, &error);
    if (!control || !read_request(G_IO_STREAM(control), &type, &error) || type != I3_IPC_GET_TREE ||
        !write_reply(G_IO_STREAM(control), I3_IPC_GET_TREE,
          "{\"id\":3,\"type\":\"root\",\"nodes\":[],\"floating_nodes\":[]}", &error) ||
        !read_request(G_IO_STREAM(control), &type, &error) || type != I3_IPC_GET_WORKSPACES ||
        !write_reply(G_IO_STREAM(control), I3_IPC_GET_WORKSPACES, "[]", &error))
        goto done;
    if (!read_command_payload(G_IO_STREAM(control),
            "workspace \"desk\\\"; mode resize; #\"", &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":true}]", &error))
        goto done;
    if (!read_command_payload(G_IO_STREAM(control), "workspace \"blocked\"", &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":false,\"error\":\"synthetic rejection\"}]", &error))
        goto done;
    if (!read_command_payload(G_IO_STREAM(control),
            "[con_id=\"42\"] move container to workspace \"target; reload\\\"\"",
            &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":true}]", &error))
        goto done;
    if (!read_command_payload(G_IO_STREAM(control),
            "workspace \"new desk; mode resize; #\"", &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":true}]", &error) ||
        !read_command_payload(G_IO_STREAM(control),
            "rename workspace to \"renamed\\\"; reload\"", &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":true}]", &error) ||
        !read_command_payload(G_IO_STREAM(control),
            "[con_id=\"73\"] focus", &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":true}]", &error) ||
        !read_command_payload(G_IO_STREAM(control),
            "[con_id=\"74\"] floating enable", &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":true}]", &error) ||
        !read_command_payload(G_IO_STREAM(control),
            "[con_id=\"74\"] floating disable", &error) ||
        !write_reply(G_IO_STREAM(control), I3_IPC_RUN_COMMAND,
                     "[{\"success\":true}]", &error))
        goto done;
    g_mutex_lock(&fixture->lock);
    while (fixture->observed_snapshots < 3U)
        g_cond_wait(&fixture->snapshot_ready, &fixture->lock);
    g_mutex_unlock(&fixture->lock);
    g_io_stream_close(G_IO_STREAM(control), NULL, NULL);
    g_object_unref(control);
    control = NULL;
    guint8 byte;
    g_input_stream_read(g_io_stream_get_input_stream(G_IO_STREAM(events)), &byte, 1, NULL, NULL);
done:
    if (control) {
        g_io_stream_close(G_IO_STREAM(control), NULL, NULL);
        g_object_unref(control);
    }
    if (events) {
        g_io_stream_close(G_IO_STREAM(events), NULL, NULL);
        g_object_unref(events);
    }
    if (error) {
        g_mutex_lock(&fixture->lock);
        fixture->server_error = error;
        g_mutex_unlock(&fixture->lock);
    }
    return NULL;
}

static void focus_completed(gboolean success, const GError *error, gpointer data);
static void focus_rejected(gboolean success, const GError *error, gpointer data);
static void move_completed(gboolean success, const GError *error, gpointer data);
static void invalid_move_completed(gboolean success, const GError *error, gpointer data);
static void create_completed(gboolean success, const GError *error, gpointer data);
static void rename_completed(gboolean success, const GError *error, gpointer data);
static void invalid_workspace_name(gboolean success, const GError *error,
                                   gpointer data);
static void focused_node(gboolean success, const GError *error, gpointer data);
static void invalid_node(gboolean success, const GError *error, gpointer data);

static void snapshot_received(const struct i3_tree_node *tree,
                             const GPtrArray *workspaces, gpointer data)
{
    struct client_result *result = data;
    g_assert_cmpint(tree->id, ==, (gint64)result->snapshots + 1);
    g_assert_cmpuint(workspaces->len, ==, 0);
    result->snapshots++;
    g_mutex_lock(&result->fixture->lock);
    result->fixture->observed_snapshots++;
    g_cond_broadcast(&result->fixture->snapshot_ready);
    g_mutex_unlock(&result->fixture->lock);
    if (result->snapshots == 3U)
        i3_workspace_session_focus_async(result->session,
            "desk\"; mode resize; #", focus_completed, result);
}

static void focus_completed(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (success) {
        result->focus_successes++;
        i3_workspace_session_focus_async(result->session, "blocked",
                                         focus_rejected, result);
        return;
    }
    if (!result->error)
        result->error = error ? g_error_copy(error) :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                "focus command failed without an error");
    g_main_loop_quit(result->loop);
}

static void focus_rejected(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success && error && error->code == G_IO_ERROR_FAILED) {
        result->focus_rejections++;
        i3_workspace_session_move_node_async(result->session, 42,
            "target; reload\"", move_completed, result);
        return;
    } else if (!result->error)
        result->error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                            "i3 rejection was not surfaced");
    g_main_loop_quit(result->loop);
}

static void move_completed(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success && !result->error)
        result->error = error ? g_error_copy(error) :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                "move command failed without an error");
    if (success) {
        result->move_successes++;
        i3_workspace_session_move_node_async(result->session, 0, "target",
            invalid_move_completed, result);
        return;
    }
    g_main_loop_quit(result->loop);
}

static void invalid_move_completed(gboolean success, const GError *error,
                                   gpointer data)
{
    struct client_result *result = data;
    if (!success && error && error->code == G_IO_ERROR_INVALID_ARGUMENT)
        result->invalid_moves++;
    else if (!result->error)
        result->error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                            "invalid container ID was not rejected");
    if (!result->error)
        i3_workspace_session_create_async(result->session,
            "new desk; mode resize; #", create_completed, result);
    else g_main_loop_quit(result->loop);
}

static void create_completed(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success) {
        result->error = error ? g_error_copy(error) :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                "workspace creation failed");
        g_main_loop_quit(result->loop);
        return;
    }
    result->created_workspaces++;
    i3_workspace_session_rename_current_async(result->session,
        "renamed\"; reload", rename_completed, result);
}

static void rename_completed(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success) {
        result->error = error ? g_error_copy(error) :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                "workspace rename failed");
        g_main_loop_quit(result->loop);
        return;
    }
    result->renamed_workspaces++;
    i3_workspace_session_focus_node_async(result->session, 73,
                                           focused_node, result);
}

static void tiled_done(gboolean success, const GError *error, gpointer data);

static void floating_done(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success) {
        result->error = error ? g_error_copy(error) :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                "i3 float request failed");
        g_main_loop_quit(result->loop);
        return;
    }
    result->floated_nodes++;
    i3_workspace_session_tile_node_async(result->session, 74,
                                          tiled_done, result);
}

static void tiled_done(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success) {
        result->error = error ? g_error_copy(error) :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                "i3 tile request failed");
        g_main_loop_quit(result->loop);
        return;
    }
    result->tiled_nodes++;
    i3_workspace_session_focus_node_async(result->session, 0,
                                           invalid_node, result);
}

static void focused_node(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success) {
        result->error = error ? g_error_copy(error) :
            g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
                                "node focus failed");
        g_main_loop_quit(result->loop);
        return;
    }
    result->focused_nodes++;
    i3_workspace_session_float_node_async(result->session, 74,
                                           floating_done, result);
}

static void invalid_node(gboolean success, const GError *error, gpointer data)
{
    struct client_result *result = data;
    if (!success && error && error->code == G_IO_ERROR_INVALID_ARGUMENT)
        result->rejected_node_ids++;
    else {
        result->error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
            "node focus accepted an invalid container ID");
        g_main_loop_quit(result->loop);
        return;
    }
    i3_workspace_session_create_async(result->session, "bad\nname",
                                       invalid_workspace_name, result);
}

static void invalid_workspace_name(gboolean success, const GError *error,
                                   gpointer data)
{
    struct client_result *result = data;
    if (!success && error && error->code == G_IO_ERROR_INVALID_ARGUMENT)
        result->rejected_workspace_names++;
    else
        result->error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED,
            "workspace command accepted a control character");
    g_main_loop_quit(result->loop);
}

static void session_state(enum i3_workspace_session_state state, gpointer data)
{
    struct client_result *result = data;
    if (state == I3_WORKSPACE_SESSION_ONLINE) result->online++;
    else if (state == I3_WORKSPACE_SESSION_OFFLINE) result->offline++;
}

static void client_error(const GError *error, gpointer data)
{
    struct client_result *result = data;
    (void)error;
    result->reported_errors++;
}

static gboolean timeout_client(gpointer data)
{
    struct client_result *result = data;
    result->timeout_source = 0;
    g_set_error_literal(&result->error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                        "coordinated snapshot timed out");
    g_main_loop_quit(result->loop);
    return G_SOURCE_REMOVE;
}

static void test_event_invalidation_and_reconnect_resync(void)
{
    struct fixture fixture = {0};
    g_mutex_init(&fixture.lock);
    g_cond_init(&fixture.snapshot_ready);
    GError *error = NULL;
    gchar *directory = g_dir_make_tmp("mac-overview-snapshot-XXXXXX", &error);
    g_assert_no_error(error);
    fixture.path = g_build_filename(directory, "i3.sock", NULL);
    fixture.listener = g_socket_listener_new();
    GSocketAddress *address = g_unix_socket_address_new(fixture.path);
    g_assert_true(g_socket_listener_add_address(fixture.listener, address,
        G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, &error));
    g_assert_no_error(error);
    GThread *server = g_thread_new("i3-fixture", fixture_server, &fixture);
    struct client_result result = {0};
    result.fixture = &fixture;
    result.loop = g_main_loop_new(NULL, FALSE);
    result.session = i3_workspace_session_start(fixture.path, snapshot_received,
        client_error, session_state, &result);
    g_assert_nonnull(result.session);
    result.timeout_source = g_timeout_add_seconds(5, timeout_client, &result);
    g_main_loop_run(result.loop);
    if (result.timeout_source) g_source_remove(result.timeout_source);
    i3_workspace_session_free(result.session);
    g_assert_no_error(result.error);
    g_thread_join(server);
    g_assert_no_error(fixture.server_error);
    g_assert_cmpuint(result.snapshots, ==, 3);
    g_assert_cmpuint(result.online, ==, 3);
    g_assert_cmpuint(result.offline, >=, 1);
    g_assert_cmpuint(result.reported_errors, >=, 1);
    g_assert_cmpuint(result.focus_successes, ==, 1);
    g_assert_cmpuint(result.focus_rejections, ==, 1);
    g_assert_cmpuint(result.move_successes, ==, 1);
    g_assert_cmpuint(result.invalid_moves, ==, 1);
    g_assert_cmpuint(result.created_workspaces, ==, 1);
    g_assert_cmpuint(result.renamed_workspaces, ==, 1);
    g_assert_cmpuint(result.focused_nodes, ==, 1);
    g_assert_cmpuint(result.floated_nodes, ==, 1);
    g_assert_cmpuint(result.tiled_nodes, ==, 1);
    g_assert_cmpuint(result.rejected_node_ids, ==, 1);
    g_assert_cmpuint(result.rejected_workspace_names, ==, 1);
    g_main_loop_unref(result.loop);
    g_object_unref(address);
    g_object_unref(fixture.listener);
    g_mutex_clear(&fixture.lock);
    g_cond_clear(&fixture.snapshot_ready);
    g_unlink(fixture.path);
    g_rmdir(directory);
    g_free(fixture.path);
    g_free(directory);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/i3-session/event-invalidation-reconnect-resync",
                    test_event_invalidation_and_reconnect_resync);
    return g_test_run();
}
