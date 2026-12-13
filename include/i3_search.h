#ifndef MAC_OVERVIEW_I3_SEARCH_H
#define MAC_OVERVIEW_I3_SEARCH_H

#include "i3_tree.h"

#define I3_SEARCH_TEXT_MAX_BYTES (16U * 1024U)
#define I3_SEARCH_QUERY_MAX_BYTES 512U

/* Build bounded, case-folded workspace/window labels from a workspace tree. */
gchar *i3_search_workspace_text(const struct i3_tree_node *workspace);
gboolean i3_search_text_matches(const gchar *casefolded_text,
                                const gchar *query);

#endif
