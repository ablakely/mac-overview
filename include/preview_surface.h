#ifndef MAC_OVERVIEW_PREVIEW_SURFACE_H
#define MAC_OVERVIEW_PREVIEW_SURFACE_H

#include "preview_cache.h"

#include <cairo.h>
#include <gio/gio.h>

cairo_surface_t *preview_surface_new(
    const struct preview_cache_entry *entry);

void preview_surface_new_async(GObject *source_object,
                               const struct preview_cache_entry *entry,
                               GCancellable *cancellable,
                               GAsyncReadyCallback callback,
                               gpointer user_data);
cairo_surface_t *preview_surface_new_finish(GAsyncResult *result,
                                             GError **error);

#endif
