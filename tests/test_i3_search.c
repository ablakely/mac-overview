#include "i3_search.h"

#include <string.h>

static void test_casefold_workspace_and_window_names(void)
{
    const gchar *json =
        "{\"id\":1,\"type\":\"workspace\",\"name\":\"1: Work\","
        "\"nodes\":[{\"id\":2,\"type\":\"con\",\"name\":\"Résumé Editor\"}]}";
    GError *error = NULL;
    struct i3_tree_node *workspace = i3_tree_parse((const guint8 *)json,
        strlen(json), &error);
    g_assert_no_error(error);
    gchar *text = i3_search_workspace_text(workspace);
    g_assert_nonnull(text);
    g_assert_true(i3_search_text_matches(text, "résumé"));
    g_assert_true(i3_search_text_matches(text, "1: WORK"));
    g_assert_true(i3_search_text_matches(text, ""));
    g_assert_false(i3_search_text_matches(text, "browser"));
    g_free(text);
    i3_tree_node_free(workspace);
}

static void test_search_limits_and_invalid_input(void)
{
    gchar *long_name = g_malloc0(I3_SEARCH_TEXT_MAX_BYTES + 2U);
    memset(long_name, 'a', I3_SEARCH_TEXT_MAX_BYTES + 1U);
    gchar *json = g_strdup_printf(
        "{\"id\":1,\"type\":\"workspace\",\"name\":\"%s\"}",
        long_name);
    GError *error = NULL;
    struct i3_tree_node *workspace = i3_tree_parse((const guint8 *)json,
        strlen(json), &error);
    g_assert_no_error(error);
    gchar *text = i3_search_workspace_text(workspace);
    g_assert_nonnull(text);
    g_assert_cmpuint(strlen(text), <=, I3_SEARCH_TEXT_MAX_BYTES);
    gchar overlong[I3_SEARCH_QUERY_MAX_BYTES + 2U];
    memset(overlong, 'a', sizeof(overlong) - 1U);
    overlong[sizeof(overlong) - 1U] = '\0';
    g_assert_false(i3_search_text_matches(text, overlong));
    const gchar invalid_utf8[] = {(gchar)0xff, '\0'};
    g_assert_false(i3_search_text_matches(text, invalid_utf8));
    g_free(text);
    i3_tree_node_free(workspace);
    g_free(json);
    g_free(long_name);
}

static void test_wrong_tree_type_is_rejected(void)
{
    const gchar *json = "{\"id\":1,\"type\":\"root\"}";
    GError *error = NULL;
    struct i3_tree_node *root = i3_tree_parse((const guint8 *)json,
        strlen(json), &error);
    g_assert_no_error(error);
    g_assert_null(i3_search_workspace_text(root));
    i3_tree_node_free(root);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/i3-search/casefold", test_casefold_workspace_and_window_names);
    g_test_add_func("/i3-search/limits", test_search_limits_and_invalid_input);
    g_test_add_func("/i3-search/type", test_wrong_tree_type_is_rejected);
    return g_test_run();
}
