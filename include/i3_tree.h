#ifndef MAC_OVERVIEW_I3_TREE_H
#define MAC_OVERVIEW_I3_TREE_H

#include <glib.h>

#define I3_TREE_MAX_BYTES (8U * 1024U * 1024U)
#define I3_TREE_MAX_NODES 100000U
#define I3_TREE_MAX_DEPTH 128U

struct i3_rect {
    gint64 x;
    gint64 y;
    gint64 width;
    gint64 height;
    gboolean valid;
};

struct i3_tree_node {
    gint64 id;
    guint32 window_id; /* X11 client ID from i3 GET_TREE; zero when absent. */
    gchar *type;
    gchar *name;
    gchar *layout;
    gboolean focused;
    gboolean visible;
    gboolean has_percent;
    gdouble percent;
    struct i3_rect rect;
    GPtrArray *nodes;
    GPtrArray *floating_nodes;
};

struct i3_tree_node *i3_tree_parse(const guint8 *json, gsize length, GError **error);
void i3_tree_node_free(struct i3_tree_node *node);

#endif
