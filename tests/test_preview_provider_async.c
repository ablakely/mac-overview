#include "preview_provider.h"

#include <string.h>

struct result {
    GMainLoop *loop;
    GBytes *pixels;
    guint32 window_id;
    guint64 generation;
    guint width;
    guint height;
    GError *error;
};

static void capture_done(GObject *source, GAsyncResult *async_result,
                         gpointer user_data)
{
    (void)source;
    struct result *result = user_data;
    result->pixels = preview_provider_capture_visible_finish(async_result,
        &result->window_id, &result->generation, &result->width,
        &result->height, &result->error);
    g_main_loop_quit(result->loop);
}

static void test_rejects_zero_window(void)
{
    struct result result = { .loop = g_main_loop_new(NULL, FALSE) };
    g_assert_nonnull(result.loop);
    preview_provider_capture_visible_async(NULL, XCB_WINDOW_NONE, 1U, NULL,
                                            capture_done, &result);
    g_main_loop_run(result.loop);
    g_assert_null(result.pixels);
    g_assert_error(result.error, PREVIEW_X11_ERROR,
                   PREVIEW_X11_ERROR_INVALID_ARGUMENT);
    g_assert_cmpuint(result.width, ==, 0U);
    g_assert_cmpuint(result.height, ==, 0U);
    g_clear_error(&result.error);
    g_main_loop_unref(result.loop);
}

static void test_rejects_overlong_display_name(void)
{
    gchar display_name[257];
    memset(display_name, 'x', sizeof(display_name) - 1U);
    display_name[sizeof(display_name) - 1U] = '\0';
    struct result result = { .loop = g_main_loop_new(NULL, FALSE) };
    result.width = 123U;
    result.height = 456U;
    g_assert_nonnull(result.loop);
    preview_provider_capture_visible_async(display_name, 1U, 1U, NULL,
                                            capture_done, &result);
    g_main_loop_run(result.loop);
    g_assert_null(result.pixels);
    g_assert_error(result.error, PREVIEW_X11_ERROR,
                   PREVIEW_X11_ERROR_INVALID_ARGUMENT);
    g_assert_cmpuint(result.width, ==, 0U);
    g_assert_cmpuint(result.height, ==, 0U);
    g_clear_error(&result.error);
    g_main_loop_unref(result.loop);
}

static void test_rejects_zero_generation(void)
{
    struct result result = { .loop = g_main_loop_new(NULL, FALSE) };
    g_assert_nonnull(result.loop);
    preview_provider_capture_visible_async(NULL, 1U, 0U, NULL,
                                            capture_done, &result);
    g_main_loop_run(result.loop);
    g_assert_null(result.pixels);
    g_assert_error(result.error, PREVIEW_X11_ERROR,
                   PREVIEW_X11_ERROR_INVALID_ARGUMENT);
    g_assert_cmpuint(result.window_id, ==, 0U);
    g_assert_cmpuint(result.generation, ==, 0U);
    g_clear_error(&result.error);
    g_main_loop_unref(result.loop);
}

static void test_rejects_invalid_utf8_display_name(void)
{
    const gchar display_name[] = {(gchar)0xff, '\0'};
    struct result result = { .loop = g_main_loop_new(NULL, FALSE) };
    g_assert_nonnull(result.loop);
    preview_provider_capture_visible_async(display_name, 1U, 1U, NULL,
                                            capture_done, &result);
    g_main_loop_run(result.loop);
    g_assert_null(result.pixels);
    g_assert_error(result.error, PREVIEW_X11_ERROR,
                   PREVIEW_X11_ERROR_INVALID_ARGUMENT);
    g_assert_cmpuint(result.window_id, ==, 0U);
    g_assert_cmpuint(result.generation, ==, 0U);
    g_assert_cmpuint(result.width, ==, 0U);
    g_assert_cmpuint(result.height, ==, 0U);
    g_clear_error(&result.error);
    g_main_loop_unref(result.loop);
}

static void test_honors_pre_cancelled_request(void)
{
    struct result result = { .loop = g_main_loop_new(NULL, FALSE) };
    GCancellable *cancellable = g_cancellable_new();
    g_assert_nonnull(result.loop);
    g_assert_nonnull(cancellable);
    g_cancellable_cancel(cancellable);
    preview_provider_capture_visible_async(NULL, 1U, 1U, cancellable,
                                            capture_done, &result);
    g_main_loop_run(result.loop);
    g_assert_null(result.pixels);
    g_assert_error(result.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_clear_error(&result.error);
    g_object_unref(cancellable);
    g_main_loop_unref(result.loop);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/preview-provider/async/zero-window",
                    test_rejects_zero_window);
    g_test_add_func("/preview-provider/async/overlong-display",
                    test_rejects_overlong_display_name);
    g_test_add_func("/preview-provider/async/zero-generation",
                    test_rejects_zero_generation);
    g_test_add_func("/preview-provider/async/invalid-utf8",
                    test_rejects_invalid_utf8_display_name);
    g_test_add_func("/preview-provider/async/pre-cancelled",
                    test_honors_pre_cancelled_request);
    return g_test_run();
}
