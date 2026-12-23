/* lrg-path-tracer-denoise.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracer: the denoiser, an edge-avoiding a-trous wavelet filter
 * steered by variance (Dammertz 2010, Schied 2017).
 *
 * The surface colour is divided out first, so textures are never blurred;
 * only the light on them is.  Five passes with widening holes average each
 * pixel with neighbours that lie on the same surface (normal, depth,
 * colour) and whose light differs by no more than the noise explains.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-path-tracer-private.h"

#define DENOISE_PASSES  (5)
#define ALBEDO_FLOOR    (0.02f)

typedef struct
{
	guint         w;
	guint         h;
	gint          step;
	gfloat        strength;
	const gfloat *albedo;
	const gfloat *normal;
	const gfloat *depth;
	gfloat       *slope;        /* change of depth per pixel along x and y */
	gfloat       *src;          /* light, w * h x 3 */
	gfloat       *dst;
	gfloat       *var;          /* variance of its luminance */
	gfloat       *var_dst;
	gfloat       *blur;         /* variance, smoothed */
} Denoise;

/* The change of depth from pixel to pixel, on the side where it is less:
 * the other one may be another object. */
static void
slope_row (guint    y,
           gpointer data)
{
	Denoise *d = data;
	guint    x;

	for (x = 0; x < d->w; x++)
	{
		gsize  p = (gsize)y * d->w + x;
		gfloat z = d->depth[p];
		gfloat a = x > 0 ? z - d->depth[p - 1u] : G_MAXFLOAT;
		gfloat b = x + 1u < d->w ? d->depth[p + 1u] - z : G_MAXFLOAT;

		d->slope[p * 2u] = fabsf (a) < fabsf (b) ? a : b;
		a = y > 0 ? z - d->depth[p - d->w] : G_MAXFLOAT;
		b = y + 1u < d->h ? d->depth[p + d->w] - z : G_MAXFLOAT;
		d->slope[p * 2u + 1u] = fabsf (a) < fabsf (b) ? a : b;
		if (d->slope[p * 2u] == G_MAXFLOAT)
			d->slope[p * 2u] = 0.0f;
		if (d->slope[p * 2u + 1u] == G_MAXFLOAT)
			d->slope[p * 2u + 1u] = 0.0f;
	}
}

/* The variance over a 3 x 3 neighbourhood: single pixels do not know their
 * own noise well. */
static void
blur_row (guint    y,
          gpointer data)
{
	static const gfloat k3[3] = { 0.25f, 0.5f, 0.25f };
	Denoise *d = data;
	gint     x;
	gint     i;
	gint     j;

	for (x = 0; x < (gint)d->w; x++)
	{
		gfloat sum = 0.0f;
		gfloat ws = 0.0f;

		for (j = -1; j <= 1; j++)
		{
			gint yy = (gint)y + j;

			if (yy < 0 || yy >= (gint)d->h)
				continue;
			for (i = -1; i <= 1; i++)
			{
				gint xx = x + i;

				if (xx < 0 || xx >= (gint)d->w)
					continue;
				sum += k3[i + 1] * k3[j + 1] * d->var[(gsize)yy * d->w + (gsize)xx];
				ws += k3[i + 1] * k3[j + 1];
			}
		}
		d->blur[(gsize)y * d->w + (gsize)x] = sum / ws;
	}
}

static void
filter_row (guint    y,
            gpointer data)
{
	static const gfloat k5[5] = { 1.0f / 16.0f, 0.25f, 0.375f, 0.25f, 1.0f / 16.0f };
	Denoise *d = data;
	gint     x;
	gint     i;
	gint     j;
	gint     k;

	for (x = 0; x < (gint)d->w; x++)
	{
		gsize         p = (gsize)y * d->w + (gsize)x;
		const gfloat *cp = d->src + p * 3u;
		const gfloat *np = d->normal + p * 3u;
		const gfloat *ap = d->albedo + p * 3u;
		gfloat        lp = luminance (cp);
		gfloat        zp = d->depth[p];
		gfloat        range = 1.0f / (4.0f * d->strength * sqrtf (d->blur[p]) + 1e-5f);
		gfloat        sum[3] = { 0.0f, 0.0f, 0.0f };
		gfloat        var = 0.0f;
		gfloat        ws = 0.0f;

		for (j = -2; j <= 2; j++)
		{
			gint yy = (gint)y + j * d->step;

			if (yy < 0 || yy >= (gint)d->h)
				continue;
			for (i = -2; i <= 2; i++)
			{
				gint          xx = x + i * d->step;
				gsize         q;
				const gfloat *nq;
				gfloat        w = k5[i + 2] * k5[j + 2];
				gfloat        a[3];
				gfloat        e;

				if (xx < 0 || xx >= (gint)d->w)
					continue;
				q = (gsize)yy * d->w + (gsize)xx;
				if (q != p)
				{
					nq = d->normal + q * 3u;
					for (k = 0; k < 3; k++)
						a[k] = np[k] - nq[k];
					/* normals are averages over the pixel, so differences
					 * are measured, not angles */
					e = dot3 (a, a) * 12.0f;
					for (k = 0; k < 3; k++)
						a[k] = ap[k] - d->albedo[q * 3u + (gsize)k];
					e += dot3 (a, a) * 25.0f;
					e += fabsf (lp - luminance (d->src + q * 3u)) * range;
					/* off the plane the surface is seen in */
					if ((zp > 0.0f) != (d->depth[q] > 0.0f))
						continue;
					if (zp > 0.0f)
					{
						gfloat dz = (gfloat)(i * d->step) * d->slope[p * 2u]
						            + (gfloat)(j * d->step) * d->slope[p * 2u + 1u];

						e += fabsf (zp + dz - d->depth[q])
						     / (0.01f * MIN (zp, d->depth[q]) + 0.5f * fabsf (dz) + 1e-6f);
					}
					if (e > 20.0f)
						continue;
					w *= expf (-e);
				}
				for (k = 0; k < 3; k++)
					sum[k] += w * d->src[q * 3u + (gsize)k];
				var += w * w * d->var[q];
				ws += w;
			}
		}
		for (k = 0; k < 3; k++)
			d->dst[p * 3u + (gsize)k] = sum[k] / ws;
		d->var_dst[p] = var / (ws * ws);
	}
}

void
_lrg_pt_denoise (gfloat       *rgb,
                 const gfloat *var,
                 const gfloat *albedo,
                 const gfloat *normal,
                 const gfloat *depth,
                 guint         w,
                 guint         h,
                 gfloat        strength,
                 guint         threads)
{
	g_autofree gfloat *a = NULL;
	g_autofree gfloat *b = NULL;
	g_autofree gfloat *va = NULL;
	g_autofree gfloat *vb = NULL;
	g_autofree gfloat *blur = NULL;
	g_autofree gfloat *slope = NULL;
	Denoise            d;
	gsize              n = (gsize)w * h;
	gsize              i;
	gint               k;
	gint               pass;

	if (strength <= 0.0f || n == 0)
		return;
	a = g_new (gfloat, n * 3u);
	b = g_new (gfloat, n * 3u);
	va = g_new (gfloat, n);
	vb = g_new (gfloat, n);
	blur = g_new (gfloat, n);
	slope = g_new (gfloat, n * 2u);

	for (i = 0; i < n; i++)
	{
		gfloat l = MAX (luminance (albedo + i * 3u), ALBEDO_FLOOR);

		for (k = 0; k < 3; k++)
			a[i * 3u + (gsize)k] = rgb[i * 3u + (gsize)k] / MAX (albedo[i * 3u + (gsize)k], ALBEDO_FLOOR);
		va[i] = var[i] / (l * l);
	}

	d.w = w;
	d.h = h;
	d.strength = strength;
	d.albedo = albedo;
	d.normal = normal;
	d.depth = depth;
	d.src = a;
	d.dst = b;
	d.var = va;
	d.var_dst = vb;
	d.blur = blur;
	d.slope = slope;
	_lrg_pt_parallel (h, threads, slope_row, &d);
	for (pass = 0; pass < DENOISE_PASSES; pass++)
	{
		gfloat *t;

		d.step = 1 << pass;
		_lrg_pt_parallel (h, threads, blur_row, &d);
		_lrg_pt_parallel (h, threads, filter_row, &d);
		t = d.src;
		d.src = d.dst;
		d.dst = t;
		t = d.var;
		d.var = d.var_dst;
		d.var_dst = t;
	}
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
			rgb[i * 3u + (gsize)k] = d.src[i * 3u + (gsize)k] * MAX (albedo[i * 3u + (gsize)k], ALBEDO_FLOOR);
}
