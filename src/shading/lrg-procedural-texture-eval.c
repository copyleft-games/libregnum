/* lrg-procedural-texture-eval.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The node kernels of LrgProceduralTexture.
 *
 * Every register holds a value and an estimate of how much it changes
 * across one pixel.  The estimate starts as the footprint of the point,
 * follows the chain rule through the maths, and is what the kernels
 * filter by: a noise octave fades to its mean when its wavelength
 * approaches two pixels (as in lrg-noise.c), and steps, ramps, stripes
 * and bricks return their exact average over the pixel (a box filter).
 * A change of 0 gives the plain, unfiltered function.
 *
 * All of it is pure: a program can be evaluated from any thread.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-noise.h"
#include "lrg-procedural-texture-private.h"
#include "../graphics/lrg-hash-noise-private.h"

/*
 * Averages of the noise functions below, measured over 1 to 4 million points.
 * A pattern too fine for the pixel returns these.
 */
#define MEAN_ABS_SIMPLEX (0.3524f)   /* |n| of simplex noise */
#define MEAN_RIDGE       (0.4761f)   /* (1 - |n|)^2 */
#define MEAN_F1          (0.5204f)   /* cellular, jitter 1 */
#define MEAN_F2          (0.7161f)
#define MEAN_F1_GRID     (0.4804f)   /* cellular, jitter 0 */
#define MEAN_F2_GRID     (0.7027f)
/* the largest linear colour a sample holds; sums of many still fit a float */
#define MAX_COLOR        (1e30f)
#define SIMPLEX_SLOPE    (1.4f)      /* typical slope of simplex noise */

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static inline gfloat
sat (gfloat x)
{
	return CLAMP (x, 0.0f, 1.0f);
}

static inline gfloat
mixf (gfloat a,
      gfloat b,
      gfloat t)
{
	return a + (b - a) * t;
}

static inline gfloat
fractf (gfloat x)
{
	return x - floorf (x);
}

/* how much of a pattern with this many cycles per pixel is left */
static inline gfloat
detail (gfloat cycles)
{
	gfloat s;

	if (!(cycles > 0.25f))
		return 1.0f;
	s = sat ((cycles - 0.25f) / 0.25f);
	return 1.0f - s * s * (3.0f - 2.0f * s);
}

static inline gfloat
max3 (const gfloat *v)
{
	return MAX (v[0], MAX (v[1], v[2]));
}

/* a float to a lattice coordinate, 0 for what has none */
static inline gint64
lattice (gfloat x)
{
	return fabsf (x) < 1e15f ? (gint64) floorf (x) : 0;
}

/* the whole number of cells after which a pattern starts again */
static inline gint64
repeats (gfloat count)
{
	return lattice (count + 0.5f);
}

static inline gint64
wrap (gint64 i,
      gint64 n)
{
	gint64 r;

	if (n <= 0)
		return i;
	r = i % n;
	return r < 0 ? r + n : r;
}

/* the integral of a smoothstep from 0 to 1 */
static gdouble
smooth_integral (gdouble t)
{
	if (t <= 0.0)
		return 0.0;
	if (t >= 1.0)
		return 0.5 + (t - 1.0);
	return t * t * t * (1.0 - 0.5 * t);
}

/* smoothstep averaged over a pixel */
static gfloat
smooth_edge (gfloat  e0,
             gfloat  e1,
             gfloat  x,
             gfloat  d,
             gfloat *out_d)
{
	gfloat len = e1 - e0;
	gfloat t;
	gfloat h;

	if (fabsf (len) < 1e-12f)
	{
		/* a hard step at the edge */
		*out_d = 0.0f;
		if (!(d > 0.0f))
			return x < e0 ? 0.0f : 1.0f;
		t = sat ((x - e0) / d + 0.5f);
		if (t > 0.0f && t < 1.0f)
			*out_d = 1.0f;
		return t;
	}
	t = (x - e0) / len;
	h = d / fabsf (len);
	*out_d = (t > -0.5f * h && t < 1.0f + 0.5f * h) ? MIN (1.0f, 1.5f * h) : 0.0f;
	if (h > 1e-3f)
		return (gfloat) ((smooth_integral (t + 0.5 * h) - smooth_integral (t - 0.5 * h)) / h);
	t = sat (t);
	return t * t * (3.0f - 2.0f * t);
}

/* 1 on [a, b] of every unit interval, averaged over a pixel */
static gfloat
pulse (gfloat x,
       gfloat a,
       gfloat b,
       gfloat d)
{
	gdouble w = MAX (b - a, 0.0f);
	gdouble x0;
	gdouble x1;
	gdouble i0;
	gdouble i1;

	if (!(d > 1e-6f))
	{
		gfloat f = fractf (x);

		return f >= a && f < b ? 1.0f : 0.0f;
	}
	x0 = (gdouble) x - 0.5 * d;
	x1 = (gdouble) x + 0.5 * d;
	i0 = floor (x0) * w + CLAMP (x0 - floor (x0) - a, 0.0, w);
	i1 = floor (x1) * w + CLAMP (x1 - floor (x1) - a, 0.0, w);
	return sat ((gfloat) ((i1 - i0) / d));
}

/* sin (pi d) / (pi d): a sine wave averaged over d cycles */
static inline gfloat
sinc_cycles (gfloat d)
{
	gfloat a = (gfloat) G_PI * d;

	return a > 1e-3f ? sinf (a) / a : 1.0f;
}

/* ==========================================================================
 * Noise
 * ========================================================================== */

/* the lattice noise of the shader graph's `noise` node, the same recipe */
static gdouble
sg_hash (gdouble x,
         gdouble y)
{
	gdouble s = sin (x * 127.1 + y * 311.7) * 43758.5453;

	return s - floor (s);
}

static gfloat
sg_noise (gfloat x,
          gfloat y)
{
	gdouble ix = floor (x);
	gdouble iy = floor (y);
	gdouble fx = x - ix;
	gdouble fy = y - iy;
	gdouble a;
	gdouble b;

	if (!(fabsf (x) < 1e9f) || !(fabsf (y) < 1e9f))
		return 0.5f;
	fx = fx * fx * (3.0 - 2.0 * fx);
	fy = fy * fy * (3.0 - 2.0 * fy);
	a = sg_hash (ix, iy) + (sg_hash (ix + 1.0, iy) - sg_hash (ix, iy)) * fx;
	b = sg_hash (ix, iy + 1.0) + (sg_hash (ix + 1.0, iy + 1.0) - sg_hash (ix, iy + 1.0)) * fx;
	return (gfloat) (a + (b - a) * fy);
}

/* a different piece of the noise field for every octave */
static gfloat
octave_noise (const gfloat *p,
              gfloat        freq,
              guint32       seed,
              guint         octave)
{
	guint32 h = lrg_hash_mix (seed ^ (octave + 1u) * 0x9e3779b9u);

	return lrg_noise_simplex3 (p[0] * freq + 256.0f * lrg_hash_unit (lrg_hash_mix (h ^ 0x68e31da4u)),
	                           p[1] * freq + 256.0f * lrg_hash_unit (lrg_hash_mix (h ^ 0xb5297a4du)),
	                           p[2] * freq + 256.0f * lrg_hash_unit (lrg_hash_mix (h ^ 0x1b56c4e9u)),
	                           h);
}

/* the change of an fbm of unit frequency across a pixel */
static gfloat
fbm_change (gint   octaves,
            gfloat lacunarity,
            gfloat gain,
            gfloat d)
{
	gfloat freq = 1.0f;
	gfloat amp = 1.0f;
	gfloat norm = 0.0f;
	gfloat sum = 0.0f;
	gint i;

	if (!(d > 0.0f))
		return 0.0f;
	for (i = 0; i < octaves; i++)
	{
		sum += fabsf (amp) * freq * detail (freq * d);
		norm += fabsf (amp);
		freq *= lacunarity;
		amp *= gain;
	}
	return norm > 0.0f ? MIN (1.0f, SIMPLEX_SLOPE * d * sum / norm) : 0.0f;
}

/* sum of |noise| octaves (ridge FALSE) or of (1 - |noise|)^2 */
static gfloat
turbulence (const gfloat *p,
            gint          octaves,
            gfloat        lacunarity,
            gfloat        gain,
            gfloat        d,
            guint32       seed,
            gboolean      ridge)
{
	gfloat freq = 1.0f;
	gfloat amp = 1.0f;
	gfloat norm = 0.0f;
	gfloat sum = 0.0f;
	gint i;

	for (i = 0; i < octaves; i++)
	{
		gfloat w = detail (freq * d);
		gfloat mean = ridge ? MEAN_RIDGE : MEAN_ABS_SIMPLEX;
		gfloat n = mean;

		if (w > 0.0f)
		{
			n = fabsf (octave_noise (p, freq, seed, (guint) i));
			if (ridge)
				n = (1.0f - n) * (1.0f - n);
			n = mixf (mean, n, w);
		}
		/* every octave counts, also with a negative gain */
		sum += fabsf (amp) * n;
		norm += fabsf (amp);
		freq *= lacunarity;
		amp *= gain;
	}
	return norm > 0.0f ? sum / norm : 0.0f;
}

/* distances to the closest and second closest feature points, and the
 * random number of the closest one */
static void
cellular (const gfloat *p,
          gfloat        jitter,
          guint32       seed,
          gfloat       *out_f1,
          gfloat       *out_f2,
          gfloat       *out_id)
{
	gint64 c[3];
	gfloat f[3];
	gfloat d1 = G_MAXFLOAT;
	gfloat d2 = G_MAXFLOAT;
	guint32 id = 0;
	gint x;
	gint y;
	gint z;
	gint k;

	for (k = 0; k < 3; k++)
	{
		c[k] = lattice (p[k]);
		f[k] = fabsf (p[k]) < 1e15f ? p[k] - floorf (p[k]) : 0.0f;
	}
	for (z = -1; z <= 1; z++)
		for (y = -1; y <= 1; y++)
			for (x = -1; x <= 1; x++)
			{
				guint32 h = lrg_hash_mix (lrg_hash_2d (seed, c[0] + x, c[1] + y) ^
				                          (guint32) ((c[2] + z) & 0xffffffff) * 0x27d4eb2fu);
				gfloat o[3];
				gfloat dist;

				o[0] = x + 0.5f - f[0] + jitter * (lrg_hash_unit (h) - 0.5f);
				o[1] = y + 0.5f - f[1] + jitter * (lrg_hash_unit (lrg_hash_mix (h ^ 0x68e31da4u)) - 0.5f);
				o[2] = z + 0.5f - f[2] + jitter * (lrg_hash_unit (lrg_hash_mix (h ^ 0xb5297a4du)) - 0.5f);
				dist = o[0] * o[0] + o[1] * o[1] + o[2] * o[2];
				if (dist < d1)
				{
					d2 = d1;
					d1 = dist;
					id = h;
				}
				else if (dist < d2)
					d2 = dist;
			}
	*out_f1 = sqrtf (d1);
	*out_f2 = sqrtf (d2);
	*out_id = lrg_hash_unit (lrg_hash_mix (id ^ 0x1b56c4e9u));
}

/* ==========================================================================
 * Colour
 * ========================================================================== */

static void
ramp_integral (const LrgPtRamp *ramp,
               gdouble          t,
               gdouble         *out)
{
	guint i;
	guint c;
	gdouble len;
	gdouble s;

	if (t <= ramp->position[0])
	{
		for (c = 0; c < 4; c++)
			out[c] = ramp->color[0][c] * (t - ramp->position[0]);
		return;
	}
	for (i = 0; i + 1 < ramp->n && t > ramp->position[i + 1]; i++)
		;
	if (i + 1 >= ramp->n)
	{
		for (c = 0; c < 4; c++)
			out[c] = ramp->integral[ramp->n - 1][c] +
			         ramp->color[ramp->n - 1][c] * (t - ramp->position[ramp->n - 1]);
		return;
	}
	len = (gdouble) ramp->position[i + 1] - ramp->position[i];
	s = len > 0.0 ? (t - ramp->position[i]) / len : 0.0;
	for (c = 0; c < 4; c++)
	{
		gdouble a = ramp->color[i][c];
		gdouble b = ramp->color[i + 1][c];
		gdouble rise = ramp->interpolation == 2 ? 0.0 :
		               ramp->interpolation == 1 ? smooth_integral (s) : 0.5 * s * s;

		out[c] = ramp->integral[i][c] + len * (a * s + (b - a) * rise);
	}
}

void
_lrg_pt_ramp_prepare (LrgPtRamp *ramp)
{
	gboolean moved = TRUE;
	guint i;
	guint c;

	/* stops in order; equal positions keep the order they were given in */
	while (moved)
	{
		moved = FALSE;
		for (i = 0; i + 1 < ramp->n; i++)
			if (ramp->position[i] > ramp->position[i + 1])
			{
				gfloat pos = ramp->position[i];
				gfloat color[4];

				memcpy (color, ramp->color[i], sizeof (color));
				ramp->position[i] = ramp->position[i + 1];
				memcpy (ramp->color[i], ramp->color[i + 1], sizeof (color));
				ramp->position[i + 1] = pos;
				memcpy (ramp->color[i + 1], color, sizeof (color));
				moved = TRUE;
			}
	}
	memset (ramp->integral, 0, sizeof (ramp->integral));
	for (i = 0; i + 1 < ramp->n; i++)
		for (c = 0; c < 4; c++)
		{
			gfloat len = ramp->position[i + 1] - ramp->position[i];
			gfloat mean = ramp->interpolation == 2 ? ramp->color[i][c] :
			              0.5f * (ramp->color[i][c] + ramp->color[i + 1][c]);

			ramp->integral[i + 1][c] = ramp->integral[i][c] + len * mean;
		}
}

static void
ramp_lookup (const LrgPtRamp *ramp,
             gfloat           t,
             gfloat           d,
             LrgPtReg        *out)
{
	guint i;
	guint c;

	if (ramp->n == 0)
		return;
	if (isnan (t))
		t = 0.0f;
	if (d > 1e-4f)
	{
		gdouble a[4];
		gdouble b[4];

		/* past the ends nothing changes; far out the difference of the
		 * integrals would drown in rounding */
		d = MIN (d, 1e6f);
		t = CLAMP (t, ramp->position[0] - 0.5f * d, ramp->position[ramp->n - 1] + 0.5f * d);
		ramp_integral (ramp, (gdouble) t - 0.5 * d, a);
		ramp_integral (ramp, (gdouble) t + 0.5 * d, b);
		for (c = 0; c < 4; c++)
			out->v[c] = (gfloat) ((b[c] - a[c]) / d);
	}
	else if (t < ramp->position[0])
		memcpy (out->v, ramp->color[0], sizeof (out->v));
	else
	{
		for (i = 0; i + 1 < ramp->n && t >= ramp->position[i + 1]; i++)
			;
		if (i + 1 >= ramp->n || ramp->interpolation == 2)
			memcpy (out->v, ramp->color[i], sizeof (out->v));
		else
		{
			gfloat s = (t - ramp->position[i]) / (ramp->position[i + 1] - ramp->position[i]);

			if (ramp->interpolation == 1)
				s = s * s * (3.0f - 2.0f * s);
			for (c = 0; c < 4; c++)
				out->v[c] = mixf (ramp->color[i][c], ramp->color[i + 1][c], s);
		}
	}
	for (c = 0; c < 4; c++)
		out->d[c] = MIN (d, 1.0f);
}

static void
rgb_to_hsv (const gfloat *rgb,
            gfloat       *hsv)
{
	gfloat hi = max3 (rgb);
	gfloat lo = MIN (rgb[0], MIN (rgb[1], rgb[2]));
	gfloat range = hi - lo;

	hsv[2] = hi;
	hsv[1] = hi > 0.0f ? range / hi : 0.0f;
	hsv[0] = 0.0f;
	if (range > 0.0f)
	{
		if (hi == rgb[0])
			hsv[0] = (rgb[1] - rgb[2]) / range;
		else if (hi == rgb[1])
			hsv[0] = 2.0f + (rgb[2] - rgb[0]) / range;
		else
			hsv[0] = 4.0f + (rgb[0] - rgb[1]) / range;
		hsv[0] = fractf (hsv[0] / 6.0f);
	}
}

static void
hsv_to_rgb (const gfloat *hsv,
            gfloat       *rgb)
{
	static const gfloat offset[3] = { 0.0f, 2.0f / 3.0f, 1.0f / 3.0f };
	guint c;

	for (c = 0; c < 3; c++)
	{
		gfloat k = fabsf (fractf (hsv[0] + offset[c]) * 6.0f - 3.0f) - 1.0f;

		rgb[c] = hsv[2] * mixf (1.0f, sat (k), hsv[1]);
	}
}

static gfloat
blend_channel (gint   mode,
               gfloat a,
               gfloat b)
{
	switch (mode)
	{
	case 1:  /* multiply */
		return a * b;
	case 2:  /* screen */
		return 1.0f - (1.0f - a) * (1.0f - b);
	case 3:  /* overlay */
		return a < 0.5f ? 2.0f * a * b : 1.0f - 2.0f * (1.0f - a) * (1.0f - b);
	case 4:  /* soft_light */
		return (1.0f - 2.0f * b) * a * a + 2.0f * b * a;
	case 5:  /* add */
		return a + b;
	case 6:  /* subtract */
		return a - b;
	case 7:  /* darken */
		return MIN (a, b);
	case 8:  /* lighten */
		return MAX (a, b);
	case 9:  /* difference */
		return fabsf (a - b);
	default: /* mix */
		return b;
	}
}

/* ==========================================================================
 * Patterns
 * ========================================================================== */

/* is the warp thread of column i above the weft thread of row j? */
static gfloat
weave_over (gint   pattern,
            gint64 i,
            gint64 j)
{
	gboolean over;

	switch (pattern)
	{
	case 1:  /* twill */
		over = wrap (i + j, 4) < 2;
		break;
	case 2:  /* satin: the weft shows once in five */
		over = wrap (i * 2 + j, 5) != 0;
		break;
	case 3:  /* basket */
		over = wrap ((i >> 1) + (j >> 1), 2) == 0;
		break;
	default: /* plain */
		over = wrap (i + j, 2) == 0;
		break;
	}
	return over ? 1.0f : -1.0f;
}

static void
weave (const LrgPtInst *inst,
       const LrgPtReg  *in,
       LrgPtReg        *out)
{
	gfloat x = in[0].v[0] * in[1].v[0];
	gfloat y = in[0].v[1] * in[2].v[0];
	gfloat dx = in[0].d[0] * fabsf (in[1].v[0]);
	gfloat dy = in[0].d[1] * fabsf (in[2].v[0]);
	gfloat width = CLAMP (in[3].v[0], 0.01f, 1.0f);
	gint pattern = (gint) inst->p[0];
	gint64 i = lattice (x);
	gint64 j = lattice (y);
	gfloat fx = fractf (x) - 0.5f;
	gfloat fy = fractf (y) - 0.5f;
	gfloat warp;
	gfloat weft;
	gfloat s;
	gfloat here = weave_over (pattern, i, j);
	gfloat w = detail (MAX (dx, dy));
	gfloat cover_warp = pulse (x, 0.5f - 0.5f * width, 0.5f + 0.5f * width, dx);
	gfloat cover_weft = pulse (y, 0.5f - 0.5f * width, 0.5f + 0.5f * width, dy);
	gfloat across_warp = sqrtf (MAX (0.0f, 1.0f - 4.0f * fx * fx / (width * width)));
	gfloat across_weft = sqrtf (MAX (0.0f, 1.0f - 4.0f * fy * fy / (width * width)));
	gfloat cover = 1.0f - (1.0f - cover_warp) * (1.0f - cover_weft);
	gfloat mean_cover = 1.0f - (1.0f - width) * (1.0f - width);
	gfloat height;
	gfloat id;
	gfloat direction;

	/* each thread rises and dives half a wave between two crossings */
	s = 0.5f - 0.5f * cosf ((gfloat) G_PI * fabsf (fy));
	warp = mixf (here, weave_over (pattern, i, j + (fy < 0.0f ? -1 : 1)), s);
	s = 0.5f - 0.5f * cosf ((gfloat) G_PI * fabsf (fx));
	weft = -mixf (here, weave_over (pattern, i + (fx < 0.0f ? -1 : 1), j), s);
	warp = cover_warp > 0.0f ? 0.35f + 0.25f * warp + 0.4f * across_warp : -1.0f;
	weft = cover_weft > 0.0f ? 0.35f + 0.25f * weft + 0.4f * across_weft : -1.0f;
	if (warp >= weft)
	{
		height = warp;
		direction = 1.0f;
		id = lrg_hash_unit (lrg_hash_2d (inst->seed, wrap (i, repeats (in[1].v[0])), 1));
	}
	else
	{
		height = weft;
		direction = 0.0f;
		id = lrg_hash_unit (lrg_hash_2d (inst->seed, wrap (j, repeats (in[2].v[0])), 2));
	}
	out->v[0] = cover;
	out->v[1] = mixf (0.8f * mean_cover, sat (height) * cover, w);
	out->v[2] = mixf (0.5f, id, w);
	out->v[3] = mixf (0.5f, direction, w);
	out->d[0] = out->d[1] = MIN (1.0f, 2.0f * MAX (dx, dy));
	out->d[2] = out->d[3] = 0.0f;
}

static void
bricks (const LrgPtInst *inst,
        const LrgPtReg  *in,
        LrgPtReg        *out)
{
	gfloat columns = MAX (in[1].v[0], 1e-3f);
	gfloat rows = MAX (in[2].v[0], 1e-3f);
	gfloat y = in[0].v[1] * rows;
	gfloat dy = in[0].d[1] * rows;
	gfloat dx = in[0].d[0] * columns;
	gint64 row = lattice (y);
	gfloat x = in[0].v[0] * columns + (wrap (row, 2) == 1 ? inst->p[0] : 0.0f);
	gint64 col = lattice (x);
	/* the joint is as wide in u as in v */
	gfloat my = 0.5f * CLAMP (in[3].v[0], 0.0f, 1.0f);
	gfloat mx = MIN (0.5f, my * columns / rows);
	gfloat bevel = MAX (in[4].v[0], 0.0f);
	gfloat fx = fractf (x);
	gfloat fy = fractf (y);
	gfloat edge;
	gfloat w = detail (MAX (dx, dy));
	gfloat d = MAX (dx * rows / columns, dy);
	gfloat ignored;
	gfloat mask;

	mask = pulse (x, mx, 1.0f - mx, dx) * pulse (y, my, 1.0f - my, dy);
	/* distance to the edge of the brick, in rows */
	edge = MIN (MIN (fx - mx, 1.0f - mx - fx) * rows / columns, MIN (fy - my, 1.0f - my - fy));
	out->v[0] = mask;
	out->v[1] = mixf (mask, smooth_edge (0.0f, bevel, edge, d, &ignored), w);
	out->v[2] = mixf (0.5f, lrg_hash_unit (lrg_hash_2d (inst->seed, wrap (col, repeats (columns)),
	                                                    wrap (row, repeats (rows)))), w);
	out->v[3] = 0.0f;
	out->d[0] = out->d[1] = MIN (1.0f, d);
	out->d[2] = out->d[3] = 0.0f;
}

static void
wood (const LrgPtInst *inst,
      const LrgPtReg  *in,
      LrgPtReg        *out)
{
	gfloat scale = in[1].v[0];
	gfloat distortion = in[2].v[0];
	gfloat d = max3 (in[0].d) * fabsf (scale);
	const gfloat *v = in[0].v;
	gfloat p[3];
	gfloat r;
	gfloat f;
	gfloat ring;
	gfloat dr;
	gfloat w;

	/* p[1] runs along the trunk */
	switch ((gint) inst->p[0])
	{
	case 0:
		p[0] = v[1] * scale;
		p[1] = v[0] * scale;
		p[2] = v[2] * scale;
		break;
	case 2:
		p[0] = v[0] * scale;
		p[1] = v[2] * scale;
		p[2] = v[1] * scale;
		break;
	default:
		p[0] = v[0] * scale;
		p[1] = v[1] * scale;
		p[2] = v[2] * scale;
		break;
	}
	r = sqrtf (p[0] * p[0] + p[2] * p[2]) +
	    distortion * (1.6f * lrg_noise_fbm3 (p[0] * 0.12f, p[1] * 0.03f, p[2] * 0.12f, 3, 2.0f, 0.5f,
	                                         d * 0.12f, inst->seed) +
	                  0.35f * lrg_noise_fbm3 (p[0] * 0.5f, p[1] * 0.06f, p[2] * 0.5f, 3, 2.0f, 0.5f,
	                                          d * 0.5f, inst->seed ^ 0x51u));
	dr = d * (1.0f + 0.5f * fabsf (distortion));
	w = detail (dr);
	/* wood darkens slowly through the summer and ends abruptly */
	f = fractf (r);
	ring = f < 0.8f ? (f / 0.8f) * (f / 0.8f) : 1.0f - (f - 0.8f) / 0.2f;
	out->v[0] = mixf (0.3667f, ring, w);
	/* fibres: long along the trunk, a dozen to a ring */
	out->v[1] = 0.5f + 0.5f * lrg_noise_fbm3 (p[0] * 9.0f, p[1] * 0.35f, p[2] * 9.0f, 3, 2.0f, 0.6f,
	                                          d * 9.0f, inst->seed ^ 0xa7u);
	out->v[2] = mixf (0.5f, lrg_hash_unit (lrg_hash_2d (inst->seed, lattice (r), 7)), w);
	out->v[3] = 0.0f;
	out->d[0] = MIN (1.0f, 2.0f * dr * w);
	out->d[1] = 0.5f * fbm_change (3, 2.0f, 0.6f, d * 9.0f);
	out->d[2] = out->d[3] = 0.0f;
}

static void
transform_point (const LrgPtReg *in,
                 LrgPtReg       *out)
{
	gfloat p[3];
	gfloat d = 0.0f;
	gfloat t;
	guint c;

	for (c = 0; c < 3; c++)
	{
		p[c] = in[0].v[c] * in[1].v[c];
		out->d[c] = in[0].d[c] * fabsf (in[1].v[c]);
		d = MAX (d, out->d[c]);
	}
	if (in[2].v[0] != 0.0f || in[2].v[1] != 0.0f || in[2].v[2] != 0.0f)
	{
		/* about X, then Y, then Z */
		for (c = 0; c < 3; c++)
		{
			gfloat angle = in[2].v[c] * (gfloat) G_PI / 180.0f;
			gfloat sn = sinf (angle);
			gfloat cs = cosf (angle);
			guint a = (c + 1) % 3;
			guint b = (c + 2) % 3;

			t = p[a] * cs - p[b] * sn;
			p[b] = p[a] * sn + p[b] * cs;
			p[a] = t;
			out->d[c] = d;
		}
	}
	for (c = 0; c < 3; c++)
		out->v[c] = p[c] + in[3].v[c];
}

static void
gradient (const LrgPtInst *inst,
          const LrgPtReg  *in,
          LrgPtReg        *out)
{
	gfloat axis[3];
	gfloat rel[3];
	gfloat len2 = 0.0f;
	gfloat dot = 0.0f;
	gfloat t;
	guint c;

	for (c = 0; c < 3; c++)
	{
		axis[c] = in[2].v[c] - in[1].v[c];
		rel[c] = in[0].v[c] - in[1].v[c];
		len2 += axis[c] * axis[c];
		dot += axis[c] * rel[c];
	}
	len2 = MAX (len2, 1e-20f);
	if ((gint) inst->p[0] == 1)       /* spherical */
		t = sqrtf ((rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]) / len2);
	else if ((gint) inst->p[0] >= 2)  /* about the axis */
	{
		const gfloat away[3] = { rel[0] - axis[0] * dot / len2, rel[1] - axis[1] * dot / len2,
		                         rel[2] - axis[2] * dot / len2 };
		const gfloat len = sqrtf (len2);
		const gfloat far = sqrtf (away[0] * away[0] + away[1] * away[1] + away[2] * away[2]);

		t = far / len;
		if ((gint) inst->p[0] == 3)
		{
			/* 0 on the side of x (of z for an axis along x), once around */
			const guint  a = fabsf (axis[0]) < 0.9f * len ? 0 : 2;
			gfloat       u[3], v[3], n = 0.0f, x = 0.0f, y = 0.0f;

			for (c = 0; c < 3; c++)
			{
				u[c] = (c == a ? 1.0f : 0.0f) - axis[c] * axis[a] / len2;
				n += u[c] * u[c];
			}
			n = sqrtf (n) * len;
			v[0] = (axis[1] * u[2] - axis[2] * u[1]) / n;
			v[1] = (axis[2] * u[0] - axis[0] * u[2]) / n;
			v[2] = (axis[0] * u[1] - axis[1] * u[0]) / n;
			for (c = 0; c < 3; c++)
			{
				x += away[c] * u[c] / n * len;
				y += away[c] * v[c];
			}
			t = atan2f (y, x) / (2.0f * (gfloat) G_PI);
			if (t < 0.0f)
				t += 1.0f;
			out->v[0] = out->v[1] = t;
			out->d[0] = out->d[1] = MIN (0.5f, max3 (in[0].d) / (2.0f * (gfloat) G_PI * MAX (far, 1e-9f)));
			return;
		}
	}
	else                              /* linear */
		t = dot / len2;
	out->v[0] = sat (t);
	out->v[1] = t;
	out->d[1] = max3 (in[0].d) / sqrtf (len2);
	out->d[0] = t > 0.0f && t < 1.0f ? out->d[1] : 0.0f;
}

/* ==========================================================================
 * Program
 * ========================================================================== */

static void
fetch (const LrgPtInput         *input,
       const LrgPtReg           *regs,
       const LrgProceduralPoint *point,
       LrgPtReg                 *out)
{
	const gfloat *v = input->k;
	const gfloat *d = NULL;
	gfloat spread = 0.0f;
	gfloat view[3];
	guint c;

	switch (input->source)
	{
	case LRG_PT_SRC_REGISTER:
		v = regs[input->reg].v + input->offset;
		d = regs[input->reg].d + input->offset;
		break;
	case LRG_PT_SRC_UV:
		v = point->uv;
		spread = point->uv_footprint;
		break;
	case LRG_PT_SRC_POSITION:
		v = point->position;
		spread = point->footprint;
		break;
	case LRG_PT_SRC_NORMAL:
		v = point->normal;
		break;
	case LRG_PT_SRC_VIEW:
		v = point->view_dir;
		if (v[0] == 0.0f && v[1] == 0.0f && v[2] == 0.0f)
			v = point->normal;
		memcpy (view, v, sizeof (view));
		v = view;
		break;
	default:
		break;
	}
	memset (out, 0, sizeof (*out));
	for (c = 0; c < input->width; c++)
	{
		guint s = input->src_width == 1 ? 0 : c;

		out->v[c] = v[s];
		out->d[c] = d != NULL ? d[s] : MAX (spread, 0.0f);
	}
}

static void
run (const LrgPtInst          *inst,
     const LrgPtReg           *in,
     const LrgProceduralPoint *point,
     LrgPtReg                 *out)
{
	guint width = inst->width;
	guint c;
	gfloat t;
	gfloat d;
	gfloat w;

	switch (inst->op)
	{
	case LRG_PT_UV:
		out->v[0] = point->uv[0];
		out->v[1] = point->uv[1];
		out->d[0] = out->d[1] = MAX (point->uv_footprint, 0.0f);
		break;
	case LRG_PT_POSITION:
		for (c = 0; c < 3; c++)
		{
			out->v[c] = point->position[c];
			out->d[c] = MAX (point->footprint, 0.0f);
		}
		break;
	case LRG_PT_NORMAL:
		memcpy (out->v, point->normal, 3 * sizeof (gfloat));
		break;
	case LRG_PT_VIEW_DIR:
		memcpy (out->v, point->view_dir, 3 * sizeof (gfloat));
		if (out->v[0] == 0.0f && out->v[1] == 0.0f && out->v[2] == 0.0f)
			memcpy (out->v, point->normal, 3 * sizeof (gfloat));
		break;
	case LRG_PT_TIME:
		out->v[0] = point->time;
		break;
	case LRG_PT_VERTEX_COLOR:
		/* the shader's fragColor is display encoded */
		lrg_mesh_data_color_to_srgb (point->color, out->v);
		break;
	case LRG_PT_PARAMETER:
	case LRG_PT_CONSTANT:
		memcpy (out->v, inst->value, sizeof (out->v));
		break;
	case LRG_PT_LAYER:
		*out = in[0];
		for (c = 0; c < point->n_layers && c < LRG_PROCEDURAL_POINT_MAX_LAYERS; c++)
			if (point->layers[c].name == inst->layer)
			{
				memcpy (out->v, point->layers[c].values, sizeof (out->v));
				memset (out->d, 0, sizeof (out->d));
				break;
			}
		break;
	case LRG_PT_CURVATURE:
		out->v[0] = point->curvature;
		out->v[1] = sat (point->curvature * in[0].v[0]);
		out->v[2] = sat (-point->curvature * in[0].v[0]);
		break;
	case LRG_PT_RANDOM:
		out->v[0] = point->random;
		if (inst->p[0] != 0.0f)
			out->v[0] = lrg_hash_unit (lrg_hash_2d (inst->seed, lattice (sat (point->random) * 16777216.0f), 3));
		break;

	case LRG_PT_ADD:
	case LRG_PT_SUB:
		for (c = 0; c < width; c++)
		{
			out->v[c] = inst->op == LRG_PT_ADD ? in[0].v[c] + in[1].v[c] : in[0].v[c] - in[1].v[c];
			out->d[c] = in[0].d[c] + in[1].d[c];
		}
		break;
	case LRG_PT_MUL:
		for (c = 0; c < width; c++)
		{
			out->v[c] = in[0].v[c] * in[1].v[c];
			out->d[c] = fabsf (in[0].v[c]) * in[1].d[c] + fabsf (in[1].v[c]) * in[0].d[c];
		}
		break;
	case LRG_PT_DIV:
		for (c = 0; c < width; c++)
		{
			gfloat b = in[1].v[c];

			/* no infinities: they would spoil every pixel around them */
			if (fabsf (b) < 1e-12f)
				b = b < 0.0f ? -1e-12f : 1e-12f;
			out->v[c] = in[0].v[c] / b;
			out->d[c] = in[0].d[c] / fabsf (b) + fabsf (out->v[c] / b) * in[1].d[c];
		}
		break;
	case LRG_PT_LERP:
		for (c = 0; c < width; c++)
		{
			t = in[2].v[c];
			out->v[c] = mixf (in[0].v[c], in[1].v[c], t);
			out->d[c] = fabsf (1.0f - t) * in[0].d[c] + fabsf (t) * in[1].d[c] +
			            fabsf (in[1].v[c] - in[0].v[c]) * in[2].d[c];
		}
		break;
	case LRG_PT_DOT:
		for (c = 0; c < width; c++)
		{
			out->v[0] += in[0].v[c] * in[1].v[c];
			out->d[0] += fabsf (in[0].v[c]) * in[1].d[c] + fabsf (in[1].v[c]) * in[0].d[c];
		}
		break;
	case LRG_PT_CROSS:
		for (c = 0; c < 3; c++)
		{
			guint a = (c + 1) % 3;
			guint b = (c + 2) % 3;

			out->v[c] = in[0].v[a] * in[1].v[b] - in[0].v[b] * in[1].v[a];
			out->d[c] = fabsf (in[0].v[a]) * in[1].d[b] + fabsf (in[1].v[b]) * in[0].d[a] +
			            fabsf (in[0].v[b]) * in[1].d[a] + fabsf (in[1].v[a]) * in[0].d[b];
		}
		break;
	case LRG_PT_NORMALIZE:
		t = 0.0f;
		for (c = 0; c < width; c++)
			t += in[0].v[c] * in[0].v[c];
		t = t > 1e-24f ? 1.0f / sqrtf (t) : 0.0f;
		for (c = 0; c < width; c++)
		{
			out->v[c] = in[0].v[c] * t;
			out->d[c] = MIN (in[0].d[c] * t, 1.0f);
		}
		break;
	case LRG_PT_POW:
		for (c = 0; c < width; c++)
		{
			gfloat a = MAX (in[0].v[c], 0.0f);

			out->v[c] = a == 0.0f && in[1].v[c] <= 0.0f ? (in[1].v[c] == 0.0f ? 1.0f : 0.0f) :
			            powf (a, in[1].v[c]);
			if (a > 1e-6f)
				out->d[c] = fabsf (in[1].v[c] * out->v[c] / a) * in[0].d[c];
		}
		break;
	case LRG_PT_CLAMP:
	case LRG_PT_SATURATE:
		for (c = 0; c < width; c++)
		{
			gfloat lo = inst->op == LRG_PT_CLAMP ? in[1].v[c] : 0.0f;
			gfloat hi = inst->op == LRG_PT_CLAMP ? in[2].v[c] : 1.0f;

			out->v[c] = MIN (MAX (in[0].v[c], lo), hi);
			out->d[c] = out->v[c] == in[0].v[c] ? in[0].d[c] : 0.0f;
		}
		break;
	case LRG_PT_ONE_MINUS:
		for (c = 0; c < width; c++)
		{
			out->v[c] = 1.0f - in[0].v[c];
			out->d[c] = in[0].d[c];
		}
		break;
	case LRG_PT_FRESNEL:
	{
		gfloat nv = 0.0f;
		gfloat nn = 0.0f;
		gfloat vv = 0.0f;

		for (c = 0; c < 3; c++)
		{
			nv += in[0].v[c] * in[1].v[c];
			nn += in[0].v[c] * in[0].v[c];
			vv += in[1].v[c] * in[1].v[c];
		}
		nv = nn * vv > 0.0f ? nv / sqrtf (nn * vv) : 0.0f;
		out->v[0] = powf (1.0f - sat (nv), MAX (in[2].v[0], 0.0f));
		break;
	}
	case LRG_PT_STEP:
		for (c = 0; c < width; c++)
			out->v[c] = smooth_edge (in[0].v[c], in[0].v[c], in[1].v[c], in[0].d[c] + in[1].d[c],
			                         &out->d[c]);
		break;
	case LRG_PT_SMOOTHSTEP:
		for (c = 0; c < width; c++)
			out->v[c] = smooth_edge (in[0].v[c], in[1].v[c], in[2].v[c], in[2].d[c], &out->d[c]);
		break;
	case LRG_PT_SIN:
	case LRG_PT_COS:
		for (c = 0; c < width; c++)
		{
			d = in[0].d[c];
			w = sinc_cycles (d / (2.0f * (gfloat) G_PI));
			out->v[c] = w * (inst->op == LRG_PT_SIN ? sinf (in[0].v[c]) : cosf (in[0].v[c]));
			out->d[c] = MIN (d, 1.0f);
		}
		break;
	case LRG_PT_ABS:
		for (c = 0; c < width; c++)
		{
			out->v[c] = fabsf (in[0].v[c]);
			out->d[c] = in[0].d[c];
		}
		break;
	case LRG_PT_FRACT:
		for (c = 0; c < width; c++)
		{
			w = detail (in[0].d[c]);
			out->v[c] = mixf (0.5f, fractf (in[0].v[c]), w);
			out->d[c] = in[0].d[c] * w;
		}
		break;
	case LRG_PT_FLOOR:
		for (c = 0; c < width; c++)
			out->v[c] = floorf (in[0].v[c]);
		break;
	case LRG_PT_MIN:
	case LRG_PT_MAX:
		for (c = 0; c < width; c++)
		{
			gboolean first = inst->op == LRG_PT_MIN ? in[0].v[c] <= in[1].v[c] : in[0].v[c] >= in[1].v[c];

			out->v[c] = in[first ? 0 : 1].v[c];
			out->d[c] = in[first ? 0 : 1].d[c];
		}
		break;
	case LRG_PT_SPLIT:
		*out = in[0];
		break;
	case LRG_PT_COMBINE:
		for (c = 0; c < 4; c++)
		{
			out->v[c] = in[c].v[0];
			out->d[c] = in[c].d[0];
		}
		break;
	case LRG_PT_SWIZZLE:
		for (c = 0; c < width; c++)
		{
			out->v[c] = in[0].v[inst->swizzle[c]];
			out->d[c] = in[0].d[inst->swizzle[c]];
		}
		break;
	case LRG_PT_REMAP:
		for (c = 0; c < width; c++)
		{
			gfloat range = in[2].v[c] - in[1].v[c];

			t = fabsf (range) > 1e-20f ? (in[0].v[c] - in[1].v[c]) / range : 0.0f;
			d = fabsf (range) > 1e-20f ? in[0].d[c] / fabsf (range) : 0.0f;
			if (inst->p[0] != 0.0f && (t < 0.0f || t > 1.0f))
			{
				t = sat (t);
				d = 0.0f;
			}
			out->v[c] = mixf (in[3].v[c], in[4].v[c], t);
			out->d[c] = d * fabsf (in[4].v[c] - in[3].v[c]);
		}
		break;
	case LRG_PT_TRANSFORM:
		transform_point (in, out);
		break;

	case LRG_PT_RAMP:
		if (inst->ramp != NULL)
			ramp_lookup (inst->ramp, in[0].v[0], in[0].d[0], out);
		break;
	case LRG_PT_BLEND:
		t = in[2].v[0];
		for (c = 0; c < width; c++)
		{
			gfloat r = blend_channel ((gint) inst->p[0], in[0].v[c], in[1].v[c]);

			out->v[c] = mixf (in[0].v[c], r, t);
			out->d[c] = in[0].d[c] + fabsf (t) * in[1].d[c] + fabsf (r - in[0].v[c]) * in[2].d[0];
		}
		break;
	case LRG_PT_HSV_ADJUST:
	{
		gfloat hsv[3];

		rgb_to_hsv (in[0].v, hsv);
		hsv[0] += in[1].v[0];
		hsv[1] = sat (hsv[1] * in[2].v[0]);
		hsv[2] = MAX (hsv[2] * in[3].v[0], 0.0f);
		hsv_to_rgb (hsv, out->v);
		memcpy (out->d, in[0].d, sizeof (out->d));
		break;
	}
	case LRG_PT_TO_LINEAR:
	case LRG_PT_TO_DISPLAY:
	{
		gfloat a[4];
		gfloat b[4];

		memcpy (a, in[0].v, sizeof (a));
		if (inst->op == LRG_PT_TO_LINEAR)
			lrg_mesh_data_color_from_srgb (a, b);
		else
			lrg_mesh_data_color_to_srgb (a, b);
		memcpy (out->v, b, sizeof (b));
		memcpy (out->d, in[0].d, sizeof (out->d));
		break;
	}

	case LRG_PT_NOISE:
		d = MAX (in[0].d[0], in[0].d[1]) * fabsf (in[1].v[0]);
		w = detail (d);
		out->v[0] = 0.5f;
		if (w > 0.0f)
			out->v[0] = mixf (0.5f, sg_noise (in[0].v[0] * in[1].v[0], in[0].v[1] * in[1].v[0]), w);
		out->d[0] = MIN (1.0f, d * w);
		break;
	case LRG_PT_NOISE_VALUE:
	case LRG_PT_NOISE_SIMPLEX:
		d = max3 (in[0].d) * fabsf (in[1].v[0]);
		w = detail (d);
		if (w > 0.0f)
			out->v[1] = w * (inst->op == LRG_PT_NOISE_VALUE ? lrg_noise_value3 : lrg_noise_simplex3)
			                (in[0].v[0] * in[1].v[0], in[0].v[1] * in[1].v[0], in[0].v[2] * in[1].v[0],
			                 inst->seed);
		out->v[0] = 0.5f + 0.5f * out->v[1];
		out->d[1] = MIN (1.0f, SIMPLEX_SLOPE * d * w);
		out->d[0] = 0.5f * out->d[1];
		break;
	case LRG_PT_FBM:
		d = max3 (in[0].d) * fabsf (in[1].v[0]);
		out->v[1] = lrg_noise_fbm3 (in[0].v[0] * in[1].v[0], in[0].v[1] * in[1].v[0],
		                            in[0].v[2] * in[1].v[0], (gint) inst->p[0], inst->p[1], inst->p[2],
		                            d, inst->seed);
		out->v[0] = 0.5f + 0.5f * out->v[1];
		out->d[1] = fbm_change ((gint) inst->p[0], inst->p[1], inst->p[2], d);
		out->d[0] = 0.5f * out->d[1];
		break;
	case LRG_PT_RIDGED:
	{
		gfloat p[3];

		d = max3 (in[0].d) * fabsf (in[1].v[0]);
		for (c = 0; c < 3; c++)
			p[c] = in[0].v[c] * in[1].v[0];
		out->v[0] = turbulence (p, (gint) inst->p[0], inst->p[1], inst->p[2], d, inst->seed, TRUE);
		out->d[0] = fbm_change ((gint) inst->p[0], inst->p[1], inst->p[2], d);
		break;
	}
	case LRG_PT_CELLULAR:
	{
		gfloat p[3];
		gfloat jitter = sat (in[2].v[0]);

		d = max3 (in[0].d) * fabsf (in[1].v[0]);
		w = detail (d);
		out->v[0] = mixf (MEAN_F1_GRID, MEAN_F1, jitter);
		out->v[1] = mixf (MEAN_F2_GRID, MEAN_F2, jitter);
		out->v[3] = 0.5f;
		if (w > 0.0f)
		{
			gfloat f1;
			gfloat f2;
			gfloat id;

			for (c = 0; c < 3; c++)
				p[c] = in[0].v[c] * in[1].v[0];
			cellular (p, jitter, inst->seed, &f1, &f2, &id);
			out->v[0] = mixf (out->v[0], f1, w);
			out->v[1] = mixf (out->v[1], f2, w);
			out->v[3] = mixf (0.5f, id, w);
		}
		out->v[2] = out->v[1] - out->v[0];
		out->d[0] = out->d[1] = MIN (1.0f, d * w);
		out->d[2] = MIN (1.0f, 2.0f * d * w);
		break;
	}
	case LRG_PT_WARP:
	{
		gfloat scale = in[2].v[0];

		d = max3 (in[0].d);
		w = fbm_change ((gint) inst->p[0], 2.0f, 0.5f, d * fabsf (scale));
		for (c = 0; c < 3; c++)
		{
			out->v[c] = in[0].v[c] + in[1].v[0] *
			            lrg_noise_fbm3 (in[0].v[0] * scale, in[0].v[1] * scale, in[0].v[2] * scale,
			                            (gint) inst->p[0], 2.0f, 0.5f, d * fabsf (scale),
			                            inst->seed + 0x9e3779b9u * c);
			out->d[c] = d + fabsf (in[1].v[0]) * w;
		}
		break;
	}
	case LRG_PT_GRADIENT:
		gradient (inst, in, out);
		break;
	case LRG_PT_CHECKER:
	{
		/* the product of two square waves, each averaged */
		gfloat wave[2];

		for (c = 0; c < 2; c++)
			wave[c] = 2.0f * pulse (in[0].v[c] * in[1].v[0] * 0.5f, 0.0f, 0.5f,
			                        in[0].d[c] * fabsf (in[1].v[0]) * 0.5f) - 1.0f;
		out->v[0] = 0.5f - 0.5f * wave[0] * wave[1];
		out->d[0] = MIN (1.0f, MAX (in[0].d[0], in[0].d[1]) * fabsf (in[1].v[0]));
		break;
	}
	case LRG_PT_STRIPES:
	{
		gfloat x = in[0].v[0] * in[1].v[0] + in[3].v[0];
		gfloat duty = sat (in[2].v[0]);

		d = in[0].d[0] * fabsf (in[1].v[0]) + in[3].d[0];
		/* a stripe is centred on 1/2 */
		out->v[0] = pulse (x, 0.5f - 0.5f * duty, 0.5f + 0.5f * duty, d);
		out->v[1] = 0.5f - 0.5f * cosf (2.0f * (gfloat) G_PI * fractf (x)) * sinc_cycles (d);
		out->v[2] = mixf (0.5f, lrg_hash_unit (lrg_hash_2d (inst->seed,
		                                                    wrap (lattice (x), repeats (in[1].v[0])), 5)),
		                  detail (d));
		out->d[0] = MIN (1.0f, 2.0f * d);
		out->d[1] = MIN (1.0f, 2.0f * d);
		break;
	}
	case LRG_PT_BRICKS:
		bricks (inst, in, out);
		break;
	case LRG_PT_WEAVE:
		weave (inst, in, out);
		break;
	case LRG_PT_WOOD:
		wood (inst, in, out);
		break;
	case LRG_PT_MARBLE:
	{
		gfloat p[3];
		gfloat sharp = MAX (in[3].v[0], 0.01f);
		gfloat turb;

		d = max3 (in[0].d) * fabsf (in[1].v[0]);
		for (c = 0; c < 3; c++)
			p[c] = in[0].v[c] * in[1].v[0];
		turb = turbulence (p, 5, 2.0f, 0.55f, d, inst->seed, FALSE);
		t = p[0] * 0.8f + p[1] * 0.48f + p[2] * 0.36f + in[2].v[0] * turb;
		d *= 1.0f + 2.0f * fabsf (in[2].v[0]);
		w = detail (d);
		out->v[0] = mixf (1.0f / (1.0f + 1.75f * sharp),
		                  powf (1.0f - fabsf (sinf ((gfloat) G_PI * t)), sharp), w);
		out->v[1] = turb;
		out->d[0] = MIN (1.0f, (gfloat) G_PI * sharp * d * w);
		out->d[1] = MIN (1.0f, d);
		break;
	}
	case LRG_PT_PBR_OUTPUT:
	case LRG_PT_UNLIT_OUTPUT:
	default:
		break;
	}
}

static void
run_program (const LrgPtProgram       *program,
             const LrgProceduralPoint *point,
             LrgPtReg                 *regs,
             gboolean                  height_only)
{
	guint i;
	guint k;

	for (i = 0; i + 1 < program->n; i++)
	{
		const LrgPtInst *inst = &program->inst[i];
		LrgPtReg in[LRG_PT_MAX_IN];

		if (height_only && !inst->for_height)
			continue;
		for (k = 0; k < inst->n_in; k++)
			fetch (&inst->in[k], regs, point, &in[k]);
		memset (&regs[i], 0, sizeof (LrgPtReg));
		run (inst, in, point, &regs[i]);
	}
}

/* keeps NaN out of images and meshes */
static inline gfloat
finite_or (gfloat x,
           gfloat fallback)
{
	return isfinite (x) ? x : fallback;
}

/* display encoded to linear; what overflows stays a number */
static void
to_linear (const gfloat *color,
           gfloat       *out)
{
	gfloat linear[4];
	guint c;

	lrg_mesh_data_color_from_srgb (color, linear);
	for (c = 0; c < 3; c++)
		out[c] = MIN (linear[c], MAX_COLOR);
	out[3] = linear[3];
}

void
_lrg_pt_program_evaluate (const LrgPtProgram       *program,
                          const LrgProceduralPoint *point,
                          LrgProceduralSample      *out)
{
	LrgPtReg regs[LRG_PROCEDURAL_TEXTURE_MAX_NODES];
	LrgPtReg in[LRG_PT_MAX_IN];
	const LrgPtInst *output = &program->inst[program->n - 1];
	gfloat color[4];
	gfloat len;
	guint c;
	guint k;

	run_program (program, point, regs, FALSE);
	for (k = 0; k < output->n_in; k++)
		fetch (&output->in[k], regs, point, &in[k]);

	memset (out, 0, sizeof (*out));
	memcpy (out->normal, point->normal, sizeof (out->normal));
	out->roughness = 1.0f;
	out->occlusion = 1.0f;
	if (output->op == LRG_PT_UNLIT_OUTPUT)
	{
		/* light of its own: nothing to reflect */
		for (c = 0; c < 3; c++)
			color[c] = finite_or (in[0].v[c], 0.0f);
		color[3] = 1.0f;
		to_linear (color, color);
		memcpy (out->emission, color, sizeof (out->emission));
		out->color[3] = sat (finite_or (in[1].v[0], 1.0f));
		out->alpha_clip = finite_or (in[2].v[0], 0.0f);
		return;
	}
	for (c = 0; c < 3; c++)
		color[c] = finite_or (in[LRG_PT_OUT_ALBEDO].v[c], 0.0f);
	color[3] = sat (finite_or (in[LRG_PT_OUT_ALPHA].v[0], 1.0f));
	to_linear (color, out->color);
	for (c = 0; c < 3; c++)
		color[c] = finite_or (in[LRG_PT_OUT_EMISSION].v[c], 0.0f);
	to_linear (color, color);
	memcpy (out->emission, color, sizeof (out->emission));
	len = 0.0f;
	for (c = 0; c < 3; c++)
		len += in[LRG_PT_OUT_NORMAL].v[c] * in[LRG_PT_OUT_NORMAL].v[c];
	if (isfinite (len) && len > 1e-20f)
		for (c = 0; c < 3; c++)
			out->normal[c] = in[LRG_PT_OUT_NORMAL].v[c] / sqrtf (len);
	out->roughness = sat (finite_or (in[LRG_PT_OUT_ROUGHNESS].v[0], 1.0f));
	out->metallic = sat (finite_or (in[LRG_PT_OUT_METALLIC].v[0], 0.0f));
	out->occlusion = sat (finite_or (in[LRG_PT_OUT_AO].v[0], 1.0f));
	out->height = finite_or (in[LRG_PT_OUT_HEIGHT].v[0], 0.0f);
	out->alpha_clip = finite_or (in[LRG_PT_OUT_ALPHA_CLIP].v[0], 0.0f);
}

gfloat
_lrg_pt_program_height (const LrgPtProgram       *program,
                        const LrgProceduralPoint *point)
{
	LrgPtReg regs[LRG_PROCEDURAL_TEXTURE_MAX_NODES];
	LrgPtReg in;
	const LrgPtInst *output = &program->inst[program->n - 1];

	if (output->op != LRG_PT_PBR_OUTPUT)
		return 0.0f;
	/* an unlinked height is a constant, and nothing has to run for it */
	if (program->uses_height)
		run_program (program, point, regs, TRUE);
	fetch (&output->in[LRG_PT_OUT_HEIGHT], regs, point, &in);
	return finite_or (in.v[0], 0.0f);
}
