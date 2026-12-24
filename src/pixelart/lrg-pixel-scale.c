/* lrg-pixel-scale.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the published descriptions of the Scale2x/Scale3x and xBR
 * rules and of RotSprite; no code of other implementations is used.
 */

#include "config.h"
#include "lrg-pixel-scale.h"
#include "lrg-pixelart-private.h"

#include <math.h>

#define MAX_EDGE (32768)

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgPixelScaler, lrg_pixel_scaler,
	V (LRG_PIXEL_SCALER_NEAREST, "nearest")
	V (LRG_PIXEL_SCALER_SCALEX, "scalex")
	V (LRG_PIXEL_SCALER_XBR, "xbr")
	V (LRG_PIXEL_SCALER_XBR_SHARP, "xbr-sharp"))
#undef V

/* a pixel with the coordinates clamped to the image */
static const guint8 *
at (const guint8 *px,
    gint          w,
    gint          h,
    gint          x,
    gint          y)
{
	return px + ((gsize) CLAMP (y, 0, h - 1) * w + CLAMP (x, 0, w - 1)) * 4;
}

static guint8 *
scale_nearest (const guint8 *px,
               gint          w,
               gint          h,
               gint          f)
{
	guint8 *out = g_malloc ((gsize) w * f * h * f * 4);
	gint x;
	gint y;

	for (y = 0; y < h * f; y++)
		for (x = 0; x < w * f; x++)
			memcpy (out + ((gsize) y * w * f + x) * 4, px + ((gsize) (y / f) * w + x / f) * 4, 4);
	return out;
}

static guint8 *
scale2x (const guint8 *px,
         gint          w,
         gint          h)
{
	guint8 *out = g_malloc ((gsize) w * h * 16);
	gsize stride = (gsize) w * 8;
	gint x;
	gint y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			const guint8 *e = at (px, w, h, x, y);
			const guint8 *b = at (px, w, h, x, y - 1);
			const guint8 *d = at (px, w, h, x - 1, y);
			const guint8 *f = at (px, w, h, x + 1, y);
			const guint8 *g = at (px, w, h, x, y + 1);
			guint8 *o = out + (gsize) y * 2 * stride + (gsize) x * 8;
			gboolean edge = !_lrg_pixel_same (b, g) && !_lrg_pixel_same (d, f);

			memcpy (o, edge && _lrg_pixel_same (d, b) ? d : e, 4);
			memcpy (o + 4, edge && _lrg_pixel_same (b, f) ? f : e, 4);
			memcpy (o + stride, edge && _lrg_pixel_same (d, g) ? d : e, 4);
			memcpy (o + stride + 4, edge && _lrg_pixel_same (g, f) ? f : e, 4);
		}
	return out;
}

static guint8 *
scale3x (const guint8 *px,
         gint          w,
         gint          h)
{
	guint8 *out = g_malloc ((gsize) w * h * 36);
	gint x;
	gint y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			const guint8 *n[9];
			const guint8 *o[9];
			gint i;

			for (i = 0; i < 9; i++)
			{
				n[i] = at (px, w, h, x + i % 3 - 1, y + i / 3 - 1);
				o[i] = at (px, w, h, x, y);
			}
#define SAME(i, k) _lrg_pixel_same (n[i], n[k])
			if (!SAME (1, 7) && !SAME (3, 5))
			{
				if (SAME (3, 1))
					o[0] = n[3];
				if ((SAME (3, 1) && !SAME (4, 2)) || (SAME (1, 5) && !SAME (4, 0)))
					o[1] = n[1];
				if (SAME (1, 5))
					o[2] = n[5];
				if ((SAME (3, 1) && !SAME (4, 6)) || (SAME (3, 7) && !SAME (4, 0)))
					o[3] = n[3];
				if ((SAME (1, 5) && !SAME (4, 8)) || (SAME (7, 5) && !SAME (4, 2)))
					o[5] = n[5];
				if (SAME (3, 7))
					o[6] = n[3];
				if ((SAME (3, 7) && !SAME (4, 8)) || (SAME (7, 5) && !SAME (4, 6)))
					o[7] = n[7];
				if (SAME (7, 5))
					o[8] = n[5];
			}
#undef SAME
			for (i = 0; i < 9; i++)
				memcpy (out + (((gsize) y * 3 + i / 3) * w * 3 + (gsize) x * 3 + i % 3) * 4, o[i], 4);
		}
	return out;
}

/* moves P by ALPHA/256 towards Q, weighting colours by alpha */
static void
mix_pixel (guint8       *p,
           const guint8 *q,
           guint         alpha)
{
	guint wp = (256 - alpha) * p[3];
	guint wq = alpha * q[3];
	guint total = wp + wq;
	guint i;

	if (total > 0)
		for (i = 0; i < 3; i++)
			p[i] = (guint8) ((wp * p[i] + wq * q[i] + total / 2) / total);
	p[3] = (guint8) (((256 - alpha) * p[3] + alpha * q[3] + 128) >> 8);
}

/*
 * One doubling with the xBR rules.  For each corner of a pixel the 21
 * pixels around it say whether an edge runs diagonally past the corner: the
 * differences along the two diagonals are summed, and the smaller sum is
 * the direction of the edge.  The four corners are the same rule turned by
 * quarter turns.
 */
static guint8 *
xbr2x (const guint8 *px,
       gint          w,
       gint          h,
       gboolean      sharp)
{
	guint8 *out = scale_nearest (px, w, h, 2);
	g_autofree LrgOklab *labs = g_new (LrgOklab, (gsize) w * h);
	gint x;
	gint y;
	gsize i;

	for (i = 0; i < (gsize) w * h; i++)
		_lrg_oklab_from_rgb (px + i * 4, &labs[i]);

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			gint turn;

			for (turn = 0; turn < 4; turn++)
			{
				/* right and down of the turned frame */
				static const gint rx[4] = { 1, 0, -1, 0 };
				static const gint ry[4] = { 0, 1, 0, -1 };
				gint ux = rx[turn];
				gint uy = ry[turn];
				gint vx = -uy;
				gint vy = ux;
				const guint8 *q[5][5];
				gsize qi[5][5];
				gfloat e;
				gfloat k;
				gint a;
				gint b;
				gint corner_x;
				gint corner_y;
				gboolean edge;
				const guint8 *color;
				guint8 *o;

				/* q[row + 2][column + 2], the pixel itself at [2][2] */
				for (b = -2; b <= 2; b++)
					for (a = -2; a <= 2; a++)
					{
						q[b + 2][a + 2] = at (px, w, h, x + a * ux + b * vx, y + a * uy + b * vy);
						qi[b + 2][a + 2] = (gsize) (q[b + 2][a + 2] - px) / 4;
					}
#define P(r, c)          q[(r) + 2][(c) + 2]
#define SAME(a1, a2, b1, b2) _lrg_pixel_same (P (a1, a2), P (b1, b2))
#define DIST(a1, a2, b1, b2) \
	(SAME (a1, a2, b1, b2) ? 0.0f \
	 : sqrtf (_lrg_oklab_dist2 (&labs[qi[(a1) + 2][(a2) + 2]], &labs[qi[(b1) + 2][(b2) + 2]])) \
	   + (gfloat) ABS ((gint) P (a1, a2)[3] - (gint) P (b1, b2)[3]) / 255.0f)
				if (SAME (0, 0, 1, 0) || SAME (0, 0, 0, 1))
					continue;
				e = DIST (0, 0, -1, 1) + DIST (0, 0, 1, -1) + DIST (1, 1, 2, 0)
				    + DIST (1, 1, 0, 2) + 4.0f * DIST (1, 0, 0, 1);
				k = DIST (1, 0, 0, -1) + DIST (1, 0, 2, 1) + DIST (0, 1, 1, 2)
				    + DIST (0, 1, -1, 0) + 4.0f * DIST (0, 0, 1, 1);
				if (e >= k)
					continue;
				/* not the end of a line or a lone crossing */
				edge = (!SAME (0, 1, -1, 0) && !SAME (1, 0, 0, -1))
				       || (SAME (0, 0, 1, 1) && !SAME (0, 1, 1, 2) && !SAME (1, 0, 2, 1))
				       || SAME (0, 0, 1, -1) || SAME (0, 0, -1, 1);
				if (!edge)
					continue;
				color = DIST (0, 0, 0, 1) <= DIST (0, 0, 1, 0) ? P (0, 1) : P (1, 0);
				/* the output pixel in the turned lower right corner */
				corner_x = (ux + vx) > 0 ? 1 : 0;
				corner_y = (uy + vy) > 0 ? 1 : 0;
				o = out + (((gsize) y * 2 + corner_y) * w * 2 + (gsize) x * 2 + corner_x) * 4;
				if (sharp)
					memcpy (o, color, 4);
				else
				{
					gfloat shallow = DIST (0, 1, 1, -1);
					gfloat steep = DIST (1, 0, -1, 1);
					gboolean left = shallow * 2.0f <= steep && !SAME (0, 0, 1, -1)
					                && !SAME (0, -1, 1, -1);
					gboolean up = shallow >= steep * 2.0f && !SAME (0, 0, -1, 1)
					              && !SAME (-1, 0, -1, 1);

					mix_pixel (o, color, left && up ? 224 : (left || up ? 192 : 128));
					/* a flat or steep edge also covers part of the next pixel */
					if (left)
						mix_pixel (o - ux * 4 - (gssize) uy * w * 8, color, 64);
					if (up)
						mix_pixel (o - vx * 4 - (gssize) vy * w * 8, color, 64);
				}
#undef P
#undef SAME
#undef DIST
			}
		}
	return out;
}

GrlImage *
lrg_pixel_scale (GrlImage       *image,
                 LrgPixelScaler  scaler,
                 guint           factor)
{
	const guint8 *px;
	guint8 *now;
	gint w;
	gint h;

	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);

	px = grl_image_get_pixels (image, NULL);
	w = grl_image_get_width (image);
	h = grl_image_get_height (image);
	if (px == NULL || factor < 1 || factor > 32
	    || (gint64) w * factor > MAX_EDGE || (gint64) h * factor > MAX_EDGE
	    || (gint64) w * h * factor * factor > LRG_PIXEL_MAX_AREA)
		return NULL;
	if (scaler == LRG_PIXEL_SCALER_NEAREST)
		return _lrg_pixel_image_take (w * (gint) factor, h * (gint) factor,
		                              scale_nearest (px, w, h, (gint) factor));
	if (scaler == LRG_PIXEL_SCALER_SCALEX)
	{
		if (factor != 2 && factor != 3 && factor != 4 && factor != 6 && factor != 8 && factor != 9)
			return NULL;
	}
	else if (factor != 2 && factor != 4 && factor != 8)
		return NULL;

	now = g_memdup2 (px, (gsize) w * h * 4);
	while (factor > 1)
	{
		gint f = factor % 2 == 0 ? 2 : 3;
		guint8 *next;

		if (scaler != LRG_PIXEL_SCALER_SCALEX)
			next = xbr2x (now, w, h, scaler == LRG_PIXEL_SCALER_XBR_SHARP);
		else
			next = f == 2 ? scale2x (now, w, h) : scale3x (now, w, h);
		g_free (now);
		now = next;
		w *= f;
		h *= f;
		factor /= (guint) f;
	}
	return _lrg_pixel_image_take (w, h, now);
}

GrlImage *
lrg_pixel_rotate (GrlImage *image,
                  gdouble   degrees,
                  gboolean  expand)
{
	g_autofree guint8 *big = NULL;
	const guint8 *px;
	guint8 *out;
	gdouble c;
	gdouble s;
	gint quarter;
	gint scale = 1;
	gint passes;
	gint w;
	gint h;
	gint ow;
	gint oh;
	gint x;
	gint y;

	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);
	g_return_val_if_fail (isfinite (degrees), NULL);

	px = grl_image_get_pixels (image, NULL);
	g_return_val_if_fail (px != NULL, NULL);
	w = grl_image_get_width (image);
	h = grl_image_get_height (image);
	degrees = fmod (degrees, 360.0);
	if (degrees < 0.0)
		degrees += 360.0;
	quarter = fabs (degrees / 90.0 - floor (degrees / 90.0 + 0.5)) < 1e-9
	          ? (gint) floor (degrees / 90.0 + 0.5) % 4 : -1;
	c = cos (degrees * G_PI / 180.0);
	s = sin (degrees * G_PI / 180.0);
	if (quarter >= 0)
	{
		static const gint cosines[4] = { 1, 0, -1, 0 };

		c = cosines[quarter];
		s = cosines[(quarter + 3) % 4];
	}
	ow = w;
	oh = h;
	if (expand)
	{
		ow = MAX ((gint) ceil (fabs (w * c) + fabs (h * s) - 1e-6), 1);
		oh = MAX ((gint) ceil (fabs (w * s) + fabs (h * c) - 1e-6), 1);
		/* the same parity keeps the centre on the same kind of spot */
		if (quarter < 0)
		{
			ow += (ow - w) & 1;
			oh += (oh - h) & 1;
		}
	}
	passes = quarter >= 0 || (gsize) w * h > 2048u * 2048u ? 0
	         : ((gsize) w * h > 512u * 512u ? 2 : 3);
	big = g_memdup2 (px, (gsize) w * h * 4);
	for (; passes > 0; passes--)
	{
		guint8 *next = scale2x (big, w * scale, h * scale);

		g_free (big);
		big = next;
		scale *= 2;
	}
	out = g_malloc0 ((gsize) ow * oh * 4);
	for (y = 0; y < oh; y++)
		for (x = 0; x < ow; x++)
		{
			gdouble dx = x + 0.5 - ow * 0.5;
			gdouble dy = y + 0.5 - oh * 0.5;
			gint sx = (gint) floor ((dx * c + dy * s + w * 0.5) * scale + 1e-9);
			gint sy = (gint) floor ((dy * c - dx * s + h * 0.5) * scale + 1e-9);

			if (sx >= 0 && sy >= 0 && sx < w * scale && sy < h * scale)
				memcpy (out + ((gsize) y * ow + x) * 4,
				        big + ((gsize) sy * w * scale + sx) * 4, 4);
		}
	return _lrg_pixel_image_take (ow, oh, out);
}
