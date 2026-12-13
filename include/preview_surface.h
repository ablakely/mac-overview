#ifndef MAC_OVERVIEW_PREVIEW_SURFACE_H
#define MAC_OVERVIEW_PREVIEW_SURFACE_H

#include "preview_cache.h"

#include <cairo.h>

cairo_surface_t *preview_surface_new(
    const struct preview_cache_entry *entry);

#endif
