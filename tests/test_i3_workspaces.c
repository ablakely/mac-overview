#include "i3_workspaces.h"
#include <glib.h>
#include <string.h>

static const gchar fixture[] =
    "[{\"id\":140737488355328,\"num\":1,\"name\":\"1:web\",\"visible\":true,\"focused\":true,\"urgent\":false,\"rect\":{\"x\":0,\"y\":0,\"width\":1440,\"height\":900},\"output\":\"eDP-1\"},"
    "{\"id\":140737488355329,\"num\":-1,\"name\":\"chat\",\"visible\":true,\"focused\":false,\"urgent\":true,\"rect\":{\"x\":1440,\"y\":0,\"width\":1920,\"height\":1080},\"output\":\"DP-1\"},"
    "{\"id\":140737488355330,\"num\":2,\"name\":\"2\",\"visible\":false,\"focused\":false,\"output\":\"eDP-1\"}]";

static void test_multiple_outputs(void)
{
    GError *error = NULL;
    GPtrArray *items = i3_workspaces_parse((const guint8 *)fixture, strlen(fixture), &error);
    g_assert_no_error(error); g_assert_nonnull(items); g_assert_cmpuint(items->len, ==, 3);
    struct i3_workspace *first = g_ptr_array_index(items, 0);
    g_assert_cmpint(first->id, ==, G_GINT64_CONSTANT(140737488355328));
    g_assert_cmpint(first->number, ==, 1);
    g_assert_cmpstr(first->name, ==, "1:web");
    g_assert_cmpstr(first->output, ==, "eDP-1");
    g_assert_true(first->visible); g_assert_true(first->focused);
    g_assert_false(first->urgent); g_assert_true(first->rect.valid);
    g_assert_cmpint(first->rect.width, ==, 1440);
    struct i3_workspace *named = g_ptr_array_index(items, 1);
    g_assert_cmpint(named->number, ==, -1);
    g_assert_cmpstr(named->output, ==, "DP-1");
    g_assert_true(named->urgent); g_assert_cmpint(named->rect.x, ==, 1440);
    g_assert_false(((struct i3_workspace *)g_ptr_array_index(items, 2))->visible);
    g_ptr_array_unref(items);
}

static void assert_invalid(const gchar *json)
{
    GError *error = NULL;
    GPtrArray *items = i3_workspaces_parse((const guint8 *)json, strlen(json), &error);
    g_assert_null(items); g_assert_nonnull(error); g_clear_error(&error);
}

static void test_invalid_responses(void)
{
    assert_invalid("{");
    assert_invalid("{}");
    assert_invalid("[null]");
    assert_invalid("[{\"id\":1}]");
    assert_invalid("[{\"id\":1,\"num\":1,\"name\":\"1\",\"visible\":1,\"focused\":false,\"output\":\"eDP-1\"}]");
    assert_invalid("[{\"id\":1,\"num\":1,\"name\":\"1\",\"visible\":false,\"focused\":false,\"urgent\":\"yes\",\"output\":\"eDP-1\"}]");
    assert_invalid("[{\"id\":0,\"num\":1,\"name\":\"1\",\"visible\":false,\"focused\":false,\"output\":\"eDP-1\"}]");
    assert_invalid("[{\"id\":1,\"num\":-2,\"name\":\"1\",\"visible\":false,\"focused\":false,\"output\":\"eDP-1\"}]");
}

static void test_size_bound(void)
{
    guint8 *payload = g_malloc0(I3_WORKSPACES_MAX_BYTES + 1U);
    GError *error = NULL;
    g_assert_null(i3_workspaces_parse(payload, I3_WORKSPACES_MAX_BYTES + 1U, &error));
    g_assert_nonnull(error); g_clear_error(&error); g_free(payload);
}

static void test_count_bound(void)
{
    GString *json = g_string_new("[");
    for (guint i = 0; i <= I3_WORKSPACES_MAX_COUNT; i++) {
        if (i) g_string_append_c(json, ',');
        g_string_append(json, "{\"id\":1,\"num\":1,\"name\":\"1\",\"visible\":false,\"focused\":false,\"output\":\"eDP-1\"}");
    }
    g_string_append_c(json, ']');
    GError *error = NULL;
    g_assert_null(i3_workspaces_parse((const guint8 *)json->str, json->len, &error));
    g_assert_nonnull(error); g_clear_error(&error); g_string_free(json, TRUE);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/i3-workspaces/multiple-outputs", test_multiple_outputs);
    g_test_add_func("/i3-workspaces/invalid-responses", test_invalid_responses);
    g_test_add_func("/i3-workspaces/size-bound", test_size_bound);
    g_test_add_func("/i3-workspaces/count-bound", test_count_bound);
    return g_test_run();
}
