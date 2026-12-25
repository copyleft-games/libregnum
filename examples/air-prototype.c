/* air-prototype.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shots heard through a place.  The level becomes an LrgAirGrid, a muzzle
 * blast goes off in it, and LrgAirWave works out what its low notes do in the
 * rooms; everything above comes from rays through the same grid.  Each
 * listener gets a 48 kHz WAV file, and one as if there were no walls to
 * compare it with.
 *
 *   air-prototype --out DIR              all shots, all listeners
 *   air-prototype --out DIR --film       and films of the pressure
 *   air-prototype --bench                what it costs
 *   air-prototype --bench-frames LEVEL   the same beside photoreal frames
 *
 * No window is opened and nothing is played, except by --bench-frames, which
 * draws in one.
 *
 * The blast is a Friedlander wave (Hamernik and Hsueh, 1991, describe the
 * muzzle blast as one) of 160 dB peak at 1 m, within the 156 to 170 dB NIOSH
 * measured 1 m beside shooters, with a positive phase of 0.4 ms: Routh and
 * Maher (AES 141, 2016) found blasts of pistols to last about 0.8 to 1.2 ms in
 * all.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <glib/gstdio.h>

static const gchar *license_text =
	"air-prototype - shots heard through a place\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define RATE        48000
#define PEAK_DB     160.0      /* at 1 m */
#define PHASE       0.0004     /* s, the positive part */
#define CROSSOVER   170.0f     /* Hz: below the solver, above the rays */
#define SOLVER_TOP  229.0f
#define N_RAYS      120000u
#define EAR         0.35f      /* m, the ball a ray has to touch */
#define BIN         48u        /* samples of the ray histogram's bins: 1 ms */

typedef struct
{
	const gchar *name;
	gfloat       at[3];
} Spot;

typedef struct
{
	const gchar *file;
	gfloat       min[3];
	gfloat       size[3];
	Spot         shots[3];
	Spot         ears[6];
	gfloat       seconds;     /* of response */
	gfloat       slice;       /* height of the film */
} Place;

static const Place places[] = {
	{ "flat.rlevel",
	  { -3.0f, -0.5f, -6.0f },
	  { 20.0f, 6.0f, 18.0f },
	  { { "bathroom", { 3.3f, 1.4f, 6.7f } }, { "window", { 9.7f, 1.4f, 4.6f } }, { NULL, { 0.0f, 0.0f, 0.0f } } },
	  { { "in-the-bathroom", { 2.5f, 1.6f, 6.1f } },
	    { "corridor-4m", { 6.4f, 1.6f, 4.8f } },
	    { "corridor-8m", { 11.2f, 1.6f, 4.8f } },
	    { "round-the-corner", { 13.2f, 1.6f, 1.6f } },
	    { "outside", { 9.7f, 1.6f, -1.0f } },
	    { "room-a", { 5.6f, 1.6f, 8.4f } } },
	  1.5f, 1.5f },
	{ "hall.rlevel",
	  { -2.0f, -0.5f, -2.0f },
	  { 30.0f, 12.0f, 24.0f },
	  { { "hall", { 7.8f, 1.4f, 8.5f } }, { NULL, { 0.0f, 0.0f, 0.0f } }, { NULL, { 0.0f, 0.0f, 0.0f } } },
	  { { "hall-3m", { 10.5f, 1.6f, 9.5f } },
	    { "hall-far-end", { 23.8f, 2.5f, 15.6f } },
	    { "behind-a-pillar", { 13.6f, 1.6f, 3.4f } },
	    { "outside-the-gate", { 13.0f, 1.6f, -1.2f } },
	    { NULL, { 0.0f, 0.0f, 0.0f } },
	    { NULL, { 0.0f, 0.0f, 0.0f } } },
	  4.0f, 1.5f }
};

/* ==========================================================================
 * Sound
 * ========================================================================== */

/* The blast 1 m away in open air, in pascal. */
static gfloat *
make_shot (guint *out_n)
{
	const gdouble peak = 20e-6 * pow (10.0, PEAK_DB / 20.0);
	const guint   n = (guint) (0.006 * RATE);
	gfloat       *shot = g_new (gfloat, n);
	guint         i;
	guint         k;

	for (i = 0; i < n; i++)
	{
		gdouble sum = 0.0;

		/* the mean over the sample: the front is steeper than one */
		for (k = 0; k < 64; k++)
		{
			gdouble t = (i + (k + 0.5) / 64.0) / RATE;

			sum += peak * (1.0 - t / PHASE) * exp (-t / PHASE);
		}
		shot[i] = (gfloat) (sum / 64.0);
	}
	*out_n = n;
	return shot;
}

/* out += a * b */
static void
convolve (const gfloat *a,
          guint         n_a,
          const gfloat *b,
          guint         n_b,
          gfloat       *out,
          guint         n_out)
{
	guint i;
	guint k;

	for (k = 0; k < n_b; k++)
	{
		gfloat v = b[k];

		if (v == 0.0f)
			continue;
		for (i = 0; i < n_a && i + k < n_out; i++)
			out[i + k] += a[i] * v;
	}
}

/* A fourth-order Linkwitz-Riley half: two Butterworth filters in a row. */
static void
crossover (gfloat  *x,
           guint    n,
           gdouble  f,
           gboolean high)
{
	const gdouble w = tan (G_PI * f / RATE);
	const gdouble norm = 1.0 / (1.0 + G_SQRT2 * w + w * w);
	const gdouble b0 = high ? norm : w * w * norm;
	const gdouble b1 = high ? -2.0 * norm : 2.0 * w * w * norm;
	const gdouble a1 = 2.0 * (w * w - 1.0) * norm;
	const gdouble a2 = (1.0 - G_SQRT2 * w + w * w) * norm;
	guint         pass;
	guint         i;

	for (pass = 0; pass < 2; pass++)
	{
		gdouble x1 = 0.0;
		gdouble x2 = 0.0;
		gdouble y1 = 0.0;
		gdouble y2 = 0.0;

		for (i = 0; i < n; i++)
		{
			gdouble in = x[i];
			gdouble y = b0 * in + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2;

			x2 = x1;
			x1 = in;
			y2 = y1;
			y1 = y;
			x[i] = (gfloat) y;
		}
	}
}

/* An octave of @x: two second-order band-passes in a row, both ways so that
 * nothing is late, with its energy as if it were cut off sharply. */
static void
octave (gfloat *x,
        guint   n,
        gdouble f)
{
	const gdouble w = 2.0 * G_PI * MIN (f, 0.44 * RATE) / RATE;
	const gdouble alpha = sin (w) / (2.0 * 1.1);
	const gdouble b0 = alpha / (1.0 + alpha);
	const gdouble a1 = -2.0 * cos (w) / (1.0 + alpha);
	const gdouble a2 = (1.0 - alpha) / (1.0 + alpha);
	guint         pass;

	for (pass = 0; pass < 2; pass++)
	{
		gdouble x1 = 0.0;
		gdouble x2 = 0.0;
		gdouble y1 = 0.0;
		gdouble y2 = 0.0;
		guint   i;

		for (i = 0; i < n; i++)
		{
			guint   at = pass == 0 ? i : n - 1u - i;
			gdouble in = x[at];
			gdouble y = b0 * in - b0 * x2 - a1 * y1 - a2 * y2;

			x2 = x1;
			x1 = in;
			y2 = y1;
			y1 = y;
			x[at] = (gfloat) y;
		}
	}
}

/* @x at @rate as samples at 48 kHz, moved @shift samples earlier. */
static gfloat *
resample (const gfloat *x,
          guint         n,
          gdouble       rate,
          gdouble       shift,
          guint         n_out)
{
	const gint half = 24;
	gfloat    *out = g_new0 (gfloat, n_out);
	guint      i;

	for (i = 0; i < n_out; i++)
	{
		gdouble at = (gdouble) i / RATE * rate + shift;
		gint    base = (gint) floor (at);
		gdouble sum = 0.0;
		gint    k;

		for (k = base - half + 1; k <= base + half; k++)
		{
			gdouble d = at - k;
			gdouble w = d / half;

			if (k < 0 || k >= (gint) n)
				continue;
			sum += x[k] * (fabs (d) < 1e-9 ? 1.0 : sin (G_PI * d) / (G_PI * d)) * (0.5 + 0.5 * cos (G_PI * w));
		}
		out[i] = (gfloat) sum;
	}
	return out;
}

static gboolean
write_wav (const gchar  *directory,
           const gchar  *name,
           const gfloat *x,
           guint         n,
           gfloat        gain)
{
	g_autofree gfloat      *scaled = g_new (gfloat, n);
	g_autofree gchar       *path = g_build_filename (directory, name, NULL);
	g_autoptr(LrgWaveData)  wave = NULL;
	g_autoptr(GError)       error = NULL;
	guint                   i;

	for (i = 0; i < n; i++)
		scaled[i] = CLAMP (x[i] * gain, -1.0f, 1.0f);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) scaled, (gsize) n * sizeof (gfloat));
	if (wave == NULL || !lrg_wave_data_export_wav (wave, path, &error))
	{
		g_printerr ("air-prototype: %s: %s\n", path, error != NULL ? error->message : "cannot be written");
		return FALSE;
	}
	return TRUE;
}

static gfloat
peak_of (const gfloat *x,
         guint         n)
{
	gfloat peak = 0.0f;
	guint  i;

	for (i = 0; i < n; i++)
		peak = MAX (peak, fabsf (x[i]));
	return peak;
}

static gdouble
energy_of (const gfloat *x,
           guint         n)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
		sum += (gdouble) x[i] * x[i];
	return sum;
}

/* ==========================================================================
 * Rays
 * ========================================================================== */

/* What a listener gets of an energy of 1 at 1 m: for each band and
 * millisecond. */
typedef struct
{
	LrgAirSnapshot *snap;
	const gfloat   *from;
	const Spot     *ears;
	guint           n_ears;
	guint           n_bins;
	gint            next;
	GMutex          lock;
	gfloat         *energy;       /* [ear][band][bin] */
} RayJob;

/* Losses in air at 20 degrees and 50 % humidity (ISO 9613-1), dB/km. */
static const gfloat air_loss[LRG_AIR_N_BANDS] = { 0.12f, 0.44f, 1.3f, 2.7f, 4.7f, 9.9f, 29.7f, 105.0f };

static void
any_direction (GRand  *rand,
               gfloat *d)
{
	gfloat z = (gfloat) g_rand_double_range (rand, -1.0, 1.0);
	gfloat a = (gfloat) g_rand_double_range (rand, 0.0, 2.0 * G_PI);
	gfloat r = sqrtf (MAX (1.0f - z * z, 0.0f));

	d[0] = r * cosf (a);
	d[1] = r * sinf (a);
	d[2] = z;
}

static gpointer
trace_rays (gpointer data)
{
	RayJob            *job = data;
	g_autofree gfloat *mine = g_new0 (gfloat, (gsize) job->n_ears * LRG_AIR_N_BANDS * job->n_bins);
	const gfloat       ball = 4.0f / 3.0f * (gfloat) G_PI * EAR * EAR * EAR;
	const gfloat       longest = (gfloat) job->n_bins * BIN / RATE * 343.2f;
	gsize              i;

	for (;;)
	{
		guint             first = (guint) g_atomic_int_add (&job->next, 256);
		g_autoptr(GRand)  rand = NULL;
		guint             ray;

		if (first >= N_RAYS)
			break;
		rand = g_rand_new_with_seed (first + 1u);
		for (ray = first; ray < first + 256u; ray++)
		{
			gfloat p[3] = { job->from[0], job->from[1], job->from[2] };
			gfloat d[3];
			gfloat left[LRG_AIR_N_BANDS];
			gfloat gone = 0.0f;
			guint  bounce;
			guint  b;
			guint  e;
			guint  k;

			any_direction (rand, d);
			for (b = 0; b < LRG_AIR_N_BANDS; b++)
				left[b] = 4.0f * (gfloat) G_PI / N_RAYS / ball;
			for (bounce = 0; bounce < 400; bounce++)
			{
				LrgAirHit       hit;
				LrgAirMaterial *material;
				gboolean        met = lrg_air_snapshot_trace (job->snap, p, d, longest - gone, &hit);
				gfloat          length = met ? hit.distance : longest - gone;
				gfloat          most = 0.0f;
				gfloat          facing;

				/* the direct sound is added exactly, below */
				for (e = 0; e < job->n_ears && bounce > 0; e++)
				{
					gfloat along = 0.0f;
					gfloat far = 0.0f;
					gfloat half;
					gfloat chord;
					guint  bin;

					for (k = 0; k < 3; k++)
						along += (job->ears[e].at[k] - p[k]) * d[k];
					for (k = 0; k < 3; k++)
					{
						gfloat off = p[k] + d[k] * along - job->ears[e].at[k];

						far += off * off;
					}
					if (far >= EAR * EAR)
						continue;
					half = sqrtf (EAR * EAR - far);
					chord = MIN (along + half, length) - MAX (along - half, 0.0f);
					if (chord <= 0.0f)
						continue;
					bin = (guint) ((gone + MAX (along, 0.0f)) / 343.2f * RATE / BIN);
					if (bin >= job->n_bins)
						continue;
					for (b = 0; b < LRG_AIR_N_BANDS; b++)
						mine[((gsize) e * LRG_AIR_N_BANDS + b) * job->n_bins + bin] += left[b] * chord;
				}
				if (!met)
					break;
				gone += length;
				material = lrg_air_snapshot_get_material (job->snap, hit.material);
				for (b = 0; b < LRG_AIR_N_BANDS; b++)
				{
					left[b] *= lrg_air_material_get_reflection (material, b) * powf (10.0f, -1e-4f * air_loss[b] * length);
					most = MAX (most, left[b]);
				}
				if (most < 1e-7f * 4.0f * (gfloat) G_PI / N_RAYS / ball || gone >= longest)
					break;
				facing = d[0] * hit.normal[0] + d[1] * hit.normal[1] + d[2] * hit.normal[2];
				if (g_rand_double (rand) < lrg_air_material_get_scattering (material, 4))
				{
					/* Lambert: a point on the ball that lies on the wall */
					gfloat length2 = 0.0f;

					any_direction (rand, d);
					for (k = 0; k < 3; k++)
					{
						d[k] += hit.normal[k] * 1.0001f;
						length2 += d[k] * d[k];
					}
					for (k = 0; k < 3; k++)
						d[k] /= sqrtf (length2);
				}
				else
					for (k = 0; k < 3; k++)
						d[k] -= 2.0f * facing * hit.normal[k];
				for (k = 0; k < 3; k++)
					p[k] = hit.position[k] + hit.normal[k] * 2e-3f;
			}
		}
	}
	g_mutex_lock (&job->lock);
	for (i = 0; i < (gsize) job->n_ears * LRG_AIR_N_BANDS * job->n_bins; i++)
		job->energy[i] += mine[i];
	g_mutex_unlock (&job->lock);
	return NULL;
}

static gfloat *
run_rays (LrgAirSnapshot *snap,
          const gfloat   *from,
          const Spot     *ears,
          guint           n_ears,
          guint           n_bins)
{
	GThread *threads[16];
	RayJob   job;
	guint    n = MIN (g_get_num_processors (), 16u);
	guint    i;

	memset (&job, 0, sizeof job);
	job.snap = snap;
	job.from = from;
	job.ears = ears;
	job.n_ears = n_ears;
	job.n_bins = n_bins;
	job.energy = g_new0 (gfloat, (gsize) n_ears * LRG_AIR_N_BANDS * n_bins);
	g_mutex_init (&job.lock);
	for (i = 0; i < n; i++)
		threads[i] = g_thread_new ("rays", trace_rays, &job);
	for (i = 0; i < n; i++)
		g_thread_join (threads[i]);
	g_mutex_clear (&job.lock);
	return job.energy;
}

/* A response with that energy in each band and millisecond, made of noise,
 * and the direct sound as what it is. */
static gfloat *
response_of_rays (LrgAirSnapshot *snap,
                  const gfloat   *from,
                  const gfloat   *ear,
                  const gfloat   *energy,
                  guint           n_bins,
                  guint           n,
                  guint           seed)
{
	gfloat           *out = g_new0 (gfloat, n);
	g_autofree gfloat *band = g_new (gfloat, n);
	gfloat            way[3];
	gfloat            distance = 0.0f;
	guint             b;
	guint             i;
	guint             k;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		g_autoptr(GRand) rand = g_rand_new_with_seed (seed * 31u + b);

		for (i = 0; i < n; i++)
		{
			guint  bin = i / BIN;
			gfloat e = bin < n_bins ? energy[b * n_bins + bin] : 0.0f;

			/* white noise whose squares add up to e in a bin has |H|^2 = e */
			band[i] = sqrtf (e / BIN * 3.0f) * (gfloat) g_rand_double_range (rand, -1.0, 1.0);
		}
		octave (band, n, lrg_air_band_frequency (b));
		for (i = 0; i < n; i++)
			out[i] += band[i];
	}
	for (k = 0; k < 3; k++)
	{
		way[k] = ear[k] - from[k];
		distance += way[k] * way[k];
	}
	distance = sqrtf (distance);
	if (!lrg_air_snapshot_trace (snap, from, way, distance, NULL))
	{
		gfloat at = distance / 343.2f * RATE;

		i = (guint) at;
		if (i + 1u < n)
		{
			out[i] += (1.0f - (at - (gfloat) i)) / distance;
			out[i + 1u] += (at - (gfloat) i) / distance;
		}
	}
	return out;
}

/* ==========================================================================
 * The film
 * ========================================================================== */

#define FILM_W 1280
#define FILM_H 720

static void
put (guint8 *image,
     gint    x,
     gint    y,
     guint8  r,
     guint8  g,
     guint8  b)
{
	guint8 *p;

	if (x < 0 || y < 0 || x >= FILM_W || y >= FILM_H)
		return;
	p = &image[(y * FILM_W + x) * 4];
	p[0] = r;
	p[1] = g;
	p[2] = b;
	p[3] = 255;
}

/* A slice of the pressure from above, slowed down about 80 times, with what each
 * listener hears below. */
static gboolean
make_film (const Place    *place,
           LrgAirSnapshot *snap,
           const Spot     *shot,
           LrgGpuCompute  *compute,
           const gchar    *path)
{
	g_autoptr(LrgAirWave)    wave = lrg_air_wave_new (snap, 1, NULL, NULL, 343.2f, LRG_AIR_BACKEND_AUTO, compute, NULL);
	g_autofree gfloat       *click = NULL;
	g_autofree gfloat       *shot48 = NULL;
	g_autofree gfloat       *blast = NULL;
	g_autofree gfloat       *field = NULL;
	g_autofree guint8       *plan = g_malloc ((gsize) FILM_W * FILM_H * 4u);
	g_autofree guint8       *solid = g_malloc0 ((gsize) FILM_W * FILM_H);
	g_autofree gchar        *command = NULL;
	g_autofree gchar        *quoted = NULL;
	const gdouble            rate = lrg_air_wave_get_rate (wave);
	const gint               panel = 190;
	gfloat                   origin[3];
	guint                    size[3];
	gfloat                   h;
	gfloat                   scale;
	gint                     left;
	gint                     top;
	gint                     x;
	gint                     y;
	guint                    n_ears = 0;
	guint                    n;
	guint                    n48;
	guint                    delay;
	guint                    frame;
	guint                    i;
	const guint              frames = (guint) (0.16 * rate);
	FILE                    *pipe;

	click = lrg_air_wave_make_impulse (wave, 0.0f, &n, &delay);
	shot48 = make_shot (&n48);
	{
		/* the blast without the notes the cells cannot carry */
		guint m = n + (guint) (0.006 * rate) + 2u;

		blast = g_new0 (gfloat, m);
		for (i = 0; i < n48; i++)
		{
			gdouble at = (gdouble) i / RATE * rate;
			guint   base = (guint) at;
			guint   k;

			for (k = 0; k < n; k++)
			{
				blast[base + k] += (gfloat) ((1.0 - (at - base)) * click[k] * shot48[i] * rate / RATE);
				blast[base + k + 1u] += (gfloat) ((at - base) * click[k] * shot48[i] * rate / RATE);
			}
		}
		n = m;
	}
	if (!lrg_air_wave_play (wave, shot->at, blast, n))
		return FALSE;
	while (n_ears < G_N_ELEMENTS (place->ears) && place->ears[n_ears].name != NULL)
		lrg_air_wave_add_listener (wave, place->ears[n_ears++].at);
	h = lrg_air_wave_get_origin (wave, origin);
	field = g_new (gfloat, lrg_air_wave_get_n_cells (wave, size));

	/* the plan of walls, from the finest level */
	scale = MIN ((FILM_W - 40.0f) / place->size[0], (FILM_H - panel - 40.0f) / place->size[2]);
	left = (gint) ((FILM_W - place->size[0] * scale) / 2.0f);
	top = (gint) ((FILM_H - panel - place->size[2] * scale) / 2.0f) + 14;
	for (y = 0; y < FILM_H - panel; y++)
		for (x = 0; x < FILM_W; x++)
		{
			gfloat       p[3] = { place->min[0] + (x - left) / scale, place->slice, place->min[2] + (y - top) / scale };
			const gfloat sides[4][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
			guint        k;

			if (p[0] < place->min[0] || p[2] < place->min[2] || p[0] > place->min[0] + place->size[0]
			    || p[2] > place->min[2] + place->size[2])
				continue;
			solid[y * FILM_W + x] = 1;
			if (lrg_air_snapshot_get_room_at (snap, p) == 0)
				solid[y * FILM_W + x] = 2;
			/* walls between the points of the lattice */
			for (k = 0; k < 4 && solid[y * FILM_W + x] == 1; k++)
				if (lrg_air_snapshot_trace (snap, p, sides[k], 0.07f, NULL))
					solid[y * FILM_W + x] = 2;
		}

	quoted = g_shell_quote (path);
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 30 -i - "
	                           "-c:v libx264 -crf 18 -pix_fmt yuv420p %s", FILM_W, FILM_H, quoted);
	pipe = popen (command, "w");
	if (pipe == NULL)
		return FALSE;
	for (frame = 0; frame < frames; frame++)
	{
		const gfloat *heard[G_N_ELEMENTS (place->ears)] = { NULL };
		gint          slice = (gint) ((place->slice - origin[1]) / h);
		gfloat        ms = (gfloat) ((gdouble) frame - delay) / (gfloat) rate * 1000.0f;
		g_autofree gchar *title = g_strdup_printf ("%s: a shot (%s), %+.1f ms, pressure below 229 Hz", place->file, shot->name,
		                                           (gdouble) ms);
		g_autoptr(GrlImage) image = NULL;
		g_autoptr(GrlColor) white = grl_color_new (235, 235, 235, 255);
		g_autoptr(GrlColor) grey = grl_color_new (150, 150, 155, 255);

		lrg_air_wave_run (wave, 1);
		lrg_air_wave_read_pressure (wave, field);
		for (y = 0; y < FILM_H; y++)
			for (x = 0; x < FILM_W; x++)
			{
				guint8 s = solid[y * FILM_W + x];

				if (s == 0)
					put (plan, x, y, 14, 15, 18);
				else if (s == 2)
					put (plan, x, y, 120, 120, 126);
				else
				{
					/* between four cells; pressure as its root, so that the
					 * quiet far end shows beside the loud room */
					gfloat fx = (place->min[0] + (x - left) / scale - origin[0]) / h - 0.5f;
					gfloat fz = (place->min[2] + (y - top) / scale - origin[2]) / h - 0.5f;
					gint   ix = (gint) floorf (fx);
					gint   iz = (gint) floorf (fz);
					gfloat v = 0.0f;
					gfloat a;
					gint   k;

					for (k = 0; k < 4; k++)
					{
						gint   cx = ix + (k & 1);
						gint   cz = iz + (k >> 1);
						gfloat w = (k & 1 ? fx - ix : 1.0f - fx + ix) * (k >> 1 ? fz - iz : 1.0f - fz + iz);

						v += w * field[cx + (gint) size[0] * (slice + (gint) size[1] * cz)];
					}
					a = MIN (sqrtf (fabsf (v) / 60.0f), 1.0f);
					if (v >= 0.0f)
						put (plan, x, y, (guint8) (30 + 215 * a), (guint8) (32 + 80 * a), (guint8) (38 + 10 * a));
					else
						put (plan, x, y, (guint8) (30 + 25 * a), (guint8) (32 + 110 * a), (guint8) (38 + 210 * a));
				}
			}
		image = grl_image_new_from_pixels (FILM_W, FILM_H, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, plan);
		grl_image_draw_text (image, title, 20, 8, 20, white);
		grl_image_draw_circle (image, left + (gint) ((shot->at[0] - place->min[0]) * scale),
		                       top + (gint) ((shot->at[2] - place->min[2]) * scale), 5, white);
		for (i = 0; i < n_ears; i++)
		{
			const gint        width = (FILM_W - 40) / (gint) n_ears;
			const gint        x0 = 20 + (gint) i * width;
			const gint        middle = FILM_H - 80;
			gint              px = left + (gint) ((place->ears[i].at[0] - place->min[0]) * scale);
			gint              py = top + (gint) ((place->ears[i].at[2] - place->min[2]) * scale);
			g_autofree gchar *number = g_strdup_printf ("%u", i + 1u);
			g_autofree gchar *label = g_strdup_printf ("%u %s", i + 1u, place->ears[i].name);
			gint              last = middle;
			guint             count;

			grl_image_draw_circle_lines (image, px, py, 9, 2, white);
			grl_image_draw_text (image, number, px + 12, py - 8, 20, white);
			grl_image_draw_text (image, label, x0, FILM_H - panel + 14, 10, grey);
			grl_image_draw_line (image, x0, middle, x0 + width - 12, middle, grey);
			heard[i] = lrg_air_wave_get_recording (wave, i, TRUE, &count);
			for (x = 1; x < width - 12; x++)
			{
				guint  at = (guint) ((gfloat) x / (gfloat) (width - 12) * (gfloat) frames);
				gfloat v;
				gint   now;

				if (at >= count)
					break;
				v = heard[i][at];
				now = middle - (gint) ((v >= 0.0f ? 1.0f : -1.0f) * MIN (sqrtf (fabsf (v) / 200.0f), 1.0f) * 58.0f);
				grl_image_draw_line (image, x0 + x - 1, last, x0 + x, now, white);
				last = now;
			}
		}
		{
			const Image *raw = (const Image *) grl_image_get_handle (image);

			if (fwrite (raw->data, 4, (gsize) FILM_W * FILM_H, pipe) != (gsize) FILM_W * FILM_H)
				break;
		}
	}
	return pclose (pipe) == 0 && frame == frames;
}

/* ==========================================================================
 * Shots
 * ========================================================================== */

static LrgAirSnapshot *
load_place (const Place  *place,
            const gchar  *data,
            GError      **error)
{
	g_autofree gchar      *path = g_build_filename (data, place->file, NULL);
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgLevel)    level = lrg_level_load_world3d (path, world, error);
	g_autoptr(LrgAirGrid)  grid = NULL;
	LrgAirSnapshot        *snap;
	gint64                 start = g_get_monotonic_time ();
	guint                  i;

	if (level == NULL)
		return NULL;
	grid = lrg_air_grid_new (place->min, place->size, 0.125f);
	lrg_air_grid_sync_world (grid, world);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	g_print ("%s: grid of 12.5 cm in %.0f ms, %.1f MiB\n", place->file, (gdouble) (g_get_monotonic_time () - start) / 1000.0,
	         (gdouble) lrg_air_snapshot_get_memory (snap) / 1048576.0);
	for (i = 0; i < lrg_air_snapshot_get_n_rooms (snap); i++)
	{
		const LrgAirRoom *r = lrg_air_snapshot_get_room (snap, i);

		g_print ("  room %u%s: %.1f m3, %.1f m2, T60 %.2f s at 500 Hz (Sabine)\n", r->id, r->outside ? ", outside" : "",
		         (gdouble) r->volume, (gdouble) r->surface, 0.161 * r->volume / MAX (r->absorption[3], 1e-6f));
	}
	for (i = 0; i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);

		g_print ("  opening %u to %u: %.2f m2 at %.1f %.1f %.1f\n", o->room_a, o->room_b, (gdouble) o->area,
		         (gdouble) o->center[0], (gdouble) o->center[1], (gdouble) o->center[2]);
	}
	return snap;
}

static gboolean
fire (const Place    *place,
      LrgAirSnapshot *snap,
      const Spot     *shot,
      LrgGpuCompute  *compute,
      const gchar    *out)
{
	const guint            n = (guint) (place->seconds * RATE);
	const guint            n_bins = n / BIN;
	g_autoptr(LrgAirWave)  wave = lrg_air_wave_new (snap, 1, NULL, NULL, 343.2f, LRG_AIR_BACKEND_AUTO, compute, NULL);
	const gdouble          rate = lrg_air_wave_get_rate (wave);
	g_autofree gfloat     *click = NULL;
	g_autofree gfloat     *blast = NULL;
	g_autofree gfloat     *energy = NULL;
	gfloat                *whole[G_N_ELEMENTS (place->ears)] = { NULL };
	gfloat                *dry[G_N_ELEMENTS (place->ears)] = { NULL };
	gfloat                 loudest = 0.0f;
	guint                  n_ears = 0;
	guint                  n_click;
	guint                  n_blast;
	guint                  delay;
	guint                  i;
	guint                  k;
	gint64                 start;
	gint64                 waves;
	gint64                 rays;

	blast = make_shot (&n_blast);
	click = lrg_air_wave_make_impulse (wave, SOLVER_TOP, &n_click, &delay);
	if (!lrg_air_wave_play (wave, shot->at, click, n_click))
	{
		g_printerr ("air-prototype: no open space at %s\n", shot->name);
		return FALSE;
	}
	while (n_ears < G_N_ELEMENTS (place->ears) && place->ears[n_ears].name != NULL)
	{
		if (lrg_air_wave_add_listener (wave, place->ears[n_ears].at) < 0)
		{
			g_printerr ("air-prototype: no open space at %s\n", place->ears[n_ears].name);
			return FALSE;
		}
		n_ears++;
	}
	start = g_get_monotonic_time ();
	lrg_air_wave_run (wave, (guint) (place->seconds * rate) + delay + 50u);
	(void) lrg_air_wave_get_recording (wave, 0, TRUE, &i);
	waves = g_get_monotonic_time () - start;
	start = g_get_monotonic_time ();
	energy = run_rays (snap, shot->at, place->ears, n_ears, n_bins);
	rays = g_get_monotonic_time () - start;
	g_print ("shot in the %s: %.1f s of response, waves %.2f s (%s), rays %.2f s\n", shot->name, (gdouble) place->seconds,
	         (gdouble) waves * 1e-6, lrg_air_wave_get_backend (wave) == LRG_AIR_BACKEND_GPU ? "graphics card" : "processor",
	         (gdouble) rays * 1e-6);

	for (i = 0; i < n_ears; i++)
	{
		guint              count;
		const gfloat      *heard = lrg_air_wave_get_recording (wave, i, TRUE, &count);
		const gfloat      *e = energy + (gsize) i * LRG_AIR_N_BANDS * n_bins;
		g_autofree gfloat *low = resample (heard, count, rate, delay, n);
		g_autofree gfloat *high = response_of_rays (snap, shot->at, place->ears[i].at, e, n_bins, n, i + 1u);
		g_autofree gfloat *low_band = NULL;
		g_autofree gfloat *high_band = NULL;
		gdouble            ratio;
		gfloat             distance = 0.0f;
		gfloat             peak;
		guint              at;

		for (k = 0; k < 3; k++)
			distance += (place->ears[i].at[k] - shot->at[k]) * (place->ears[i].at[k] - shot->at[k]);
		distance = sqrtf (distance);
		/* the click is one sample of the solver's, so a response at 48 kHz has
		 * to be scaled by the ratio of the rates */
		for (k = 0; k < n; k++)
			low[k] *= (gfloat) (rate / RATE);
		/* do both ways agree in the octave they share? */
		low_band = g_memdup2 (low, n * sizeof (gfloat));
		high_band = g_memdup2 (high, n * sizeof (gfloat));
		octave (low_band, n, 125.0);
		octave (high_band, n, 125.0);
		ratio = 10.0 * log10 (energy_of (low_band, n) / MAX (energy_of (high_band, n), 1e-30));

		crossover (low, n, CROSSOVER, FALSE);
		crossover (high, n, CROSSOVER, TRUE);
		whole[i] = g_new0 (gfloat, n);
		for (k = 0; k < n; k++)
			low[k] += high[k];
		convolve (low, n, blast, n_blast, whole[i], n);
		dry[i] = g_new0 (gfloat, n);
		at = (guint) (distance / 343.2f * RATE);
		for (k = 0; k < n_blast && at + k < n; k++)
			dry[i][at + k] = blast[k] / distance;
		peak = peak_of (whole[i], n);
		loudest = MAX (loudest, MAX (peak, peak_of (dry[i], n)));
		g_print ("  %-18s %5.1f m: peak %5.1f dB (open air %5.1f), 125 Hz waves to rays %+5.1f dB\n", place->ears[i].name,
		         (gdouble) distance, 20.0 * log10 (peak / 20e-6), PEAK_DB - 20.0 * log10 (distance), ratio);
	}
	/* one gain for the loudness between them, and each at its own best to
	 * judge the sound of the place */
	for (i = 0; i < n_ears; i++)
	{
		g_autofree gchar *a = g_strdup_printf ("%s__%s.wav", shot->name, place->ears[i].name);
		g_autofree gchar *b = g_strdup_printf ("%s__%s__true-level.wav", shot->name, place->ears[i].name);
		g_autofree gchar *c = g_strdup_printf ("%s__%s__dry.wav", shot->name, place->ears[i].name);

		if (!write_wav (out, a, whole[i], n, 0.7f / peak_of (whole[i], n)) || !write_wav (out, b, whole[i], n, 0.9f / loudest)
		    || !write_wav (out, c, dry[i], n, 0.7f / peak_of (dry[i], n)))
			return FALSE;
		g_free (whole[i]);
		g_free (dry[i]);
	}
	return TRUE;
}

/* ==========================================================================
 * What it costs
 * ========================================================================== */

/* A town of 64 x 32 x 64 m: ground and hollow houses with doors. */
static LrgAirSnapshot *
make_town (void)
{
	const gfloat          min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          size[3] = { 64.0f, 32.0f, 64.0f };
	g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, 0.125f);
	gint64                start = g_get_monotonic_time ();
	LrgAirSnapshot       *snap;
	gint                  x;
	gint                  z;

#define SLAB(x0, y0, z0, x1, y1, z1) \
	do { \
		const gfloat half[3] = { 0.5f * ((x1) - (x0)), 0.5f * ((y1) - (y0)), 0.5f * ((z1) - (z0)) }; \
		gfloat       m[16]; \
		\
		lrg_math3d_identity (m); \
		m[12] = 0.5f * ((x0) + (x1)); \
		m[13] = 0.5f * ((y0) + (y1)); \
		m[14] = 0.5f * ((z0) + (z1)); \
		lrg_air_grid_add_box (grid, half, m, 1); \
	} while (0)
	SLAB (-1.0f, -1.0f, -1.0f, 65.0f, 1.0f, 65.0f);
	for (z = 0; z < 4; z++)
		for (x = 0; x < 4; x++)
		{
			const gfloat a = 3.0f + 15.5f * (gfloat) x;
			const gfloat b = 3.0f + 15.5f * (gfloat) z;
			const gfloat top = 4.0f + 3.0f * (gfloat) ((x + z) % 4);

			SLAB (a, 1.0f, b, a + 0.2f, top, b + 10.0f);
			SLAB (a + 10.0f, 1.0f, b, a + 10.2f, top, b + 10.0f);
			SLAB (a, 1.0f, b + 10.0f, a + 10.2f, top, b + 10.2f);
			SLAB (a, 1.0f, b, a + 4.0f, top, b + 0.2f);
			SLAB (a + 5.0f, 1.0f, b, a + 10.2f, top, b + 0.2f);
			SLAB (a + 4.0f, 3.1f, b, a + 5.0f, top, b + 0.2f);
			SLAB (a, top, b, a + 10.2f, top + 0.2f, b + 10.2f);
		}
#undef SLAB
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	g_print ("town of 64 x 32 x 64 m: grid of 12.5 cm in %.0f ms, %.1f MiB, %u rooms\n",
	         (gdouble) (g_get_monotonic_time () - start) / 1000.0, (gdouble) lrg_air_snapshot_get_memory (snap) / 1048576.0,
	         lrg_air_snapshot_get_n_rooms (snap));
	return snap;
}

static gint
compare_doubles (gconstpointer a,
                 gconstpointer b)
{
	gdouble x = *(const gdouble *) a;
	gdouble y = *(const gdouble *) b;

	return x < y ? -1 : x > y ? 1 : 0;
}

/* The cost of a second of sound, and how soon the first of it is known. */
static void
time_wave (const gchar    *what,
           LrgAirSnapshot *snap,
           guint           level,
           const gfloat   *from,
           const gfloat   *to,
           LrgAirBackend   backend,
           LrgGpuCompute  *compute)
{
	g_autoptr(GError)     error = NULL;
	gint64                start = g_get_monotonic_time ();
	g_autoptr(LrgAirWave) wave = lrg_air_wave_new (snap, level, NULL, NULL, 343.2f, backend, compute, &error);
	g_autofree gfloat    *click = NULL;
	gdouble               made;
	gdouble               first[7];
	gdouble               quarter[7];
	gdouble               seconds;
	gdouble               rate;
	guint                 size[3];
	guint                 cells;
	guint                 n;
	guint                 delay;
	guint                 i;

	if (wave == NULL)
	{
		g_print ("%s: %s\n", what, error->message);
		return;
	}
	if (compute != NULL)
		lrg_gpu_compute_finish (compute);
	made = (gdouble) (g_get_monotonic_time () - start) / 1000.0;
	rate = lrg_air_wave_get_rate (wave);
	cells = lrg_air_wave_get_n_cells (wave, size);
	click = lrg_air_wave_make_impulse (wave, 0.0f, &n, &delay);
	if (!lrg_air_wave_play (wave, from, click, n) || lrg_air_wave_add_listener (wave, to) < 0)
		return;
	/* all of the place filled: a second of sound */
	lrg_air_wave_run (wave, (guint) (rate * 0.4));
	(void) lrg_air_wave_get_recording (wave, 0, TRUE, &i);
	start = g_get_monotonic_time ();
	lrg_air_wave_run (wave, (guint) rate);
	(void) lrg_air_wave_get_recording (wave, 0, TRUE, &i);
	seconds = (gdouble) (g_get_monotonic_time () - start) * 1e-6;
	/* from the shot in a still field: the first 50 and 250 ms */
	for (i = 0; i < G_N_ELEMENTS (first); i++)
	{
		guint count;

		lrg_air_wave_reset (wave);
		if (compute != NULL)
			lrg_gpu_compute_finish (compute);
		start = g_get_monotonic_time ();
		lrg_air_wave_play (wave, from, click, n);
		lrg_air_wave_run (wave, (guint) (rate * 0.05) + delay);
		(void) lrg_air_wave_get_recording (wave, 0, TRUE, &count);
		first[i] = (gdouble) (g_get_monotonic_time () - start) / 1000.0;
		lrg_air_wave_run (wave, (guint) (rate * 0.2));
		(void) lrg_air_wave_get_recording (wave, 0, TRUE, &count);
		quarter[i] = (gdouble) (g_get_monotonic_time () - start) / 1000.0;
	}
	qsort (first, G_N_ELEMENTS (first), sizeof (gdouble), compare_doubles);
	qsort (quarter, G_N_ELEMENTS (quarter), sizeof (gdouble), compare_doubles);
	g_print ("%-28s %3.0f cm to %3.0f Hz, %u x %u x %u = %.2f M cells, %4.0f steps/s, made in %.0f ms\n"
	         "    1 s of sound: %.0f ms (%.2f G cells/s); from the shot, 50 ms known after %.1f ms, 250 ms after %.1f ms\n",
	         what, (gdouble) lrg_air_snapshot_get_cell_size (snap, level) * 100.0, (gdouble) lrg_air_wave_get_max_frequency (wave),
	         size[0], size[1], size[2], cells * 1e-6, rate, made, seconds * 1000.0, cells * rate / seconds * 1e-9,
	         first[G_N_ELEMENTS (first) / 2u], quarter[G_N_ELEMENTS (quarter) / 2u]);
}

static void
bench (const gchar   *data,
       LrgGpuCompute *compute)
{
	g_autoptr(LrgAirSnapshot) town = make_town ();
	const gfloat              from[3] = { 32.0f, 2.5f, 32.0f };
	const gfloat              to[3] = { 45.0f, 2.5f, 31.0f };
	guint                     p;
	guint                     k;

	if (compute != NULL)
		g_print ("graphics card: %s\n", lrg_gpu_compute_get_renderer (compute));
	for (k = 0; k < 2; k++)
	{
		LrgAirBackend  backend = k == 0 ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU;
		LrgGpuCompute *c = k == 0 ? compute : NULL;
		const gchar   *where = k == 0 ? "graphics card" : "processor";

		if (k == 0 && compute == NULL)
			continue;
		{
			g_autofree gchar *name = g_strdup_printf ("town, %s", where);

			time_wave (name, town, 2, from, to, backend, c);
		}
		for (p = 0; p < G_N_ELEMENTS (places); p++)
		{
			g_autoptr(LrgAirSnapshot) snap = load_place (&places[p], data, NULL);
			g_autofree gchar         *name = g_strdup_printf ("%s, %s", places[p].file, where);

			if (snap == NULL)
				continue;
			time_wave (name, snap, 1, places[p].shots[0].at, places[p].ears[1].at, backend, c);
			time_wave (name, snap, 2, places[p].shots[0].at, places[p].ears[1].at, backend, c);
		}
	}
}

/* Draws @n frames with @wave going on beside them at @fast times real time,
 * each waited for.  Returns the mean in ms; @out_field gets that of the field. */
static gdouble
time_frames (LrgWorld3DRenderer *renderer,
             LrgWorld3D         *world,
             GrlRenderTexture   *target,
             LrgGpuCompute      *compute,
             LrgAirWave         *wave,
             gdouble             fast,
             guint               n,
             gdouble            *out_field)
{
	gdouble owed = 0.0;
	gdouble air = 0.0;
	gint64  start = g_get_monotonic_time ();
	guint   i;

	for (i = 0; i < n; i++)
	{
		guchar *pixel;

		if (wave != NULL)
		{
			guint count;

			owed += lrg_air_wave_get_rate (wave) / 60.0 * fast;
			lrg_air_wave_run (wave, (guint) owed);
			owed -= floor (owed);
			/* what has come back by now; nobody waits */
			(void) lrg_air_wave_get_recording (wave, 0, FALSE, &count);
			air += MAX (lrg_gpu_compute_get_time (compute, "air wave"), 0.0);
		}
		lrg_world3d_renderer_render (renderer, world, NULL, target, grl_render_texture_get_width (target),
		                             grl_render_texture_get_height (target));
		rlDrawRenderBatchActive ();
		grl_render_texture_begin (target);
		pixel = rlReadScreenPixels (1, 1);
		grl_render_texture_end (target);
		RL_FREE (pixel);
	}
	*out_field = air / n;
	return (gdouble) (g_get_monotonic_time () - start) / 1000.0 / n;
}

/* Photoreal frames of a level, at a fixed resolution, with a field beside
 * them. */
static int
bench_frames (const gchar *level_path,
              const gchar *data)
{
	static const gdouble          rates[] = { 0.0, 0.125, 0.25, 0.5, 1.0 };
	static const gchar *const     names[] = { "town at 50 cm", "flat at 25 cm", "flat at 50 cm" };
	g_autoptr(GrlWindow)          window = grl_window_new (640, 360, "air-prototype");
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgRenderQuality)   quality = NULL;
	g_autoptr(GrlRenderTexture)   target = NULL;
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(LrgGpuCompute)      compute = NULL;
	g_autoptr(LrgAirSnapshot)     town = NULL;
	g_autoptr(LrgAirSnapshot)     flat = NULL;
	g_autoptr(GError)             error = NULL;
	guint                         round;
	guint                         what;
	guint                         i;

	if (!IsWindowReady ())
	{
		g_printerr ("air-prototype: no window\n");
		return 1;
	}
	compute = lrg_gpu_compute_new (&error);
	if (compute == NULL)
	{
		g_printerr ("air-prototype: %s\n", error->message);
		return 1;
	}
	level = lrg_level_load_world3d (level_path, world, &error);
	quality = level != NULL ? lrg_render_quality_new_from_data ("{level: photoreal, dynamic_resolution: false}", -1, &error)
	                        : NULL;
	flat = quality != NULL ? load_place (&places[0], data, &error) : NULL;
	if (flat == NULL)
	{
		g_printerr ("air-prototype: %s\n", error->message);
		return 1;
	}
	town = make_town ();
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_quality (renderer, quality);
	target = grl_render_texture_new (1280, 720);
	lrg_gpu_compute_set_timing (compute, TRUE);
	/* shaders and tables are made in the first ones */
	for (i = 0; i < 20; i++)
	{
		gdouble field;

		lrg_world3d_step (world, 1.0f / 60.0f);
		(void) time_frames (renderer, world, target, compute, NULL, 0.0, 1, &field);
	}
	g_print ("%s, photoreal, 1280 x 720 at full scale, on %s\n", level_path, lrg_gpu_compute_get_renderer (compute));
	for (what = 0; what < G_N_ELEMENTS (names); what++)
		for (round = MIN (what, 1u); round < G_N_ELEMENTS (rates); round++)
		{
			const gfloat          middle[3] = { 32.0f, 2.5f, 32.0f };
			const gfloat         *from = what == 0 ? middle : places[0].shots[0].at;
			g_autoptr(LrgAirWave) wave = NULL;
			gdouble               field = 0.0;
			gdouble               ms;

			if (rates[round] > 0.0)
			{
				g_autofree gfloat *click = NULL;
				guint              n;
				guint              delay;

				wave = lrg_air_wave_new (what == 0 ? town : flat, what == 1 ? 1 : 2, NULL, NULL, 343.2f, LRG_AIR_BACKEND_GPU,
				                         compute, &error);
				if (wave == NULL)
				{
					g_printerr ("air-prototype: %s\n", error->message);
					return 1;
				}
				click = lrg_air_wave_make_impulse (wave, 0.0f, &n, &delay);
				lrg_air_wave_play (wave, from, click, n);
				lrg_air_wave_add_listener (wave, from);
				/* all of the place filled */
				lrg_air_wave_run (wave, 500);
				(void) lrg_air_wave_get_recording (wave, 0, TRUE, &n);
			}
			(void) time_frames (renderer, world, target, compute, wave, rates[round], 10, &field);
			ms = time_frames (renderer, world, target, compute, wave, rates[round], 80, &field);
			if (wave == NULL)
				g_print ("  no field: %.2f ms a frame\n", ms);
			else
				g_print ("  %s, %.3f x real time: %.2f ms a frame, of which the field %.2f ms\n",
				         names[what], rates[round], ms, field);
		}
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	static gchar             *out = NULL;
	static gchar             *data = NULL;
	static gchar             *frames = NULL;
	static gboolean           film = FALSE;
	static gboolean           costs = FALSE;
	static gboolean           cpu = FALSE;
	static gboolean           license = FALSE;
	const GOptionEntry        entries[] = {
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &out, "Write what is heard to DIR", "DIR" },
		{ "film", 'f', 0, G_OPTION_ARG_NONE, &film, "And films of the pressure (needs ffmpeg)", NULL },
		{ "bench", 'b', 0, G_OPTION_ARG_NONE, &costs, "Measure what it costs", NULL },
		{ "bench-frames", 0, 0, G_OPTION_ARG_FILENAME, &frames, "Measure it beside frames of LEVEL, in a window", "LEVEL" },
		{ "cpu", 'c', 0, G_OPTION_ARG_NONE, &cpu, "Use the processor only", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Directory of flat.rlevel and hall.rlevel", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- shots heard through a place");
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgGpuCompute)  compute = NULL;
	guint                     p;
	guint                     s;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  air-prototype --out /tmp/shots --film\n"
		"  air-prototype --bench\n"
		"  air-prototype --bench-frames data/photoreal-game/lane.rlevel\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-prototype: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (out == NULL && !costs && frames == NULL)
	{
		g_autofree gchar *help = g_option_context_get_help (context, TRUE, NULL);

		g_print ("%s", help);
		return 0;
	}
	SetTraceLogLevel (LOG_WARNING);
	/* the components levels name */
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (data == NULL)
		data = g_strdup (g_file_test ("data/air", G_FILE_TEST_IS_DIR) ? "data/air" : "examples/data/air");
	if (frames != NULL)
		return bench_frames (frames, data);
	if (!cpu)
	{
		compute = lrg_gpu_compute_new_windowless (&error);
		if (compute == NULL)
			g_print ("no graphics card for this: %s\n", error->message);
		g_clear_error (&error);
	}
	if (costs)
		bench (data, compute);
	if (out == NULL)
		return 0;
	if (g_mkdir_with_parents (out, 0755) != 0)
	{
		g_printerr ("air-prototype: cannot make %s\n", out);
		return 1;
	}
	for (p = 0; p < G_N_ELEMENTS (places); p++)
	{
		g_autoptr(LrgAirSnapshot) snap = load_place (&places[p], data, &error);

		if (snap == NULL)
		{
			g_printerr ("air-prototype: %s\n", error->message);
			return 1;
		}
		for (s = 0; s < G_N_ELEMENTS (places[p].shots) && places[p].shots[s].name != NULL; s++)
		{
			if (!fire (&places[p], snap, &places[p].shots[s], compute, out))
				return 1;
			if (film)
			{
				g_autofree gchar *name = g_strdup_printf ("%s.mp4", places[p].shots[s].name);
				g_autofree gchar *path = g_build_filename (out, name, NULL);

				if (!make_film (&places[p], snap, &places[p].shots[s], compute, path))
				{
					g_printerr ("air-prototype: no film %s\n", path);
					return 1;
				}
				g_print ("  film: %s\n", path);
			}
		}
	}
	return 0;
}
