/* lrg-pixel-painter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every tool plots canvas pixels into one "operation": a snapshot of the
 * layer, a hit count per pixel and the ink.  The ink always works from the
 * snapshot, so a pixel changes once however often it is hit, and a plotted
 * pixel can be taken back (pixel-perfect strokes).
 */

#include "config.h"
#include "lrg-pixel-painter.h"
#include "lrg-pixel-scale.h"
#include "lrg-pixelart-private.h"

#include <math.h>
#include <stdlib.h>

struct _LrgPixelPainter
{
	GObject             parent_instance;

	LrgImageDocument   *document;
	LrgPixelSelection  *selection;
	gboolean            restricted;    /* the selection holds a pixel */

	GrlColor            color;
	LrgPixelInk         ink;
	LrgPalette         *ramp;
	gint                shade_steps;
	LrgPixelBrushShape  brush_shape;
	gint                brush_size;
	gboolean            pixel_perfect;
	LrgPixelMirror      mirror;
	gboolean            mirror_centered;
	gint                mirror_x2;     /* axis positions times two */
	gint                mirror_y2;
	gboolean            tiled_x;
	gboolean            tiled_y;
	gboolean            auto_undo;

	/* the running operation */
	gboolean            active;
	LrgImageLayer      *layer;
	GrlImage           *image;         /* the layer's image at the start */
	guint8             *before;        /* the layer's pixels at the start */
	guint8             *pixels;        /* the layer's pixels now */
	guint16            *hits;
	gint                layer_w;
	gint                layer_h;
	gint                layer_x;
	gint                layer_y;
	gint                canvas_w;
	gint                canvas_h;

	/* the stroke's last two points */
	gint                last[2][2];
	guint               n_last;
};

G_DEFINE_TYPE (LrgPixelPainter, lrg_pixel_painter, G_TYPE_OBJECT)

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgPixelInk, lrg_pixel_ink,
	V (LRG_PIXEL_INK_REPLACE, "replace")
	V (LRG_PIXEL_INK_OVER, "over")
	V (LRG_PIXEL_INK_LOCK_ALPHA, "lock-alpha")
	V (LRG_PIXEL_INK_ERASE, "erase")
	V (LRG_PIXEL_INK_SHADE, "shade"))

LRG_PIXELART_DEFINE_ENUM (LrgPixelBrushShape, lrg_pixel_brush_shape,
	V (LRG_PIXEL_BRUSH_SQUARE, "square")
	V (LRG_PIXEL_BRUSH_CIRCLE, "circle"))

LRG_PIXELART_DEFINE_FLAGS (LrgPixelMirror, lrg_pixel_mirror,
	V (LRG_PIXEL_MIRROR_NONE, "none")
	V (LRG_PIXEL_MIRROR_HORIZONTAL, "horizontal")
	V (LRG_PIXEL_MIRROR_VERTICAL, "vertical")
	V (LRG_PIXEL_MIRROR_DIAGONAL, "diagonal"))

LRG_PIXELART_DEFINE_ENUM (LrgPixelGradient, lrg_pixel_gradient,
	V (LRG_PIXEL_GRADIENT_LINEAR, "linear")
	V (LRG_PIXEL_GRADIENT_RADIAL, "radial"))
#undef V

static void
lrg_pixel_painter_finalize (GObject *object)
{
	LrgPixelPainter *self = LRG_PIXEL_PAINTER (object);

	g_clear_object (&self->document);
	g_clear_object (&self->ramp);
	g_clear_object (&self->layer);
	g_clear_object (&self->image);
	g_clear_pointer (&self->selection, lrg_pixel_selection_free);
	g_clear_pointer (&self->before, g_free);
	g_clear_pointer (&self->hits, g_free);

	G_OBJECT_CLASS (lrg_pixel_painter_parent_class)->finalize (object);
}

static void
lrg_pixel_painter_class_init (LrgPixelPainterClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_pixel_painter_finalize;
}

static void
lrg_pixel_painter_init (LrgPixelPainter *self)
{
	self->color.a = 255;
	self->brush_size = 1;
	self->shade_steps = 1;
	self->mirror_centered = TRUE;
	self->auto_undo = TRUE;
}

LrgPixelPainter *
lrg_pixel_painter_new (LrgImageDocument *document)
{
	LrgPixelPainter *self;

	g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (document), NULL);

	self = g_object_new (LRG_TYPE_PIXEL_PAINTER, NULL);
	self->document = g_object_ref (document);
	return self;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

LrgImageDocument *
lrg_pixel_painter_get_document (LrgPixelPainter *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), NULL);
	return self->document;
}

void
lrg_pixel_painter_set_color (LrgPixelPainter *self,
                             const GrlColor  *color)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	g_return_if_fail (color != NULL);
	self->color = *color;
}

void
lrg_pixel_painter_get_color (LrgPixelPainter *self,
                             GrlColor        *out_color)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	g_return_if_fail (out_color != NULL);
	*out_color = self->color;
}

void
lrg_pixel_painter_set_ink (LrgPixelPainter *self,
                           LrgPixelInk      ink)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	self->ink = ink;
}

LrgPixelInk
lrg_pixel_painter_get_ink (LrgPixelPainter *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), LRG_PIXEL_INK_REPLACE);
	return self->ink;
}

void
lrg_pixel_painter_set_shading (LrgPixelPainter *self,
                               LrgPalette      *ramp,
                               gint             steps)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	g_return_if_fail (ramp == NULL || LRG_IS_PALETTE (ramp));
	g_set_object (&self->ramp, ramp);
	self->shade_steps = steps;
}

void
lrg_pixel_painter_set_brush (LrgPixelPainter    *self,
                             LrgPixelBrushShape  shape,
                             guint               size)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	self->brush_shape = shape;
	self->brush_size = (gint) CLAMP (size, 1, 256);
}

void
lrg_pixel_painter_set_pixel_perfect (LrgPixelPainter *self,
                                     gboolean         pixel_perfect)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	self->pixel_perfect = pixel_perfect != FALSE;
}

void
lrg_pixel_painter_set_mirror (LrgPixelPainter *self,
                              LrgPixelMirror   mirror)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	self->mirror = mirror;
}

void
lrg_pixel_painter_set_mirror_center (LrgPixelPainter *self,
                                     gfloat           x,
                                     gfloat           y)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	self->mirror_centered = FALSE;
	self->mirror_x2 = (gint) floorf (CLAMP (x, -65536.0f, 65536.0f) * 2.0f + 0.5f);
	self->mirror_y2 = (gint) floorf (CLAMP (y, -65536.0f, 65536.0f) * 2.0f + 0.5f);
}

void
lrg_pixel_painter_set_tiled (LrgPixelPainter *self,
                             gboolean         horizontal,
                             gboolean         vertical)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	self->tiled_x = horizontal != FALSE;
	self->tiled_y = vertical != FALSE;
}

void
lrg_pixel_painter_set_auto_undo (LrgPixelPainter *self,
                                 gboolean         auto_undo)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	self->auto_undo = auto_undo != FALSE;
}

LrgPixelSelection *
lrg_pixel_painter_get_selection (LrgPixelPainter *self)
{
	gint w;
	gint h;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), NULL);

	/* the document may have been resized */
	w = lrg_image_document_get_width (self->document);
	h = lrg_image_document_get_height (self->document);
	if (self->selection != NULL
	    && (lrg_pixel_selection_get_width (self->selection) != w
	        || lrg_pixel_selection_get_height (self->selection) != h))
		g_clear_pointer (&self->selection, lrg_pixel_selection_free);
	if (self->selection == NULL)
		self->selection = lrg_pixel_selection_new (w, h);
	return self->selection;
}

void
lrg_pixel_painter_set_selection (LrgPixelPainter         *self,
                                 const LrgPixelSelection *selection)
{
	LrgPixelSelection *copy;

	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));
	g_return_if_fail (selection == NULL
	                  || (lrg_pixel_selection_get_width (selection)
	                      == lrg_image_document_get_width (self->document)
	                      && lrg_pixel_selection_get_height (selection)
	                         == lrg_image_document_get_height (self->document)));

	/* SELECTION may be the painter's own */
	copy = selection != NULL ? lrg_pixel_selection_copy (selection) : NULL;
	g_clear_pointer (&self->selection, lrg_pixel_selection_free);
	self->selection = copy;
	if (copy == NULL)
		lrg_pixel_painter_get_selection (self);
}

/* ==========================================================================
 * Operations
 * ========================================================================== */

static gboolean
operation_begin_full (LrgPixelPainter *self,
                      gboolean         push_undo)
{
	LrgImageLayer *layer = lrg_image_document_get_active_layer (self->document);
	GrlImage *image;
	gsize n;

	if (self->active || layer == NULL || lrg_image_layer_get_locked (layer))
		return FALSE;
	image = lrg_image_layer_get_image (layer);
	if (image == NULL)
		return FALSE;
	if (push_undo)
		lrg_image_document_push_undo (self->document);
	self->pixels = grl_image_get_pixels (image, NULL);
	if (self->pixels == NULL)
		return FALSE;
	self->layer = g_object_ref (layer);
	self->image = g_object_ref (image);
	self->layer_w = grl_image_get_width (image);
	self->layer_h = grl_image_get_height (image);
	lrg_image_layer_get_offset (layer, &self->layer_x, &self->layer_y);
	self->canvas_w = lrg_image_document_get_width (self->document);
	self->canvas_h = lrg_image_document_get_height (self->document);
	n = (gsize) self->layer_w * self->layer_h;
	self->before = g_memdup2 (self->pixels, n * 4);
	self->hits = g_new0 (guint16, n);
	self->restricted = lrg_pixel_selection_get_bounds (lrg_pixel_painter_get_selection (self),
	                                                   NULL, NULL, NULL, NULL);
	if (self->mirror_centered)
	{
		self->mirror_x2 = self->canvas_w;
		self->mirror_y2 = self->canvas_h;
	}
	self->active = TRUE;
	return TRUE;
}

static gboolean
operation_begin (LrgPixelPainter *self)
{
	return operation_begin_full (self, self->auto_undo);
}

static void
operation_end (LrgPixelPainter *self)
{
	g_clear_pointer (&self->before, g_free);
	g_clear_pointer (&self->hits, g_free);
	g_clear_object (&self->layer);
	g_clear_object (&self->image);
	self->pixels = NULL;
	self->active = FALSE;
	self->n_last = 0;
	lrg_image_document_mark_dirty (self->document);
}

/* finds the layer pixel of a canvas position, or FALSE */
static gboolean
locate (LrgPixelPainter *self,
        gint             x,
        gint             y,
        gsize           *out)
{
	if (self->tiled_x)
		x = _lrg_pixel_wrap (x, self->canvas_w);
	if (self->tiled_y)
		y = _lrg_pixel_wrap (y, self->canvas_h);
	if (x < 0 || y < 0 || x >= self->canvas_w || y >= self->canvas_h)
		return FALSE;
	if (self->restricted && !lrg_pixel_selection_contains (self->selection, x, y))
		return FALSE;
	x -= self->layer_x;
	y -= self->layer_y;
	if (x < 0 || y < 0 || x >= self->layer_w || y >= self->layer_h)
		return FALSE;
	*out = (gsize) y * self->layer_w + x;
	return TRUE;
}

/* what INK makes of the pixel D, which it changes */
static void
apply_ink (LrgPixelPainter *self,
           LrgPixelInk      ink,
           const GrlColor  *color,
           guint8          *d)
{
	guint sa = color->a;

	switch (ink)
	{
	case LRG_PIXEL_INK_OVER:
	{
		guint back = d[3] * (255 - sa);
		guint total = sa * 255 + back;

		if (total == 0)
			break;
		d[0] = (guint8) ((color->r * sa * 255 + d[0] * back + total / 2) / total);
		d[1] = (guint8) ((color->g * sa * 255 + d[1] * back + total / 2) / total);
		d[2] = (guint8) ((color->b * sa * 255 + d[2] * back + total / 2) / total);
		d[3] = (guint8) ((total + 127) / 255);
		break;
	}
	case LRG_PIXEL_INK_LOCK_ALPHA:
		if (d[3] == 0)
			break;
		d[0] = (guint8) ((color->r * sa + d[0] * (255 - sa) + 127) / 255);
		d[1] = (guint8) ((color->g * sa + d[1] * (255 - sa) + 127) / 255);
		d[2] = (guint8) ((color->b * sa + d[2] * (255 - sa) + 127) / 255);
		break;
	case LRG_PIXEL_INK_ERASE:
		memset (d, 0, 4);
		break;
	case LRG_PIXEL_INK_SHADE:
		if (self->ramp != NULL)
		{
			GrlColor from;
			GrlColor to;

			memcpy (&from, d, 4);
			lrg_palette_step_color (self->ramp, &from, self->shade_steps, &to);
			memcpy (d, &to, 4);
		}
		break;
	case LRG_PIXEL_INK_REPLACE:
	default:
		memcpy (d, color, 4);
		break;
	}
}

static void
plot_one (LrgPixelPainter *self,
          gint             x,
          gint             y,
          gint             change)
{
	gsize i;
	guint8 *d;

	if (!locate (self, x, y, &i))
		return;
	d = self->pixels + i * 4;
	if (change > 0)
	{
		if (self->hits[i] == G_MAXUINT16)
			return;
		if (self->hits[i]++ == 0)
			apply_ink (self, self->ink, &self->color, d);
	}
	else if (self->hits[i] > 0 && --self->hits[i] == 0)
		memcpy (d, self->before + i * 4, 4);
}

/* the images of a pixel under the symmetry; returns how many */
static guint
mirror_images (LrgPixelPainter *self,
               gint             x,
               gint             y,
               gint             out[8][2])
{
	guint n = 1;
	guint i;

	out[0][0] = x;
	out[0][1] = y;
	if ((self->mirror & LRG_PIXEL_MIRROR_HORIZONTAL) != 0)
	{
		for (i = 0; i < n; i++)
		{
			out[n + i][0] = self->mirror_x2 - 1 - out[i][0];
			out[n + i][1] = out[i][1];
		}
		n *= 2;
	}
	if ((self->mirror & LRG_PIXEL_MIRROR_VERTICAL) != 0)
	{
		for (i = 0; i < n; i++)
		{
			out[n + i][0] = out[i][0];
			out[n + i][1] = self->mirror_y2 - 1 - out[i][1];
		}
		n *= 2;
	}
	if ((self->mirror & LRG_PIXEL_MIRROR_DIAGONAL) != 0)
	{
		gint shift = (self->mirror_x2 - self->mirror_y2) / 2;

		for (i = 0; i < n; i++)
		{
			out[n + i][0] = out[i][1] + shift;
			out[n + i][1] = out[i][0] - shift;
		}
		n *= 2;
	}
	return n;
}

static void
plot (LrgPixelPainter *self,
      gint             x,
      gint             y,
      gint             change)
{
	gint images[8][2];
	guint n = mirror_images (self, x, y, images);
	guint i;

	for (i = 0; i < n; i++)
		plot_one (self, images[i][0], images[i][1], change);
}

/* get_reach() as if the canvas was not tiled */
static void
get_window (LrgPixelPainter *self,
            gint             lo[2],
            gint             hi[2])
{
	const gint size[2] = { self->canvas_w, self->canvas_h };
	const gint center[2] = { self->mirror_x2, self->mirror_y2 };
	gboolean diagonal = (self->mirror & LRG_PIXEL_MIRROR_DIAGONAL) != 0;
	guint a;

	for (a = 0; a < 2; a++)
	{
		lo[a] = 0;
		hi[a] = size[a];
		if (diagonal)
		{
			gint shift = (self->mirror_x2 - self->mirror_y2) / 2 * (a == 0 ? 1 : -1);

			lo[a] = MIN (lo[a], shift);
			hi[a] = MAX (hi[a], size[1 - a] + shift);
		}
		if ((self->mirror & (a == 0 ? LRG_PIXEL_MIRROR_HORIZONTAL : LRG_PIXEL_MIRROR_VERTICAL)) != 0)
		{
			gint from = lo[a];

			lo[a] = MIN (lo[a], center[a] - hi[a]);
			hi[a] = MAX (hi[a], center[a] - from);
		}
	}
}

/*
 * The rectangle of positions that can show on the canvas, directly or by
 * symmetry: X from LO[0] up to HI[0], Y from LO[1] up to HI[1].  Shapes far
 * outside would otherwise take forever to draw nothing.
 */
static void
get_reach (LrgPixelPainter *self,
           gint             lo[2],
           gint             hi[2])
{
	const gboolean tiled[2] = { self->tiled_x, self->tiled_y };
	gboolean diagonal = (self->mirror & LRG_PIXEL_MIRROR_DIAGONAL) != 0;
	guint a;

	get_window (self, lo, hi);
	for (a = 0; a < 2; a++)
		if (tiled[a] || (diagonal && tiled[1 - a]))
		{
			lo[a] = G_MININT / 2;
			hi[a] = G_MAXINT / 2;
		}
}

/*
 * The parts of FROM up to TO along axis A that a filled block needs: two
 * ranges, either of which can be empty.  A tiled canvas repeats, so its first
 * period says it all.  With the diagonal symmetry columns are rows as well,
 * and what lands on an axis that is not tiled lies in its window.
 */
static void
get_ranges (LrgPixelPainter *self,
            guint            a,
            gint             from,
            gint             to,
            gint             out[2][2])
{
	const gint size[2] = { self->canvas_w, self->canvas_h };
	const gboolean tiled[2] = { self->tiled_x, self->tiled_y };
	gboolean diagonal = (self->mirror & LRG_PIXEL_MIRROR_DIAGONAL) != 0;
	gint period = MAX (tiled[a] ? size[a] : 0, diagonal && tiled[1 - a] ? size[1 - a] : 0);
	gint lo[2];
	gint hi[2];

	get_window (self, lo, hi);
	out[0][0] = from;
	out[0][1] = MIN (to, from + period);
	out[1][0] = MAX (out[0][1], lo[a]);
	out[1][1] = tiled[a] && (!diagonal || tiled[1 - a]) ? out[1][0] : MIN (to, hi[a]);
}

/* fills X up to X1 in the rows Y up to Y1, leaving out what cannot show */
static void
plot_block (LrgPixelPainter *self,
            gint             x,
            gint             y,
            gint             x1,
            gint             y1)
{
	gint columns[2][2];
	gint rows[2][2];
	guint r;
	guint c;
	gint i;

	get_ranges (self, 0, x, x1, columns);
	get_ranges (self, 1, y, y1, rows);
	for (r = 0; r < 2; r++)
		for (y = rows[r][0]; y < rows[r][1]; y++)
			for (c = 0; c < 2; c++)
				for (i = columns[c][0]; i < columns[c][1]; i++)
					plot (self, i, y, 1);
}

static void
stamp (LrgPixelPainter *self,
       gint             x,
       gint             y,
       gint             change)
{
	gint size = self->brush_size;
	gint half = size / 2;
	gint lo[2];
	gint hi[2];
	gint i;
	gint k;

	get_reach (self, lo, hi);
	if (x - half >= hi[0] || x - half + size <= lo[0]
	    || y - half >= hi[1] || y - half + size <= lo[1])
		return;
	if (size == 1)
	{
		plot (self, x, y, change);
		return;
	}
	for (k = 0; k < size; k++)
		for (i = 0; i < size; i++)
		{
			if (self->brush_shape == LRG_PIXEL_BRUSH_CIRCLE && size > 2)
			{
				/* doubled distances from the brush's centre */
				gint dx = 2 * i - (size - 1);
				gint dy = 2 * k - (size - 1);

				if (dx * dx + dy * dy > size * size - 2)
					continue;
			}
			plot (self, x - half + i, y - half + k, change);
		}
}

typedef void (*PointFunc) (LrgPixelPainter *self,
                           gint             x,
                           gint             y);

static void
stamp_down (LrgPixelPainter *self,
            gint             x,
            gint             y)
{
	stamp (self, x, y, 1);
}

/* a line's pixels, both ends included unless SKIP_FIRST */
static void
walk_line (LrgPixelPainter *self,
           gint             x0,
           gint             y0,
           gint             x1,
           gint             y1,
           gboolean         skip_first,
           PointFunc        func)
{
	gint dx = ABS (x1 - x0);
	gint dy = -ABS (y1 - y0);
	gint sx = x0 < x1 ? 1 : -1;
	gint sy = y0 < y1 ? 1 : -1;
	gint err = dx + dy;

	while (TRUE)
	{
		gint e2 = 2 * err;

		if (!skip_first)
			func (self, x0, y0);
		skip_first = FALSE;
		if (x0 == x1 && y0 == y1)
			break;
		if (e2 >= dy)
		{
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx)
		{
			err += dx;
			y0 += sy;
		}
	}
}

/* keeps far away points from taking forever or overflowing */
static gint
sane (gint v)
{
	return CLAMP (v, -65536, 65536);
}

/* ==========================================================================
 * Strokes
 * ========================================================================== */

static void
stroke_point (LrgPixelPainter *self,
              gint             x,
              gint             y)
{
	if (self->n_last > 0 && self->last[self->n_last - 1][0] == x
	    && self->last[self->n_last - 1][1] == y)
		return;
	stamp (self, x, y, 1);
	if (self->n_last == 2)
	{
		const gint *a = self->last[0];
		const gint *b = self->last[1];

		/* an L: the outer two touch diagonally, the corner is spare */
		if (self->pixel_perfect && ABS (a[0] - x) == 1 && ABS (a[1] - y) == 1
		    && ((b[0] == a[0] && b[1] == y) || (b[1] == a[1] && b[0] == x)))
			stamp (self, b[0], b[1], -1);
		else
		{
			self->last[0][0] = b[0];
			self->last[0][1] = b[1];
		}
		self->last[1][0] = x;
		self->last[1][1] = y;
		return;
	}
	self->last[self->n_last][0] = x;
	self->last[self->n_last][1] = y;
	self->n_last++;
}

gboolean
lrg_pixel_painter_stroke_begin (LrgPixelPainter *self,
                                gint             x,
                                gint             y)
{
	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);

	if (!operation_begin (self))
		return FALSE;
	stroke_point (self, sane (x), sane (y));
	lrg_image_document_mark_dirty (self->document);
	return TRUE;
}

void
lrg_pixel_painter_stroke_to (LrgPixelPainter *self,
                             gint             x,
                             gint             y)
{
	const gint *last;

	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));

	if (!self->active || self->n_last == 0)
		return;
	/* undo or a resize in the middle of a stroke replaces the pixels */
	if (lrg_image_layer_get_image (self->layer) != self->image
	    || grl_image_get_width (self->image) != self->layer_w
	    || grl_image_get_height (self->image) != self->layer_h)
	{
		operation_end (self);
		return;
	}
	self->pixels = grl_image_get_pixels (self->image, NULL);
	last = self->last[self->n_last - 1];
	walk_line (self, last[0], last[1], sane (x), sane (y), TRUE, stroke_point);
	lrg_image_document_mark_dirty (self->document);
}

void
lrg_pixel_painter_stroke_end (LrgPixelPainter *self)
{
	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));

	if (self->active)
		operation_end (self);
}

/* ==========================================================================
 * Shapes
 * ========================================================================== */

gboolean
lrg_pixel_painter_draw_line (LrgPixelPainter *self,
                             gint             x0,
                             gint             y0,
                             gint             x1,
                             gint             y1)
{
	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);

	if (!operation_begin (self))
		return FALSE;
	walk_line (self, sane (x0), sane (y0), sane (x1), sane (y1), FALSE, stamp_down);
	operation_end (self);
	return TRUE;
}

gboolean
lrg_pixel_painter_draw_rectangle (LrgPixelPainter *self,
                                  gint             x,
                                  gint             y,
                                  gint             width,
                                  gint             height,
                                  gboolean         filled)
{
	gint i;
	gint k;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);
	g_return_val_if_fail (width > 0 && height > 0, FALSE);

	x = sane (x);
	y = sane (y);
	width = MIN (width, 65536);
	height = MIN (height, 65536);
	if (!operation_begin (self))
		return FALSE;
	if (filled)
		plot_block (self, x, y, x + width, y + height);
	else
	{
		for (i = 0; i < width; i++)
		{
			stamp (self, x + i, y, 1);
			stamp (self, x + i, y + height - 1, 1);
		}
		for (k = 1; k < height - 1; k++)
		{
			stamp (self, x, y + k, 1);
			stamp (self, x + width - 1, y + k, 1);
		}
	}
	operation_end (self);
	return TRUE;
}

gboolean
lrg_pixel_painter_draw_ellipse (LrgPixelPainter *self,
                                gint             x,
                                gint             y,
                                gint             width,
                                gint             height,
                                gboolean         filled)
{
	g_autofree gint *inset = NULL;
	gint k;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);
	g_return_val_if_fail (width > 0 && height > 0, FALSE);

	x = sane (x);
	y = sane (y);
	width = MIN (width, 65536);
	height = MIN (height, 65536);
	if (!operation_begin (self))
		return FALSE;

	/* how many pixels each row is indented: a pixel belongs to the shape
	 * when its centre is inside the ellipse of the box */
	inset = g_new (gint, height);
	for (k = 0; k < height; k++)
	{
		gdouble dy = (2.0 * k + 1.0 - height) / height;
		gdouble half = sqrt (MAX (1.0 - dy * dy, 0.0)) * width * 0.5;
		gint in = (gint) ceil (width * 0.5 - half - 0.5);

		inset[k] = CLAMP (in, 0, (width - 1) / 2);
	}
	/* flat ellipses: the middle row still reaches both sides */
	for (k = 0; k < height; k++)
		if (k != height / 2)
			inset[k] -= inset[height / 2];
	inset[height / 2] = 0;
	for (k = 0; k < height; k++)
	{
		gint i;

		if (filled)
			plot_block (self, x + inset[k], y + k, x + width - inset[k], y + k + 1);
		else
		{
			/* the border runs up to where the row outside it begins */
			gint out = height;
			gint end;

			if (k > 0 && k < height - 1)
				out = MAX (inset[k - 1], inset[k + 1]);
			end = k == 0 || k == height - 1 ? (width - 1) / 2 : MAX (inset[k], out - 1);
			end = MIN (end, (width - 1) / 2);
			for (i = inset[k]; i <= end; i++)
			{
				stamp (self, x + i, y + k, 1);
				stamp (self, x + width - 1 - i, y + k, 1);
			}
		}
	}
	operation_end (self);
	return TRUE;
}

gboolean
lrg_pixel_painter_fill (LrgPixelPainter *self,
                        gint             x,
                        gint             y,
                        gfloat           tolerance,
                        gboolean         contiguous)
{
	g_autofree guint8 *area = NULL;
	g_autoptr(GArray) stack = NULL;
	gint seeds[8][2];
	guint n_seeds;
	guint i;
	gsize start;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);

	x = sane (x);
	y = sane (y);
	if (!operation_begin_full (self, FALSE))
		return FALSE;
	if (!locate (self, x, y, &start))
	{
		operation_end (self);
		return FALSE;
	}
	if (self->auto_undo)
		lrg_image_document_push_undo (self->document);
	area = g_malloc0 ((gsize) self->canvas_w * self->canvas_h);
	stack = g_array_new (FALSE, FALSE, sizeof (gint));
	n_seeds = mirror_images (self, x, y, seeds);
	for (i = 0; i < n_seeds; i++)
	{
		guint8 seed[4];
		gint cx;
		gint cy;

		if (!locate (self, seeds[i][0], seeds[i][1], &start))
			continue;
		memcpy (seed, self->before + start * 4, 4);
		if (!contiguous)
		{
			for (cy = 0; cy < self->canvas_h; cy++)
				for (cx = 0; cx < self->canvas_w; cx++)
					if (locate (self, cx, cy, &start)
					    && _lrg_pixel_distance (self->before + start * 4, seed) <= tolerance)
						area[(gsize) cy * self->canvas_w + cx] = 1;
			continue;
		}
		cx = self->tiled_x ? _lrg_pixel_wrap (seeds[i][0], self->canvas_w) : seeds[i][0];
		cy = self->tiled_y ? _lrg_pixel_wrap (seeds[i][1], self->canvas_h) : seeds[i][1];
		if (area[(gsize) cy * self->canvas_w + cx] != 0)
			continue;
		area[(gsize) cy * self->canvas_w + cx] = 1;
		g_array_append_val (stack, cx);
		g_array_append_val (stack, cy);
		while (stack->len > 0)
		{
			static const gint dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
			guint d;

			cx = g_array_index (stack, gint, stack->len - 2);
			cy = g_array_index (stack, gint, stack->len - 1);
			g_array_set_size (stack, stack->len - 2);
			for (d = 0; d < 4; d++)
			{
				gint nx = cx + dirs[d][0];
				gint ny = cy + dirs[d][1];

				if (!locate (self, nx, ny, &start))
					continue;
				nx = _lrg_pixel_wrap (nx, self->canvas_w);
				ny = _lrg_pixel_wrap (ny, self->canvas_h);
				if (area[(gsize) ny * self->canvas_w + nx] != 0
				    || _lrg_pixel_distance (self->before + start * 4, seed) > tolerance)
					continue;
				area[(gsize) ny * self->canvas_w + nx] = 1;
				g_array_append_val (stack, nx);
				g_array_append_val (stack, ny);
			}
		}
	}
	for (y = 0; y < self->canvas_h; y++)
		for (x = 0; x < self->canvas_w; x++)
			if (area[(gsize) y * self->canvas_w + x] != 0)
				plot_one (self, x, y, 1);
	operation_end (self);
	return TRUE;
}

gboolean
lrg_pixel_painter_draw_gradient (LrgPixelPainter  *self,
                                 LrgPixelGradient  kind,
                                 LrgPalette       *colors,
                                 gint              x0,
                                 gint              y0,
                                 gint              x1,
                                 gint              y1,
                                 LrgPixelDither    dither)
{
	g_autofree gdouble *errors = NULL;
	LrgPixelInk ink;
	gboolean diffuse;
	gdouble dx;
	gdouble dy;
	gdouble len2;
	guint log2 = 0;
	guint n;
	gint x;
	gint y;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);
	g_return_val_if_fail (LRG_IS_PALETTE (colors), FALSE);

	n = lrg_palette_get_n_colors (colors);
	if (n == 0 || !operation_begin (self))
		return FALSE;
	ink = self->ink == LRG_PIXEL_INK_ERASE || self->ink == LRG_PIXEL_INK_SHADE
	      ? LRG_PIXEL_INK_REPLACE : self->ink;
	dx = (gdouble) x1 - x0;
	dy = (gdouble) y1 - y0;
	len2 = MAX (dx * dx + dy * dy, 1e-9);
	if (dither >= LRG_PIXEL_DITHER_BAYER_2 && dither <= LRG_PIXEL_DITHER_BAYER_8)
		log2 = (guint) dither - LRG_PIXEL_DITHER_BAYER_2 + 1;
	diffuse = dither != LRG_PIXEL_DITHER_NONE && log2 == 0;
	errors = g_new0 (gdouble, ((gsize) self->canvas_w + 2) * 2);
	for (y = 0; y < self->canvas_h; y++)
	{
		gdouble *row = errors + (gsize) (y & 1) * (self->canvas_w + 2) + 1;
		gdouble *next = errors + (gsize) ((y + 1) & 1) * (self->canvas_w + 2) + 1;

		memset (next - 1, 0, ((gsize) self->canvas_w + 2) * sizeof (gdouble));
		for (x = 0; x < self->canvas_w && !_lrg_pixel_selection_is_gone (self->selection); x++)
		{
			gdouble px = (gdouble) x - x0;
			gdouble py = (gdouble) y - y0;
			gdouble t;
			gdouble pos;
			GrlColor color;
			gint index;
			gsize i;

			t = kind == LRG_PIXEL_GRADIENT_RADIAL ? sqrt ((px * px + py * py) / len2)
			                                      : (px * dx + py * dy) / len2;
			t = CLAMP (t, 0.0, 1.0);
			pos = t * (gdouble) (n - 1);
			if (log2 > 0)
			{
				gdouble threshold = (_lrg_bayer_rank (log2, x, y) + 0.5) / (1u << (2 * log2));

				index = (gint) floor (pos);
				if (pos - index > threshold)
					index++;
			}
			else if (diffuse)
			{
				gdouble want = pos + row[x];
				gdouble e;

				index = (gint) CLAMP (floor (want + 0.5), 0.0, (gdouble) (n - 1));
				e = (want - index) / 16.0;
				row[x + 1] += e * 7.0;
				next[x - 1] += e * 3.0;
				next[x] += e * 5.0;
				next[x + 1] += e;
			}
			else
				index = (gint) floor (t * n);
			index = CLAMP (index, 0, (gint) n - 1);
			if (locate (self, x, y, &i))
			{
				lrg_palette_get_color (colors, (guint) index, &color);
				apply_ink (self, ink, &color, self->pixels + i * 4);
			}
		}
	}
	operation_end (self);
	return TRUE;
}

/* ==========================================================================
 * Moving pixels
 * ========================================================================== */

/* The selected pixels in a buffer of their own */
typedef struct
{
	guint8 *pixels;
	guint8 *mask;       /* white where selected, clear elsewhere (RGBA) */
	gint    x;
	gint    y;
	gint    w;
	gint    h;
} Floating;

static void
floating_clear (Floating *f)
{
	g_clear_pointer (&f->pixels, g_free);
	g_clear_pointer (&f->mask, g_free);
}

/* lifts the selection (the canvas when it is empty) from the snapshot */
static void
floating_lift (LrgPixelPainter *self,
               Floating        *f,
               gboolean         erase)
{
	gint x;
	gint y;

	/* one clear pixel stands for a selection that lies off the canvas */
	if (_lrg_pixel_selection_is_gone (self->selection))
	{
		f->w = f->h = 1;
		f->pixels = g_malloc0 (4);
		f->mask = g_malloc0 (4);
		self->restricted = TRUE;
		return;
	}
	if (!lrg_pixel_selection_get_bounds (self->selection, &f->x, &f->y, &f->w, &f->h))
	{
		f->x = f->y = 0;
		f->w = self->canvas_w;
		f->h = self->canvas_h;
	}
	f->pixels = g_malloc0 ((gsize) f->w * f->h * 4);
	f->mask = g_malloc0 ((gsize) f->w * f->h * 4);
	for (y = 0; y < f->h; y++)
		for (x = 0; x < f->w; x++)
		{
			gsize to = ((gsize) y * f->w + x) * 4;
			gsize i;

			if (self->restricted
			    && !lrg_pixel_selection_contains (self->selection, f->x + x, f->y + y))
				continue;
			memset (f->mask + to, 255, 4);
			if (!locate (self, f->x + x, f->y + y, &i))
				continue;
			memcpy (f->pixels + to, self->before + i * 4, 4);
			if (erase)
				memset (self->pixels + i * 4, 0, 4);
		}
}

/* puts the pixels down at the floating position and selects them */
static void
floating_drop (LrgPixelPainter *self,
               const Floating  *f)
{
	gboolean select = self->restricted;
	gint x;
	gint y;

	self->restricted = FALSE;
	lrg_pixel_selection_clear (self->selection);
	for (y = 0; y < f->h; y++)
		for (x = 0; x < f->w; x++)
		{
			gsize from = ((gsize) y * f->w + x) * 4;
			gint cx = f->x + x;
			gint cy = f->y + y;
			gsize i;

			if (self->tiled_x)
				cx = _lrg_pixel_wrap (cx, self->canvas_w);
			if (self->tiled_y)
				cy = _lrg_pixel_wrap (cy, self->canvas_h);
			if (f->mask[from + 3] == 0 && f->pixels[from + 3] == 0)
				continue;
			if (select)
				lrg_pixel_selection_set_pixel (self->selection, cx, cy, TRUE);
			if (f->pixels[from + 3] != 0 && locate (self, cx, cy, &i))
				memcpy (self->pixels + i * 4, f->pixels + from, 4);
		}
	if (select && !lrg_pixel_selection_get_bounds (self->selection, NULL, NULL, NULL, NULL))
		_lrg_pixel_selection_set_gone (self->selection);
}

gboolean
lrg_pixel_painter_move_selection (LrgPixelPainter *self,
                                  gint             dx,
                                  gint             dy,
                                  gboolean         copy)
{
	Floating f = { NULL, NULL, 0, 0, 0, 0 };

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);

	if (!operation_begin (self))
		return FALSE;
	floating_lift (self, &f, !copy);
	f.x += sane (dx);
	f.y += sane (dy);
	floating_drop (self, &f);
	floating_clear (&f);
	operation_end (self);
	return TRUE;
}

static void
flip_buffer (guint8   *px,
             gint      w,
             gint      h,
             gboolean  horizontal)
{
	gint x;
	gint y;

	for (y = 0; y < (horizontal ? h : h / 2); y++)
		for (x = 0; x < (horizontal ? w / 2 : w); x++)
		{
			guint8 *a = px + ((gsize) y * w + x) * 4;
			guint8 *b = horizontal ? px + ((gsize) y * w + (w - 1 - x)) * 4
			                       : px + ((gsize) (h - 1 - y) * w + x) * 4;
			guint32 v = _lrg_pixel_get (a);

			_lrg_pixel_put (a, _lrg_pixel_get (b));
			_lrg_pixel_put (b, v);
		}
}

gboolean
lrg_pixel_painter_flip_selection (LrgPixelPainter *self,
                                  gboolean         horizontal)
{
	Floating f = { NULL, NULL, 0, 0, 0, 0 };

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);

	if (!operation_begin (self))
		return FALSE;
	floating_lift (self, &f, TRUE);
	flip_buffer (f.pixels, f.w, f.h, horizontal);
	flip_buffer (f.mask, f.w, f.h, horizontal);
	floating_drop (self, &f);
	floating_clear (&f);
	operation_end (self);
	return TRUE;
}

static guint8 *
rotate_buffer (guint8  *px,
               gint     w,
               gint     h,
               gdouble  degrees,
               gint    *out_w,
               gint    *out_h)
{
	g_autoptr(GrlImage) image = _lrg_pixel_image_take (w, h, px);
	g_autoptr(GrlImage) turned = lrg_pixel_rotate (image, degrees, TRUE);
	gsize size = 0;
	const guint8 *data = grl_image_get_pixels (turned, &size);

	*out_w = grl_image_get_width (turned);
	*out_h = grl_image_get_height (turned);
	return g_memdup2 (data, size);
}

gboolean
lrg_pixel_painter_rotate_selection (LrgPixelPainter *self,
                                    gdouble          degrees)
{
	Floating f = { NULL, NULL, 0, 0, 0, 0 };
	gint w;
	gint h;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);
	g_return_val_if_fail (isfinite (degrees), FALSE);

	if (!operation_begin (self))
		return FALSE;
	floating_lift (self, &f, TRUE);
	f.pixels = rotate_buffer (g_steal_pointer (&f.pixels), f.w, f.h, degrees, &w, &h);
	f.mask = rotate_buffer (g_steal_pointer (&f.mask), f.w, f.h, degrees, &w, &h);
	/* floor, so that turning back returns to the same place */
	f.x += (gint) floor ((f.w - w) / 2.0);
	f.y += (gint) floor ((f.h - h) / 2.0);
	f.w = w;
	f.h = h;
	floating_drop (self, &f);
	floating_clear (&f);
	operation_end (self);
	return TRUE;
}

gboolean
lrg_pixel_painter_delete_selection (LrgPixelPainter *self)
{
	Floating f = { NULL, NULL, 0, 0, 0, 0 };

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);

	if (!operation_begin (self))
		return FALSE;
	floating_lift (self, &f, TRUE);
	floating_clear (&f);
	operation_end (self);
	return TRUE;
}

GrlImage *
lrg_pixel_painter_copy_selection (LrgPixelPainter *self)
{
	LrgImageLayer *layer;
	GrlImage *image;
	LrgPixelSelection *selection;
	const guint8 *px;
	guint8 *out;
	gboolean restricted;
	gint bx = 0;
	gint by = 0;
	gint bw = 0;
	gint bh = 0;
	gint ox;
	gint oy;
	gint x;
	gint y;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), NULL);

	layer = lrg_image_document_get_active_layer (self->document);
	image = layer != NULL ? lrg_image_layer_get_image (layer) : NULL;
	px = image != NULL ? grl_image_get_pixels (image, NULL) : NULL;
	if (px == NULL)
		return NULL;
	selection = lrg_pixel_painter_get_selection (self);
	if (_lrg_pixel_selection_is_gone (selection))
		return NULL;
	restricted = lrg_pixel_selection_get_bounds (selection, &bx, &by, &bw, &bh);
	if (!restricted)
	{
		bw = lrg_image_document_get_width (self->document);
		bh = lrg_image_document_get_height (self->document);
	}
	lrg_image_layer_get_offset (layer, &ox, &oy);
	out = g_malloc0 ((gsize) bw * bh * 4);
	for (y = 0; y < bh; y++)
		for (x = 0; x < bw; x++)
		{
			gint lx = bx + x - ox;
			gint ly = by + y - oy;

			if ((restricted && !lrg_pixel_selection_contains (selection, bx + x, by + y))
			    || lx < 0 || ly < 0 || lx >= grl_image_get_width (image)
			    || ly >= grl_image_get_height (image))
				continue;
			memcpy (out + ((gsize) y * bw + x) * 4,
			        px + ((gsize) ly * grl_image_get_width (image) + lx) * 4, 4);
		}
	return _lrg_pixel_image_take (bw, bh, out);
}

gboolean
lrg_pixel_painter_paste (LrgPixelPainter *self,
                         GrlImage        *image,
                         gint             x,
                         gint             y)
{
	Floating f = { NULL, NULL, 0, 0, 0, 0 };
	const guint8 *px;
	gsize size = 0;

	g_return_val_if_fail (LRG_IS_PIXEL_PAINTER (self), FALSE);
	g_return_val_if_fail (GRL_IS_IMAGE (image), FALSE);

	px = grl_image_get_pixels (image, &size);
	if (px == NULL || !operation_begin (self))
		return FALSE;
	f.pixels = g_memdup2 (px, size);
	f.mask = g_malloc0 (size);
	f.x = sane (x);
	f.y = sane (y);
	f.w = grl_image_get_width (image);
	f.h = grl_image_get_height (image);
	self->restricted = TRUE;     /* so that the pixels end up selected */
	floating_drop (self, &f);
	floating_clear (&f);
	operation_end (self);
	return TRUE;
}

void
lrg_pixel_painter_select_wand (LrgPixelPainter       *self,
                               gint                   x,
                               gint                   y,
                               gfloat                 tolerance,
                               gboolean               contiguous,
                               LrgPixelSelectionMode  mode)
{
	g_autoptr(LrgPixelSelection) keep = NULL;
	g_autoptr(GrlImage) canvas = NULL;

	g_return_if_fail (LRG_IS_PIXEL_PAINTER (self));

	/* the layer as it lies on the canvas: copy with nothing selected */
	keep = lrg_pixel_selection_copy (lrg_pixel_painter_get_selection (self));
	lrg_pixel_selection_clear (self->selection);
	canvas = lrg_pixel_painter_copy_selection (self);
	lrg_pixel_selection_free (self->selection);
	self->selection = g_steal_pointer (&keep);
	if (canvas != NULL)
		lrg_pixel_selection_select_wand (self->selection, canvas, x, y, tolerance,
		                                 contiguous, mode);
}
