#include <gtk/gtk.h>

#include "i3_session.h"

struct app_state {
    GtkWindow *window;
    GtkWidget *status;
    GtkWidget *workspace_list;
    struct i3_workspace_session *session;
    struct i3_tree_node *tree;
    gboolean closed;
};

struct workspace_view {
    struct app_state *state;
    gchar *name;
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

static gchar *try_strdup(const gchar *text)
{
    if (!text) return NULL;
    gsize length = strlen(text) + 1U;
    gchar *copy = g_try_malloc(length);
    if (copy) memcpy(copy, text, length);
    return copy;
}

static struct i3_tree_node *clone_node(const struct i3_tree_node *source,
                                       guint depth)
{
    if (!source || depth > I3_TREE_MAX_DEPTH) return NULL;
    struct i3_tree_node *copy = g_try_malloc0(sizeof(*copy));
    if (!copy) return NULL;
    copy->id = source->id;
    copy->focused = source->focused;
    copy->visible = source->visible;
    copy->has_percent = source->has_percent;
    copy->percent = source->percent;
    copy->rect = source->rect;
    copy->type = try_strdup(source->type);
    copy->name = try_strdup(source->name);
    copy->layout = try_strdup(source->layout);
    copy->nodes = g_ptr_array_new_with_free_func((GDestroyNotify)i3_tree_node_free);
    copy->floating_nodes = g_ptr_array_new_with_free_func((GDestroyNotify)i3_tree_node_free);
    if ((source->type && !copy->type) || (source->name && !copy->name) ||
        (source->layout && !copy->layout) || !copy->nodes ||
        !copy->floating_nodes) goto fail;
    GPtrArray *source_arrays[] = {source->nodes, source->floating_nodes};
    GPtrArray *copy_arrays[] = {copy->nodes, copy->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(source_arrays); a++) {
        GPtrArray *array = source_arrays[a];
        if (!array) continue;
        for (guint i = 0; i < array->len; i++) {
            struct i3_tree_node *child = clone_node(g_ptr_array_index(array, i),
                                                     depth + 1U);
            if (!child) goto fail;
            g_ptr_array_add(copy_arrays[a], child);
        }
    }
    return copy;
fail:
    i3_tree_node_free(copy);
    return NULL;
}

static struct i3_tree_node *find_workspace(struct i3_tree_node *node,
                                           const gchar *name, guint depth)
{
    if (!node || depth > I3_TREE_MAX_DEPTH) return NULL;
    if (g_strcmp0(node->type, "workspace") == 0 &&
        g_strcmp0(node->name, name) == 0) return node;
    GPtrArray *arrays[] = {node->nodes, node->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(arrays); a++) {
        GPtrArray *array = arrays[a];
        for (guint i = 0; array && i < array->len; i++) {
            struct i3_tree_node *found = find_workspace(
                g_ptr_array_index(array, i), name, depth + 1U);
            if (found) return found;
        }
    }
    return NULL;
}

struct draw_area { gdouble x, y, width, height; };

static struct draw_area node_area(const struct i3_tree_node *node,
                                  const struct i3_tree_node *workspace,
                                  struct draw_area fallback)
{
    if (!node->rect.valid || !workspace->rect.valid ||
        workspace->rect.width <= 0 || workspace->rect.height <= 0)
        return fallback;
    gdouble sx = fallback.width / (gdouble)workspace->rect.width;
    gdouble sy = fallback.height / (gdouble)workspace->rect.height;
    return (struct draw_area){
        fallback.x + ((gdouble)node->rect.x - (gdouble)workspace->rect.x) * sx,
        fallback.y + ((gdouble)node->rect.y - (gdouble)workspace->rect.y) * sy,
        (gdouble)node->rect.width * sx,
        (gdouble)node->rect.height * sy
    };
}

static void draw_node(cairo_t *cr, const struct i3_tree_node *node,
                      const struct i3_tree_node *workspace,
                      struct draw_area fallback, guint depth, guint *count,
                      gdouble foreground)
{
    if (!node || depth > I3_TREE_MAX_DEPTH || ++*count > 1000U) return;
    struct draw_area area = node == workspace ? fallback :
        node_area(node, workspace, fallback);
    if (node->nodes && node->nodes->len) {
        for (guint i = 0; i < node->nodes->len; i++) {
            struct i3_tree_node *child = g_ptr_array_index(node->nodes, i);
            struct draw_area slot = area;
            if (!child->rect.valid) {
                gboolean vertical = g_strcmp0(node->layout, "splitv") == 0 ||
                    g_strcmp0(node->layout, "stacked") == 0 ||
                    g_strcmp0(node->layout, "tabbed") == 0;
                if (vertical) {
                    slot.height = area.height / node->nodes->len;
                    slot.y += slot.height * i;
                } else {
                    slot.width = area.width / node->nodes->len;
                    slot.x += slot.width * i;
                }
            }
            draw_node(cr, child, workspace, slot, depth + 1U, count, foreground);
        }
    }
    if (node->floating_nodes) {
        for (guint i = 0; i < node->floating_nodes->len; i++) {
            struct i3_tree_node *child = g_ptr_array_index(node->floating_nodes, i);
            draw_node(cr, child, workspace, area, depth + 1U, count, foreground);
        }
    }
    gboolean leaf = (!node->nodes || node->nodes->len == 0) &&
                    (!node->floating_nodes || node->floating_nodes->len == 0);
    if (!leaf || area.width < 2 || area.height < 2) return;
    gdouble inset = 2.0;
    cairo_rectangle(cr, area.x + inset, area.y + inset,
                    area.width - inset * 2, area.height - inset * 2);
    if (foreground > 0.5) cairo_set_source_rgb(cr, 0.28, 0.32, 0.38);
    else cairo_set_source_rgb(cr, 0.87, 0.89, 0.92);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, node->focused ? 3.0 : 1.0);
    if (node->focused) cairo_set_source_rgb(cr, 0.20, 0.48, 0.88);
    else if (foreground > 0.5) cairo_set_source_rgb(cr, 0.64, 0.68, 0.74);
    else cairo_set_source_rgb(cr, 0.42, 0.47, 0.54);
    cairo_stroke(cr);
    if (node->name && area.width > 24 && area.height > 14) {
        cairo_save(cr);
        cairo_rectangle(cr, area.x + 6, area.y + 3,
                        MAX(0.0, area.width - 12), MAX(0.0, area.height - 6));
        cairo_clip(cr);
        cairo_set_source_rgb(cr, foreground > 0.5 ? 1.0 : 0.12,
                             foreground > 0.5 ? 1.0 : 0.14,
                             foreground > 0.5 ? 1.0 : 0.18);
        cairo_move_to(cr, area.x + 7, area.y + 17);
        cairo_show_text(cr, node->name);
        cairo_restore(cr);
    }
}

static void draw_workspace(GtkDrawingArea *drawing, cairo_t *cr, int width,
                           int height, gpointer user_data)
{
    (void)drawing;
    struct workspace_view *view = user_data;
    GdkRGBA text_color;
    gtk_widget_get_color(GTK_WIDGET(drawing), &text_color);
    gdouble foreground = (text_color.red + text_color.green + text_color.blue) / 3.0;
    if (foreground > 0.5) cairo_set_source_rgb(cr, 0.16, 0.18, 0.22);
    else cairo_set_source_rgb(cr, 0.95, 0.96, 0.97);
    cairo_paint(cr);
    struct i3_tree_node *workspace = find_workspace(view->state->tree,
                                                     view->name, 0);
    if (!workspace) {
        cairo_set_source_rgb(cr, foreground, foreground, foreground);
        cairo_move_to(cr, 12, 24);
        cairo_show_text(cr, "Layout unavailable");
        return;
    }
    struct draw_area area = {8, 8, MAX(1, width - 16), MAX(1, height - 16)};
    guint count = 0;
    draw_node(cr, workspace, workspace, area, 0, &count, foreground);
    if (count > 1000U) {
        cairo_set_source_rgb(cr, foreground, foreground, foreground);
        cairo_move_to(cr, 12, height - 8);
        cairo_show_text(cr, "Layout truncated for display");
    }
}

static void workspace_view_free(gpointer data)
{
    struct workspace_view *view = data;
    if (!view) return;
    g_free(view->name);
    g_free(view);
}

static void app_state_free(gpointer data)
{
    struct app_state *state = data;
    if (!state) return;
    i3_tree_node_free(state->tree);
    g_free(state);
}

static void snapshot_received(const struct i3_tree_node *tree,
                             const GPtrArray *workspaces, gpointer user_data)
{
    struct app_state *state = user_data;
    if (state->closed) return;
    struct i3_tree_node *new_tree = clone_node(tree, 0);
    if (!new_tree) {
        set_status(state, "Not enough memory to retain the i3 layout.");
        return;
    }
    i3_tree_node_free(state->tree);
    state->tree = new_tree;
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
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_box_append(GTK_BOX(card), label);
        GtkWidget *layout = gtk_drawing_area_new();
        gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(layout), 420);
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(layout), 210);
        struct workspace_view *view = g_try_malloc0(sizeof(*view));
        if (view) {
            view->state = state;
            view->name = try_strdup(workspace->name);
            if (view->name) {
                gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(layout),
                    draw_workspace, view, workspace_view_free);
            } else {
                g_free(view);
            }
        }
        gtk_box_append(GTK_BOX(card), layout);
        gtk_list_box_append(GTK_LIST_BOX(state->workspace_list), card);
        GtkWidget *row = gtk_widget_get_parent(card);
        if (workspace->name && row)
            g_object_set_data_full(G_OBJECT(row), "workspace-name",
                                   g_strdup(workspace->name), g_free);
        if (row) g_object_set_data(G_OBJECT(row), "workspace-focused",
                                   GINT_TO_POINTER(workspace->focused));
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

static void workspace_row_selected(GtkListBox *list, GtkListBoxRow *row,
                                   gpointer user_data)
{
    (void)list;
    struct app_state *state = user_data;
    if (!row || GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row),
                                                  "workspace-focused"))) return;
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
    g_object_set_data_full(G_OBJECT(window), "macoverview-state", state,
                           app_state_free);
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
    g_signal_connect(state->workspace_list, "row-selected",
                     G_CALLBACK(workspace_row_selected), state);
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
