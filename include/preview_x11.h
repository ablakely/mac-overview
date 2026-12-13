#ifndef MAC_OVERVIEW_PREVIEW_X11_H
#define MAC_OVERVIEW_PREVIEW_X11_H

#include <X11/Xlib.h>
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

#endif
