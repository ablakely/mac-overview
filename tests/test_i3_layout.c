#include "i3_layout.h"

#include <math.h>
#include <string.h>

static struct i3_tree_node *parse_workspace(const gchar *json)
{
    GError *error = NULL;
    struct i3_tree_node *workspace = i3_tree_parse((const guint8 *)json,
        strlen(json), &error);
    g_assert_no_error(error);
    g_assert_nonnull(workspace);
    return workspace;
}

static void assert_near(gdouble actual, gdouble expected)
{
    g_assert_true(fabs(actual - expected) < 0.000001);
}

static void test_absolute_geometry_and_floating(void)
{
    const gchar *json =
        "{\"id\":10,\"type\":\"workspace\",\"name\":\"1: main\","
        "\"layout\":\"splith\",\"rect\":{\"x\":100,\"y\":50,"
        "\"width\":400,\"height\":200},\"nodes\":["
        "{\"id\":11,\"type\":\"con\",\"name\":\"left\",\"window\":234567,\"focused\":true,"
        "\"rect\":{\"x\":100,\"y\":50,\"width\":200,\"height\":200}},"
        "{\"id\":12,\"type\":\"con\",\"name\":\"right\","
        "\"rect\":{\"x\":300,\"y\":50,\"width\":200,\"height\":200}}],"
        "\"floating_nodes\":[{\"id\":13,\"type\":\"con\",\"name\":\"float\","
        "\"rect\":{\"x\":350,\"y\":75,\"width\":100,\"height\":100}}]}";
    struct i3_tree_node *workspace = parse_workspace(json);
    GError *error = NULL;
    struct i3_layout *layout = i3_layout_build(workspace, 10, &error);
    g_assert_no_error(error);
    g_assert_nonnull(layout);
    g_assert_cmpuint(layout->cells->len, ==, 3);
    g_assert_cmpuint(i3_layout_count_except_window(layout, 0U), ==, 3U);
    g_assert_cmpuint(i3_layout_count_except_window(layout, 234567U), ==, 2U);
    g_assert_cmpuint(i3_layout_count_except_window(layout, 999999U), ==, 3U);
    g_assert_cmpuint(i3_layout_count_except_window(NULL, 234567U), ==, 0U);
    const struct i3_layout_cell *left = g_ptr_array_index(layout->cells, 0);
    const struct i3_layout_cell *right = g_ptr_array_index(layout->cells, 1);
    const struct i3_layout_cell *floating = g_ptr_array_index(layout->cells, 2);
    assert_near(left->x, 0.0); assert_near(left->width, 0.5);
    assert_near(right->x, 0.5); assert_near(right->width, 0.5);
    assert_near(floating->x, 0.625); assert_near(floating->y, 0.125);
    assert_near(floating->width, 0.25); assert_near(floating->height, 0.5);
    g_assert_true(left->focused);
    g_assert_cmpuint(left->window_id, ==, 234567);
    g_assert_true(floating->floating);
    g_assert_cmpstr(right->name, ==, "right");
    /* Coordinates match the GTK drawing area's eight-pixel inset. The
     * floating leaf overlaps the tiled right leaf and must win hit testing. */
    g_assert_cmpint(i3_layout_hit_test(layout, 420, 210, 8 + 0.70 * 404,
                                       8 + 0.25 * 194), ==, 13);
    g_assert_cmpint(i3_layout_hit_test(layout, 420, 210, 8 + 0.10 * 404,
                                       8 + 0.50 * 194), ==, 11);
    g_assert_cmpint(i3_layout_hit_test(layout, 420, 210, 2, 2), ==, 0);
    g_assert_cmpint(i3_layout_hit_test(layout, 420, 210, NAN, 10), ==, 0);
    i3_layout_free(layout);
    i3_tree_node_free(workspace);
}

static void test_equal_slot_fallback_and_clipping(void)
{
    const gchar *fallback_json =
        "{\"id\":20,\"type\":\"workspace\",\"name\":\"2\","
        "\"layout\":\"splitv\",\"nodes\":["
        "{\"id\":21,\"type\":\"con\",\"name\":\"top\"},"
        "{\"id\":22,\"type\":\"con\",\"name\":\"bottom\"}]}";
    struct i3_tree_node *workspace = parse_workspace(fallback_json);
    GError *error = NULL;
    struct i3_layout *layout = i3_layout_build(workspace, 10, &error);
    g_assert_no_error(error);
    g_assert_cmpuint(layout->cells->len, ==, 2);
    const struct i3_layout_cell *top = g_ptr_array_index(layout->cells, 0);
    const struct i3_layout_cell *bottom = g_ptr_array_index(layout->cells, 1);
    assert_near(top->y, 0.0); assert_near(top->height, 0.5);
    assert_near(bottom->y, 0.5); assert_near(bottom->height, 0.5);
    i3_layout_free(layout);
    i3_tree_node_free(workspace);

    const gchar *clipping_json =
        "{\"id\":30,\"type\":\"workspace\",\"name\":\"3\","
        "\"rect\":{\"x\":0,\"y\":0,\"width\":400,\"height\":200},"
        "\"nodes\":[{\"id\":31,\"type\":\"con\",\"rect\":{"
        "\"x\":-100,\"y\":0,\"width\":300,\"height\":200}},"
        "{\"id\":32,\"type\":\"con\",\"rect\":{\"x\":400,\"y\":0,"
        "\"width\":100,\"height\":200}}]}";
    workspace = parse_workspace(clipping_json);
    layout = i3_layout_build(workspace, 10, &error);
    g_assert_no_error(error);
    g_assert_cmpuint(layout->cells->len, ==, 2);
    assert_near(((struct i3_layout_cell *)g_ptr_array_index(layout->cells, 0))->x, 0.0);
    assert_near(((struct i3_layout_cell *)g_ptr_array_index(layout->cells, 0))->width, 0.5);
    assert_near(((struct i3_layout_cell *)g_ptr_array_index(layout->cells, 1))->x, 1.0);
    assert_near(((struct i3_layout_cell *)g_ptr_array_index(layout->cells, 1))->width, 0.0);
    i3_layout_free(layout);
    i3_tree_node_free(workspace);
}

static void test_cell_limit_and_invalid_input(void)
{
    const gchar *json =
        "{\"id\":40,\"type\":\"workspace\",\"name\":\"4\",\"nodes\":["
        "{\"id\":41,\"type\":\"con\"},{\"id\":42,\"type\":\"con\"}]}";
    struct i3_tree_node *workspace = parse_workspace(json);
    GError *error = NULL;
    struct i3_layout *layout = i3_layout_build(workspace, 1, &error);
    g_assert_no_error(error);
    g_assert_nonnull(layout);
    g_assert_cmpuint(layout->cells->len, ==, 1);
    g_assert_true(layout->truncated);
    i3_layout_free(layout);
    g_assert_null(i3_layout_build(workspace, 0, &error));
    g_assert_error(error, g_quark_from_static_string("i3-layout-error"), 0);
    g_clear_error(&error);
    i3_tree_node_free(workspace);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/i3-layout/absolute-and-floating",
                    test_absolute_geometry_and_floating);
    g_test_add_func("/i3-layout/fallback-and-clipping",
                    test_equal_slot_fallback_and_clipping);
    g_test_add_func("/i3-layout/limits-and-invalid", test_cell_limit_and_invalid_input);
    return g_test_run();
}
