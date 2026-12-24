/* lrg-pixel-selection.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-pixel-selection.h"
#include "lrg-pixelart-private.h"

#include <stdlib.h>

struct _LrgPixelSelection
{
	gint     width;
	gint     height;
	guint8  *mask;        /* 0 or 1 per pixel */
	gboolean gone;       /* all of it was moved off the canvas */
};

G_DEFINE_BOXED_TYPE (LrgPixelSelection, lrg_pixel_selection,
                     lrg_pixel_selection_copy, lrg_pixel_selection_free)

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgPixelSelectionMode, lrg_pixel_selection_mode,
	V (LRG_PIXEL_SELECTION_REPLACE, "replace")
	V (LRG_PIXEL_SELECTION_ADD, "add")
	V (LRG_PIXEL_SELECTION_SUBTRACT, "subtract")
	V (LRG_PIXEL_SELECTION_INTERSECT, "intersect"))
#undef V

#define N_PIXELS(self) ((gsize) (self)->width * (gsize) (self)->height)

LrgPixelSelection *
lrg_pixel_selection_new (gint width,
                         gint height)
{
	LrgPixelSelection *self;

	g_return_val_if_fail (width > 0 && height > 0, NULL);

	self = g_new0 (LrgPixelSelection, 1);
	self->width = width;
	self->height = height;
	self->mask = g_malloc0 (N_PIXELS (self));
	return self;
}

LrgPixelSelection *
lrg_pixel_selection_copy (const LrgPixelSelection *self)
{
	LrgPixelSelection *copy;

	g_return_val_if_fail (self != NULL, NULL);

	copy = g_new0 (LrgPixelSelection, 1);
	copy->width = self->width;
	copy->height = self->height;
	copy->mask = g_memdup2 (self->mask, N_PIXELS (self));
	copy->gone = self->gone;
	return copy;
}

void
lrg_pixel_selection_free (LrgPixelSelection *self)
{
	if (self == NULL)
		return;
	g_free (self->mask);
	g_free (self);
}

gint
lrg_pixel_selection_get_width (const LrgPixelSelection *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->width;
}

gint
lrg_pixel_selection_get_height (const LrgPixelSelection *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->height;
}

guint
lrg_pixel_selection_get_n_pixels (const LrgPixelSelection *self)
{
	guint n = 0;
	gsize i;

	g_return_val_if_fail (self != NULL, 0);

	for (i = 0; i < N_PIXELS (self); i++)
		n += self->mask[i];
	return n;
}

gboolean
lrg_pixel_selection_contains (const LrgPixelSelection *self,
                              gint                     x,
                              gint                     y)
{
	g_return_val_if_fail (self != NULL, FALSE);

	return x >= 0 && y >= 0 && x < self->width && y < self->height
	       && self->mask[(gsize) y * self->width + x] != 0;
}

gboolean
lrg_pixel_selection_get_bounds (const LrgPixelSelection *self,
                                gint                    *x,
                                gint                    *y,
                                gint                    *width,
                                gint                    *height)
{
	gint x0 = G_MAXINT;
	gint y0 = G_MAXINT;
	gint x1 = -1;
	gint y1 = -1;
	gint px;
	gint py;

	g_return_val_if_fail (self != NULL, FALSE);

	for (py = 0; py < self->height; py++)
		for (px = 0; px < self->width; px++)
			if (self->mask[(gsize) py * self->width + px] != 0)
			{
				x0 = MIN (x0, px);
				x1 = MAX (x1, px);
				y0 = MIN (y0, py);
				y1 = MAX (y1, py);
			}
	if (x1 < 0)
		x0 = y0 = 0;
	if (x != NULL)
		*x = x0;
	if (y != NULL)
		*y = y0;
	if (width != NULL)
		*width = x1 < 0 ? 0 : x1 - x0 + 1;
	if (height != NULL)
		*height = y1 < 0 ? 0 : y1 - y0 + 1;
	return x1 >= 0;
}

gboolean
_lrg_pixel_selection_is_gone (const LrgPixelSelection *self)
{
	return self->gone;
}

void
_lrg_pixel_selection_set_gone (LrgPixelSelection *self)
{
	self->gone = TRUE;
}

void
lrg_pixel_selection_clear (LrgPixelSelection *self)
{
	g_return_if_fail (self != NULL);
	self->gone = FALSE;
	memset (self->mask, 0, N_PIXELS (self));
}

void
lrg_pixel_selection_select_all (LrgPixelSelection *self)
{
	g_return_if_fail (self != NULL);
	self->gone = FALSE;
	memset (self->mask, 1, N_PIXELS (self));
}

void
lrg_pixel_selection_invert (LrgPixelSelection *self)
{
	gsize i;

	g_return_if_fail (self != NULL);
	self->gone = FALSE;
	for (i = 0; i < N_PIXELS (self); i++)
		self->mask[i] ^= 1;
}

void
lrg_pixel_selection_set_pixel (LrgPixelSelection *self,
                               gint               x,
                               gint               y,
                               gboolean           selected)
{
	g_return_if_fail (self != NULL);
	self->gone = FALSE;
	if (x >= 0 && y >= 0 && x < self->width && y < self->height)
		self->mask[(gsize) y * self->width + x] = selected ? 1 : 0;
}

/* combines SHAPE (taken) with the selection */
static void
combine (LrgPixelSelection     *self,
         guint8                *shape,
         LrgPixelSelectionMode  mode)
{
	gsize i;

	self->gone = FALSE;
	if (mode == LRG_PIXEL_SELECTION_REPLACE)
	{
		g_free (self->mask);
		self->mask = shape;
		return;
	}
	for (i = 0; i < N_PIXELS (self); i++)
	{
		if (mode == LRG_PIXEL_SELECTION_ADD)
			self->mask[i] |= shape[i];
		else if (mode == LRG_PIXEL_SELECTION_SUBTRACT)
			self->mask[i] &= (guint8) (shape[i] ^ 1);
		else
			self->mask[i] &= shape[i];
	}
	g_free (shape);
}

void
lrg_pixel_selection_select_rectangle (LrgPixelSelection     *self,
                                      gint                   x,
                                      gint                   y,
                                      gint                   width,
                                      gint                   height,
                                      LrgPixelSelectionMode  mode)
{
	guint8 *shape;
	gint x0;
	gint x1;
	gint y0;
	gint y1;

	g_return_if_fail (self != NULL);

	shape = g_malloc0 (N_PIXELS (self));
	x0 = MAX (x, 0);
	y0 = MAX (y, 0);
	x1 = (gint) CLAMP ((gint64) x + width, 0, self->width);
	y1 = (gint) CLAMP ((gint64) y + height, 0, self->height);
	for (; y0 < y1; y0++)
		if (x1 > x0)
			memset (shape + (gsize) y0 * self->width + x0, 1, (gsize) (x1 - x0));
	combine (self, shape, mode);
}

static int
compare_doubles (const void *a,
                 const void *b)
{
	gdouble x = *(const gdouble *) a;
	gdouble y = *(const gdouble *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

void
lrg_pixel_selection_select_lasso (LrgPixelSelection     *self,
                                  const gint            *points,
                                  guint                  n_values,
                                  LrgPixelSelectionMode  mode)
{
	g_autofree gdouble *cross = NULL;
	guint8 *shape;
	guint n;
	guint i;
	gint y;

	g_return_if_fail (self != NULL);
	g_return_if_fail (points != NULL || n_values == 0);

	n = n_values / 2;
	shape = g_malloc0 (N_PIXELS (self));
	cross = g_new (gdouble, MAX (n, 1));

	/* the inside, even-odd, sampled in the pixel centres */
	for (y = 0; y < self->height && n >= 3; y++)
	{
		guint n_cross = 0;

		for (i = 0; i < n; i++)
		{
			const gint *a = points + i * 2;
			const gint *b = points + ((i + 1) % n) * 2;

			if ((a[1] <= y) == (b[1] <= y))
				continue;
			cross[n_cross++] = a[0] + ((gdouble) y - a[1]) * ((gdouble) b[0] - a[0])
			                          / ((gdouble) b[1] - a[1]);
		}
		qsort (cross, n_cross, sizeof (gdouble), compare_doubles);
		for (i = 0; i + 1 < n_cross; i += 2)
		{
			gint x = (gint) CLAMP (cross[i], 0.0, (gdouble) self->width);

			for (; x < self->width && (gdouble) x <= cross[i + 1]; x++)
				if ((gdouble) x >= cross[i])
					shape[(gsize) y * self->width + x] = 1;
		}
	}
	/* the line itself */
	for (i = 0; i < n; i++)
	{
		const gint *a = points + i * 2;
		const gint *b = points + ((i + 1) % n) * 2;
		gint64 dx = ABS ((gint64) b[0] - a[0]);
		gint64 dy = ABS ((gint64) b[1] - a[1]);
		gint64 steps = MAX (dx, dy);
		gint64 k;

		/* far outside points would only cost time */
		if (steps > 1 << 20)
			continue;
		for (k = 0; k <= steps; k++)
		{
			gdouble t = steps > 0 ? (gdouble) k / (gdouble) steps : 0.0;
			gdouble fx = (gdouble) a[0] + ((gdouble) b[0] - a[0]) * t + 0.5;
			gdouble fy = (gdouble) a[1] + ((gdouble) b[1] - a[1]) * t + 0.5;

			if (fx >= 0.0 && fy >= 0.0 && fx < (gdouble) self->width && fy < (gdouble) self->height)
				shape[(gsize) (gint) fy * self->width + (gint) fx] = 1;
		}
	}
	combine (self, shape, mode);
}

void
lrg_pixel_selection_select_wand (LrgPixelSelection     *self,
                                 GrlImage              *image,
                                 gint                   x,
                                 gint                   y,
                                 gfloat                 tolerance,
                                 gboolean               contiguous,
                                 LrgPixelSelectionMode  mode)
{
	const guint8 *px;
	guint8 *shape;
	guint8 seed[4];
	gint w;
	gint h;
	gint iw;

	g_return_if_fail (self != NULL);
	g_return_if_fail (GRL_IS_IMAGE (image));

	shape = g_malloc0 (N_PIXELS (self));
	px = grl_image_get_pixels (image, NULL);
	iw = grl_image_get_width (image);
	w = MIN (iw, self->width);
	h = MIN (grl_image_get_height (image), self->height);
	if (px != NULL && x >= 0 && y >= 0 && x < w && y < h)
	{
		g_autoptr(GArray) stack = NULL;

		memcpy (seed, px + ((gsize) y * iw + x) * 4, 4);
#define LIKE_SEED(cx, cy) \
	(_lrg_pixel_distance (px + ((gsize) (cy) * iw + (cx)) * 4, seed) <= tolerance)
		if (!contiguous)
		{
			for (y = 0; y < h; y++)
				for (x = 0; x < w; x++)
					shape[(gsize) y * self->width + x] = LIKE_SEED (x, y) ? 1 : 0;
		}
		else
		{
			stack = g_array_new (FALSE, FALSE, sizeof (gint));
			shape[(gsize) y * self->width + x] = 1;
			g_array_append_val (stack, x);
			g_array_append_val (stack, y);
			while (stack->len > 0)
			{
				static const gint dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				guint d;
				gint cx = g_array_index (stack, gint, stack->len - 2);
				gint cy = g_array_index (stack, gint, stack->len - 1);

				g_array_set_size (stack, stack->len - 2);
				for (d = 0; d < 4; d++)
				{
					gint nx = cx + dirs[d][0];
					gint ny = cy + dirs[d][1];

					if (nx < 0 || ny < 0 || nx >= w || ny >= h
					    || shape[(gsize) ny * self->width + nx] != 0 || !LIKE_SEED (nx, ny))
						continue;
					shape[(gsize) ny * self->width + nx] = 1;
					g_array_append_val (stack, nx);
					g_array_append_val (stack, ny);
				}
			}
		}
#undef LIKE_SEED
	}
	combine (self, shape, mode);
}

void
lrg_pixel_selection_select_opaque (LrgPixelSelection     *self,
                                   GrlImage              *image,
                                   LrgPixelSelectionMode  mode)
{
	const guint8 *px;
	guint8 *shape;
	gint iw;
	gint x;
	gint y;

	g_return_if_fail (self != NULL);
	g_return_if_fail (GRL_IS_IMAGE (image));

	shape = g_malloc0 (N_PIXELS (self));
	px = grl_image_get_pixels (image, NULL);
	iw = grl_image_get_width (image);
	for (y = 0; px != NULL && y < MIN (self->height, grl_image_get_height (image)); y++)
		for (x = 0; x < MIN (self->width, iw); x++)
			shape[(gsize) y * self->width + x] = px[((gsize) y * iw + x) * 4 + 3] != 0;
	combine (self, shape, mode);
}

void
lrg_pixel_selection_translate (LrgPixelSelection *self,
                               gint               dx,
                               gint               dy)
{
	guint8 *moved;
	gint x;
	gint y;

	g_return_if_fail (self != NULL);

	self->gone = self->gone || lrg_pixel_selection_get_bounds (self, NULL, NULL, NULL, NULL);
	moved = g_malloc0 (N_PIXELS (self));
	for (y = 0; y < self->height; y++)
		for (x = 0; x < self->width; x++)
			moved[(gsize) y * self->width + x] =
				lrg_pixel_selection_contains (self,
				                              (gint) CLAMP ((gint64) x - dx, -1, self->width),
				                              (gint) CLAMP ((gint64) y - dy, -1, self->height));
	g_free (self->mask);
	self->mask = moved;
	self->gone = self->gone && !lrg_pixel_selection_get_bounds (self, NULL, NULL, NULL, NULL);
}

void
lrg_pixel_selection_expand (LrgPixelSelection *self,
                            gint               pixels)
{
	guint8 on = pixels > 0 ? 1 : 0;
	gboolean changed = TRUE;
	gint most;
	gint rounds;

	g_return_if_fail (self != NULL);

	most = self->width + self->height;
	rounds = ABS (CLAMP (pixels, -most, most));
	for (; rounds > 0 && changed; rounds--)
	{
		guint8 *old = g_memdup2 (self->mask, N_PIXELS (self));
		gint x;
		gint y;

		changed = FALSE;
		for (y = 0; y < self->height; y++)
			for (x = 0; x < self->width; x++)
			{
				gsize i = (gsize) y * self->width + x;

				if (old[i] == on)
					continue;
				/* the canvas edge counts as selected when shrinking */
				if ((x > 0 && old[i - 1] == on)
				    || (x < self->width - 1 && old[i + 1] == on)
				    || (y > 0 && old[i - self->width] == on)
				    || (y < self->height - 1 && old[i + self->width] == on))
				{
					self->mask[i] = on;
					changed = TRUE;
				}
			}
		g_free (old);
	}
}
