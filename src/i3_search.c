#include "i3_search.h"

#include <string.h>

#define SEARCH_NODE_LIMIT 4096U

struct search_builder {
    GString *text;
    guint visited;
};

static gboolean append_name(struct search_builder *builder, const gchar *name)
{
    if (!name || !name[0] || builder->text->len >= I3_SEARCH_TEXT_MAX_BYTES)
        return TRUE;
    gsize length = strlen(name);
    gsize available = I3_SEARCH_TEXT_MAX_BYTES - builder->text->len;
    gsize take = MIN(length, available);
    while (take && !g_utf8_validate(name, (gssize)take, NULL)) take--;
    if (!take) return TRUE;
    if (builder->text->len) g_string_append_c(builder->text, ' ');
    if (builder->text->len + take > I3_SEARCH_TEXT_MAX_BYTES)
        take = I3_SEARCH_TEXT_MAX_BYTES - builder->text->len;
    while (take && !g_utf8_validate(name, (gssize)take, NULL)) take--;
    g_string_append_len(builder->text, name, (gssize)take);
    return TRUE;
}

static void collect_names(struct search_builder *builder,
                          const struct i3_tree_node *node, guint depth)
{
    if (!node || depth > I3_TREE_MAX_DEPTH ||
        builder->visited >= SEARCH_NODE_LIMIT ||
        builder->text->len >= I3_SEARCH_TEXT_MAX_BYTES)
        return;
    builder->visited++;
    append_name(builder, node->name);
    GPtrArray *arrays[] = {(GPtrArray *)node->nodes,
                           (GPtrArray *)node->floating_nodes};
    for (guint a = 0; a < G_N_ELEMENTS(arrays); a++) {
        for (guint i = 0; arrays[a] && i < arrays[a]->len; i++)
            collect_names(builder, g_ptr_array_index(arrays[a], i), depth + 1U);
    }
}

gchar *i3_search_workspace_text(const struct i3_tree_node *workspace)
{
    if (!workspace || g_strcmp0(workspace->type, "workspace") != 0)
        return NULL;
    struct search_builder builder = {g_string_sized_new(256U), 0U};
    if (!builder.text) return NULL;
    collect_names(&builder, workspace, 0U);
    gchar *folded = g_utf8_casefold(builder.text->str, builder.text->len);
    g_string_free(builder.text, TRUE);
    return folded;
}

gboolean i3_search_text_matches(const gchar *casefolded_text,
                                const gchar *query)
{
    if (!casefolded_text || !query ||
        !g_utf8_validate(casefolded_text, -1, NULL) ||
        !g_utf8_validate(query, -1, NULL) ||
        strlen(query) > I3_SEARCH_QUERY_MAX_BYTES)
        return FALSE;
    if (!query[0]) return TRUE;
    gchar *folded_query = g_utf8_casefold(query, -1);
    if (!folded_query) return FALSE;
    gboolean matches = g_strstr_len(casefolded_text, -1, folded_query) != NULL;
    g_free(folded_query);
    return matches;
}
