/* lrg-pixelart-private.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-pixelart-private.h"

#include <math.h>

static const gfloat *
srgb_table (void)
{
	static gfloat table[256];
	static gsize ready = 0;

	if (g_once_init_enter (&ready))
	{
		guint i;

		for (i = 0; i < 256; i++)
		{
			gfloat c = (gfloat) i / 255.0f;

			table[i] = c <= 0.04045f ? c / 12.92f : powf ((c + 0.055f) / 1.055f, 2.4f);
		}
		g_once_init_leave (&ready, 1);
	}
	return table;
}

void
_lrg_oklab_from_rgb (const guint8 *rgb,
                     LrgOklab     *out)
{
	const gfloat *t = srgb_table ();
	gfloat r = t[rgb[0]];
	gfloat g = t[rgb[1]];
	gfloat b = t[rgb[2]];
	gfloat l = cbrtf (0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
	gfloat m = cbrtf (0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
	gfloat s = cbrtf (0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);

	out->l = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
	out->a = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
	out->b = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}

static gboolean
oklab_to_linear (gfloat  l_,
                 gfloat  a_,
                 gfloat  b_,
                 gfloat *rgb)
{
	gfloat l = l_ + 0.3963377774f * a_ + 0.2158037573f * b_;
	gfloat m = l_ - 0.1055613458f * a_ - 0.0638541728f * b_;
	gfloat s = l_ - 0.0894841775f * a_ - 1.2914855480f * b_;
	guint i;

	l = l * l * l;
	m = m * m * m;
	s = s * s * s;
	rgb[0] = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
	rgb[1] = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
	rgb[2] = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
	for (i = 0; i < 3; i++)
		if (rgb[i] < -0.0005f || rgb[i] > 1.0005f)
			return FALSE;
	return TRUE;
}

void
_lrg_oklab_to_rgb (const LrgOklab *lab,
                   guint8         *rgb)
{
	gfloat lin[3];
	gfloat l = CLAMP (lab->l, 0.0f, 1.0f);
	gfloat scale = 1.0f;
	guint i;

	/* keep lightness and hue; give up chroma until the colour fits */
	while (!oklab_to_linear (l, lab->a * scale, lab->b * scale, lin) && scale > 0.0f)
		scale = MAX (scale - 0.02f, 0.0f);
	for (i = 0; i < 3; i++)
	{
		gfloat c = CLAMP (lin[i], 0.0f, 1.0f);

		c = c <= 0.0031308f ? c * 12.92f : 1.055f * powf (c, 1.0f / 2.4f) - 0.055f;
		rgb[i] = (guint8) (CLAMP (c, 0.0f, 1.0f) * 255.0f + 0.5f);
	}
}

gfloat
_lrg_pixel_distance (const guint8 *a,
                     const guint8 *b)
{
	LrgOklab la;
	LrgOklab lb;
	gfloat alpha;
	gfloat da;

	if (_lrg_pixel_same (a, b))
		return 0.0f;
	da = ((gfloat) a[3] - (gfloat) b[3]) / 255.0f;
	alpha = (gfloat) MIN (a[3], b[3]) / 255.0f;
	_lrg_oklab_from_rgb (a, &la);
	_lrg_oklab_from_rgb (b, &lb);
	return sqrtf (_lrg_oklab_dist2 (&la, &lb) * alpha * alpha + da * da);
}

guint
_lrg_bayer_rank (guint log2,
                 gint  x,
                 gint  y)
{
	guint ux = (guint) x;
	guint uy = (guint) y;
	guint v = 0;
	guint i;

	for (i = 0; i < log2; i++)
	{
		guint bx = (ux >> i) & 1u;
		guint by = (uy >> i) & 1u;

		v = (v << 2) | ((bx ^ by) << 1) | by;
	}
	return v;
}

GrlImage *
_lrg_pixel_image_take (gint    width,
                       gint    height,
                       guint8 *rgba)
{
	GrlImage *image;

	image = grl_image_new_from_pixels (width, height, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                   rgba);
	g_free (rgba);
	return image;
}
