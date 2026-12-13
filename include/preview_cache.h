#ifndef MAC_OVERVIEW_PREVIEW_CACHE_H
#define MAC_OVERVIEW_PREVIEW_CACHE_H

#include <glib.h>

#define MAC_OVERVIEW_PREVIEW_MAX_BYTES (16U * 1024U * 1024U)
#define MAC_OVERVIEW_PREVIEW_MAX_DIMENSION 8192U
#define MAC_OVERVIEW_PREVIEW_CACHE_MAX_BYTES (64U * 1024U * 1024U)
#define MAC_OVERVIEW_PREVIEW_CACHE_MAX_ENTRIES 256U

enum preview_cache_state {
    PREVIEW_CACHE_PLACEHOLDER,
    PREVIEW_CACHE_LIVE,
    PREVIEW_CACHE_CACHED
};

struct preview_cache_entry {
    guint32 window_id;
    guint64 generation;
    guint width;
    guint height;
    enum preview_cache_state state;
    GBytes *pixels; /* Borrowed from the cache entry. */
};

struct preview_cache;

struct preview_cache *preview_cache_new(void);
void preview_cache_free(struct preview_cache *cache);
/* Generations are monotonically increasing per XID. Late updates for an
 * older generation are rejected/ignored so an async result cannot regress
 * the cache after XID reuse. */
gboolean preview_cache_store_live(struct preview_cache *cache,
    guint32 window_id, guint64 generation, guint width, guint height,
    gboolean source_visible, GBytes *pixels, GError **error);
gboolean preview_cache_set_visibility(struct preview_cache *cache,
    guint32 window_id, guint64 generation, gboolean visible);
void preview_cache_resize(struct preview_cache *cache, guint32 window_id,
                          guint64 generation, guint width, guint height);
void preview_cache_invalidate(struct preview_cache *cache, guint32 window_id);
const struct preview_cache_entry *preview_cache_lookup(
    const struct preview_cache *cache, guint32 window_id);

#endif
