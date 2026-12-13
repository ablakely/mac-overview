#include <gtk/gtk.h>

#include "i3_layout.h"
#include "i3_search.h"
#include "i3_session.h"

struct app_state {
    GtkWindow *window;
    GtkWidget *status;
    GtkWidget *workspace_list;
    GtkWidget *move_target;
    GtkWidget *workspace_name;
    GtkWidget *search_entry;
    struct i3_workspace_session *session;
    struct i3_tree_node *tree;
    gboolean closed;
    gboolean close_pending;
};

struct workspace_view {
    struct app_state *state;
    gchar *name;
};

struct move_context {
    GtkWindow *window;
    gchar *target_name;
    gboolean close_on_success;
};

struct node_focus_data {
    gint64 node_id;
    gchar *name;
};

struct focus_context {
    GtkWindow *window;
    gchar *workspace_name;
};

static void move_done(gboolean success, const GError *error, gpointer user_data);
static void workspace_action_done(gboolean success, const GError *error,
                                  gpointer user_data);
static void node_focus_done(gboolean success, const GError *error,
                            gpointer user_data);
static void move_window_clicked(GtkButton *button, gpointer user_data);

static gboolean window_key_pressed(GtkEventControllerKey *controller,
                                   guint keyval, guint keycode,
                                   GdkModifierType modifiers,
                                   gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)modifiers;
    struct app_state *state = user_data;
    if (keyval != GDK_KEY_Escape) return FALSE;
    if (state && !state->closed) gtk_window_close(state->window);
    return TRUE;
}

static void set_status(struct app_state *state, const gchar *message)
{
    gtk_label_set_text(GTK_LABEL(state->status), message);
}

static gboolean close_overview_idle(gpointer user_data)
{
    gtk_window_close(GTK_WINDOW(user_data));
    return G_SOURCE_REMOVE;
}

static void close_overview_after_reply(GtkWindow *window)
{
    struct app_state *state = g_object_get_data(G_OBJECT(window),
                                                "macoverview-state");
    if (!state || state->closed || state->close_pending) return;
    state->close_pending = TRUE;
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, close_overview_idle,
                    g_object_ref(window), g_object_unref);
}

static void clear_workspace_list(struct app_state *state)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(state->workspace_list)) != NULL)
        gtk_list_box_remove(GTK_LIST_BOX(state->workspace_list), child);
}

static gboolean workspace_row_filter(GtkListBoxRow *row, gpointer user_data)
{
    struct app_state *state = user_data;
    const gchar *text = g_object_get_data(G_OBJECT(row), "workspace-search-text");
    const gchar *query = gtk_editable_get_text(GTK_EDITABLE(state->search_entry));
    return text && i3_search_text_matches(text, query);
}

static void search_changed(GtkEditable *editable, gpointer user_data)
{
    (void)editable;
    struct app_state *state = user_data;
    gtk_list_box_invalidate_filter(GTK_LIST_BOX(state->workspace_list));
}

static gchar *try_strdup(const gchar *text)
{
    if (!text) return NULL;
    gsize length = strlen(text) + 1U;
    gchar *copy = g_try_malloc(length);
    if (copy) memcpy(copy, text, length);
    return copy;
}

static gchar *display_name(const gchar *text)
{
    if (!text || !g_utf8_validate(text, -1, NULL)) return try_strdup("window");
    glong characters = g_utf8_strlen(text, -1);
    if (characters <= 96) return try_strdup(text);
    const gchar *end = g_utf8_offset_to_pointer(text, 96);
    gchar *prefix = g_strndup(text, (gsize)(end - text));
    if (!prefix) return NULL;
    gchar *result = g_strconcat(prefix, "…", NULL);
    g_free(prefix);
    return result;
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

static const gchar *find_node_workspace(const struct i3_tree_node *node,
                                        gint64 node_id,
                                        const gchar *workspace_name,
                                        guint depth)
{
    if (!node || depth > I3_TREE_MAX_DEPTH) return NULL;
    if (g_strcmp0(node->type, "workspace") == 0)
        workspace_name = node->name;
    if (node->id == node_id && g_strcmp0(node->type, "con") == 0)
        return workspace_name;
    GPtrArray *arrays[] = {(GPtrArray *)node->nodes,
                           (GPtrArray *)node->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(arrays); a++) {
        for (guint i = 0; arrays[a] && i < arrays[a]->len; i++) {
            const gchar *found = find_node_workspace(
                g_ptr_array_index(arrays[a], i), node_id, workspace_name,
                depth + 1U);
            if (found) return found;
        }
    }
    return NULL;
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
    GError *error = NULL;
    struct i3_layout *layout = i3_layout_build(workspace,
        I3_LAYOUT_MAX_CELLS, &error);
    if (!layout) {
        cairo_set_source_rgb(cr, foreground, foreground, foreground);
        cairo_move_to(cr, 12, 24);
        cairo_show_text(cr, error ? error->message : "Layout unavailable");
        g_clear_error(&error);
        return;
    }
    gdouble x_scale = MAX(1, width - 16) / 1.0;
    gdouble y_scale = MAX(1, height - 16) / 1.0;
    for (guint i = 0; i < layout->cells->len; i++) {
        const struct i3_layout_cell *cell = g_ptr_array_index(layout->cells, i);
        if (cell->width <= 0 || cell->height <= 0) continue;
        gdouble x = 8 + cell->x * x_scale;
        gdouble y = 8 + cell->y * y_scale;
        gdouble cell_width = cell->width * x_scale;
        gdouble cell_height = cell->height * y_scale;
        if (cell_width < 2 || cell_height < 2) continue;
        cairo_rectangle(cr, x + 2, y + 2, cell_width - 4, cell_height - 4);
        if (foreground > 0.5) cairo_set_source_rgb(cr, 0.28, 0.32, 0.38);
        else cairo_set_source_rgb(cr, 0.87, 0.89, 0.92);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, cell->focused ? 3.0 : 1.0);
        if (cell->focused) cairo_set_source_rgb(cr, 0.20, 0.48, 0.88);
        else if (foreground > 0.5) cairo_set_source_rgb(cr, 0.64, 0.68, 0.74);
        else cairo_set_source_rgb(cr, 0.42, 0.47, 0.54);
        cairo_stroke(cr);
        if (cell->name && cell_width > 24 && cell_height > 14) {
            cairo_save(cr);
            cairo_rectangle(cr, x + 6, y + 3, cell_width - 12,
                            cell_height - 6);
            cairo_clip(cr);
            cairo_set_source_rgb(cr, foreground > 0.5 ? 1.0 : 0.12,
                                 foreground > 0.5 ? 1.0 : 0.14,
                                 foreground > 0.5 ? 1.0 : 0.18);
            cairo_move_to(cr, x + 7, y + 17);
            cairo_show_text(cr, cell->name);
            cairo_restore(cr);
        }
    }
    if (layout->truncated) {
        cairo_set_source_rgb(cr, foreground, foreground, foreground);
        cairo_move_to(cr, 12, height - 8);
        cairo_show_text(cr, "Layout truncated for display");
    }
    i3_layout_free(layout);
}

static GdkContentProvider *drag_prepare(GtkDragSource *source, gdouble x,
                                       gdouble y, gpointer user_data)
{
    (void)source;
    struct workspace_view *view = user_data;
    struct i3_tree_node *workspace = find_workspace(view->state->tree,
                                                     view->name, 0);
    if (!workspace) return NULL;
    GtkWidget *widget = gtk_event_controller_get_widget(
        GTK_EVENT_CONTROLLER(source));
    GError *error = NULL;
    struct i3_layout *layout = i3_layout_build(workspace,
        I3_LAYOUT_MAX_CELLS, &error);
    g_clear_error(&error);
    if (!layout) return NULL;
    gint64 node_id = i3_layout_hit_test(layout, gtk_widget_get_width(widget),
        gtk_widget_get_height(widget), x, y);
    i3_layout_free(layout);
    if (node_id <= 0) return NULL;
    GValue value = G_VALUE_INIT;
    g_value_init(&value, G_TYPE_INT64);
    g_value_set_int64(&value, node_id);
    GdkContentProvider *provider = gdk_content_provider_new_for_value(&value);
    g_value_unset(&value);
    return provider;
}

static gboolean workspace_drop(GtkDropTarget *target, const GValue *value,
                               gdouble x, gdouble y, gpointer user_data)
{
    (void)target; (void)x; (void)y;
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(user_data);
    struct app_state *state = g_object_get_data(G_OBJECT(row),
                                                 "workspace-app-state");
    const gchar *name = g_object_get_data(G_OBJECT(row), "workspace-name");
    gint64 node_id = g_value_get_int64(value);
    if (!state || !state->session || !name || node_id <= 0) return FALSE;
    const gchar *source_name = find_node_workspace(state->tree, node_id, NULL, 0);
    if (!source_name) {
        set_status(state, "The dragged window is no longer in the i3 layout.");
        return FALSE;
    }
    if (g_strcmp0(name, source_name) == 0) {
        set_status(state, "Drop the window on a different workspace.");
        return FALSE;
    }
    struct move_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        set_status(state, "Not enough memory to request the move.");
        return FALSE;
    }
    context->window = g_object_ref(state->window);
    context->target_name = try_strdup(name);
    if (!context->target_name) {
        g_object_unref(context->window);
        g_free(context);
        set_status(state, "Not enough memory to copy destination name.");
        return FALSE;
    }
    i3_workspace_session_move_node_async(state->session, node_id,
        context->target_name, move_done, context);
    gchar *message = g_strdup_printf("Moving window to %s…", name);
    set_status(state, message ? message : "Moving window…");
    g_free(message);
    return TRUE;
}

static void node_focus_data_free(gpointer data)
{
    struct node_focus_data *focus = data;
    if (!focus) return;
    g_free(focus->name);
    g_free(focus);
}

static void focus_window_clicked(GtkButton *button, gpointer user_data)
{
    struct app_state *state = user_data;
    struct node_focus_data *focus = g_object_get_data(G_OBJECT(button),
                                                       "node-focus-data");
    if (!state || !focus || !state->session) return;
    struct move_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        set_status(state, "Not enough memory to request window focus.");
        return;
    }
    context->window = g_object_ref(state->window);
    context->target_name = try_strdup(focus->name);
    if (!context->target_name) {
        g_object_unref(context->window);
        g_free(context);
        set_status(state, "Not enough memory to copy window title.");
        return;
    }
    i3_workspace_session_focus_node_async(state->session, focus->node_id,
                                           node_focus_done, context);
}

static void node_focus_done(gboolean success, const GError *error,
                            gpointer user_data)
{
    struct move_context *context = user_data;
    struct app_state *state = g_object_get_data(G_OBJECT(context->window),
                                                "macoverview-state");
    if (state && !state->closed) {
        if (success) {
            gchar *message = g_strdup_printf("Focused %s", context->target_name);
            set_status(state, message ? message : "Window focused");
            g_free(message);
            close_overview_after_reply(context->window);
        } else {
            set_status(state, error ? error->message : "i3 rejected window focus");
        }
    }
    g_free(context->target_name);
    g_object_unref(context->window);
    g_free(context);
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
    GtkStringList *move_names = gtk_string_list_new(NULL);
    guint default_target = GTK_INVALID_LIST_POSITION;
    for (guint i = 0; i < workspaces->len; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index(
            (GPtrArray *)workspaces, i);
        if (!workspace->name) continue;
        gtk_string_list_append(move_names, workspace->name);
        if (!workspace->focused && default_target == GTK_INVALID_LIST_POSITION)
            default_target = g_list_model_get_n_items(G_LIST_MODEL(move_names)) - 1U;
    }
    gtk_drop_down_set_model(GTK_DROP_DOWN(state->move_target),
                            G_LIST_MODEL(move_names));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(state->move_target), default_target);
    g_object_unref(move_names);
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
                GtkDragSource *source = gtk_drag_source_new();
                gtk_drag_source_set_actions(source, GDK_ACTION_MOVE);
                g_signal_connect(source, "prepare", G_CALLBACK(drag_prepare), view);
                gtk_widget_add_controller(layout, GTK_EVENT_CONTROLLER(source));
            } else {
                g_free(view);
            }
        }
        gtk_box_append(GTK_BOX(card), layout);
        struct i3_tree_node *workspace_node = find_workspace(state->tree,
            workspace->name, 0);
        if (workspace_node) {
            GError *layout_error = NULL;
            struct i3_layout *window_layout = i3_layout_build(workspace_node,
                I3_LAYOUT_MAX_CELLS, &layout_error);
            g_clear_error(&layout_error);
            if (window_layout) {
                GtkWidget *window_buttons = gtk_flow_box_new();
                gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(window_buttons),
                                                 GTK_SELECTION_NONE);
                gtk_flow_box_set_max_children_per_line(
                    GTK_FLOW_BOX(window_buttons), 3);
                guint count = MIN(window_layout->cells->len, 12U);
                for (guint n = 0; n < count; n++) {
                    const struct i3_layout_cell *cell = g_ptr_array_index(
                        window_layout->cells, n);
                    struct node_focus_data *focus = g_try_malloc0(sizeof(*focus));
                    if (!focus) continue;
                    focus->node_id = cell->node_id;
                    focus->name = display_name(cell->name);
                    if (!focus->name) {
                        g_free(focus);
                        continue;
                    }
                    GtkWidget *focus_button = gtk_button_new_with_label(focus->name);
                    GtkWidget *button_label = gtk_button_get_child(
                        GTK_BUTTON(focus_button));
                    gtk_label_set_max_width_chars(GTK_LABEL(button_label), 24);
                    gtk_label_set_ellipsize(GTK_LABEL(button_label),
                                             PANGO_ELLIPSIZE_END);
                    g_object_set_data_full(G_OBJECT(focus_button),
                        "node-focus-data", focus, node_focus_data_free);
                    g_signal_connect(focus_button, "clicked",
                        G_CALLBACK(focus_window_clicked), state);
                    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
                    gtk_box_append(GTK_BOX(actions), focus_button);
                    if (g_strcmp0(focus->name, "MacOverview") != 0) {
                        struct node_focus_data *move =
                            g_try_malloc0(sizeof(*move));
                        if (move) {
                            move->node_id = focus->node_id;
                            move->name = try_strdup(focus->name);
                        }
                        if (move && move->name) {
                            GtkWidget *move_button =
                                gtk_button_new_with_label("Move");
                            gchar *tooltip = g_strdup_printf(
                                "Move %s to the selected workspace", focus->name);
                            if (tooltip) {
                                gtk_widget_set_tooltip_text(move_button, tooltip);
                                g_free(tooltip);
                            }
                            g_object_set_data_full(G_OBJECT(move_button),
                                "node-focus-data", move, node_focus_data_free);
                            g_signal_connect(move_button, "clicked",
                                G_CALLBACK(move_window_clicked), state);
                            gtk_box_append(GTK_BOX(actions), move_button);
                        } else if (move) {
                            node_focus_data_free(move);
                        }
                    }
                    gtk_flow_box_append(GTK_FLOW_BOX(window_buttons), actions);
                }
                if (window_layout->cells->len > count) {
                    gchar *more = g_strdup_printf("%u more windows",
                        window_layout->cells->len - count);
                    GtkWidget *more_label = gtk_label_new(more ? more : "More windows");
                    gtk_flow_box_append(GTK_FLOW_BOX(window_buttons), more_label);
                    g_free(more);
                }
                gtk_box_append(GTK_BOX(card), window_buttons);
                i3_layout_free(window_layout);
            }
        }
        gtk_list_box_append(GTK_LIST_BOX(state->workspace_list), card);
        GtkWidget *row = gtk_widget_get_parent(card);
        if (workspace->name && row)
            g_object_set_data_full(G_OBJECT(row), "workspace-name",
                                   g_strdup(workspace->name), g_free);
        if (row) {
            gchar *search_text = i3_search_workspace_text(workspace_node);
            if (search_text)
                g_object_set_data_full(G_OBJECT(row), "workspace-search-text",
                                       search_text, g_free);
        }
        if (row) {
            g_object_set_data(G_OBJECT(row), "workspace-app-state", state);
            GtkDropTarget *target = gtk_drop_target_new(G_TYPE_INT64,
                                                        GDK_ACTION_MOVE);
            g_signal_connect(target, "drop", G_CALLBACK(workspace_drop), row);
            gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(target));
        }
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
    gtk_list_box_invalidate_filter(GTK_LIST_BOX(state->workspace_list));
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

static void move_done(gboolean success, const GError *error, gpointer user_data)
{
    struct move_context *context = user_data;
    struct app_state *state = g_object_get_data(G_OBJECT(context->window),
                                                "macoverview-state");
    if (state && !state->closed) {
        if (success) {
            gchar *message = g_strdup_printf("Moved selected window to %s",
                                              context->target_name);
            set_status(state, message ? message : "Container moved");
            g_free(message);
        } else {
            set_status(state, error ? error->message : "i3 rejected the move");
        }
    }
    g_free(context->target_name);
    g_object_unref(context->window);
    g_free(context);
}

static void move_window_clicked(GtkButton *button, gpointer user_data)
{
    struct app_state *state = user_data;
    struct node_focus_data *window = g_object_get_data(G_OBJECT(button),
                                                        "node-focus-data");
    if (!state->session || !state->tree || !window || window->node_id <= 0)
        return;
    guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(state->move_target));
    GListModel *model = gtk_drop_down_get_model(GTK_DROP_DOWN(state->move_target));
    GtkStringObject *item = selected != GTK_INVALID_LIST_POSITION
        ? g_list_model_get_item(model, selected) : NULL;
    const gchar *target = item ? gtk_string_object_get_string(item) : NULL;
    if (!target) {
        g_clear_object(&item);
        set_status(state, "Choose a destination workspace first.");
        return;
    }
    const gchar *source_workspace = find_node_workspace(state->tree,
                                                         window->node_id,
                                                         NULL, 0);
    if (!source_workspace) {
        g_object_unref(item);
        set_status(state, "The selected window is no longer in the i3 layout.");
        return;
    }
    if (g_strcmp0(target, source_workspace) == 0) {
        g_object_unref(item);
        set_status(state, "Choose a different destination workspace.");
        return;
    }
    struct move_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        g_object_unref(item);
        set_status(state, "Not enough memory to request the move.");
        return;
    }
    context->window = g_object_ref(state->window);
    context->target_name = try_strdup(target);
    if (!context->target_name) {
        g_object_unref(context->window);
        g_free(context);
        g_object_unref(item);
        set_status(state, "Not enough memory to copy destination name.");
        return;
    }
    gchar *message = g_strdup_printf("Moving %s to %s…", window->name, target);
    set_status(state, message ? message : "Moving selected window…");
    g_free(message);
    i3_workspace_session_move_node_async(state->session, window->node_id,
        context->target_name, move_done, context);
    g_object_unref(item);
}

static void workspace_action_done(gboolean success, const GError *error,
                                  gpointer user_data)
{
    struct move_context *context = user_data;
    struct app_state *state = g_object_get_data(G_OBJECT(context->window),
                                                "macoverview-state");
    if (state && !state->closed) {
        if (success) {
            gchar *message = g_strdup_printf("Workspace updated: %s",
                                              context->target_name);
            set_status(state, message ? message : "Workspace updated");
            g_free(message);
            if (context->close_on_success)
                close_overview_after_reply(context->window);
        } else {
            set_status(state, error ? error->message :
                       "i3 rejected the workspace operation");
        }
    }
    g_free(context->target_name);
    g_object_unref(context->window);
    g_free(context);
}

static void workspace_action_clicked(GtkButton *button, gpointer user_data)
{
    struct app_state *state = user_data;
    if (!state->session) {
        set_status(state, "i3 is not connected.");
        return;
    }
    const gchar *name = gtk_editable_get_text(GTK_EDITABLE(state->workspace_name));
    if (!name || !name[0]) {
        set_status(state, "Enter a workspace name first.");
        return;
    }
    struct move_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        set_status(state, "Not enough memory to request the workspace change.");
        return;
    }
    context->window = g_object_ref(state->window);
    context->target_name = try_strdup(name);
    if (!context->target_name) {
        g_object_unref(context->window);
        g_free(context);
        set_status(state, "Not enough memory to copy the workspace name.");
        return;
    }
    context->close_on_success = !GPOINTER_TO_INT(
        g_object_get_data(G_OBJECT(button), "rename-current"));
    if (!context->close_on_success)
        i3_workspace_session_rename_current_async(state->session,
            context->target_name, workspace_action_done, context);
    else
        i3_workspace_session_create_async(state->session, context->target_name,
            workspace_action_done, context);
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
            close_overview_after_reply(context->window);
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

    GtkWidget *hint = gtk_label_new("Select a workspace with ↑/↓ or the pointer to switch.");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_box_append(GTK_BOX(box), hint);

    GtkWidget *move_controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *move_label = gtk_label_new("Move selected window to");
    gtk_box_append(GTK_BOX(move_controls), move_label);
    state->move_target = gtk_drop_down_new(NULL, NULL);
    gtk_widget_set_hexpand(state->move_target, TRUE);
    gtk_box_append(GTK_BOX(move_controls), state->move_target);
    gtk_box_append(GTK_BOX(box), move_controls);

    GtkWidget *workspace_controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    state->workspace_name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(state->workspace_name),
                                   "Workspace name");
    gtk_widget_set_hexpand(state->workspace_name, TRUE);
    gtk_box_append(GTK_BOX(workspace_controls), state->workspace_name);
    GtkWidget *create_button = gtk_button_new_with_label("Create");
    g_signal_connect(create_button, "clicked",
                     G_CALLBACK(workspace_action_clicked), state);
    gtk_box_append(GTK_BOX(workspace_controls), create_button);
    GtkWidget *rename_button = gtk_button_new_with_label("Rename current");
    g_object_set_data(G_OBJECT(rename_button), "rename-current",
                      GINT_TO_POINTER(TRUE));
    g_signal_connect(rename_button, "clicked",
                     G_CALLBACK(workspace_action_clicked), state);
    gtk_box_append(GTK_BOX(workspace_controls), rename_button);
    gtk_box_append(GTK_BOX(box), workspace_controls);

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroller, TRUE);
    gtk_box_append(GTK_BOX(box), scroller);
    state->workspace_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(state->workspace_list), GTK_SELECTION_SINGLE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), state->workspace_list);
    g_signal_connect(state->workspace_list, "row-selected",
                     G_CALLBACK(workspace_row_selected), state);
    gtk_list_box_set_filter_func(GTK_LIST_BOX(state->workspace_list),
                                 workspace_row_filter, state, NULL);
    state->search_entry = gtk_search_entry_new();
    gtk_widget_set_hexpand(state->search_entry, TRUE);
    gtk_box_append(GTK_BOX(box), state->search_entry);
    g_signal_connect(state->search_entry, "search-changed",
                     G_CALLBACK(search_changed), state);
    g_signal_connect(window, "close-request", G_CALLBACK(close_requested), state);

    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(window_key_pressed), state);
    gtk_widget_add_controller(window, keys);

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
