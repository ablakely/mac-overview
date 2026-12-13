#include "preview_x11.h"

#include <xcb/composite.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int run_fixture(void)
{
    xcb_connection_t *connection = xcb_connect(NULL, NULL);
    if (!connection || xcb_connection_has_error(connection)) return 3;
    xcb_screen_iterator_t screens = xcb_setup_roots_iterator(
        xcb_get_setup(connection));
    if (!screens.data) {
        xcb_disconnect(connection);
        return 3;
    }
    xcb_window_t window = xcb_generate_id(connection);
    xcb_create_window(connection, XCB_COPY_FROM_PARENT, window,
        screens.data->root, 20, 20, 640, 480, 0,
        XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT, 0, NULL);
    const char title[] = "MacOverview Synthetic Probe";
    xcb_intern_atom_reply_t *name = xcb_intern_atom_reply(connection,
        xcb_intern_atom(connection, 0, 7, "WM_NAME"), NULL);
    xcb_intern_atom_reply_t *string = xcb_intern_atom_reply(connection,
        xcb_intern_atom(connection, 0, 6, "STRING"), NULL);
    if (!name || !string) {
        free(name);
        free(string);
        xcb_destroy_window(connection, window);
        xcb_disconnect(connection);
        return 3;
    }
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window,
        name->atom, string->atom, 8, sizeof(title) - 1, title);
    free(name);
    free(string);
    xcb_map_window(connection, window);
    xcb_flush(connection);
    g_print("%u\n", window);
    fflush(stdout);
    for (;;) pause();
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
        return run_fixture();
    if (argc == 2 && g_strcmp0(argv[1], "compositor-ready") == 0)
        return compositor_ready();
    if (argc != 3 || (g_strcmp0(argv[1], "visible") != 0 &&
                      g_strcmp0(argv[1], "hidden") != 0 &&
                      g_strcmp0(argv[1], "unredirected") != 0)) {
        g_printerr("usage: %s fixture|compositor-ready|visible|hidden|unredirected [WINDOW_ID]\n", argv[0]);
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
    return test_unredirected((xcb_window_t)window);
}
