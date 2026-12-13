#include "preview_x11.h"
#include "preview_provider.h"

#include <xcb/composite.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void paint_window(xcb_connection_t *connection, xcb_window_t window,
                         uint32_t color, int16_t x, int16_t y);

struct async_capture_result {
    GMainLoop *loop;
    GBytes *pixels;
    guint32 window_id;
    guint64 generation;
    guint width;
    guint height;
    GError *error;
};

static void async_capture_done(GObject *source, GAsyncResult *result,
                               gpointer user_data)
{
    (void)source;
    struct async_capture_result *capture = user_data;
    capture->pixels = preview_provider_capture_visible_finish(result,
        &capture->window_id, &capture->generation, &capture->width,
        &capture->height, &capture->error);
    g_main_loop_quit(capture->loop);
}

struct async_store_result {
    GMainLoop *loop;
    struct preview_cache *cache;
    guint32 current_window_id;
    guint64 current_generation;
    gboolean currently_visible;
    gboolean stored;
    GError *error;
};

static void async_store_done(GObject *source, GAsyncResult *result,
                             gpointer user_data)
{
    (void)source;
    struct async_store_result *capture = user_data;
    capture->stored = preview_provider_capture_visible_store_finish(
        capture->cache, result, capture->current_window_id,
        capture->current_generation, capture->currently_visible,
        &capture->error);
    g_main_loop_quit(capture->loop);
}

static int run_fixture(guint count)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    if (!connection || xcb_connection_has_error(connection)) return 3;
    xcb_screen_iterator_t screens = xcb_setup_roots_iterator(
        xcb_get_setup(connection));
    if (!screens.data) {
        xcb_disconnect(connection);
        return 3;
    }
    xcb_intern_atom_reply_t *name = xcb_intern_atom_reply(connection,
        xcb_intern_atom(connection, 0, 7, "WM_NAME"), NULL);
    xcb_intern_atom_reply_t *string = xcb_intern_atom_reply(connection,
        xcb_intern_atom(connection, 0, 6, "STRING"), NULL);
    if (!name || !string || count == 0U || count > 32U) {
        free(name);
        free(string);
        xcb_disconnect(connection);
        return 3;
    }
    for (guint i = 0; i < count; i++) {
        xcb_window_t window = xcb_generate_id(connection);
        int16_t x = 20;
        int16_t y = 20;
        uint16_t width = 640U;
        uint16_t height = 480U;
        if (count > 1U && i < 4U) {
            x = (int16_t)((i % 2U) * 1440U);
            y = (int16_t)((i / 2U) * 900U);
            width = 1400U;
            height = 880U;
        } else if (count > 1U) {
            x = (int16_t)(((i - 4U) % 2U) * 1440U);
            y = (int16_t)(((i - 4U) / 2U) * 900U);
        }
        xcb_create_window(connection, XCB_COPY_FROM_PARENT, window,
            screens.data->root, x, y, width, height, 0,
            XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT, 0, NULL);
        char title[64];
        int title_length = snprintf(title, sizeof(title),
            "MacOverview Synthetic Probe %u", i + 1U);
        if (title_length < 0 || (gsize)title_length >= sizeof(title)) {
            free(name);
            free(string);
            xcb_disconnect(connection);
            return 3;
        }
        xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window,
            name->atom, string->atom, 8, (uint32_t)title_length, title);
        xcb_map_window(connection, window);
        g_print("%u\n", window);
    }
    free(name);
    free(string);
    xcb_flush(connection);
    fflush(stdout);
    for (;;) pause();
}

static int resize_fixture_window(xcb_window_t window)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    if (!connection || xcb_connection_has_error(connection)) {
        if (connection) xcb_disconnect(connection);
        return 3;
    }
    uint32_t dimensions[] = {800U, 600U};
    xcb_configure_window(connection, window,
        XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, dimensions);
    xcb_get_input_focus_reply_t *reply = xcb_get_input_focus_reply(connection,
        xcb_get_input_focus(connection), NULL);
    gboolean synchronized = reply != NULL;
    free(reply);
    xcb_disconnect(connection);
    return synchronized ? 0 : 1;
}

static int repaint_fixture_window(xcb_window_t window)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    if (!connection || xcb_connection_has_error(connection)) {
        if (connection) xcb_disconnect(connection);
        return 3;
    }
    paint_window(connection, window, 0x000000ffU, 24, 24);
    xcb_disconnect(connection);
    return 0;
}

static int test_visible(xcb_window_t client)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    g_assert_nonnull(connection);
    g_assert_cmpint(xcb_connection_has_error(connection), ==, 0);

    xcb_pixmap_t pixmap = XCB_PIXMAP_NONE;
    gint offset_x = 0;
    gint offset_y = 0;
    GError *error = NULL;
    gboolean named = preview_x11_name_visible_window(connection, client,
        &pixmap, &offset_x, &offset_y, &error);
    if (!named) {
        g_printerr("visible client preview lookup failed: %s\n",
                   error ? error->message : "unknown error");
        g_clear_error(&error);
        xcb_disconnect(connection);
        return 1;
    }

    xcb_get_geometry_reply_t *geometry = xcb_get_geometry_reply(connection,
        xcb_get_geometry(connection, pixmap), NULL);
    if (!geometry || geometry->width == 0 || geometry->height == 0) {
        g_printerr("named pixmap has no usable geometry\n");
        free(geometry);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    free(geometry);

    xcb_connection_t *second = xcb_connect(NULL, NULL);
    xcb_get_geometry_reply_t *shared = second &&
        !xcb_connection_has_error(second)
        ? xcb_get_geometry_reply(second, xcb_get_geometry(second, pixmap), NULL)
        : NULL;
    if (!shared) {
        g_printerr("named pixmap cannot be read from another X11 client\n");
        if (second) xcb_disconnect(second);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    g_print("visible window pixmap is %ux%u with client crop offset %d,%d\n",
            shared->width, shared->height, offset_x, offset_y);
    free(shared);
    xcb_disconnect(second);

    paint_window(connection, client, 0x00ff0000, 0, 0);
    struct preview_cache *cache = preview_cache_new();
    if (!cache || !preview_provider_capture_visible(cache, connection, client,
            client, 1, &error)) {
        g_printerr("visible pixel capture/cache failed: %s\n",
                   error ? error->message : "unknown error");
        g_clear_error(&error);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    const struct preview_cache_entry *entry = preview_cache_lookup(cache, client);
    gsize length = 0;
    const guint8 *rgba = entry
        ? g_bytes_get_data(entry->pixels, &length) : NULL;
    xcb_get_geometry_reply_t *client_geometry = xcb_get_geometry_reply(
        connection, xcb_get_geometry(connection, client), NULL);
    if (!entry || entry->state != PREVIEW_CACHE_LIVE || !client_geometry ||
        entry->width != client_geometry->width ||
        entry->height != client_geometry->height || !rgba ||
        length != (gsize)entry->width * entry->height * 4U || rgba[0] < 250U ||
        rgba[1] > 4U || rgba[2] > 4U || rgba[3] != 255U) {
        g_printerr("captured crop/pixel mismatch: %ux%u, %zu bytes\n",
            entry ? entry->width : 0U, entry ? entry->height : 0U, length);
        free(client_geometry);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    struct async_capture_result async = {
        .loop = g_main_loop_new(NULL, FALSE)
    };
    if (!async.loop) {
        g_printerr("could not allocate async capture loop\n");
        free(client_geometry);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    preview_provider_capture_visible_async(NULL, client, 17U, NULL,
        async_capture_done, &async);
    g_main_loop_run(async.loop);
    if (!async.pixels || async.window_id != client ||
        async.generation != 17U || async.width != client_geometry->width ||
        async.height != client_geometry->height) {
        g_printerr("asynchronous visible capture failed: %s\n",
            async.error ? async.error->message : "dimensions or pixels missing");
        g_clear_pointer(&async.pixels, g_bytes_unref);
        g_clear_error(&async.error);
        g_main_loop_unref(async.loop);
        free(client_geometry);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    g_print("asynchronous visible capture returned owned pixels\n");
    g_bytes_unref(async.pixels);
    g_clear_error(&async.error);
    g_main_loop_unref(async.loop);

    struct preview_cache *async_cache = preview_cache_new();
    struct async_store_result stored = {
        .loop = g_main_loop_new(NULL, FALSE),
        .cache = async_cache,
        .current_window_id = client,
        .current_generation = 18U,
        .currently_visible = TRUE
    };
    if (!async_cache || !stored.loop) {
        g_printerr("could not allocate async preview cache fixture\n");
        g_clear_pointer(&stored.loop, g_main_loop_unref);
        preview_cache_free(async_cache);
        free(client_geometry);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    preview_provider_capture_visible_async(NULL, client, 18U, NULL,
        async_store_done, &stored);
    g_main_loop_run(stored.loop);
    const struct preview_cache_entry *async_entry =
        preview_cache_lookup(async_cache, client);
    if (!stored.stored || stored.error || !async_entry ||
        async_entry->generation != 18U ||
        async_entry->state != PREVIEW_CACHE_LIVE) {
        g_printerr("async capture could not be stored: %s\n",
            stored.error ? stored.error->message : "missing live cache entry");
        g_clear_error(&stored.error);
        g_main_loop_unref(stored.loop);
        preview_cache_free(async_cache);
        free(client_geometry);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    stored.stored = FALSE;
    stored.currently_visible = FALSE;
    preview_provider_capture_visible_async(NULL, client, 18U, NULL,
        async_store_done, &stored);
    g_main_loop_run(stored.loop);
    async_entry = preview_cache_lookup(async_cache, client);
    if (!stored.stored || stored.error || !async_entry ||
        async_entry->generation != 18U ||
        async_entry->state != PREVIEW_CACHE_CACHED || !async_entry->pixels) {
        g_printerr("capture completed after visibility loss was not cached\n");
        g_clear_error(&stored.error);
        g_main_loop_unref(stored.loop);
        preview_cache_free(async_cache);
        free(client_geometry);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    GBytes *current_pixels = g_bytes_ref(async_entry->pixels);
    stored.stored = FALSE;
    stored.currently_visible = TRUE;
    stored.current_generation = 18U;
    preview_provider_capture_visible_async(NULL, client, 17U, NULL,
        async_store_done, &stored);
    g_main_loop_run(stored.loop);
    async_entry = preview_cache_lookup(async_cache, client);
    if (stored.stored || !stored.error ||
        stored.error->domain != PREVIEW_X11_ERROR ||
        stored.error->code != PREVIEW_X11_ERROR_STALE || !async_entry ||
        async_entry->generation != 18U ||
        async_entry->pixels != current_pixels) {
        g_printerr("stale asynchronous result changed the current preview\n");
        g_clear_error(&stored.error);
        g_bytes_unref(current_pixels);
        g_main_loop_unref(stored.loop);
        preview_cache_free(async_cache);
        free(client_geometry);
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    g_print("async captures are generation-checked and hidden completions are cached\n");
    g_clear_error(&stored.error);
    g_bytes_unref(current_pixels);
    g_main_loop_unref(stored.loop);
    preview_cache_free(async_cache);
    free(client_geometry);
    if (!preview_cache_set_visibility(cache, client, 1, FALSE) ||
        preview_cache_lookup(cache, client)->state != PREVIEW_CACHE_CACHED ||
        preview_cache_lookup(cache, client)->pixels == NULL) {
        g_printerr("captured preview was not retained as a hidden snapshot\n");
        preview_cache_free(cache);
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    g_print("visible client crop copied to bounded cache and retained when hidden\n");
    preview_cache_free(cache);
    xcb_free_pixmap(connection, pixmap);
    xcb_disconnect(connection);
    return 0;
}

static int test_hidden(xcb_window_t client)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    g_assert_nonnull(connection);
    g_assert_cmpint(xcb_connection_has_error(connection), ==, 0);

    xcb_pixmap_t pixmap = XCB_PIXMAP_NONE;
    GError *error = NULL;
    gboolean named = preview_x11_name_visible_window(connection, client,
        &pixmap, NULL, NULL, &error);
    if (named || !error || error->domain != PREVIEW_X11_ERROR ||
        error->code != PREVIEW_X11_ERROR_NOT_VISIBLE) {
        g_printerr("hidden window was not rejected safely: %s\n",
                   error ? error->message : "no error");
        if (named) xcb_free_pixmap(connection, pixmap);
        g_clear_error(&error);
        xcb_disconnect(connection);
        return 1;
    }
    g_clear_error(&error);
    struct preview_cache *cache = preview_cache_new();
    gboolean cached = cache && preview_provider_capture_visible(cache,
        connection, client, client, 1, &error);
    if (cached || !error || error->domain != PREVIEW_X11_ERROR ||
        error->code != PREVIEW_X11_ERROR_NOT_VISIBLE ||
        preview_cache_lookup(cache, client) != NULL) {
        g_printerr("hidden-window provider created a preview cache entry\n");
        g_clear_error(&error);
        preview_cache_free(cache);
        g_clear_error(&error);
        xcb_disconnect(connection);
        return 1;
    }
    struct async_capture_result async = {
        .loop = g_main_loop_new(NULL, FALSE)
    };
    if (!async.loop) {
        g_printerr("could not allocate hidden capture loop\n");
        preview_cache_free(cache);
        g_clear_error(&error);
        xcb_disconnect(connection);
        return 1;
    }
    preview_provider_capture_visible_async(NULL, client, 1U, NULL,
        async_capture_done, &async);
    g_main_loop_run(async.loop);
    gboolean async_rejected = !async.pixels && async.error &&
        async.error->domain == PREVIEW_X11_ERROR &&
        async.error->code == PREVIEW_X11_ERROR_NOT_VISIBLE;
    g_clear_pointer(&async.pixels, g_bytes_unref);
    g_clear_error(&async.error);
    g_main_loop_unref(async.loop);
    if (!async_rejected) {
        g_printerr("asynchronous provider did not reject hidden window\n");
        preview_cache_free(cache);
        g_clear_error(&error);
        xcb_disconnect(connection);
        return 1;
    }
    preview_cache_free(cache);
    g_print("hidden window rejected before pixmap naming\n");
    g_clear_error(&error);
    xcb_disconnect(connection);
    return 0;
}

static int test_unredirected(xcb_window_t client)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    g_assert_nonnull(connection);
    g_assert_cmpint(xcb_connection_has_error(connection), ==, 0);
    xcb_pixmap_t pixmap = XCB_PIXMAP_NONE;
    GError *error = NULL;
    gboolean named = preview_x11_name_visible_window(connection, client,
        &pixmap, NULL, NULL, &error);
    if (named || !error || error->domain != PREVIEW_X11_ERROR ||
        error->code != PREVIEW_X11_ERROR_UNAVAILABLE) {
        g_printerr("unredirected window did not fail closed: %s\n",
                   error ? error->message : "no error");
        if (named) xcb_free_pixmap(connection, pixmap);
        g_clear_error(&error);
        xcb_disconnect(connection);
        return 1;
    }
    g_print("unredirected window returned a bounded capability error\n");
    g_clear_error(&error);
    named = preview_x11_name_visible_window(connection, client,
        &pixmap, NULL, NULL, NULL);
    if (named) {
        xcb_free_pixmap(connection, pixmap);
        xcb_disconnect(connection);
        return 1;
    }
    xcb_disconnect(connection);
    return 0;
}

static int count_damage_events(xcb_connection_t *connection,
                               xcb_drawable_t drawable,
                               xcb_damage_damage_t damage,
                               guint timeout_ms)
{
    const xcb_query_extension_reply_t *extension =
        xcb_get_extension_data(connection, &xcb_damage_id);
    if (!extension || !extension->present) return -1;
    gint64 deadline = g_get_monotonic_time() +
                      (gint64)timeout_ms * 1000;
    int count = 0;
    do {
        xcb_generic_event_t *event;
        while ((event = xcb_poll_for_event(connection)) != NULL) {
            if ((event->response_type & 0x7f) ==
                    extension->first_event + XCB_DAMAGE_NOTIFY) {
                xcb_damage_notify_event_t *notify =
                    (xcb_damage_notify_event_t *)event;
                if (notify->drawable == drawable && notify->damage == damage)
                    count++;
            }
            free(event);
        }
        if (count > 0) break;
        g_usleep(1000);
    } while (g_get_monotonic_time() < deadline);
    return count;
}

static void paint_window(xcb_connection_t *connection, xcb_window_t window,
                         uint32_t color, int16_t x, int16_t y)
{
    xcb_gcontext_t gc = xcb_generate_id(connection);
    uint32_t foreground = color;
    xcb_create_gc(connection, gc, window, XCB_GC_FOREGROUND, &foreground);
    xcb_rectangle_t rectangle = {x, y, 40, 40};
    xcb_poly_fill_rectangle(connection, window, gc, 1, &rectangle);
    xcb_free_gc(connection, gc);
    xcb_flush(connection);
}

static int test_damage(xcb_window_t client)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    g_assert_nonnull(connection);
    g_assert_cmpint(xcb_connection_has_error(connection), ==, 0);
    xcb_damage_damage_t damage = 0;
    GError *error = NULL;
    if (!preview_x11_create_visible_damage(connection, client, &damage,
                                            &error)) {
        g_printerr("could not watch visible client damage: %s\n",
                   error ? error->message : "unknown error");
        g_clear_error(&error);
        xcb_disconnect(connection);
        return 1;
    }
    gboolean quiet = FALSE;
    for (guint attempt = 0; attempt < 5; attempt++) {
        if (!preview_x11_ack_damage(connection, damage, &error)) {
            g_printerr("could not clear initial damage: %s\n",
                       error ? error->message : "unknown error");
            g_clear_error(&error);
            preview_x11_destroy_damage(connection, damage);
            xcb_disconnect(connection);
            return 1;
        }
        if (count_damage_events(connection, client, damage, 50) == 0) {
            quiet = TRUE;
            break;
        }
    }
    if (!quiet) {
        g_printerr("initial XDamage notifications did not settle\n");
        preview_x11_destroy_damage(connection, damage);
        xcb_disconnect(connection);
        return 1;
    }
    if (!preview_x11_ack_damage(connection, damage, &error)) {
        g_printerr("could not establish clean XDamage baseline: %s\n",
                   error ? error->message : "unknown error");
        g_clear_error(&error);
        preview_x11_destroy_damage(connection, damage);
        xcb_disconnect(connection);
        return 1;
    }
    paint_window(connection, client, 0x00ff0000, 0, 0);
    int count = count_damage_events(connection, client, damage, 1000);
    if (count < 1) {
        g_printerr("expected an initial XDamage event, received %d\n", count);
        preview_x11_destroy_damage(connection, damage);
        xcb_disconnect(connection);
        return 1;
    }
    paint_window(connection, client, 0x0000ff00, 10, 10);
    paint_window(connection, client, 0x000000ff, 20, 20);
    count = count_damage_events(connection, client, damage, 100);
    if (count != 0) {
        g_printerr("XDamage delivered %d extra event(s) before acknowledgement\n",
                   count);
        preview_x11_destroy_damage(connection, damage);
        xcb_disconnect(connection);
        return 1;
    }
    if (!preview_x11_ack_damage(connection, damage, &error)) {
        g_printerr("could not acknowledge coalesced damage: %s\n",
                   error ? error->message : "unknown error");
        g_clear_error(&error);
        preview_x11_destroy_damage(connection, damage);
        xcb_disconnect(connection);
        return 1;
    }
    paint_window(connection, client, 0x00ffff00, 30, 30);
    count = count_damage_events(connection, client, damage, 1000);
    if (count < 1) {
        g_printerr("XDamage did not report changes after acknowledgement\n");
        preview_x11_destroy_damage(connection, damage);
        xcb_disconnect(connection);
        return 1;
    }
    preview_x11_destroy_damage(connection, damage);
    xcb_disconnect(connection);
    g_print("visible XDamage notification, coalescing, and acknowledgement passed\n");
    return 0;
}

static int compositor_ready(void)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    if (!connection || xcb_connection_has_error(connection)) return 3;
    const xcb_setup_t *setup = xcb_get_setup(connection);
    xcb_screen_iterator_t screen = xcb_setup_roots_iterator(setup);
    xcb_intern_atom_reply_t *atom = xcb_intern_atom_reply(connection,
        xcb_intern_atom(connection, 0, 13, "_NET_WM_CM_S0"), NULL);
    if (!screen.data || !atom) {
        free(atom);
        xcb_disconnect(connection);
        return 3;
    }
    xcb_get_selection_owner_reply_t *owner =
        xcb_get_selection_owner_reply(connection,
            xcb_get_selection_owner(connection, atom->atom), NULL);
    gboolean ready = owner && owner->owner != XCB_WINDOW_NONE;
    free(owner);
    free(atom);
    xcb_disconnect(connection);
    return ready ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && g_strcmp0(argv[1], "fixture") == 0)
        return run_fixture(1U);
    if (argc == 3 && g_strcmp0(argv[1], "fixture-many") == 0) {
        char *end = NULL;
        unsigned long count = strtoul(argv[2], &end, 10);
        if (!end || *end || count == 0UL || count > 32UL) return 2;
        return run_fixture((guint)count);
    }
    if (argc == 2 && g_strcmp0(argv[1], "compositor-ready") == 0)
        return compositor_ready();
    if (argc == 3 && g_strcmp0(argv[1], "resize") == 0) {
        char *end = NULL;
        unsigned long window = strtoul(argv[2], &end, 0);
        if (!end || *end || window == 0 || window > UINT32_MAX) return 2;
        return resize_fixture_window((xcb_window_t)window);
    }
    if (argc == 3 && g_strcmp0(argv[1], "repaint") == 0) {
        char *end = NULL;
        unsigned long window = strtoul(argv[2], &end, 0);
        if (!end || *end || window == 0 || window > UINT32_MAX) return 2;
        return repaint_fixture_window((xcb_window_t)window);
    }
    if (argc != 3 || (g_strcmp0(argv[1], "visible") != 0 &&
                      g_strcmp0(argv[1], "hidden") != 0 &&
                      g_strcmp0(argv[1], "unredirected") != 0 &&
                      g_strcmp0(argv[1], "damage") != 0)) {
        g_printerr("usage: %s fixture|compositor-ready|visible|hidden|unredirected|damage [WINDOW_ID]\n", argv[0]);
        return 2;
    }
    char *end = NULL;
    unsigned long window = strtoul(argv[2], &end, 0);
    if (!end || *end || window == 0 || window > UINT32_MAX) {
        g_printerr("invalid X11 window ID\n");
        return 2;
    }
    if (g_strcmp0(argv[1], "visible") == 0)
        return test_visible((xcb_window_t)window);
    if (g_strcmp0(argv[1], "hidden") == 0)
        return test_hidden((xcb_window_t)window);
    if (g_strcmp0(argv[1], "damage") == 0)
        return test_damage((xcb_window_t)window);
    return test_unredirected((xcb_window_t)window);
}
