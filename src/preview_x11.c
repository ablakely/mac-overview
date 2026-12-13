#include "preview_x11.h"

#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <stdio.h>
#include <string.h>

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
