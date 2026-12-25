/* lrg-sea.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSea: a sum of waves of the first order, each of them told by where water
 * was at rest and not by where it is.  A point (a, c), c below the still level,
 * is at
 *
 *   x = a + sum A H cos (t),  y = c + sum A V sin (t),  t = k a - w time
 *
 * with H and V the decay with depth of linear theory.  So crests are sharper
 * than troughs by just what Stokes' second order adds, the surface is at c = 0,
 * its water moves on circles, and the pressure on it is that of the air.  To
 * ask what is at a point of space the two equations are solved for (a, c); the
 * slopes of a sea are small, so a few rounds do.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-sea.h"
#include "lrg-sea-private.h"
#include "../graphics/lrg-hash-noise-private.h"

#if defined (__x86_64__) && defined (__GNUC__) && !defined (__clang__) && defined (__gnu_linux__) && !defined (__SANITIZE_ADDRESS__) && !defined (__SANITIZE_THREAD__)
#define SEA_HOT __attribute__ ((optimize ("O3"), target_clones ("arch=x86-64-v3", "default")))
#elif defined (__GNUC__) && !defined (__clang__)
#define SEA_HOT __attribute__ ((optimize ("O3")))
#else
#define SEA_HOT
#endif

#define GRAVITY     (9.80665)
#define TAU         (2.0 * G_PI)
#define LANES       (8)
#define N_SWELL     (8)
#define MOST_WIND   (LRG_SEA_MAX_WAVES - 2 * N_SWELL)
/* the fetch g X / U2 at which the peak of JONSWAP has come down to that of
 * Pierson and Moskowitz, 0.136 g / U (their 0.877 at 19.5 m) */
#define FULL_FETCH  (18810.0)
#define FULL_PEAK   (0.136)
#define MOST_WIND_SPEED (80.0f)
#define CALM        (0.1)      /* m/s: less wind than this makes no waves */

typedef struct
{
	gdouble  frequency;      /* Hz */
	gdouble  low, high;      /* the part of the spectrum it stands for */
	gdouble  direction[2];
	gdouble  k;
	gdouble  phase;          /* turns, at the world's origin */
	gdouble  amplitude;
	gdouble  target;
	gfloat   place;          /* where in the spread of directions, 0 to 1 */
	gboolean stale;          /* it belongs to another wind and will be another one */
	gboolean leaving;        /* now: it dies away first */
} Wave;

struct _LrgSea
{
	GObject        parent_instance;

	gfloat         wind[2];
	gfloat         fetch;
	gfloat         depth;
	gfloat         level;
	LrgSeaSpectrum spectrum;
	gfloat         peakedness;
	gfloat         swell_height;
	gfloat         swell_period;
	gfloat         swell_way[2];
	guint          n_wind;
	gfloat         shortest;
	guint32        seed;
	guint32        draws;
	gfloat         growth;
	gboolean       own;            /* waves that were given */

	gdouble        grown;          /* equivalent fetch so far, m */
	gdouble        plan_low;       /* Hz */
	gdouble        plan_high;
	gdouble        plan_way;       /* the wind's direction, radians */
	guint          n;              /* waves in use: wind, then swell */
	Wave           waves[LRG_SEA_MAX_WAVES];

	/* what is summed: the waves that are high enough to count */
	guint          n_live;
	gdouble        kx[LRG_SEA_MAX_WAVES];
	gdouble        kz[LRG_SEA_MAX_WAVES];
	gdouble        ph[LRG_SEA_MAX_WAVES];
	gfloat         dx[LRG_SEA_MAX_WAVES];
	gfloat         dz[LRG_SEA_MAX_WAVES];
	gfloat         k[LRG_SEA_MAX_WAVES];
	gfloat         w[LRG_SEA_MAX_WAVES];
	gfloat         amp[LRG_SEA_MAX_WAVES];
	gfloat         flat[LRG_SEA_MAX_WAVES];   /* H at the surface, 1 / tanh kh */
	gfloat         kh2[LRG_SEA_MAX_WAVES];    /* 2 k h */
	gfloat         lift;
	gfloat         highest;
	gfloat         significant;
	gfloat         slope2;
	gfloat         breaks;
};

G_DEFINE_FINAL_TYPE (LrgSea, lrg_sea, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgSeaPoint, lrg_sea_point, lrg_sea_point_copy, lrg_sea_point_free)

GType
lrg_sea_spectrum_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_SEA_SPECTRUM_JONSWAP, "LRG_SEA_SPECTRUM_JONSWAP", "jonswap" },
			{ LRG_SEA_SPECTRUM_TMA, "LRG_SEA_SPECTRUM_TMA", "tma" },
			{ LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ, "LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ", "pierson-moskowitz" },
			{ 0, NULL, NULL }
		};
		GType id = g_enum_register_static (g_intern_static_string ("LrgSeaSpectrum"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

LrgSeaPoint *
lrg_sea_point_copy (const LrgSeaPoint *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_sea_point_free (LrgSeaPoint *self)
{
	g_free (self);
}

/* ==========================================================================
 * The spectrum
 * ========================================================================== */

gdouble
lrg_sea_wave_number (gdouble omega,
                     gdouble depth)
{
	const gdouble deep = omega * omega / GRAVITY;
	gdouble       y;
	gdouble       x;
	guint         i;

	if (!(omega > 0.0) || !isfinite (omega) || isnan (depth) || depth <= 0.0)
		return 0.0;
	y = deep * depth;
	if (!(y < 20.0))
		return deep;
	/* Eckart's first guess, and Newton's method on x tanh x = y */
	x = y / sqrt (tanh (y));
	for (i = 0; i < 5; i++)
	{
		const gdouble t = tanh (x);

		x -= (x * t - y) / (t + x * (1.0 - t * t));
	}
	return x / depth;
}

static gdouble
wind_speed (LrgSea *self)
{
	return hypot (self->wind[0], self->wind[1]);
}

/* The fetch without dimension that the sea has by now. */
static gdouble
reduced_fetch (LrgSea *self,
               gdouble speed)
{
	if (self->spectrum == LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ)
		return FULL_FETCH;
	return CLAMP (GRAVITY * self->grown / (speed * speed), 1.0, FULL_FETCH);
}

/* How far a sea can grow in this wind: over the fetch there is, and no further
 * than until it is full. */
static gdouble
most_grown (LrgSea *self)
{
	const gdouble speed = MAX (wind_speed (self), CALM);

	return MIN ((gdouble) self->fetch, FULL_FETCH * speed * speed / GRAVITY);
}

static gdouble
peak_at (gdouble speed,
         gdouble reduced)
{
	return MAX (3.5 * pow (reduced, -0.33), FULL_PEAK) * GRAVITY / speed;
}

/* Kitaigorodskii's factor: what a bottom leaves of a spectrum. */
static gdouble
shallow_share (LrgSea *self,
               gdouble f)
{
	const gdouble k = lrg_sea_wave_number (TAU * f, self->depth);
	const gdouble kh = k * self->depth;
	gdouble       t;

	if (kh > 10.0)
		return 1.0;
	t = tanh (kh);
	return t * t / (1.0 + 2.0 * kh / sinh (2.0 * kh));
}

gdouble
lrg_sea_get_spectrum_at (LrgSea  *self,
                         gdouble  frequency)
{
	gdouble speed;
	gdouble reduced;
	gdouble peak;
	gdouble alpha;
	gdouble gamma;
	gdouble s;

	g_return_val_if_fail (LRG_IS_SEA (self), 0.0);
	speed = wind_speed (self);
	if (!(frequency > 0.0) || !isfinite (frequency) || speed < CALM || (self->grown <= 0.0 && self->spectrum != LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ))
		return 0.0;
	reduced = reduced_fetch (self, speed);
	peak = peak_at (speed, reduced);
	if (self->spectrum == LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ)
	{
		alpha = 0.0081;
		gamma = 1.0;
	}
	else
	{
		/* the peak that stands out while a sea grows is gone when it is grown */
		const gdouble old = CLAMP (log (reduced / 3000.0) / log (FULL_FETCH / 3000.0), 0.0, 1.0);

		alpha = 0.076 * pow (reduced, -0.22);
		alpha += old * (0.0081 - alpha);
		gamma = self->peakedness + old * (1.0 - self->peakedness);
	}
	s = alpha * GRAVITY * GRAVITY * pow (TAU, -4.0) * pow (frequency, -5.0) * exp (-1.25 * pow (peak / frequency, 4.0));
	if (gamma != 1.0)
	{
		const gdouble width = frequency > peak ? 0.09 : 0.07;
		const gdouble off = (frequency - peak) / (width * peak);

		s *= pow (gamma, exp (-0.5 * off * off));
	}
	if (self->spectrum == LRG_SEA_SPECTRUM_TMA)
		s *= shallow_share (self, frequency);
	return isfinite (s) ? s : 0.0;
}

/* Where @place of the energy lies in cos^2s (a / 2), the spread of directions
 * of Mitsuyasu and others (1975): an angle in -pi .. pi. */
static gdouble
spread_angle (gdouble f,
              gdouble peak,
              gdouble speed,
              gdouble place)
{
	const gdouble most = CLAMP (11.5 * pow (TAU * peak * speed / GRAVITY, -2.5), 1.0, 25.0);
	const gdouble s = MAX (f < peak ? most * pow (f / peak, 5.0) : most * pow (f / peak, -2.5), 0.5);
	gdouble       sum = 0.0;
	gdouble       part = 0.0;
	guint         i;
	guint         pass;

	for (pass = 0; pass < 2; pass++)
	{
		for (i = 0; i < 128; i++)
		{
			const gdouble a = -G_PI + TAU * ((gdouble) i + 0.5) / 128.0;
			const gdouble d = pow (MAX (cos (0.5 * a), 0.0), 2.0 * s);

			if (pass == 0)
				sum += d;
			else
			{
				if (part + d >= place * sum)
					return a + TAU / 128.0 * ((place * sum - part) / MAX (d, 1e-300) - 0.5);
				part += d;
			}
		}
	}
	return 0.0;
}

static gfloat
draw (LrgSea *self)
{
	guint32 state = lrg_hash_2d (self->seed, 0x5ea, (gint64) self->draws++);

	return (gfloat) lrg_hash_next_unit (&state);
}

/* The frequencies the wind sea is parted into, the peak of what it grows into
 * among the lower ones. */
static void
make_plan (LrgSea *self)
{
	const gdouble speed = MAX (wind_speed (self), 0.5);
	const gdouble fetch = CLAMP (GRAVITY * self->fetch / (speed * speed), 1.0, FULL_FETCH);
	const gdouble peak = peak_at (speed, self->spectrum == LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ ? FULL_FETCH : fetch);

	self->plan_low = 0.65 * peak;
	self->plan_high = MAX (sqrt (GRAVITY / (TAU * self->shortest)), 2.5 * peak);
	self->plan_way = atan2 (self->wind[1], self->wind[0]);
}

static void
set_frequency (LrgSea  *self,
               Wave    *w,
               gdouble  frequency)
{
	w->frequency = frequency;
	w->k = lrg_sea_wave_number (TAU * frequency, self->depth);
}

/* Wave @i of the wind sea, as the plan has it. */
static void
draw_wave (LrgSea *self,
           guint   i)
{
	Wave         *w = &self->waves[i];
	const gdouble ratio = self->plan_high / self->plan_low;
	const gdouble speed = MAX (wind_speed (self), 0.5);
	const gdouble peak = peak_at (speed, reduced_fetch (self, speed));
	gdouble       angle;

	/* closer together where most of the energy is */
	w->low = self->plan_low * pow (ratio, pow ((gdouble) i / self->n_wind, 1.3));
	w->high = self->plan_low * pow (ratio, pow ((gdouble) (i + 1) / self->n_wind, 1.3));
	set_frequency (self, w, w->low + (w->high - w->low) * draw (self));
	/* the golden ratio leaves no side out, whichever waves are neighbours */
	w->place = (gfloat) fmod (0.5 + i * 0.6180339887498949 + 0.1 * draw (self), 1.0);
	angle = self->plan_way + spread_angle (w->frequency, peak, speed, w->place);
	w->direction[0] = cos (angle);
	w->direction[1] = sin (angle);
	w->phase = draw (self);
	w->amplitude = w->target = 0.0;
	w->stale = w->leaving = FALSE;
}

static void
draw_swell (LrgSea *self)
{
	const gdouble way = atan2 (self->swell_way[1], self->swell_way[0]);
	guint         i;

	self->n = self->n_wind;
	if (!(self->swell_height > 0.0f))
		return;
	for (i = 0; i < N_SWELL; i++)
	{
		Wave         *w = &self->waves[self->n++];
		/* a narrow band, 5 % of the frequency and 7 degrees wide */
		const gdouble u = ((gdouble) i + 0.5) / N_SWELL * 2.0 - 1.0;
		const gdouble angle = way + 0.12 * (fmod (0.31 + i * 0.6180339887498949, 1.0) * 2.0 - 1.0);

		memset (w, 0, sizeof *w);
		set_frequency (self, w, (1.0 + 0.08 * u) / self->swell_period);
		w->direction[0] = cos (angle);
		w->direction[1] = sin (angle);
		w->phase = draw (self);
		w->target = w->amplitude = self->swell_height / 4.0 * sqrt (2.0 / N_SWELL);
	}
}

/* How high each wave has to be. */
static void
aim (LrgSea *self)
{
	gdouble  sum = 0.0;
	gboolean mixed = FALSE;
	guint    i;
	guint    j;

	if (self->own)
		return;
	for (i = 0; i < self->n_wind; i++)
	{
		Wave   *w = &self->waves[i];
		gdouble energy = 0.0;

		mixed = mixed || w->stale;
		if (w->leaving)
		{
			w->target = 0.0;
			continue;
		}
		for (j = 0; j < 4; j++)
			energy += 0.25 * (w->high - w->low) * lrg_sea_get_spectrum_at (self, w->low + (w->high - w->low) * (0.125 + 0.25 * j));
		w->target = sqrt (2.0 * MAX (energy, 0.0));
		sum += energy;
	}
	if (mixed && sum > 0.0)
	{
		/* while waves of two plans are there some of the spectrum has two of
		 * them and some none: all together they have its energy */
		const gdouble step = pow (self->plan_high / self->plan_low, 1.0 / 64.0);
		gdouble       all = 0.0;
		gdouble       f = self->plan_low;
		gdouble       scale;

		for (i = 0; i < 64; i++, f *= step)
			all += f * (step - 1.0) * lrg_sea_get_spectrum_at (self, f * sqrt (step));
		scale = sqrt (CLAMP (all / sum, 0.1, 3.0));
		for (i = 0; i < self->n_wind; i++)
			self->waves[i].target *= scale;
	}
}

/* Pressure and lift without what is too low to see, side by side for sums. */
static void
gather (LrgSea *self)
{
	const gdouble whole = lrg_sea_get_whitecaps (self);
	gdouble       energy = 0.0;
	gdouble       slope = 0.0;
	gdouble       lift = 0.0;
	gdouble       highest = 0.0;
	guint         n = 0;
	guint         i;

	for (i = 0; i < self->n; i++)
	{
		const Wave   *w = &self->waves[i];
		const gdouble kh = w->k * self->depth;

		if (!(w->amplitude > 1e-5) || !(w->k > 0.0))
			continue;
		self->kx[n] = w->k * w->direction[0] / TAU;
		self->kz[n] = w->k * w->direction[1] / TAU;
		self->ph[n] = w->phase;
		self->dx[n] = (gfloat) w->direction[0];
		self->dz[n] = (gfloat) w->direction[1];
		self->k[n] = (gfloat) w->k;
		self->w[n] = (gfloat) (TAU * w->frequency);
		self->amp[n] = (gfloat) w->amplitude;
		/* over very shallow ground linear theory would fold the surface */
		self->flat[n] = (gfloat) MIN (1.0 / tanh (MAX (kh, 1e-6)), 0.7 / MAX (w->k * w->amplitude, 1e-9));
		self->kh2[n] = (gfloat) MIN (2.0 * kh, 1e6);
		energy += 0.5 * w->amplitude * w->amplitude;
		slope += 0.5 * w->k * w->k * w->amplitude * w->amplitude;
		lift += 0.5 * w->k * w->amplitude * w->amplitude * self->flat[n];
		highest += w->amplitude;
		n++;
	}
	self->n_live = n;
	for (; n % LANES != 0; n++)
	{
		self->kx[n] = self->kz[n] = self->ph[n] = 0.0;
		self->dx[n] = self->dz[n] = self->k[n] = self->w[n] = self->amp[n] = self->flat[n] = self->kh2[n] = 0.0f;
	}
	self->significant = (gfloat) (4.0 * sqrt (energy));
	self->slope2 = (gfloat) slope;
	self->lift = (gfloat) lift;
	self->highest = (gfloat) (highest + lift);
	{
		/* the fold is nearly normal about 1 with the slope's variance: below
		 * which value lies the share that is white?  (Abramowitz and Stegun
		 * 26.2.23) */
		const gdouble p = CLAMP (whole, 1e-9, 0.5);
		const gdouble t = sqrt (-2.0 * log (p));
		const gdouble z = t - (2.515517 + t * (0.802853 + t * 0.010328)) / (1.0 + t * (1.432788 + t * (0.189269 + t * 0.001308)));

		self->breaks = whole > 1e-9 ? (gfloat) (1.0 - z * sqrt (slope)) : -1.0f;
	}
}

/* ==========================================================================
 * Setting
 * ========================================================================== */

static void
settle_waves (LrgSea *self)
{
	guint i;

	self->own = FALSE;
	make_plan (self);
	self->draws = 0;
	for (i = 0; i < self->n_wind; i++)
		draw_wave (self, i);
	draw_swell (self);
	aim (self);
	for (i = 0; i < self->n_wind; i++)
		self->waves[i].amplitude = self->waves[i].target;
	gather (self);
}

/* After something other than the wind has changed. */
static void
changed (LrgSea *self)
{
	if (self->own)
		return;
	settle_waves (self);
}

static void
lrg_sea_class_init (LrgSeaClass *klass)
{
	(void) klass;
}

static void
lrg_sea_init (LrgSea *self)
{
	self->fetch = 1e6f;
	self->depth = 1000.0f;
	self->peakedness = 3.3f;
	self->swell_period = 10.0f;
	self->swell_way[0] = 1.0f;
	self->n_wind = 96;
	self->shortest = 1.0f;
	self->seed = 1;
	self->growth = 1.0f;
	settle_waves (self);
}

LrgSea *
lrg_sea_new (void)
{
	return g_object_new (LRG_TYPE_SEA, NULL);
}

void
lrg_sea_set_wind (LrgSea *self,
                  gfloat  x,
                  gfloat  z)
{
	gdouble before;
	gdouble now;
	guint   i;

	g_return_if_fail (LRG_IS_SEA (self));
	if (!isfinite (x) || !isfinite (z))
		return;
	now = hypot (x, z);
	if (now > MOST_WIND_SPEED)
	{
		x *= (gfloat) (MOST_WIND_SPEED / now);
		z *= (gfloat) (MOST_WIND_SPEED / now);
		now = MOST_WIND_SPEED;
	}
	if (x == self->wind[0] && z == self->wind[1])
		return;
	before = wind_speed (self);
	self->wind[0] = x;
	self->wind[1] = z;
	/* The energy that is there stays: it goes with X U2.  So a sea may have more
	 * than a wind that drops could give it; that dies away in time, and when the
	 * wind is back at once, all is as before. */
	before = MAX (before, CALM);
	self->grown *= before * before / MAX (now * now, CALM * CALM);
	if (self->own || now < CALM)
		return;
	{
		const gdouble way = atan2 (z, x);
		const gdouble low = self->plan_low;
		const gdouble high = self->plan_high;
		const gdouble old = self->plan_way;
		gboolean      other;

		make_plan (self);
		other = fabs (remainder (way - old, TAU)) > 0.35 || self->plan_low < 0.8 * low || self->plan_low > 1.6 * low;
		if (!other)
		{
			self->plan_low = low;
			self->plan_high = high;
			self->plan_way = old;
			return;
		}
	}
	for (i = 0; i < self->n_wind; i++)
		self->waves[i].stale = TRUE;
}

void
lrg_sea_get_wind (LrgSea *self,
                  gfloat *out_x,
                  gfloat *out_z)
{
	g_return_if_fail (LRG_IS_SEA (self));
	if (out_x != NULL)
		*out_x = self->wind[0];
	if (out_z != NULL)
		*out_z = self->wind[1];
}

void
lrg_sea_set_fetch (LrgSea *self,
                   gfloat  fetch)
{
	g_return_if_fail (LRG_IS_SEA (self));
	if (!isfinite (fetch))
		return;
	self->fetch = CLAMP (fetch, 1.0f, 1e8f);
	self->grown = MIN (self->grown, self->fetch);
}

void
lrg_sea_set_depth (LrgSea *self,
                   gfloat  depth)
{
	guint i;

	g_return_if_fail (LRG_IS_SEA (self));
	if (isnan (depth))
		return;
	depth = CLAMP (depth, 0.05f, 20000.0f);
	if (depth == self->depth)
		return;
	self->depth = depth;
	for (i = 0; i < self->n; i++)
		set_frequency (self, &self->waves[i], self->waves[i].frequency);
	aim (self);
	gather (self);
}

gfloat
lrg_sea_get_depth (LrgSea *self)
{
	g_return_val_if_fail (LRG_IS_SEA (self), 0.0f);
	return self->depth;
}

void
lrg_sea_set_spectrum (LrgSea         *self,
                      LrgSeaSpectrum  spectrum,
                      gfloat          peakedness)
{
	g_return_if_fail (LRG_IS_SEA (self));
	g_return_if_fail (spectrum <= LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ);
	peakedness = isfinite (peakedness) ? CLAMP (peakedness, 1.0f, 10.0f) : 3.3f;
	if (spectrum == self->spectrum && peakedness == self->peakedness)
		return;
	self->spectrum = spectrum;
	self->peakedness = peakedness;
	changed (self);
}

void
lrg_sea_set_swell (LrgSea *self,
                   gfloat  height,
                   gfloat  period,
                   gfloat  x,
                   gfloat  z)
{
	g_return_if_fail (LRG_IS_SEA (self));
	if (!isfinite (height) || !isfinite (period) || !isfinite (x) || !isfinite (z))
		return;
	if (x == 0.0f && z == 0.0f)
		x = 1.0f;
	period = CLAMP (period, 1.0f, 60.0f);
	/* steeper than a seventh of its length no wave can be (Michell 1893) */
	height = CLAMP (height, 0.0f, (gfloat) (GRAVITY * period * period / TAU / 7.0));
	if (height == self->swell_height && period == self->swell_period && x == self->swell_way[0] && z == self->swell_way[1])
		return;
	self->swell_height = height;
	self->swell_period = period;
	self->swell_way[0] = x;
	self->swell_way[1] = z;
	if (self->own)
		return;
	draw_swell (self);
	gather (self);
}

void
lrg_sea_set_level (LrgSea *self,
                   gfloat  level)
{
	g_return_if_fail (LRG_IS_SEA (self));
	if (isfinite (level))
		self->level = level;
}

gfloat
lrg_sea_get_level (LrgSea *self)
{
	g_return_val_if_fail (LRG_IS_SEA (self), 0.0f);
	return self->level;
}

void
lrg_sea_set_n_waves (LrgSea *self,
                     guint   n_waves,
                     gfloat  shortest)
{
	g_return_if_fail (LRG_IS_SEA (self));
	n_waves = CLAMP (n_waves, 8u, (guint) MOST_WIND);
	shortest = isfinite (shortest) ? CLAMP (shortest, 0.1f, 1000.0f) : 1.0f;
	if (n_waves == self->n_wind && shortest == self->shortest)
		return;
	self->n_wind = n_waves;
	self->shortest = shortest;
	changed (self);
}

void
lrg_sea_set_seed (LrgSea  *self,
                  guint32  seed)
{
	g_return_if_fail (LRG_IS_SEA (self));
	if (seed == self->seed)
		return;
	self->seed = seed;
	changed (self);
}

void
lrg_sea_set_growth (LrgSea *self,
                    gfloat  factor)
{
	g_return_if_fail (LRG_IS_SEA (self));
	if (isfinite (factor))
		self->growth = CLAMP (factor, 0.0f, 1e6f);
}

void
lrg_sea_settle (LrgSea *self,
                gfloat  hours)
{
	const gdouble speed = LRG_IS_SEA (self) ? wind_speed (self) : 0.0;

	g_return_if_fail (LRG_IS_SEA (self));
	if (isnan (hours))
		return;
	self->grown = most_grown (self);
	if (hours >= 0.0f && speed > CALM)
	{
		/* a sea that has grown for a time is like one with a fetch:
		 * g t / U = 68.8 (g X / U2)^(2/3) (Shore Protection Manual 1984) */
		const gdouble t = GRAVITY * MIN ((gdouble) hours, 1e5) * 3600.0 / speed;

		self->grown = MIN (self->grown, pow (t / 68.8, 1.5) * speed * speed / GRAVITY);
	}
	settle_waves (self);
}

/* s: what the wind does not feed breaks and rubs itself away, the short ones
 * first; how fast is an estimate. */
static gdouble
dies_in (gdouble frequency)
{
	return CLAMP (6.0 / (frequency * frequency), 5.0, 600.0);
}

void
lrg_sea_advance (LrgSea  *self,
                 gdouble  dt)
{
	const gdouble speed = LRG_IS_SEA (self) ? wind_speed (self) : 0.0;
	guint         i;

	g_return_if_fail (LRG_IS_SEA (self));
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	for (i = 0; i < self->n; i++)
	{
		Wave *w = &self->waves[i];

		w->phase = fmod (w->phase - fmod (w->frequency * dt, 1.0), 1.0);
	}
	if (!self->own)
	{
		const gdouble time = MIN (dt * self->growth, 1e7);

		const gdouble most = most_grown (self);

		if (self->grown > most)
		{
			/* as fast as its longest waves do below: energy is height squared */
			const gdouble period = 1.0 / (FULL_PEAK * GRAVITY) * sqrt (MAX (self->significant, 1e-3) * GRAVITY / 0.21);

			self->grown = most + (self->grown - most) * exp (-2.0 * time / dies_in (1.0 / period));
		}
		else if (speed > CALM && time > 0.0)
		{
			const gdouble all = GRAVITY / (speed * speed);
			const gdouble t = 68.8 * pow (MAX (self->grown * all, 0.0), 2.0 / 3.0) + GRAVITY * time / speed;

			self->grown = MIN (pow (t / 68.8, 1.5) / all, most);
		}
		/* a few at a time become waves of the new wind, the long ones first */
		{
			guint leaving = 0;

			for (i = 0; i < self->n_wind; i++)
				leaving += self->waves[i].leaving ? 1 : 0;
			for (i = 0; i < self->n_wind && leaving < MAX (self->n_wind / 8, 1u); i++)
				if (self->waves[i].stale && !self->waves[i].leaving)
				{
					self->waves[i].leaving = TRUE;
					leaving++;
				}
		}
		aim (self);
		for (i = 0; i < self->n_wind; i++)
		{
			Wave         *w = &self->waves[i];
			const gdouble slow = w->target > w->amplitude ? 20.0 : dies_in (w->frequency);

			/* however fast it all goes, no wave stands up at once */
			w->amplitude += (w->target - w->amplitude) * (1.0 - exp (-MIN (time / slow, dt / 8.0)));
			if (w->leaving && w->amplitude < 1e-3)
				draw_wave (self, i);
		}
	}
	gather (self);
}

void
lrg_sea_set_waves (LrgSea       *self,
                   const gfloat *waves,
                   gsize         n_floats)
{
	guint n = (guint) MIN (n_floats / 5, (gsize) LRG_SEA_MAX_WAVES);
	guint i;

	g_return_if_fail (LRG_IS_SEA (self));
	g_return_if_fail (waves != NULL || n_floats == 0);
	self->own = TRUE;
	self->n = 0;
	for (i = 0; i < n; i++)
	{
		const gfloat *in = &waves[i * 5];
		Wave         *w = &self->waves[self->n];
		const gdouble way = hypot (in[0], in[1]);
		gdouble       k;

		if (!isfinite (way) || !(way > 0.0) || !isfinite (in[2]) || !(in[3] > 0.0f) || !isfinite (in[3]) || !isfinite (in[4]))
			continue;
		memset (w, 0, sizeof *w);
		w->direction[0] = in[0] / way;
		w->direction[1] = in[1] / way;
		w->k = k = TAU / MAX (in[3], 0.01f);
		w->frequency = sqrt (GRAVITY * k * tanh (MIN (k * self->depth, 50.0))) / TAU;
		w->amplitude = w->target = CLAMP (in[2], 0.0f, 0.5f / (gfloat) k);
		w->phase = fmod (in[4], 1.0);
		self->n++;
	}
	gather (self);
}

/* ==========================================================================
 * The sum
 * ========================================================================== */

typedef struct
{
	gfloat move[3];
	gfloat velocity[3];
	gfloat acceleration[3];
	gfloat rise[2];       /* of the height with a */
	gfloat pull[3];       /* of the way sideways with a: xx, zz, xz */
	gfloat dynamic;       /* the head that is not hydrostatic from c */
	gfloat drift[2];
	gfloat lift;
} Sum;

/* e^x for x <= 0, to 1e-6. */
#define EXP_OF(out, in) \
	do { \
		const gfloat x_ = ((in) > -80.0f ? (in) : -80.0f) * 1.44269504f; \
		const gint   n_ = (gint) (x_ - 0.5f); \
		const gfloat r_ = (x_ - (gfloat) n_) * 0.693147181f; \
		union { gint i; gfloat f; } u_; \
		u_.i = (n_ + 127) << 23; \
		(out) = u_.f * (1.0f + r_ * (1.0f + r_ * (0.5f + r_ * (0.166666667f + r_ * (0.0416666667f + r_ * (0.00833333333f + r_ * 0.00138888889f)))))); \
	} while (0)

/* The phases of eight waves as sine and cosine: whole turns are taken off in
 * double, so that it is as good far from the origin. */
#define PHASES(base) \
	for (l = 0; l < LANES; l++) \
	{ \
		const gdouble t = self->kx[(base) + l] * a + self->kz[(base) + l] * b + self->ph[(base) + l]; \
		const gdouble whole = (t + 6755399441055744.0) - 6755399441055744.0; \
		turn[l] = (gfloat) (t - whole); \
	} \
	for (l = 0; l < LANES; l++) \
	{ \
		const gfloat r = turn[l]; \
		const gfloat over = (r < 0.0f ? -r : r) - 0.25f; \
		const gfloat side = r < 0.0f ? -0.5f : 0.5f; \
		const gfloat q = (over > 0.0f ? side - r : r) * 6.28318531f; \
		const gfloat sign = over > 0.0f ? -1.0f : 1.0f; \
		const gfloat q2 = q * q; \
		s[l] = q * (1.0f + q2 * (-0.166666667f + q2 * (8.33333333e-3f + q2 * (-1.98412698e-4f + q2 * 2.7526e-6f)))); \
		c[l] = sign * (1.0f + q2 * (-0.5f + q2 * (0.0416666667f + q2 * (-1.38888889e-3f + q2 * (2.48015873e-5f - q2 * 2.7e-7f))))); \
	}

/* The way of the water that was at (@a, @b) on the surface. */
static SEA_HOT void
sum_moves (const LrgSea *self,
           gdouble       a,
           gdouble       b,
           gfloat       *out)
{
	gfloat x[LANES] __attribute__ ((aligned (32))) = { 0.0f };
	gfloat y[LANES] __attribute__ ((aligned (32))) = { 0.0f };
	gfloat z[LANES] __attribute__ ((aligned (32))) = { 0.0f };
	gfloat turn[LANES] __attribute__ ((aligned (32)));
	gfloat s[LANES] __attribute__ ((aligned (32)));
	gfloat c[LANES] __attribute__ ((aligned (32)));
	guint  i;
	guint  l;

	for (i = 0; i < self->n_live; i += LANES)
	{
		PHASES (i)
		for (l = 0; l < LANES; l++)
		{
			const gfloat ac = self->amp[i + l] * self->flat[i + l] * c[l];

			x[l] += ac * self->dx[i + l];
			z[l] += ac * self->dz[i + l];
			y[l] += self->amp[i + l] * s[l];
		}
	}
	out[0] = out[1] = out[2] = 0.0f;
	for (l = 0; l < LANES; l++)
	{
		out[0] += x[l];
		out[1] += y[l];
		out[2] += z[l];
	}
}

/* All of it for the water that was at (@a, @b) and @deep below the surface. */
static SEA_HOT void
sum_all (const LrgSea *self,
         gdouble       a,
         gdouble       b,
         gfloat        deep,
         Sum          *out)
{
	gfloat at[18][LANES] __attribute__ ((aligned (32)));
	gfloat turn[LANES] __attribute__ ((aligned (32)));
	gfloat s[LANES] __attribute__ ((aligned (32)));
	gfloat c[LANES] __attribute__ ((aligned (32)));
	gfloat flat[LANES] __attribute__ ((aligned (32)));
	gfloat up[LANES] __attribute__ ((aligned (32)));
	gfloat press[LANES] __attribute__ ((aligned (32)));
	gfloat total[18];
	guint  i;
	guint  j;
	guint  l;

	memset (at, 0, sizeof at);
	for (i = 0; i < self->n_live; i += LANES)
	{
		PHASES (i)
		for (l = 0; l < LANES; l++)
		{
			/* cosh and sinh of k (depth - deep) over sinh and cosh of k depth,
			 * without numbers that overflow */
			const gfloat kd = self->k[i + l] * deep;
			gfloat       e;
			gfloat       f;
			gfloat       t;

			EXP_OF (e, -kd);
			EXP_OF (f, kd - self->kh2[i + l]);
			EXP_OF (t, -self->kh2[i + l]);
			t = t < 0.999f ? t : 0.999f;
			up[l] = (e - f) / (1.0f - t);
			press[l] = (e + f) / (1.0f + t);
			flat[l] = (e + f) / (1.0f - t);
			flat[l] = flat[l] < self->flat[i + l] ? flat[l] : self->flat[i + l];
			up[l] = up[l] > 0.0f ? up[l] : 0.0f;
		}
		for (l = 0; l < LANES; l++)
		{
			const gfloat amp = self->amp[i + l];
			const gfloat w = self->w[i + l];
			const gfloat k = self->k[i + l];
			const gfloat dx = self->dx[i + l];
			const gfloat dz = self->dz[i + l];
			const gfloat hc = amp * flat[l] * c[l];
			const gfloat hs = amp * flat[l] * s[l];
			const gfloat vc = amp * up[l] * c[l];
			const gfloat vs = amp * up[l] * s[l];
			const gfloat stokes = 0.5f * w * k * amp * amp * (flat[l] * flat[l] + up[l] * up[l]);

			at[0][l] += hc * dx;
			at[1][l] += vs;
			at[2][l] += hc * dz;
			at[3][l] += w * hs * dx;
			at[4][l] -= w * vc;
			at[5][l] += w * hs * dz;
			at[6][l] -= w * w * hc * dx;
			at[7][l] -= w * w * vs;
			at[8][l] -= w * w * hc * dz;
			at[9][l] += k * vc * dx;
			at[10][l] += k * vc * dz;
			at[11][l] -= k * hs * dx * dx;
			at[12][l] -= k * hs * dz * dz;
			at[13][l] -= k * hs * dx * dz;
			at[14][l] += amp * (press[l] - up[l]) * s[l];
			at[15][l] += stokes * dx;
			at[16][l] += stokes * dz;
			at[17][l] += 0.5f * k * amp * amp * flat[l] * up[l];
		}
	}
	for (j = 0; j < 18; j++)
	{
		total[j] = 0.0f;
		for (l = 0; l < LANES; l++)
			total[j] += at[j][l];
	}
	memcpy (out->move, &total[0], sizeof out->move);
	memcpy (out->velocity, &total[3], sizeof out->velocity);
	memcpy (out->acceleration, &total[6], sizeof out->acceleration);
	memcpy (out->rise, &total[9], sizeof out->rise);
	memcpy (out->pull, &total[11], sizeof out->pull);
	out->dynamic = total[14];
	out->drift[0] = total[15];
	out->drift[1] = total[16];
	out->lift = total[17];
}

#define FOLD_ROW (32)

/* The fold at up to FOLD_ROW places in a row: from one to the next each wave
 * only turns by the same angle. */
static SEA_HOT void
sum_folds (const LrgSea *self,
           gdouble       a,
           gdouble       b,
           gdouble       step,
           guint         n,
           gfloat       *out)
{
	gfloat at[FOLD_ROW][3][LANES] __attribute__ ((aligned (32)));
	gfloat turn[LANES] __attribute__ ((aligned (32)));
	gfloat s[LANES] __attribute__ ((aligned (32)));
	gfloat c[LANES] __attribute__ ((aligned (32)));
	gfloat ds[LANES] __attribute__ ((aligned (32)));
	gfloat dc[LANES] __attribute__ ((aligned (32)));
	gfloat xx[LANES] __attribute__ ((aligned (32)));
	gfloat xz[LANES] __attribute__ ((aligned (32)));
	gfloat zz[LANES] __attribute__ ((aligned (32)));
	guint  i;
	guint  j;
	guint  l;

	memset (at, 0, sizeof at);
	for (i = 0; i < self->n_live; i += LANES)
	{
		for (l = 0; l < LANES; l++)
		{
			const gfloat w = self->k[i + l] * self->amp[i + l] * self->flat[i + l];

			xx[l] = w * self->dx[i + l] * self->dx[i + l];
			xz[l] = w * self->dx[i + l] * self->dz[i + l];
			zz[l] = w * self->dz[i + l] * self->dz[i + l];
			ds[l] = (gfloat) sin (TAU * self->kx[i + l] * step);
			dc[l] = (gfloat) cos (TAU * self->kx[i + l] * step);
		}
		PHASES (i)
		for (j = 0; j < n; j++)
			for (l = 0; l < LANES; l++)
			{
				const gfloat t = s[l];

				at[j][0][l] += xx[l] * t;
				at[j][1][l] += xz[l] * t;
				at[j][2][l] += zz[l] * t;
				s[l] = t * dc[l] + c[l] * ds[l];
				c[l] = c[l] * dc[l] - t * ds[l];
			}
	}
	for (j = 0; j < n; j++)
	{
		gfloat x = 1.0f, y = 0.0f, z = 1.0f;

		for (l = 0; l < LANES; l++)
		{
			x -= at[j][0][l];
			y -= at[j][1][l];
			z -= at[j][2][l];
		}
		out[j] = x * z - y * y;
	}
}

/* Where the water of the surface over (@x, @z) was at rest; returns how high it
 * is above the still level. */
static gfloat
find_surface (const LrgSea *self,
              gdouble       x,
              gdouble       z,
              gdouble      *a,
              gdouble      *b)
{
	gfloat move[3];
	guint  i;

	*a = x;
	*b = z;
	for (i = 0; i < 12; i++)
	{
		gdouble na;
		gdouble nb;
		gdouble off;

		sum_moves (self, *a, *b, move);
		na = x - move[0];
		nb = z - move[2];
		off = fabs (na - *a) + fabs (nb - *b);
		/* where it is steep the rounds go to and fro */
		*a = i < 4 ? na : 0.5 * (*a + na);
		*b = i < 4 ? nb : 0.5 * (*b + nb);
		if (off < 1e-3)
			break;
	}
	return move[1] + self->lift;
}

gfloat
lrg_sea_get_height (LrgSea *self,
                    gfloat  x,
                    gfloat  z)
{
	gdouble a;
	gdouble b;

	g_return_val_if_fail (LRG_IS_SEA (self), 0.0f);
	if (!(fabsf (x) < 1e8f) || !(fabsf (z) < 1e8f) || self->n_live == 0)
		return self->level;
	return self->level + find_surface (self, x, z, &a, &b);
}

void
lrg_sea_sample (LrgSea       *self,
                const gfloat *point,
                LrgSeaPoint  *out)
{
	gdouble rest[2];

	g_return_if_fail (LRG_IS_SEA (self));
	g_return_if_fail (point != NULL && out != NULL);
	_lrg_sea_sample_rest (self, point, out, rest);
}

void
_lrg_sea_sample_rest (LrgSea       *self,
                      const gfloat *point,
                      LrgSeaPoint  *out,
                      gdouble      *out_rest)
{
	Sum     sum;
	gdouble a;
	gdouble b;
	gdouble det;
	gdouble y;
	gfloat  deep = 0.0f;
	guint   i;

	out_rest[0] = isfinite (point[0]) ? point[0] : 0.0;
	out_rest[1] = isfinite (point[2]) ? point[2] : 0.0;
	memset (out, 0, sizeof *out);
	out->surface = out->head = self->level;
	out->fold = 1.0f;
	if (self->n_live == 0 || !(fabsf (point[0]) < 1e8f) || !(fabsf (point[2]) < 1e8f))
		return;
	out->surface = self->level + find_surface (self, point[0], point[2], &a, &b);
	out_rest[0] = a;
	out_rest[1] = b;
	sum_all (self, a, b, 0.0f, &sum);
	det = (1.0 + sum.pull[0]) * (1.0 + sum.pull[1]) - sum.pull[2] * sum.pull[2];
	out->fold = (gfloat) det;
	det = MAX (det, 0.1);
	out->slope[0] = (gfloat) (((1.0 + sum.pull[1]) * sum.rise[0] - sum.pull[2] * sum.rise[1]) / det);
	out->slope[1] = (gfloat) (((1.0 + sum.pull[0]) * sum.rise[1] - sum.pull[2] * sum.rise[0]) / det);
	out->head = out->surface;
	y = isfinite (point[1]) ? (gdouble) point[1] - self->level : 0.0;
	if (y < (gdouble) out->surface - self->level - 1e-4)
	{
		/* below it: the same for a place that was @deep below */
		deep = (gfloat) CLAMP ((gdouble) out->surface - self->level - y, 0.0, (gdouble) self->depth);
		for (i = 0; i < 8; i++)
		{
			gdouble na;
			gdouble nb;
			gdouble nd;
			gdouble off;

			sum_all (self, a, b, deep, &sum);
			na = point[0] - sum.move[0];
			nb = point[2] - sum.move[2];
			nd = CLAMP (sum.move[1] + sum.lift - y, 0.0, (gdouble) self->depth);
			off = fabs (na - a) + fabs (nb - b) + fabs (nd - deep);
			a = na;
			b = nb;
			deep = (gfloat) nd;
			if (off < 5e-3)
				break;
		}
		out->head = (gfloat) (self->level + y + deep + sum.dynamic);
	}
	for (i = 0; i < 3; i++)
	{
		out->velocity[i] = sum.velocity[i];
		out->acceleration[i] = sum.acceleration[i];
	}
	/* what the circles of real waves do not close (Stokes 1847) */
	out->velocity[0] += sum.drift[0];
	out->velocity[2] += sum.drift[1];
}

/* ==========================================================================
 * Numbers of it
 * ========================================================================== */

gfloat
lrg_sea_get_significant_height (LrgSea *self)
{
	g_return_val_if_fail (LRG_IS_SEA (self), 0.0f);
	return self->significant;
}

gfloat
lrg_sea_get_peak_period (LrgSea *self)
{
	gdouble speed;

	g_return_val_if_fail (LRG_IS_SEA (self), 0.0f);
	speed = wind_speed (self);
	if (speed < CALM || self->own || (self->grown <= 0.0 && self->spectrum != LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ))
		return 0.0f;
	return (gfloat) (1.0 / peak_at (speed, reduced_fetch (self, speed)));
}

gfloat
lrg_sea_get_whitecaps (LrgSea *self)
{
	g_return_val_if_fail (LRG_IS_SEA (self), 0.0f);
	if (self->own)
		return 0.0f;
	return (gfloat) MIN (3.84e-6 * pow (wind_speed (self), 3.41), 1.0);
}

gfloat
lrg_sea_get_mean_square_slope (LrgSea *self,
                               gfloat *out_waves)
{
	g_return_val_if_fail (LRG_IS_SEA (self), 0.0f);
	if (out_waves != NULL)
		*out_waves = self->slope2;
	if (self->own)
		return self->slope2;
	return MAX ((gfloat) (0.003 + 0.00512 * wind_speed (self)), self->slope2);
}

guint
lrg_sea_get_n_waves (LrgSea *self)
{
	g_return_val_if_fail (LRG_IS_SEA (self), 0);
	return self->n_live;
}

gboolean
lrg_sea_get_wave (LrgSea *self,
                  guint   index,
                  gfloat *out_direction,
                  gfloat *out_amplitude,
                  gfloat *out_length,
                  gfloat *out_frequency)
{
	g_return_val_if_fail (LRG_IS_SEA (self), FALSE);
	if (index >= self->n_live)
		return FALSE;
	if (out_direction != NULL)
	{
		out_direction[0] = self->dx[index];
		out_direction[1] = self->dz[index];
	}
	if (out_amplitude != NULL)
		*out_amplitude = self->amp[index];
	if (out_length != NULL)
		*out_length = (gfloat) (TAU / self->k[index]);
	if (out_frequency != NULL)
		*out_frequency = (gfloat) (self->w[index] / TAU);
	return TRUE;
}

guint
_lrg_sea_upload (LrgSea  *self,
                 gdouble  x,
                 gdouble  z,
                 gfloat  *a,
                 gfloat  *b)
{
	guint8 order[LRG_SEA_MAX_WAVES];
	gfloat left = 0.0f;
	guint  i;
	guint  j;

	for (i = 0; i < self->n_live; i++)
	{
		for (j = i; j > 0 && self->k[order[j - 1]] > self->k[i]; j--)
			order[j] = order[j - 1];
		order[j] = (guint8) i;
	}
	for (i = self->n_live; i-- > 0;)
	{
		const guint   w = order[i];
		const gdouble turns = self->kx[w] * x + self->kz[w] * z + self->ph[w];

		left += 0.5f * self->k[w] * self->k[w] * self->amp[w] * self->amp[w];
		a[i * 4 + 0] = self->dx[w];
		a[i * 4 + 1] = self->dz[w];
		a[i * 4 + 2] = self->amp[w];
		a[i * 4 + 3] = self->k[w];
		b[i * 4 + 0] = (gfloat) (TAU * (turns - floor (turns)));
		b[i * 4 + 1] = self->flat[w];
		b[i * 4 + 2] = left;
		b[i * 4 + 3] = 0.0f;
	}
	return self->n_live;
}

void
_lrg_sea_fold_row (LrgSea  *self,
                   gdouble  a,
                   gdouble  b,
                   gdouble  step,
                   guint    n,
                   gfloat  *out)
{
	guint i;

	for (i = 0; i < n; i += FOLD_ROW)
		sum_folds (self, a + step * i, b, step, MIN (n - i, (guint) FOLD_ROW), &out[i]);
}

void
_lrg_sea_move (LrgSea  *self,
               gdouble  a,
               gdouble  b,
               gfloat  *out)
{
	sum_moves (self, a, b, out);
}

void
_lrg_sea_find_rest (LrgSea  *self,
                    gdouble  x,
                    gdouble  z,
                    gdouble *out_a,
                    gdouble *out_b)
{
	*out_a = x;
	*out_b = z;
	if (self->n_live > 0 && fabs (x) < 1e8 && fabs (z) < 1e8)
		(void) find_surface (self, x, z, out_a, out_b);
}

#define ROOTS     (128)
#define ROOTS_TOP (2.5)

/* (y / tanh y)^1/2 for y from 0 to ROOTS_TOP: k h over y^1/2, and so smooth that
 * lines between its places are right to 2e-5. */
static const gdouble *
get_roots (void)
{
	static gdouble roots[ROOTS + 2];
	static gsize   ready = 0;

	if (g_once_init_enter (&ready))
	{
		guint i;

		for (i = 0; i < ROOTS + 2; i++)
		{
			const gdouble y = ROOTS_TOP * i / ROOTS;

			roots[i] = i == 0 ? 1.0 : sqrt (y / tanh (y));
		}
		g_once_init_leave (&ready, 1);
	}
	return roots;
}

void
_lrg_sea_long_row (LrgSea       *self,
                   gdouble       x,
                   gdouble       z,
                   gdouble       step,
                   guint         n,
                   const gfloat *depths,
                   gfloat       *height,
                   gfloat       *flow_x,
                   gfloat       *flow_z)
{
	const gdouble *roots = get_roots ();
	gfloat         least = G_MAXFLOAT;
	guint          i;
	guint          p;

	memset (height, 0, n * sizeof *height);
	memset (flow_x, 0, n * sizeof *flow_x);
	memset (flow_z, 0, n * sizeof *flow_z);
	for (p = 0; p < n; p++)
		if (depths[p] > 0.0f)
			least = MIN (least, depths[p]);
	for (i = 0; i < self->n_live; i++)
	{
		const gdouble per = (gdouble) self->w[i] * self->w[i] / GRAVITY;
		const gdouble first = TAU * (self->kx[i] * x + self->kz[i] * z + self->ph[i]);
		const gdouble turn = TAU * self->kx[i] * step;
		const gdouble tc = cos (turn);
		const gdouble ts = sin (turn);
		gdouble       c = cos (first);
		gdouble       s = sin (first);

		if (per * least >= ROOTS_TOP)
			continue;
		for (p = 0; p < n; p++)
		{
			const gdouble y = per * depths[p];
			const gdouble was = c;

			if (depths[p] > 0.0f && y < ROOTS_TOP)
			{
				const gdouble at = y * (ROOTS / ROOTS_TOP);
				const guint   j = (guint) at;
				const gdouble kh = sqrt (y) * (roots[j] + (at - j) * (roots[j + 1] - roots[j]));
				/* shallow water is right for long waves only */
				const gdouble share = CLAMP (2.5 - kh, 0.0, 1.0);
				const gdouble h = share * self->amp[i] * s;
				const gdouble q = h * self->w[i] * depths[p] / MAX (kh, 1e-6);

				height[p] += (gfloat) h;
				flow_x[p] += (gfloat) (q * self->dx[i]);
				flow_z[p] += (gfloat) (q * self->dz[i]);
			}
			/* from one place to the next each wave turns by the same angle */
			c = c * tc - s * ts;
			s = s * tc + was * ts;
		}
	}
}

gfloat
_lrg_sea_get_period (LrgSea *self)
{
	gdouble energy = 0.0;
	gdouble time = 0.0;
	guint   i;

	for (i = 0; i < self->n_live; i++)
	{
		const gdouble e = (gdouble) self->amp[i] * self->amp[i];

		energy += e;
		time += e * TAU / self->w[i];
	}
	return energy > 0.0 ? (gfloat) (time / energy) : 0.0f;
}

gfloat
_lrg_sea_get_lift (LrgSea *self)
{
	return self->lift;
}

gfloat
_lrg_sea_get_breaks (LrgSea *self)
{
	return self->breaks;
}

gfloat
_lrg_sea_get_highest (LrgSea *self)
{
	return self->highest;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

gchar *
_lrg_sea_to_text (LrgSea *self)
{
	GString *text = g_string_new ("sea1");
	gchar    number[G_ASCII_DTOSTR_BUF_SIZE];
	guint    i;
	guint    j;

	g_string_append_printf (text, " %u %u %u %d", self->n, self->n_wind, self->draws, self->own ? 1 : 0);
	{
		/* how far it has grown says nothing without the wind that it is meant for */
		const gdouble all[6] = { self->grown, self->plan_low, self->plan_high, self->plan_way, self->wind[0], self->wind[1] };

		for (j = 0; j < 6; j++)
			g_string_append_printf (text, " %s", g_ascii_dtostr (number, sizeof number, all[j]));
	}
	for (i = 0; i < self->n; i++)
	{
		const Wave   *w = &self->waves[i];
		const gdouble all[9] = { w->frequency, w->low, w->high, w->direction[0], w->direction[1], w->phase, w->amplitude, w->target, w->stale ? 1.0 : 0.0 };

		for (j = 0; j < 9; j++)
			g_string_append_printf (text, " %s", g_ascii_dtostr (number, sizeof number, all[j]));
	}
	return g_string_free (text, FALSE);
}

/* The numbers before those of the waves.  A calm leaves a sea with the energy of
 * the largest fetch and the strongest wind as so much fetch of its own. */
#define HEAD       (10)
#define MOST_GROWN (1e8 * MOST_WIND_SPEED * MOST_WIND_SPEED / (CALM * CALM) * 1.001)

gboolean
_lrg_sea_from_text (LrgSea      *self,
                    const gchar *text)
{
	g_auto(GStrv)    parts = g_strsplit (text, " ", -1);
	const guint      n_parts = g_strv_length (parts);
	g_autofree Wave *waves = NULL;
	gdouble          head[HEAD];
	guint            n;
	guint            i;
	guint            j;

	if (n_parts < 1 + HEAD || strcmp (parts[0], "sea1") != 0)
		return FALSE;
	for (i = 0; i < HEAD; i++)
	{
		/* waves, those of the wind, draws, own, grown, plan: low, high, way; wind */
		static const gdouble most[HEAD] = { LRG_SEA_MAX_WAVES, LRG_SEA_MAX_WAVES, G_MAXUINT32, 1.0, MOST_GROWN, 1e6, 1e6, 1e6, MOST_WIND_SPEED * 1.001, MOST_WIND_SPEED * 1.001 };

		head[i] = g_ascii_strtod (parts[1 + i], NULL);
		if (!isfinite (head[i]) || (i < 7 && head[i] < 0.0) || fabs (head[i]) > most[i])
			return FALSE;
	}
	n = (guint) head[0];
	/* another quality than it was saved with has other waves */
	if (n_parts != 1 + HEAD + 9 * n || (guint) head[1] != self->n_wind || (head[3] == 0.0 && n < self->n_wind) || !(head[5] > 0.0) ||
	    !(head[6] > head[5]))
		return FALSE;
	waves = g_new0 (Wave, n + 1);
	for (i = 0; i < n; i++)
	{
		gdouble all[9];
		Wave   *w = &waves[i];

		for (j = 0; j < 9; j++)
		{
			all[j] = g_ascii_strtod (parts[1 + HEAD + i * 9 + j], NULL);
			if (!isfinite (all[j]) || fabs (all[j]) > 1e6)
				return FALSE;
		}
		if (!(all[0] > 1e-4) || fabs (hypot (all[3], all[4]) - 1.0) > 1e-3 || all[6] < 0.0 || all[7] < 0.0)
			return FALSE;
		w->low = all[1];
		w->high = all[2];
		w->direction[0] = all[3];
		w->direction[1] = all[4];
		w->phase = all[5];
		w->stale = all[8] != 0.0;
		set_frequency (self, w, all[0]);
		w->amplitude = MIN (all[6], 0.5 / MAX (w->k, 1e-9));
		w->target = all[7];
	}
	memcpy (self->waves, waves, n * sizeof *waves);
	self->n = n;
	self->draws = (guint32) head[2];
	self->own = head[3] != 0.0;
	self->grown = head[4];
	self->plan_low = head[5];
	self->plan_high = head[6];
	self->plan_way = head[7];
	self->wind[0] = (gfloat) head[8];
	self->wind[1] = (gfloat) head[9];
	gather (self);
	return TRUE;
}
