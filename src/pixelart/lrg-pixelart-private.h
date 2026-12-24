/* lrg-pixelart-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Helpers shared by the pixel art module: OKLab conversion, a perceptual
 * pixel distance, ordered dither matrices and direct pixel access.
 */

#pragma once

#include <glib-object.h>
#include <graylib.h>
#include <string.h>

#include "lrg-palette.h"
#include "lrg-pixel-cleanup.h"
#include "lrg-pixel-selection.h"

G_BEGIN_DECLS

typedef struct
{
	gfloat l;
	gfloat a;
	gfloat b;
} LrgOklab;

/* the largest image made here: a gigabyte, within raylib's int sizes */
#define LRG_PIXEL_MAX_AREA (G_GINT64_CONSTANT (268435456))

/* sRGB bytes to OKLab and back (out of gamut colours lose chroma) */
G_GNUC_INTERNAL
void _lrg_oklab_from_rgb (const guint8 *rgb,
                          LrgOklab     *out);
G_GNUC_INTERNAL
void _lrg_oklab_to_rgb (const LrgOklab *lab,
                        guint8         *rgb);

/* 0 for equal pixels, about 1 between black and white or opaque and clear;
 * the colour of fully transparent pixels does not count */
G_GNUC_INTERNAL
gfloat _lrg_pixel_distance (const guint8 *a,
                            const guint8 *b);

/* The rank of (x, y) in a Bayer matrix of edge 1 << log2 */
G_GNUC_INTERNAL
guint _lrg_bayer_rank (guint log2,
                       gint  x,
                       gint  y);

/* A new image from tightly packed RGBA8 rows, taking the buffer */
G_GNUC_INTERNAL
GrlImage *_lrg_pixel_image_take (gint    width,
                                 gint    height,
                                 guint8 *rgba);

static inline guint32
_lrg_pixel_get (const guint8 *p)
{
	guint32 v;

	memcpy (&v, p, 4);
	return v;
}

static inline void
_lrg_pixel_put (guint8  *p,
                guint32  v)
{
	memcpy (p, &v, 4);
}

/* equal pixels; all fully transparent pixels are the same */
static inline gboolean
_lrg_pixel_same (const guint8 *a,
                 const guint8 *b)
{
	return _lrg_pixel_get (a) == _lrg_pixel_get (b) || (a[3] == 0 && b[3] == 0);
}

static inline gfloat
_lrg_oklab_dist2 (const LrgOklab *a,
                  const LrgOklab *b)
{
	gfloat dl = a->l - b->l;
	gfloat da = a->a - b->a;
	gfloat db = a->b - b->b;

	return dl * dl + da * da + db * db;
}

static inline gint
_lrg_pixel_wrap (gint v,
                 gint n)
{
	v %= n;
	return v < 0 ? v + n : v;
}


/* Registers an enum type once: ENUM_TYPE (LrgFoo, lrg_foo, V (A, "a") V (B, "b")) */
#define LRG_PIXELART_ENUM_VALUE(value, nick) { value, #value, nick },
#define LRG_PIXELART_DEFINE_ENUM(Name, name, VALUES)                             \
GType                                                                            \
name##_get_type (void)                                                           \
{                                                                                \
	static gsize type_id = 0;                                                    \
                                                                                 \
	if (g_once_init_enter (&type_id))                                            \
	{                                                                            \
		static const GEnumValue values[] = { VALUES { 0, NULL, NULL } };         \
		GType id = g_enum_register_static (g_intern_static_string (#Name), values); \
                                                                                 \
		g_once_init_leave (&type_id, id);                                        \
	}                                                                            \
	return (GType) type_id;                                                      \
}

#define LRG_PIXELART_DEFINE_FLAGS(Name, name, VALUES)                            \
GType                                                                            \
name##_get_type (void)                                                           \
{                                                                                \
	static gsize type_id = 0;                                                    \
                                                                                 \
	if (g_once_init_enter (&type_id))                                            \
	{                                                                            \
		static const GFlagsValue values[] = { VALUES { 0, NULL, NULL } };        \
		GType id = g_flags_register_static (g_intern_static_string (#Name), values); \
                                                                                 \
		g_once_init_leave (&type_id, id);                                        \
	}                                                                            \
	return (GType) type_id;                                                      \
}

/* A selection that was moved off the canvas holds no pixel, but is not the
 * same as none: what works on the selected pixels then has none to work on.
 * Any other change of the selection ends that. */
G_GNUC_INTERNAL
gboolean _lrg_pixel_selection_is_gone (const LrgPixelSelection *self);
G_GNUC_INTERNAL
void     _lrg_pixel_selection_set_gone (LrgPixelSelection *self);

/* What lrg_pixel_cleanup() does to an image whose pixels are art pixels
 * already, in place.  @given, when there is one, is the palette. */
G_GNUC_INTERNAL
void _lrg_pixel_clean (GrlImage             *out,
                       guint                 max_colors,
                       LrgPalette           *given,
                       LrgPixelCleanupFlags  flags);

G_END_DECLS
