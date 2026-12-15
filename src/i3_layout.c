#include "i3_layout.h"

#include <math.h>
#include <string.h>

enum { LAYOUT_ERROR_INVALID, LAYOUT_ERROR_LIMIT };

static GQuark layout_error_quark(void)
{
    return g_quark_from_static_string("i3-layout-error");
}

#define LAYOUT_ERROR (layout_error_quark())

struct layout_builder {
    const struct i3_tree_node *workspace;
    struct i3_layout *layout;
    GError **error;
    guint max_cells;
    I3LayoutPresentation presentation;
};

static void cell_free(gpointer data)
{
    struct i3_layout_cell *cell = data;
    if (!cell) return;
    g_free(cell->name);
    g_free(cell);
}

void i3_layout_free(struct i3_layout *layout)
{
    if (!layout) return;
    g_clear_pointer(&layout->cells, g_ptr_array_unref);
    g_free(layout);
}

static gdouble clamp_unit(gdouble value)
{
    if (!isfinite(value)) return 0.0;
    return CLAMP(value, 0.0, 1.0);
}

static gboolean node_geometry(const struct layout_builder *builder,
                              const struct i3_tree_node *node,
                              const gdouble fallback[4], gdouble result[4])
{
    const struct i3_rect *root = &builder->workspace->rect;
    if (!node->rect.valid || !root->valid || root->width <= 0 || root->height <= 0) {
        memcpy(result, fallback, sizeof(gdouble) * 4U);
        return FALSE;
    }
    gdouble x = ((gdouble)node->rect.x - (gdouble)root->x) / (gdouble)root->width;
    gdouble y = ((gdouble)node->rect.y - (gdouble)root->y) / (gdouble)root->height;
    gdouble right = x + (gdouble)node->rect.width / (gdouble)root->width;
    gdouble bottom = y + (gdouble)node->rect.height / (gdouble)root->height;
    gdouble left_clipped = clamp_unit(x);
    gdouble top_clipped = clamp_unit(y);
    gdouble right_clipped = clamp_unit(right);
    gdouble bottom_clipped = clamp_unit(bottom);
    result[0] = left_clipped;
    result[1] = top_clipped;
    result[2] = MAX(0.0, right_clipped - left_clipped);
    result[3] = MAX(0.0, bottom_clipped - top_clipped);
    return TRUE;
}

static gboolean add_cell(struct layout_builder *builder,
                         const struct i3_tree_node *node,
                         const gdouble area[4], gboolean floating)
{
    if (builder->layout->cells->len >= builder->max_cells) {
        builder->layout->truncated = TRUE;
        return TRUE;
    }
    struct i3_layout_cell *cell = g_try_malloc0(sizeof(*cell));
    if (!cell) {
        g_set_error_literal(builder->error, LAYOUT_ERROR, LAYOUT_ERROR_LIMIT,
                            "unable to allocate i3 layout cell");
        return FALSE;
    }
    cell->node_id = node->id;
    cell->window_id = node->window_id;
    cell->x = area[0];
    cell->y = area[1];
    cell->width = area[2];
    cell->height = area[3];
    cell->focused = node->focused;
    cell->floating = floating;
    if (node->name) {
        gsize length = strlen(node->name) + 1U;
        cell->name = g_try_malloc(length);
        if (!cell->name) {
            cell_free(cell);
            g_set_error_literal(builder->error, LAYOUT_ERROR, LAYOUT_ERROR_LIMIT,
                                "unable to copy i3 layout label");
            return FALSE;
        }
        memcpy(cell->name, node->name, length);
    }
    g_ptr_array_add(builder->layout->cells, cell);
    return TRUE;
}

static gboolean visit_node(struct layout_builder *builder,
                           const struct i3_tree_node *node,
                           const gdouble fallback[4], gboolean floating,
                           gboolean force_fallback, guint depth)
{
    if (!node) return TRUE;
    if (depth > I3_TREE_MAX_DEPTH) {
        g_set_error_literal(builder->error, LAYOUT_ERROR, LAYOUT_ERROR_LIMIT,
                            "i3 layout exceeds tree depth limit");
        return FALSE;
    }
    gdouble area[4];
    if (force_fallback)
        memcpy(area, fallback, sizeof(area));
    else
        node_geometry(builder, node, fallback, area);
    gboolean has_children = (node->nodes && node->nodes->len) ||
                            (node->floating_nodes && node->floating_nodes->len);
    if (!has_children && node != builder->workspace)
        return add_cell(builder, node, area, floating);

    guint count = node->nodes ? node->nodes->len : 0U;
    gboolean vertical = g_strcmp0(node->layout, "splitv") == 0 ||
        g_strcmp0(node->layout, "stacked") == 0 ||
        g_strcmp0(node->layout, "tabbed") == 0;
    gboolean expand_group = builder->presentation ==
            I3_LAYOUT_EXPAND_TABBED_STACKED &&
        (g_strcmp0(node->layout, "tabbed") == 0 ||
         g_strcmp0(node->layout, "stacked") == 0) && count > 1U;
    gboolean child_force_fallback = force_fallback || expand_group;
    guint grid_columns = 1U;
    while (expand_group && grid_columns * grid_columns < count)
        grid_columns++;
    guint grid_rows = expand_group
        ? (count + grid_columns - 1U) / grid_columns : 1U;
    for (guint i = 0; i < count; i++) {
        const struct i3_tree_node *child = g_ptr_array_index(node->nodes, i);
        gdouble slot[4] = {area[0], area[1], area[2], area[3]};
        if (expand_group) {
            guint column = i % grid_columns;
            guint row = i / grid_columns;
            slot[2] = area[2] / grid_columns;
            slot[3] = area[3] / grid_rows;
            slot[0] += slot[2] * column;
            slot[1] += slot[3] * row;
        } else if (child_force_fallback || !child->rect.valid) {
            if (vertical) {
                slot[3] = count ? area[3] / count : 0.0;
                slot[1] += slot[3] * i;
            } else {
                slot[2] = count ? area[2] / count : 0.0;
                slot[0] += slot[2] * i;
            }
        }
        if (!visit_node(builder, child, slot, floating,
                        child_force_fallback, depth + 1U)) return FALSE;
        if (builder->layout->truncated) return TRUE;
    }
    count = node->floating_nodes ? node->floating_nodes->len : 0U;
    for (guint i = 0; i < count; i++) {
        const struct i3_tree_node *child = g_ptr_array_index(node->floating_nodes, i);
        gdouble slot[4] = {area[0] + area[2] * 0.3,
                           area[1] + area[3] * 0.3,
                           area[2] * 0.4, area[3] * 0.4};
        if (child->rect.valid && builder->workspace->rect.valid)
            memcpy(slot, area, sizeof(slot));
        if (!visit_node(builder, child, slot, TRUE, FALSE,
                        depth + 1U)) return FALSE;
        if (builder->layout->truncated) return TRUE;
    }
    return TRUE;
}

struct i3_layout *i3_layout_build(const struct i3_tree_node *workspace,
                                  guint max_cells, GError **error)
{
    return i3_layout_build_presentation(workspace, max_cells,
                                        I3_LAYOUT_PRESERVE, error);
}

struct i3_layout *i3_layout_build_presentation(
    const struct i3_tree_node *workspace, guint max_cells,
    I3LayoutPresentation presentation, GError **error)
{
    if (!workspace || g_strcmp0(workspace->type, "workspace") != 0 ||
        max_cells == 0U || max_cells > I3_LAYOUT_MAX_CELLS ||
        (presentation != I3_LAYOUT_PRESERVE &&
         presentation != I3_LAYOUT_EXPAND_TABBED_STACKED)) {
        g_set_error_literal(error, LAYOUT_ERROR, LAYOUT_ERROR_INVALID,
                            "invalid workspace or layout cell limit");
        return NULL;
    }
    struct i3_layout *layout = g_try_malloc0(sizeof(*layout));
    if (!layout) {
        g_set_error_literal(error, LAYOUT_ERROR, LAYOUT_ERROR_LIMIT,
                            "unable to allocate i3 layout");
        return NULL;
    }
    layout->cells = g_ptr_array_new_with_free_func(cell_free);
    if (!layout->cells) {
        i3_layout_free(layout);
        g_set_error_literal(error, LAYOUT_ERROR, LAYOUT_ERROR_LIMIT,
                            "unable to allocate i3 layout cells");
        return NULL;
    }
    struct layout_builder builder = {
        workspace, layout, error, max_cells, presentation
    };
    const gdouble full[4] = {0.0, 0.0, 1.0, 1.0};
    if (!visit_node(&builder, workspace, full, FALSE, FALSE, 0)) {
        i3_layout_free(layout);
        return NULL;
    }
    return layout;
}

guint i3_layout_count_except_window(const struct i3_layout *layout,
                                    guint32 excluded_window_id)
{
    if (!layout || !layout->cells)
        return 0U;
    guint count = 0U;
    for (guint i = 0U; i < layout->cells->len; i++) {
        const struct i3_layout_cell *cell = g_ptr_array_index(layout->cells, i);
        if (excluded_window_id != 0U &&
            cell->window_id == excluded_window_id)
            continue;
        count++;
    }
    return count;
}

gint64 i3_layout_hit_test(const struct i3_layout *layout, gint width, gint height,
                          gdouble x, gdouble y)
{
    if (!layout || !layout->cells || width <= 16 || height <= 16 ||
        !isfinite(x) || !isfinite(y) || x < 8.0 || y < 8.0 ||
        x >= (gdouble)width - 8.0 || y >= (gdouble)height - 8.0)
        return 0;

    const gdouble normalized_x = (x - 8.0) / ((gdouble)width - 16.0);
    const gdouble normalized_y = (y - 8.0) / ((gdouble)height - 16.0);
    /* Cells are emitted in tree order; later floating nodes paint above tiled
     * nodes, so walk backwards to select the visually topmost leaf. */
    for (guint i = layout->cells->len; i > 0; i--) {
        const struct i3_layout_cell *cell = g_ptr_array_index(layout->cells, i - 1U);
        if (cell->width <= 0.0 || cell->height <= 0.0) continue;
        if (normalized_x >= cell->x && normalized_y >= cell->y &&
            normalized_x < cell->x + cell->width &&
            normalized_y < cell->y + cell->height)
            return cell->node_id;
    }
    return 0;
}
