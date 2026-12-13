#include "preview_surface.h"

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

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/preview-surface/bounded-aspect",
                    test_downsample_is_bounded_and_preserves_aspect);
    g_test_add_func("/preview-surface/bilinear-filter",
                    test_bilinear_filter_smooths_checkerboard);
    g_test_add_func("/preview-surface/reject-invalid-length",
                    test_invalid_pixel_length_is_rejected);
    return g_test_run();
}
