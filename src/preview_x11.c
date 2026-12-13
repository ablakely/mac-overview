#include "preview_x11.h"

#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <xcb/composite.h>
#include <stdio.h>
#include <string.h>

#define PREVIEW_X11_MAX_BYTES (24U * 1024U * 1024U)
#define PREVIEW_X11_MAX_OUTPUT_BYTES PREVIEW_X11_MAX_BYTES
#define PREVIEW_X11_MAX_DIMENSION 8192U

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

static gboolean visual_masks(xcb_connection_t *connection, xcb_visualid_t id,
                             uint32_t *red, uint32_t *green, uint32_t *blue,
                             guint8 *visual_class)
{
    xcb_screen_iterator_t screens = xcb_setup_roots_iterator(
        xcb_get_setup(connection));
    for (; screens.rem; xcb_screen_next(&screens)) {
        xcb_depth_iterator_t depths = xcb_screen_allowed_depths_iterator(
            screens.data);
        for (; depths.rem; xcb_depth_next(&depths)) {
            xcb_visualtype_iterator_t visuals = xcb_depth_visuals_iterator(
                depths.data);
            for (; visuals.rem; xcb_visualtype_next(&visuals)) {
                if (visuals.data->visual_id == id) {
                    *red = visuals.data->red_mask;
                    *green = visuals.data->green_mask;
                    *blue = visuals.data->blue_mask;
                    *visual_class = visuals.data->_class;
                    return TRUE;
                }
            }
        }
    }
    return FALSE;
}

static gboolean channel_value(uint32_t pixel, uint32_t mask, guint8 *out)
{
    if (!mask || !out) return FALSE;
    guint shift = 0;
    while (((mask >> shift) & 1U) == 0U && shift < 31U) shift++;
    uint32_t field = mask >> shift;
    if ((field & (field + 1U)) != 0U) return FALSE;
    uint64_t maximum = field;
    *out = (guint8)((((uint64_t)(pixel & mask) >> shift) * 255U +
                     maximum / 2U) / maximum);
    return TRUE;
}

GBytes *preview_x11_capture_visible_window(xcb_connection_t *connection,
                                           xcb_window_t client,
                                           guint *width, guint *height,
                                           GError **error)
{
    if (width) *width = 0;
    if (height) *height = 0;
    if (!connection || client == XCB_WINDOW_NONE || !width || !height ||
        (error && *error)) {
        if (error && !*error)
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                PREVIEW_X11_ERROR_INVALID_ARGUMENT,
                "invalid X11 connection, window, or image dimensions");
        return NULL;
    }

    xcb_pixmap_t pixmap = XCB_PIXMAP_NONE;
    gint x = 0;
    gint y = 0;
    if (!preview_x11_name_visible_window(connection, client, &pixmap,
                                         &x, &y, error)) return NULL;
    xcb_get_window_attributes_reply_t *attributes = get_attributes(
        connection, client, error);
    if (!attributes) goto fail;
    guint image_width = 0;
    xcb_visualid_t visual = attributes->visual;
    free(attributes);

    xcb_get_geometry_reply_t *geometry = xcb_get_geometry_reply(connection,
        xcb_get_geometry(connection, client), NULL);
    if (!geometry) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNAVAILABLE, "client geometry is unavailable");
        goto fail;
    }
    image_width = geometry->width;
    guint image_height = geometry->height;
    guint depth = geometry->depth;
    free(geometry);
    if (!image_width || !image_height ||
        image_width > PREVIEW_X11_MAX_DIMENSION ||
        image_height > PREVIEW_X11_MAX_DIMENSION || x < 0 || y < 0) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNSUPPORTED,
            "visible window dimensions or crop exceed preview bounds");
        goto fail;
    }

    xcb_get_geometry_reply_t *pixmap_geometry = xcb_get_geometry_reply(
        connection, xcb_get_geometry(connection, pixmap), NULL);
    if (!pixmap_geometry || (uint64_t)x + image_width > pixmap_geometry->width ||
        (uint64_t)y + image_height > pixmap_geometry->height) {
        free(pixmap_geometry);
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNAVAILABLE,
            "visible client crop no longer matches its named pixmap");
        goto fail;
    }
    gboolean frame_pixmap = x != 0 || y != 0 ||
        pixmap_geometry->width != image_width ||
        pixmap_geometry->height != image_height;
    guint pixmap_depth = pixmap_geometry->depth;
    free(pixmap_geometry);
    if (frame_pixmap) {
        xcb_query_tree_reply_t *tree = xcb_query_tree_reply(connection,
            xcb_query_tree(connection, client), NULL);
        if (!tree || tree->parent == XCB_WINDOW_NONE ||
            tree->parent == tree->root) {
            free(tree);
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                PREVIEW_X11_ERROR_UNAVAILABLE,
                "named frame visual is unavailable");
            goto fail;
        }
        xcb_window_t frame = tree->parent;
        free(tree);
        xcb_get_window_attributes_reply_t *frame_attributes = get_attributes(
            connection, frame, error);
        if (!frame_attributes) goto fail;
        visual = frame_attributes->visual;
        free(frame_attributes);
        xcb_get_geometry_reply_t *frame_geometry = xcb_get_geometry_reply(
            connection, xcb_get_geometry(connection, frame), NULL);
        if (!frame_geometry || frame_geometry->depth != pixmap_depth) {
            free(frame_geometry);
            g_set_error_literal(error, PREVIEW_X11_ERROR,
                PREVIEW_X11_ERROR_UNSUPPORTED,
                "frame visual depth does not match its named pixmap");
            goto fail;
        }
        free(frame_geometry);
    }
    if (depth != pixmap_depth && !frame_pixmap) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNSUPPORTED,
            "client visual depth does not match the named pixmap");
        goto fail;
    }
    depth = pixmap_depth;

    uint32_t red_mask = 0, green_mask = 0, blue_mask = 0;
    guint8 visual_class = 0;
    if (!visual_masks(connection, visual, &red_mask, &green_mask, &blue_mask,
                      &visual_class)) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNSUPPORTED, "window visual is not available");
        goto fail;
    }
    if (visual_class != XCB_VISUAL_CLASS_TRUE_COLOR || depth > 24U) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNSUPPORTED,
            "only TrueColor visuals up to 24-bit depth can be captured");
        goto fail;
    }
    guint bits_per_pixel = 0;
    guint scanline_pad = 0;
    xcb_format_iterator_t formats = xcb_setup_pixmap_formats_iterator(
        xcb_get_setup(connection));
    for (; formats.rem; xcb_format_next(&formats)) {
        if (formats.data->depth == depth) {
            bits_per_pixel = formats.data->bits_per_pixel;
            scanline_pad = formats.data->scanline_pad;
            break;
        }
    }
    if ((bits_per_pixel != 16U && bits_per_pixel != 24U &&
         bits_per_pixel != 32U) || scanline_pad == 0U ||
        bits_per_pixel % 8U != 0U ||
        red_mask & green_mask || red_mask & blue_mask || green_mask & blue_mask) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNSUPPORTED,
            "window pixel format is unsupported");
        goto fail;
    }
    uint64_t row_bits = (uint64_t)image_width * bits_per_pixel;
    uint64_t padded_bits = ((row_bits + scanline_pad - 1U) / scanline_pad) *
                           scanline_pad;
    uint64_t source_size = (padded_bits / 8U) * image_height;
    uint64_t output_size = (uint64_t)image_width * image_height * 4U;
    if (source_size == 0U || source_size > PREVIEW_X11_MAX_BYTES ||
        output_size > PREVIEW_X11_MAX_OUTPUT_BYTES ||
        output_size > G_MAXSIZE) {
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNSUPPORTED,
            "visible window image exceeds the preview byte limit");
        goto fail;
    }

    xcb_generic_error_t *image_error = NULL;
    xcb_get_image_reply_t *image = xcb_get_image_reply(connection,
        xcb_get_image(connection, XCB_IMAGE_FORMAT_Z_PIXMAP, pixmap,
            (int16_t)x, (int16_t)y, (uint16_t)image_width,
            (uint16_t)image_height, UINT32_MAX), &image_error);
    if (image_error) {
        set_server_error(error, "capture visible XComposite pixmap", image_error);
        free(image);
        goto fail;
    }
    if (!image || xcb_get_image_data_length(image) != (int)source_size) {
        free(image);
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNAVAILABLE,
            "visible window image data is incomplete");
        goto fail;
    }
    guint8 *rgba = g_try_malloc((gsize)output_size);
    if (!rgba) {
        free(image);
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNAVAILABLE,
            "unable to allocate bounded preview image");
        goto fail;
    }
    const guint8 *source = xcb_get_image_data(image);
    guint pixel_bytes = bits_per_pixel / 8U;
    gboolean lsb_first = xcb_get_setup(connection)->image_byte_order ==
                         XCB_IMAGE_ORDER_LSB_FIRST;
    gboolean valid = TRUE;
    for (guint row = 0; row < image_height && valid; row++) {
        const guint8 *line = source + (gsize)row * (gsize)(padded_bits / 8U);
        for (guint col = 0; col < image_width; col++) {
            uint32_t pixel = 0;
            for (guint b = 0; b < pixel_bytes; b++) {
                guint shift = lsb_first ? b * 8U : (pixel_bytes - 1U - b) * 8U;
                pixel |= (uint32_t)line[(gsize)col * pixel_bytes + b] << shift;
            }
            gsize index = ((gsize)row * image_width + col) * 4U;
            valid = channel_value(pixel, red_mask, &rgba[index]) &&
                    channel_value(pixel, green_mask, &rgba[index + 1U]) &&
                    channel_value(pixel, blue_mask, &rgba[index + 2U]);
            rgba[index + 3U] = 255U;
            if (!valid) break;
        }
    }
    free(image);
    xcb_free_pixmap(connection, pixmap);
    if (!valid) {
        g_free(rgba);
        g_set_error_literal(error, PREVIEW_X11_ERROR,
            PREVIEW_X11_ERROR_UNSUPPORTED,
            "window visual has non-contiguous color channels");
        return NULL;
    }
    *width = image_width;
    *height = image_height;
    return g_bytes_new_take(rgba, (gsize)output_size);

fail:
    xcb_free_pixmap(connection, pixmap);
    return NULL;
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
    (void)xcb_damage_destroy(connection, damage);
    (void)xcb_flush(connection);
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
