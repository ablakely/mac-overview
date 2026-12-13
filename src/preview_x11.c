#include "preview_x11.h"

#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <xcb/composite.h>
#include <stdio.h>
#include <string.h>

GQuark preview_x11_error_quark(void)
{
    return g_quark_from_static_string("mac-overview-preview-x11-error");
}

static void set_server_error(GError **error, const gchar *operation,
                             xcb_generic_error_t *xerror)
{
    if (error && !*error)
        g_set_error(error, PREVIEW_X11_ERROR, PREVIEW_X11_ERROR_SERVER,
                    "%s failed with X11 error %u", operation,
                    xerror ? xerror->error_code : 0);
    free(xerror);
}

static xcb_get_window_attributes_reply_t *get_attributes(
    xcb_connection_t *connection, xcb_window_t window, GError **error)
{
    xcb_generic_error_t *xerror = NULL;
    xcb_get_window_attributes_reply_t *attributes =
        xcb_get_window_attributes_reply(connection,
            xcb_get_window_attributes(connection, window), &xerror);
    if (xerror) {
        set_server_error(error, "query window attributes", xerror);
        free(attributes);
        return NULL;
    }
    if (!attributes && error && !*error)
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNAVAILABLE,
                            "window attributes are unavailable");
    return attributes;
}

static gboolean name_pixmap(xcb_connection_t *connection, xcb_window_t window,
                            xcb_pixmap_t *pixmap, gboolean *bad_match,
                            GError **error)
{
    *pixmap = xcb_generate_id(connection);
    if (*pixmap == XCB_PIXMAP_NONE) {
        if (error && !*error)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                                PREVIEW_X11_ERROR_UNAVAILABLE,
                                "could not allocate an X11 pixmap ID");
        return FALSE;
    }
    xcb_generic_error_t *xerror = xcb_request_check(connection,
        xcb_composite_name_window_pixmap_checked(connection, window, *pixmap));
    if (!xerror) return TRUE;
    *bad_match = xerror->error_code == XCB_MATCH;
    if (!*bad_match) set_server_error(error, "name Composite window pixmap", xerror);
    else free(xerror);
    *pixmap = XCB_PIXMAP_NONE;
    return FALSE;
}

gboolean preview_x11_name_visible_window(xcb_connection_t *connection,
                                         xcb_window_t client,
                                         xcb_pixmap_t *pixmap,
                                         gint *offset_x, gint *offset_y,
                                         GError **error)
{
    if (pixmap) *pixmap = XCB_PIXMAP_NONE;
    if (offset_x) *offset_x = 0;
    if (offset_y) *offset_y = 0;
    if (!connection || !pixmap || client == XCB_WINDOW_NONE ||
        (error && *error)) {
        if (error && !*error)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                                PREVIEW_X11_ERROR_INVALID_ARGUMENT,
                                "invalid X11 connection, window, or output");
        return FALSE;
    }
    if (xcb_connection_has_error(connection)) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNAVAILABLE,
                            "X11 connection is unavailable");
        return FALSE;
    }
    const xcb_query_extension_reply_t *extension =
        xcb_get_extension_data(connection, &xcb_composite_id);
    if (!extension || !extension->present) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNSUPPORTED,
                            "X Composite extension is unavailable");
        return FALSE;
    }
    xcb_generic_error_t *version_error = NULL;
    xcb_composite_query_version_reply_t *version =
        xcb_composite_query_version_reply(connection,
            xcb_composite_query_version(connection, 0, 4), &version_error);
    if (version_error) {
        set_server_error(error, "query Composite version", version_error);
        free(version);
        return FALSE;
    }
    if (!version || (version->major_version == 0 &&
                     version->minor_version < 2)) {
        free(version);
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNSUPPORTED,
                            "X Composite 0.2 or newer is required");
        return FALSE;
    }
    free(version);

    xcb_get_window_attributes_reply_t *attributes = get_attributes(
        connection, client, error);
    if (!attributes) return FALSE;
    gboolean visible = attributes->map_state == XCB_MAP_STATE_VIEWABLE;
    free(attributes);
    if (!visible) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_NOT_VISIBLE,
                            "hidden windows cannot be named for preview");
        return FALSE;
    }

    gboolean bad_match = FALSE;
    if (name_pixmap(connection, client, pixmap, &bad_match, error)) return TRUE;
    if (!bad_match) return FALSE;
    if (error) g_clear_error(error);

    xcb_generic_error_t *tree_error = NULL;
    xcb_query_tree_reply_t *tree = xcb_query_tree_reply(connection,
        xcb_query_tree(connection, client), &tree_error);
    if (tree_error) {
        set_server_error(error, "query client parent", tree_error);
        free(tree);
        return FALSE;
    }
    if (!tree || tree->parent == XCB_WINDOW_NONE || tree->parent == tree->root) {
        free(tree);
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNAVAILABLE,
                            "client is not inside a separate visible frame");
        return FALSE;
    }
    xcb_window_t frame = tree->parent;
    free(tree);

    attributes = get_attributes(connection, frame, error);
    if (!attributes) return FALSE;
    visible = attributes->map_state == XCB_MAP_STATE_VIEWABLE;
    free(attributes);
    if (!visible) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_NOT_VISIBLE,
                            "client frame is not visible");
        return FALSE;
    }

    if (!name_pixmap(connection, frame, pixmap, &bad_match, error)) {
        if (bad_match)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                                PREVIEW_X11_ERROR_UNAVAILABLE,
                                "visible client and parent frame have no named pixmap");
        return FALSE;
    }
    xcb_generic_error_t *translate_error = NULL;
    xcb_translate_coordinates_reply_t *translation =
        xcb_translate_coordinates_reply(connection,
            xcb_translate_coordinates(connection, client, frame, 0, 0),
            &translate_error);
    if (translate_error) {
        xcb_free_pixmap(connection, *pixmap);
        *pixmap = XCB_PIXMAP_NONE;
        set_server_error(error, "translate client crop offset", translate_error);
        free(translation);
        return FALSE;
    }
    if (!translation) {
        xcb_free_pixmap(connection, *pixmap);
        *pixmap = XCB_PIXMAP_NONE;
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNAVAILABLE,
                            "client crop offset is unavailable");
        return FALSE;
    }
    if (offset_x) *offset_x = translation->dst_x;
    if (offset_y) *offset_y = translation->dst_y;
    free(translation);
    return TRUE;
}

gboolean preview_x11_create_visible_damage(xcb_connection_t *connection,
                                           xcb_window_t window,
                                           xcb_damage_damage_t *damage,
                                           GError **error)
{
    if (damage) *damage = 0;
    if (!connection || !damage || window == XCB_WINDOW_NONE ||
        (error && *error)) {
        if (error && !*error)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                                PREVIEW_X11_ERROR_INVALID_ARGUMENT,
                                "invalid X11 connection, window, or damage output");
        return FALSE;
    }
    if (xcb_connection_has_error(connection)) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNAVAILABLE,
                            "X11 connection is unavailable");
        return FALSE;
    }
    const xcb_query_extension_reply_t *extension =
        xcb_get_extension_data(connection, &xcb_damage_id);
    if (!extension || !extension->present) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNSUPPORTED,
                            "X Damage extension is unavailable");
        return FALSE;
    }
    xcb_generic_error_t *version_error = NULL;
    xcb_damage_query_version_reply_t *version =
        xcb_damage_query_version_reply(connection,
            xcb_damage_query_version(connection, 1, 1), &version_error);
    if (version_error) {
        set_server_error(error, "query X Damage version", version_error);
        free(version);
        return FALSE;
    }
    if (!version || version->major_version < 1) {
        free(version);
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNSUPPORTED,
                            "X Damage 1.0 or newer is required");
        return FALSE;
    }
    free(version);
    xcb_get_window_attributes_reply_t *attributes = get_attributes(
        connection, window, error);
    if (!attributes) return FALSE;
    gboolean visible = attributes->map_state == XCB_MAP_STATE_VIEWABLE;
    free(attributes);
    if (!visible) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_NOT_VISIBLE,
                            "hidden windows cannot be damage tracked");
        return FALSE;
    }
    *damage = xcb_generate_id(connection);
    if (*damage == 0) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
                            PREVIEW_X11_ERROR_UNAVAILABLE,
                            "could not allocate an X Damage ID");
        return FALSE;
    }
    xcb_generic_error_t *xerror = xcb_request_check(connection,
        xcb_damage_create_checked(connection, *damage, window,
                                  XCB_DAMAGE_REPORT_LEVEL_NON_EMPTY));
    if (xerror) {
        *damage = 0;
        set_server_error(error, "create visible-window damage watch", xerror);
        return FALSE;
    }
    return TRUE;
}

gboolean preview_x11_ack_damage(xcb_connection_t *connection,
                                xcb_damage_damage_t damage,
                                GError **error)
{
    if (!connection || damage == 0 ||
        (error && *error)) {
        if (error && !*error)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                                PREVIEW_X11_ERROR_INVALID_ARGUMENT,
                                "invalid X11 connection or damage ID");
        return FALSE;
    }
    xcb_generic_error_t *xerror = xcb_request_check(connection,
        xcb_damage_subtract_checked(connection, damage, XCB_NONE, XCB_NONE));
    if (xerror) {
        set_server_error(error, "acknowledge X Damage", xerror);
        return FALSE;
    }
    return TRUE;
}

void preview_x11_destroy_damage(xcb_connection_t *connection,
                                xcb_damage_damage_t damage)
{
    if (!connection || damage == 0) return;
    xcb_generic_error_t *xerror = xcb_request_check(connection,
        xcb_damage_destroy_checked(connection, damage));
    free(xerror);
}

gboolean preview_x11_probe(Display *display, gint screen,
                           struct preview_x11_capabilities *capabilities)
{
    if (!capabilities) return FALSE;
    memset(capabilities, 0, sizeof(*capabilities));
    if (!display || screen < 0 || screen >= ScreenCount(display)) return FALSE;

    gint event_base = 0;
    gint error_base = 0;
    capabilities->composite = XCompositeQueryExtension(display, &event_base,
                                                        &error_base);
    if (capabilities->composite) {
        capabilities->composite = XCompositeQueryVersion(display,
            &capabilities->composite_major, &capabilities->composite_minor);
    }
    capabilities->damage = XDamageQueryExtension(display, &event_base,
                                                  &error_base);

    gchar selection[32];
    g_snprintf(selection, sizeof(selection), "_NET_WM_CM_S%d", screen);
    Atom compositor = XInternAtom(display, selection, True);
    if (compositor != None)
        capabilities->compositor_owner = XGetSelectionOwner(display,
                                                              compositor);
    return TRUE;
}

gboolean preview_x11_may_name_visible_window(
    const struct preview_x11_capabilities *capabilities)
{
    if (!capabilities || !capabilities->composite ||
        capabilities->composite_major < 0 ||
        (capabilities->composite_major == 0 &&
         capabilities->composite_minor < 2) ||
        capabilities->compositor_owner == None)
        return FALSE;
    return TRUE;
}
