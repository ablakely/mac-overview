#include "i3_tree.h"
#include <glib.h>
#include <string.h>

static const gchar fixture[] =
    "{\"id\":1,\"type\":\"root\",\"layout\":\"output\",\"rect\":{\"x\":0,\"y\":0,\"width\":1920,\"height\":1080},\"nodes\":["
    "{\"id\":2,\"type\":\"output\",\"layout\":\"output\",\"nodes\":["
    "{\"id\":3,\"type\":\"workspace\",\"name\":\"1:web\",\"visible\":true,\"focused\":true,\"percent\":0.75,\"rect\":{\"x\":0,\"y\":0,\"width\":1440,\"height\":1080},"
    "\"layout\":\"splith\",\"nodes\":["
    "{\"id\":4,\"type\":\"con\",\"name\":\"tab group\",\"layout\":\"tabbed\",\"nodes\":["
    "{\"id\":5,\"type\":\"con\",\"name\":\"browser\",\"window\":123456,\"layout\":\"none\"}]}],"
    "\"floating_nodes\":[{\"id\":6,\"type\":\"floating_con\",\"name\":\"dialog\",\"layout\":\"none\"}]}]}]}";

static void test_nested_and_floating(void)
{
    GError *error = NULL;
    struct i3_tree_node *root = i3_tree_parse((const guint8 *)fixture, strlen(fixture), &error);
    g_assert_no_error(error); g_assert_nonnull(root);
    g_assert_cmpstr(root->type, ==, "root");
    g_assert_true(root->rect.valid); g_assert_cmpint(root->rect.width, ==, 1920);
    struct i3_tree_node *workspace = g_ptr_array_index(
        ((struct i3_tree_node *)g_ptr_array_index(root->nodes, 0))->nodes, 0);
    g_assert_cmpstr(workspace->name, ==, "1:web");
    g_assert_true(workspace->focused);
    g_assert_true(workspace->visible);
    g_assert_true(workspace->has_percent); g_assert_cmpfloat(workspace->percent, ==, 0.75);
    g_assert_true(workspace->rect.valid); g_assert_cmpint(workspace->rect.width, ==, 1440);
    g_assert_cmpstr(((struct i3_tree_node *)g_ptr_array_index(workspace->nodes, 0))->layout, ==, "tabbed");
    struct i3_tree_node *tab_group = g_ptr_array_index(workspace->nodes, 0);
    struct i3_tree_node *browser = g_ptr_array_index(tab_group->nodes, 0);
    g_assert_cmpuint(browser->window_id, ==, 123456);
    g_assert_cmpuint(workspace->floating_nodes->len, ==, 1);
    g_assert_cmpstr(((struct i3_tree_node *)g_ptr_array_index(workspace->floating_nodes, 0))->name, ==, "dialog");
    i3_tree_node_free(root);
}

static void test_bad_json(void)
{
    GError *error = NULL;
    g_assert_null(i3_tree_parse((const guint8 *)"{", 1, &error));
    g_assert_nonnull(error); g_clear_error(&error);
}

static void test_missing_required(void)
{
    const gchar *bad = "{\"type\":\"root\"}";
    GError *error = NULL;
    g_assert_null(i3_tree_parse((const guint8 *)bad, strlen(bad), &error));
    g_assert_error(error, g_quark_from_static_string("i3-tree-error"), 0);
    g_clear_error(&error);
}

static void test_wrong_child_type(void)
{
    const gchar *bad = "{\"id\":1,\"type\":\"root\",\"nodes\":{}}";
    GError *error = NULL;
    g_assert_null(i3_tree_parse((const guint8 *)bad, strlen(bad), &error));
    g_assert_nonnull(error); g_clear_error(&error);
}

static void test_invalid_geometry(void)
{
    GError *error = NULL;
    const gchar *bad_percent = "{\"id\":1,\"type\":\"root\",\"percent\":1.5}";
    g_assert_null(i3_tree_parse((const guint8 *)bad_percent, strlen(bad_percent), &error));
    g_assert_nonnull(error); g_clear_error(&error);
    const gchar *bad_rect = "{\"id\":1,\"type\":\"root\",\"rect\":{\"x\":0,\"y\":0,\"width\":-1,\"height\":2}}";
    g_assert_null(i3_tree_parse((const guint8 *)bad_rect, strlen(bad_rect), &error));
    g_assert_nonnull(error); g_clear_error(&error);
    const gchar *bad_id = "{\"id\":0,\"type\":\"root\"}";
    g_assert_null(i3_tree_parse((const guint8 *)bad_id, strlen(bad_id), &error));
    g_assert_nonnull(error); g_clear_error(&error);
}

static void test_invalid_window_id(void)
{
    const gchar *invalid[] = {
        "{\"id\":1,\"type\":\"con\",\"window\":-1}",
        "{\"id\":1,\"type\":\"con\",\"window\":4294967296}",
        "{\"id\":1,\"type\":\"con\",\"window\":\"123\"}"
    };
    for (guint i = 0; i < G_N_ELEMENTS(invalid); i++) {
        GError *error = NULL;
        g_assert_null(i3_tree_parse((const guint8 *)invalid[i],
                                    strlen(invalid[i]), &error));
        g_assert_nonnull(error);
        g_clear_error(&error);
    }
}

static void test_size_bound(void)
{
    guint8 *too_big = g_malloc0(I3_TREE_MAX_BYTES + 1U);
    GError *error = NULL;
    g_assert_null(i3_tree_parse(too_big, I3_TREE_MAX_BYTES + 1U, &error));
    g_assert_nonnull(error); g_clear_error(&error); g_free(too_big);
}

static void test_depth_bound(void)
{
    GString *json = g_string_new(NULL);
    for (guint i = 0; i < I3_TREE_MAX_DEPTH + 2U; i++)
        g_string_append(json, "{\"id\":1,\"type\":\"con\",\"nodes\":[");
    g_string_append(json, "{\"id\":2,\"type\":\"con\"}");
    for (guint i = 0; i < I3_TREE_MAX_DEPTH + 2U; i++) g_string_append(json, "]}");
    GError *error = NULL;
    g_assert_null(i3_tree_parse((const guint8 *)json->str, json->len, &error));
    g_assert_nonnull(error); g_clear_error(&error); g_string_free(json, TRUE);
}

static void test_max_depth_allowed(void)
{
    GString *json = g_string_new(NULL);
    for (guint i = 0; i < I3_TREE_MAX_DEPTH; i++)
        g_string_append(json, "{\"id\":1,\"type\":\"con\",\"nodes\":[");
    g_string_append(json, "{\"id\":2,\"type\":\"con\"}");
    for (guint i = 0; i < I3_TREE_MAX_DEPTH; i++) g_string_append(json, "]}");
    GError *error = NULL;
    struct i3_tree_node *root = i3_tree_parse((const guint8 *)json->str, json->len, &error);
    g_assert_no_error(error); g_assert_nonnull(root);
    i3_tree_node_free(root); g_string_free(json, TRUE);
}

static void test_node_count_bound(void)
{
    GString *json = g_string_new("{\"id\":1,\"type\":\"root\",\"nodes\":[");
    for (guint i = 0; i <= I3_TREE_MAX_NODES; i++) {
        if (i) g_string_append_c(json, ',');
        g_string_append(json, "{\"id\":2,\"type\":\"con\"}");
    }
    g_string_append(json, "]}");
    GError *error = NULL;
    g_assert_null(i3_tree_parse((const guint8 *)json->str, json->len, &error));
    g_assert_nonnull(error); g_clear_error(&error); g_string_free(json, TRUE);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/i3-tree/nested-floating", test_nested_and_floating);
    g_test_add_func("/i3-tree/bad-json", test_bad_json);
    g_test_add_func("/i3-tree/missing-required", test_missing_required);
    g_test_add_func("/i3-tree/wrong-child-type", test_wrong_child_type);
    g_test_add_func("/i3-tree/invalid-geometry", test_invalid_geometry);
    g_test_add_func("/i3-tree/invalid-window-id", test_invalid_window_id);
    g_test_add_func("/i3-tree/size-bound", test_size_bound);
    g_test_add_func("/i3-tree/depth-bound", test_depth_bound);
    g_test_add_func("/i3-tree/max-depth-allowed", test_max_depth_allowed);
    g_test_add_func("/i3-tree/node-count-bound", test_node_count_bound);
    return g_test_run();
}
