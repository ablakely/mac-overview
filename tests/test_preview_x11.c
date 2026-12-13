#include "preview_x11.h"

static void test_visible_name_requirements(void)
{
    struct preview_x11_capabilities capabilities = {0};
    g_assert_false(preview_x11_may_name_visible_window(&capabilities));
    capabilities.composite = TRUE;
    capabilities.composite_major = 0;
    capabilities.composite_minor = 1;
    capabilities.compositor_owner = 42;
    g_assert_false(preview_x11_may_name_visible_window(&capabilities));
    capabilities.composite_minor = 2;
    g_assert_true(preview_x11_may_name_visible_window(&capabilities));
    capabilities.compositor_owner = None;
    g_assert_false(preview_x11_may_name_visible_window(&capabilities));
    capabilities.compositor_owner = 42;
    capabilities.composite = FALSE;
    g_assert_false(preview_x11_may_name_visible_window(&capabilities));
}

static void test_probe_rejects_missing_display(void)
{
    struct preview_x11_capabilities capabilities = {
        .composite = TRUE,
        .damage = TRUE,
        .composite_major = 1,
        .composite_minor = 2,
        .compositor_owner = 42
    };
    g_assert_false(preview_x11_probe(NULL, 0, &capabilities));
    g_assert_false(capabilities.composite);
    g_assert_false(capabilities.damage);
    g_assert_cmpuint(capabilities.compositor_owner, ==, None);
}

static void test_name_rejects_invalid_arguments(void)
{
    xcb_pixmap_t pixmap = 42;
    gint offset_x = 4;
    gint offset_y = 5;
    GError *error = NULL;
    g_assert_false(preview_x11_name_visible_window(NULL, 1, &pixmap,
        &offset_x, &offset_y, &error));
    g_assert_cmpuint(pixmap, ==, XCB_PIXMAP_NONE);
    g_assert_cmpint(offset_x, ==, 0);
    g_assert_cmpint(offset_y, ==, 0);
    g_assert_error(error, PREVIEW_X11_ERROR,
                   PREVIEW_X11_ERROR_INVALID_ARGUMENT);
    g_clear_error(&error);
    g_assert_false(preview_x11_name_visible_window(NULL, 1, &pixmap,
        NULL, NULL, NULL));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/preview-x11/visible-requirements", test_visible_name_requirements);
    g_test_add_func("/preview-x11/no-display", test_probe_rejects_missing_display);
    g_test_add_func("/preview-x11/name-invalid-arguments",
                    test_name_rejects_invalid_arguments);
    return g_test_run();
}
