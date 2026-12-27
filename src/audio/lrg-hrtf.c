/* lrg-hrtf.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A measured head.  The responses lie on an icosahedron whose faces are cut in
 * triangles and blown up to a sphere, so the triangle around a direction is
 * found by reckoning and not by looking.  See docs/modules/audio/hrtf-profiles.org.
 *
 * The way from a measurement to a head, for each direction and ear:
 *
 *   1. its spectrum; only the size is kept, as logarithm;
 *   2. its delay: where it fits best to the response of the same size and
 *      minimum phase (Nam, Abel and Smith 2008), below 3.5 kHz, where the ear
 *      goes by time (Andreopoulou and Katz 2017);
 *   3. for each direction of the grid a plane is fitted to the logarithms, and
 *      to the delays, of the nearest six that lie around it;
 *   4. the average over the sphere is taken out (diffuse-field equalisation);
 *   5. minimum phase again, by the cepstrum (Oppenheim and Schafer, 13.5).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-hrtf.h"
#include "lrg-sofa-private.h"
#include "../air/lrg-air-convolver-private.h"
#include "../io/lrg-byte-reader.h"
#include "../io/lrg-byte-writer.h"
#include "../lrg-portable-private.h"

#define DIVISION       (9u)        /* cuts of an edge: 10 x 81 + 2 directions, 7 degrees apart */
#define MOST_DIVISION  (24u)
#define SPECTRUM       (1024u)     /* samples of the transform that makes a response */
#define BINS           (SPECTRUM / 2u + 1u)
#define NEAREST        (6u)
#define MOST_SAMPLES   (16384u)
#define FEWEST_SAMPLES (16u)
#define FEWEST         (16u)       /* directions */
#define MOST           (100000u)     /* a degree apart, all round, are 65000 */
#define MOST_NAME      (1024u)      /* bytes */
#define MOST_ORIGIN    (65536u)
#define DB             (0.11512925465f)   /* logarithm of one decibel */

#define FILE_VERSION   (1u)
#define DIGEST         (32u)

struct _LrgHrtf
{
	GObject  parent_instance;

	gchar   *name;
	gchar   *origin;
	guint    rate;
	guint    n_taps;
	guint    division;
	guint    n_directions;
	gfloat  *directions;       /* [n_directions][3] */
	guint16 *corners;          /* [20][(division + 1)(division + 2) / 2] */
	gfloat  *responses;        /* [n_directions][2][n_taps] */
	gfloat  *delays;           /* [n_directions][2], samples */
};

G_DEFINE_FINAL_TYPE (LrgHrtf, lrg_hrtf, G_TYPE_OBJECT)
G_DEFINE_QUARK (lrg-hrtf-error-quark, lrg_hrtf_error)

/* ==========================================================================
 * The grid
 * ========================================================================== */

/* one half and half the golden section, scaled to length 1 */
#define P (0.52573111211913360603)
#define Q (0.85065080835203993218)

static const gdouble corner[12][3] = {
	{ 0, P, Q }, { 0, P, -Q }, { 0, -P, Q }, { 0, -P, -Q }, { P, Q, 0 }, { P, -Q, 0 },
	{ -P, Q, 0 }, { -P, -Q, 0 }, { Q, 0, P }, { Q, 0, -P }, { -Q, 0, P }, { -Q, 0, -P }
};

static const guint8 face[20][3] = {
	{ 0, 2, 8 }, { 0, 8, 4 }, { 0, 4, 6 }, { 0, 6, 10 }, { 0, 10, 2 }, { 3, 1, 9 }, { 3, 9, 5 }, { 3, 5, 7 }, { 3, 7, 11 }, { 3, 11, 1 },
	{ 1, 4, 9 }, { 9, 4, 8 }, { 9, 8, 5 }, { 5, 8, 2 }, { 5, 2, 7 }, { 7, 2, 10 }, { 7, 10, 11 }, { 11, 10, 6 }, { 11, 6, 1 }, { 1, 6, 4 }
};

/* Row @i (from the first corner) and place @j in it. */
static inline guint
corner_index (guint i,
              guint j)
{
	return i * (i + 1u) / 2u + j;
}

static void
make_grid (LrgHrtf *self)
{
	const guint n = self->division;
	const guint per_face = (n + 1u) * (n + 2u) / 2u;
	const gdouble near_enough = 0.01 / n;
	guint       f, i, j, k;

	self->n_directions = 0;
	self->directions = g_new (gfloat, 3u * (10u * n * n + 2u));
	self->corners = g_new (guint16, 20u * per_face);
	for (f = 0; f < 20u; f++)
		for (i = 0; i <= n; i++)
			for (j = 0; j <= i; j++)
			{
				const gdouble a = (gdouble) (n - i) / n;
				const gdouble b = (gdouble) (i - j) / n;
				const gdouble c = (gdouble) j / n;
				gdouble       d[3], length = 0.0;

				for (k = 0; k < 3u; k++)
				{
					d[k] = a * corner[face[f][0]][k] + b * corner[face[f][1]][k] + c * corner[face[f][2]][k];
					length += d[k] * d[k];
				}
				length = sqrt (length);
				for (k = 0; k < self->n_directions; k++)
				{
					const gfloat *have = self->directions + 3u * k;

					if (fabs (have[0] - d[0] / length) < near_enough && fabs (have[1] - d[1] / length) < near_enough
					    && fabs (have[2] - d[2] / length) < near_enough)
						break;
				}
				if (k == self->n_directions)
				{
					self->directions[3u * k] = (gfloat) (d[0] / length);
					self->directions[3u * k + 1u] = (gfloat) (d[1] / length);
					self->directions[3u * k + 2u] = (gfloat) (d[2] / length);
					self->n_directions++;
				}
				self->corners[f * per_face + corner_index (i, j)] = (guint16) k;
			}
	g_assert (self->n_directions == 10u * n * n + 2u);
}

/* The three directions around one, and how much of each. */
static void
find_triangle (LrgHrtf *self,
               gfloat   x,
               gfloat   y,
               gfloat   z,
               guint   *index,
               gfloat  *part)
{
	const guint    n = self->division;
	const guint16 *corners;
	const gdouble *a, *b, *c;
	const gdouble  most = MAX (fabs (x), MAX (fabs (y), fabs (z)));
	gdouble        d[3], wa, wb, wc, sum, best = -G_MAXDOUBLE, u, v;
	guint          f, on = 0, i, j;

	if (!(most > 0.0) || !isfinite (x) || !isfinite (y) || !isfinite (z))
	{
		d[0] = d[1] = 0.0;
		d[2] = -1.0;
	}
	else
	{
		d[0] = x / most;
		d[1] = y / most;
		d[2] = z / most;
	}
	for (f = 0; f < 20u; f++)
	{
		gdouble dot = 0.0;

		for (i = 0; i < 3u; i++)
			dot += d[i] * (corner[face[f][0]][i] + corner[face[f][1]][i] + corner[face[f][2]][i]);
		if (dot > best)
		{
			best = dot;
			on = f;
		}
	}
	a = corner[face[on][0]];
	b = corner[face[on][1]];
	c = corner[face[on][2]];
	/* d = wa a + wb b + wc c, by Cramer's rule; the common divisor does not matter */
#define DET(p, q, r) ((p)[0] * ((q)[1] * (r)[2] - (q)[2] * (r)[1]) - (p)[1] * ((q)[0] * (r)[2] - (q)[2] * (r)[0]) \
                      + (p)[2] * ((q)[0] * (r)[1] - (q)[1] * (r)[0]))
	wa = DET (d, b, c);
	wb = DET (a, d, c);
	wc = DET (a, b, d);
#undef DET
	sum = wa + wb + wc;
	wb = CLAMP (wb / sum, 0.0, 1.0);
	wc = CLAMP (wc / sum, 0.0, 1.0 - wb);
	/* rows count from corner a: in row u + ..., v along it */
	u = (wb + wc) * n;
	v = wc * n;
	i = MIN ((guint) u, n - 1u);
	j = MIN ((guint) v, i);
	u -= i;
	v -= j;
	corners = self->corners + on * ((n + 1u) * (n + 2u) / 2u);
	if (v <= u)
	{
		/* (i, j), (i + 1, j), (i + 1, j + 1) */
		index[0] = corners[corner_index (i, j)];
		index[1] = corners[corner_index (i + 1u, j)];
		index[2] = corners[corner_index (i + 1u, j + 1u)];
		part[0] = (gfloat) (1.0 - u);
		part[1] = (gfloat) (u - v);
		part[2] = (gfloat) v;
	}
	else
	{
		/* (i, j), (i, j + 1), (i + 1, j + 1); not past the end of the row */
		index[0] = corners[corner_index (i, j)];
		index[1] = corners[corner_index (i, MIN (j + 1u, i))];
		index[2] = corners[corner_index (i + 1u, j + 1u)];
		part[0] = (gfloat) (1.0 - v);
		part[1] = (gfloat) (v - u);
		part[2] = (gfloat) u;
	}
}

/* ==========================================================================
 * Spectra
 * ========================================================================== */

typedef struct
{
	guint   size;
	guint   bins;
	AirFft *fft;
	gfloat *time;
	gfloat *re;
	gfloat *im;
	gfloat *work;
} Bench;

static Bench *
bench_new (guint size)
{
	Bench *bench = g_new0 (Bench, 1);

	bench->size = size;
	bench->bins = size / 2u + 1u;
	bench->fft = _lrg_air_fft_new (size);
	bench->time = g_new0 (gfloat, size);
	bench->re = g_new0 (gfloat, bench->bins);
	bench->im = g_new0 (gfloat, bench->bins);
	bench->work = g_new0 (gfloat, 2u * size);
	return bench;
}

static void
bench_free (Bench *bench)
{
	if (bench == NULL)
		return;
	_lrg_air_fft_free (bench->fft);
	g_free (bench->time);
	g_free (bench->re);
	g_free (bench->im);
	g_free (bench->work);
	g_free (bench);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Bench, bench_free)

/* The logarithm of the size of each part of @samples, whose spectrum is left in
 * the bench.  FALSE for silence. */
static gboolean
size_of (Bench        *bench,
         const gfloat *samples,
         guint         n,
         gfloat       *size)
{
	gfloat most = 0.0f;
	guint  i;

	memset (bench->time, 0, bench->size * sizeof (gfloat));
	memcpy (bench->time, samples, MIN (n, bench->size) * sizeof (gfloat));
	_lrg_air_fft_forward (bench->fft, bench->time, bench->re, bench->im, bench->work);
	for (i = 0; i < bench->bins; i++)
	{
		size[i] = bench->re[i] * bench->re[i] + bench->im[i] * bench->im[i];
		most = MAX (most, size[i]);
	}
	if (!(most > 1e-20f) || !isfinite (most))
		return FALSE;
	/* nothing is more than 80 dB below the loudest: that is noise */
	for (i = 0; i < bench->bins; i++)
		size[i] = 0.5f * logf (MAX (size[i], 1e-8f * most));
	return TRUE;
}

/* From the logarithm of the size to the spectrum of minimum phase, in the bench:
 * the cepstrum of what lies before 0 is folded over to after it. */
static void
minimum_phase (Bench        *bench,
               const gfloat *size)
{
	const guint half = bench->size / 2u;
	guint       i;

	memcpy (bench->re, size, bench->bins * sizeof (gfloat));
	memset (bench->im, 0, bench->bins * sizeof (gfloat));
	_lrg_air_fft_inverse (bench->fft, bench->re, bench->im, bench->time, bench->work);
	for (i = 1; i < half; i++)
	{
		bench->time[i] *= 2.0f;
		bench->time[half + i] = 0.0f;
	}
	_lrg_air_fft_forward (bench->fft, bench->time, bench->re, bench->im, bench->work);
	for (i = 0; i < bench->bins; i++)
	{
		const gfloat much = expf (bench->re[i]);
		const gfloat turn = bench->im[i];

		bench->re[i] = much * cosf (turn);
		bench->im[i] = much * sinf (turn);
	}
}

/* The response of minimum phase with that size, @n samples of it. */
static void
make_response (Bench        *bench,
               const gfloat *size,
               guint         n,
               gfloat       *response)
{
	const guint fade = n / 4u;
	guint       i;

	minimum_phase (bench, size);
	_lrg_air_fft_inverse (bench->fft, bench->re, bench->im, bench->time, bench->work);
	memcpy (response, bench->time, n * sizeof (gfloat));
	/* it is cut off gently */
	for (i = 0; i < fade; i++)
		response[n - fade + i] *= 0.5f + 0.5f * cosf ((gfloat) G_PI * (i + 1u) / (fade + 1u));
}

/* Of a spectrum with @bins up to half of @rate, the value at @frequency; above
 * the last it stays. */
static gfloat
value_at (const gfloat *values,
          guint         bins,
          gdouble       rate,
          gdouble       frequency)
{
	const gdouble at = frequency / (0.5 * rate) * (bins - 1u);
	const guint   i = at >= bins - 1u ? bins - 1u : (guint) at;

	if (i + 1u >= bins)
		return values[bins - 1u];
	return values[i] + (gfloat) (at - i) * (values[i + 1u] - values[i]);
}

/* By how many samples @samples come after the response of minimum phase that has
 * the same size: the highest point of what both have in common. */
static gfloat
delay_of (Bench        *bench,
          const gfloat *size,
          gdouble       rate,
          gfloat       *re,
          gfloat       *im)
{
	const guint n = bench->size;
	gfloat      before, at, after, bend;
	guint       i, best = 0;

	memcpy (re, bench->re, bench->bins * sizeof (gfloat));
	memcpy (im, bench->im, bench->bins * sizeof (gfloat));
	minimum_phase (bench, size);
	for (i = 0; i < bench->bins; i++)
	{
		const gdouble r = i * rate / n / 3500.0;
		const gfloat  low = (gfloat) (1.0 / (1.0 + r * r * r * r * r * r * r * r));
		const gfloat  a = re[i] * bench->re[i] + im[i] * bench->im[i];
		const gfloat  b = im[i] * bench->re[i] - re[i] * bench->im[i];

		re[i] = low * a;
		im[i] = low * b;
	}
	_lrg_air_fft_inverse (bench->fft, re, im, bench->time, bench->work);
	for (i = 1; i < n; i++)
		if (bench->time[i] > bench->time[best])
			best = i;
	/* the top of a parabola through three */
	before = bench->time[(best + n - 1u) % n];
	at = bench->time[best];
	after = bench->time[(best + 1u) % n];
	bend = before - 2.0f * at + after;
	return (best > n / 2u ? (gfloat) best - n : (gfloat) best) + (bend < 0.0f ? 0.5f * (before - after) / bend : 0.0f);
}

/* ==========================================================================
 * Measurements
 * ========================================================================== */

typedef struct
{
	guint  n;
	guint  index[NEAREST];
	gfloat part[NEAREST];
} Mix;

/* How much of which measurements makes what would be measured from @to: a plane
 * is laid through the nearest, and those farther off count less. */
static void
mix_nearest (const gfloat *directions,
             guint         n_directions,
             const gfloat *to,
             Mix          *mix)
{
	gfloat  dots[NEAREST];
	gfloat  east[3], north[3];
	gdouble m[6] = { 0 };           /* 1, x, y, xx, xy, yy */
	gdouble reach, det, c0, c1, c2, sum = 0.0, much = 0.0;
	gdouble x[NEAREST], y[NEAREST], w[NEAREST];
	guint   i, k;

	/* the nearest first; each that follows must be half as far from those taken
	 * as from @to, or near a pole all would be from one ring of the measurement */
	for (mix->n = 0; mix->n < NEAREST; mix->n++)
	{
		const gfloat last = mix->n > 0 ? dots[mix->n - 1u] : 2.0f;
		gfloat       best = -2.0f;
		guint        on = 0;

		for (i = 0; i < n_directions; i++)
		{
			const gfloat *d = directions + 3u * i;
			const gfloat  dot = d[0] * to[0] + d[1] * to[1] + d[2] * to[2];

			if (dot <= best || dot > last)
				continue;
			for (k = 0; k < mix->n; k++)
			{
				const gfloat *have = directions + 3u * mix->index[k];

				/* squares of the distances are 2 - 2 x these */
				if (1.0f - (d[0] * have[0] + d[1] * have[1] + d[2] * have[2]) < 0.25f * (1.0f - dot) + 1e-7f)
					break;
			}
			if (k == mix->n)
			{
				best = dot;
				on = i;
			}
		}
		if (best < -1.5f)
			break;
		dots[mix->n] = best;
		mix->index[mix->n] = on;
	}
	/* measured right there */
	if (dots[0] > 0.99999997f)
	{
		mix->n = 1;
		mix->part[0] = 1.0f;
		return;
	}
	/* two directions across @to */
	if (fabsf (to[1]) < 0.9f)
	{
		east[0] = to[2];
		east[1] = 0.0f;
		east[2] = -to[0];
	}
	else
	{
		east[0] = 0.0f;
		east[1] = -to[2];
		east[2] = to[1];
	}
	{
		const gfloat length = sqrtf (east[0] * east[0] + east[1] * east[1] + east[2] * east[2]);

		for (k = 0; k < 3u; k++)
			east[k] /= length;
	}
	north[0] = to[1] * east[2] - to[2] * east[1];
	north[1] = to[2] * east[0] - to[0] * east[2];
	north[2] = to[0] * east[1] - to[1] * east[0];
	reach = 1.05 * acos (CLAMP ((gdouble) dots[mix->n - 1u], -1.0, 1.0));
	for (i = 0; i < mix->n; i++)
	{
		const gfloat *d = directions + 3u * mix->index[i];
		const gdouble angle = acos (CLAMP ((gdouble) dots[i], -1.0, 1.0));
		const gdouble e = d[0] * east[0] + d[1] * east[1] + d[2] * east[2];
		const gdouble o = d[0] * north[0] + d[1] * north[1] + d[2] * north[2];
		const gdouble across = sqrt (e * e + o * o);
		const gdouble r = angle / reach;

		x[i] = across > 0.0 ? angle / reach * e / across : 0.0;
		y[i] = across > 0.0 ? angle / reach * o / across : 0.0;
		w[i] = (1.0 - r * r) * (1.0 - r * r);
		m[0] += w[i];
		m[1] += w[i] * x[i];
		m[2] += w[i] * y[i];
		m[3] += w[i] * x[i] * x[i];
		m[4] += w[i] * x[i] * y[i];
		m[5] += w[i] * y[i] * y[i];
	}
	det = m[0] * (m[3] * m[5] - m[4] * m[4]) - m[1] * (m[1] * m[5] - m[4] * m[2]) + m[2] * (m[1] * m[4] - m[3] * m[2]);
	/* they lie on a line, or all to one side of a hole: no plane, the mean */
	c0 = 1.0;
	c1 = c2 = 0.0;
	if (det > 1e-4 * m[0] * m[0] * m[0] && acos (CLAMP ((gdouble) dots[0], -1.0, 1.0)) < G_PI / 12.0)
	{
		c0 = (m[3] * m[5] - m[4] * m[4]) / det;
		c1 = (m[2] * m[4] - m[1] * m[5]) / det;
		c2 = (m[1] * m[4] - m[2] * m[3]) / det;
	}
	for (i = 0; i < mix->n; i++)
	{
		const gdouble part = w[i] * (c0 + c1 * x[i] + c2 * y[i]);

		mix->part[i] = (gfloat) part;
		sum += part;
		much += fabs (part);
	}
	if (much > 1.5 * sum)
	{
		for (i = 0; i < mix->n; i++)
			mix->part[i] = (gfloat) w[i];
		sum = m[0];
	}
	for (i = 0; i < mix->n; i++)
		mix->part[i] /= (gfloat) sum;
}

/* Takes out what all directions have in common, a third of an octave wide.  Below
 * 150 Hz, where few loudspeakers are good enough, each stays as loud as it is
 * there: a level that went anywhere else would bring a phase with it, and with
 * that a wrong time from ear to ear. */
static void
equalise (gfloat *sizes,
          guint   n_directions)
{
	g_autofree gdouble *power = g_new0 (gdouble, BINS + 1u);     /* summed up to each */
	gfloat              common[BINS];
	gdouble             middle = 0.0;
	guint               i, k, n_middle = 0;

	for (k = 0; k < BINS; k++)
	{
		gdouble sum = 0.0;

		for (i = 0; i < 2u * n_directions; i++)
			sum += exp (2.0 * sizes[i * BINS + k]);
		power[k + 1u] = power[k] + sum / (2.0 * n_directions);
	}
	for (k = 0; k < BINS; k++)
	{
		const guint from = (guint) (k * 0.8909);
		const guint to = MIN ((guint) (k * 1.1225) + 1u, BINS);

		common[k] = (gfloat) (0.5 * log ((power[to] - power[from]) / (to - from)));
		if (k * (gdouble) LRG_HRTF_RATE / SPECTRUM > 500.0 && k * (gdouble) LRG_HRTF_RATE / SPECTRUM < 4000.0)
		{
			middle += common[k];
			n_middle++;
		}
	}
	middle /= n_middle;
	for (k = 0; k < BINS; k++)
	{
		const gfloat out = (gfloat) middle + CLAMP (common[k] - (gfloat) middle, -20.0f * DB, 20.0f * DB);

		for (i = 0; i < 2u * n_directions; i++)
			sizes[i * BINS + k] = CLAMP (sizes[i * BINS + k] - out, -60.0f * DB, 40.0f * DB);
	}
	for (i = 0; i < 2u * n_directions; i++)
	{
		const guint  hold = (guint) ceil (150.0 * SPECTRUM / LRG_HRTF_RATE);
		const gfloat level = CLAMP (sizes[i * BINS + hold], -6.0f * DB, 6.0f * DB);

		for (k = 0; k < hold; k++)
			sizes[i * BINS + k] = level;
	}
}

/* Text that a file can hold: UTF-8, and no longer than @most bytes. */
static gchar *
clean_text (const gchar *text,
            gsize        most)
{
	gchar *clean = g_utf8_make_valid (text, -1);

	if (strlen (clean) > most)
		*g_utf8_find_prev_char (clean, clean + most + 1) = '\0';
	return clean;
}

static LrgHrtf *
new_empty (const gchar *name,
           const gchar *origin,
           guint        rate,
           guint        n_taps,
           guint        division)
{
	LrgHrtf *self = g_object_new (LRG_TYPE_HRTF, NULL);

	self->name = clean_text (name, MOST_NAME);
	self->origin = clean_text (origin, MOST_ORIGIN);
	self->rate = rate;
	self->n_taps = n_taps;
	self->division = division;
	make_grid (self);
	self->responses = g_new0 (gfloat, (gsize) self->n_directions * 2u * n_taps);
	self->delays = g_new0 (gfloat, (gsize) self->n_directions * 2u);
	return self;
}

static gboolean
are_finite (const gfloat *values,
            gsize         n)
{
	gsize i;

	for (i = 0; i < n; i++)
		if (!isfinite (values[i]))
			return FALSE;
	return TRUE;
}

LrgHrtf *
lrg_hrtf_new_from_measurements (const gchar   *name,
                                gdouble        rate,
                                guint          n_directions,
                                const gfloat  *directions,
                                guint          n_samples,
                                const gfloat  *responses,
                                const gfloat  *delays,
                                guint          n_taps,
                                GError       **error)
{
	g_autoptr(LrgHrtf)  self = NULL;
	g_autoptr(Bench)    bench = NULL;
	g_autoptr(Bench)    maker = NULL;
	g_autofree gfloat  *units = NULL;
	g_autofree gfloat  *sizes = NULL;       /* [measurement][ear][BINS], when it is used */
	g_autofree gfloat  *late = NULL;        /* seconds */
	g_autofree guint8  *done = NULL;
	g_autofree gfloat  *grid_sizes = NULL;
	g_autofree gfloat  *size = NULL;
	g_autofree gfloat  *re = NULL;
	g_autofree gfloat  *im = NULL;
	gdouble             middle = 0.0;
	guint               length, i, ear, k, m;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (directions != NULL && responses != NULL, NULL);
	g_return_val_if_fail (n_taps >= 32u && n_taps <= LRG_HRTF_MOST_TAPS, NULL);

	if (n_directions < FEWEST || n_directions > MOST)
	{
		g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "%u directions make no head: at least %u are needed",
		             n_directions, FEWEST);
		return NULL;
	}
	if (n_samples < FEWEST_SAMPLES || n_samples > MOST_SAMPLES || !(rate >= 8000.0 && rate <= 400000.0))
	{
		g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "responses of %u samples, %g a second, cannot be used", n_samples, rate);
		return NULL;
	}
	if (!are_finite (directions, 3u * (gsize) n_directions) || !are_finite (responses, 2u * (gsize) n_directions * n_samples)
	    || (delays != NULL && !are_finite (delays, 2u * (gsize) n_directions)))
	{
		g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "there are values that are no numbers");
		return NULL;
	}
	units = g_new (gfloat, 3u * (gsize) n_directions);
	for (i = 0; i < n_directions; i++)
	{
		const gdouble x = directions[3u * i], y = directions[3u * i + 1u], z = directions[3u * i + 2u];
		const gdouble far = sqrt (x * x + y * y + z * z);

		if (!(far > 0.0))
		{
			g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "measurement %u is from no direction", i);
			return NULL;
		}
		units[3u * i] = (gfloat) (x / far);
		units[3u * i + 1u] = (gfloat) (y / far);
		units[3u * i + 2u] = (gfloat) (z / far);
	}

	/* room to be late in, and fine enough steps for the grid */
	for (length = 1024u; length < 2u * n_samples; length *= 2u)
		;
	bench = bench_new (length);
	maker = bench_new (SPECTRUM);
	size = g_new (gfloat, bench->bins);
	re = g_new (gfloat, bench->bins);
	im = g_new (gfloat, bench->bins);
	sizes = g_try_new (gfloat, 2u * (gsize) n_directions * BINS);
	if (sizes == NULL)
	{
		g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "%u directions are more than there is memory for", n_directions);
		return NULL;
	}
	late = g_new0 (gfloat, 2u * (gsize) n_directions);
	done = g_new0 (guint8, n_directions);

	self = new_empty (name, "", LRG_HRTF_RATE, n_taps, DIVISION);
	grid_sizes = g_new0 (gfloat, 2u * (gsize) self->n_directions * BINS);
	for (i = 0; i < self->n_directions; i++)
	{
		Mix mix;

		mix_nearest (units, n_directions, self->directions + 3u * i, &mix);
		for (m = 0; m < mix.n; m++)
		{
			const guint from = mix.index[m];

			for (ear = 0; ear < 2u; ear++)
			{
				const gsize  at = 2u * (gsize) from + ear;
				gfloat      *kept = sizes + at * BINS;
				gfloat      *out = grid_sizes + (2u * (gsize) i + ear) * BINS;

				if (!done[from])
				{
					if (!size_of (bench, responses + at * n_samples, n_samples, size))
					{
						g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "measurement %u is silent at the %s ear", from,
						             ear == 0 ? "left" : "right");
						return NULL;
					}
					late[at] = (gfloat) ((delay_of (bench, size, rate, re, im) + (delays != NULL ? delays[at] : 0.0f)) / rate);
					for (k = 0; k < BINS; k++)
						kept[k] = value_at (size, bench->bins, rate, k * (gdouble) LRG_HRTF_RATE / SPECTRUM);
				}
				for (k = 0; k < BINS; k++)
					out[k] += mix.part[m] * kept[k];
				self->delays[2u * i + ear] += mix.part[m] * late[at] * (gfloat) LRG_HRTF_RATE;
			}
			done[from] = 1;
		}
	}
	equalise (grid_sizes, self->n_directions);
	for (i = 0; i < 2u * self->n_directions; i++)
	{
		make_response (maker, grid_sizes + (gsize) i * BINS, n_taps, self->responses + (gsize) i * n_taps);
		middle += self->delays[i];
	}
	/* the way from the loudspeaker is not the head's */
	middle /= 2.0 * self->n_directions;
	for (i = 0; i < 2u * self->n_directions; i++)
	{
		self->delays[i] -= (gfloat) middle;
		/* 2 ms: a head of more than a metre */
		if (!(fabsf (self->delays[i]) < 0.002f * LRG_HRTF_RATE))
		{
			g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID,
			                     "the ears hear it at times that are too far apart for a head");
			return NULL;
		}
	}
	if (!are_finite (self->responses, 2u * (gsize) self->n_directions * n_taps))
	{
		g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "the measurements make no head");
		return NULL;
	}
	return (LrgHrtf *) g_steal_pointer (&self);
}

/* ==========================================================================
 * SOFA
 * ========================================================================== */

/* A SOFA direction, x to the front, y to the left and z up, as one of ours. */
static void
turn_direction (const gfloat *from,
                gboolean      spherical,
                gfloat       *to)
{
	gdouble x = from[0], y = from[1], z = from[2];

	if (spherical)
	{
		const gdouble azimuth = from[0] * G_PI / 180.0;
		const gdouble elevation = from[1] * G_PI / 180.0;

		x = cos (elevation) * cos (azimuth);
		y = cos (elevation) * sin (azimuth);
		z = sin (elevation);
	}
	to[0] = (gfloat) -y;
	to[1] = (gfloat) z;
	to[2] = (gfloat) -x;
}

static LrgHrtf *
new_from_sofa (GBytes  *bytes,
               guint    n_taps,
               GError **error)
{
	gsize              size = 0;
	const guint8      *data = (const guint8 *) g_bytes_get_data (bytes, &size);
	const gchar       *problem = NULL;
	LrgSofa           *sofa = _lrg_sofa_read (data, size, &problem);
	g_autofree gfloat *directions = NULL;
	g_autofree gfloat *delays = NULL;
	LrgHrtf           *self = NULL;
	gboolean           swapped = FALSE;
	guint              m, r;

	if (sofa == NULL)
	{
		g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_DAMAGED, problem);
		return NULL;
	}
	if (g_strcmp0 (sofa->data_type, "FIR") != 0 || sofa->n_receivers != 2u || sofa->n_emitters != 1u)
	{
		g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_UNSUPPORTED,
		             "it holds %s of the kind %s for %u receivers: only impulse responses (FIR) at two ears can be used",
		             sofa->conventions != NULL ? sofa->conventions : "something", sofa->data_type != NULL ? sofa->data_type : "unknown",
		             sofa->n_receivers);
		goto out;
	}
	if (sofa->n_measurements == 0 || sofa->n_samples == 0 || sofa->n_measurements > MOST || sofa->n_samples > MOST_SAMPLES
	    || sofa->n_responses != (gsize) sofa->n_measurements * 2u * sofa->n_samples
	    || sofa->n_sources != 3u * (gsize) sofa->n_measurements || sofa->n_rates == 0
	    || (sofa->n_delays != 0 && sofa->n_delays != 2u && sofa->n_delays != 2u * (gsize) sofa->n_measurements))
	{
		g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_DAMAGED, "its tables do not have the sizes it tells");
		goto out;
	}
	/* the head looks along x, as in all files known */
	if (sofa->n_view >= 3u)
	{
		gfloat to[3];

		turn_direction (sofa->view, sofa->view_spherical, to);
		if (!(to[2] < 0.0f && fabsf (to[0]) < -0.01f * to[2] && fabsf (to[1]) < -0.01f * to[2]))
		{
			g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_UNSUPPORTED, "the head in it does not look along the x axis");
			goto out;
		}
	}
	if (sofa->n_receiver_values >= 6u && !sofa->receivers_spherical)
		swapped = sofa->receivers[1] < sofa->receivers[4];
	directions = g_new (gfloat, 3u * (gsize) sofa->n_measurements);
	for (m = 0; m < sofa->n_measurements; m++)
		turn_direction (sofa->sources + 3u * m, sofa->sources_spherical, directions + 3u * m);
	if (sofa->n_delays != 0)
	{
		delays = g_new (gfloat, 2u * (gsize) sofa->n_measurements);
		for (m = 0; m < sofa->n_measurements; m++)
			for (r = 0; r < 2u; r++)
				delays[2u * m + r] = sofa->delays[sofa->n_delays == 2u ? r : 2u * m + r];
	}
	{
		const gchar      *listener = sofa->listener != NULL && sofa->listener[0] != '\0' ? sofa->listener : "head";
		g_autofree gchar *origin = NULL;

		self = lrg_hrtf_new_from_measurements (listener, sofa->rates[0], sofa->n_measurements, directions, sofa->n_samples,
		                                       sofa->responses, delays, n_taps, error);
		if (self == NULL)
			goto out;
		if (swapped)
		{
			gfloat *spare = g_new (gfloat, n_taps);

			for (m = 0; m < self->n_directions; m++)
			{
				gfloat      *left = self->responses + 2u * (gsize) m * n_taps;
				const gfloat late = self->delays[2u * m];

				memcpy (spare, left, n_taps * sizeof (gfloat));
				memcpy (left, left + n_taps, n_taps * sizeof (gfloat));
				memcpy (left + n_taps, spare, n_taps * sizeof (gfloat));
				self->delays[2u * m] = self->delays[2u * m + 1u];
				self->delays[2u * m + 1u] = late;
			}
			g_free (spare);
		}
		origin = g_strdup_printf ("%s, %s. License: %s", sofa->database != NULL ? sofa->database : "unknown data set",
		                          sofa->organization != NULL ? sofa->organization : "unknown organization",
		                          sofa->license != NULL ? sofa->license : "not told");
		lrg_hrtf_set_origin (self, origin);
	}
out:
	_lrg_sofa_free (sofa);
	return self;
}

/* ==========================================================================
 * Files
 *
 *   "LRHR"  u32 version  u32 rate  u32 taps  u32 division  u32 directions
 *   u32 length, name   u32 length, origin
 *   for each direction and ear: f32 delay, f32 scale, i16 x taps
 *   SHA-256 of all that
 *
 * Little endian.
 * ========================================================================== */

static void
digest_of (const guint8 *data,
           gsize         size,
           guint8       *digest)
{
	g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
	gsize                length = DIGEST;

	while (size > 0)
	{
		const gsize now = MIN (size, (gsize) 1 << 30);

		g_checksum_update (sum, data, (gssize) now);
		data += now;
		size -= now;
	}
	g_checksum_get_digest (sum, digest, &length);
}

GBytes *
lrg_hrtf_to_bytes (LrgHrtf *self)
{
	g_autoptr(LrgByteWriter) out = NULL;
	guint8                   digest[DIGEST];
	const guint8            *data;
	gsize                    size = 0;
	guint                    i, k;

	g_return_val_if_fail (LRG_IS_HRTF (self), NULL);

	out = lrg_byte_writer_new (LRG_BYTE_ORDER_LITTLE_ENDIAN);
	lrg_byte_writer_write_data (out, (const guint8 *) "LRHR", 4);
	lrg_byte_writer_write_u32 (out, FILE_VERSION);
	lrg_byte_writer_write_u32 (out, self->rate);
	lrg_byte_writer_write_u32 (out, self->n_taps);
	lrg_byte_writer_write_u32 (out, self->division);
	lrg_byte_writer_write_u32 (out, self->n_directions);
	lrg_byte_writer_write_u32 (out, (guint32) strlen (self->name));
	lrg_byte_writer_write_data (out, (const guint8 *) self->name, strlen (self->name));
	lrg_byte_writer_write_u32 (out, (guint32) strlen (self->origin));
	lrg_byte_writer_write_data (out, (const guint8 *) self->origin, strlen (self->origin));
	for (i = 0; i < 2u * self->n_directions; i++)
	{
		const gfloat *response = self->responses + (gsize) i * self->n_taps;
		gfloat        most = 0.0f;

		for (k = 0; k < self->n_taps; k++)
			most = MAX (most, fabsf (response[k]));
		lrg_byte_writer_write_f32 (out, self->delays[i]);
		lrg_byte_writer_write_f32 (out, most);
		for (k = 0; k < self->n_taps; k++)
			lrg_byte_writer_write_u16 (out, (guint16) (gint16) (most > 0.0f ? lrintf (response[k] / most * 32767.0f) : 0));
	}
	data = lrg_byte_writer_get_data (out, &size);
	digest_of (data, size, digest);
	lrg_byte_writer_write_data (out, digest, DIGEST);
	return lrg_byte_writer_to_bytes (out);
}

static gchar *
read_text (LrgByteReader *in,
           gsize          most)
{
	guint32       length = 0;
	const guint8 *text = NULL;

	if (!lrg_byte_reader_read_u32 (in, &length, NULL) || length > most)
		return NULL;
	text = lrg_byte_reader_read_data (in, length, NULL);
	if (text == NULL || !g_utf8_validate_len ((const gchar *) text, length, NULL))
		return NULL;
	return g_strndup ((const gchar *) text, length);
}

static LrgHrtf *
new_from_own (GBytes  *bytes,
              GError **error)
{
	gsize                    size = 0;
	const guint8            *data = (const guint8 *) g_bytes_get_data (bytes, &size);
	g_autoptr(LrgByteReader) in = NULL;
	g_autoptr(LrgHrtf)       self = NULL;
	g_autofree gchar        *name = NULL;
	g_autofree gchar        *origin = NULL;
	guint8                   digest[DIGEST];
	guint32                  version = 0, rate = 0, n_taps = 0, division = 0, n_directions = 0;
	guint                    i, k;

	if (size < 8u + DIGEST)
		goto damaged;
	in = lrg_byte_reader_new (bytes, LRG_BYTE_ORDER_LITTLE_ENDIAN);
	if (!lrg_byte_reader_skip (in, 4, NULL) || !lrg_byte_reader_read_u32 (in, &version, NULL))
		goto damaged;
	if (version != FILE_VERSION)
	{
		g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_UNSUPPORTED, "its version is %u, and only %u can be read", version, FILE_VERSION);
		return NULL;
	}
	digest_of (data, size - DIGEST, digest);
	if (memcmp (digest, data + size - DIGEST, DIGEST) != 0)
		goto damaged;
	if (!lrg_byte_reader_read_u32 (in, &rate, NULL) || !lrg_byte_reader_read_u32 (in, &n_taps, NULL)
	    || !lrg_byte_reader_read_u32 (in, &division, NULL) || !lrg_byte_reader_read_u32 (in, &n_directions, NULL))
		goto damaged;
	if (rate < 8000u || rate > 192000u || n_taps < 32u || n_taps > LRG_HRTF_MOST_TAPS || division < 1u || division > MOST_DIVISION
	    || n_directions != 10u * division * division + 2u)
		goto damaged;
	name = read_text (in, MOST_NAME);
	origin = read_text (in, MOST_ORIGIN);
	if (name == NULL || origin == NULL
	    || lrg_byte_reader_get_remaining (in) != 2u * (gsize) n_directions * (8u + 2u * (gsize) n_taps) + DIGEST)
		goto damaged;
	self = new_empty (name, origin, rate, n_taps, division);
	for (i = 0; i < 2u * n_directions; i++)
	{
		gfloat *response = self->responses + (gsize) i * n_taps;
		gfloat  delay = 0.0f, most = 0.0f;
		gint16  value = 0;

		(void) lrg_byte_reader_read_f32 (in, &delay, NULL);
		(void) lrg_byte_reader_read_f32 (in, &most, NULL);
		if (!(fabsf (delay) < 0.01f * rate) || !(most >= 0.0f && most < 1000.0f))
			goto damaged;
		self->delays[i] = delay;
		for (k = 0; k < n_taps; k++)
		{
			(void) lrg_byte_reader_read_i16 (in, &value, NULL);
			response[k] = value * most / 32767.0f;
		}
	}
	return (LrgHrtf *) g_steal_pointer (&self);

damaged:
	g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_DAMAGED, "it is cut off or damaged");
	return NULL;
}

LrgHrtf *
lrg_hrtf_new_from_bytes (GBytes  *bytes,
                         GError **error)
{
	static const guint8 hdf[8] = { 0x89, 'H', 'D', 'F', '\r', '\n', 0x1a, '\n' };
	const guint8       *data;
	gsize               size = 0;

	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	data = (const guint8 *) g_bytes_get_data (bytes, &size);
	if (size >= 4u && memcmp (data, "LRHR", 4) == 0)
		return new_from_own (bytes, error);
	if (size >= sizeof (hdf) && memcmp (data, hdf, sizeof (hdf)) == 0)
		return new_from_sofa (bytes, LRG_HRTF_TAPS, error);
	g_set_error_literal (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_DAMAGED, "it is neither a .rhrtf nor a SOFA file");
	return NULL;
}

LrgHrtf *
lrg_hrtf_new_from_file (const gchar  *path,
                        GError      **error)
{
	g_autoptr(GBytes) bytes = NULL;
	gchar            *data = NULL;
	gsize             size = 0;
	LrgHrtf          *self;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &size, error))
		return NULL;
	bytes = g_bytes_new_take (data, size);
	self = lrg_hrtf_new_from_bytes (bytes, error);
	if (self == NULL)
		g_prefix_error (error, "%s: ", path);
	return self;
}

gboolean
lrg_hrtf_save (LrgHrtf      *self,
               const gchar  *path,
               GError      **error)
{
	g_autoptr(GBytes) bytes = NULL;
	gconstpointer     data;
	gsize             size = 0;

	g_return_val_if_fail (LRG_IS_HRTF (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	bytes = lrg_hrtf_to_bytes (self);
	data = g_bytes_get_data (bytes, &size);
	return g_file_set_contents (path, (const gchar *) data, (gssize) size, error);
}

/* ==========================================================================
 * By name
 * ========================================================================== */

/* Where heads may lie, the first counts most. */
static GPtrArray *
find_folders (void)
{
	GPtrArray           *folders = g_ptr_array_new_with_free_func (g_free);
	const gchar * const *system = g_get_system_data_dirs ();
	const gchar         *wanted = g_getenv ("LRG_HRTF_PATH");
	g_autofree gchar    *exe = lrg_portable_exe_path ();
	guint                i;

	if (wanted != NULL)
	{
		g_auto(GStrv) parts = g_strsplit (wanted, G_SEARCHPATH_SEPARATOR_S, -1);

		for (i = 0; parts[i] != NULL; i++)
			if (parts[i][0] != '\0')
				g_ptr_array_add (folders, g_strdup (parts[i]));
	}
	g_ptr_array_add (folders, g_build_filename (g_get_user_data_dir (), "libregnum", "hrtf", NULL));
	if (exe != NULL)
	{
		g_autofree gchar *here = g_path_get_dirname (exe);

		/* beside a game that was handed out, or in the tree it was built in */
		g_ptr_array_add (folders, g_build_filename (here, "hrtf", NULL));
		for (i = 0; i < 5u; i++)
		{
			gchar *up = g_path_get_dirname (here);

			g_ptr_array_add (folders, g_build_filename (here, "data", "hrtf", NULL));
			g_ptr_array_add (folders, g_build_filename (here, "share", "libregnum", "hrtf", NULL));
			g_free (here);
			here = up;
		}
	}
#ifdef LRG_DATADIR
	g_ptr_array_add (folders, g_build_filename (LRG_DATADIR, "libregnum", "hrtf", NULL));
#endif
	for (i = 0; system != NULL && system[i] != NULL; i++)
		g_ptr_array_add (folders, g_build_filename (system[i], "libregnum", "hrtf", NULL));
	return folders;
}

LrgHrtf *
lrg_hrtf_new_named (const gchar  *name,
                    GError      **error)
{
	g_autoptr(GPtrArray) folders = NULL;
	g_autofree gchar    *file = NULL;
	guint                i;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	/* a name, not a way out of the folder */
	if (name[0] != '\0' && name[0] != '.' && strpbrk (name, "/\\:") == NULL)
	{
		folders = find_folders ();
		file = g_strconcat (name, ".rhrtf", NULL);
		for (i = 0; i < folders->len; i++)
		{
			g_autofree gchar *path = g_build_filename ((const gchar *) g_ptr_array_index (folders, i), file, NULL);

			if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
				return lrg_hrtf_new_from_file (path, error);
		}
	}
	g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_NOT_FOUND, "there is no head called \"%s\"", name);
	return NULL;
}

static gint
by_name (gconstpointer a,
         gconstpointer b)
{
	return strcmp (*(const gchar * const *) a, *(const gchar * const *) b);
}

GStrv
lrg_hrtf_list_names (void)
{
	g_autoptr(GPtrArray)  folders = find_folders ();
	g_autoptr(GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);
	GPtrArray            *names = g_ptr_array_new ();
	guint                 i;

	for (i = 0; i < folders->len; i++)
	{
		g_autoptr(GDir) dir = g_dir_open ((const gchar *) g_ptr_array_index (folders, i), 0, NULL);
		const gchar    *file;

		while (dir != NULL && (file = g_dir_read_name (dir)) != NULL)
			if (file[0] != '.' && g_str_has_suffix (file, ".rhrtf"))
			{
				gchar *name = g_strndup (file, strlen (file) - strlen (".rhrtf"));

				if (g_hash_table_add (seen, name))
					g_ptr_array_add (names, name);
				else
					g_free (name);
			}
	}
	g_ptr_array_sort (names, by_name);
	g_ptr_array_add (names, NULL);
	return (GStrv) g_ptr_array_free (names, FALSE);
}

/* ==========================================================================
 * The head
 * ========================================================================== */

LrgHrtf *
lrg_hrtf_resampled (LrgHrtf *self,
                    guint    rate)
{
	g_autoptr(Bench) bench = NULL;
	gfloat           size[BINS];
	gfloat           fresh[BINS];
	LrgHrtf         *other;
	guint            n_taps, i, k;

	g_return_val_if_fail (LRG_IS_HRTF (self), NULL);
	g_return_val_if_fail (rate >= 8000u && rate <= 192000u, NULL);

	if (rate == self->rate)
		return g_object_ref (self);
	n_taps = (guint) ((guint64) self->n_taps * rate / self->rate + 7u) & ~7u;
	n_taps = CLAMP (n_taps, 32u, LRG_HRTF_MOST_TAPS);
	other = new_empty (self->name, self->origin, rate, n_taps, self->division);
	bench = bench_new (SPECTRUM);
	for (i = 0; i < 2u * self->n_directions; i++)
	{
		other->delays[i] = self->delays[i] * rate / self->rate;
		if (!size_of (bench, self->responses + (gsize) i * self->n_taps, self->n_taps, size))
			continue;
		for (k = 0; k < BINS; k++)
			fresh[k] = value_at (size, BINS, self->rate, k * (gdouble) rate / SPECTRUM);
		make_response (bench, fresh, n_taps, other->responses + (gsize) i * n_taps);
	}
	return other;
}

const gchar *
lrg_hrtf_get_name (LrgHrtf *self)
{
	g_return_val_if_fail (LRG_IS_HRTF (self), NULL);
	return self->name;
}

void
lrg_hrtf_set_name (LrgHrtf     *self,
                   const gchar *name)
{
	g_return_if_fail (LRG_IS_HRTF (self) && name != NULL);
	g_free (self->name);
	self->name = clean_text (name, MOST_NAME);
}

void
lrg_hrtf_set_origin (LrgHrtf     *self,
                     const gchar *origin)
{
	g_return_if_fail (LRG_IS_HRTF (self));
	g_free (self->origin);
	self->origin = clean_text (origin != NULL ? origin : "", MOST_ORIGIN);
}

const gchar *
lrg_hrtf_get_origin (LrgHrtf *self)
{
	g_return_val_if_fail (LRG_IS_HRTF (self), NULL);
	return self->origin;
}

guint
lrg_hrtf_get_rate (LrgHrtf *self)
{
	g_return_val_if_fail (LRG_IS_HRTF (self), 0);
	return self->rate;
}

guint
lrg_hrtf_get_n_taps (LrgHrtf *self)
{
	g_return_val_if_fail (LRG_IS_HRTF (self), 0);
	return self->n_taps;
}

guint
lrg_hrtf_get_n_directions (LrgHrtf *self)
{
	g_return_val_if_fail (LRG_IS_HRTF (self), 0);
	return self->n_directions;
}

void
lrg_hrtf_get_direction (LrgHrtf *self,
                        guint    index,
                        gfloat  *x,
                        gfloat  *y,
                        gfloat  *z)
{
	g_return_if_fail (LRG_IS_HRTF (self) && index < self->n_directions);
	g_return_if_fail (x != NULL && y != NULL && z != NULL);
	*x = self->directions[3u * index];
	*y = self->directions[3u * index + 1u];
	*z = self->directions[3u * index + 2u];
}

void
lrg_hrtf_sample (LrgHrtf *self,
                 gfloat   x,
                 gfloat   y,
                 gfloat   z,
                 gfloat  *left,
                 gfloat  *right,
                 gfloat  *left_delay,
                 gfloat  *right_delay)
{
	gfloat *out[2];
	gfloat *late[2];
	guint   index[3];
	gfloat  part[3];
	guint   ear, k;

	g_return_if_fail (LRG_IS_HRTF (self));
	out[0] = left;
	out[1] = right;
	late[0] = left_delay;
	late[1] = right_delay;
	find_triangle (self, x, y, z, index, part);
	for (ear = 0; ear < 2u; ear++)
	{
		const gfloat *a = self->responses + (2u * (gsize) index[0] + ear) * self->n_taps;
		const gfloat *b = self->responses + (2u * (gsize) index[1] + ear) * self->n_taps;
		const gfloat *c = self->responses + (2u * (gsize) index[2] + ear) * self->n_taps;

		if (out[ear] != NULL)
			for (k = 0; k < self->n_taps; k++)
				out[ear][k] = part[0] * a[k] + part[1] * b[k] + part[2] * c[k];
		if (late[ear] != NULL)
			*late[ear] = part[0] * self->delays[2u * index[0] + ear] + part[1] * self->delays[2u * index[1] + ear]
			             + part[2] * self->delays[2u * index[2] + ear];
	}
}

void
lrg_hrtf_get_gain (LrgHrtf *self,
                   gfloat   x,
                   gfloat   y,
                   gfloat   z,
                   gfloat   frequency,
                   gfloat  *left,
                   gfloat  *right)
{
	gfloat  response[2][LRG_HRTF_MOST_TAPS];
	gfloat *out[2];
	guint   ear, k;

	g_return_if_fail (LRG_IS_HRTF (self));
	out[0] = left;
	out[1] = right;
	lrg_hrtf_sample (self, x, y, z, response[0], response[1], NULL, NULL);
	for (ear = 0; ear < 2u; ear++)
	{
		const gdouble turn = 2.0 * G_PI * frequency / self->rate;
		gdouble       re = 0.0, im = 0.0;

		if (out[ear] == NULL)
			continue;
		for (k = 0; k < self->n_taps; k++)
		{
			re += response[ear][k] * cos (turn * k);
			im -= response[ear][k] * sin (turn * k);
		}
		*out[ear] = (gfloat) (10.0 * log10 (MAX (re * re + im * im, 1e-12)));
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_hrtf_finalize (GObject *object)
{
	LrgHrtf *self = LRG_HRTF (object);

	g_free (self->name);
	g_free (self->origin);
	g_free (self->directions);
	g_free (self->corners);
	g_free (self->responses);
	g_free (self->delays);
	G_OBJECT_CLASS (lrg_hrtf_parent_class)->finalize (object);
}

static void
lrg_hrtf_class_init (LrgHrtfClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_hrtf_finalize;
}

static void
lrg_hrtf_init (LrgHrtf *self)
{
	(void) self;
}
