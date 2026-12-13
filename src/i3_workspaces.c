#include "i3_workspaces.h"

#include <json-glib/json-glib.h>

enum { WORKSPACES_ERROR_INVALID, WORKSPACES_ERROR_LIMIT };
static GQuark workspaces_error_quark(void)
{
    return g_quark_from_static_string("i3-workspaces-error");
}

static void set_error(GError **error, gint code, const gchar *message)
{
    g_set_error_literal(error, workspaces_error_quark(), code, message);
}

static gboolean get_integer(JsonObject *object, const gchar *key, gint64 *value)
{
    JsonNode *node = json_object_get_member(object, key);
    if (!node || !JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_INT64) return FALSE;
    *value = json_node_get_int(node);
    return TRUE;
}

static gboolean get_boolean(JsonObject *object, const gchar *key, gboolean *value)
{
    JsonNode *node = json_object_get_member(object, key);
    if (!node || !JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_BOOLEAN) return FALSE;
    *value = json_node_get_boolean(node);
    return TRUE;
}

static gchar *get_string(JsonObject *object, const gchar *key)
{
    JsonNode *node = json_object_get_member(object, key);
    if (!node || !JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_STRING) return NULL;
    return g_strdup(json_node_get_string(node));
}

static gboolean get_optional_boolean(JsonObject *object, const gchar *key,
                                     gboolean *value, GError **error)
{
    JsonNode *node = json_object_get_member(object, key);
    if (!node || JSON_NODE_HOLDS_NULL(node)) return TRUE;
    if (!JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_BOOLEAN) {
        set_error(error, WORKSPACES_ERROR_INVALID, "workspace boolean field has the wrong type");
        return FALSE;
    }
    *value = json_node_get_boolean(node);
    return TRUE;
}

static gboolean get_optional_rect(JsonObject *object, struct i3_workspace_rect *rect,
                                  GError **error)
{
    JsonNode *node = json_object_get_member(object, "rect");
    if (!node || JSON_NODE_HOLDS_NULL(node)) return TRUE;
    if (!JSON_NODE_HOLDS_OBJECT(node)) {
        set_error(error, WORKSPACES_ERROR_INVALID, "workspace rect field is not an object");
        return FALSE;
    }
    JsonObject *fields = json_node_get_object(node);
    const gchar *keys[] = {"x", "y", "width", "height"};
    gint64 *values[] = {&rect->x, &rect->y, &rect->width, &rect->height};
    for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
        JsonNode *field = json_object_get_member(fields, keys[i]);
        if (!field || !JSON_NODE_HOLDS_VALUE(field) ||
            json_node_get_value_type(field) != G_TYPE_INT64) {
            set_error(error, WORKSPACES_ERROR_INVALID, "workspace rect has an invalid coordinate");
            return FALSE;
        }
        *values[i] = json_node_get_int(field);
    }
    if (rect->width < 0 || rect->height < 0) {
        set_error(error, WORKSPACES_ERROR_INVALID, "workspace rect has a negative dimension");
        return FALSE;
    }
    rect->valid = TRUE;
    return TRUE;
}

void i3_workspace_free(struct i3_workspace *workspace)
{
    if (!workspace) return;
    g_free(workspace->name);
    g_free(workspace->output);
    g_free(workspace);
}

GPtrArray *i3_workspaces_parse(const guint8 *json, gsize length, GError **error)
{
    if (!json || length == 0 || length > I3_WORKSPACES_MAX_BYTES) {
        set_error(error, WORKSPACES_ERROR_LIMIT, "workspace payload is empty or exceeds size limit");
        return NULL;
    }
    JsonParser *parser = json_parser_new();
    GError *parse_error = NULL;
    if (!json_parser_load_from_data(parser, (const gchar *)json, (gssize)length, &parse_error)) {
        g_propagate_prefixed_error(error, parse_error, "invalid i3 workspaces JSON: ");
        g_object_unref(parser);
        return NULL;
    }
    JsonNode *root = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_ARRAY(root)) {
        set_error(error, WORKSPACES_ERROR_INVALID, "i3 workspaces reply is not an array");
        g_object_unref(parser);
        return NULL;
    }
    JsonArray *array = json_node_get_array(root);
    if (json_array_get_length(array) > I3_WORKSPACES_MAX_COUNT) {
        set_error(error, WORKSPACES_ERROR_LIMIT, "i3 workspace count exceeds limit");
        g_object_unref(parser);
        return NULL;
    }
    GPtrArray *workspaces = g_ptr_array_new_with_free_func((GDestroyNotify)i3_workspace_free);
    for (guint i = 0; i < json_array_get_length(array); i++) {
        JsonNode *entry = json_array_get_element(array, i);
        if (!JSON_NODE_HOLDS_OBJECT(entry)) goto invalid;
        JsonObject *object = json_node_get_object(entry);
        struct i3_workspace *workspace = g_try_malloc0(sizeof(*workspace));
        if (!workspace) goto limit;
        if (!get_integer(object, "id", &workspace->id) ||
            !get_integer(object, "num", &workspace->number) ||
            !get_boolean(object, "visible", &workspace->visible) ||
            !get_boolean(object, "focused", &workspace->focused) ||
            !get_optional_boolean(object, "urgent", &workspace->urgent, error) ||
            !get_optional_rect(object, &workspace->rect, error) ||
            !(workspace->name = get_string(object, "name")) ||
            !(workspace->output = get_string(object, "output"))) {
            i3_workspace_free(workspace);
            goto invalid;
        }
        if (workspace->id <= 0 || workspace->number < -1) {
            i3_workspace_free(workspace);
            goto invalid;
        }
        g_ptr_array_add(workspaces, workspace);
    }
    g_object_unref(parser);
    return workspaces;
invalid:
    if (!error || !*error)
        set_error(error, WORKSPACES_ERROR_INVALID,
                  "i3 workspace has a missing or invalid required field");
    g_ptr_array_unref(workspaces);
    g_object_unref(parser);
    return NULL;
limit:
    set_error(error, WORKSPACES_ERROR_LIMIT, "out of memory");
    g_ptr_array_unref(workspaces);
    g_object_unref(parser);
    return NULL;
}
