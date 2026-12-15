#ifndef MAC_OVERVIEW_I3_LAYOUT_H
#define MAC_OVERVIEW_I3_LAYOUT_H

#include "i3_tree.h"

#define I3_LAYOUT_MAX_CELLS 1000U

struct i3_layout_cell {
    gint64 node_id;
    guint32 window_id;
    gdouble x;
    gdouble y;
    gdouble width;
    gdouble height;
    gboolean focused;
    gboolean floating;
    gchar *name;
};

struct i3_layout {
    GPtrArray *cells;
    gboolean truncated;
};

/* Return normalized [0,1] leaf rectangles for a workspace's i3 tree. */
struct i3_layout *i3_layout_build(const struct i3_tree_node *workspace,
                                  guint max_cells, GError **error);
/* Count miniature leaves except an optionally excluded X window ID. A zero
 * excluded ID retains all cells. */
guint i3_layout_count_except_window(const struct i3_layout *layout,
                                    guint32 excluded_window_id);
/* Return the topmost leaf node under a miniature coordinate, or 0. */
gint64 i3_layout_hit_test(const struct i3_layout *layout, gint width, gint height,
                          gdouble x, gdouble y);
void i3_layout_free(struct i3_layout *layout);

#endif
