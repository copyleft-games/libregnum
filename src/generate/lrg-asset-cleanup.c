/* lrg-asset-cleanup.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The steps work on a plain RGBA8 buffer; GrlImage only carries the
 * result in and out.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-asset-cleanup.h"
#include "../pixelart/lrg-pixelart-private.h"

/* the largest image a request may ask for, pixels per side */
#define MAX_SIZE          (16384)
/* pixels beside the removed background that may still hold some of it */
#define SOFT_EDGE         (3)
/* an edge pixel with more of the subject than this is left as it is */
#define PURE_COVER        (0.93)
/* a key colour this far from grey is not one the subject has too, so
 * enclosed areas of it (between an arm and the body) go as well */
#define STRONG_KEY_CHROMA (96)
/* the part of the border that must have the background's colour */
#define BORDER_SHARE      (0.5)

/* what a pixel is while the background is removed; the rings of the edge
 * count up from PIXEL_EDGE */
enum
{
    PIXEL_KEPT,
    PIXEL_REMOVED,
    PIXEL_EDGE
};

typedef struct
{
    guint   width;
    guint   height;
    guint8 *pixels;    /* RGBA, width x height x 4 */
} Buffer;

typedef struct
{
    LrgAssetPostProcessFunc func;
    gpointer                data;
    GDestroyNotify          destroy;
} PostProcess;

struct _LrgAssetCleanup
{
    GObject          parent_instance;

    LrgAssetKeyMode  key_mode;
    guint            key_color;        /* 0xRRGGBB */
    gdouble          tolerance;
    gdouble          softness;
    guint            min_island;
    gboolean         seamless;
    gdouble          seam_width;
    gboolean         trim;
    guint            padding;
    gdouble          alpha_threshold;
    gboolean         pixel_art;
    guint            pixel_colors;
    LrgPalette      *palette;          /* nullable */
    PostProcess     *post;             /* atomic reference counted box */
};

enum
{
    PROP_0,
    PROP_KEY_MODE,
    PROP_KEY_COLOR,
    PROP_TOLERANCE,
    PROP_SOFTNESS,
    PROP_MIN_ISLAND,
    PROP_SEAMLESS,
    PROP_SEAM_WIDTH,
    PROP_TRIM,
    PROP_PADDING,
    PROP_ALPHA_THRESHOLD,
    PROP_PIXEL_ART,
    PROP_PIXEL_COLORS,
    PROP_PALETTE,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgAssetCleanup, lrg_asset_cleanup, G_TYPE_OBJECT)

GType
lrg_asset_key_mode_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_ASSET_KEY_MODE_NONE, "LRG_ASSET_KEY_MODE_NONE", "none" },
            { LRG_ASSET_KEY_MODE_AUTO, "LRG_ASSET_KEY_MODE_AUTO", "auto" },
            { LRG_ASSET_KEY_MODE_COLOR, "LRG_ASSET_KEY_MODE_COLOR", "color" },
            { 0, NULL, NULL }
        };
        GType type;

        type = g_enum_register_static (g_intern_static_string ("LrgAssetKeyMode"), values);
        g_once_init_leave (&type_id, type);
    }
    return type_id;
}

static void
post_process_clear (gpointer data)
{
    PostProcess *post = data;

    if (post->destroy != NULL)
        post->destroy (post->data);
}

static void
post_process_unref (PostProcess *post)
{
    g_atomic_rc_box_release_full (post, post_process_clear);
}

static void
lrg_asset_cleanup_finalize (GObject *object)
{
    LrgAssetCleanup *self = LRG_ASSET_CLEANUP (object);

    g_clear_pointer (&self->post, post_process_unref);
    g_clear_object (&self->palette);

    G_OBJECT_CLASS (lrg_asset_cleanup_parent_class)->finalize (object);
}

static void
lrg_asset_cleanup_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    LrgAssetCleanup *self = LRG_ASSET_CLEANUP (object);

    switch (prop_id)
    {
    case PROP_KEY_MODE:
        g_value_set_enum (value, self->key_mode);
        break;
    case PROP_KEY_COLOR:
        g_value_set_uint (value, self->key_color);
        break;
    case PROP_TOLERANCE:
        g_value_set_double (value, self->tolerance);
        break;
    case PROP_SOFTNESS:
        g_value_set_double (value, self->softness);
        break;
    case PROP_MIN_ISLAND:
        g_value_set_uint (value, self->min_island);
        break;
    case PROP_SEAMLESS:
        g_value_set_boolean (value, self->seamless);
        break;
    case PROP_SEAM_WIDTH:
        g_value_set_double (value, self->seam_width);
        break;
    case PROP_TRIM:
        g_value_set_boolean (value, self->trim);
        break;
    case PROP_PADDING:
        g_value_set_uint (value, self->padding);
        break;
    case PROP_ALPHA_THRESHOLD:
        g_value_set_double (value, self->alpha_threshold);
        break;
    case PROP_PIXEL_ART:
        g_value_set_boolean (value, self->pixel_art);
        break;
    case PROP_PIXEL_COLORS:
        g_value_set_uint (value, self->pixel_colors);
        break;
    case PROP_PALETTE:
        g_value_set_object (value, self->palette);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        break;
    }
}

static void
lrg_asset_cleanup_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    LrgAssetCleanup *self = LRG_ASSET_CLEANUP (object);

    switch (prop_id)
    {
    case PROP_KEY_MODE:
        self->key_mode = g_value_get_enum (value);
        break;
    case PROP_KEY_COLOR:
        self->key_color = g_value_get_uint (value);
        break;
    case PROP_TOLERANCE:
        self->tolerance = g_value_get_double (value);
        break;
    case PROP_SOFTNESS:
        self->softness = g_value_get_double (value);
        break;
    case PROP_MIN_ISLAND:
        self->min_island = g_value_get_uint (value);
        break;
    case PROP_SEAMLESS:
        self->seamless = g_value_get_boolean (value);
        break;
    case PROP_SEAM_WIDTH:
        self->seam_width = g_value_get_double (value);
        break;
    case PROP_TRIM:
        self->trim = g_value_get_boolean (value);
        break;
    case PROP_PADDING:
        self->padding = g_value_get_uint (value);
        break;
    case PROP_ALPHA_THRESHOLD:
        self->alpha_threshold = g_value_get_double (value);
        break;
    case PROP_PIXEL_ART:
        self->pixel_art = g_value_get_boolean (value);
        break;
    case PROP_PIXEL_COLORS:
        self->pixel_colors = g_value_get_uint (value);
        break;
    case PROP_PALETTE:
        lrg_asset_cleanup_set_palette (self, g_value_get_object (value));
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        break;
    }
}

static void
lrg_asset_cleanup_class_init (LrgAssetCleanupClass *klass)
{
    GObjectClass     *object_class = G_OBJECT_CLASS (klass);
    const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

    object_class->finalize = lrg_asset_cleanup_finalize;
    object_class->get_property = lrg_asset_cleanup_get_property;
    object_class->set_property = lrg_asset_cleanup_set_property;

    /**
     * LrgAssetCleanup:key-mode:
     *
     * How the background becomes transparent.
     *
     * Since: 0.34
     */
    properties[PROP_KEY_MODE] =
        g_param_spec_enum ("key-mode", NULL, NULL, LRG_TYPE_ASSET_KEY_MODE, LRG_ASSET_KEY_MODE_NONE, flags);
    /**
     * LrgAssetCleanup:key-color:
     *
     * The background colour as 0xRRGGBB. Prompts ask for it whenever
     * #LrgAssetCleanup:key-mode is not "none"; "color" removes exactly it.
     *
     * Since: 0.34
     */
    properties[PROP_KEY_COLOR] =
        g_param_spec_uint ("key-color", NULL, NULL, 0, 0xffffff, 0xff00ff, flags);
    /**
     * LrgAssetCleanup:tolerance:
     *
     * How far a pixel may be from the background colour and still be
     * background: 0 is equal, 1 the distance from black to white.
     *
     * Since: 0.34
     */
    properties[PROP_TOLERANCE] =
        g_param_spec_double ("tolerance", NULL, NULL, 0.0, 1.0, 0.12, flags);
    /**
     * LrgAssetCleanup:softness:
     *
     * Pixels next to the background that mix it with the subject behind
     * them become partly transparent and take the subject's colour. This
     * is how far, in the units of #LrgAssetCleanup:tolerance, a pixel may
     * be from an exact mix; 0 leaves the edge as it is.
     *
     * Since: 0.34
     */
    properties[PROP_SOFTNESS] =
        g_param_spec_double ("softness", NULL, NULL, 0.0, 1.0, 0.08, flags);
    /**
     * LrgAssetCleanup:min-island:
     *
     * Loose groups of fewer pixels than this are dropped (0: none; the
     * largest group always stays).
     *
     * Since: 0.34
     */
    properties[PROP_MIN_ISLAND] =
        g_param_spec_uint ("min-island", NULL, NULL, 0, G_MAXINT, 0, flags);
    /**
     * LrgAssetCleanup:seamless:
     *
     * Makes the image repeat without a visible edge: a band of
     * #LrgAssetCleanup:seam-width on one side is blended into the other,
     * which makes the image smaller by that band.
     *
     * Since: 0.34
     */
    properties[PROP_SEAMLESS] =
        g_param_spec_boolean ("seamless", NULL, NULL, FALSE, flags);
    /**
     * LrgAssetCleanup:seam-width:
     *
     * The blended band as a part of the width and of the height.
     *
     * Since: 0.34
     */
    properties[PROP_SEAM_WIDTH] =
        g_param_spec_double ("seam-width", NULL, NULL, 0.01, 0.5, 0.125, flags);
    /**
     * LrgAssetCleanup:trim:
     *
     * Crops the image to what is not transparent.
     *
     * Since: 0.34
     */
    properties[PROP_TRIM] =
        g_param_spec_boolean ("trim", NULL, NULL, FALSE, flags);
    /**
     * LrgAssetCleanup:padding:
     *
     * Transparent pixels left around a trimmed image, in the result.
     *
     * Since: 0.34
     */
    properties[PROP_PADDING] =
        g_param_spec_uint ("padding", NULL, NULL, 0, 1024, 0, flags);
    /**
     * LrgAssetCleanup:alpha-threshold:
     *
     * Makes alpha either 0 (below this part of full) or 255; 0 keeps soft
     * edges.
     *
     * Since: 0.34
     */
    properties[PROP_ALPHA_THRESHOLD] =
        g_param_spec_double ("alpha-threshold", NULL, NULL, 0.0, 1.0, 0.0, flags);
    /**
     * LrgAssetCleanup:pixel-art:
     *
     * Turns the image into real pixel art, as lrg_pixel_cleanup() does:
     * finds the grid an image model drew its large pixels on (or lays one
     * that gives the requested size) and takes one colour per cell, makes
     * alpha all or nothing, reduces the colours and removes stray pixels.
     *
     * Since: 0.34
     */
    properties[PROP_PIXEL_ART] =
        g_param_spec_boolean ("pixel-art", NULL, NULL, FALSE, flags);
    /**
     * LrgAssetCleanup:pixel-colors:
     *
     * The most colours pixel art keeps, 0 for all. Not used with a
     * #LrgAssetCleanup:palette.
     *
     * Since: 0.34
     */
    properties[PROP_PIXEL_COLORS] =
        g_param_spec_uint ("pixel-colors", NULL, NULL, 0, 256, 32, flags);
    /**
     * LrgAssetCleanup:palette:
     *
     * The only colours pixel art may have.
     *
     * Since: 0.34
     */
    properties[PROP_PALETTE] =
        g_param_spec_object ("palette", NULL, NULL, LRG_TYPE_PALETTE, flags);

    g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_asset_cleanup_init (LrgAssetCleanup *self)
{
    self->key_mode = LRG_ASSET_KEY_MODE_NONE;
    self->key_color = 0xff00ff;
    self->tolerance = 0.12;
    self->softness = 0.08;
    self->seam_width = 0.125;
    self->pixel_colors = 32;
}

LrgAssetCleanup *
lrg_asset_cleanup_new (void)
{
    return g_object_new (LRG_TYPE_ASSET_CLEANUP, NULL);
}

LrgAssetCleanup *
lrg_asset_cleanup_new_for_kind (LrgAssetKind kind)
{
    LrgAssetCleanup *self = lrg_asset_cleanup_new ();

    if (kind == LRG_ASSET_KIND_SPRITE)
    {
        self->key_mode = LRG_ASSET_KEY_MODE_AUTO;
        self->min_island = 16;
        self->trim = TRUE;
        self->padding = 1;
        self->alpha_threshold = 0.5;
    }
    else if (kind == LRG_ASSET_KIND_TILE || kind == LRG_ASSET_KIND_TEXTURE)
    {
        self->seamless = TRUE;
    }
    return self;
}

LrgAssetCleanup *
lrg_asset_cleanup_copy (LrgAssetCleanup *self)
{
    LrgAssetCleanup *copy;

    g_return_val_if_fail (LRG_IS_ASSET_CLEANUP (self), NULL);

    copy = lrg_asset_cleanup_new ();
    copy->key_mode = self->key_mode;
    copy->key_color = self->key_color;
    copy->tolerance = self->tolerance;
    copy->softness = self->softness;
    copy->min_island = self->min_island;
    copy->seamless = self->seamless;
    copy->seam_width = self->seam_width;
    copy->trim = self->trim;
    copy->padding = self->padding;
    copy->alpha_threshold = self->alpha_threshold;
    copy->pixel_art = self->pixel_art;
    copy->pixel_colors = self->pixel_colors;
    lrg_asset_cleanup_set_palette (copy, self->palette);
    if (self->post != NULL)
        copy->post = g_atomic_rc_box_acquire (self->post);
    return copy;
}

void
lrg_asset_cleanup_set_post_process (LrgAssetCleanup         *self,
                                    LrgAssetPostProcessFunc  func,
                                    gpointer                 user_data,
                                    GDestroyNotify           destroy)
{
    g_return_if_fail (LRG_IS_ASSET_CLEANUP (self));

    g_clear_pointer (&self->post, post_process_unref);
    if (func != NULL)
    {
        self->post = g_atomic_rc_box_new0 (PostProcess);
        self->post->func = func;
        self->post->data = user_data;
        self->post->destroy = destroy;
    }
    else if (destroy != NULL)
    {
        destroy (user_data);
    }
}

void
lrg_asset_cleanup_set_palette (LrgAssetCleanup *self,
                               LrgPalette      *palette)
{
    g_return_if_fail (LRG_IS_ASSET_CLEANUP (self));
    g_return_if_fail (palette == NULL || LRG_IS_PALETTE (palette));

    /* a worker thread reads it: nobody else may write to it */
    if (palette != NULL)
        palette = lrg_palette_copy (palette);
    g_clear_object (&self->palette);
    self->palette = palette;
}

LrgAssetKeyMode
lrg_asset_cleanup_get_key_mode (LrgAssetCleanup *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_CLEANUP (self), LRG_ASSET_KEY_MODE_NONE);
    return self->key_mode;
}

void
lrg_asset_cleanup_get_key_color (LrgAssetCleanup *self,
                                 guint8          *r,
                                 guint8          *g,
                                 guint8          *b)
{
    g_return_if_fail (LRG_IS_ASSET_CLEANUP (self));

    if (r != NULL)
        *r = (self->key_color >> 16) & 0xff;
    if (g != NULL)
        *g = (self->key_color >> 8) & 0xff;
    if (b != NULL)
        *b = self->key_color & 0xff;
}

/* ==========================================================================
 * Buffers
 * ========================================================================== */

static void
buffer_init (Buffer *buffer,
             guint   width,
             guint   height)
{
    buffer->width = width;
    buffer->height = height;
    buffer->pixels = g_malloc0 ((gsize) width * height * 4);
}

/* the result of a step takes the place of what it was made from */
static void
buffer_replace (Buffer *buffer,
                Buffer *with)
{
    g_free (buffer->pixels);
    *buffer = *with;
    with->pixels = NULL;
}

static gboolean
buffer_from_image (Buffer   *buffer,
                   GrlImage *image)
{
    /* get_pixels() converts in place: work on a copy */
    g_autoptr(GrlImage) copy = grl_image_copy (image);
    const guint8       *pixels = copy != NULL ? grl_image_get_pixels (copy, NULL) : NULL;

    if (pixels == NULL)
        return FALSE;
    buffer_init (buffer, (guint) grl_image_get_width (copy), (guint) grl_image_get_height (copy));
    memcpy (buffer->pixels, pixels, (gsize) buffer->width * buffer->height * 4);
    return TRUE;
}

static GrlImage *
buffer_to_image (const Buffer *buffer)
{
    return grl_image_new_from_pixels ((gint) buffer->width, (gint) buffer->height,
                                      GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, buffer->pixels);
}

/* ==========================================================================
 * Background
 * ========================================================================== */

/* 0 .. 1: black to white is 1 */
static gdouble
color_distance (const guint8  *pixel,
                const gdouble *key)
{
    gdouble r = pixel[0] - key[0];
    gdouble g = pixel[1] - key[1];
    gdouble b = pixel[2] - key[2];

    return sqrt ((r * r + g * g + b * b) / 3.0) / 255.0;
}

/* the offsets of the pixels along the border */
static guint32 *
border_pixels (const Buffer *buffer,
               guint        *n)
{
    guint32 *border;
    guint    x;
    guint    y;

    border = g_new (guint32, 2 * ((gsize) buffer->width + buffer->height));
    *n = 0;
    for (x = 0; x < buffer->width; x++)
    {
        border[(*n)++] = x;
        border[(*n)++] = (buffer->height - 1) * buffer->width + x;
    }
    for (y = 0; y < buffer->height; y++)
    {
        border[(*n)++] = y * buffer->width;
        border[(*n)++] = y * buffer->width + buffer->width - 1;
    }
    return border;
}

/* the colour most of the border has */
static gboolean
find_background (const Buffer *buffer,
                 gdouble       tolerance,
                 gdouble      *key)
{
    g_autofree guint32 *border = NULL;
    g_autofree guint   *bins = NULL;
    gdouble             sum[3];
    guint               n;
    guint               matching;
    guint               best;
    guint               pass;
    guint               i;

    border = border_pixels (buffer, &n);
    bins = g_new0 (guint, 4096);
    best = 0;
    for (i = 0; i < n; i++)
    {
        const guint8 *p = buffer->pixels + (gsize) border[i] * 4;
        guint         bin = ((guint) (p[0] >> 4) << 8) | ((guint) (p[1] >> 4) << 4) | (p[2] >> 4);

        if (++bins[bin] > bins[best])
            best = bin;
    }
    key[0] = ((best >> 8) & 0xf) * 16 + 8;
    key[1] = ((best >> 4) & 0xf) * 16 + 8;
    key[2] = (best & 0xf) * 16 + 8;

    /* the mean of what is near it, twice: from the middle of the bin to
     * the middle of the colours */
    matching = 0;
    for (pass = 0; pass < 2; pass++)
    {
        sum[0] = sum[1] = sum[2] = 0.0;
        matching = 0;
        for (i = 0; i < n; i++)
        {
            const guint8 *p = buffer->pixels + (gsize) border[i] * 4;

            if (color_distance (p, key) <= MAX (tolerance, 0.05))
            {
                sum[0] += p[0];
                sum[1] += p[1];
                sum[2] += p[2];
                matching++;
            }
        }
        if (matching == 0)
            return FALSE;
        key[0] = sum[0] / matching;
        key[1] = sum[1] / matching;
        key[2] = sum[2] / matching;
    }
    return matching >= n * BORDER_SHARE;
}

/* the corners or a visible part of the image are see-through already */
static gboolean
has_transparency (const Buffer *buffer)
{
    gsize n = (gsize) buffer->width * buffer->height;
    gsize clear = 0;
    gsize i;

    for (i = 0; i < n; i++)
        if (buffer->pixels[i * 4 + 3] < 16)
            clear++;
    return clear * 100 >= n;
}

/* calls for each of the 4 (or 8) neighbours that lie in the image */
#define FOR_NEIGHBOURS(buffer, at, next, i, count)                                      \
    for (i = 0; i < (count); i++)                                                       \
        if (neighbour ((buffer), (at), i, &(next)))

static gboolean
neighbour (const Buffer *buffer,
           guint32       at,
           guint         i,
           guint32      *next)
{
    static const gint8 dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
    static const gint8 dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
    gint x = (gint) (at % buffer->width) + dx[i];
    gint y = (gint) (at / buffer->width) + dy[i];

    if (x < 0 || y < 0 || x >= (gint) buffer->width || y >= (gint) buffer->height)
        return FALSE;
    *next = (guint32) y * buffer->width + (guint32) x;
    return TRUE;
}

/* How @pixel mixes @subject and @key: the subject's part, and in @residual
 * how far the pixel is from that mix. */
static gdouble
mix_cover (const guint8  *pixel,
           const gdouble *subject,
           const gdouble *key,
           gdouble       *residual)
{
    gdouble along = 0.0;
    gdouble length = 0.0;
    gdouble rest = 0.0;
    gdouble cover;
    guint   c;

    for (c = 0; c < 3; c++)
    {
        along += (pixel[c] - key[c]) * (subject[c] - key[c]);
        length += (subject[c] - key[c]) * (subject[c] - key[c]);
    }
    cover = length > 0.0 ? CLAMP (along / length, 0.0, 1.0) : 1.0;
    for (c = 0; c < 3; c++)
    {
        gdouble off = pixel[c] - key[c] - cover * (subject[c] - key[c]);

        rest += off * off;
    }
    *residual = sqrt (rest / 3.0) / 255.0;
    return cover;
}

/* The colour of the subject behind the edge pixel @at, when the pixel is a
 * mix of it and the background: the mean of the pixels further inside that
 * explain it, or else (an outline thinner than the edge) the purest one of
 * the edge itself. */
static gboolean
find_subject (LrgAssetCleanup *self,
              const Buffer    *buffer,
              const gdouble   *key,
              const guint8    *state,
              guint32          at,
              gdouble         *subject)
{
    const guint8 *pixel = buffer->pixels + (gsize) at * 4;
    gint          cx = (gint) (at % buffer->width);
    gint          cy = (gint) (at / buffer->width);
    gdouble       own = color_distance (pixel, key);
    gdouble       farthest = own;
    gdouble       sum[3] = { 0.0, 0.0, 0.0 };
    gdouble       total = 0.0;
    gint          x;
    gint          y;
    guint         c;

    for (y = MAX (cy - SOFT_EDGE - 1, 0); y <= MIN (cy + SOFT_EDGE + 1, (gint) buffer->height - 1); y++)
    {
        for (x = MAX (cx - SOFT_EDGE - 1, 0); x <= MIN (cx + SOFT_EDGE + 1, (gint) buffer->width - 1); x++)
        {
            gsize         other = (gsize) y * buffer->width + (gsize) x;
            const guint8 *p = buffer->pixels + other * 4;
            gdouble       color[3];
            gdouble       distance;
            gdouble       residual;

            if (state[other] == PIXEL_REMOVED || (state[other] != PIXEL_KEPT && state[other] <= state[at]))
                continue;
            distance = color_distance (p, key);
            if (distance <= own)
                continue;
            for (c = 0; c < 3; c++)
                color[c] = p[c];
            mix_cover (pixel, color, key, &residual);
            if (residual > self->softness)
                continue;
            if (state[other] == PIXEL_KEPT)
            {
                /* a faint pixel is near many mixes: the best ones count */
                gdouble weight = 1.0 / (residual * residual + 1e-4);

                for (c = 0; c < 3; c++)
                    sum[c] += weight * p[c];
                total += weight;
            }
            else if (total == 0.0 && distance > farthest)
            {
                farthest = distance;
                for (c = 0; c < 3; c++)
                    subject[c] = p[c];
            }
        }
    }
    for (c = 0; c < 3 && total > 0.0; c++)
        subject[c] = sum[c] / total;
    return total > 0.0 || farthest > own;
}

/* Makes the pixels beside the removed background that mix it with the
 * subject partly transparent, in the subject's colour. */
static void
clean_edges (LrgAssetCleanup *self,
             Buffer          *buffer,
             const gdouble   *key,
             guint8          *state)
{
    g_autoptr(GArray)  edge = g_array_new (FALSE, FALSE, sizeof (guint32));
    g_autofree guint8 *cleaned = NULL;
    guint32            n = buffer->width * buffer->height;
    guint32            next;
    guint32            i;
    guint              ring;
    guint              begin = 0;
    guint              at;
    guint              k;

    /* rings around the background, PIXEL_EDGE the outermost */
    for (i = 0; i < n; i++)
    {
        gboolean beside = FALSE;

        if (state[i] != PIXEL_KEPT)
            continue;
        FOR_NEIGHBOURS (buffer, i, next, k, 8)
            beside = beside || state[next] == PIXEL_REMOVED;
        if (beside)
        {
            state[i] = PIXEL_EDGE;
            g_array_append_val (edge, i);
        }
    }
    for (ring = 1; ring < SOFT_EDGE; ring++)
    {
        guint end = edge->len;

        for (at = begin; at < end; at++)
        {
            FOR_NEIGHBOURS (buffer, g_array_index (edge, guint32, at), next, k, 8)
            {
                if (state[next] == PIXEL_KEPT)
                {
                    state[next] = (guint8) (PIXEL_EDGE + ring);
                    g_array_append_val (edge, next);
                }
            }
        }
        begin = end;
    }

    /* aside, since every pixel is judged by its neighbours as they were */
    cleaned = g_malloc ((gsize) edge->len * 4 + 1);
    for (at = 0; at < edge->len; at++)
    {
        const guint8 *p = buffer->pixels + (gsize) g_array_index (edge, guint32, at) * 4;
        guint8       *to = cleaned + (gsize) at * 4;
        gdouble       subject[3];
        gdouble       residual;
        gdouble       cover;

        memcpy (to, p, 4);
        if (!find_subject (self, buffer, key, state, g_array_index (edge, guint32, at), subject))
            continue;
        cover = mix_cover (p, subject, key, &residual);
        /* nearly pure: the subject's own shading */
        if (cover > PURE_COVER)
            continue;
        for (k = 0; k < 3; k++)
            to[k] = (guint8) (subject[k] + 0.5);
        to[3] = (guint8) (p[3] * cover + 0.5);
    }
    for (at = 0; at < edge->len; at++)
        memcpy (buffer->pixels + (gsize) g_array_index (edge, guint32, at) * 4, cleaned + (gsize) at * 4, 4);
}

static void
remove_background (LrgAssetCleanup *self,
                   Buffer          *buffer,
                   const gdouble   *key)
{
    g_autoptr(GArray)  queue = NULL;
    g_autofree guint8 *state = NULL;
    gdouble            chroma;
    guint32            n = buffer->width * buffer->height;
    guint32            next;
    guint32            i;
    guint              at;
    guint              k;

    state = g_new0 (guint8, n);      /* PIXEL_KEPT */
    queue = g_array_new (FALSE, FALSE, sizeof (guint32));
    chroma = MAX (MAX (key[0], key[1]), key[2]) - MIN (MIN (key[0], key[1]), key[2]);
    if (chroma >= STRONG_KEY_CHROMA)
    {
        for (i = 0; i < n; i++)
            if (color_distance (buffer->pixels + (gsize) i * 4, key) <= self->tolerance)
                state[i] = PIXEL_REMOVED;
    }
    else
    {
        g_autofree guint32 *border = NULL;
        guint               n_border;

        border = border_pixels (buffer, &n_border);
        for (at = 0; at < n_border; at++)
        {
            if (state[border[at]] == PIXEL_KEPT &&
                color_distance (buffer->pixels + (gsize) border[at] * 4, key) <= self->tolerance)
            {
                state[border[at]] = PIXEL_REMOVED;
                g_array_append_val (queue, border[at]);
            }
        }
        for (at = 0; at < queue->len; at++)
        {
            FOR_NEIGHBOURS (buffer, g_array_index (queue, guint32, at), next, k, 4)
            {
                if (state[next] == PIXEL_KEPT &&
                    color_distance (buffer->pixels + (gsize) next * 4, key) <= self->tolerance)
                {
                    state[next] = PIXEL_REMOVED;
                    g_array_append_val (queue, next);
                }
            }
        }
    }

    if (self->softness > 0.0)
        clean_edges (self, buffer, key, state);
    for (i = 0; i < n; i++)
        if (state[i] == PIXEL_REMOVED)
            memset (buffer->pixels + (gsize) i * 4, 0, 4);
}

/* drops connected groups smaller than @smallest, except the largest */
static void
drop_islands (Buffer *buffer,
              guint   smallest)
{
    g_autoptr(GArray)  queue = NULL;
    g_autoptr(GArray)  starts = NULL;
    g_autofree guint8 *seen = NULL;
    guint32            n = buffer->width * buffer->height;
    guint32            next;
    guint32            i;
    guint              largest = 0;
    guint              largest_at = 0;
    guint              at;
    guint              end;
    guint              k;

    /* the groups one after another in @queue, their first entries in @starts */
    seen = g_new0 (guint8, n);
    queue = g_array_new (FALSE, FALSE, sizeof (guint32));
    starts = g_array_new (FALSE, FALSE, sizeof (guint));
    at = 0;
    for (i = 0; i < n; i++)
    {
        guint start = queue->len;

        if (seen[i] || buffer->pixels[(gsize) i * 4 + 3] == 0)
            continue;
        seen[i] = 1;
        g_array_append_val (starts, start);
        g_array_append_val (queue, i);
        for (; at < queue->len; at++)
        {
            FOR_NEIGHBOURS (buffer, g_array_index (queue, guint32, at), next, k, 8)
            {
                if (!seen[next] && buffer->pixels[(gsize) next * 4 + 3] != 0)
                {
                    seen[next] = 1;
                    g_array_append_val (queue, next);
                }
            }
        }
        if (queue->len - start > largest)
        {
            largest = queue->len - start;
            largest_at = start;
        }
    }

    for (k = 0; k < starts->len; k++)
    {
        guint start = g_array_index (starts, guint, k);

        end = k + 1 < starts->len ? g_array_index (starts, guint, k + 1) : queue->len;
        if (end - start >= smallest || start == largest_at)
            continue;
        for (at = start; at < end; at++)
            memset (buffer->pixels + (gsize) g_array_index (queue, guint32, at) * 4, 0, 4);
    }
}

/* ==========================================================================
 * Geometry
 * ========================================================================== */

/* Cuts a band off the far side and blends it into the near side, so that
 * the pixel after the last is the first again.  @vertical: along y. */
static void
blend_seam (Buffer   *buffer,
            gdouble   part,
            gboolean  vertical)
{
    Buffer out;
    guint  length = vertical ? buffer->height : buffer->width;
    guint  band;
    guint  kept;
    guint  x;
    guint  y;
    guint  c;

    band = CLAMP ((guint) (length * part + 0.5), 1, length / 2);
    if (length < 4)
        return;
    kept = length - band;
    buffer_init (&out, vertical ? buffer->width : kept, vertical ? kept : buffer->height);
    for (y = 0; y < out.height; y++)
    {
        for (x = 0; x < out.width; x++)
        {
            const guint8 *near_side = buffer->pixels + ((gsize) y * buffer->width + x) * 4;
            guint8       *to = out.pixels + ((gsize) y * out.width + x) * 4;
            guint         along = vertical ? y : x;

            if (along < band)
            {
                const guint8 *far_side = near_side + (gsize) kept * (vertical ? buffer->width : 1) * 4;
                gdouble       t = (along + 0.5) / band;

                t = t * t * (3.0 - 2.0 * t);
                for (c = 0; c < 4; c++)
                    to[c] = (guint8) (far_side[c] * (1.0 - t) + near_side[c] * t + 0.5);
            }
            else
            {
                memcpy (to, near_side, 4);
            }
        }
    }
    buffer_replace (buffer, &out);
}

static gboolean
trim_transparent (Buffer *buffer)
{
    Buffer out;
    guint  left = buffer->width;
    guint  right = 0;
    guint  top = buffer->height;
    guint  bottom = 0;
    guint  x;
    guint  y;

    for (y = 0; y < buffer->height; y++)
    {
        for (x = 0; x < buffer->width; x++)
        {
            /* fainter pixels are leftovers, not an outline */
            if (buffer->pixels[((gsize) y * buffer->width + x) * 4 + 3] < 8)
                continue;
            left = MIN (left, x);
            right = MAX (right, x);
            top = MIN (top, y);
            bottom = y;
        }
    }
    if (left > right)
        return FALSE;
    buffer_init (&out, right - left + 1, bottom - top + 1);
    for (y = 0; y < out.height; y++)
        memcpy (out.pixels + (gsize) y * out.width * 4,
                buffer->pixels + ((gsize) (top + y) * buffer->width + left) * 4,
                (gsize) out.width * 4);
    buffer_replace (buffer, &out);
    return TRUE;
}

/* which source pixels a result pixel covers, along one axis: the first,
 * and how much of it and of the last count */
static void
source_span (guint    at,
             guint    from,
             guint    to,
             guint   *first,
             guint   *last,
             gdouble *first_weight,
             gdouble *last_weight)
{
    if (to >= from)
    {
        /* growing: the pixel under the middle */
        *first = *last = MIN ((guint) ((at + 0.5) * from / to), from - 1);
        *first_weight = *last_weight = 1.0;
    }
    else
    {
        gdouble begin = (gdouble) at * from / to;
        gdouble end = (gdouble) (at + 1) * from / to;

        *first = (guint) begin;
        *last = MIN ((guint) ceil (end), from) - 1;
        *first_weight = *first + 1 - begin;
        *last_weight = end - *last;
        if (*first >= *last)
        {
            *last = *first;
            *first_weight = *last_weight = 1.0;
        }
    }
}

/* the whole of @buffer drawn @width x @height large at @left, @top of @out */
static void
draw_scaled (const Buffer *buffer,
             Buffer       *out,
             guint         left,
             guint         top,
             guint         width,
             guint         height)
{
    guint x;
    guint y;
    guint sx;
    guint sy;
    guint c;

    for (y = 0; y < height; y++)
    {
        gdouble y_first;
        gdouble y_last;
        guint   y0;
        guint   y1;

        source_span (y, buffer->height, height, &y0, &y1, &y_first, &y_last);
        for (x = 0; x < width; x++)
        {
            guint8 *to = out->pixels + ((gsize) (top + y) * out->width + left + x) * 4;
            gdouble sum[4] = { 0.0, 0.0, 0.0, 0.0 };
            gdouble total = 0.0;
            gdouble x_first;
            gdouble x_last;
            guint   x0;
            guint   x1;

            source_span (x, buffer->width, width, &x0, &x1, &x_first, &x_last);
            for (sy = y0; sy <= y1; sy++)
            {
                const guint8 *from = buffer->pixels + ((gsize) sy * buffer->width + x0) * 4;
                gdouble       wy = sy == y0 ? y_first : sy == y1 ? y_last : 1.0;

                for (sx = x0; sx <= x1; sx++, from += 4)
                {
                    gdouble weight = wy * (sx == x0 ? x_first : sx == x1 ? x_last : 1.0);

                    for (c = 0; c < 3; c++)
                        sum[c] += weight * from[3] * from[c];
                    sum[3] += weight * from[3];
                    total += weight;
                }
            }
            if (sum[3] <= 0.0)
                continue;
            for (c = 0; c < 3; c++)
                to[c] = (guint8) (sum[c] / sum[3] + 0.5);
            to[3] = (guint8) (sum[3] / total + 0.5);
        }
    }
}

static void
scale_to (LrgAssetCleanup *self,
          Buffer          *buffer,
          guint            width,
          guint            height)
{
    Buffer  out;
    guint   pad = self->trim ? self->padding : 0;
    guint   w;
    guint   h;
    gdouble scale;

    if (width == 0 && height == 0)
    {
        width = buffer->width + 2 * pad;
        height = buffer->height + 2 * pad;
    }
    else if (width == buffer->width && height == buffer->height && (pad == 0 || self->post != NULL))
        return;      /* a post-process step that made the size made the margin */
    if (width != 0 && width <= 2 * pad)
        pad = 0;
    if (height != 0 && height <= 2 * pad)
        pad = 0;
    if (width == 0)
        width = 2 * pad + MAX (1, (guint) ((gdouble) (height - 2 * pad) * buffer->width / buffer->height + 0.5));
    else if (height == 0)
        height = 2 * pad + MAX (1, (guint) ((gdouble) (width - 2 * pad) * buffer->height / buffer->width + 0.5));
    width = MIN (width, MAX_SIZE);
    height = MIN (height, MAX_SIZE);

    w = width - 2 * pad;
    h = height - 2 * pad;
    if (self->trim)
    {
        scale = MIN ((gdouble) w / buffer->width, (gdouble) h / buffer->height);
        /* pixels of one size, or it is no pixel art */
        if (self->pixel_art && scale >= 1.0)
            scale = floor (scale);
        w = CLAMP ((guint) (buffer->width * scale + 0.5), 1, w);
        h = CLAMP ((guint) (buffer->height * scale + 0.5), 1, h);
    }
    buffer_init (&out, width, height);
    draw_scaled (buffer, &out, (width - w) / 2, (height - h) / 2, w, h);
    buffer_replace (buffer, &out);
}

/* ==========================================================================
 * All steps
 * ========================================================================== */

/* one pixel per art pixel, few colours; no larger than @width x @height
 * (0: any) leaves room for */
static gboolean
make_pixel_art (LrgAssetCleanup  *self,
                Buffer           *buffer,
                guint             width,
                guint             height,
                GError          **error)
{
    g_autoptr(GrlImage)     image = buffer_to_image (buffer);
    g_autoptr(GrlImage)     art = NULL;
    g_autoptr(LrgPixelGrid) grid = lrg_pixel_detect_grid (image, 256);
    gboolean                found = grid != NULL;
    const guint             pad = self->trim ? self->padding : 0;
    gdouble                 size = 1.0;
    Buffer                  made;

    if (width > 2 * pad)
        width -= 2 * pad;
    if (height > 2 * pad)
        height -= 2 * pad;
    if ((width != 0 && (guint) (found ? grid->columns : (gint) buffer->width) > width) ||
        (height != 0 && (guint) (found ? grid->rows : (gint) buffer->height) > height))
    {
        /* no grid, or one too fine for the size asked for */
        if (width != 0)
            size = MAX (size, (gdouble) buffer->width / width);
        if (height != 0)
            size = MAX (size, (gdouble) buffer->height / height);
        g_clear_pointer (&grid, lrg_pixel_grid_free);
        grid = lrg_pixel_grid_new (size, 0.0, 0.0, (gint) buffer->width, (gint) buffer->height);
        found = FALSE;
    }
    if (grid != NULL)
        art = lrg_pixel_snap_to_grid (image, grid, LRG_PIXEL_VOTE_MAJORITY, found);
    else
        art = g_steal_pointer (&image);
    if (art != NULL)
        _lrg_pixel_clean (art, self->pixel_colors, self->palette,
                          LRG_PIXEL_CLEANUP_ALPHA | LRG_PIXEL_CLEANUP_ORPHANS | LRG_PIXEL_CLEANUP_JAGGIES);
    if (art == NULL || !buffer_from_image (&made, art))
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_DATA, "the image gave no pixel art");
        return FALSE;
    }
    buffer_replace (buffer, &made);
    /* thin edges may have lost the vote */
    if (self->trim && !trim_transparent (buffer))
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_DATA, "nothing is left of the image as pixel art");
        return FALSE;
    }
    return TRUE;
}

/* hands the image to the post-process function and takes back its result */
static gboolean
run_post_process (LrgAssetCleanup  *self,
                  Buffer           *buffer,
                  GError          **error)
{
    g_autoptr(GrlImage) image = NULL;
    g_autoptr(GrlImage) result = NULL;
    g_autoptr(GError)   local = NULL;
    Buffer              processed;

    image = buffer_to_image (buffer);
    result = self->post->func (image, self->post->data, &local);
    if (result == NULL || !buffer_from_image (&processed, result))
    {
        if (local != NULL)
            g_propagate_error (error, g_steal_pointer (&local));
        else
            g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                                 LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                                 "the post-process step gave no image");
        return FALSE;
    }
    buffer_replace (buffer, &processed);
    return TRUE;
}

GrlImage *
lrg_asset_cleanup_apply (LrgAssetCleanup  *self,
                         GrlImage         *image,
                         guint             width,
                         guint             height,
                         GError          **error)
{
    Buffer    buffer = { 0, 0, NULL };
    GrlImage *result = NULL;
    gdouble   key[3];
    gsize     i;

    g_return_val_if_fail (LRG_IS_ASSET_CLEANUP (self), NULL);
    g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);
    g_return_val_if_fail (width <= MAX_SIZE && height <= MAX_SIZE, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (!buffer_from_image (&buffer, image))
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_DATA, "the image has no pixels");
        return NULL;
    }

    if (self->key_mode == LRG_ASSET_KEY_MODE_COLOR)
    {
        key[0] = (self->key_color >> 16) & 0xff;
        key[1] = (self->key_color >> 8) & 0xff;
        key[2] = self->key_color & 0xff;
        remove_background (self, &buffer, key);
    }
    else if (self->key_mode == LRG_ASSET_KEY_MODE_AUTO && !has_transparency (&buffer) &&
             find_background (&buffer, self->tolerance, key))
    {
        remove_background (self, &buffer, key);
    }
    if (self->min_island > 1)
        drop_islands (&buffer, self->min_island);
    if (self->seamless)
    {
        blend_seam (&buffer, self->seam_width, FALSE);
        blend_seam (&buffer, self->seam_width, TRUE);
    }
    if (self->trim && !trim_transparent (&buffer))
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                             "nothing is left of the image without its background");
        goto out;
    }
    if (self->pixel_art && !make_pixel_art (self, &buffer, width, height, error))
        goto out;
    if (self->post != NULL && !run_post_process (self, &buffer, error))
        goto out;
    scale_to (self, &buffer, width, height);
    if (self->alpha_threshold > 0.0)
    {
        for (i = 0; i < (gsize) buffer.width * buffer.height; i++)
        {
            guint8 *p = buffer.pixels + i * 4;

            if (p[3] < self->alpha_threshold * 255.0)
                memset (p, 0, 4);
            else
                p[3] = 255;
        }
    }
    result = buffer_to_image (&buffer);

out:
    g_free (buffer.pixels);
    return result;
}
