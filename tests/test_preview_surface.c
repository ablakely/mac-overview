#include "preview_surface.h"

#include <math.h>

static GBytes *checkerboard_rgba(guint width, guint height)
{
    gsize length = (gsize)width * height * 4U;
    guint8 *pixels = g_malloc(length);
    for (guint y = 0; y < height; y++) {
        for (guint x = 0; x < width; x++) {
            gboolean white = (x + y) % 2U != 0U;
            gsize index = ((gsize)y * width + x) * 4U;
            pixels[index] = white ? 255U : 0U;
            pixels[index + 1U] = white ? 255U : 0U;
            pixels[index + 2U] = white ? 255U : 0U;
            pixels[index + 3U] = 255U;
        }
    }
    return g_bytes_new_take(pixels, length);
}

static void test_downsample_is_bounded_and_preserves_aspect(void)
{
    GBytes *pixels = checkerboard_rgba(2880U, 1800U);
    struct preview_cache_entry entry = {
        .width = 2880U, .height = 1800U, .pixels = pixels
    };
    cairo_surface_t *surface = preview_surface_new(&entry);
    g_assert_nonnull(surface);
    g_assert_cmpint(cairo_image_surface_get_width(surface), ==, 230);
    g_assert_cmpint(cairo_image_surface_get_height(surface), ==, 144);
    g_assert_cmpint(cairo_surface_status(surface), ==, CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(surface);
    g_bytes_unref(pixels);
}

static void test_bilinear_filter_smooths_checkerboard(void)
{
    GBytes *pixels = checkerboard_rgba(512U, 288U);
    struct preview_cache_entry entry = {
        .width = 512U, .height = 288U, .pixels = pixels
    };
    cairo_surface_t *surface = preview_surface_new(&entry);
    g_assert_nonnull(surface);
    g_assert_cmpint(cairo_image_surface_get_width(surface), ==, 256);
    g_assert_cmpint(cairo_image_surface_get_height(surface), ==, 144);
    guint32 *data = (guint32 *)cairo_image_surface_get_data(surface);
    gint stride = cairo_image_surface_get_stride(surface);
    guint32 center = *(guint32 *)((guint8 *)data +
        (gsize)72U * (gsize)stride + (gsize)128U * sizeof(guint32));
    g_assert_cmpuint((center >> 16) & 0xffU, ==, 128U);
    g_assert_cmpuint((center >> 8) & 0xffU, ==, 128U);
    g_assert_cmpuint(center & 0xffU, ==, 128U);
    g_assert_cmpuint(center >> 24, ==, 255U);
    cairo_surface_destroy(surface);
    g_bytes_unref(pixels);
}

static void test_invalid_pixel_length_is_rejected(void)
{
    guint8 pixels[3] = {0U, 0U, 0U};
    GBytes *bytes = g_bytes_new(pixels, sizeof(pixels));
    struct preview_cache_entry entry = {
        .width = 1U, .height = 1U, .pixels = bytes
    };
    g_assert_null(preview_surface_new(&entry));
    g_bytes_unref(bytes);
}

static void test_fit_letterboxes_without_distortion(void)
{
    struct preview_fit_rect fit = {0};
    g_assert_true(preview_surface_fit(200.0, 100.0, 4.0, 3.0, &fit));
    g_assert_cmpfloat_with_epsilon(fit.width, 133.333333, 0.001);
    g_assert_cmpfloat_with_epsilon(fit.height, 100.0, 0.001);
    g_assert_cmpfloat_with_epsilon(fit.x, 33.333333, 0.001);
    g_assert_cmpfloat_with_epsilon(fit.y, 0.0, 0.001);
    g_assert_cmpfloat_with_epsilon(fit.width / fit.height, 4.0 / 3.0,
                                   0.00001);
    g_assert_false(preview_surface_fit(0.0, 100.0, 4.0, 3.0, &fit));
    g_assert_false(preview_surface_fit(200.0, 100.0, NAN, 3.0, &fit));
}

struct async_result {
    GMainLoop *loop;
    cairo_surface_t *surface;
    GThread *main_thread;
};

static void surface_ready(GObject *source, GAsyncResult *result,
                          gpointer user_data)
{
    (void)source;
    struct async_result *test = user_data;
    g_assert_true(g_thread_self() == test->main_thread);
    test->surface = preview_surface_new_finish(result, NULL);
    g_main_loop_quit(test->loop);
}

static void test_async_conversion_returns_to_main_context(void)
{
    GBytes *pixels = checkerboard_rgba(2880U, 1800U);
    struct preview_cache_entry entry = {
        .width = 2880U, .height = 1800U, .pixels = pixels
    };
    struct async_result test = {
        .loop = g_main_loop_new(NULL, FALSE),
        .main_thread = g_thread_self()
    };
    preview_surface_new_async(NULL, &entry, NULL, surface_ready, &test);
    g_main_loop_run(test.loop);
    g_assert_nonnull(test.surface);
    g_assert_cmpint(cairo_image_surface_get_width(test.surface), ==, 230);
    g_assert_cmpint(cairo_image_surface_get_height(test.surface), ==, 144);
    cairo_surface_destroy(test.surface);
    g_main_loop_unref(test.loop);
    g_bytes_unref(pixels);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/preview-surface/bounded-aspect",
                    test_downsample_is_bounded_and_preserves_aspect);
    g_test_add_func("/preview-surface/bilinear-filter",
                    test_bilinear_filter_smooths_checkerboard);
    g_test_add_func("/preview-surface/reject-invalid-length",
                    test_invalid_pixel_length_is_rejected);
    g_test_add_func("/preview-surface/fit-letterbox",
                    test_fit_letterboxes_without_distortion);
    g_test_add_func("/preview-surface/async-main-context",
                    test_async_conversion_returns_to_main_context);
    return g_test_run();
}
