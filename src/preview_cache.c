#include "preview_cache.h"

enum { PREVIEW_CACHE_ERROR_INVALID, PREVIEW_CACHE_ERROR_LIMIT };

static GQuark preview_cache_error_quark(void)
{
    return g_quark_from_static_string("mac-overview-preview-cache-error");
}

#define PREVIEW_CACHE_ERROR (preview_cache_error_quark())

struct preview_cache {
    GHashTable *entries;
    gsize total_bytes;
};

static void entry_free(gpointer data)
{
    struct preview_cache_entry *entry = data;
    if (!entry) return;
    g_clear_pointer(&entry->pixels, g_bytes_unref);
    g_free(entry);
}

struct preview_cache *preview_cache_new(void)
{
    struct preview_cache *cache = g_try_malloc0(sizeof(*cache));
    if (!cache) return NULL;
    cache->entries = g_hash_table_new_full(g_direct_hash, g_direct_equal,
                                           NULL, entry_free);
    if (!cache->entries) {
        g_free(cache);
        return NULL;
    }
    return cache;
}

void preview_cache_free(struct preview_cache *cache)
{
    if (!cache) return;
    g_clear_pointer(&cache->entries, g_hash_table_unref);
    g_free(cache);
}

static struct preview_cache_entry *entry_get_or_create(
    struct preview_cache *cache, guint32 window_id, guint64 generation)
{
    struct preview_cache_entry *entry = g_hash_table_lookup(
        cache->entries, GUINT_TO_POINTER(window_id));
    if (entry && generation < entry->generation) return NULL;
    if (entry && entry->generation != generation) {
        if (entry->pixels) {
            gsize old_length = 0;
            g_bytes_get_data(entry->pixels, &old_length);
            cache->total_bytes -= old_length;
        }
        g_hash_table_remove(cache->entries, GUINT_TO_POINTER(window_id));
        entry = NULL;
    }
    if (!entry) {
        if (g_hash_table_size(cache->entries) >=
            MAC_OVERVIEW_PREVIEW_CACHE_MAX_ENTRIES)
            return NULL;
        entry = g_try_malloc0(sizeof(*entry));
        if (!entry) return NULL;
        entry->window_id = window_id;
        entry->generation = generation;
        entry->state = PREVIEW_CACHE_PLACEHOLDER;
        g_hash_table_insert(cache->entries, GUINT_TO_POINTER(window_id), entry);
    }
    return entry;
}

gboolean preview_cache_store_live(struct preview_cache *cache,
    guint32 window_id, guint64 generation, guint width, guint height,
    gboolean source_visible, GBytes *pixels, GError **error)
{
    if (!cache || !cache->entries || window_id == 0 || generation == 0 ||
        !source_visible || !pixels || width == 0 || height == 0 ||
        width > MAC_OVERVIEW_PREVIEW_MAX_DIMENSION ||
        height > MAC_OVERVIEW_PREVIEW_MAX_DIMENSION) {
        g_set_error_literal(error, PREVIEW_CACHE_ERROR,
            PREVIEW_CACHE_ERROR_INVALID,
            "preview capture needs a visible window and valid bounded dimensions");
        return FALSE;
    }
    const struct preview_cache_entry *current = preview_cache_lookup(cache,
                                                                      window_id);
    if (current && generation < current->generation) {
        g_set_error_literal(error, PREVIEW_CACHE_ERROR,
            PREVIEW_CACHE_ERROR_INVALID,
            "stale preview generation cannot replace a newer snapshot");
        return FALSE;
    }
    gsize length = 0;
    g_bytes_get_data(pixels, &length);
    if (length == 0 || length > MAC_OVERVIEW_PREVIEW_MAX_BYTES) {
        g_set_error_literal(error, PREVIEW_CACHE_ERROR,
            PREVIEW_CACHE_ERROR_LIMIT, "preview snapshot exceeds its byte limit");
        return FALSE;
    }
    const struct preview_cache_entry *existing = preview_cache_lookup(cache,
                                                                       window_id);
    gsize old_length = 0;
    if (existing && existing->pixels)
        g_bytes_get_data(existing->pixels, &old_length);
    gsize replaced_length = existing && existing->generation == generation
        ? old_length : 0U;
    if (length > MAC_OVERVIEW_PREVIEW_CACHE_MAX_BYTES -
                 (cache->total_bytes - old_length)) {
        g_set_error_literal(error, PREVIEW_CACHE_ERROR,
            PREVIEW_CACHE_ERROR_LIMIT,
            "preview cache has reached its total byte limit");
        return FALSE;
    }
    struct preview_cache_entry *entry = entry_get_or_create(
        cache, window_id, generation);
    if (!entry) {
        g_set_error_literal(error, PREVIEW_CACHE_ERROR,
            PREVIEW_CACHE_ERROR_LIMIT, "unable to allocate preview cache entry");
        return FALSE;
    }
    g_clear_pointer(&entry->pixels, g_bytes_unref);
    entry->pixels = g_bytes_ref(pixels);
    cache->total_bytes = cache->total_bytes - replaced_length + length;
    entry->width = width;
    entry->height = height;
    entry->state = PREVIEW_CACHE_LIVE;
    return TRUE;
}

gboolean preview_cache_set_visibility(struct preview_cache *cache,
    guint32 window_id, guint64 generation, gboolean visible)
{
    if (!cache || !cache->entries || window_id == 0 || generation == 0)
        return FALSE;
    const struct preview_cache_entry *current = preview_cache_lookup(cache,
                                                                      window_id);
    if (current && generation < current->generation) return FALSE;
    struct preview_cache_entry *entry = entry_get_or_create(
        cache, window_id, generation);
    if (!entry) return FALSE;
    if (!entry->pixels)
        entry->state = PREVIEW_CACHE_PLACEHOLDER;
    else if (!visible || entry->state == PREVIEW_CACHE_CACHED)
        entry->state = PREVIEW_CACHE_CACHED;
    return TRUE;
}

void preview_cache_resize(struct preview_cache *cache, guint32 window_id,
                          guint64 generation, guint width, guint height)
{
    if (!cache || !cache->entries || window_id == 0 || generation == 0 ||
        width == 0 || height == 0 ||
        width > MAC_OVERVIEW_PREVIEW_MAX_DIMENSION ||
        height > MAC_OVERVIEW_PREVIEW_MAX_DIMENSION)
        return;
    const struct preview_cache_entry *current = preview_cache_lookup(cache,
                                                                      window_id);
    if (current && generation < current->generation) return;
    struct preview_cache_entry *entry = entry_get_or_create(
        cache, window_id, generation);
    if (!entry) return;
    if (entry->pixels) {
        gsize old_length = 0;
        g_bytes_get_data(entry->pixels, &old_length);
        cache->total_bytes -= old_length;
    }
    g_clear_pointer(&entry->pixels, g_bytes_unref);
    entry->width = width;
    entry->height = height;
    entry->state = PREVIEW_CACHE_PLACEHOLDER;
}

void preview_cache_invalidate(struct preview_cache *cache, guint32 window_id)
{
    if (!cache || !cache->entries || window_id == 0) return;
    const struct preview_cache_entry *entry = preview_cache_lookup(cache,
                                                                   window_id);
    if (entry && entry->pixels) {
        gsize old_length = 0;
        g_bytes_get_data(entry->pixels, &old_length);
        cache->total_bytes -= old_length;
    }
    g_hash_table_remove(cache->entries, GUINT_TO_POINTER(window_id));
}

const struct preview_cache_entry *preview_cache_lookup(
    const struct preview_cache *cache, guint32 window_id)
{
    if (!cache || !cache->entries || window_id == 0) return NULL;
    return g_hash_table_lookup(cache->entries, GUINT_TO_POINTER(window_id));
}
