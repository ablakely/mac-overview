#include "i3_ipc.h"

#include <json-glib/json-glib.h>

#define I3_IPC_MAX_ACK_SIZE (64U * 1024U)

gboolean i3_ipc_message_is_event(const struct i3_ipc_message *message)
{
    return message && (message->message_type & I3_IPC_EVENT_MASK) != 0;
}

gboolean i3_ipc_subscription_succeeded(const uint8_t *json, size_t length,
                                        GError **error)
{
    if (!json || length == 0 || length > I3_IPC_MAX_ACK_SIZE) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "i3 subscription reply is empty or oversized");
        return FALSE;
    }
    JsonParser *parser = json_parser_new();
    GError *parse_error = NULL;
    if (!json_parser_load_from_data(parser, (const gchar *)json, (gssize)length,
                                    &parse_error)) {
        g_propagate_prefixed_error(error, parse_error, "invalid i3 subscription reply: ");
        g_object_unref(parser);
        return FALSE;
    }
    JsonNode *root = json_parser_get_root(parser);
    JsonNode *success = JSON_NODE_HOLDS_OBJECT(root)
        ? json_object_get_member(json_node_get_object(root), "success") : NULL;
    gboolean valid = success && JSON_NODE_HOLDS_VALUE(success) &&
        json_node_get_value_type(success) == G_TYPE_BOOLEAN &&
        json_node_get_boolean(success);
    if (!valid)
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "i3 rejected or malformed event subscription");
    g_object_unref(parser);
    return valid;
}
