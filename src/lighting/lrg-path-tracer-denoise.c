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
 *
 * The fine one is a non-local means filter (Rousselle, Knaus and Zwicker
 * 2012, 2013): neighbourhoods of 7 x 7 pixels are compared, less the
 * difference their noise explains, and alike ones are averaged.  It runs
 * with a careful and a bold setting, and an estimate of the error of each
 * (Stein's, from the noise alone) mixes them with the pixels as they were,
 * area by area.  All of it stands on knowing the noise: the samples are so
 * well spread that their variance says far too much, so it is measured by
 * comparing two halves of them.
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

/* ==========================================================================
 * The fine one
 * ========================================================================== */

#define FINE_TILE    (48)
#define FINE_PATCH   (3)      /* 7 x 7 */
#define FINE_REACH   (7)      /* 15 x 15 */
#define FINE_SIDE    (FINE_TILE + 2 * FINE_PATCH)
#define FINE_SPREAD  (5)      /* 11 x 11: where noise and error are taken for alike */
#define FINE_PICKS   (2)

/* What the noise of all samples is of that of half of them.  Two unrelated
 * halves would give 1/2; those of a scrambled Sobol sequence complement each
 * other.  Measured between 1/2.7 and 1/4.4 on water, glossy things and matt
 * detail with 8 and 32 samples. */
#define FINE_WHOLE   (0.25f)

typedef struct
{
	gint          w;
	gint          h;
	guint         tiles_x;
	gfloat        k2[FINE_PICKS];      /* squared tolerances */
	const gfloat *src;                 /* light, colour of the surface divided out */
	const gfloat *var;                 /* its noise, by channel */
	const gfloat *albedo;
	const gfloat *normal;
	const gfloat *depth;
	const gfloat *slope;
	gfloat       *out[FINE_PICKS];
	gfloat       *own[FINE_PICKS];     /* the share a pixel has in its own result */
} Fine;

/* The largest square of light that is reckoned with: an area of them still
 * adds up in a float. */
#define FINE_MOST    (1e30f)

typedef struct
{
	gfloat *v;
	gfloat *tmp;
	gint    w;
	gint    h;
	gint    r;
} BoxBlur;

/* Sums are made afresh for every pixel: one that moves along keeps the
 * rounding of a blinding pixel after it has left. */
static void
box_across (guint    y,
            gpointer data)
{
	const BoxBlur *b = data;
	const gfloat  *s = b->v + (gsize)y * (gsize)b->w;
	gfloat        *o = b->tmp + (gsize)y * (gsize)b->w;
	gint           x;
	gint           i;

	for (x = 0; x < b->w; x++)
	{
		gfloat sum = 0.0f;

		if (x >= b->r && x + b->r < b->w)
			for (i = -b->r; i <= b->r; i++)
				sum += s[x + i];
		else
			for (i = -b->r; i <= b->r; i++)
				sum += s[CLAMP (x + i, 0, b->w - 1)];
		o[x] = sum / (gfloat)(2 * b->r + 1);
	}
}

static void
box_down (guint    y,
          gpointer data)
{
	const BoxBlur *b = data;
	gfloat        *o = b->v + (gsize)y * (gsize)b->w;
	gint           x;
	gint           i;

	memset (o, 0, (gsize)b->w * sizeof (gfloat));
	for (i = -b->r; i <= b->r; i++)
	{
		const gfloat *s = b->tmp + (gsize)CLAMP ((gint)y + i, 0, b->h - 1) * (gsize)b->w;

		for (x = 0; x < b->w; x++)
			o[x] += s[x];
	}
	for (x = 0; x < b->w; x++)
		o[x] = MAX (o[x] / (gfloat)(2 * b->r + 1), 0.0f);
}

/* The mean of @v over squares of 2 @r + 1 pixels, in place. */
static void
box_blur (gfloat *v,
          gfloat *tmp,
          guint   w,
          guint   h,
          gint    r,
          guint   threads)
{
	BoxBlur b;

	b.v = v;
	b.tmp = tmp;
	b.w = (gint)w;
	b.h = (gint)h;
	b.r = r;
	_lrg_pt_parallel (h, threads, box_across, &b);
	_lrg_pt_parallel (h, threads, box_down, &b);
}

/* How far apart the surfaces of two pixels are; negative: not to be mixed. */
static inline gfloat
fine_surface (const Fine *f,
              gsize       p,
              gsize       q,
              gint        dx,
              gint        dy)
{
	gfloat e = 0.0f;
	gfloat zp = f->depth[p];
	gfloat zq = f->depth[q];
	gint   k;

	if ((zp > 0.0f) != (zq > 0.0f))
		return -1.0f;
	for (k = 0; k < 3; k++)
	{
		gfloat n = f->normal[p * 3u + (gsize)k] - f->normal[q * 3u + (gsize)k];
		gfloat a = f->albedo[p * 3u + (gsize)k] - f->albedo[q * 3u + (gsize)k];

		e += n * n * 2.0f + a * a * 4.0f;
	}
	if (zp > 0.0f)
	{
		gfloat dz = (gfloat)dx * f->slope[p * 2u] + (gfloat)dy * f->slope[p * 2u + 1u];

		e += 0.2f * fabsf (zp + dz - zq) / (0.01f * MIN (zp, zq) + 0.5f * fabsf (dz) + 1e-6f);
	}
	return e;
}

static void
fine_tile (guint    tile,
           gpointer data)
{
	const Fine        *f = data;
	gint               x0 = (gint)(tile % f->tiles_x) * FINE_TILE;
	gint               y0 = (gint)(tile / f->tiles_x) * FINE_TILE;
	gint               tw = MIN (FINE_TILE, f->w - x0);
	gint               th = MIN (FINE_TILE, f->h - y0);
	gfloat             widest = f->k2[FINE_PICKS - 1];
	g_autofree gfloat *dist = g_new (gfloat, FINE_SIDE * FINE_SIDE);
	g_autofree gfloat *rows = g_new (gfloat, FINE_SIDE * FINE_SIDE);
	g_autofree gfloat *box = g_new (gfloat, FINE_TILE * FINE_TILE);
	g_autofree gfloat *sum = g_new0 (gfloat, FINE_TILE * FINE_TILE * 4 * FINE_PICKS);
	gint               dx;
	gint               dy;
	gint               x;
	gint               y;
	gint               i;
	gint               k;
	gint               c;

	for (dy = -FINE_REACH; dy <= FINE_REACH; dy++)
	{
		for (dx = -FINE_REACH; dx <= FINE_REACH; dx++)
		{
			/* 1. how each pixel differs from the one an offset away, beyond
			 * what the noise of both explains */
			for (y = -FINE_PATCH; y < th + FINE_PATCH; y++)
			{
				gint py = CLAMP (y0 + y, 0, f->h - 1);
				gint qy = CLAMP (py + dy, 0, f->h - 1);

				for (x = -FINE_PATCH; x < tw + FINE_PATCH; x++)
				{
					gint          px = CLAMP (x0 + x, 0, f->w - 1);
					gint          qx = CLAMP (px + dx, 0, f->w - 1);
					gsize         p = ((gsize)py * (gsize)f->w + (gsize)px) * 3u;
					gsize         q = ((gsize)qy * (gsize)f->w + (gsize)qx) * 3u;
					const gfloat *a = f->src + p;
					const gfloat *b = f->src + q;
					const gfloat *va = f->var + p;
					const gfloat *vb = f->var + q;
					gfloat        d = 0.0f;

					for (k = 0; k < 3; k++)
						d += ((a[k] - b[k]) * (a[k] - b[k]) - (va[k] + MIN (va[k], vb[k]))) / (1e-8f + va[k] + vb[k]);
					/* far beyond alike is as good as any; it must not blur
					 * the sums below for its neighbours */
					dist[(y + FINE_PATCH) * FINE_SIDE + x + FINE_PATCH] = MIN (d * (1.0f / 3.0f), 1e5f);
				}
			}
			/* 2. the mean over the neighbourhood */
			for (y = 0; y < th + 2 * FINE_PATCH; y++)
			{
				const gfloat *d = dist + y * FINE_SIDE;
				gfloat        acc = 0.0f;

				for (i = 0; i < 2 * FINE_PATCH; i++)
					acc += d[i];
				for (x = 0; x < tw; x++)
				{
					acc += d[x + 2 * FINE_PATCH];
					rows[y * FINE_SIDE + x] = acc;
					acc -= d[x];
				}
			}
			for (x = 0; x < tw; x++)
			{
				gfloat acc = 0.0f;

				for (i = 0; i < 2 * FINE_PATCH; i++)
					acc += rows[i * FINE_SIDE + x];
				for (y = 0; y < th; y++)
				{
					acc += rows[(y + 2 * FINE_PATCH) * FINE_SIDE + x];
					box[y * FINE_TILE + x] = acc * (1.0f / 49.0f);
					acc -= rows[y * FINE_SIDE + x];
				}
			}
			/* 3. alike ones are averaged */
			for (y = MAX (0, -dy - y0); y < th && y0 + y + dy < f->h; y++)
			{
				for (x = MAX (0, -dx - x0); x < tw && x0 + x + dx < f->w; x++)
				{
					gsize   p = (gsize)(y0 + y) * (gsize)f->w + (gsize)(x0 + x);
					gsize   q = (gsize)(y0 + y + dy) * (gsize)f->w + (gsize)(x0 + x + dx);
					gfloat *o = sum + (y * FINE_TILE + x) * 4 * FINE_PICKS;
					gfloat  d = MAX (box[y * FINE_TILE + x], 0.0f);
					gfloat  e;

					if (d > 12.0f * widest)
						continue;
					e = fine_surface (f, p, q, dx, dy);
					if (e < 0.0f || e > 12.0f)
						continue;
					for (c = 0; c < FINE_PICKS; c++, o += 4)
					{
						gfloat w = expf (-MIN (MAX (d / f->k2[c], e), 40.0f));

						for (k = 0; k < 3; k++)
							o[k] += w * f->src[q * 3u + (gsize)k];
						o[3] += w;
					}
				}
			}
		}
	}
	for (y = 0; y < th; y++)
	{
		for (x = 0; x < tw; x++)
		{
			gsize         p = (gsize)(y0 + y) * (gsize)f->w + (gsize)(x0 + x);
			const gfloat *o = sum + (y * FINE_TILE + x) * 4 * FINE_PICKS;

			/* the pixel itself weighs 1, so no sum is empty */
			for (c = 0; c < FINE_PICKS; c++, o += 4)
			{
				f->own[c][p] = 1.0f / MAX (o[3], 1.0f);
				for (k = 0; k < 3; k++)
					f->out[c][p * 3u + (gsize)k] = o[k] * f->own[c][p];
			}
		}
	}
}

void
_lrg_pt_denoise_fine (gfloat       *rgb,
                      const gfloat *half_a,
                      const gfloat *half_b,
                      const gfloat *var,
                      const gfloat *albedo,
                      const gfloat *normal,
                      const gfloat *depth,
                      guint         w,
                      guint         h,
                      gfloat        strength,
                      guint         threads)
{
	gsize              n = (gsize)w * h;
	g_autofree gfloat *src = NULL;
	g_autofree gfloat *noise = NULL;
	g_autofree gfloat *out = NULL;
	g_autofree gfloat *own = NULL;
	g_autofree gfloat *err = NULL;
	g_autofree gfloat *t1 = NULL;
	g_autofree gfloat *t2 = NULL;
	g_autofree gfloat *t3 = NULL;
	g_autofree gfloat *slope = NULL;
	Denoise            d;
	Fine               f;
	gsize              i;
	gint               c;
	gint               k;

	if (strength <= 0.0f || n == 0)
		return;
	src = g_new (gfloat, n * 3u);
	noise = g_new (gfloat, n * 3u);
	out = g_new (gfloat, n * 3u * FINE_PICKS);
	own = g_new (gfloat, n * FINE_PICKS);
	err = g_new (gfloat, n * (FINE_PICKS + 1));
	t1 = g_new (gfloat, n);
	t2 = g_new (gfloat, n);
	t3 = g_new (gfloat, n);
	slope = g_new (gfloat, n * 2u);
	memset (&d, 0, sizeof d);
	d.w = w;
	d.h = h;
	d.depth = depth;
	d.slope = slope;
	_lrg_pt_parallel (h, threads, slope_row, &d);

	/* 1. the noise: the pattern of the variance, brought to the height the
	 * difference of the halves has around each pixel */
	for (k = 0; k < 3; k++)
	{
		for (i = 0; i < n; i++)
		{
			gsize  at = i * 3u + (gsize)k;
			gfloat q = 1.0f / MAX (albedo[at], ALBEDO_FLOOR);
			gfloat e = (half_a[at] - half_b[at]) * q;

			src[at] = rgb[at] * q;
			t1[i] = MIN (0.5f * e * e, FINE_MOST);
			t2[i] = noise[at] = MIN (var[at] * q * q, FINE_MOST);
		}
		box_blur (t1, t3, w, h, FINE_SPREAD, threads);
		box_blur (t2, t3, w, h, FINE_SPREAD, threads);
		for (i = 0; i < n; i++)
			t2[i] = noise[i * 3u + (gsize)k] * (t2[i] > 0.0f ? MIN (t1[i] / t2[i], 1.0f) : 1.0f) * FINE_WHOLE;
		d.var = t2;
		d.blur = t3;
		_lrg_pt_parallel (h, threads, blur_row, &d);
		for (i = 0; i < n; i++)
			noise[i * 3u + (gsize)k] = t3[i];
	}

	/* 2. both filters */
	f.w = (gint)w;
	f.h = (gint)h;
	f.tiles_x = (w + FINE_TILE - 1u) / FINE_TILE;
	f.k2[0] = 0.2f * 0.2f * strength * strength;
	f.k2[1] = 0.6f * 0.6f * strength * strength;
	f.src = src;
	f.var = noise;
	f.albedo = albedo;
	f.normal = normal;
	f.depth = depth;
	f.slope = slope;
	for (c = 0; c < FINE_PICKS; c++)
	{
		f.out[c] = out + n * 3u * (gsize)c;
		f.own[c] = own + n * (gsize)c;
	}
	_lrg_pt_parallel (f.tiles_x * ((h + FINE_TILE - 1u) / FINE_TILE), threads, fine_tile, &f);

	/* 3. the error of each and of the pixels as they were */
	for (c = 0; c <= FINE_PICKS; c++)
	{
		gfloat *e = err + n * (gsize)c;

		for (i = 0; i < n; i++)
		{
			gfloat sum = 0.0f;

			for (k = 0; k < 3; k++)
			{
				gsize  at = i * 3u + (gsize)k;
				gfloat x = c < FINE_PICKS ? f.out[c][at] - src[at] : 0.0f;

				sum += x * x + noise[at] * (c < FINE_PICKS ? 2.0f * f.own[c][i] - 1.0f : 1.0f);
			}
			e[i] = CLAMP (sum, -FINE_MOST, FINE_MOST);
		}
		box_blur (e, t3, w, h, FINE_SPREAD, threads);
	}
	for (i = 0; i < n; i++)
	{
		gdouble share[FINE_PICKS + 1];
		gdouble all = 0.0;

		for (c = 0; c <= FINE_PICKS; c++)
		{
			share[c] = 1.0 / ((gdouble)err[n * (gsize)c + i] + 0.02 * (gdouble)err[n * FINE_PICKS + i] + 1e-9);
			share[c] *= share[c];
			all += share[c];
		}
		for (k = 0; k < 3; k++)
		{
			gsize   at = i * 3u + (gsize)k;
			gdouble v = share[FINE_PICKS] * (gdouble)src[at];

			for (c = 0; c < FINE_PICKS; c++)
				v += share[c] * (gdouble)f.out[c][at];
			rgb[at] = (gfloat)(v / all) * MAX (albedo[at], ALBEDO_FLOOR);
		}
	}
}
