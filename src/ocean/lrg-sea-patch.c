/* lrg-sea-patch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSeaPatch: linear waves over a level ground, height h and potential f at
 * the surface,
 *
 *   dh/dt = G f,   df/dt = -g h - p / rho,   G = k tanh (k depth),
 *
 * solved wave by wave with a Fourier transform.  A pressure that stands still
 * for the length of a step only shifts the height the water swings about, so
 * each step is a rotation that is right for any length of wave and any step:
 * nothing runs at a wrong speed, grows or dies away by itself.
 *
 * What floats is such a pressure, as high as the water it displaces, over its
 * outline.  h + p / (rho g) is what its hull feels: nothing at rest, and the
 * slope of its own wave when it moves, which is the resistance of making it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-sea-patch.h"
#include "lrg-sea-patch-private.h"

#if defined (__x86_64__) && defined (__GNUC__) && !defined (__clang__) && defined (__gnu_linux__) && !defined (__SANITIZE_ADDRESS__) && !defined (__SANITIZE_THREAD__)
#define PATCH_HOT __attribute__ ((optimize ("O3"), target_clones ("arch=x86-64-v3", "default")))
#elif defined (__GNUC__) && !defined (__clang__)
#define PATCH_HOT __attribute__ ((optimize ("O3")))
#else
#define PATCH_HOT
#endif

#define GRAVITY (9.80665)
#define TAU     (2.0 * G_PI)
#define STEP    (1.0 / 60.0)
#define STEEP   (0.40f)        /* waves of a seventh of their length have 0.45 */

typedef struct
{
	gdouble at[2];
	gfloat  half[2];
	gfloat  way[2];
	gfloat  volume;
	gboolean afloat;      /* it closes the surface over all its outline */
	gfloat  slant[2];     /* m2 a metre: waterplane times what the deck falls */
} Held;

struct _LrgSeaPatch
{
	GObject     parent_instance;

	guint       n;
	gfloat      cell;
	gfloat      depth;
	gfloat      density;
	gfloat      current[2];
	gint64      corner[2];         /* cells from the world's origin */
	gboolean    placed;
	gdouble     left;              /* of the time, s */
	guint       serial;
	gboolean    calm;
	guint       quiet;             /* steps nothing was in it */

	gfloat     *height;            /* h */
	gfloat     *potential;         /* f */
	gfloat     *press;             /* p / (rho g) */
	gfloat     *before;            /* h of the step before */
	gfloat     *breaking;
	gboolean    broke;
	gfloat     *fade;              /* one side of the square, per step */
	gfloat     *work[4];
	gfloat     *turn;              /* twiddles, n complex */

	/* what a step does to each wave, transposed like the spectrum */
	gfloat     *keep;
	gfloat     *swing;             /* (p + q) / 2 */
	gfloat     *twist;             /* (q - p) / 2 */
	gboolean    tables;
	gfloat      decay;             /* of what moves, with depth, 1/m */

	GHashTable *held;              /* guint64 -> Held */
};

G_DEFINE_FINAL_TYPE (LrgSeaPatch, lrg_sea_patch, G_TYPE_OBJECT)

/* ==========================================================================
 * Fourier transform of whole rows at a time
 * ========================================================================== */

/* One pass of a radix-4 Stockham transform of length @len over rows of @n
 * numbers, @s rows being done side by side; from (@xr, @xi) to (@yr, @yi). */
static PATCH_HOT void
pass4 (guint                  n,
       guint                  len,
       guint                  s,
       const gfloat *__restrict turn,
       const gfloat *__restrict xr,
       const gfloat *__restrict xi,
       gfloat       *__restrict yr,
       gfloat       *__restrict yi)
{
	const guint quarter = len / 4;
	const gsize block = (gsize) s * n;
	guint       p;
	gsize       q;

	for (p = 0; p < quarter; p++)
	{
		const gfloat *w1 = &turn[2 * p * (n / len)];
		const gfloat *w2 = &turn[4 * p * (n / len)];
		const gfloat *w3 = &turn[6 * p * (n / len)];
		const gfloat  c1 = w1[0], s1 = w1[1], c2 = w2[0], s2 = w2[1], c3 = w3[0], s3 = w3[1];
		const gfloat *ar = xr + block * p, *ai = xi + block * p;
		const gfloat *br = ar + block * quarter, *bi = ai + block * quarter;
		const gfloat *cr = br + block * quarter, *ci = bi + block * quarter;
		const gfloat *dr = cr + block * quarter, *di = ci + block * quarter;
		gfloat       *o0r = yr + block * 4 * p, *o0i = yi + block * 4 * p;
		gfloat       *o1r = o0r + block, *o1i = o0i + block;
		gfloat       *o2r = o1r + block, *o2i = o1i + block;
		gfloat       *o3r = o2r + block, *o3i = o2i + block;

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC ivdep
#endif
		for (q = 0; q < block; q++)
		{
			const gfloat apcr = ar[q] + cr[q], apci = ai[q] + ci[q];
			const gfloat amcr = ar[q] - cr[q], amci = ai[q] - ci[q];
			const gfloat bpdr = br[q] + dr[q], bpdi = bi[q] + di[q];
			/* j (b - d) */
			const gfloat jr = -(bi[q] - di[q]), ji = br[q] - dr[q];
			const gfloat t1r = amcr - jr, t1i = amci - ji;
			const gfloat t2r = apcr - bpdr, t2i = apci - bpdi;
			const gfloat t3r = amcr + jr, t3i = amci + ji;

			o0r[q] = apcr + bpdr;
			o0i[q] = apci + bpdi;
			o1r[q] = c1 * t1r - s1 * t1i;
			o1i[q] = c1 * t1i + s1 * t1r;
			o2r[q] = c2 * t2r - s2 * t2i;
			o2i[q] = c2 * t2i + s2 * t2r;
			o3r[q] = c3 * t3r - s3 * t3i;
			o3i[q] = c3 * t3i + s3 * t3r;
		}
	}
}

static PATCH_HOT void
pass2 (gsize                  block,
       const gfloat *__restrict xr,
       const gfloat *__restrict xi,
       gfloat       *__restrict yr,
       gfloat       *__restrict yi)
{
	gsize q;

	for (q = 0; q < block; q++)
	{
		const gfloat br = xr[q + block], bi = xi[q + block];

		yr[q] = xr[q] + br;
		yi[q] = xi[q] + bi;
		yr[q + block] = xr[q] - br;
		yi[q + block] = xi[q] - bi;
	}
}

/* Transforms the columns of (@re, @im), which come back in the same place;
 * swapped, it goes the other way. */
static void
transform_columns (LrgSeaPatch  *self,
                   gfloat      **re,
                   gfloat      **im,
                   gfloat      **sr,
                   gfloat      **si)
{
	guint len = self->n;
	guint s = 1;

	while (len > 1)
	{
		gfloat *t;

		if (len >= 4)
		{
			pass4 (self->n, len, s, self->turn, *re, *im, *sr, *si);
			len /= 4;
			s *= 4;
		}
		else
		{
			pass2 ((gsize) s * self->n, *re, *im, *sr, *si);
			len /= 2;
			s *= 2;
		}
		t = *re;
		*re = *sr;
		*sr = t;
		t = *im;
		*im = *si;
		*si = t;
	}
}

static PATCH_HOT void
transpose (guint                  n,
           const gfloat *__restrict in,
           gfloat       *__restrict out)
{
	guint by, bx, y, x;

	for (by = 0; by < n; by += 16)
		for (bx = 0; bx < n; bx += 16)
			for (y = by; y < by + 16; y++)
				for (x = bx; x < bx + 16; x++)
					out[(gsize) x * n + y] = in[(gsize) y * n + x];
}

/* Rotates each wave by a step.  (@zr, @zi) is the transform of h + i f; at -k
 * it has the other half of each. */
static PATCH_HOT void
rotate_row (guint                  n,
            const gfloat *__restrict keep,
            const gfloat *__restrict swing,
            const gfloat *__restrict twist,
            const gfloat *__restrict zr,
            const gfloat *__restrict zi,
            const gfloat *__restrict mr,
            const gfloat *__restrict mi,
            gfloat       *__restrict yr,
            gfloat       *__restrict yi)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		/* c z - i ((p + q) / 2 z + (q - p) / 2 conj z(-k)) */
		const gfloat ar = swing[i] * zr[i] + twist[i] * mr[i];
		const gfloat ai = swing[i] * zi[i] - twist[i] * mi[i];

		yr[i] = keep[i] * zr[i] + ai;
		yi[i] = keep[i] * zi[i] - ar;
	}
}

static void
make_tables (LrgSeaPatch *self)
{
	const guint   n = self->n;
	const gdouble side = (gdouble) n * self->cell;
	guint         x, z;

	for (z = 0; z < n; z++)
	{
		const gdouble kz = TAU / side * (gdouble) (z <= n / 2 ? (gint) z : (gint) z - (gint) n);

		for (x = 0; x < n; x++)
		{
			const gdouble kx = TAU / side * (gdouble) (x <= n / 2 ? (gint) x : (gint) x - (gint) n);
			const gdouble k = hypot (kx, kz);
			const gdouble grow = k * tanh (MIN (k * self->depth, 50.0));
			const gdouble w = sqrt (GRAVITY * grow);
			const gsize   at = (gsize) z * n + x;
			const gdouble p = w > 0.0 ? grow / w * sin (w * STEP) : 0.0;
			const gdouble q = w > 0.0 ? GRAVITY / w * sin (w * STEP) : 0.0;
			/* Waves of which the square holds less than three cannot fade in its
			 * edges.  They would be gone as soon as they crossed half of it. */
			const gdouble long_one = CLAMP (1.0 - k * side / TAU / 3.0, 0.0, 1.0);
			/* and what is shorter than four cells is no wave that could be seen */
			const gdouble short_one = CLAMP (k * self->cell / G_PI * 2.0 - 1.0, 0.0, 1.0);
			const gdouble gone = exp (-STEP * 0.15 * short_one * short_one) * exp (-STEP * long_one * 0.5 * sqrt (GRAVITY / MAX (k, TAU / side)) / (0.5 * side) * 4.0);

			self->keep[at] = (gfloat) (gone * cos (w * STEP));
			self->swing[at] = (gfloat) (0.5 * gone * (p + q));
			self->twist[at] = (gfloat) (0.5 * gone * (q - p));
		}
	}
	self->tables = TRUE;
}

/* The transform of h* + i f into work[0], work[1], transposed. */
static void
to_waves (LrgSeaPatch *self)
{
	const gsize all = (gsize) self->n * self->n;

	memcpy (self->work[0], self->height, all * sizeof (gfloat));
	memcpy (self->work[1], self->potential, all * sizeof (gfloat));
	transform_columns (self, &self->work[0], &self->work[1], &self->work[2], &self->work[3]);
	transpose (self->n, self->work[0], self->work[2]);
	transpose (self->n, self->work[1], self->work[3]);
	transform_columns (self, &self->work[2], &self->work[3], &self->work[0], &self->work[1]);
}

/* What the waves that are there reach down, by their energy. */
static void
find_decay (LrgSeaPatch *self)
{
	const guint   n = self->n;
	const gdouble side = (gdouble) n * self->cell;
	gdouble       sum = 0.0;
	gdouble       weighed = 0.0;
	guint         x, z;

	for (z = 0; z < n; z++)
	{
		const gdouble kz = TAU / side * (gdouble) (z <= n / 2 ? (gint) z : (gint) z - (gint) n);

		for (x = 0; x < n; x++)
		{
			const gdouble kx = TAU / side * (gdouble) (x <= n / 2 ? (gint) x : (gint) x - (gint) n);
			const gsize   at = (gsize) z * n + x;
			const gdouble e = (gdouble) self->work[2][at] * self->work[2][at] + (gdouble) self->work[3][at] * self->work[3][at];

			sum += e;
			weighed += e * hypot (kx, kz);
		}
	}
	self->decay = sum > 0.0 ? (gfloat) CLAMP (weighed / sum, TAU / side, G_PI / self->cell) : 1.0f;
}

/* ==========================================================================
 * Bodies
 * ========================================================================== */

/* The cells under an outline.  One that is smaller than the cells can tell is made
 * as large as they can. */
typedef struct
{
	gfloat  half[2];
	gfloat  way[2];
	gdouble middle[2];     /* in cells */
	gfloat  cell;
	gint    lo[2];
	gint    hi[2];
	gdouble sum;           /* of the weights, times the area of a cell */
} Outline;

static inline gfloat
weight_at (const Outline *o,
           gint           x,
           gint           z)
{
	const gfloat ox = (gfloat) (x - o->middle[0]) * o->cell;
	const gfloat oz = (gfloat) (z - o->middle[1]) * o->cell;
	const gfloat u = (ox * o->way[0] + oz * o->way[1]) / o->half[0];
	const gfloat v = (oz * o->way[0] - ox * o->way[1]) / o->half[1];

	return u * u >= 1.0f || v * v >= 1.0f ? 0.0f : (1.0f - u * u * u * u) * (1.0f - v * v * v * v);
}

static gboolean
find_outline (LrgSeaPatch *self,
              const Held  *h,
              Outline     *o)
{
	gboolean cut = FALSE;
	guint    k;
	gint     x, z;

	o->cell = self->cell;
	for (k = 0; k < 2; k++)
	{
		o->half[k] = MAX (h->half[k], 1.5f * self->cell);
		o->way[k] = h->way[k];
		o->middle[k] = h->at[k] / self->cell - (gdouble) self->corner[k];
	}
	for (k = 0; k < 2; k++)
	{
		const gdouble reach = (fabs (o->way[k]) * o->half[0] + fabs (o->way[1 - k]) * o->half[1]) / self->cell;

		if (!(fabs (o->middle[k]) < 1e6) || !(reach < 1e5))
			return FALSE;
		o->lo[k] = MAX ((gint) ceil (o->middle[k] - reach), 0);
		o->hi[k] = MIN ((gint) floor (o->middle[k] + reach), (gint) self->n - 1);
		cut = cut || o->middle[k] - reach < 0.0 || o->middle[k] + reach > self->n - 1.0;
	}
	o->sum = 0.0;
	for (z = o->lo[1]; z <= o->hi[1]; z++)
		for (x = o->lo[0]; x <= o->hi[0]; x++)
			o->sum += weight_at (o, x, z);
	o->sum *= (gdouble) self->cell * self->cell;
	if (!(o->sum > 1e-3 * self->cell * self->cell))
		return FALSE;
	/* over the edge of the square only the part inside counts; the mean of
	 * 1 - u^4 is 0.8 */
	if (cut)
		o->sum = MAX (o->sum, 0.64 * 4.0 * o->half[0] * o->half[1]);
	return TRUE;
}

/* Adds something of @volume over an outline to @field, in metres of water. */
static void
stamp (LrgSeaPatch *self,
       gfloat      *field,
       const Held  *h,
       gdouble      volume)
{
	Outline o;
	gint    x, z;

	if (!find_outline (self, h, &o))
		return;
	for (z = o.lo[1]; z <= o.hi[1]; z++)
		for (x = o.lo[0]; x <= o.hi[0]; x++)
		{
			const gdouble rx = (x - o.middle[0]) * self->cell;
			const gdouble rz = (z - o.middle[1]) * self->cell;

			field[(gsize) z * self->n + (gsize) x] += (gfloat) (weight_at (&o, x, z) * (volume + h->slant[0] * rx + h->slant[1] * rz) / o.sum);
		}
}

static void
press_bodies (LrgSeaPatch *self)
{
	GHashTableIter iter;
	gpointer       value;

	memset (self->press, 0, (gsize) self->n * self->n * sizeof (gfloat));
	g_hash_table_iter_init (&iter, self->held);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		stamp (self, self->press, value, ((const Held *) value)->volume);
}

/* ==========================================================================
 * A step
 * ========================================================================== */

static PATCH_HOT void
add_press (gsize                  n,
           gfloat       *__restrict height,
           const gfloat *__restrict press,
           gfloat                 sign)
{
	gsize i;

	for (i = 0; i < n; i++)
		height[i] += sign * press[i];
}

static PATCH_HOT void
shift_level (gsize              n,
             gfloat *__restrict field,
             gfloat             by)
{
	gsize i;

	for (i = 0; i < n; i++)
		field[i] += by;
}

static PATCH_HOT void
fade_row (guint                  n,
          const gfloat *__restrict fade,
          gfloat                 row,
          gfloat       *__restrict a,
          gfloat       *__restrict b)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		const gfloat f = fade[i] * row;

		a[i] *= f;
		b[i] *= f;
	}
}

/* How much each cell is steeper than water stands. */
static PATCH_HOT gboolean
find_breaking (guint                  n,
               gfloat                 scale,
               const gfloat *__restrict h,
               gfloat       *__restrict out)
{
	gfloat most = 0.0f;
	guint  x, z;

	for (z = 1; z + 1 < n; z++)
	{
		const gfloat *row = h + (gsize) z * n;
		gfloat       *to = out + (gsize) z * n;
		gfloat        top[8] = { 0.0f };

		for (x = 1; x + 1 < n; x++)
		{
			const gfloat sx = (row[x + 1] - row[(gssize) x - 1]) * scale;
			const gfloat sz = (row[x + n] - row[(gssize) x - (gssize) n]) * scale;
			const gfloat s = sx * sx + sz * sz;
			const gfloat over = (s - STEEP * STEEP) * (1.0f / (STEEP * STEEP));
			const gfloat up = over > 0.0f ? over : 0.0f;

			to[x] = up < 1.0f ? up : 1.0f;
		}
		for (x = 0; x + 8 <= n; x += 8)
		{
			guint l;

			for (l = 0; l < 8; l++)
				top[l] = to[x + l] > top[l] ? to[x + l] : top[l];
		}
		for (x = 0; x < 8; x++)
			most = MAX (most, top[x]);
	}
	return most > 0.0f;
}

/* Water that is too steep falls over: height and speed even out between
 * neighbours, and none of the water is lost. */
static void
break_waves (LrgSeaPatch *self,
             gfloat      *field,
             gfloat      *flux)
{
	const guint n = self->n;
	const gsize steps[2] = { 1, n };
	guint       way;

	for (way = 0; way < 2; way++)
	{
		const gsize s = steps[way];
		guint       x, z;

		for (z = 0; z < n - way; z++)
			for (x = 0; x < n - (1 - way); x++)
			{
				const gsize at = (gsize) z * n + x;

				flux[at] = 0.2f * MAX (self->breaking[at], self->breaking[at + s]) * (field[at + s] - field[at]);
			}
		for (z = 0; z < n - way; z++)
			for (x = 0; x < n - (1 - way); x++)
			{
				const gsize at = (gsize) z * n + x;

				field[at] += flux[at];
				field[at + s] -= flux[at];
			}
	}
}

static void
step (LrgSeaPatch *self)
{
	const guint  n = self->n;
	const gsize  all = (gsize) n * n;
	const gfloat scale = 1.0f / (gfloat) all;
	gfloat      *t;
	guint        z;
	gsize        i;

	press_bodies (self);
	memcpy (self->before, self->height, all * sizeof (gfloat));
	add_press (all, self->height, self->press, 1.0f);
	to_waves (self);
	if (self->serial % 8 == 0)
		find_decay (self);
	{
		g_autofree gfloat *mirror = g_new (gfloat, 2 * n);

		for (z = 0; z < n; z++)
		{
			const gsize   at = (gsize) z * n;
			const gfloat *mr = self->work[2] + (gsize) ((n - z) % n) * n;
			const gfloat *mi = self->work[3] + (gsize) ((n - z) % n) * n;
			guint         x;

			mirror[0] = mr[0];
			mirror[n] = mi[0];
			for (x = 1; x < n; x++)
			{
				mirror[x] = mr[n - x];
				mirror[n + x] = mi[n - x];
			}
			rotate_row (n, self->keep + at, self->swing + at, self->twist + at, self->work[2] + at, self->work[3] + at, mirror,
			            mirror + n, self->work[0] + at, self->work[1] + at);
		}
	}
	if (self->current[0] != 0.0f || self->current[1] != 0.0f)
	{
		/* a shift by less than a cell, as a turn of each wave */
		const gdouble by[2] = { -TAU * self->current[0] * STEP / ((gdouble) n * self->cell), -TAU * self->current[1] * STEP / ((gdouble) n * self->cell) };
		guint         x;

		for (z = 0; z < n; z++)
		{
			/* transposed: rows are waves along x */
			const gdouble a = by[0] * (gdouble) (z < n / 2 ? (gint) z : (gint) z - (gint) n) * (z == n / 2 ? 0.0 : 1.0);

			for (x = 0; x < n; x++)
			{
				const gdouble b = by[1] * (gdouble) (x < n / 2 ? (gint) x : (gint) x - (gint) n) * (x == n / 2 ? 0.0 : 1.0);
				const gfloat  c = (gfloat) cos (a + b);
				const gfloat  s = (gfloat) sin (a + b);
				gfloat       *re = &self->work[0][(gsize) z * n + x];
				gfloat       *im = &self->work[1][(gsize) z * n + x];
				const gfloat  r = *re;

				*re = c * r - s * *im;
				*im = c * *im + s * r;
			}
		}
	}
	/* and back: with real and imaginary part swapped it goes the other way */
	transform_columns (self, &self->work[1], &self->work[0], &self->work[3], &self->work[2]);
	transpose (n, self->work[0], self->work[2]);
	transpose (n, self->work[1], self->work[3]);
	transform_columns (self, &self->work[3], &self->work[2], &self->work[1], &self->work[0]);
	for (i = 0; i < all; i++)
	{
		self->work[2][i] *= scale;
		self->work[3][i] *= scale;
	}
	t = self->height;
	self->height = self->work[2];
	self->work[2] = t;
	t = self->potential;
	self->potential = self->work[3];
	self->work[3] = t;

	/* height is still what a hull feels: that is what breaks and fades */
	self->broke = find_breaking (n, 0.5f / self->cell, self->height, self->breaking);
	if (self->broke)
	{
		break_waves (self, self->height, self->work[0]);
		break_waves (self, self->potential, self->work[0]);
	}
	{
		/* Only differences of the potential mean anything.  Outside it is 0; faded
		 * from another level it would draw water in from all sides. */
		gdouble outside = 0.0;

		for (i = 0; i < n; i++)
			outside += (gdouble) self->potential[i] + self->potential[i * n];
		shift_level (all, self->potential, (gfloat) (-0.05 * outside / n));
	}
	for (z = 0; z < n; z++)
		fade_row (n, self->fade, self->fade[z], self->height + (gsize) z * n, self->potential + (gsize) z * n);
	add_press (all, self->height, self->press, -1.0f);
	self->serial++;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_sea_patch_finalize (GObject *object)
{
	LrgSeaPatch *self = LRG_SEA_PATCH (object);
	guint        i;

	g_free (self->height);
	g_free (self->potential);
	g_free (self->press);
	g_free (self->before);
	g_free (self->breaking);
	g_free (self->fade);
	g_free (self->turn);
	g_free (self->keep);
	g_free (self->swing);
	g_free (self->twist);
	for (i = 0; i < 4; i++)
		g_free (self->work[i]);
	g_hash_table_unref (self->held);
	G_OBJECT_CLASS (lrg_sea_patch_parent_class)->finalize (object);
}

static void
lrg_sea_patch_class_init (LrgSeaPatchClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_sea_patch_finalize;
}

static void
lrg_sea_patch_init (LrgSeaPatch *self)
{
	self->depth = 1000.0f;
	self->density = 1025.0f;
	self->calm = TRUE;
	self->decay = 1.0f;
	self->held = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
}

LrgSeaPatch *
lrg_sea_patch_new (guint  n_cells,
                   gfloat cell)
{
	LrgSeaPatch *self = g_object_new (LRG_TYPE_SEA_PATCH, NULL);
	gsize        all;
	guint        edge;
	guint        i;

	self->n = 64;
	while (self->n < n_cells && self->n < 512)
		self->n *= 2;
	self->cell = isfinite (cell) ? CLAMP (cell, 0.02f, 32.0f) : 0.5f;
	all = (gsize) self->n * self->n;
	self->height = g_new0 (gfloat, all);
	self->potential = g_new0 (gfloat, all);
	self->press = g_new0 (gfloat, all);
	self->before = g_new0 (gfloat, all);
	self->breaking = g_new0 (gfloat, all);
	self->keep = g_new (gfloat, all);
	self->swing = g_new (gfloat, all);
	self->twist = g_new (gfloat, all);
	for (i = 0; i < 4; i++)
		self->work[i] = g_new0 (gfloat, all);
	self->turn = g_new (gfloat, 2 * self->n);
	for (i = 0; i < self->n; i++)
	{
		self->turn[2 * i] = (gfloat) cos (TAU * i / self->n);
		self->turn[2 * i + 1] = (gfloat) -sin (TAU * i / self->n);
	}
	/* Out at the sides, slowly at first: what begins at once or is strong sends
	 * long waves back.  The width, the strength and the power are the best of
	 * those tried with rings of 4 to 32 m in a square of 64 m.  The square
	 * repeats itself to the transform, so what one side leaves meets the fading
	 * of the other too. */
	self->fade = g_new (gfloat, self->n);
	edge = self->n / 5;
	for (i = 0; i < self->n; i++)
	{
		const guint   in = MIN (i, self->n - 1 - i);
		const gdouble u = in < edge ? 1.0 - ((gdouble) in + 0.5) / edge : 0.0;

		self->fade[i] = (gfloat) exp (-STEP * 1.4 * sqrt (GRAVITY / (edge * self->cell)) * pow (u, 2.5));
	}
	self->corner[0] = self->corner[1] = -(gint64) (self->n / 2);
	return self;
}

guint
lrg_sea_patch_get_n_cells (LrgSeaPatch *self)
{
	g_return_val_if_fail (LRG_IS_SEA_PATCH (self), 0);
	return self->n;
}

gfloat
lrg_sea_patch_get_cell_size (LrgSeaPatch *self)
{
	g_return_val_if_fail (LRG_IS_SEA_PATCH (self), 0.0f);
	return self->cell;
}

void
lrg_sea_patch_set_water (LrgSeaPatch *self,
                         gfloat       depth,
                         gfloat       density)
{
	g_return_if_fail (LRG_IS_SEA_PATCH (self));
	if (isfinite (density) && density > 1.0f)
		self->density = density;
	if (isnan (depth))
		return;
	depth = CLAMP (depth, 0.05f, 20000.0f);
	/* over a ground that rises slowly the tables need not follow every step */
	if (self->tables && fabsf (depth - self->depth) < 0.05f * self->depth)
		return;
	self->depth = depth;
	self->tables = FALSE;
}

void
lrg_sea_patch_set_current (LrgSeaPatch *self,
                           gfloat       x,
                           gfloat       z)
{
	g_return_if_fail (LRG_IS_SEA_PATCH (self));
	if (!isfinite (x) || !isfinite (z))
		return;
	self->current[0] = CLAMP (x, -50.0f, 50.0f);
	self->current[1] = CLAMP (z, -50.0f, 50.0f);
}

static void
shift (gfloat *field,
       guint   n,
       gint64  dx,
       gint64  dz)
{
	guint row;

	if (ABS (dx) >= (gint64) n || ABS (dz) >= (gint64) n)
	{
		memset (field, 0, (gsize) n * n * sizeof (gfloat));
		return;
	}
	for (row = 0; row < n; row++)
	{
		const gint64 z = dz >= 0 ? (gint64) row : (gint64) n - 1 - row;
		const gint64 from = z + dz;
		gfloat      *to = field + z * n;
		const gsize  keep = (gsize) ((gint64) n - ABS (dx));

		if (from < 0 || from >= (gint64) n)
		{
			memset (to, 0, n * sizeof (gfloat));
			continue;
		}
		if (dx >= 0)
		{
			memmove (to, field + from * n + dx, keep * sizeof (gfloat));
			memset (to + keep, 0, (gsize) dx * sizeof (gfloat));
		}
		else
		{
			memmove (to - dx, field + from * n, keep * sizeof (gfloat));
			memset (to, 0, (gsize) -dx * sizeof (gfloat));
		}
	}
}

void
lrg_sea_patch_move_to (LrgSeaPatch *self,
                       gdouble      x,
                       gdouble      z)
{
	gint64 to[2];
	gint64 by[2];

	g_return_if_fail (LRG_IS_SEA_PATCH (self));
	if (!(fabs (x) < 1e12) || !(fabs (z) < 1e12))
		return;
	to[0] = (gint64) floor (x / self->cell + 0.5) - (gint64) (self->n / 2);
	to[1] = (gint64) floor (z / self->cell + 0.5) - (gint64) (self->n / 2);
	by[0] = to[0] - self->corner[0];
	by[1] = to[1] - self->corner[1];
	/* a player who stands on the edge of a cell does not move it to and fro */
	if (self->placed && ABS (by[0]) < 2 && ABS (by[1]) < 2)
		return;
	self->placed = TRUE;
	self->corner[0] = to[0];
	self->corner[1] = to[1];
	if (self->calm)
		return;
	shift (self->height, self->n, by[0], by[1]);
	shift (self->potential, self->n, by[0], by[1]);
	shift (self->press, self->n, by[0], by[1]);
	shift (self->before, self->n, by[0], by[1]);
	shift (self->breaking, self->n, by[0], by[1]);
}

void
lrg_sea_patch_get_corner (LrgSeaPatch *self,
                          gdouble     *out_x,
                          gdouble     *out_z)
{
	g_return_if_fail (LRG_IS_SEA_PATCH (self));
	if (out_x != NULL)
		*out_x = (gdouble) self->corner[0] * self->cell;
	if (out_z != NULL)
		*out_z = (gdouble) self->corner[1] * self->cell;
}

/* Whether any of it is in the square: elsewhere it makes no waves. */
static gboolean
is_inside (LrgSeaPatch *self,
           gdouble      x,
           gdouble      z)
{
	const gdouble cx = x / self->cell - (gdouble) self->corner[0];
	const gdouble cz = z / self->cell - (gdouble) self->corner[1];

	return cx > 0.0 && cz > 0.0 && cx < (gdouble) self->n - 1.0 && cz < (gdouble) self->n - 1.0;
}

static void
wake (LrgSeaPatch *self)
{
	self->calm = FALSE;
	self->quiet = 0;
}

void
lrg_sea_patch_hold (LrgSeaPatch *self,
                    guint64      key,
                    gdouble      x,
                    gdouble      z,
                    gfloat       half_length,
                    gfloat       half_width,
                    gfloat       heading,
                    gfloat       volume)
{
	Held *h;

	g_return_if_fail (LRG_IS_SEA_PATCH (self));
	h = g_hash_table_lookup (self->held, &key);
	if (!isfinite (x) || !isfinite (z) || !isfinite (half_length) || !isfinite (half_width) || !isfinite (heading) || !isfinite (volume) ||
	    volume <= 0.0f)
	{
		if (h != NULL)
		{
			g_hash_table_remove (self->held, &key);
			wake (self);
		}
		return;
	}
	if (h == NULL)
	{
		h = g_new0 (Held, 1);
		g_hash_table_insert (self->held, g_memdup2 (&key, sizeof key), h);
		wake (self);
	}
	else if (fabs (h->at[0] - x) + fabs (h->at[1] - z) > 1e-4 || fabsf (h->volume - volume) > 1e-4f * volume)
		wake (self);
	h->at[0] = x;
	h->at[1] = z;
	h->half[0] = CLAMP (half_length, 0.0f, 1e4f);
	h->half[1] = CLAMP (half_width, 0.0f, 1e4f);
	h->way[0] = cosf (heading);
	h->way[1] = sinf (heading);
	/* no deeper than the square is wide: nonsense stays finite */
	h->volume = MIN (volume, 4.0f * MAX (h->half[0], 1.5f * self->cell) * MAX (h->half[1], 1.5f * self->cell) * (gfloat) self->n * self->cell);
}

void
lrg_sea_patch_push (LrgSeaPatch *self,
                    gdouble      x,
                    gdouble      z,
                    gfloat       radius,
                    gfloat       impulse,
                    gfloat       volume)
{
	Held h;

	g_return_if_fail (LRG_IS_SEA_PATCH (self));
	if (!isfinite (radius) || !isfinite (impulse) || !isfinite (volume) || !isfinite (x) || !isfinite (z) || (impulse == 0.0f && volume == 0.0f) ||
	    !is_inside (self, x, z))
		return;
	h.at[0] = x;
	h.at[1] = z;
	h.half[0] = h.half[1] = CLAMP (radius, 0.0f, 0.25f * (gfloat) self->n * self->cell);
	h.way[0] = 1.0f;
	h.way[1] = 0.0f;
	h.volume = 0.0f;
	h.slant[0] = h.slant[1] = 0.0f;
	wake (self);
	{
		/* linear waves know no hole deeper than wide */
		const gdouble r = MAX (h.half[0], 1.5f * self->cell);
		const gdouble most = 2.0 * r * r * r;

		if (volume != 0.0f)
			stamp (self, self->height, &h, CLAMP ((gdouble) volume, -most, most));
		if (impulse != 0.0f)
			stamp (self, self->potential, &h, -CLAMP ((gdouble) impulse / self->density, -most * 5.0, most * 5.0));
	}
}

guint
lrg_sea_patch_advance (LrgSeaPatch *self,
                       gdouble      dt)
{
	guint steps = 0;

	g_return_val_if_fail (LRG_IS_SEA_PATCH (self), 0);
	if (!(dt > 0.0))
		return 0;
	self->left += MIN (dt, 0.25);
	while (self->left > STEP * 0.999)
	{
		self->left -= STEP;
		if (self->calm)
			continue;
		if (!self->tables)
			make_tables (self);
		step (self);
		steps++;
		if (self->serial % 32 == 0)
		{
			gfloat most = 0.0f;
			gsize  i;

			for (i = 0; i < (gsize) self->n * self->n; i++)
				most = MAX (most, fabsf (self->height[i] + self->press[i]));
			if (!isfinite (most))
			{
				/* never seen; but a level does not have to live with it */
				memset (self->height, 0, (gsize) self->n * self->n * sizeof (gfloat));
				memset (self->potential, 0, (gsize) self->n * self->n * sizeof (gfloat));
				most = 0.0f;
			}
			self->quiet = most < 1e-4f ? self->quiet + 1 : 0;
			if (self->quiet > 3)
			{
				self->calm = TRUE;
				self->broke = FALSE;
				memset (self->potential, 0, (gsize) self->n * self->n * sizeof (gfloat));
			}
		}
	}
	return steps;
}

gboolean
lrg_sea_patch_sample (LrgSeaPatch *self,
                      gdouble      x,
                      gdouble      z,
                      gfloat       deep,
                      gfloat      *out_height,
                      gfloat      *out_felt,
                      gfloat      *out_velocity)
{
	gdouble      cx, cz;
	gsize        at;
	gfloat       u, v;
	gfloat       w[4];
	const gfloat *h, *p;

	g_return_val_if_fail (LRG_IS_SEA_PATCH (self), FALSE);
	if (out_height != NULL)
		*out_height = 0.0f;
	if (out_felt != NULL)
		*out_felt = 0.0f;
	if (out_velocity != NULL)
		memset (out_velocity, 0, 3 * sizeof (gfloat));
	if (!isfinite (x) || !isfinite (z))
		return FALSE;
	cx = x / self->cell - (gdouble) self->corner[0];
	cz = z / self->cell - (gdouble) self->corner[1];
	if (!(cx >= 1.0 && cz >= 1.0 && cx < (gdouble) self->n - 3.0 && cz < (gdouble) self->n - 3.0))
		return FALSE;
	at = (gsize) cz * self->n + (gsize) cx;
	u = (gfloat) (cx - floor (cx));
	v = (gfloat) (cz - floor (cz));
	w[0] = (1.0f - u) * (1.0f - v);
	w[1] = u * (1.0f - v);
	w[2] = (1.0f - u) * v;
	w[3] = u * v;
	h = self->height;
	p = self->press;
	{
		const gsize n = self->n;
		const gfloat height = w[0] * h[at] + w[1] * h[at + 1] + w[2] * h[at + n] + w[3] * h[at + n + 1];

		if (out_height != NULL)
			*out_height = height;
		if (out_felt != NULL)
			*out_felt = height + w[0] * p[at] + w[1] * p[at + 1] + w[2] * p[at + n] + w[3] * p[at + n + 1];
		if (out_velocity != NULL && !self->calm)
		{
			const gfloat *f = self->potential;
			const gfloat *b = self->before;
			const gfloat  share = expf (-MIN (self->decay * MAX (deep, 0.0f), 50.0f));
			gfloat        s[3] = { 0.0f, 0.0f, 0.0f };
			guint         i;

			for (i = 0; i < 4; i++)
			{
				const gsize c = at + (i & 1u) + (i >> 1) * n;

				s[0] += w[i] * (f[c + 1] - f[c - 1]);
				s[1] += w[i] * (h[c] - b[c]);
				s[2] += w[i] * (f[c + n] - f[c - n]);
			}
			out_velocity[0] = share * s[0] * 0.5f / self->cell;
			out_velocity[1] = share * s[1] * (gfloat) (1.0 / STEP);
			out_velocity[2] = share * s[2] * 0.5f / self->cell;
		}
	}
	return TRUE;
}

const gfloat *
lrg_sea_patch_get_heights (LrgSeaPatch *self,
                           gsize       *out_n)
{
	g_return_val_if_fail (LRG_IS_SEA_PATCH (self), NULL);
	if (out_n != NULL)
		*out_n = (gsize) self->n * self->n;
	return self->height;
}

gdouble
lrg_sea_patch_get_energy (LrgSeaPatch *self)
{
	const gdouble side = LRG_IS_SEA_PATCH (self) ? (gdouble) self->n * self->cell : 1.0;
	gdouble       lying = 0.0;
	gdouble       moving = 0.0;
	guint         x, z;

	g_return_val_if_fail (LRG_IS_SEA_PATCH (self), 0.0);
	to_waves (self);
	/* Parseval: h and f are the two halves of what was transformed */
	for (z = 0; z < self->n; z++)
	{
		const gdouble kz = TAU / side * (gdouble) (z <= self->n / 2 ? (gint) z : (gint) z - (gint) self->n);
		const gsize   row = (gsize) z * self->n;
		const gsize   other = (gsize) ((self->n - z) % self->n) * self->n;

		for (x = 0; x < self->n; x++)
		{
			const gdouble kx = TAU / side * (gdouble) (x <= self->n / 2 ? (gint) x : (gint) x - (gint) self->n);
			const gdouble k = hypot (kx, kz);
			const gsize   at = row + x;
			const gsize   mt = other + (self->n - x) % self->n;
			const gdouble hr = 0.5 * ((gdouble) self->work[2][at] + self->work[2][mt]);
			const gdouble hi = 0.5 * ((gdouble) self->work[3][at] - self->work[3][mt]);
			const gdouble fr = 0.5 * ((gdouble) self->work[3][at] + self->work[3][mt]);
			const gdouble fi = -0.5 * ((gdouble) self->work[2][at] - self->work[2][mt]);

			lying += GRAVITY * (hr * hr + hi * hi);
			moving += k * tanh (MIN (k * self->depth, 50.0)) * (fr * fr + fi * fi);
		}
	}
	return 0.5 * self->density * (lying + moving) * (gdouble) self->cell * self->cell / ((gdouble) self->n * self->n);
}

gboolean
lrg_sea_patch_is_calm (LrgSeaPatch *self)
{
	g_return_val_if_fail (LRG_IS_SEA_PATCH (self), TRUE);
	return self->calm;
}

void
_lrg_sea_patch_tilt (LrgSeaPatch  *self,
                     guint64       key,
                     const gfloat *tilt,
                     gfloat        waterplane)
{
	Held *h = g_hash_table_lookup (self->held, &key);
	guint k;

	if (h == NULL || !isfinite (tilt[0]) || !isfinite (tilt[1]) || !isfinite (waterplane))
		return;
	/* between the barrels of a raft there is water, in a hull there is none */
	h->afloat = waterplane > 0.8f * 4.0f * h->half[0] * h->half[1];
	for (k = 0; k < 2; k++)
	{
		const gfloat slant = -CLAMP (tilt[k], -1.0f, 1.0f) * waterplane;

		if (fabsf (slant - h->slant[k]) > 1e-3f)
			wake (self);
		h->slant[k] = slant;
	}
}

guint
_lrg_sea_patch_get_outlines (LrgSeaPatch *self,
                             gdouble      (*out)[6],
                             guint        most)
{
	GHashTableIter iter;
	gpointer       value;
	guint          n = 0;

	g_hash_table_iter_init (&iter, self->held);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		const Held   *h = value;
		const gdouble area = (gdouble) h->half[0] * h->half[1];
		guint         at;

		if (!h->afloat)
			continue;
		for (at = n; at > 0 && out[at - 1][2] * out[at - 1][3] < area; at--)
			if (at < most)
				memcpy (out[at], out[at - 1], sizeof out[at]);
		if (at >= most)
			continue;
		out[at][0] = h->at[0];
		out[at][1] = h->at[1];
		out[at][2] = h->half[0];
		out[at][3] = h->half[1];
		out[at][4] = h->way[0];
		out[at][5] = h->way[1];
		n = MIN (n + 1, most);
	}
	return n;
}

gboolean
_lrg_sea_patch_holds (LrgSeaPatch *self,
                      guint64      key)
{
	return g_hash_table_lookup (self->held, &key) != NULL;
}

/* Where it was held last. */
gboolean
_lrg_sea_patch_where (LrgSeaPatch *self,
                      guint64      key,
                      gdouble     *out)
{
	const Held *h = g_hash_table_lookup (self->held, &key);

	if (h == NULL)
		return FALSE;
	out[0] = h->at[0];
	out[1] = h->at[1];
	return TRUE;
}

gboolean
_lrg_sea_patch_answer (LrgSeaPatch            *self,
                       guint64                 key,
                       const LrgLiquidFloater *floater,
                       gfloat                 *out_force,
                       gfloat                 *out_torque)
{
	const Held   *h = g_hash_table_lookup (self->held, &key);
	const gdouble weight = GRAVITY * self->density;
	const gfloat  waterplane = floater->waterplane;
	const gsize   n = self->n;
	Outline       o;
	gdouble       more;
	gdouble       slant[2];
	gdouble       mean = 0.0;
	gdouble       tilt[2] = { 0.0, 0.0 };
	gdouble       lever[2] = { 0.0, 0.0 };
	gdouble       area;
	guint         k;
	gint          x, z;

	memset (out_force, 0, 3 * sizeof (gfloat));
	memset (out_torque, 0, 3 * sizeof (gfloat));
	if (h == NULL)
		return FALSE;
	if (self->calm || !find_outline (self, h, &o))
		return TRUE;
	/* what it presses now more than it did during the step */
	more = floater->volume - h->volume;
	for (k = 0; k < 2; k++)
		slant[k] = -CLAMP (floater->tilt[k], -1.0f, 1.0f) * waterplane - h->slant[k];
	for (z = MAX (o.lo[1], 1); z <= MIN (o.hi[1], (gint) n - 2); z++)
		for (x = MAX (o.lo[0], 1); x <= MIN (o.hi[0], (gint) n - 2); x++)
		{
			const gsize   at = (gsize) z * n + (gsize) x;
			const gfloat *a = self->height + at;
			const gfloat *b = self->before + at;
			const gfloat *p = self->press + at;
			const gdouble w = weight_at (&o, x, z);
			const gdouble rx = (x - o.middle[0]) * self->cell;
			const gdouble rz = (z - o.middle[1]) * self->cell;
			const gdouble y = 0.5 * ((gdouble) a[0] + b[0]) + p[0] + w * (more + slant[0] * rx + slant[1] * rz) / o.sum;

			mean += w * y;
			tilt[0] += w * (0.5 * ((gdouble) a[1] + b[1] - a[-1] - b[-1]) + p[1] - p[-1]);
			tilt[1] += w * (0.5 * ((gdouble) a[n] + b[n] - a[-(gssize) n] - b[-(gssize) n]) + p[n] - p[-(gssize) n]);
			lever[0] += w * y * rx;
			lever[1] += w * y * rz;
		}
	area = (gdouble) self->cell * self->cell / o.sum;
	out_force[0] = (gfloat) (-weight * h->volume * tilt[0] * area * 0.5 / self->cell);
	out_force[1] = (gfloat) (weight * waterplane * mean * area);
	out_force[2] = (gfloat) (-weight * h->volume * tilt[1] * area * 0.5 / self->cell);
	/* a surface that slants under it turns it */
	out_torque[0] = (gfloat) (-weight * waterplane * lever[1] * area);
	out_torque[2] = (gfloat) (weight * waterplane * lever[0] * area);
	return TRUE;
}

const gfloat *
_lrg_sea_patch_get_breaking (LrgSeaPatch *self)
{
	return self->broke ? self->breaking : NULL;
}

guint
_lrg_sea_patch_get_serial (LrgSeaPatch *self)
{
	return self->serial;
}

void
_lrg_sea_patch_release (LrgSeaPatch *self,
                        gboolean   (*alive) (guint64  key,
                                             gpointer user_data),
                        gpointer     user_data)
{
	GHashTableIter iter;
	gpointer       key;

	g_hash_table_iter_init (&iter, self->held);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		if (!alive (*(const guint64 *) key, user_data))
		{
			g_hash_table_iter_remove (&iter);
			wake (self);
		}
}
