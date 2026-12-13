#include "i3_tree.h"

#include <json-glib/json-glib.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

enum { TREE_ERROR_INVALID, TREE_ERROR_LIMIT };
static GQuark tree_error_quark(void) { return g_quark_from_static_string("i3-tree-error"); }
#define TREE_ERROR (tree_error_quark())

struct parse_state { guint count; };

static void set_error(GError **error, gint code, const gchar *message)
{
    g_set_error_literal(error, TREE_ERROR, code, message);
}

static gboolean optional_string(JsonObject *object, const gchar *key, gchar **out,
                                GError **error)
{
    JsonNode *value = json_object_get_member(object, key);
    if (!value || JSON_NODE_HOLDS_NULL(value)) return TRUE;
    if (!JSON_NODE_HOLDS_VALUE(value) || json_node_get_value_type(value) != G_TYPE_STRING) {
        set_error(error, TREE_ERROR_INVALID, "i3 node string field has the wrong type");
        return FALSE;
    }
    *out = g_strdup(json_node_get_string(value));
    if (!*out) { set_error(error, TREE_ERROR_LIMIT, "out of memory"); return FALSE; }
    return TRUE;
}

static gboolean optional_boolean(JsonObject *object, const gchar *key,
                                 gboolean *out, GError **error)
{
    JsonNode *value = json_object_get_member(object, key);
    if (!value) return TRUE;
    if (!JSON_NODE_HOLDS_VALUE(value) || json_node_get_value_type(value) != G_TYPE_BOOLEAN) {
        set_error(error, TREE_ERROR_INVALID, "i3 node boolean field has the wrong type");
        return FALSE;
    }
    *out = json_node_get_boolean(value);
    return TRUE;
}

static gboolean optional_window_id(JsonObject *object, guint32 *out,
                                   GError **error)
{
    JsonNode *value = json_object_get_member(object, "window");
    if (!value || JSON_NODE_HOLDS_NULL(value)) return TRUE;
    if (!JSON_NODE_HOLDS_VALUE(value) ||
        json_node_get_value_type(value) != G_TYPE_INT64) {
        set_error(error, TREE_ERROR_INVALID,
                  "i3 window ID is not an integer or null");
        return FALSE;
    }
    gint64 id = json_node_get_int(value);
    if (id < 0 || (uint64_t)id > UINT32_MAX) {
        set_error(error, TREE_ERROR_INVALID,
                  "i3 X11 window ID is outside its protocol range");
        return FALSE;
    }
    *out = (guint32)id;
    return TRUE;
}

static gboolean optional_percent(JsonObject *object, gdouble *percent,
                                 gboolean *has_percent, GError **error)
{
    JsonNode *value = json_object_get_member(object, "percent");
    if (!value || JSON_NODE_HOLDS_NULL(value)) return TRUE;
    if (!JSON_NODE_HOLDS_VALUE(value) ||
        (json_node_get_value_type(value) != G_TYPE_DOUBLE &&
         json_node_get_value_type(value) != G_TYPE_INT64)) {
        set_error(error, TREE_ERROR_INVALID, "i3 node percent field has the wrong type");
        return FALSE;
    }
    if (json_node_get_value_type(value) == G_TYPE_DOUBLE)
        *percent = json_node_get_double(value);
    else
        *percent = (gdouble)json_node_get_int(value);
    if (!isfinite(*percent) || *percent < 0.0 || *percent > 1.0) {
        set_error(error, TREE_ERROR_INVALID, "i3 node percent is outside [0,1]");
        return FALSE;
    }
    *has_percent = TRUE;
    return TRUE;
}

static gboolean parse_rect(JsonObject *object, struct i3_rect *rect, GError **error)
{
    JsonNode *value = json_object_get_member(object, "rect");
    if (!value || JSON_NODE_HOLDS_NULL(value)) return TRUE;
    if (!JSON_NODE_HOLDS_OBJECT(value)) {
        set_error(error, TREE_ERROR_INVALID, "i3 node rect field is not an object");
        return FALSE;
    }
    JsonObject *fields = json_node_get_object(value);
    const gchar *keys[] = {"x", "y", "width", "height"};
    gint64 *values[] = {&rect->x, &rect->y, &rect->width, &rect->height};
    for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
        JsonNode *field = json_object_get_member(fields, keys[i]);
        if (!field || !JSON_NODE_HOLDS_VALUE(field) ||
            json_node_get_value_type(field) != G_TYPE_INT64) {
            set_error(error, TREE_ERROR_INVALID, "i3 node rect has a missing or invalid coordinate");
            return FALSE;
        }
        *values[i] = json_node_get_int(field);
    }
    if (rect->width < 0 || rect->height < 0) {
        set_error(error, TREE_ERROR_INVALID, "i3 node rect has a negative dimension");
        return FALSE;
    }
    rect->valid = TRUE;
    return TRUE;
}

void i3_tree_node_free(struct i3_tree_node *node)
{
    if (!node) return;
    g_free(node->type); g_free(node->name); g_free(node->layout);
    if (node->nodes) g_ptr_array_unref(node->nodes);
    if (node->floating_nodes) g_ptr_array_unref(node->floating_nodes);
    g_free(node);
}

static struct i3_tree_node *parse_node(JsonNode *json, guint depth,
                                       struct parse_state *state, GError **error)
{
    if (depth > I3_TREE_MAX_DEPTH || ++state->count > I3_TREE_MAX_NODES) {
        set_error(error, TREE_ERROR_LIMIT, "i3 tree exceeds structural limits"); return NULL;
    }
    if (!JSON_NODE_HOLDS_OBJECT(json)) {
        set_error(error, TREE_ERROR_INVALID, "i3 tree node is not an object"); return NULL;
    }
    JsonObject *object = json_node_get_object(json);
    JsonNode *id = json_object_get_member(object, "id");
    JsonNode *type = json_object_get_member(object, "type");
    if (!id || !JSON_NODE_HOLDS_VALUE(id) || json_node_get_value_type(id) != G_TYPE_INT64 ||
        !type || !JSON_NODE_HOLDS_VALUE(type) || json_node_get_value_type(type) != G_TYPE_STRING) {
        set_error(error, TREE_ERROR_INVALID, "i3 node is missing a valid id or type"); return NULL;
    }
    struct i3_tree_node *node = g_try_malloc0(sizeof(*node));
    if (!node) { set_error(error, TREE_ERROR_LIMIT, "out of memory"); return NULL; }
    node->id = json_node_get_int(id);
    if (node->id <= 0) {
        set_error(error, TREE_ERROR_INVALID, "i3 node ID is not a positive runtime ID");
        goto fail;
    }
    node->type = g_strdup(json_node_get_string(type));
    node->nodes = g_ptr_array_new_with_free_func((GDestroyNotify)i3_tree_node_free);
    node->floating_nodes = g_ptr_array_new_with_free_func((GDestroyNotify)i3_tree_node_free);
    if (!node->type || !node->nodes || !node->floating_nodes ||
        !optional_string(object, "name", &node->name, error) ||
        !optional_string(object, "layout", &node->layout, error) ||
        !optional_boolean(object, "focused", &node->focused, error) ||
        !optional_boolean(object, "visible", &node->visible, error) ||
        !optional_window_id(object, &node->window_id, error) ||
        !optional_percent(object, &node->percent, &node->has_percent, error) ||
        !parse_rect(object, &node->rect, error)) goto fail;

    const gchar *keys[] = {"nodes", "floating_nodes"};
    GPtrArray *arrays[] = {node->nodes, node->floating_nodes};
    for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
        JsonNode *children = json_object_get_member(object, keys[i]);
        if (!children || JSON_NODE_HOLDS_NULL(children)) continue;
        if (!JSON_NODE_HOLDS_ARRAY(children)) {
            set_error(error, TREE_ERROR_INVALID, "i3 child collection is not an array"); goto fail;
        }
        JsonArray *array = json_node_get_array(children);
        for (guint j = 0; j < json_array_get_length(array); j++) {
            struct i3_tree_node *child = parse_node(json_array_get_element(array, j), depth + 1, state, error);
            if (!child) goto fail;
            g_ptr_array_add(arrays[i], child);
        }
    }
    return node;
fail:
    i3_tree_node_free(node);
    return NULL;
}

struct i3_tree_node *i3_tree_parse(const guint8 *json, gsize length, GError **error)
{
    if (!json || length == 0 || length > I3_TREE_MAX_BYTES) {
        set_error(error, TREE_ERROR_LIMIT, "i3 tree payload is empty or exceeds size limit"); return NULL;
    }
    guint depth = 0;
    gboolean in_string = FALSE, escaped = FALSE;
    for (gsize i = 0; i < length; i++) {
        guint8 c = json[i];
        if (in_string) {
            if (escaped) escaped = FALSE;
            else if (c == '\\') escaped = TRUE;
            else if (c == '"') in_string = FALSE;
            continue;
        }
        if (c == '"') in_string = TRUE;
        else if (c == '{' || c == '[') {
            if (++depth > (I3_TREE_MAX_DEPTH * 2U) + 1U) {
                set_error(error, TREE_ERROR_LIMIT, "i3 JSON nesting exceeds structural limit"); return NULL;
            }
        } else if ((c == '}' || c == ']') && depth > 0) depth--;
    }
    JsonParser *parser = json_parser_new();
    if (!parser) { set_error(error, TREE_ERROR_LIMIT, "out of memory"); return NULL; }
    GError *parse_error = NULL;
    if (!json_parser_load_from_data(parser, (const gchar *)json, (gssize)length, &parse_error)) {
        g_propagate_prefixed_error(error, parse_error, "invalid i3 tree JSON: ");
        g_object_unref(parser); return NULL;
    }
    struct parse_state state = {0};
    struct i3_tree_node *tree = parse_node(json_parser_get_root(parser), 0, &state, error);
    g_object_unref(parser);
    return tree;
}
