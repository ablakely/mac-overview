#ifndef MAC_OVERVIEW_I3_WORKSPACES_H
#define MAC_OVERVIEW_I3_WORKSPACES_H

#include <glib.h>

#define I3_WORKSPACES_MAX_BYTES (1024U * 1024U)
#define I3_WORKSPACES_MAX_COUNT 10000U

struct i3_workspace {
    gint64 id;
    gint64 number;
    gchar *name;
    gchar *output;
    gboolean visible;
    gboolean focused;
};

GPtrArray *i3_workspaces_parse(const guint8 *json, gsize length, GError **error);
void i3_workspace_free(struct i3_workspace *workspace);

#endif
