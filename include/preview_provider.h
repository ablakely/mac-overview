#ifndef MAC_OVERVIEW_PREVIEW_PROVIDER_H
#define MAC_OVERVIEW_PREVIEW_PROVIDER_H

#include "preview_cache.h"
#include "preview_x11.h"
#include <gio/gio.h>

/* Capture a visible client into the bounded application-owned preview cache.
 * This performs synchronous XCB calls and must not run from a render callback. */
gboolean preview_provider_capture_visible(struct preview_cache *cache,
                                          xcb_connection_t *connection,
                                          xcb_window_t client,
                                          guint32 window_id,
                                          guint64 generation,
                                          GError **error);

/* Asynchronously capture a visible X11 client using a private XCB connection.
 * Generation must increase whenever an XID is destroyed/reused. The callback
 * runs in the caller's main context. Finish returns caller-owned RGBA8 bytes
 * plus the captured identity; compare it to current i3 state before caching.
 * Cancellation suppresses delivery but cannot interrupt an in-flight X request. */
void preview_provider_capture_visible_async(const gchar *display_name,
                                            xcb_window_t client,
                                            guint64 generation,
                                            GCancellable *cancellable,
                                            GAsyncReadyCallback callback,
                                            gpointer user_data);
GBytes *preview_provider_capture_visible_finish(GAsyncResult *result,
                                                guint32 *window_id,
                                                guint64 *generation,
                                                guint *width,
                                                guint *height,
                                                GError **error);
/* Consume a successful async result into the bounded cache only when its XID
 * generation still matches the caller's current i3 model. If the matching
 * source has since become hidden, retain the copied pixels as CACHED. */
gboolean preview_provider_capture_visible_store_finish(
    struct preview_cache *cache, GAsyncResult *result,
    guint32 current_window_id, guint64 current_generation,
    gboolean currently_visible, GError **error);

#endif
