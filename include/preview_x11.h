#ifndef MAC_OVERVIEW_PREVIEW_X11_H
#define MAC_OVERVIEW_PREVIEW_X11_H

#include <X11/Xlib.h>
#include <xcb/xcb.h>
#include <xcb/damage.h>
#include <glib.h>

struct preview_x11_capabilities {
    gboolean composite;
    gboolean damage;
    gint composite_major;
    gint composite_minor;
    Window compositor_owner;
};

/* Read-only extension and compositor-selection probe for one X11 screen. */
gboolean preview_x11_probe(Display *display, gint screen,
                           struct preview_x11_capabilities *capabilities);
/* This only means a visible-window attempt may work; it is not a guarantee. */
gboolean preview_x11_may_name_visible_window(
    const struct preview_x11_capabilities *capabilities);

/* Checked, read-only Composite lookup. The caller must free *pixmap with
 * xcb_free_pixmap() on the same connection. Offsets crop an i3 client out of
 * its visible frame when Picom redirects the frame rather than the client. */
gboolean preview_x11_name_visible_window(xcb_connection_t *connection,
                                         xcb_window_t client,
                                         xcb_pixmap_t *pixmap,
                                         gint *offset_x, gint *offset_y,
                                         GError **error);
/* Synchronously copies a viewable client crop from TrueColor visuals up to
 * depth 24 to caller-owned tightly packed opaque RGBA8 bytes. The caller must
 * unref the GBytes. Dimensions cap at 8192 and source/output buffers at 24 MiB;
 * call off the GTK render path. Other visuals return UNSUPPORTED. */
GBytes *preview_x11_capture_visible_window(xcb_connection_t *connection,
                                           xcb_window_t client,
                                           guint *width, guint *height,
                                           GError **error);
gboolean preview_x11_create_visible_damage(xcb_connection_t *connection,
                                           xcb_window_t window,
                                           xcb_damage_damage_t *damage,
                                           GError **error);
gboolean preview_x11_ack_damage(xcb_connection_t *connection,
                                xcb_damage_damage_t damage,
                                GError **error);
/* Queue watch destruction without waiting for a server round trip. */
void preview_x11_destroy_damage(xcb_connection_t *connection,
                                xcb_damage_damage_t damage);
GQuark preview_x11_error_quark(void);
#define PREVIEW_X11_ERROR (preview_x11_error_quark())
enum preview_x11_error {
    PREVIEW_X11_ERROR_INVALID_ARGUMENT,
    PREVIEW_X11_ERROR_UNAVAILABLE,
    PREVIEW_X11_ERROR_NOT_VISIBLE,
    PREVIEW_X11_ERROR_UNSUPPORTED,
    PREVIEW_X11_ERROR_SERVER,
    PREVIEW_X11_ERROR_STALE
};

#endif
