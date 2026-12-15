#include <gtk/gtk.h>
#include <glib-unix.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "i3_layout.h"
#include "i3_search.h"
#include "i3_session.h"
#include "preview_surface.h"
#ifdef HAVE_PREVIEW_PROVIDER
#include "preview_provider.h"
#endif

struct app_state {
    GtkWindow *window;
    GtkWidget *status;
    GtkWidget *workspace_list;
    GtkWidget *spaces_strip;
    GHashTable *spaces_buttons;
    GHashTable *spaces_groups;
    GtkWidget *move_target;
    GtkWidget *workspace_name;
    GtkWidget *search_entry;
    gulong row_selected_handler;
    struct i3_workspace_session *session;
    struct i3_tree_node *tree;
    gboolean closed;
    gboolean close_pending;
    gboolean animation_enabled;
    gboolean animation_closing;
    guint animation_tick;
    gint64 animation_requested_us;
    gint64 animation_start_us;
    gint64 animation_last_frame_us;
    guint32 animation_first_frame_delay_us;
    gint64 input_event_received_us;
    guint32 input_to_after_paint_us;
    gboolean input_to_after_paint_pending;
    gboolean input_to_after_paint_valid;
    gulong input_after_paint_handler;
    GdkFrameClock *input_frame_clock;
    double animation_from;
    double animation_to;
    gboolean frame_metrics_enabled;
    gboolean floating_presentation;
    gboolean expanded_layouts;
    gboolean ui_diagnostics;
    gint64 float_requested_con_id;
    gboolean float_request_value;
    gint64 own_con_id;
    guint32 own_window_id;
    guint frame_update_count;
    guint missed_60hz_deadlines;
    guint frame_interval_count;
    guint32 frame_intervals_us[512];
#ifdef HAVE_PREVIEW_PROVIDER
    struct preview_cache *preview_cache;
    GCancellable *preview_cancellable;
    GHashTable *preview_generations;
    GHashTable *visible_workspaces;
    GHashTable *preview_inflight;
    GHashTable *preview_images;
    GQueue *preview_image_order;
    xcb_connection_t *damage_connection;
    GHashTable *damage_watches;
    guint damage_source;
    guint damage_idle_source;
    guint8 damage_event_base;
    guint64 next_preview_generation;
    guint outstanding_previews;
#endif
};

struct spaces_group {
    GtkWidget *frame;
    GtkWidget *button_row;
    GtkWidget *previous_button;
    gboolean seen;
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
    guint32 window_id;
    gchar *name;
};

struct focus_context {
    GtkWindow *window;
    gchar *workspace_name;
};

#ifdef HAVE_PREVIEW_PROVIDER
struct preview_image {
    guint64 generation;
    cairo_surface_t *surface;
};

struct preview_capture_context {
    GtkWindow *window;
    guint32 window_id;
    guint64 generation;
    gint64 requested_monotonic_us;
};

struct preview_surface_context {
    guint32 window_id;
    guint64 generation;
    gint64 queued_monotonic_us;
};

struct preview_damage_watch {
    guint32 window_id;
    guint64 generation;
    guint width;
    guint height;
    xcb_damage_damage_t damage;
    gboolean dirty;
    guint damage_coalesced;
};
#endif

static void move_done(gboolean success, const GError *error, gpointer user_data);
static void workspace_action_done(gboolean success, const GError *error,
                                  gpointer user_data);
static void node_focus_done(gboolean success, const GError *error,
                            gpointer user_data);
static void move_window_clicked(GtkButton *button, gpointer user_data);

#define OVERVIEW_TRANSITION_DURATION_US 180000

static gboolean classic_presentation_requested;

static void reconcile_spaces_strip(struct app_state *state,
                                   const GPtrArray *workspaces);
static void refresh_spaces_filter(struct app_state *state);
static void workspace_strip_clicked(GtkButton *button, gpointer user_data);

static void expanded_layouts_toggled(GtkToggleButton *button,
                                    gpointer user_data)
{
    struct app_state *state = user_data;
    if (!state || !state->workspace_list) return;
    state->expanded_layouts = gtk_toggle_button_get_active(button);
    for (GtkWidget *row = gtk_widget_get_first_child(state->workspace_list);
         row; row = gtk_widget_get_next_sibling(row)) {
        if (!GTK_IS_LIST_BOX_ROW(row)) continue;
        GtkWidget *card = gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(row));
        GtkWidget *label = card ? gtk_widget_get_first_child(card) : NULL;
        GtkWidget *layout = label ? gtk_widget_get_next_sibling(label) : NULL;
        if (GTK_IS_DRAWING_AREA(layout)) gtk_widget_queue_draw(layout);
    }
}

static int compare_frame_interval(const void *left, const void *right)
{
    guint32 a = *(const guint32 *)left;
    guint32 b = *(const guint32 *)right;
    return (a > b) - (a < b);
}

static void report_animation_metrics(const struct app_state *state)
{
    if (!state->frame_metrics_enabled) return;
    guint32 sorted[512];
    guint32 p50 = 0U, p95 = 0U, maximum = 0U;
    guint count = state->frame_interval_count;
    memcpy(sorted, state->frame_intervals_us,
           count * sizeof(state->frame_intervals_us[0]));
    qsort(sorted, count, sizeof(sorted[0]), compare_frame_interval);
    if (count) {
        p50 = sorted[(count - 1U) / 2U];
        p95 = sorted[(guint)((count - 1U) * 0.95)];
        maximum = sorted[count - 1U];
    }
    g_message("animation-frame-metrics transition=%s frames=%u samples=%u first-frame-delay-us=%u input-to-after-paint-us=%u p50-us=%u p95-us=%u max-us=%u over-16.67ms=%u reduced-motion=%d",
        state->animation_closing ? "exit" : "entry",
        state->frame_update_count, count, state->animation_first_frame_delay_us,
        state->input_to_after_paint_valid ? state->input_to_after_paint_us : 0U,
        p50, p95, maximum,
        state->missed_60hz_deadlines, !state->animation_enabled);
}

static void animation_after_paint(GdkFrameClock *frame_clock,
                                  gpointer user_data)
{
    struct app_state *state = user_data;
    if (!state->input_to_after_paint_pending) return;
    gint64 elapsed = g_get_monotonic_time() - state->input_event_received_us;
    state->input_to_after_paint_us = elapsed > 0
        ? elapsed > G_MAXUINT32 ? G_MAXUINT32 : (guint32)elapsed : 0U;
    state->input_to_after_paint_valid = TRUE;
    state->input_to_after_paint_pending = FALSE;
    if (state->input_after_paint_handler) {
        gulong handler = state->input_after_paint_handler;
        state->input_after_paint_handler = 0U;
        g_signal_handler_disconnect(frame_clock, handler);
    }
    g_clear_object(&state->input_frame_clock);
}

static gboolean overview_animation_tick(GtkWidget *widget,
                                        GdkFrameClock *frame_clock,
                                        gpointer user_data)
{
    struct app_state *state = user_data;
    gint64 now = gdk_frame_clock_get_frame_time(frame_clock);
    state->frame_update_count++;
    if (state->animation_last_frame_us > 0 && now > state->animation_last_frame_us) {
        gint64 delta = now - state->animation_last_frame_us;
        if (state->frame_interval_count < G_N_ELEMENTS(state->frame_intervals_us))
            state->frame_intervals_us[state->frame_interval_count++] =
                delta > G_MAXUINT32 ? G_MAXUINT32 : (guint32)delta;
        if (delta > 16667) state->missed_60hz_deadlines++;
    }
    state->animation_last_frame_us = now;
    if (state->input_to_after_paint_pending &&
        !state->input_after_paint_handler) {
        state->input_frame_clock = g_object_ref(frame_clock);
        state->input_after_paint_handler = g_signal_connect(frame_clock,
            "after-paint", G_CALLBACK(animation_after_paint), state);
    }
    if (state->animation_start_us == 0) {
        gint64 delay = now - state->animation_requested_us;
        state->animation_first_frame_delay_us = delay > 0
            ? delay > G_MAXUINT32 ? G_MAXUINT32 : (guint32)delay : 0U;
        state->animation_start_us = now;
    }
    double distance = fabs(state->animation_to - state->animation_from);
    gint64 duration = (gint64)(OVERVIEW_TRANSITION_DURATION_US * distance);
    if (duration < 1000) duration = 1000;
    double progress = (double)(now - state->animation_start_us) / duration;
    if (progress > 1.0) progress = 1.0;
    /* Smoothstep has zero velocity at both ends and is cheap at frame rate. */
    double eased = progress * progress * (3.0 - 2.0 * progress);
    gtk_widget_set_opacity(widget, state->animation_from +
        (state->animation_to - state->animation_from) * eased);
    if (progress < 1.0) return G_SOURCE_CONTINUE;
    state->animation_tick = 0U;
    report_animation_metrics(state);
    if (state->animation_closing) gtk_window_destroy(GTK_WINDOW(widget));
    return G_SOURCE_REMOVE;
}

static void start_overview_animation(GtkWidget *widget,
                                     struct app_state *state,
                                     gboolean closing)
{
    state->animation_closing = closing;
    state->animation_from = gtk_widget_get_opacity(widget);
    state->animation_to = closing ? 0.0 : 1.0;
    state->animation_requested_us = g_get_monotonic_time();
    state->animation_start_us = 0;
    state->animation_last_frame_us = 0;
    state->animation_first_frame_delay_us = 0U;
    state->frame_update_count = 0U;
    state->missed_60hz_deadlines = 0U;
    state->frame_interval_count = 0U;
    if (state->animation_tick) return;
    state->animation_tick = gtk_widget_add_tick_callback(
        widget, overview_animation_tick, state, NULL);
}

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
    if (state && !state->closed) {
        if (state->animation_enabled && state->frame_metrics_enabled) {
            state->input_event_received_us = g_get_monotonic_time();
            state->input_to_after_paint_us = 0U;
            state->input_to_after_paint_pending = TRUE;
            state->input_to_after_paint_valid = FALSE;
        }
        gtk_window_close(state->window);
    }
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
    while (state->spaces_strip &&
           (child = gtk_widget_get_first_child(state->spaces_strip)) != NULL)
        gtk_box_remove(GTK_BOX(state->spaces_strip), child);
    if (state->spaces_buttons)
        g_hash_table_remove_all(state->spaces_buttons);
    if (state->spaces_groups)
        g_hash_table_remove_all(state->spaces_groups);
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
    refresh_spaces_filter(state);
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
    copy->window_id = source->window_id;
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

static struct i3_tree_node *find_overview_window(struct i3_tree_node *node,
                                                 guint depth)
{
    if (!node || depth > I3_TREE_MAX_DEPTH) return NULL;
    if (g_strcmp0(node->type, "con") == 0 && node->window_id != 0U &&
        g_strcmp0(node->name, "MacOverview") == 0)
        return node;
    GPtrArray *arrays[] = {node->nodes, node->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(arrays); a++) {
        for (guint i = 0; arrays[a] && i < arrays[a]->len; i++) {
            struct i3_tree_node *found = find_overview_window(
                g_ptr_array_index(arrays[a], i), depth + 1U);
            if (found) return found;
        }
    }
    return NULL;
}

static gboolean tree_structure_equal(const struct i3_tree_node *left,
                                     const struct i3_tree_node *right,
                                     guint depth)
{
    if (left == right) return TRUE;
    if (!left || !right || depth > I3_TREE_MAX_DEPTH ||
        left->id != right->id || left->window_id != right->window_id ||
        g_strcmp0(left->type, right->type) != 0 ||
        g_strcmp0(left->name, right->name) != 0 ||
        g_strcmp0(left->layout, right->layout) != 0)
        return FALSE;
    const GPtrArray *left_arrays[] = {left->nodes, left->floating_nodes};
    const GPtrArray *right_arrays[] = {right->nodes, right->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(left_arrays); a++) {
        guint left_len = left_arrays[a] ? left_arrays[a]->len : 0U;
        guint right_len = right_arrays[a] ? right_arrays[a]->len : 0U;
        if (left_len != right_len) return FALSE;
        for (guint i = 0; i < left_len; i++) {
            if (!tree_structure_equal(g_ptr_array_index(left_arrays[a], i),
                    g_ptr_array_index(right_arrays[a], i), depth + 1U))
                return FALSE;
        }
    }
    return TRUE;
}

static void queue_drawing_areas(GtkWidget *widget)
{
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child)) {
        if (GTK_IS_DRAWING_AREA(child))
            gtk_widget_queue_draw(child);
        queue_drawing_areas(child);
    }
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

#ifdef HAVE_PREVIEW_PROVIDER
static void preview_image_free(gpointer data)
{
    struct preview_image *image = data;
    if (!image) return;
    if (image->surface) cairo_surface_destroy(image->surface);
    g_free(image);
}

static void forget_preview_image(struct app_state *state, gpointer key)
{
    if (!state || !state->preview_image_order) return;
    (void)g_queue_remove(state->preview_image_order, key);
}

static void remember_preview_image(struct app_state *state, gpointer key,
                                   struct preview_image *image)
{
    forget_preview_image(state, key);
    g_hash_table_replace(state->preview_images, key, image);
    g_queue_push_tail(state->preview_image_order, key);
    while (g_queue_get_length(state->preview_image_order) > 128U) {
        gpointer oldest = g_queue_pop_head(state->preview_image_order);
        g_hash_table_remove(state->preview_images, oldest);
    }
}

static void queue_miniature_draws(GtkWidget *widget)
{
    if (!widget) return;
    if (GTK_IS_DRAWING_AREA(widget)) gtk_widget_queue_draw(widget);
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child))
        queue_miniature_draws(child);
}

static gboolean find_window_workspace_name(
    const struct i3_tree_node *node, guint32 window_id,
    const gchar *workspace_name, guint depth, const gchar **result);

static void queue_named_miniature_draws(GtkWidget *widget,
                                       const gchar *workspace_name)
{
    if (!widget || !workspace_name) return;
    if (GTK_IS_DRAWING_AREA(widget)) {
        struct workspace_view *view = g_object_get_data(G_OBJECT(widget),
            "macoverview-workspace-view");
        if (view && g_strcmp0(view->name, workspace_name) == 0)
            gtk_widget_queue_draw(widget);
    }
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
         child = gtk_widget_get_next_sibling(child))
        queue_named_miniature_draws(child, workspace_name);
}

static void queue_window_miniature_draw(struct app_state *state,
                                        guint32 window_id)
{
    const gchar *workspace_name = NULL;
    if (state && find_window_workspace_name(state->tree, window_id, NULL, 0U,
                                            &workspace_name))
        queue_named_miniature_draws(state->workspace_list, workspace_name);
}

static void collect_window_ids(const struct i3_tree_node *node,
                               GHashTable *present, guint depth)
{
    if (!node || depth > I3_TREE_MAX_DEPTH) return;
    if (node->window_id) g_hash_table_add(present,
        GUINT_TO_POINTER(node->window_id));
    GPtrArray *arrays[] = {(GPtrArray *)node->nodes,
                           (GPtrArray *)node->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(arrays); a++) {
        for (guint i = 0; arrays[a] && i < arrays[a]->len; i++)
            collect_window_ids(g_ptr_array_index(arrays[a], i), present,
                               depth + 1U);
    }
}

static gboolean find_window_workspace_name(
    const struct i3_tree_node *node, guint32 window_id,
    const gchar *workspace_name, guint depth, const gchar **result);

static void reconcile_preview_generations(struct app_state *state)
{
    GHashTable *present = g_hash_table_new(g_direct_hash, g_direct_equal);
    if (!present) return;
    collect_window_ids(state->tree, present, 0U);
    GHashTableIter iter;
    gpointer key = NULL;
    g_hash_table_iter_init(&iter, state->preview_generations);
    while (g_hash_table_iter_next(&iter, &key, NULL)) {
        if (g_hash_table_contains(present, key)) continue;
        guint32 window_id = GPOINTER_TO_UINT(key);
        preview_cache_invalidate(state->preview_cache, window_id);
        forget_preview_image(state, key);
        g_hash_table_remove(state->preview_images, key);
        g_hash_table_iter_remove(&iter);
    }
    g_hash_table_iter_init(&iter, present);
    while (g_hash_table_iter_next(&iter, &key, NULL)) {
        if (g_hash_table_contains(state->preview_generations, key)) continue;
        guint64 *generation = g_try_new(guint64, 1);
        if (!generation) continue;
        state->next_preview_generation++;
        if (!state->next_preview_generation)
            state->next_preview_generation++;
        *generation = state->next_preview_generation;
        g_hash_table_insert(state->preview_generations, key, generation);
    }
    g_hash_table_unref(present);
}

static void reconcile_preview_visibility(struct app_state *state)
{
    GHashTableIter iter;
    gpointer key = NULL;
    gpointer value = NULL;
    g_hash_table_iter_init(&iter, state->preview_generations);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        guint32 window_id = GPOINTER_TO_UINT(key);
        const struct preview_cache_entry *entry = preview_cache_lookup(
            state->preview_cache, window_id);
        if (!entry || entry->generation != *(guint64 *)value) continue;
        const gchar *workspace_name = NULL;
        gboolean found = find_window_workspace_name(state->tree, window_id,
            NULL, 0U, &workspace_name);
        gboolean visible = found && workspace_name &&
            g_hash_table_contains(state->visible_workspaces, workspace_name);
        enum preview_cache_state old_state = entry->state;
        (void)preview_cache_set_visibility(state->preview_cache,
            window_id, *(guint64 *)value, visible);
        if (entry->state != old_state)
            queue_window_miniature_draw(state, window_id);
    }
}

static void stop_damage_watch(struct app_state *state, guint32 window_id);

static void reset_preview_epoch(struct app_state *state)
{
    if (!state || !state->preview_generations) return;
    if (state->preview_cancellable) {
        g_cancellable_cancel(state->preview_cancellable);
        g_clear_object(&state->preview_cancellable);
    }
    state->preview_cancellable = g_cancellable_new();

    while (state->damage_watches && g_hash_table_size(state->damage_watches)) {
        GHashTableIter watch_iter;
        gpointer key = NULL;
        g_hash_table_iter_init(&watch_iter, state->damage_watches);
        if (!g_hash_table_iter_next(&watch_iter, &key, NULL)) break;
        stop_damage_watch(state, GPOINTER_TO_UINT(key));
    }

    GHashTableIter iter;
    gpointer key = NULL;
    gpointer value = NULL;
    g_hash_table_iter_init(&iter, state->preview_generations);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        guint32 window_id = GPOINTER_TO_UINT(key);
        preview_cache_invalidate(state->preview_cache, window_id);
        forget_preview_image(state, key);
        g_hash_table_remove(state->preview_images, key);
        state->next_preview_generation++;
        if (state->next_preview_generation == 0U)
            state->next_preview_generation++;
        *(guint64 *)value = state->next_preview_generation;
    }
    /* In-flight callbacks retain their entries until completion. Their old
     * generations cannot publish, and they will request the new epoch. */
    queue_miniature_draws(state->workspace_list);
    g_debug("invalidated cached previews at the i3 reconnect boundary");
}

static guint64 *preview_generation(struct app_state *state, guint32 window_id)
{
    return state && state->preview_generations
        ? g_hash_table_lookup(state->preview_generations,
                              GUINT_TO_POINTER(window_id)) : NULL;
}

static void preview_capture_done(GObject *source, GAsyncResult *result,
                                 gpointer user_data);
static void request_preview(struct app_state *state, guint32 window_id,
                            gboolean force_refresh);
static gboolean preview_damage_ready(gint fd, GIOCondition condition,
                                     gpointer user_data);
static gboolean preview_damage_drain_idle(gpointer user_data);
static void stop_damage_watch(struct app_state *state, guint32 window_id);

static gboolean find_window_workspace_name(
    const struct i3_tree_node *node, guint32 window_id,
    const gchar *workspace_name, guint depth, const gchar **result)
{
    if (!node || depth > I3_TREE_MAX_DEPTH) return FALSE;
    if (g_strcmp0(node->type, "workspace") == 0)
        workspace_name = node->name;
    if (node->window_id == window_id && window_id != 0U) {
        if (result) *result = workspace_name;
        return TRUE;
    }
    GPtrArray *arrays[] = {(GPtrArray *)node->nodes,
                           (GPtrArray *)node->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(arrays); a++) {
        for (guint i = 0; arrays[a] && i < arrays[a]->len; i++) {
            if (find_window_workspace_name(g_ptr_array_index(arrays[a], i),
                    window_id, workspace_name, depth + 1U, result))
                return TRUE;
        }
    }
    return FALSE;
}

static gboolean preview_window_visible(struct app_state *state,
                                       guint32 window_id)
{
    const gchar *workspace_name = NULL;
    return state && state->visible_workspaces &&
        find_window_workspace_name(state->tree, window_id, NULL, 0U,
                                   &workspace_name) && workspace_name &&
        g_hash_table_contains(state->visible_workspaces, workspace_name);
}

static void reconcile_damage_watches(struct app_state *state)
{
    if (!state || !state->damage_watches) return;
    GHashTableIter iter;
    gpointer key = NULL;
    gpointer value = NULL;
    g_hash_table_iter_init(&iter, state->damage_watches);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        struct preview_damage_watch *watch = value;
        guint64 *generation = preview_generation(state, watch->window_id);
        if (generation && *generation == watch->generation &&
            preview_window_visible(state, watch->window_id)) continue;
        if (state->damage_connection) {
            preview_x11_destroy_damage(state->damage_connection,
                                       watch->damage);
            uint32_t event_mask = 0U;
            (void)xcb_change_window_attributes(state->damage_connection,
                watch->window_id, XCB_CW_EVENT_MASK, &event_mask);
            (void)xcb_flush(state->damage_connection);
        }
        g_hash_table_iter_remove(&iter);
    }
}

static void update_visible_workspaces(struct app_state *state,
                                      const GPtrArray *workspaces)
{
    if (!state || !state->visible_workspaces) return;
    g_hash_table_remove_all(state->visible_workspaces);
    for (guint i = 0; workspaces && i < workspaces->len; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index(
            (GPtrArray *)workspaces, i);
        if (!workspace->visible || !workspace->name) continue;
        gchar *name = try_strdup(workspace->name);
        if (name) g_hash_table_add(state->visible_workspaces, name);
    }
}

static struct preview_damage_watch *damage_watch_for_window(
    struct app_state *state, guint32 window_id)
{
    return state && state->damage_watches
        ? g_hash_table_lookup(state->damage_watches,
                              GUINT_TO_POINTER(window_id)) : NULL;
}

static void stop_damage_watch(struct app_state *state, guint32 window_id)
{
    struct preview_damage_watch *watch = damage_watch_for_window(state,
                                                                  window_id);
    if (!watch) return;
    if (state->damage_connection)
        preview_x11_destroy_damage(state->damage_connection, watch->damage);
    if (state->damage_connection) {
        uint32_t event_mask = 0U;
        (void)xcb_change_window_attributes(state->damage_connection,
            window_id, XCB_CW_EVENT_MASK, &event_mask);
        (void)xcb_flush(state->damage_connection);
    }
    g_hash_table_remove(state->damage_watches, GUINT_TO_POINTER(window_id));
}

static void start_damage_watch(struct app_state *state, guint32 window_id,
                               guint64 generation, guint width, guint height)
{
    if (!state || !state->damage_connection || !state->damage_source ||
        !state->damage_watches ||
        g_hash_table_contains(state->damage_watches,
                              GUINT_TO_POINTER(window_id)) ||
        g_hash_table_size(state->damage_watches) >= 128U ||
        !preview_window_visible(state, window_id)) return;
    struct preview_damage_watch *watch = g_try_new0(
        struct preview_damage_watch, 1);
    if (!watch) return;
    GError *error = NULL;
    uint32_t event_mask = XCB_EVENT_MASK_STRUCTURE_NOTIFY;
    xcb_generic_error_t *select_error = xcb_request_check(
        state->damage_connection,
        xcb_change_window_attributes_checked(state->damage_connection,
            window_id, XCB_CW_EVENT_MASK, &event_mask));
    if (select_error) {
        free(select_error);
        g_free(watch);
        return;
    }
    if (!preview_x11_create_visible_damage(state->damage_connection,
            window_id, &watch->damage, &error)) {
        g_clear_error(&error);
        event_mask = 0U;
        (void)xcb_change_window_attributes(state->damage_connection,
            window_id, XCB_CW_EVENT_MASK, &event_mask);
        (void)xcb_flush(state->damage_connection);
        g_free(watch);
        return;
    }
    if (!preview_x11_ack_damage(state->damage_connection, watch->damage,
                                &error)) {
        g_clear_error(&error);
        preview_x11_destroy_damage(state->damage_connection, watch->damage);
        event_mask = 0U;
        (void)xcb_change_window_attributes(state->damage_connection,
            window_id, XCB_CW_EVENT_MASK, &event_mask);
        (void)xcb_flush(state->damage_connection);
        g_free(watch);
        return;
    }
    xcb_generic_event_t *queued = NULL;
    while ((queued = xcb_poll_for_queued_event(state->damage_connection)))
        free(queued);
    watch->window_id = window_id;
    watch->generation = generation;
    watch->width = width;
    watch->height = height;
    g_hash_table_insert(state->damage_watches,
                        GUINT_TO_POINTER(window_id), watch);
    xcb_flush(state->damage_connection);
    g_debug("watching visible X11 window %u for damage", window_id);
}

static gboolean preview_damage_ready(gint fd, GIOCondition condition,
                                     gpointer user_data)
{
    (void)fd;
    struct app_state *state = user_data;
    if (!state || state->closed || !state->damage_connection ||
        (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) ||
        xcb_connection_has_error(state->damage_connection)) {
        if (state) {
            state->damage_source = 0U;
            g_debug("XDamage preview stream is unavailable; keeping cached thumbnails");
        }
        return G_SOURCE_REMOVE;
    }
    g_debug("XDamage source became readable (condition=0x%x)", condition);
    guint count = 0U;
    for (; count < 32U; count++) {
        xcb_generic_event_t *generic = xcb_poll_for_event(
            state->damage_connection);
        if (!generic) break;
        guint8 response = generic->response_type & 0x7fU;
        if (response == XCB_CONFIGURE_NOTIFY) {
            xcb_configure_notify_event_t *configure =
                (xcb_configure_notify_event_t *)generic;
            struct preview_damage_watch *watch = damage_watch_for_window(
                state, configure->window);
            if (watch && (watch->width != configure->width ||
                          watch->height != configure->height)) {
                guint64 *generation = preview_generation(state,
                                                          watch->window_id);
                if (generation && *generation == watch->generation &&
                    preview_window_visible(state, watch->window_id)) {
                    watch->width = configure->width;
                    watch->height = configure->height;
                    preview_cache_resize(state->preview_cache,
                        watch->window_id, watch->generation, watch->width,
                        watch->height);
                    gpointer key = GUINT_TO_POINTER(watch->window_id);
                    forget_preview_image(state, key);
                    g_hash_table_remove(state->preview_images, key);
                    queue_window_miniature_draw(state, watch->window_id);
                    watch->dirty = TRUE;
                    if (!g_hash_table_contains(state->preview_inflight, key))
                        request_preview(state, watch->window_id, TRUE);
                }
            }
        } else if (response == XCB_DESTROY_NOTIFY) {
            xcb_destroy_notify_event_t *destroy =
                (xcb_destroy_notify_event_t *)generic;
            struct preview_damage_watch *watch = damage_watch_for_window(
                state, destroy->window);
            if (watch) {
                preview_x11_destroy_damage(state->damage_connection,
                                           watch->damage);
                g_hash_table_remove(state->damage_watches,
                    GUINT_TO_POINTER(destroy->window));
            }
        } else if (response == (guint8)(state->damage_event_base +
                                 XCB_DAMAGE_NOTIFY)) {
            xcb_damage_notify_event_t *event =
                (xcb_damage_notify_event_t *)generic;
            GHashTableIter iter;
            gpointer key = NULL;
            gpointer value = NULL;
            g_hash_table_iter_init(&iter, state->damage_watches);
            while (g_hash_table_iter_next(&iter, &key, &value)) {
                struct preview_damage_watch *watch = value;
                if (watch->damage != event->damage) continue;
                guint64 *generation = preview_generation(state,
                                                          watch->window_id);
                if (!generation || *generation != watch->generation ||
                    !preview_window_visible(state, watch->window_id)) {
                    if (generation)
                        stop_damage_watch(state, watch->window_id);
                    else {
                        preview_x11_destroy_damage(state->damage_connection,
                                                   watch->damage);
                        g_hash_table_remove(state->damage_watches,
                            GUINT_TO_POINTER(watch->window_id));
                    }
                    break;
                }
                watch->dirty = TRUE;
                g_debug("damage notification for visible X11 window %u",
                        watch->window_id);
                /* Subtract asynchronously; the XCB fd callback must stay
                 * nonblocking and coalesce notifications while capture runs. */
                xcb_damage_subtract(state->damage_connection, watch->damage,
                                    XCB_NONE, XCB_NONE);
                if (!g_hash_table_contains(state->preview_inflight,
                        GUINT_TO_POINTER(watch->window_id))) {
                    request_preview(state, watch->window_id, TRUE);
                } else {
                    watch->damage_coalesced++;
                    g_debug("XDamage coalesced for X11 window %u count=%u",
                            watch->window_id, watch->damage_coalesced);
                }
                break;
            }
        }
        free(generic);
    }
    xcb_flush(state->damage_connection);
    if (count == 32U && !state->damage_idle_source)
        state->damage_idle_source = g_idle_add(preview_damage_drain_idle,
                                               state);
    return G_SOURCE_CONTINUE;
}

static gboolean preview_damage_drain_idle(gpointer user_data)
{
    struct app_state *state = user_data;
    if (!state) return G_SOURCE_REMOVE;
    state->damage_idle_source = 0U;
    if (state->closed || !state->damage_connection)
        return G_SOURCE_REMOVE;
    (void)preview_damage_ready(xcb_get_file_descriptor(
        state->damage_connection), G_IO_IN, state);
    return G_SOURCE_REMOVE;
}

static void request_preview(struct app_state *state, guint32 window_id,
                            gboolean force_refresh)
{
    guint64 *generation = preview_generation(state, window_id);
    if (!state || state->closed || !generation || !*generation ||
        !preview_window_visible(state, window_id) ||
        state->outstanding_previews >= 4U ||
        g_hash_table_contains(state->preview_inflight,
                              GUINT_TO_POINTER(window_id))) return;
    const struct preview_cache_entry *entry = preview_cache_lookup(
        state->preview_cache, window_id);
    if (!force_refresh && entry && entry->generation == *generation &&
        entry->state == PREVIEW_CACHE_LIVE) return;
    struct preview_capture_context *context = g_try_new0(
        struct preview_capture_context, 1);
    if (!context) return;
    context->window = g_object_ref(state->window);
    context->window_id = window_id;
    context->generation = *generation;
    context->requested_monotonic_us = g_get_monotonic_time();
    g_hash_table_add(state->preview_inflight, GUINT_TO_POINTER(window_id));
    state->outstanding_previews++;
    struct preview_damage_watch *watch = damage_watch_for_window(state,
                                                                  window_id);
    if (watch) {
        watch->dirty = FALSE;
        if (watch->damage_coalesced) {
            g_debug("XDamage burst summary for X11 window %u coalesced=%u",
                    window_id, watch->damage_coalesced);
            watch->damage_coalesced = 0U;
        }
    }
    g_debug("preview capture requested for visible X11 window %u generation %"
            G_GUINT64_FORMAT " outstanding=%u", window_id, *generation,
            state->outstanding_previews);
    preview_provider_capture_visible_async(NULL, window_id, *generation,
        state->preview_cancellable, preview_capture_done, context);
}

static void request_visible_previews(struct app_state *state,
                                     const GPtrArray *workspaces)
{
    guint requested = 0;
    for (guint i = 0; workspaces && i < workspaces->len && requested < 4U; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index(
            (GPtrArray *)workspaces, i);
        if (!workspace->visible || !workspace->name) continue;
        struct i3_tree_node *node = find_workspace(state->tree,
                                                    workspace->name, 0U);
        struct i3_layout *layout = node
            ? i3_layout_build(node, I3_LAYOUT_MAX_CELLS, NULL) : NULL;
        if (!layout) continue;
        for (guint n = 0; n < layout->cells->len && requested < 4U; n++) {
            const struct i3_layout_cell *cell = g_ptr_array_index(
                layout->cells, n);
            if (!cell->window_id ||
                cell->window_id == state->own_window_id ||
                g_strcmp0(cell->name, "MacOverview") == 0)
                continue;
            guint64 *generation = preview_generation(state, cell->window_id);
            if (!generation || !*generation) continue;
            gboolean already_inflight = g_hash_table_contains(
                state->preview_inflight, GUINT_TO_POINTER(cell->window_id));
            const struct preview_cache_entry *entry = preview_cache_lookup(
                state->preview_cache, cell->window_id);
            if (!already_inflight && (!entry ||
                entry->generation != *generation ||
                entry->state != PREVIEW_CACHE_LIVE)) {
                request_preview(state, cell->window_id, FALSE);
                if (g_hash_table_contains(state->preview_inflight,
                        GUINT_TO_POINTER(cell->window_id))) requested++;
            }
        }
        i3_layout_free(layout);
    }
}

static void request_pending_visible_previews(struct app_state *state)
{
    if (!state || state->closed || !state->visible_workspaces) return;
    GPtrArray *workspaces = g_ptr_array_new_with_free_func(
        (GDestroyNotify)i3_workspace_free);
    GHashTableIter iter;
    gpointer key = NULL;
    g_hash_table_iter_init(&iter, state->visible_workspaces);
    while (g_hash_table_iter_next(&iter, &key, NULL)) {
        struct i3_workspace *workspace = g_try_new0(struct i3_workspace, 1);
        if (!workspace) continue;
        workspace->name = g_strdup(key);
        if (!workspace->name) {
            g_free(workspace);
            continue;
        }
        workspace->visible = TRUE;
        g_ptr_array_add(workspaces, workspace);
    }
    request_visible_previews(state, workspaces);
    g_ptr_array_unref(workspaces);
}

static void preview_surface_done(GObject *source, GAsyncResult *result,
                                 gpointer user_data)
{
    struct preview_surface_context *context = user_data;
    struct app_state *state = g_object_get_data(source, "macoverview-state");
    GError *error = NULL;
    cairo_surface_t *surface = preview_surface_new_finish(result, &error);
    gboolean surface_success = surface != NULL;
    gint64 conversion_elapsed_us = g_get_monotonic_time() -
        context->queued_monotonic_us;
    guint64 *generation = state
        ? preview_generation(state, context->window_id) : NULL;
    if (state) {
        g_hash_table_remove(state->preview_inflight,
                            GUINT_TO_POINTER(context->window_id));
        if (state->outstanding_previews) state->outstanding_previews--;
    }
    if (surface && state && !state->closed && generation &&
        *generation == context->generation) {
        struct preview_image *image = g_try_new0(struct preview_image, 1);
        if (image) {
            image->generation = context->generation;
            image->surface = surface;
            remember_preview_image(state,
                GUINT_TO_POINTER(context->window_id), image);
            queue_window_miniature_draw(state, context->window_id);
            surface = NULL;
        }
    }
    g_debug("preview conversion result for X11 window %u duration-us=%"
            G_GINT64_FORMAT " success=%d", context->window_id,
            conversion_elapsed_us, surface_success && state && !state->closed &&
            generation && *generation == context->generation);
    struct preview_damage_watch *watch = state
        ? damage_watch_for_window(state, context->window_id) : NULL;
    gboolean refresh_dirty = watch && watch->dirty &&
        preview_window_visible(state, context->window_id);
    if (state && !state->closed && generation &&
        *generation != context->generation)
        request_preview(state, context->window_id, TRUE);
    else if (state && !state->closed && refresh_dirty)
        request_preview(state, context->window_id, TRUE);
    request_pending_visible_previews(state);
    if (surface) cairo_surface_destroy(surface);
    g_clear_error(&error);
    g_free(context);
}

static void preview_capture_done(GObject *source, GAsyncResult *result,
                                 gpointer user_data)
{
    (void)source;
    struct preview_capture_context *context = user_data;
    struct app_state *state = g_object_get_data(G_OBJECT(context->window),
                                                 "macoverview-state");
    if (!state) goto done;
    gint64 capture_elapsed_us = g_get_monotonic_time() -
        context->requested_monotonic_us;
    g_debug("preview capture result for X11 window %u duration-us=%"
            G_GINT64_FORMAT, context->window_id, capture_elapsed_us);
    guint64 *current_generation = preview_generation(state,
                                                      context->window_id);
    gboolean surface_pending = FALSE;
    if (!state->closed && current_generation &&
        *current_generation == context->generation) {
        gboolean visible = preview_window_visible(state,
                                                  context->window_id);
        g_debug("preview completion for X11 window %u: present=%d workspace-visible=%d",
                context->window_id, current_generation != NULL, visible);
        GError *error = NULL;
        gboolean stored = preview_provider_capture_visible_store_finish(
            state->preview_cache, result, context->window_id,
            context->generation, visible, &error);
        if (stored) {
            const struct preview_cache_entry *entry = preview_cache_lookup(
                state->preview_cache, context->window_id);
            struct preview_surface_context *surface_context =
                g_try_new0(struct preview_surface_context, 1);
            if (entry && surface_context) {
                surface_context->window_id = context->window_id;
                surface_context->generation = context->generation;
                surface_context->queued_monotonic_us = g_get_monotonic_time();
                preview_surface_new_async(G_OBJECT(context->window), entry,
                    NULL, preview_surface_done, surface_context);
                surface_pending = TRUE;
                g_debug("preview capture stored for X11 window %u (%ux%u, %s)",
                    context->window_id, entry->width, entry->height,
                    entry->state == PREVIEW_CACHE_CACHED ? "cached" : "live");
                if (visible)
                    start_damage_watch(state, context->window_id,
                        context->generation, entry->width, entry->height);
            } else {
                g_free(surface_context);
            }
        }
        g_clear_error(&error);
    } else {
        guint32 captured_id = 0U;
        guint64 captured_generation = 0U;
        guint width = 0U;
        guint height = 0U;
        GError *error = NULL;
        GBytes *pixels = preview_provider_capture_visible_finish(result,
            &captured_id, &captured_generation, &width, &height, &error);
        g_clear_pointer(&pixels, g_bytes_unref);
        g_clear_error(&error);
    }
    if (!surface_pending) {
        g_hash_table_remove(state->preview_inflight,
                            GUINT_TO_POINTER(context->window_id));
        if (state->outstanding_previews) state->outstanding_previews--;
    }
    guint64 *current = preview_generation(state, context->window_id);
    struct preview_damage_watch *watch = damage_watch_for_window(state,
                                                                  context->window_id);
    if (!state->closed && current && *current == context->generation &&
        watch && watch->dirty && preview_window_visible(state,
                                                         context->window_id))
        request_preview(state, context->window_id, TRUE);
    if (!state->closed && current && *current != context->generation) {
        if (preview_window_visible(state, context->window_id))
            request_preview(state, context->window_id, TRUE);
    }
    if (!surface_pending) request_pending_visible_previews(state);
done:
    g_object_unref(context->window);
    g_free(context);
}
#endif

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
    struct i3_layout *layout = i3_layout_build_presentation(workspace,
        I3_LAYOUT_MAX_CELLS, view->state->expanded_layouts
            ? I3_LAYOUT_EXPAND_TABBED_STACKED : I3_LAYOUT_PRESERVE, &error);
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
        if (cell->window_id != 0U &&
            cell->window_id == view->state->own_window_id)
            continue;
        if (cell->width <= 0 || cell->height <= 0) continue;
        gdouble x = 8 + cell->x * x_scale;
        gdouble y = 8 + cell->y * y_scale;
        gdouble cell_width = cell->width * x_scale;
        gdouble cell_height = cell->height * y_scale;
        if (cell_width < 2 || cell_height < 2) continue;
#ifdef HAVE_PREVIEW_PROVIDER
        const struct preview_cache_entry *entry = cell->window_id
            ? preview_cache_lookup(view->state->preview_cache, cell->window_id)
            : NULL;
        struct preview_image *image = cell->window_id
            ? g_hash_table_lookup(view->state->preview_images,
                                  GUINT_TO_POINTER(cell->window_id)) : NULL;
        gboolean has_preview = entry && image && image->surface &&
            image->generation == entry->generation &&
            (entry->state == PREVIEW_CACHE_LIVE ||
             entry->state == PREVIEW_CACHE_CACHED);
        if (has_preview) {
            gint image_width = cairo_image_surface_get_width(image->surface);
            gint image_height = cairo_image_surface_get_height(image->surface);
            /* Keep the captured client aspect ratio inside its i3 cell. The
             * client can differ from the container rectangle (decorations,
             * tabbed/stacked layouts, or transient geometry), so scaling each
             * axis independently makes screenshots look stretched. */
            gdouble available_width = cell_width - 4;
            gdouble available_height = cell_height - 4;
            struct preview_fit_rect fit = {0};
            if (!preview_surface_fit(available_width, available_height,
                                     image_width, image_height, &fit))
                continue;
            cairo_save(cr);
            cairo_rectangle(cr, x + 2, y + 2, available_width,
                            available_height);
            cairo_clip(cr);
            cairo_translate(cr, x + 2 + fit.x, y + 2 + fit.y);
            cairo_scale(cr, fit.width / image_width,
                        fit.height / image_height);
            cairo_set_source_surface(cr, image->surface, 0, 0);
            cairo_paint(cr);
            cairo_restore(cr);
            g_debug("drew %s GTK thumbnail for X11 window %u",
                entry->state == PREVIEW_CACHE_CACHED ? "cached" : "live",
                cell->window_id);
        } else
#endif
        {
            cairo_rectangle(cr, x + 2, y + 2, cell_width - 4,
                            cell_height - 4);
            if (foreground > 0.5) cairo_set_source_rgb(cr, 0.28, 0.32, 0.38);
            else cairo_set_source_rgb(cr, 0.87, 0.89, 0.92);
            cairo_fill(cr);
        }
        cairo_rectangle(cr, x + 2, y + 2, cell_width - 4, cell_height - 4);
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

static void layout_preview_clicked(GtkGestureClick *gesture, gint n_press,
                                   gdouble x, gdouble y,
                                   gpointer user_data)
{
    if (n_press != 1) return;
    struct workspace_view *view = user_data;
    struct app_state *state = view ? view->state : NULL;
    if (!state || state->closed || !state->session || !state->tree) return;
    struct i3_tree_node *workspace = find_workspace(state->tree, view->name, 0U);
    if (!workspace) return;
    GtkWidget *widget = gtk_event_controller_get_widget(
        GTK_EVENT_CONTROLLER(gesture));
    GError *error = NULL;
    struct i3_layout *layout = i3_layout_build_presentation(workspace,
        I3_LAYOUT_MAX_CELLS, state->expanded_layouts
            ? I3_LAYOUT_EXPAND_TABBED_STACKED : I3_LAYOUT_PRESERVE, &error);
    if (!layout) {
        set_status(state, error ? error->message :
                   "Could not select the previewed window.");
        g_clear_error(&error);
        return;
    }
    gint64 node_id = i3_layout_hit_test(layout, gtk_widget_get_width(widget),
                                        gtk_widget_get_height(widget), x, y);
    const struct i3_layout_cell *selected = NULL;
    for (guint i = 0U; i < layout->cells->len; i++) {
        const struct i3_layout_cell *cell = g_ptr_array_index(layout->cells, i);
        if (cell->node_id == node_id) {
            selected = cell;
            break;
        }
    }
    if (!selected || selected->node_id <= 0 ||
        selected->node_id == state->own_con_id ||
        (state->own_window_id != 0U &&
         selected->window_id == state->own_window_id)) {
        i3_layout_free(layout);
        return;
    }
    const gchar *source_workspace = find_node_workspace(state->tree,
        selected->node_id, NULL, 0U);
    if (!source_workspace) {
        i3_layout_free(layout);
        set_status(state, "The selected window is no longer in the i3 layout.");
        return;
    }
    struct move_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        i3_layout_free(layout);
        set_status(state, "Not enough memory to request window focus.");
        return;
    }
    context->window = g_object_ref(state->window);
    context->target_name = display_name(selected->name);
    gint64 selected_node_id = selected->node_id;
    i3_layout_free(layout);
    if (!context->target_name) {
        context->target_name = try_strdup("window");
    }
    if (!context->target_name) {
        g_object_unref(context->window);
        g_free(context);
        set_status(state, "Not enough memory to describe the selected window.");
        return;
    }
    gchar *message = g_strdup_printf("Focusing %s…", context->target_name);
    set_status(state, message ? message : "Focusing selected window…");
    g_free(message);
    i3_workspace_session_focus_node_async(state->session, selected_node_id,
                                           node_focus_done, context);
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
    struct i3_layout *layout = i3_layout_build_presentation(workspace,
        I3_LAYOUT_MAX_CELLS, view->state->expanded_layouts
            ? I3_LAYOUT_EXPAND_TABBED_STACKED : I3_LAYOUT_PRESERVE, &error);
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
    if (state->input_after_paint_handler && state->input_frame_clock)
        g_signal_handler_disconnect(state->input_frame_clock,
                                    state->input_after_paint_handler);
    g_clear_object(&state->input_frame_clock);
    g_clear_pointer(&state->spaces_buttons, g_hash_table_unref);
    g_clear_pointer(&state->spaces_groups, g_hash_table_unref);
    i3_tree_node_free(state->tree);
#ifdef HAVE_PREVIEW_PROVIDER
    if (state->damage_source) {
        g_source_remove(state->damage_source);
        state->damage_source = 0U;
    }
    if (state->damage_idle_source) {
        g_source_remove(state->damage_idle_source);
        state->damage_idle_source = 0U;
    }
    if (state->damage_connection && state->damage_watches) {
        GHashTableIter damage_iter;
        gpointer damage_value = NULL;
        g_hash_table_iter_init(&damage_iter, state->damage_watches);
        while (g_hash_table_iter_next(&damage_iter, NULL, &damage_value)) {
            struct preview_damage_watch *watch = damage_value;
            preview_x11_destroy_damage(state->damage_connection,
                                       watch->damage);
        }
    }
    g_clear_pointer(&state->damage_watches, g_hash_table_unref);
    if (state->damage_connection) {
        xcb_disconnect(state->damage_connection);
        state->damage_connection = NULL;
    }
    g_clear_object(&state->preview_cancellable);
    g_clear_pointer(&state->preview_cache, preview_cache_free);
    g_clear_pointer(&state->preview_generations, g_hash_table_unref);
    g_clear_pointer(&state->visible_workspaces, g_hash_table_unref);
    g_clear_pointer(&state->preview_inflight, g_hash_table_unref);
    g_clear_pointer(&state->preview_images, g_hash_table_unref);
    g_clear_pointer(&state->preview_image_order, g_queue_free);
#endif
    g_free(state);
}

struct float_request_context {
    GtkWindow *window;
    gint64 con_id;
};

static void overview_float_done(gboolean success, const GError *error,
                                gpointer user_data)
{
    struct float_request_context *context = user_data;
    struct app_state *state = g_object_get_data(G_OBJECT(context->window),
                                                 "macoverview-state");
    if (g_getenv("MACOVERVIEW_UI_DIAGNOSTICS"))
        g_message("presentation command con_id=%" G_GINT64_FORMAT
                  " floating=%d success=%d", context->con_id,
                  state ? state->floating_presentation : -1, success);
    if (state && state->float_requested_con_id == context->con_id) {
        if (!success) {
            state->float_requested_con_id = 0;
            if (!state->closed)
                set_status(state, error ? error->message :
                           "i3 could not float the MacOverview window");
        }
    }
    g_object_unref(context->window);
    g_free(context);
}

static void ensure_overview_floating(struct app_state *state)
{
    if (!state || state->closed || state->own_con_id <= 0 || !state->session ||
        (state->float_requested_con_id == state->own_con_id &&
         state->float_request_value == state->floating_presentation))
        return;
    struct float_request_context *context = g_try_new0(
        struct float_request_context, 1);
    if (!context) return;
    context->window = g_object_ref(state->window);
    context->con_id = state->own_con_id;
    state->float_requested_con_id = state->own_con_id;
    state->float_request_value = state->floating_presentation;
    if (state->floating_presentation)
        i3_workspace_session_float_node_async(state->session, context->con_id,
            overview_float_done, context);
    else
        i3_workspace_session_tile_node_async(state->session, context->con_id,
            overview_float_done, context);
}

static const struct i3_workspace *find_workspace_info(
    const GPtrArray *workspaces, const gchar *name)
{
    for (guint i = 0; workspaces && i < workspaces->len; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index(
            (GPtrArray *)workspaces, i);
        if (g_strcmp0(workspace->name, name) == 0) return workspace;
    }
    return NULL;
}

static void refresh_workspace_focus_rows(struct app_state *state,
                                        const GPtrArray *workspaces)
{
    GtkListBoxRow *focused_row = NULL;
    for (GtkWidget *row = gtk_widget_get_first_child(state->workspace_list);
         row; row = gtk_widget_get_next_sibling(row)) {
        const gchar *name = g_object_get_data(G_OBJECT(row), "workspace-name");
        const struct i3_workspace *workspace = find_workspace_info(workspaces,
                                                                    name);
        if (!workspace) continue;
        gboolean old_focused = GPOINTER_TO_INT(g_object_get_data(
            G_OBJECT(row), "workspace-focused")) != 0;
        g_object_set_data(G_OBJECT(row), "workspace-focused",
                          GINT_TO_POINTER(workspace->focused));
        GtkWidget *card = gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(row));
        GtkWidget *label = card ? gtk_widget_get_first_child(card) : NULL;
        if (GTK_IS_LABEL(label)) {
            gchar *text = g_strdup_printf("%s%s%s%s",
                workspace->focused ? "●  " : "○  ",
                workspace->name ? workspace->name : "(unnamed)",
                workspace->output && workspace->output[0] ? "    ·    " : "",
                workspace->output && workspace->output[0]
                    ? workspace->output : "");
            if (text && g_strcmp0(gtk_label_get_text(GTK_LABEL(label)), text))
                gtk_label_set_text(GTK_LABEL(label), text);
            g_free(text);
        }
        if (old_focused != workspace->focused && card && label) {
            GtkWidget *layout = gtk_widget_get_next_sibling(label);
            if (GTK_IS_DRAWING_AREA(layout))
                gtk_widget_queue_draw(layout);
        }
        if (workspace->focused) focused_row = GTK_LIST_BOX_ROW(row);
    }
    if (!state->row_selected_handler) return;
    g_signal_handler_block(state->workspace_list,
                           state->row_selected_handler);
    if (focused_row)
        gtk_list_box_select_row(GTK_LIST_BOX(state->workspace_list),
                                focused_row);
    else
        gtk_list_box_unselect_all(GTK_LIST_BOX(state->workspace_list));
    g_signal_handler_unblock(state->workspace_list,
                             state->row_selected_handler);
}

static void reconcile_spaces_strip(struct app_state *state,
                                   const GPtrArray *workspaces)
{
    if (!state || !state->spaces_strip || !state->spaces_buttons ||
        !state->spaces_groups)
        return;

    GHashTable *current_outputs = g_hash_table_new_full(g_str_hash,
        g_str_equal, g_free, NULL);
    guint groups_created = 0U;
    guint buttons_created = 0U;
    guint buttons_retained = 0U;
    for (guint i = 0; workspaces && i < workspaces->len; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index(
            (GPtrArray *)workspaces, i);
        if (!workspace->name || !*workspace->name)
            continue;
        const gchar *output = workspace->output && workspace->output[0]
            ? workspace->output : "Unassigned";
        g_hash_table_add(current_outputs, g_strdup(output));
    }

    GHashTableIter button_iter;
    gpointer key = NULL;
    gpointer value = NULL;
    g_hash_table_iter_init(&button_iter, state->spaces_buttons);
    while (g_hash_table_iter_next(&button_iter, &key, &value)) {
        if (find_workspace_info(workspaces, key))
            continue;
        GtkWidget *button = value;
        GtkWidget *parent = gtk_widget_get_parent(button);
        if (parent && GTK_IS_BOX(parent))
            gtk_box_remove(GTK_BOX(parent), button);
        g_hash_table_iter_remove(&button_iter);
    }

    GHashTableIter group_iter;
    g_hash_table_iter_init(&group_iter, state->spaces_groups);
    while (g_hash_table_iter_next(&group_iter, NULL, &value)) {
        struct spaces_group *group = value;
        group->previous_button = NULL;
        group->seen = FALSE;
    }

    GtkWidget *previous_group = NULL;
    for (guint i = 0; workspaces && i < workspaces->len; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index(
            (GPtrArray *)workspaces, i);
        if (!workspace->name || !*workspace->name)
            continue;
        const gchar *output = workspace->output && workspace->output[0]
            ? workspace->output : "Unassigned";
        struct spaces_group *group = g_hash_table_lookup(
            state->spaces_groups, output);
        if (!group) {
            groups_created++;
            group = g_new0(struct spaces_group, 1);
            group->frame = gtk_frame_new(NULL);
            GtkWidget *contents = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
            GtkWidget *heading = gtk_label_new(output);
            gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
            gtk_widget_add_css_class(heading, "heading");
            gtk_widget_set_margin_start(heading, 6);
            group->button_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_box_append(GTK_BOX(contents), heading);
            gtk_box_append(GTK_BOX(contents), group->button_row);
            gtk_frame_set_child(GTK_FRAME(group->frame), contents);
            gtk_widget_add_css_class(group->frame, "card");
            gtk_box_append(GTK_BOX(state->spaces_strip), group->frame);
            g_hash_table_insert(state->spaces_groups, g_strdup(output), group);
        }
        GtkWidget *heading = gtk_widget_get_first_child(
            gtk_frame_get_child(GTK_FRAME(group->frame)));
        if (GTK_IS_LABEL(heading) &&
            g_strcmp0(gtk_label_get_text(GTK_LABEL(heading)), output) != 0)
            gtk_label_set_text(GTK_LABEL(heading), output);
        if (!group->seen) {
            if (gtk_widget_get_prev_sibling(group->frame) != previous_group)
                gtk_box_reorder_child_after(GTK_BOX(state->spaces_strip),
                    group->frame, previous_group);
            group->seen = TRUE;
            previous_group = group->frame;
        }

        GtkWidget *button = g_hash_table_lookup(state->spaces_buttons,
                                                workspace->name);
        if (!button) {
            buttons_created++;
            button = gtk_button_new();
            gtk_widget_add_css_class(button, "pill");
            g_object_set_data_full(G_OBJECT(button), "workspace-name",
                                   g_strdup(workspace->name), g_free);
            g_signal_connect(button, "clicked",
                G_CALLBACK(workspace_strip_clicked), state);
            g_hash_table_insert(state->spaces_buttons,
                g_strdup(workspace->name), button);
        } else
            buttons_retained++;
        GtkWidget *old_parent = gtk_widget_get_parent(button);
        if (old_parent != group->button_row) {
            g_object_ref(button);
            if (old_parent && GTK_IS_BOX(old_parent))
                gtk_box_remove(GTK_BOX(old_parent), button);
            gtk_box_append(GTK_BOX(group->button_row), button);
            g_object_unref(button);
        }
        struct i3_tree_node *workspace_node = find_workspace(state->tree,
            workspace->name, 0U);
        g_object_set_data_full(G_OBJECT(button), "workspace-search-text",
            i3_search_workspace_text(workspace_node), g_free);
        gchar *label = g_strdup_printf("%s  %s%s%s",
            workspace->focused ? "●" : "○", workspace->name,
            workspace->output && workspace->output[0] ? "  ·  " : "",
            workspace->output && workspace->output[0]
                ? workspace->output : "");
        gtk_button_set_label(GTK_BUTTON(button), label ? label :
                             workspace->name);
        g_free(label);
        if (workspace->focused)
            gtk_widget_add_css_class(button, "suggested-action");
        else
            gtk_widget_remove_css_class(button, "suggested-action");
        g_object_set_data(G_OBJECT(button), "workspace-focused",
                          GINT_TO_POINTER(workspace->focused));
        gchar *tooltip = g_strdup_printf("Switch to %s%s%s",
            workspace->name,
            workspace->output && workspace->output[0] ? " on " : "",
            workspace->output && workspace->output[0]
                ? workspace->output : "");
        if (tooltip)
            gtk_widget_set_tooltip_text(button, tooltip);
        g_free(tooltip);
        if (gtk_widget_get_prev_sibling(button) != group->previous_button)
            gtk_box_reorder_child_after(GTK_BOX(group->button_row), button,
                                        group->previous_button);
        group->previous_button = button;
    }

    g_hash_table_iter_init(&group_iter, state->spaces_groups);
    while (g_hash_table_iter_next(&group_iter, &key, &value)) {
        if (g_hash_table_contains(current_outputs, key))
            continue;
        struct spaces_group *group = value;
        gtk_box_remove(GTK_BOX(state->spaces_strip), group->frame);
        g_hash_table_iter_remove(&group_iter);
    }
    g_hash_table_unref(current_outputs);
    if (state->ui_diagnostics)
        g_message("Spaces reconciliation outputs=%u output-panels-created=%u "
                  "buttons=%u buttons-created=%u buttons-retained=%u",
            g_hash_table_size(state->spaces_groups), groups_created,
            g_hash_table_size(state->spaces_buttons), buttons_created,
            buttons_retained);
    refresh_spaces_filter(state);
}

static void refresh_spaces_filter(struct app_state *state)
{
    if (!state || !state->spaces_strip || !state->search_entry)
        return;
    const gchar *query = gtk_editable_get_text(
        GTK_EDITABLE(state->search_entry));
    const gboolean query_empty = !query || !query[0];
    GHashTableIter button_iter;
    gpointer value = NULL;
    g_hash_table_iter_init(&button_iter, state->spaces_buttons);
    while (g_hash_table_iter_next(&button_iter, NULL, &value)) {
        GtkWidget *button = value;
        const gchar *search_text = g_object_get_data(G_OBJECT(button),
                                                      "workspace-search-text");
        gtk_widget_set_visible(button, query_empty || (search_text &&
            i3_search_text_matches(search_text, query)));
    }
    GHashTableIter group_iter;
    g_hash_table_iter_init(&group_iter, state->spaces_groups);
    while (g_hash_table_iter_next(&group_iter, NULL, &value)) {
        struct spaces_group *group = value;
        gboolean any_visible = FALSE;
        for (GtkWidget *button = gtk_widget_get_first_child(group->button_row);
             button; button = gtk_widget_get_next_sibling(button))
            any_visible |= gtk_widget_get_visible(button);
        gtk_widget_set_visible(group->frame, any_visible);
    }
}

static GtkWidget *build_workspace_card(struct app_state *state,
                                       const struct i3_workspace *workspace,
                                       struct i3_tree_node *workspace_node)
{
    gchar *text = g_strdup_printf("%s%s%s%s",
        workspace->focused ? "●  " : "○  ",
        workspace->name ? workspace->name : "(unnamed)",
        workspace->output && workspace->output[0] ? "    ·    " : "",
        workspace->output && workspace->output[0] ? workspace->output : "");
    GtkWidget *label = gtk_label_new(text ? text : "Workspace");
    g_free(text);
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
            g_object_set_data(G_OBJECT(layout), "macoverview-workspace-view",
                              view);
            GtkDragSource *source = gtk_drag_source_new();
            gtk_drag_source_set_actions(source, GDK_ACTION_MOVE);
            g_signal_connect(source, "prepare", G_CALLBACK(drag_prepare), view);
            gtk_widget_add_controller(layout, GTK_EVENT_CONTROLLER(source));
            GtkGesture *click = gtk_gesture_click_new();
            gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click),
                                          GDK_BUTTON_PRIMARY);
            /* Wait for a completed click; focusing on press would race the
             * GtkDragSource and close the overview before a drag can start. */
            g_signal_connect(click, "released",
                G_CALLBACK(layout_preview_clicked), view);
            gtk_widget_add_controller(layout, GTK_EVENT_CONTROLLER(click));
        } else {
            g_free(view);
        }
    }
    gtk_box_append(GTK_BOX(card), layout);

    if (!workspace_node) return card;
    GError *layout_error = NULL;
    struct i3_layout *window_layout = i3_layout_build(workspace_node,
        I3_LAYOUT_MAX_CELLS, &layout_error);
    g_clear_error(&layout_error);
    if (!window_layout) return card;

    GtkWidget *window_buttons = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(window_buttons),
                                    GTK_SELECTION_NONE);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(window_buttons), 3);
    const guint total_windows = i3_layout_count_except_window(window_layout,
        state->own_window_id);
    const guint count = MIN(total_windows, 12U);
    guint added = 0U;
    for (guint n = 0U; n < window_layout->cells->len && added < count; n++) {
        const struct i3_layout_cell *cell = g_ptr_array_index(
            window_layout->cells, n);
        if (state->own_window_id != 0U &&
            cell->window_id == state->own_window_id)
            continue;
        struct node_focus_data *focus = g_try_malloc0(sizeof(*focus));
        if (!focus) continue;
        focus->node_id = cell->node_id;
        focus->window_id = cell->window_id;
        focus->name = display_name(cell->name);
        if (!focus->name) {
            g_free(focus);
            continue;
        }
        GtkWidget *focus_button = gtk_button_new_with_label(focus->name);
        GtkWidget *button_label = gtk_button_get_child(GTK_BUTTON(focus_button));
        gtk_label_set_max_width_chars(GTK_LABEL(button_label), 24);
        gtk_label_set_ellipsize(GTK_LABEL(button_label), PANGO_ELLIPSIZE_END);
        g_object_set_data_full(G_OBJECT(focus_button), "node-focus-data",
                               focus, node_focus_data_free);
        g_signal_connect(focus_button, "clicked",
                         G_CALLBACK(focus_window_clicked), state);
        GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_append(GTK_BOX(actions), focus_button);
        if (g_strcmp0(focus->name, "MacOverview") != 0) {
            struct node_focus_data *move = g_try_malloc0(sizeof(*move));
            if (move) {
                move->node_id = focus->node_id;
                move->name = try_strdup(focus->name);
            }
            if (move && move->name) {
                GtkWidget *move_button = gtk_button_new_with_label("Move");
                gchar *tooltip = g_strdup_printf(
                    "Move %s to the selected workspace", focus->name);
                if (tooltip) {
                    gtk_widget_set_tooltip_text(move_button, tooltip);
                    g_free(tooltip);
                }
                g_object_set_data_full(G_OBJECT(move_button), "node-focus-data",
                    move, node_focus_data_free);
                g_signal_connect(move_button, "clicked",
                    G_CALLBACK(move_window_clicked), state);
                gtk_box_append(GTK_BOX(actions), move_button);
            } else if (move) {
                node_focus_data_free(move);
            }
        }
        gtk_flow_box_append(GTK_FLOW_BOX(window_buttons), actions);
        added++;
    }
    if (total_windows > count) {
        gchar *more = g_strdup_printf("%u more windows",
            total_windows - count);
        gtk_flow_box_append(GTK_FLOW_BOX(window_buttons),
            gtk_label_new(more ? more : "More windows"));
        g_free(more);
    }
    gtk_box_append(GTK_BOX(card), window_buttons);
    i3_layout_free(window_layout);
    return card;
}

static void configure_workspace_row(GtkWidget *row,
                                    const struct i3_workspace *workspace,
                                    const struct i3_tree_node *workspace_node,
                                    struct app_state *state)
{
    g_object_set_data_full(G_OBJECT(row), "workspace-name",
        try_strdup(workspace->name), g_free);
    g_object_set_data(G_OBJECT(row), "workspace-focused",
                      GINT_TO_POINTER(workspace->focused));
    gchar *search_text = i3_search_workspace_text(workspace_node);
    g_object_set_data_full(G_OBJECT(row), "workspace-search-text",
                           search_text, g_free);
    g_object_set_data(G_OBJECT(row), "workspace-app-state", state);
    if (!g_object_get_data(G_OBJECT(row), "workspace-drop-target")) {
        GtkDropTarget *target = gtk_drop_target_new(G_TYPE_INT64,
                                                    GDK_ACTION_MOVE);
        g_signal_connect(target, "drop", G_CALLBACK(workspace_drop), row);
        gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(target));
        g_object_set_data(G_OBJECT(row), "workspace-drop-target", target);
    }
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
    struct i3_tree_node *old_tree = state->tree;
    gboolean structure_unchanged = old_tree &&
        tree_structure_equal(old_tree, new_tree, 0U);
    state->tree = new_tree;
    struct i3_tree_node *self = find_overview_window(state->tree, 0U);
    state->own_con_id = self ? self->id : 0;
    state->own_window_id = self ? self->window_id : 0U;
    ensure_overview_floating(state);
    reconcile_spaces_strip(state, workspaces);
#ifdef HAVE_PREVIEW_PROVIDER
    if (state->preview_cache) {
        update_visible_workspaces(state, workspaces);
        reconcile_preview_generations(state);
        reconcile_preview_visibility(state);
        reconcile_damage_watches(state);
    }
#endif
    if (structure_unchanged) {
        if (state->ui_diagnostics)
            g_message("workspace reconciliation=incremental rows=preserved");
        refresh_workspace_focus_rows(state, workspaces);
        queue_drawing_areas(state->workspace_list);
#ifdef HAVE_PREVIEW_PROVIDER
        if (state->preview_cache) request_visible_previews(state, workspaces);
#endif
        set_status(state, "Connected to i3 · workspace data is current");
        i3_tree_node_free(old_tree);
        return;
    }
    guint rows_preserved = 0U;
    guint rows_rebuilt = 0U;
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

    /* Drop removed workspace rows, retaining every surviving row object so
     * scroll position, pointer hover and selection stay attached to the same
     * workspace when an unrelated tree branch changes. */
    for (GtkWidget *row = gtk_widget_get_first_child(state->workspace_list);
         row;) {
        GtkWidget *next = gtk_widget_get_next_sibling(row);
        const gchar *name = g_object_get_data(G_OBJECT(row), "workspace-name");
        gboolean found = !name && workspaces->len == 0U;
        for (guint i = 0; name && i < workspaces->len; i++) {
            const struct i3_workspace *candidate = g_ptr_array_index(
                (GPtrArray *)workspaces, i);
            if (g_strcmp0(candidate->name, name) == 0) {
                found = TRUE;
                break;
            }
        }
        if (!found) gtk_list_box_remove(GTK_LIST_BOX(state->workspace_list), row);
        row = next;
    }
    for (guint i = 0; i < workspaces->len; i++) {
        const struct i3_workspace *workspace = g_ptr_array_index(
            (GPtrArray *)workspaces, i);
        struct i3_tree_node *workspace_node = find_workspace(state->tree,
            workspace->name, 0U);
        GtkWidget *row = NULL;
        for (GtkWidget *candidate = gtk_widget_get_first_child(
                 state->workspace_list); candidate;
             candidate = gtk_widget_get_next_sibling(candidate)) {
            if (g_strcmp0(g_object_get_data(G_OBJECT(candidate),
                    "workspace-name"), workspace->name) == 0) {
                row = candidate;
                break;
            }
        }
        struct i3_tree_node *previous_node = old_tree
            ? find_workspace(old_tree, workspace->name, 0U) : NULL;
        const gboolean unchanged = row && previous_node && workspace_node &&
            tree_structure_equal(previous_node, workspace_node, 0U);
        if (row && unchanged) {
            GtkWidget *card = gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(row));
            GtkWidget *label = card ? gtk_widget_get_first_child(card) : NULL;
            gchar *text = g_strdup_printf("%s%s%s%s",
                workspace->focused ? "●  " : "○  ",
                workspace->name ? workspace->name : "(unnamed)",
                workspace->output && workspace->output[0] ? "    ·    " : "",
                workspace->output && workspace->output[0]
                    ? workspace->output : "");
            if (GTK_IS_LABEL(label) && text &&
                g_strcmp0(gtk_label_get_text(GTK_LABEL(label)), text) != 0)
                gtk_label_set_text(GTK_LABEL(label), text);
            g_free(text);
            GtkWidget *layout = label ? gtk_widget_get_next_sibling(label) : NULL;
            if (GTK_IS_DRAWING_AREA(layout)) gtk_widget_queue_draw(layout);
            configure_workspace_row(row, workspace, workspace_node, state);
            rows_preserved++;
            if (state->ui_diagnostics)
                g_message("workspace row name=\"%s\" action=preserved row=%p",
                    workspace->name ? workspace->name : "(unnamed)",
                    (void *)row);
        } else {
            GtkWidget *card = build_workspace_card(state, workspace,
                                                    workspace_node);
            const gboolean existed = row != NULL;
            if (row) {
                gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), card);
            } else {
                gtk_list_box_append(GTK_LIST_BOX(state->workspace_list), card);
                row = gtk_widget_get_parent(card);
            }
            if (row) configure_workspace_row(row, workspace, workspace_node,
                                              state);
            rows_rebuilt++;
            if (state->ui_diagnostics && row)
                g_message("workspace row name=\"%s\" action=%s row=%p",
                    workspace->name ? workspace->name : "(unnamed)",
                    existed ? "refreshed" : "created", (void *)row);
        }
    }
    if (workspaces->len == 0 &&
        !gtk_widget_get_first_child(state->workspace_list)) {
        GtkWidget *empty = gtk_label_new("i3 has no workspaces to display.");
        gtk_widget_set_margin_top(empty, 16);
        gtk_list_box_append(GTK_LIST_BOX(state->workspace_list), empty);
    }
    refresh_workspace_focus_rows(state, workspaces);
    if (state->ui_diagnostics)
        g_message("workspace reconciliation=keyed preserved=%u rebuilt=%u",
                  rows_preserved, rows_rebuilt);
    gtk_list_box_invalidate_filter(GTK_LIST_BOX(state->workspace_list));
#ifdef HAVE_PREVIEW_PROVIDER
    if (state->preview_cache) request_visible_previews(state, workspaces);
#endif
    set_status(state, "Connected to i3 · workspace data is current");
    i3_tree_node_free(old_tree);
}

static void session_state_changed(enum i3_workspace_session_state session_state,
                                  gpointer user_data)
{
    struct app_state *state = user_data;
    if (state->closed) return;
    if (session_state == I3_WORKSPACE_SESSION_OFFLINE) {
#ifdef HAVE_PREVIEW_PROVIDER
        reset_preview_epoch(state);
#endif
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

static void focus_workspace(struct app_state *state, const gchar *name)
{
    if (!state || !state->session || !name || !*name) {
        if (state && !state->session)
            set_status(state, "i3 is not connected.");
        return;
    }
    struct focus_context *context = g_try_malloc0(sizeof(*context));
    if (!context) {
        set_status(state, "Not enough memory to request workspace focus.");
        return;
    }
    context->window = g_object_ref(state->window);
    context->workspace_name = try_strdup(name);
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

static void workspace_strip_clicked(GtkButton *button, gpointer user_data)
{
    struct app_state *state = user_data;
    const gchar *name = g_object_get_data(G_OBJECT(button), "workspace-name");
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),
                                          "workspace-focused")))
        return;
    focus_workspace(state, name);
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
    if (state->ui_diagnostics)
        g_message("workspace row-selected name=\"%s\"", name);
    focus_workspace(state, name);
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
    struct app_state *state = user_data;
    if (state->animation_enabled && !state->animation_closing) {
        start_overview_animation(GTK_WIDGET(window), state, TRUE);
        return TRUE;
    }
    state->closed = TRUE;
#ifdef HAVE_PREVIEW_PROVIDER
    if (state->preview_cancellable)
        g_cancellable_cancel(state->preview_cancellable);
    if (state->damage_source) {
        g_source_remove(state->damage_source);
        state->damage_source = 0U;
    }
    if (state->damage_idle_source) {
        g_source_remove(state->damage_idle_source);
        state->damage_idle_source = 0U;
    }
#endif
    if (state->session) {
        i3_workspace_session_free(state->session);
        state->session = NULL;
    }
    return FALSE;
}

static void activate(GtkApplication *application, gpointer user_data)
{
    (void)user_data;
    GList *existing = gtk_application_get_windows(application);
    if (existing) {
        gtk_window_present(GTK_WINDOW(existing->data));
        return;
    }
    GtkWidget *window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(window), "MacOverview");
    gtk_window_set_default_size(GTK_WINDOW(window),
        classic_presentation_requested ? 680 : 1120,
        classic_presentation_requested ? 520 : 760);
    gtk_window_set_decorated(GTK_WINDOW(window),
                             classic_presentation_requested);

    struct app_state *state = g_new0(struct app_state, 1);
    state->window = GTK_WINDOW(window);
    state->spaces_buttons = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                   g_free, NULL);
    state->spaces_groups = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                  g_free, g_free);
    state->floating_presentation = !classic_presentation_requested;
    state->ui_diagnostics =
        g_strcmp0(g_getenv("MACOVERVIEW_UI_DIAGNOSTICS"), "1") == 0;
    GtkSettings *settings = gtk_widget_get_settings(window);
    gboolean animations_enabled = TRUE;
    if (settings) g_object_get(settings, "gtk-enable-animations",
                               &animations_enabled, NULL);
    state->animation_enabled = animations_enabled;
    state->frame_metrics_enabled =
        g_strcmp0(g_getenv("MACOVERVIEW_FRAME_METRICS"), "1") == 0;
    if (state->animation_enabled) gtk_widget_set_opacity(window, 0.0);
#ifdef HAVE_PREVIEW_PROVIDER
    state->preview_cache = preview_cache_new();
    state->preview_cancellable = g_cancellable_new();
    state->preview_generations = g_hash_table_new_full(g_direct_hash,
        g_direct_equal, NULL, g_free);
    state->visible_workspaces = g_hash_table_new_full(g_str_hash,
        g_str_equal, g_free, NULL);
    state->preview_inflight = g_hash_table_new(g_direct_hash, g_direct_equal);
    state->preview_images = g_hash_table_new_full(g_direct_hash,
        g_direct_equal, NULL, preview_image_free);
    state->preview_image_order = g_queue_new();
    state->damage_watches = g_hash_table_new_full(g_direct_hash,
        g_direct_equal, NULL, g_free);
    int screen_number = 0;
    state->damage_connection = xcb_connect(NULL, &screen_number);
    (void)screen_number;
    if (state->damage_connection &&
        !xcb_connection_has_error(state->damage_connection)) {
        const xcb_query_extension_reply_t *damage_extension =
            xcb_get_extension_data(state->damage_connection, &xcb_damage_id);
        gint damage_fd = xcb_get_file_descriptor(state->damage_connection);
        if (damage_extension && damage_extension->present && damage_fd >= 0) {
            state->damage_event_base = damage_extension->first_event;
            state->damage_source = g_unix_fd_add(damage_fd,
                G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL,
                preview_damage_ready, state);
        } else {
            xcb_disconnect(state->damage_connection);
            state->damage_connection = NULL;
        }
    } else if (state->damage_connection) {
        xcb_disconnect(state->damage_connection);
        state->damage_connection = NULL;
    }
#endif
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

    GtkWidget *expanded_layouts = gtk_toggle_button_new_with_label(
        "Expand tabbed and stacked windows");
    gtk_widget_set_tooltip_text(expanded_layouts,
        "Show tabbed and stacked windows as separate previews without changing i3 layouts.");
    g_signal_connect(expanded_layouts, "toggled",
        G_CALLBACK(expanded_layouts_toggled), state);
    gtk_box_append(GTK_BOX(box), expanded_layouts);

    state->status = gtk_label_new("Starting MacOverview…");
    gtk_label_set_xalign(GTK_LABEL(state->status), 0.0f);
    gtk_widget_add_css_class(state->status, "dim-label");
    gtk_box_append(GTK_BOX(box), state->status);

    GtkWidget *hint = gtk_label_new("Select a workspace with ↑/↓ or the pointer to switch.");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_box_append(GTK_BOX(box), hint);

    GtkWidget *spaces_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(spaces_scroller),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_widget_set_hexpand(spaces_scroller, TRUE);
    state->spaces_strip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(state->spaces_strip, GTK_ALIGN_START);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(spaces_scroller),
                                  state->spaces_strip);
    gtk_box_append(GTK_BOX(box), spaces_scroller);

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
    state->row_selected_handler = g_signal_connect(state->workspace_list,
        "row-selected", G_CALLBACK(workspace_row_selected), state);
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
    if (state->animation_enabled)
        start_overview_animation(window, state, FALSE);
    discover_i3_socket(GTK_WINDOW(window));
}

static int application_command_line(GApplication *application,
                                    GApplicationCommandLine *command_line,
                                    gpointer user_data)
{
    (void)user_data;
    gint argc = 0;
    gchar **argv = g_application_command_line_get_arguments(command_line,
                                                              &argc);
    gboolean toggle = FALSE;
    for (gint i = 1; i < argc; i++) {
        if (g_strcmp0(argv[i], "--toggle") == 0) toggle = TRUE;
        else if (g_strcmp0(argv[i], "--classic") == 0)
            classic_presentation_requested = TRUE;
        else if (g_strcmp0(argv[i], "--overlay") == 0)
            classic_presentation_requested = FALSE;
        else if (g_strcmp0(argv[i], "--help") == 0 ||
                 g_strcmp0(argv[i], "-h") == 0) {
            g_application_command_line_print(command_line,
                "Usage: mac-overview [--toggle] [--classic|--overlay]\n"
                "Open MacOverview; --classic keeps the tiled manager, while\n"
                "--overlay uses a floating pointer-first surface.\n");
            g_strfreev(argv);
            return 0;
        } else {
            g_application_command_line_printerr(command_line,
                "Unknown option: %s\n", argv[i]);
            g_strfreev(argv);
            return 2;
        }
    }
    g_strfreev(argv);

    GList *windows = gtk_application_get_windows(GTK_APPLICATION(application));
    GtkWindow *window = windows ? GTK_WINDOW(windows->data) : NULL;
    if (window) {
        struct app_state *state = g_object_get_data(G_OBJECT(window),
                                                    "macoverview-state");
        if (state && state->floating_presentation ==
                classic_presentation_requested) {
            state->floating_presentation = !classic_presentation_requested;
            gtk_window_set_decorated(window, !state->floating_presentation);
            ensure_overview_floating(state);
        }
    }
    if (toggle && window && gtk_widget_get_visible(GTK_WIDGET(window))) {
        struct app_state *state = g_object_get_data(G_OBJECT(window),
                                                    "macoverview-state");
        if (state && state->animation_closing)
            start_overview_animation(GTK_WIDGET(window), state, FALSE);
        else
            gtk_window_close(window);
    } else if (window)
        gtk_window_present(window);
    else
        g_application_activate(application);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (g_strcmp0(argv[1], "--help") == 0 ||
                      g_strcmp0(argv[1], "-h") == 0)) {
        g_print("Usage: mac-overview [--toggle] [--classic|--overlay]\n"
                "Open MacOverview; --classic keeps the tiled manager, while\n"
                "--overlay uses a floating pointer-first surface.\n");
        return 0;
    }
    GtkApplication *application = gtk_application_new(
        "org.maccontrol.MacOverview", G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(application, "activate", G_CALLBACK(activate), NULL);
    g_signal_connect(application, "command-line",
                      G_CALLBACK(application_command_line), NULL);
    int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
