#include <gtk/gtk.h>

#include "i3_session.h"

struct app_state {
    GtkWindow *window;
    GtkWidget *status;
    GtkWidget *workspace_list;
    struct i3_workspace_session *session;
    gboolean closed;
};

struct focus_context {
    GtkWindow *window;
    gchar *workspace_name;
};

static void set_status(struct app_state *state, const gchar *message)
{
    gtk_label_set_text(GTK_LABEL(state->status), message);
}

static void clear_workspace_list(struct app_state *state)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(state->workspace_list)) != NULL)
        gtk_list_box_remove(GTK_LIST_BOX(state->workspace_list), child);
}

static void snapshot_received(const struct i3_tree_node *tree,
                             const GPtrArray *workspaces, gpointer user_data)
{
    (void)tree;
    struct app_state *state = user_data;
    if (state->closed) return;
    clear_workspace_list(state);
    for (guint i = 0; i < workspaces->len; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index((GPtrArray *)workspaces, i);
        gchar *text = g_strdup_printf("%s%s%s%s", workspace->focused ? "●  " : "○  ",
            workspace->name ? workspace->name : "(unnamed)",
            workspace->output && workspace->output[0] ? "    ·    " : "",
            workspace->output && workspace->output[0] ? workspace->output : "");
        GtkWidget *label = gtk_label_new(text ? text : "Workspace");
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_widget_set_margin_start(label, 12);
        gtk_widget_set_margin_end(label, 12);
        gtk_widget_set_margin_top(label, 8);
        gtk_widget_set_margin_bottom(label, 8);
        gtk_list_box_append(GTK_LIST_BOX(state->workspace_list), label);
        GtkWidget *row = gtk_widget_get_parent(label);
        if (workspace->name && row)
            g_object_set_data_full(G_OBJECT(row), "workspace-name",
                                   g_strdup(workspace->name), g_free);
        if (workspace->focused && row)
            gtk_list_box_select_row(GTK_LIST_BOX(state->workspace_list),
                                    GTK_LIST_BOX_ROW(row));
        g_free(text);
    }
    if (workspaces->len == 0) {
        GtkWidget *empty = gtk_label_new("i3 has no workspaces to display.");
        gtk_widget_set_margin_top(empty, 16);
        gtk_list_box_append(GTK_LIST_BOX(state->workspace_list), empty);
    }
    set_status(state, "Connected to i3 · workspace data is current");
}

static void session_state_changed(enum i3_workspace_session_state session_state,
                                  gpointer user_data)
{
    struct app_state *state = user_data;
    if (state->closed) return;
    if (session_state == I3_WORKSPACE_SESSION_OFFLINE) {
        clear_workspace_list(state);
        set_status(state, "i3 disconnected · waiting to reconnect");
    } else if (session_state == I3_WORKSPACE_SESSION_SYNCING) {
        set_status(state, "Synchronizing workspaces with i3…");
    }
}

static void session_error(const GError *error, gpointer user_data)
{
    struct app_state *state = user_data;
    if (!state->closed)
        set_status(state, error ? error->message : "i3 session error");
}

static void workspace_focus_done(gboolean success, const GError *error,
                                 gpointer user_data)
{
    struct focus_context *context = user_data;
    struct app_state *state = g_object_get_data(G_OBJECT(context->window),
                                                "macoverview-state");
    if (state && !state->closed) {
        if (success) {
            gchar *message = g_strdup_printf("Switched to %s",
                                              context->workspace_name);
            set_status(state, message ? message : "Workspace switched");
            g_free(message);
        } else {
            set_status(state, error ? error->message :
                       "i3 rejected the workspace change");
        }
    }
    g_free(context->workspace_name);
    g_object_unref(context->window);
    g_free(context);
}

static void workspace_row_activated(GtkListBox *list, GtkListBoxRow *row,
                                    gpointer user_data)
{
    (void)list;
    struct app_state *state = user_data;
    const gchar *name = g_object_get_data(G_OBJECT(row), "workspace-name");
    if (!name || !state->session) return;
    struct focus_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        set_status(state, "Not enough memory to request workspace focus.");
        return;
    }
    context->window = g_object_ref(state->window);
    context->workspace_name = g_strdup(name);
    if (!context->workspace_name) {
        g_object_unref(context->window);
        g_free(context);
        set_status(state, "Not enough memory to copy workspace name.");
        return;
    }
    gchar *message = g_strdup_printf("Switching to %s…", name);
    set_status(state, message ? message : "Switching workspace…");
    g_free(message);
    i3_workspace_session_focus_async(state->session, context->workspace_name,
                                     workspace_focus_done, context);
}

static void socket_path_ready(GObject *source, GAsyncResult *result,
                              gpointer user_data)
{
    GtkWindow *window = GTK_WINDOW(user_data);
    struct app_state *state = g_object_get_data(G_OBJECT(window), "macoverview-state");
    GError *error = NULL;
    gchar *stdout_text = NULL;
    gchar *stderr_text = NULL;
    GSubprocess *process = G_SUBPROCESS(source);
    gboolean ok = g_subprocess_communicate_utf8_finish(process, result,
        &stdout_text, &stderr_text, &error);
    if (!state || state->closed) goto done;
    if (!ok || !g_subprocess_get_successful(process) || !stdout_text) {
        set_status(state, error ? error->message :
            (stderr_text && stderr_text[0] ? stderr_text : "Could not discover the i3 IPC socket."));
        goto done;
    }
    gchar *path = g_strstrip(stdout_text);
    state->session = i3_workspace_session_start(path, snapshot_received,
        session_error, session_state_changed, state);
    if (!state->session)
        set_status(state, "Could not start the i3 workspace session.");
done:
    g_clear_error(&error);
    g_free(stdout_text);
    g_free(stderr_text);
    g_object_unref(window);
}

static void discover_i3_socket(GtkWindow *window)
{
    struct app_state *state = g_object_get_data(G_OBJECT(window), "macoverview-state");
    GError *error = NULL;
    GSubprocess *process = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE |
        G_SUBPROCESS_FLAGS_STDERR_PIPE, &error, "i3", "--get-socketpath", NULL);
    if (!process) {
        set_status(state, error ? error->message : "Could not start i3 socket discovery.");
        g_clear_error(&error);
        return;
    }
    set_status(state, "Discovering the i3 IPC socket…");
    g_subprocess_communicate_utf8_async(process, NULL, NULL, socket_path_ready,
                                        g_object_ref(window));
    g_object_unref(process);
}

static gboolean close_requested(GtkWindow *window, gpointer user_data)
{
    (void)window;
    struct app_state *state = user_data;
    state->closed = TRUE;
    if (state->session) {
        i3_workspace_session_free(state->session);
        state->session = NULL;
    }
    return FALSE;
}

static void activate(GtkApplication *application, gpointer user_data)
{
    (void)user_data;
    GtkWidget *window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(window), "MacOverview");
    gtk_window_set_default_size(GTK_WINDOW(window), 680, 520);

    struct app_state *state = g_new0(struct app_state, 1);
    state->window = GTK_WINDOW(window);
    g_object_set_data_full(G_OBJECT(window), "macoverview-state", state, g_free);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_window_set_child(GTK_WINDOW(window), box);

    GtkWidget *heading = gtk_label_new("Workspaces");
    gtk_widget_add_css_class(heading, "title-1");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_box_append(GTK_BOX(box), heading);

    state->status = gtk_label_new("Starting MacOverview…");
    gtk_label_set_xalign(GTK_LABEL(state->status), 0.0f);
    gtk_widget_add_css_class(state->status, "dim-label");
    gtk_box_append(GTK_BOX(box), state->status);

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroller, TRUE);
    gtk_box_append(GTK_BOX(box), scroller);
    state->workspace_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(state->workspace_list), GTK_SELECTION_SINGLE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), state->workspace_list);
    g_signal_connect(state->workspace_list, "row-activated",
                     G_CALLBACK(workspace_row_activated), state);
    g_signal_connect(window, "close-request", G_CALLBACK(close_requested), state);

    gtk_window_present(GTK_WINDOW(window));
    discover_i3_socket(GTK_WINDOW(window));
}

int main(int argc, char **argv)
{
    GtkApplication *application = gtk_application_new(
        "org.maccontrol.MacOverview", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
