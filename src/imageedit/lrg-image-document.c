/* lrg-image-document.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-image-document.h"
#include "lrg-image-document-private.h"
#include <gio/gio.h>
#include <string.h>

#define UNDO_LIMIT 64

/* One layer as a whole-document step remembers it.  The layer object itself is
 * kept, so a layer that was removed comes back as the same object and older
 * steps of it still find it. */
typedef struct
{
    LrgImageLayer     *layer;       /* ref */
    GrlImage          *image;       /* owned copy of its pixels */
    gchar             *name;
    gfloat             opacity;
    gfloat             cel_opacity;
    GrlImageBlendMode  blend;
    gboolean           visible;
    gboolean           locked;
    gint               x;
    gint               y;
} LayerState;

typedef struct
{
    LrgImageLayer *layer; /* the snapshotted layer (ref); may be gone since */
    GrlImage *image;   /* owned copy of that layer's pixels */
    gint      x;       /* the layer's offset at that time */
    gint      y;

    /* a whole-document step has these and no layer */
    GPtrArray *states;  /* of LayerState*, bottom..top; NULL for a layer step */
    gint       width;
    gint       height;
    guint      active;
    gboolean   blend_over_clear;
} UndoEntry;

struct _LrgImageHistory
{
    GQueue *undo;
    GQueue *redo;
};

struct _LrgImageDocument
{
    GObject     parent_instance;

    gint        width;
    gint        height;
    GPtrArray  *layers;      /* of LrgImageLayer*, bottom..top */
    guint       active;
    GrlImage   *flattened;   /* cached RGBA8 composite */
    gboolean    dirty;
    gboolean    blend_over_clear;

    GQueue     *undo;        /* of UndoEntry* (tail = most recent) */
    GQueue     *redo;
    guint       undo_limit;
};

G_DEFINE_TYPE (LrgImageDocument, lrg_image_document, G_TYPE_OBJECT)

static void
layer_state_free (gpointer p)
{
    LayerState *state = p;

    g_clear_object (&state->layer);
    g_clear_object (&state->image);
    g_free (state->name);
    g_free (state);
}

static void
undo_entry_free (gpointer p)
{
    UndoEntry *e = p;
    if (e == NULL)
        return;
    g_clear_pointer (&e->states, g_ptr_array_unref);
    g_clear_object (&e->layer);
    g_clear_object (&e->image);
    g_free (e);
}

static void
clear_queue (GQueue *q)
{
    gpointer p;
    while ((p = g_queue_pop_head (q)) != NULL)
        undo_entry_free (p);
}

void
_lrg_image_history_free (LrgImageHistory *history)
{
    if (history == NULL)
        return;
    clear_queue (history->undo);
    clear_queue (history->redo);
    g_queue_free (history->undo);
    g_queue_free (history->redo);
    g_free (history);
}

LrgImageHistory *
_lrg_image_document_steal_history (LrgImageDocument *self)
{
    LrgImageHistory *history = g_new0 (LrgImageHistory, 1);

    history->undo = self->undo;
    history->redo = self->redo;
    self->undo = g_queue_new ();
    self->redo = g_queue_new ();
    return history;
}

void
_lrg_image_document_take_history (LrgImageDocument *self,
                                  LrgImageHistory  *history)
{
    clear_queue (self->undo);
    clear_queue (self->redo);
    if (history == NULL)
        return;
    g_queue_free (self->undo);
    g_queue_free (self->redo);
    self->undo = history->undo;
    self->redo = history->redo;
    g_free (history);
}

static void
lrg_image_document_finalize (GObject *object)
{
    LrgImageDocument *self = LRG_IMAGE_DOCUMENT (object);

    g_clear_pointer (&self->layers, g_ptr_array_unref);
    g_clear_object (&self->flattened);
    if (self->undo != NULL)
    {
        clear_queue (self->undo);
        g_queue_free (self->undo);
    }
    if (self->redo != NULL)
    {
        clear_queue (self->redo);
        g_queue_free (self->redo);
    }

    G_OBJECT_CLASS (lrg_image_document_parent_class)->finalize (object);
}

static void
lrg_image_document_class_init (LrgImageDocumentClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    object_class->finalize = lrg_image_document_finalize;
}

static void
lrg_image_document_init (LrgImageDocument *self)
{
    self->layers = g_ptr_array_new_with_free_func (g_object_unref);
    self->active = 0;
    self->flattened = NULL;
    self->dirty = TRUE;
    self->undo = g_queue_new ();
    self->redo = g_queue_new ();
    self->undo_limit = UNDO_LIMIT;
}

LrgImageDocument *
lrg_image_document_new (gint width, gint height)
{
    LrgImageDocument *self;

    g_return_val_if_fail (width > 0, NULL);
    g_return_val_if_fail (height > 0, NULL);

    self = g_object_new (LRG_TYPE_IMAGE_DOCUMENT, NULL);
    self->width = width;
    self->height = height;
    g_ptr_array_add (self->layers, lrg_image_layer_new (width, height,
                                                        "Layer 1"));
    return self;
}

LrgImageDocument *
lrg_image_document_new_from_image (GrlImage *image)
{
    LrgImageDocument *self;
    gint w, h;

    g_return_val_if_fail (image != NULL, NULL);

    w = grl_image_get_width (image);
    h = grl_image_get_height (image);
    g_return_val_if_fail (w > 0 && h > 0, NULL);

    self = g_object_new (LRG_TYPE_IMAGE_DOCUMENT, NULL);
    self->width = w;
    self->height = h;
    g_ptr_array_add (self->layers,
                     lrg_image_layer_new_for_image (image, "Layer 1"));
    return self;
}

gint
lrg_image_document_get_width (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), 0);
    return self->width;
}

gint
lrg_image_document_get_height (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), 0);
    return self->height;
}

guint
lrg_image_document_get_n_layers (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), 0);
    return self->layers->len;
}

LrgImageLayer *
lrg_image_document_get_layer (LrgImageDocument *self, guint index)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), NULL);
    if (index >= self->layers->len)
        return NULL;
    return g_ptr_array_index (self->layers, index);
}

guint
lrg_image_document_add_layer (LrgImageDocument *self, const gchar *name)
{
    LrgImageLayer *layer;

    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), 0);

    layer = lrg_image_layer_new (self->width, self->height, name);
    g_ptr_array_add (self->layers, layer);
    self->active = self->layers->len - 1;
    self->dirty = TRUE;
    return self->active;
}

guint
lrg_image_document_add_layer_for_image (LrgImageDocument *self,
                                        GrlImage         *image,
                                        const gchar      *name)
{
    LrgImageLayer *layer;

    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), 0);
    g_return_val_if_fail (image != NULL, 0);

    layer = lrg_image_layer_new_for_image (image, name);
    g_ptr_array_add (self->layers, layer);
    self->active = self->layers->len - 1;
    self->dirty = TRUE;
    return self->active;
}

gboolean
lrg_image_document_remove_layer (LrgImageDocument *self, guint index)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    if (index >= self->layers->len)
        return FALSE;
    if (self->layers->len <= 1)
        return FALSE;  /* always keep at least one layer */

    g_ptr_array_remove_index (self->layers, index);
    if (self->active >= self->layers->len)
        self->active = self->layers->len - 1;
    self->dirty = TRUE;
    return TRUE;
}

gboolean
lrg_image_document_move_layer (LrgImageDocument *self, guint from, guint to)
{
    gpointer item;

    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    if (from >= self->layers->len || to >= self->layers->len || from == to)
        return FALSE;

    item = g_ptr_array_index (self->layers, from);
    g_object_ref (item);
    /* g_ptr_array_remove_index preserves order; re-insert at TO. */
    g_ptr_array_remove_index (self->layers, from);
    g_ptr_array_insert (self->layers, (gint) to, item);
    self->active = to;
    self->dirty = TRUE;
    return TRUE;
}

gint
lrg_image_document_duplicate_layer (LrgImageDocument *self, guint index)
{
    LrgImageLayer *src;
    LrgImageLayer *dup;
    gint ox, oy;

    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), -1);
    if (index >= self->layers->len)
        return -1;

    src = g_ptr_array_index (self->layers, index);
    dup = lrg_image_layer_new_for_image (lrg_image_layer_get_image (src),
                                         lrg_image_layer_get_name (src));
    lrg_image_layer_set_opacity (dup, lrg_image_layer_get_opacity (src));
    lrg_image_layer_set_blend_mode (dup, lrg_image_layer_get_blend_mode (src));
    lrg_image_layer_set_visible (dup, lrg_image_layer_get_visible (src));
    lrg_image_layer_get_offset (src, &ox, &oy);
    lrg_image_layer_set_offset (dup, ox, oy);
    lrg_image_layer_set_cel_opacity (dup, lrg_image_layer_get_cel_opacity (src));

    g_ptr_array_insert (self->layers, (gint) index + 1, dup);
    self->active = index + 1;
    self->dirty = TRUE;
    return (gint) self->active;
}

guint
lrg_image_document_get_active_index (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), 0);
    return self->active;
}

void
lrg_image_document_set_active_index (LrgImageDocument *self, guint index)
{
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));
    if (index < self->layers->len)
        self->active = index;
}

LrgImageLayer *
lrg_image_document_get_active_layer (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), NULL);
    if (self->active >= self->layers->len)
        return NULL;
    return g_ptr_array_index (self->layers, self->active);
}

/* Composite one source pixel S onto destination pixel D.  SA is the source
 * alpha already pre-multiplied by the layer opacity (0..255).  All channels
 * are 8-bit; OVER uses straight-alpha source-over. */
/* Extended Photoshop blend modes, numbered past GrlImageBlendMode's 0..4 range
   (REPLACE/OVER/ADD/MULTIPLY/SUBTRACT).  Stored in the layer as a plain int. */
enum
{
    LRG_IMGDOC_BLEND_SCREEN = 5,
    LRG_IMGDOC_BLEND_OVERLAY,
    LRG_IMGDOC_BLEND_SOFT_LIGHT,
    LRG_IMGDOC_BLEND_COLOR_DODGE,
    LRG_IMGDOC_BLEND_COLOR_BURN
};

/* Blend one channel (dst DC over src SC) for the extended modes. */
static guint
blend_ps_channel (int mode, guint dc, guint sc)
{
    switch (mode)
    {
    case LRG_IMGDOC_BLEND_SCREEN:
        return 255u - (255u - dc) * (255u - sc) / 255u;
    case LRG_IMGDOC_BLEND_OVERLAY:
        return (dc < 128u) ? (2u * dc * sc / 255u)
                           : (255u - 2u * (255u - dc) * (255u - sc) / 255u);
    case LRG_IMGDOC_BLEND_SOFT_LIGHT:
        /* pegtop approximation */
        return ((255u - 2u * sc) * dc * dc / 255u / 255u) + (2u * sc * dc / 255u);
    case LRG_IMGDOC_BLEND_COLOR_DODGE:
        return (sc >= 255u) ? 255u : MIN (255u, dc * 255u / (255u - sc));
    case LRG_IMGDOC_BLEND_COLOR_BURN:
        return (sc == 0u) ? 0u : 255u - MIN (255u, (255u - dc) * 255u / sc);
    case LRG_IMAGE_LAYER_BLEND_DARKEN:
        return MIN (dc, sc);
    case LRG_IMAGE_LAYER_BLEND_LIGHTEN:
        return MAX (dc, sc);
    case LRG_IMAGE_LAYER_BLEND_HARD_LIGHT:
        return (sc < 128u) ? (2u * dc * sc / 255u)
                           : (255u - 2u * (255u - dc) * (255u - sc) / 255u);
    case LRG_IMAGE_LAYER_BLEND_DIFFERENCE:
        return dc > sc ? dc - sc : sc - dc;
    case LRG_IMAGE_LAYER_BLEND_EXCLUSION:
        return dc + sc - 2u * dc * sc / 255u;
    case LRG_IMAGE_LAYER_BLEND_DIVIDE:
        return (dc == 0u) ? 0u : (dc >= sc ? 255u : dc * 255u / sc);
    default:
        return dc;
    }
}

static gfloat
rgb_luminosity (const gfloat *c)
{
    return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2];
}

static gfloat
rgb_saturation (const gfloat *c)
{
    return MAX (c[0], MAX (c[1], c[2])) - MIN (c[0], MIN (c[1], c[2]));
}

/* gives C the luminosity LUM, pulling it back into range */
static void
rgb_set_luminosity (gfloat *c,
                    gfloat  lum)
{
    gfloat d = lum - rgb_luminosity (c);
    gfloat l;
    gfloat lo;
    gfloat hi;
    guint i;

    for (i = 0; i < 3; i++)
        c[i] += d;
    l = rgb_luminosity (c);
    lo = MIN (c[0], MIN (c[1], c[2]));
    hi = MAX (c[0], MAX (c[1], c[2]));
    for (i = 0; i < 3; i++)
    {
        if (lo < 0.0f && l - lo > 1e-6f)
            c[i] = l + (c[i] - l) * l / (l - lo);
        if (hi > 1.0f && hi - l > 1e-6f)
            c[i] = l + (c[i] - l) * (1.0f - l) / (hi - l);
    }
}

static void
rgb_set_saturation (gfloat *c,
                    gfloat  sat)
{
    gfloat lo = MIN (c[0], MIN (c[1], c[2]));
    gfloat hi = MAX (c[0], MAX (c[1], c[2]));
    guint i;

    for (i = 0; i < 3; i++)
        c[i] = hi - lo > 1e-6f ? (c[i] - lo) * sat / (hi - lo) : 0.0f;
}

/* The four non-separable modes (hue, saturation, color, luminosity) of the
 * W3C compositing specification */
static void
blend_hsl (int           mode,
           const guint8 *d,
           const guint8 *s,
           guint        *out)
{
    gfloat cb[3];
    gfloat cs[3];
    gfloat r[3];
    guint i;

    for (i = 0; i < 3; i++)
    {
        cb[i] = (gfloat) d[i] / 255.0f;
        cs[i] = (gfloat) s[i] / 255.0f;
        r[i] = mode == LRG_IMAGE_LAYER_BLEND_HUE || mode == LRG_IMAGE_LAYER_BLEND_COLOR
               ? cs[i] : cb[i];
    }
    if (mode == LRG_IMAGE_LAYER_BLEND_HUE)
        rgb_set_saturation (r, rgb_saturation (cb));
    else if (mode == LRG_IMAGE_LAYER_BLEND_SATURATION)
        rgb_set_saturation (r, rgb_saturation (cs));
    rgb_set_luminosity (r, rgb_luminosity (mode == LRG_IMAGE_LAYER_BLEND_LUMINOSITY ? cs : cb));
    for (i = 0; i < 3; i++)
        out[i] = (guint) (CLAMP (r[i], 0.0f, 1.0f) * 255.0f + 0.5f);
}

static void
blend_pixel (guint8                 *d,
             const guint8           *s,
             gint                    mode,
             guint                   sa,
             gboolean                over_clear)
{
    guint sr = s[0], sg = s[1], sb = s[2];
    guint dr = d[0], dg = d[1], db = d[2], da = d[3];

    if (over_clear && da < 255u && mode != GRL_IMAGE_BLEND_REPLACE
        && mode != GRL_IMAGE_BLEND_OVER)
    {
        /* W3C compositing: the mode acts where something lies below; the
           rest of the source shows as it is */
        guint out_a = sa * 255u + da * (255u - sa);
        guint8 mixed[4];
        guint i;

        memcpy (mixed, d, 3);
        mixed[3] = 255;
        blend_pixel (mixed, s, mode, 255u, FALSE);
        for (i = 0; i < 3 && out_a > 0u; i++)
            d[i] = (guint8) ((s[i] * sa * (255u - da) + mixed[i] * sa * da
                              + d[i] * da * (255u - sa) + out_a / 2u) / out_a);
        d[3] = (guint8) ((out_a + 127u) / 255u);
        return;
    }

    if (mode >= LRG_IMGDOC_BLEND_SCREEN)
    {
        /* Extended modes: blend RGB then mix with dst by the source alpha
           (like MULTIPLY); alpha unchanged. */
        guint br = blend_ps_channel (mode, dr, sr);
        guint bg = blend_ps_channel (mode, dg, sg);
        guint bb = blend_ps_channel (mode, db, sb);

        if (mode >= LRG_IMAGE_LAYER_BLEND_HUE && mode <= LRG_IMAGE_LAYER_BLEND_LUMINOSITY)
        {
            guint hsl[3];

            blend_hsl (mode, d, s, hsl);
            br = hsl[0];
            bg = hsl[1];
            bb = hsl[2];
        }
        d[0] = (guint8) ((dr * (255u - sa) + br * sa) / 255u);
        d[1] = (guint8) ((dg * (255u - sa) + bg * sa) / 255u);
        d[2] = (guint8) ((db * (255u - sa) + bb * sa) / 255u);
        return;
    }

    switch (mode)
    {
    case GRL_IMAGE_BLEND_REPLACE:
        d[0] = (guint8) sr;
        d[1] = (guint8) sg;
        d[2] = (guint8) sb;
        d[3] = (guint8) sa;
        return;

    case GRL_IMAGE_BLEND_ADD:
        d[0] = (guint8) MIN (255u, dr + sr * sa / 255u);
        d[1] = (guint8) MIN (255u, dg + sg * sa / 255u);
        d[2] = (guint8) MIN (255u, db + sb * sa / 255u);
        d[3] = (guint8) MIN (255u, da + sa);
        return;

    case GRL_IMAGE_BLEND_MULTIPLY:
    {
        guint mr = dr * sr / 255u;
        guint mg = dg * sg / 255u;
        guint mb = db * sb / 255u;
        d[0] = (guint8) ((dr * (255u - sa) + mr * sa) / 255u);
        d[1] = (guint8) ((dg * (255u - sa) + mg * sa) / 255u);
        d[2] = (guint8) ((db * (255u - sa) + mb * sa) / 255u);
        return;  /* alpha unchanged */
    }

    case GRL_IMAGE_BLEND_SUBTRACT:
        d[0] = (guint8) (dr > sr * sa / 255u ? dr - sr * sa / 255u : 0u);
        d[1] = (guint8) (dg > sg * sa / 255u ? dg - sg * sa / 255u : 0u);
        d[2] = (guint8) (db > sb * sa / 255u ? db - sb * sa / 255u : 0u);
        return;  /* alpha unchanged */

    case GRL_IMAGE_BLEND_OVER:
    default:
    {
        guint inv = 255u - sa;
        guint out_a = sa + da * inv / 255u;
        if (out_a == 0u)
        {
            d[0] = d[1] = d[2] = d[3] = 0;
            return;
        }
        d[0] = (guint8) ((sr * sa + dr * da * inv / 255u) / out_a);
        d[1] = (guint8) ((sg * sa + dg * da * inv / 255u) / out_a);
        d[2] = (guint8) ((sb * sa + db * da * inv / 255u) / out_a);
        d[3] = (guint8) out_a;
        return;
    }
    }
}

void
_lrg_image_composite (guint8       *dst,
                      gint          dst_width,
                      gint          dst_height,
                      const guint8 *src,
                      gint          src_width,
                      gint          src_height,
                      gint          ox,
                      gint          oy,
                      gint          mode,
                      guint         opacity,
                      gboolean      over_clear)
{
    gint lx, ly;

    for (ly = 0; ly < src_height; ly++)
    {
        gint dy = ly + oy;
        if (dy < 0 || dy >= dst_height)
            continue;
        for (lx = 0; lx < src_width; lx++)
        {
            gint dx = lx + ox;
            gsize sidx, didx;
            guint sa;

            if (dx < 0 || dx >= dst_width)
                continue;
            sidx = ((gsize) ly * src_width + lx) * 4;
            didx = ((gsize) dy * dst_width + dx) * 4;
            sa = (guint) src[sidx + 3] * opacity / 255u;
            if (sa == 0u && mode != GRL_IMAGE_BLEND_REPLACE)
                continue;
            blend_pixel (dst + didx, src + sidx, mode, sa, over_clear);
        }
    }
}

GrlImage *
lrg_image_document_flatten (LrgImageDocument *self)
{
    GrlColor transparent = { 0, 0, 0, 0 };
    guint8 *dst;
    gsize dst_size = 0;
    guint i;

    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), NULL);

    if (!self->dirty && self->flattened != NULL)
        return self->flattened;

    /* the canvas may have been resized since the last composite */
    if (self->flattened != NULL
        && (grl_image_get_width (self->flattened) != self->width
            || grl_image_get_height (self->flattened) != self->height))
        g_clear_object (&self->flattened);
    if (self->flattened == NULL)
        self->flattened = grl_image_new_color (self->width, self->height,
                                               &transparent);

    dst = grl_image_get_pixels (self->flattened, &dst_size);
    if (dst == NULL)
        return self->flattened;
    memset (dst, 0, dst_size);

    for (i = 0; i < self->layers->len; i++)
    {
        LrgImageLayer *layer = g_ptr_array_index (self->layers, i);
        GrlImage *img;
        const guint8 *src;
        gsize src_size = 0;
        GrlImageBlendMode mode;
        gint lw, lh, ox, oy;
        guint op255;

        if (!lrg_image_layer_get_visible (layer))
            continue;
        img = lrg_image_layer_get_image (layer);
        if (img == NULL)
            continue;

        src = grl_image_get_pixels (img, &src_size);
        if (src == NULL)
            continue;
        lw = grl_image_get_width (img);
        lh = grl_image_get_height (img);
        lrg_image_layer_get_offset (layer, &ox, &oy);
        mode = lrg_image_layer_get_blend_mode (layer);
        op255 = (guint) (lrg_image_layer_get_opacity (layer)
                         * lrg_image_layer_get_cel_opacity (layer) * 255.0f + 0.5f);

        _lrg_image_composite (dst, self->width, self->height, src, lw, lh, ox, oy,
                              (gint) mode, op255, self->blend_over_clear);
    }

    self->dirty = FALSE;
    return self->flattened;
}

void
lrg_image_document_set_blend_over_clear (LrgImageDocument *self,
                                         gboolean          over_clear)
{
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));

    self->blend_over_clear = over_clear != FALSE;
    self->dirty = TRUE;
}

gboolean
lrg_image_document_get_blend_over_clear (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    return self->blend_over_clear;
}

void
_lrg_image_document_set_canvas_size (LrgImageDocument *self,
                                     gint              width,
                                     gint              height)
{
    self->width = width;
    self->height = height;
    self->dirty = TRUE;
}

void
lrg_image_document_mark_dirty (LrgImageDocument *self)
{
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));
    self->dirty = TRUE;
}

/* ── Whole-document geometric transforms ───────────────────────────────
 * Each transforms every layer's backing image and updates the canvas size.
 * Layer offsets are assumed 0 (the common full-canvas case in imgedit). */

void
lrg_image_document_resize (LrgImageDocument *self, gint w, gint h,
                           gboolean nearest)
{
    guint i;
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));
    if (w <= 0 || h <= 0)
        return;
    for (i = 0; i < self->layers->len; i++)
    {
        LrgImageLayer *l = g_ptr_array_index (self->layers, i);
        GrlImage *img = lrg_image_layer_get_image (l);
        if (img == NULL)
            continue;
        if (nearest)
            grl_image_resize_nearest (img, w, h);
        else
            grl_image_resize (img, w, h);
    }
    self->width = w;
    self->height = h;
    self->dirty = TRUE;
}

void
lrg_image_document_crop (LrgImageDocument *self, gint x, gint y,
                         gint w, gint h)
{
    guint i;
    g_autoptr (GrlRectangle) rect = NULL;
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));
    if (w <= 0 || h <= 0)
        return;
    rect = grl_rectangle_new ((gfloat) x, (gfloat) y, (gfloat) w, (gfloat) h);
    for (i = 0; i < self->layers->len; i++)
    {
        LrgImageLayer *l = g_ptr_array_index (self->layers, i);
        GrlImage *img = lrg_image_layer_get_image (l);
        if (img != NULL)
            grl_image_crop (img, rect);
    }
    self->width = w;
    self->height = h;
    self->dirty = TRUE;
}

void
lrg_image_document_rotate (LrgImageDocument *self, gboolean clockwise)
{
    guint i;
    gint t;
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));
    for (i = 0; i < self->layers->len; i++)
    {
        LrgImageLayer *l = g_ptr_array_index (self->layers, i);
        GrlImage *img = lrg_image_layer_get_image (l);
        if (img == NULL)
            continue;
        if (clockwise)
            grl_image_rotate_cw (img);
        else
            grl_image_rotate_ccw (img);
    }
    t = self->width; self->width = self->height; self->height = t;
    self->dirty = TRUE;
}

gboolean
lrg_image_document_get_pixel (LrgImageDocument *self,
                              gint              x,
                              gint              y,
                              GrlColor         *out_color)
{
    GrlImage *flat;
    const guint8 *px;
    gsize n = 0;
    gsize idx;

    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    if (x < 0 || y < 0 || x >= self->width || y >= self->height)
        return FALSE;

    flat = lrg_image_document_flatten (self);
    px = grl_image_get_pixels (flat, &n);
    if (px == NULL)
        return FALSE;
    idx = ((gsize) y * self->width + x) * 4;
    if (out_color != NULL)
    {
        out_color->r = px[idx + 0];
        out_color->g = px[idx + 1];
        out_color->b = px[idx + 2];
        out_color->a = px[idx + 3];
    }
    return TRUE;
}

void
lrg_image_document_fill_active (LrgImageDocument *self,
                                const GrlColor   *color)
{
    GrlColor transparent = { 0, 0, 0, 0 };
    LrgImageLayer *layer;
    GrlImage *img;

    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));
    layer = lrg_image_document_get_active_layer (self);
    if (layer == NULL || lrg_image_layer_get_locked (layer))
        return;
    img = lrg_image_layer_get_image (layer);
    if (img == NULL)
        return;
    grl_image_clear_background (img, color != NULL ? color : &transparent);
    self->dirty = TRUE;
}

gboolean
lrg_image_document_export (LrgImageDocument *self,
                           const gchar      *path,
                           GError          **error)
{
    GrlImage *flat;

    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    g_return_val_if_fail (path != NULL, FALSE);

    flat = lrg_image_document_flatten (self);
    if (flat == NULL || !grl_image_export (flat, path))
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                     "could not export image to '%s'", path);
        return FALSE;
    }
    return TRUE;
}

/* Drops the oldest steps of QUEUE until its snapshots fit the limit.  A
 * whole-document step holds one snapshot per layer; the newest step stays
 * however many it holds, or a document with more layers than the limit could
 * not undo anything. */
static void
trim_queue (LrgImageDocument *self, GQueue *queue)
{
    guint snapshots = 0;
    GList *l;

    if (self->undo_limit == 0)
    {
        clear_queue (queue);
        return;
    }
    for (l = queue->tail; l != NULL; l = l->prev)
    {
        UndoEntry *e = l->data;

        snapshots += e->states != NULL ? e->states->len : 1;
        if (snapshots > self->undo_limit && l != queue->tail)
            break;
    }
    /* l is the newest step that does not fit; it and all before it go */
    while (l != NULL)
    {
        GList *prev = l->prev;

        undo_entry_free (l->data);
        g_queue_delete_link (queue, l);
        l = prev;
    }
}

/* the whole document as it is now */
static UndoEntry *
document_entry_new (LrgImageDocument *self)
{
    UndoEntry *e = g_new0 (UndoEntry, 1);
    guint i;

    e->states = g_ptr_array_new_full (self->layers->len, layer_state_free);
    e->width = self->width;
    e->height = self->height;
    e->active = self->active;
    e->blend_over_clear = self->blend_over_clear;
    for (i = 0; i < self->layers->len; i++)
    {
        LrgImageLayer *layer = g_ptr_array_index (self->layers, i);
        LayerState *state = g_new0 (LayerState, 1);

        state->layer = g_object_ref (layer);
        state->image = grl_image_copy (lrg_image_layer_get_image (layer));
        state->name = g_strdup (lrg_image_layer_get_name (layer));
        state->opacity = lrg_image_layer_get_opacity (layer);
        state->cel_opacity = lrg_image_layer_get_cel_opacity (layer);
        state->blend = lrg_image_layer_get_blend_mode (layer);
        state->visible = lrg_image_layer_get_visible (layer);
        state->locked = lrg_image_layer_get_locked (layer);
        lrg_image_layer_get_offset (layer, &state->x, &state->y);
        g_ptr_array_add (e->states, state);
    }
    return e;
}

/* puts the document back to what E holds */
static void
document_entry_restore (LrgImageDocument *self, UndoEntry *e)
{
    guint i;

    g_ptr_array_set_size (self->layers, 0);
    for (i = 0; i < e->states->len; i++)
    {
        LayerState *state = g_ptr_array_index (e->states, i);
        LrgImageLayer *layer = state->layer;

        lrg_image_layer_set_image (layer, state->image);
        lrg_image_layer_set_name (layer, state->name);
        lrg_image_layer_set_opacity (layer, state->opacity);
        lrg_image_layer_set_cel_opacity (layer, state->cel_opacity);
        lrg_image_layer_set_blend_mode (layer, state->blend);
        lrg_image_layer_set_visible (layer, state->visible);
        lrg_image_layer_set_locked (layer, state->locked);
        lrg_image_layer_set_offset (layer, state->x, state->y);
        g_ptr_array_add (self->layers, g_object_ref (layer));
    }
    self->width = e->width;
    self->height = e->height;
    self->active = e->active;
    self->blend_over_clear = e->blend_over_clear;
    self->dirty = TRUE;
}

void
lrg_image_document_push_document_undo (LrgImageDocument *self)
{
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));

    clear_queue (self->redo);
    if (self->undo_limit == 0)
        return;
    g_queue_push_tail (self->undo, document_entry_new (self));
    trim_queue (self, self->undo);
}

void
lrg_image_document_push_undo (LrgImageDocument *self)
{
    LrgImageLayer *layer;
    UndoEntry *e;

    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));
    layer = lrg_image_document_get_active_layer (self);
    if (layer == NULL)
        return;

    e = g_new0 (UndoEntry, 1);
    e->layer = g_object_ref (layer);
    e->image = grl_image_copy (lrg_image_layer_get_image (layer));
    lrg_image_layer_get_offset (layer, &e->x, &e->y);
    g_queue_push_tail (self->undo, e);

    clear_queue (self->redo);

    /* Cap memory: drop the oldest snapshots. */
    trim_queue (self, self->undo);
}

void
lrg_image_document_set_undo_limit (LrgImageDocument *self,
                                   guint             limit)
{
    g_return_if_fail (LRG_IS_IMAGE_DOCUMENT (self));

    self->undo_limit = limit;
    trim_queue (self, self->undo);
    trim_queue (self, self->redo);
}

guint
lrg_image_document_get_undo_limit (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), 0);

    return self->undo_limit;
}

/* whether E can be undone: a step of a layer needs the layer (its number goes
 * to INDEX), one of the whole document nothing */
static gboolean
entry_applies (LrgImageDocument *self, const UndoEntry *e, guint *index)
{
    return e->states != NULL || g_ptr_array_find (self->layers, e->layer, index);
}

/* whether one of the steps would do something */
static gboolean
has_steps (LrgImageDocument *self, GQueue *queue)
{
    GList *l;

    for (l = queue->tail; l != NULL; l = l->prev)
        if (entry_applies (self, l->data, NULL))
            return TRUE;
    return FALSE;
}

static gboolean
swap_step (LrgImageDocument *self, GQueue *from, GQueue *to)
{
    UndoEntry *e;
    LrgImageLayer *layer;
    UndoEntry *cur;
    guint index = 0;

    /* steps of layers that were removed have nothing to restore */
    while ((e = g_queue_pop_tail (from)) != NULL
           && !entry_applies (self, e, &index))
        undo_entry_free (e);
    if (e == NULL)
        return FALSE;

    if (e->states != NULL)
    {
        g_queue_push_tail (to, document_entry_new (self));
        document_entry_restore (self, e);
        undo_entry_free (e);
        return TRUE;
    }
    layer = e->layer;

    /* Save the current image onto the opposite stack, then restore the
     * snapshot.  grl_image_copy keeps the layer's image independent. */
    cur = g_new0 (UndoEntry, 1);
    cur->layer = g_object_ref (layer);
    cur->image = grl_image_copy (lrg_image_layer_get_image (layer));
    lrg_image_layer_get_offset (layer, &cur->x, &cur->y);
    g_queue_push_tail (to, cur);

    /* a snapshot of another size belongs where the layer was then */
    if (grl_image_get_width (cur->image) != grl_image_get_width (e->image)
        || grl_image_get_height (cur->image) != grl_image_get_height (e->image))
        lrg_image_layer_set_offset (layer, e->x, e->y);

    lrg_image_layer_set_image (layer, e->image);
    self->active = index;
    self->dirty = TRUE;

    undo_entry_free (e);
    return TRUE;
}

gboolean
lrg_image_document_undo (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    return swap_step (self, self->undo, self->redo);
}

gboolean
lrg_image_document_redo (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    return swap_step (self, self->redo, self->undo);
}

gboolean
lrg_image_document_can_undo (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    return has_steps (self, self->undo);
}

gboolean
lrg_image_document_can_redo (LrgImageDocument *self)
{
    g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (self), FALSE);
    return has_steps (self, self->redo);
}
