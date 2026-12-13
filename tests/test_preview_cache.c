#include "preview_cache.h"

static GBytes *pixels_new(gsize length)
{
    guint8 *data = g_malloc0(length ? length : 1U);
    return g_bytes_new_take(data, length);
}

static void test_live_cached_remap_lifecycle(void)
{
    struct preview_cache *cache = preview_cache_new();
    g_assert_nonnull(cache);
    GBytes *pixels = pixels_new(64);
    GError *error = NULL;
    g_assert_true(preview_cache_store_live(cache, 17, 1, 4, 4, TRUE,
                                            pixels, &error));
    g_assert_no_error(error);
    const struct preview_cache_entry *entry = preview_cache_lookup(cache, 17);
    g_assert_nonnull(entry);
    g_assert_cmpint(entry->state, ==, PREVIEW_CACHE_LIVE);
    g_assert_true(entry->pixels == pixels);

    g_assert_true(preview_cache_set_visibility(cache, 17, 1, FALSE));
    g_assert_cmpint(preview_cache_lookup(cache, 17)->state, ==,
                    PREVIEW_CACHE_CACHED);
    /* Reappearing does not make the old pixels fresh; a new capture must. */
    g_assert_true(preview_cache_set_visibility(cache, 17, 1, TRUE));
    g_assert_cmpint(preview_cache_lookup(cache, 17)->state, ==,
                    PREVIEW_CACHE_CACHED);
    g_assert_true(preview_cache_store_live(cache, 17, 1, 4, 4, TRUE,
                                           pixels, &error));
    g_assert_no_error(error);
    g_assert_cmpint(preview_cache_lookup(cache, 17)->state, ==,
                    PREVIEW_CACHE_LIVE);

    preview_cache_resize(cache, 17, 1, 8, 4);
    entry = preview_cache_lookup(cache, 17);
    g_assert_cmpint(entry->state, ==, PREVIEW_CACHE_PLACEHOLDER);
    g_assert_null(entry->pixels);
    g_assert_cmpuint(entry->width, ==, 8);
    preview_cache_invalidate(cache, 17);
    g_assert_null(preview_cache_lookup(cache, 17));
    g_bytes_unref(pixels);
    preview_cache_free(cache);
}

static void test_hidden_capture_is_rejected(void)
{
    struct preview_cache *cache = preview_cache_new();
    GBytes *pixels = pixels_new(8);
    GError *error = NULL;
    g_assert_false(preview_cache_store_live(cache, 4, 1, 2, 2, FALSE,
                                             pixels, &error));
    g_assert_error(error,
        g_quark_from_static_string("mac-overview-preview-cache-error"), 0);
    g_clear_error(&error);
    g_assert_null(preview_cache_lookup(cache, 4));
    g_bytes_unref(pixels);
    preview_cache_free(cache);
}

static void test_generation_change_discards_reused_id(void)
{
    struct preview_cache *cache = preview_cache_new();
    GBytes *pixels = pixels_new(8);
    GError *error = NULL;
    g_assert_true(preview_cache_store_live(cache, 9, 100, 2, 2, TRUE,
                                            pixels, &error));
    g_assert_no_error(error);
    g_assert_true(preview_cache_set_visibility(cache, 9, 101, FALSE));
    const struct preview_cache_entry *entry = preview_cache_lookup(cache, 9);
    g_assert_cmpuint(entry->generation, ==, 101);
    g_assert_cmpint(entry->state, ==, PREVIEW_CACHE_PLACEHOLDER);
    g_assert_null(entry->pixels);
    g_bytes_unref(pixels);
    preview_cache_free(cache);
}

static void test_late_generation_cannot_regress_cache(void)
{
    struct preview_cache *cache = preview_cache_new();
    GBytes *new_pixels = pixels_new(16);
    GBytes *late_pixels = pixels_new(8);
    GError *error = NULL;
    g_assert_true(preview_cache_store_live(cache, 19, 101, 2, 2, TRUE,
                                            new_pixels, &error));
    g_assert_no_error(error);
    g_assert_false(preview_cache_store_live(cache, 19, 100, 1, 2, TRUE,
                                             late_pixels, &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    g_assert_false(preview_cache_set_visibility(cache, 19, 100, FALSE));
    preview_cache_resize(cache, 19, 100, 1, 1);
    const struct preview_cache_entry *entry = preview_cache_lookup(cache, 19);
    g_assert_nonnull(entry);
    g_assert_cmpuint(entry->generation, ==, 101U);
    g_assert_cmpuint(entry->width, ==, 2U);
    g_assert_cmpuint(entry->height, ==, 2U);
    g_assert_true(entry->pixels == new_pixels);
    g_assert_cmpint(entry->state, ==, PREVIEW_CACHE_LIVE);
    g_bytes_unref(late_pixels);
    g_bytes_unref(new_pixels);
    preview_cache_free(cache);
}

static void test_capture_bounds(void)
{
    struct preview_cache *cache = preview_cache_new();
    GBytes *pixels = pixels_new(8);
    GError *error = NULL;
    g_assert_false(preview_cache_store_live(cache, 1, 1,
        MAC_OVERVIEW_PREVIEW_MAX_DIMENSION + 1U, 2, TRUE, pixels, &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    GBytes *too_large = pixels_new(MAC_OVERVIEW_PREVIEW_MAX_BYTES + 1U);
    g_assert_false(preview_cache_store_live(cache, 1, 1, 2, 2, TRUE,
                                             too_large, &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    g_bytes_unref(too_large);
    g_bytes_unref(pixels);
    preview_cache_free(cache);
}

static void test_total_memory_and_entry_bounds(void)
{
    struct preview_cache *cache = preview_cache_new();
    GBytes *snapshot = pixels_new(MAC_OVERVIEW_PREVIEW_MAX_BYTES);
    GError *error = NULL;
    guint32 maximum_snapshots = MAC_OVERVIEW_PREVIEW_CACHE_MAX_BYTES /
                               MAC_OVERVIEW_PREVIEW_MAX_BYTES;
    for (guint32 id = 1; id <= maximum_snapshots; id++)
        g_assert_true(preview_cache_store_live(cache, id, 1, 2, 2, TRUE,
                                                snapshot, &error));
    g_assert_no_error(error);
    guint32 next_id = maximum_snapshots + 1U;
    gsize remainder = MAC_OVERVIEW_PREVIEW_CACHE_MAX_BYTES -
                      maximum_snapshots * MAC_OVERVIEW_PREVIEW_MAX_BYTES;
    GBytes *remainder_pixels = pixels_new(remainder);
    g_assert_true(preview_cache_store_live(cache, next_id, 1, 1, 1, TRUE,
                                            remainder_pixels, &error));
    g_assert_no_error(error);
    GBytes *small = pixels_new(1);
    g_assert_false(preview_cache_store_live(cache, next_id + 1U, 1, 1, 1,
                                             TRUE, small, &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    preview_cache_invalidate(cache, 1);
    g_assert_true(preview_cache_store_live(cache, next_id + 1U, 1, 1, 1,
                                            TRUE, small, &error));
    g_assert_no_error(error);
    g_bytes_unref(small);
    g_bytes_unref(remainder_pixels);
    g_bytes_unref(snapshot);
    preview_cache_free(cache);

    cache = preview_cache_new();
    for (guint32 id = 1; id <= MAC_OVERVIEW_PREVIEW_CACHE_MAX_ENTRIES; id++)
        g_assert_true(preview_cache_set_visibility(cache, id, 1, FALSE));
    g_assert_false(preview_cache_set_visibility(cache,
        MAC_OVERVIEW_PREVIEW_CACHE_MAX_ENTRIES + 1U, 1, FALSE));
    preview_cache_free(cache);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/preview-cache/lifecycle", test_live_cached_remap_lifecycle);
    g_test_add_func("/preview-cache/hidden-capture", test_hidden_capture_is_rejected);
    g_test_add_func("/preview-cache/id-generation", test_generation_change_discards_reused_id);
    g_test_add_func("/preview-cache/stale-generation", test_late_generation_cannot_regress_cache);
    g_test_add_func("/preview-cache/bounds", test_capture_bounds);
    g_test_add_func("/preview-cache/total-bounds", test_total_memory_and_entry_bounds);
    return g_test_run();
}
