#include "preview_surface.h"

#include <math.h>

#define PREVIEW_SURFACE_MAX_WIDTH 256U
#define PREVIEW_SURFACE_MAX_HEIGHT 144U

gboolean preview_surface_fit(gdouble box_width, gdouble box_height,
                             gdouble image_width, gdouble image_height,
                             struct preview_fit_rect *fit)
{
    if (!fit || !isfinite(box_width) || !isfinite(box_height) ||
        !isfinite(image_width) || !isfinite(image_height) ||
        box_width <= 0.0 || box_height <= 0.0 ||
        image_width <= 0.0 || image_height <= 0.0)
        return FALSE;
    gdouble scale = MIN(box_width / image_width, box_height / image_height);
    fit->width = image_width * scale;
    fit->height = image_height * scale;
    fit->x = (box_width - fit->width) / 2.0;
    fit->y = (box_height - fit->height) / 2.0;
    return isfinite(fit->width) && isfinite(fit->height) &&
           isfinite(fit->x) && isfinite(fit->y);
}

struct preview_surface_task {
    struct preview_cache_entry entry;
};

static void preview_surface_task_free(gpointer user_data)
{
    struct preview_surface_task *data = user_data;
    if (!data) return;
    g_clear_pointer(&data->entry.pixels, g_bytes_unref);
    g_free(data);
}

static guint8 interpolate_channel(guint8 top_left, guint8 top_right,
                                  guint8 bottom_left, guint8 bottom_right,
                                  gdouble x_weight, gdouble y_weight)
{
    gdouble top = top_left + (top_right - top_left) * x_weight;
    gdouble bottom = bottom_left + (bottom_right - bottom_left) * x_weight;
    gdouble value = top + (bottom - top) * y_weight;
    return (guint8)CLAMP((gint)floor(value + 0.5), 0, 255);
}

cairo_surface_t *preview_surface_new(const struct preview_cache_entry *entry)
{
    if (!entry || !entry->pixels || !entry->width || !entry->height ||
        entry->width > MAC_OVERVIEW_PREVIEW_MAX_DIMENSION ||
        entry->height > MAC_OVERVIEW_PREVIEW_MAX_DIMENSION)
        return NULL;

    gsize bytes_length = 0;
    const guint8 *pixels = g_bytes_get_data(entry->pixels, &bytes_length);
    guint64 expected = (guint64)entry->width * entry->height * 4U;
    if (!pixels || expected != bytes_length ||
        expected > MAC_OVERVIEW_PREVIEW_MAX_BYTES)
        return NULL;

    gdouble scale = MIN((gdouble)PREVIEW_SURFACE_MAX_WIDTH / entry->width,
                        (gdouble)PREVIEW_SURFACE_MAX_HEIGHT / entry->height);
    gint width = MAX(1, (gint)floor(entry->width * scale + 0.5));
    gint height = MAX(1, (gint)floor(entry->height * scale + 0.5));
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                           width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return NULL;
    }

    guint8 *target = cairo_image_surface_get_data(surface);
    gint stride = cairo_image_surface_get_stride(surface);
    for (gint y = 0; y < height; y++) {
        gdouble source_y = ((y + 0.5) * entry->height / height) - 0.5;
        source_y = CLAMP(source_y, 0.0, (gdouble)entry->height - 1.0);
        guint y0 = (guint)floor(source_y);
        guint y1 = MIN(y0 + 1U, entry->height - 1U);
        gdouble y_weight = source_y - y0;
        guint32 *row = (guint32 *)(target + (gsize)y * (gsize)stride);
        for (gint x = 0; x < width; x++) {
            gdouble source_x = ((x + 0.5) * entry->width / width) - 0.5;
            source_x = CLAMP(source_x, 0.0, (gdouble)entry->width - 1.0);
            guint x0 = (guint)floor(source_x);
            guint x1 = MIN(x0 + 1U, entry->width - 1U);
            gdouble x_weight = source_x - x0;
            gsize offsets[4] = {
                ((gsize)y0 * entry->width + x0) * 4U,
                ((gsize)y0 * entry->width + x1) * 4U,
                ((gsize)y1 * entry->width + x0) * 4U,
                ((gsize)y1 * entry->width + x1) * 4U
            };
            guint8 red = interpolate_channel(pixels[offsets[0]],
                pixels[offsets[1]], pixels[offsets[2]], pixels[offsets[3]],
                x_weight, y_weight);
            guint8 green = interpolate_channel(pixels[offsets[0] + 1U],
                pixels[offsets[1] + 1U], pixels[offsets[2] + 1U],
                pixels[offsets[3] + 1U], x_weight, y_weight);
            guint8 blue = interpolate_channel(pixels[offsets[0] + 2U],
                pixels[offsets[1] + 2U], pixels[offsets[2] + 2U],
                pixels[offsets[3] + 2U], x_weight, y_weight);
            guint8 alpha = interpolate_channel(pixels[offsets[0] + 3U],
                pixels[offsets[1] + 3U], pixels[offsets[2] + 3U],
                pixels[offsets[3] + 3U], x_weight, y_weight);
            row[x] = ((guint32)alpha << 24) | ((guint32)red << 16) |
                     ((guint32)green << 8) | blue;
        }
    }
    cairo_surface_mark_dirty(surface);
    return surface;
}

static void preview_surface_worker(GTask *task, gpointer source_object,
                                   gpointer task_data,
                                   GCancellable *cancellable)
{
    (void)source_object;
    (void)cancellable;
    struct preview_surface_task *data = task_data;
    if (g_task_return_error_if_cancelled(task)) return;
    cairo_surface_t *surface = preview_surface_new(&data->entry);
    if (!surface) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                "preview pixels are invalid or allocation failed");
        return;
    }
    if (cancellable && g_cancellable_is_cancelled(cancellable)) {
        cairo_surface_destroy(surface);
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED,
                                "preview conversion was cancelled");
        return;
    }
    g_task_return_pointer(task, surface,
                          (GDestroyNotify)cairo_surface_destroy);
}

void preview_surface_new_async(GObject *source_object,
                               const struct preview_cache_entry *entry,
                               GCancellable *cancellable,
                               GAsyncReadyCallback callback,
                               gpointer user_data)
{
    GTask *task = g_task_new(source_object, cancellable, callback, user_data);
    if (!entry || !entry->pixels) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "preview entry is missing pixel data");
        g_object_unref(task);
        return;
    }
    struct preview_surface_task *data = g_try_new0(struct preview_surface_task, 1);
    if (!data) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                                "unable to allocate preview conversion state");
        g_object_unref(task);
        return;
    }
    data->entry = *entry;
    data->entry.pixels = g_bytes_ref(entry->pixels);
    g_task_set_task_data(task, data, preview_surface_task_free);
    g_task_run_in_thread(task, preview_surface_worker);
    g_object_unref(task);
}

cairo_surface_t *preview_surface_new_finish(GAsyncResult *result, GError **error)
{
    g_return_val_if_fail(G_IS_TASK(result), NULL);
    return g_task_propagate_pointer(G_TASK(result), error);
}
