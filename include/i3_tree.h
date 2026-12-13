#ifndef MAC_OVERVIEW_I3_TREE_H
#define MAC_OVERVIEW_I3_TREE_H

#include <glib.h>

#define I3_TREE_MAX_BYTES (8U * 1024U * 1024U)
#define I3_TREE_MAX_NODES 100000U
#define I3_TREE_MAX_DEPTH 128U

struct i3_tree_node {
    gint64 id;
    gchar *type;
    gchar *name;
    gchar *layout;
    gboolean focused;
    gboolean visible;
    GPtrArray *nodes;
    GPtrArray *floating_nodes;
};

struct i3_tree_node *i3_tree_parse(const guint8 *json, gsize length, GError **error);
void i3_tree_node_free(struct i3_tree_node *node);

#endif
