#include "preview_provider.h"

#include <string.h>

struct async_capture_request {
    gchar *display_name;
    xcb_window_t client;
    guint64 generation;
    guint width;
    guint height;
};

static const guint8 capture_source_tag;

static void async_capture_request_free(gpointer data)
{
    struct async_capture_request *request = data;
    if (!request) return;
    g_free(request->display_name);
    g_free(request);
}

static void capture_visible_worker(GTask *task, gpointer source_object,
                                   gpointer task_data,
                                   GCancellable *cancellable)
{
    (void)source_object;
    struct async_capture_request *request = task_data;
    if (g_task_return_error_if_cancelled(task)) return;

    int screen_number = 0;
    xcb_connection_t *connection = xcb_connect(request->display_name,
                                                &screen_number);
    (void)screen_number;
    if (!connection || xcb_connection_has_error(connection)) {
        if (connection) xcb_disconnect(connection);
        g_task_return_new_error(task, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNAVAILABLE,
            "could not connect to the requested X11 display");
        return;
    }

    GError *error = NULL;
    GBytes *pixels = preview_x11_capture_visible_window(connection,
        request->client, &request->width, &request->height, &error);
    xcb_disconnect(connection);
    if (g_task_return_error_if_cancelled(task)) {
        g_clear_pointer(&pixels, g_bytes_unref);
        g_clear_error(&error);
        return;
    }
    if (!pixels) {
        g_task_return_error(task, error ? error : g_error_new_literal(
            PREVIEW_X11_ERROR, PREVIEW_X11_ERROR_SERVER,
            "visible-window capture failed without an error detail"));
        return;
    }
    g_task_return_pointer(task, pixels, (GDestroyNotify)g_bytes_unref);
    (void)cancellable;
}

void preview_provider_capture_visible_async(const gchar *display_name,
                                            xcb_window_t client,
                                            guint64 generation,
                                            GCancellable *cancellable,
                                            GAsyncReadyCallback callback,
                                            gpointer user_data)
{
    GTask *task = g_task_new(NULL, cancellable, callback, user_data);
    if (!task) return;
    g_task_set_source_tag(task, (gpointer)&capture_source_tag);
    gsize display_length = 0;
    if (display_name) {
        while (display_length <= 255U && display_name[display_length] != '\0')
            display_length++;
    }
    if (client == XCB_WINDOW_NONE || generation == 0U || (display_name &&
        (display_length > 255U ||
         !g_utf8_validate(display_name, (gssize)display_length, NULL)))) {
        g_task_return_new_error(task, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_INVALID_ARGUMENT,
            "capture needs a valid X11 window and bounded display name");
        g_object_unref(task);
        return;
    }
    struct async_capture_request *request = g_try_malloc0(sizeof(*request));
    if (!request) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                "unable to allocate capture request");
        g_object_unref(task);
        return;
    }
    if (display_name) {
        request->display_name = g_try_malloc(display_length + 1U);
        if (request->display_name)
            memcpy(request->display_name, display_name, display_length + 1U);
    }
    if (display_name && !request->display_name) {
        async_capture_request_free(request);
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                "unable to copy X11 display name");
        g_object_unref(task);
        return;
    }
    request->client = client;
    request->generation = generation;
    g_task_set_task_data(task, request, async_capture_request_free);
    g_task_run_in_thread(task, capture_visible_worker);
    g_object_unref(task);
}

GBytes *preview_provider_capture_visible_finish(GAsyncResult *result,
                                                guint32 *window_id,
                                                guint64 *generation,
                                                guint *width,
                                                guint *height,
                                                GError **error)
{
    if (error && *error) return NULL;
    if (!G_IS_TASK(result) || !window_id || !generation || !width || !height ||
        g_task_get_source_tag(G_TASK(result)) !=
            (gpointer)&capture_source_tag) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_INVALID_ARGUMENT,
            "capture completion needs a task and output dimensions");
        return NULL;
    }
    *window_id = 0U;
    *generation = 0U;
    *width = 0U;
    *height = 0U;
    struct async_capture_request *request = g_task_get_task_data(G_TASK(result));
    GBytes *pixels = g_task_propagate_pointer(G_TASK(result), error);
    if (!pixels) return NULL;
    *window_id = request->client;
    *generation = request->generation;
    *width = request->width;
    *height = request->height;
    return pixels;
}

gboolean preview_provider_capture_visible_store_finish(
    struct preview_cache *cache, GAsyncResult *result,
    guint32 current_window_id, guint64 current_generation,
    gboolean currently_visible, GError **error)
{
    if (!cache || current_window_id == XCB_WINDOW_NONE ||
        current_generation == 0U || (error && *error)) {
        if (error && !*error)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                PREVIEW_X11_ERROR_INVALID_ARGUMENT,
                "cache completion needs a cache and current window identity");
        return FALSE;
    }
    guint32 captured_window_id = 0U;
    guint64 captured_generation = 0U;
    guint width = 0U;
    guint height = 0U;
    GBytes *pixels = preview_provider_capture_visible_finish(result,
        &captured_window_id, &captured_generation, &width, &height, error);
    if (!pixels) return FALSE;
    if (captured_window_id != current_window_id ||
        captured_generation != current_generation) {
        g_bytes_unref(pixels);
        g_set_error_literal(error, PREVIEW_X11_ERROR, PREVIEW_X11_ERROR_STALE,
            "discarded preview capture for a stale X11 window generation");
        return FALSE;
    }
    gboolean stored = preview_cache_store_live(cache, captured_window_id,
        captured_generation, width, height, TRUE, pixels, error);
    g_bytes_unref(pixels);
    if (!stored) return FALSE;
    if (!currently_visible && !preview_cache_set_visibility(cache,
            captured_window_id, captured_generation, FALSE)) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_SERVER,
            "cached preview could not record the source visibility change");
        return FALSE;
    }
    return TRUE;
}

gboolean preview_provider_capture_visible(struct preview_cache *cache,
                                          xcb_connection_t *connection,
                                          xcb_window_t client,
                                          guint32 window_id,
                                          guint64 generation,
                                          GError **error)
{
    if (!cache || window_id == 0 || generation == 0 ||
        (error && *error)) {
        if (error && !*error)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                PREVIEW_X11_ERROR_INVALID_ARGUMENT,
                "capture needs a cache entry identity and generation");
        return FALSE;
    }
    guint width = 0;
    guint height = 0;
    GBytes *pixels = preview_x11_capture_visible_window(connection, client,
        &width, &height, error);
    if (!pixels) return FALSE;
    gboolean stored = preview_cache_store_live(cache, window_id, generation,
        width, height, TRUE, pixels, error);
    g_bytes_unref(pixels);
    return stored;
}
