/* lrg-strap.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStrap.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-fastening.h"
#include "lrg-make-private.h"
#include "lrg-strap.h"

#define STRANDS    64u
#define MOST       128u
#define MOST_STEPS 40000.0         /* in one call; more, and its waves are slowed */
#define SHAKES     7u
#define BOXES      8u
#define TEST_TIME  300.0

typedef struct
{
	gboolean used;
	gdouble  at[3];                 /* where it is at the end of the next step */
	gdouble  was[3];                /* and at its beginning */
	gdouble  now[3];                /* and within it */
	gdouble  moves[3];              /* m/s in that step */
	gdouble  axis[3][3];
	gdouble  half[3];
} Box;

/* What one end has pulled with, at LRG_AIR_PULSE_RATE. */
typedef struct
{
	MakeVoice *voice;
	GArray    *force;               /* gdouble */
	gdouble    sum;                 /* of the sample that is not full yet, N s */
	gdouble    base;                /* N when it began to be heard */
	gboolean   begun;
	gdouble    slap;                /* N that is dying away */
	gdouble    normal[3];           /* of the plate; 0: not known */
} Ear;

struct _LrgStrap
{
	GObject    parent_instance;

	LrgStuff  *stuff;
	gdouble    length;
	gdouble    width;
	gdouble    thickness;
	gdouble    make[3];
	gdouble    gravity[3];
	gdouble    air;
	gdouble    shake;
	gdouble    shake_low;
	gdouble    shake_high;
	Box        boxes[BOXES];
	guint      n;                   /* segments */
	gboolean   lively;

	/* worked out from the above */
	gdouble    section;             /* E A, N */
	gdouble    mass;                /* kg/m */
	gdouble    strength;            /* N, new */
	gdouble    loss;
	gdouble    decade;

	/* its state */
	gdouble    limits[STRANDS];     /* N each bears, weakest first */
	gdouble    ages[STRANDS];
	gboolean   torn[STRANDS];
	guint      whole;
	gdouble    place;
	gboolean   snapped;
	gboolean   laid;
	gdouble    ends[2][3];
	gdouble    goes[2][3];
	gdouble    x[MOST + 1u][3];
	gdouble    v[MOST + 1u][3];
	gdouble    clock;
	gdouble    sample;              /* s of the present sample that are over */
	gdouble    tension;
	guint      still;               /* steps in which nothing moved */
	Ear        ears[2];
};

G_DEFINE_FINAL_TYPE (LrgStrap, lrg_strap, G_TYPE_OBJECT)

/* ==== what it is ==== */

/* Strengths of the strands: quantiles of a Weibull spread, scaled so that all
 * of them together bear what is measured for the whole. */
static void
make_strands (LrgStrap *self)
{
	const gdouble spread = make_within (lrg_stuff_ask_or (self->stuff, "strength-scatter", 15.0), 1.0, 200.0);
	gdouble       most = 0.0;
	guint         i;

	for (i = 0; i < STRANDS; i++)
	{
		self->limits[i] = pow (-log (1.0 - (i + 0.5) / STRANDS), 1.0 / spread);
		most = MAX (most, self->limits[i] * (STRANDS - i));
	}
	for (i = 0; i < STRANDS; i++)
		self->limits[i] *= self->strength / most;
}

static void
work_out (LrgStrap *self)
{
	const gdouble area = self->width * self->thickness * (self->width == self->thickness ? 0.25 * G_PI : 1.0);

	self->section = make_within (lrg_stuff_ask_or (self->stuff, "stiffness", 1e10), 1e3, 1e13) * area * self->make[0];
	self->strength = make_within (lrg_stuff_ask_or (self->stuff, "tensile-strength", 1e8), 1.0, 1e13) * area * self->make[1];
	self->mass = MAX (make_within (lrg_stuff_ask_or (self->stuff, "density", 1200.0), 1.0, 3e4) * area * self->make[2], 1e-7);
	self->loss = make_within (lrg_stuff_ask_or (self->stuff, "damping", 0.02), 1e-4, 1.0);
	/* metals bear what they do for as long as one likes; threads that strain by
	 * more than a fiftieth when they tear creep, and lose about a twentieth for
	 * each ten times longer (a guess from fatigue of polyester and nylon ropes) */
	self->decade = make_within (lrg_stuff_ask_or (self->stuff, "strength-by-decade", self->strength / self->section > 0.02 ? 0.05 : 0.0), 0.0, 0.5);
	make_strands (self);
	self->still = 0;
}

static void
lrg_strap_finalize (GObject *object)
{
	LrgStrap *self = LRG_STRAP (object);
	guint     i;

	lrg_stuff_free (self->stuff);
	for (i = 0; i < 2; i++)
	{
		_lrg_make_voice_free (self->ears[i].voice);
		g_clear_pointer (&self->ears[i].force, g_array_unref);
	}
	G_OBJECT_CLASS (lrg_strap_parent_class)->finalize (object);
}

static void
lrg_strap_class_init (LrgStrapClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_strap_finalize;
}

static void
lrg_strap_init (LrgStrap *self)
{
	self->make[0] = self->make[1] = self->make[2] = 1.0;
	self->gravity[1] = -MAKE_GRAVITY;
	self->air = 1.204;
	self->n = 16;
	self->lively = TRUE;
	self->whole = STRANDS;
	self->place = 0.5;
}

LrgStrap *
lrg_strap_new (const LrgStuff *stuff,
               gdouble         length,
               gdouble         width,
               gdouble         thickness)
{
	LrgStrap *self = g_object_new (LRG_TYPE_STRAP, NULL);

	self->stuff = stuff != NULL ? lrg_stuff_copy (stuff) : lrg_stuff_new ();
	self->length = make_within (length, 1e-3, 1e5);
	self->width = make_within (width, 1e-6, 10.0);
	self->thickness = make_within (thickness, 1e-6, 10.0);
	work_out (self);
	return self;
}

void
lrg_strap_set_make (LrgStrap *self,
                    gdouble   stiffness,
                    gdouble   strength,
                    gdouble   mass)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->make[0] = make_within (stiffness, 1e-6, 10.0);
	self->make[1] = make_within (strength, 1e-6, 10.0);
	self->make[2] = make_within (mass, 1e-6, 10.0);
	work_out (self);
}

void
lrg_strap_set_segments (LrgStrap *self,
                        guint     segments)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->n = CLAMP (segments, 4u, MOST);
	self->laid = FALSE;
}

void
lrg_strap_set_lively (LrgStrap *self,
                      gboolean  lively)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	if (self->lively == !!lively)
		return;
	self->lively = !!lively;
	if (!self->snapped)
		self->laid = FALSE;
	self->still = 0;
}

void
lrg_strap_set_length (LrgStrap *self,
                      gdouble   length)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->length = make_within (length, 1e-3, 1e5);
	self->still = 0;
}

gdouble
lrg_strap_get_length (LrgStrap *self)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	return self->length;
}

void
lrg_strap_set_gravity (LrgStrap      *self,
                       const gdouble *gravity)
{
	guint k;

	g_return_if_fail (LRG_IS_STRAP (self) && gravity != NULL);
	for (k = 0; k < 3; k++)
	{
		const gdouble g = isfinite (gravity[k]) ? CLAMP (gravity[k], -1e5, 1e5) : 0.0;

		if (g != self->gravity[k])
			self->still = 0;
		self->gravity[k] = g;
	}
}

void
lrg_strap_set_air (LrgStrap *self,
                   gdouble   density)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->air = make_within (density, 0.0, 1e4);
}

void
lrg_strap_set_shaking (LrgStrap *self,
                       gdouble   acceleration,
                       gdouble   low,
                       gdouble   high)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->shake = make_within (acceleration, 0.0, 1e5);
	self->shake_low = make_within (low, 0.5, 5000.0);
	self->shake_high = make_within (high, self->shake_low, 5000.0);
	self->still = 0;
}

void
lrg_strap_set_box (LrgStrap     *self,
                   guint         index,
                   const gfloat *matrix,
                   const gfloat *half)
{
	Box      *box;
	gboolean  was;
	guint     i;
	guint     k;

	g_return_if_fail (LRG_IS_STRAP (self) && index < BOXES);
	box = &self->boxes[index];
	was = box->used;
	box->used = FALSE;
	if (matrix == NULL || half == NULL)
		return;
	for (i = 0; i < 16; i++)
		if (!isfinite (matrix[i]))
			return;
	for (i = 0; i < 3; i++)
	{
		gdouble size;

		for (k = 0; k < 3; k++)
			box->axis[i][k] = matrix[4 * i + k];
		size = make_length (box->axis[i]);
		if (size <= 0.0 || !(half[i] > 0.0f))
			return;
		for (k = 0; k < 3; k++)
			box->axis[i][k] /= size;
		box->half[i] = half[i] * size;
		box->at[i] = matrix[12 + i];
	}
	if (!was)
		memcpy (box->was, box->at, sizeof box->was);
	box->used = TRUE;
}

/* ==== its strands ==== */

/* @out_weakest: N at which the next of them tears, all of the strap counted */
static gdouble
strength_left (LrgStrap *self,
               gdouble  *out_weakest)
{
	gdouble most = 0.0;
	guint   left = self->snapped ? 0 : self->whole;
	guint   i;

	if (out_weakest != NULL)
		*out_weakest = 0.0;
	for (i = 0; i < STRANDS && left > 0; i++)
		if (!self->torn[i])
		{
			if (out_weakest != NULL && left == self->whole)
				*out_weakest = self->limits[i] * left;
			most = MAX (most, self->limits[i] * left);
			left--;
		}
	return most;
}

static gdouble
share_whole (const LrgStrap *self)
{
	return self->snapped ? 0.0 : (gdouble) self->whole / STRANDS;
}

/* Tears what @tension is too much for at once; TRUE when none is left. */
static gboolean
tear_strands (LrgStrap *self,
              gdouble   tension,
              gdouble   most)
{
	guint i;

	for (i = 0; i < STRANDS && self->whole > 0; i++)
		if (!self->torn[i])
		{
			if (tension <= most * self->limits[i] * self->whole)
				return FALSE;
			self->torn[i] = TRUE;
			self->whole--;
		}
	return TRUE;
}

/* What bears a load for long tears at less. */
static gboolean
age_strands (LrgStrap *self,
             gdouble   tension,
             gdouble   seconds)
{
	const gdouble each = self->whole > 0 ? tension / self->whole : 0.0;
	guint         i;

	if (self->decade <= 0.0 || each <= 0.0)
		return FALSE;
	for (i = 0; i < STRANDS; i++)
	{
		if (self->torn[i])
			continue;
		self->ages[i] += seconds / make_time_to_fail (each / self->limits[i], self->decade);
		if (self->ages[i] >= 1.0)
		{
			self->torn[i] = TRUE;
			self->whole--;
		}
	}
	return self->whole == 0;
}

/* ==== its line ==== */

static guint
weak_segment (const LrgStrap *self)
{
	return MIN ((guint) (self->place * self->n), self->n - 1u);
}

/* m of it in which torn strands do not bear: some widths, by friction */
static gdouble
weak_length (const LrgStrap *self)
{
	return MIN (4.0 * MAX (self->width, self->thickness), self->length / self->n);
}

gdouble
lrg_strap_get_pull (LrgStrap *self,
                    gdouble   distance,
                    gdouble  *out_stiffness)
{
	gdouble weak;
	gdouble soft;
	gdouble across;
	gdouble low = 0.0;
	gdouble high;
	gdouble g2;
	gdouble way[3];
	gdouble span;
	guint   i;
	guint   k;

	if (out_stiffness != NULL)
		*out_stiffness = 0.0;
	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	if (self->snapped || self->whole == 0 || !(distance > 0.0) || !isfinite (distance))
		return 0.0;
	weak = weak_length (self);
	soft = (self->length - weak) / self->section + weak / (self->section * share_whole (self));
	/* the part of its weight that is across it */
	for (k = 0; k < 3; k++)
		way[k] = self->goes[1][k] - self->goes[0][k];
	span = make_length (way);
	g2 = self->gravity[0] * self->gravity[0] + self->gravity[1] * self->gravity[1] + self->gravity[2] * self->gravity[2];
	if (span > 1e-9)
	{
		const gdouble along = (way[0] * self->gravity[0] + way[1] * self->gravity[1] + way[2] * self->gravity[2]) / span;

		g2 = MAX (g2 - along * along, 0.0);
	}
	across = MIN (self->mass * sqrt (g2) * self->length, 1e12);
	distance = MIN (distance, 1e12);
	/* length + T soft - across2 length / (24 T2) = distance */
	high = MAX (distance - self->length, 0.0) / soft + pow (across * across * self->length / (24.0 * soft), 1.0 / 3.0) + 1e-9;
	if (distance > self->length)
		low = (distance - self->length) / soft;
	if (across > 0.0)
		for (i = 0; i < 60; i++)
		{
			const gdouble t = 0.5 * (low + high);

			if (self->length + t * soft - across * across * self->length / (24.0 * t * t) > distance)
				high = t;
			else
				low = t;
		}
	else
		high = low;
	if (out_stiffness != NULL)
	{
		const gdouble sag = high > 1e-9 ? across * across * self->length / (12.0 * high * high * high) : 0.0;

		*out_stiffness = high > 1e-9 ? 1.0 / (soft + sag) : 0.0;
	}
	return MIN (high, 1e18);
}

static void
lay_out (LrgStrap *self)
{
	const gdouble *a = self->ends[0];
	const gdouble *b = self->ends[1];
	const gdouble  g = make_length (self->gravity);
	gdouble        down[3] = { 0.0, -1.0, 0.0 };
	gdouble        way[3];
	gdouble        span;
	gdouble        sag;
	gdouble        along = 0.0;
	guint          i;
	guint          k;

	for (k = 0; k < 3; k++)
	{
		way[k] = b[k] - a[k];
		if (g > 0.0)
			down[k] = self->gravity[k] / g;
	}
	span = make_length (way);
	for (k = 0; k < 3; k++)
		along += span > 0.0 ? down[k] * way[k] / span : 0.0;
	for (k = 0; k < 3; k++)
		down[k] -= span > 0.0 ? along * way[k] / span : 0.0;
	/* the arc of its tension; of its length when it hangs loose */
	sag = lrg_strap_get_pull (self, span, NULL);
	sag = sag > 0.0 ? self->mass * g * self->length * self->length / (8.0 * sag) : 0.0;
	if (span < self->length)
		sag = MAX (sag, sqrt (0.375 * span * (self->length - span) + 0.25 * (self->length - span) * (self->length - span)));
	sag = MIN (sag, 0.5 * self->length);
	for (i = 0; i <= self->n; i++)
	{
		const gdouble s = (gdouble) i / self->n;

		for (k = 0; k < 3; k++)
		{
			self->x[i][k] = a[k] + s * way[k] + 4.0 * s * (1.0 - s) * sag * down[k];
			self->v[i][k] = 0.0;
		}
	}
	self->laid = TRUE;
	self->still = 0;
}

void
lrg_strap_set_ends (LrgStrap      *self,
                    const gdouble *start,
                    const gdouble *end)
{
	guint k;

	g_return_if_fail (LRG_IS_STRAP (self) && start != NULL && end != NULL);
	for (k = 0; k < 3; k++)
		if (!isfinite (start[k]) || !isfinite (end[k]) || fabs (start[k]) > 1e9 || fabs (end[k]) > 1e9)
			return;
	memcpy (self->goes[0], start, sizeof self->goes[0]);
	memcpy (self->goes[1], end, sizeof self->goes[1]);
	if (!self->laid)
	{
		memcpy (self->ends, self->goes, sizeof self->ends);
		lay_out (self);
	}
}

/* Puts a point out of what it went into; returns N s it hit it with. */
static gdouble
push_out (LrgStrap *self,
          guint     i,
          gdouble   mass)
{
	gdouble hit = 0.0;
	guint   b;

	for (b = 0; b < BOXES; b++)
	{
		const Box *box = &self->boxes[b];
		gdouble    in[3];
		gdouble    least = HUGE_VAL;
		gdouble    side = 1.0;
		gdouble    into;
		guint      which = 0;
		guint      k;

		if (!box->used)
			continue;
		for (k = 0; k < 3; k++)
		{
			const gdouble d = (self->x[i][0] - box->now[0]) * box->axis[k][0] + (self->x[i][1] - box->now[1]) * box->axis[k][1] +
			                  (self->x[i][2] - box->now[2]) * box->axis[k][2];

			in[k] = box->half[k] + 0.5 * self->thickness - fabs (d);
			if (in[k] < least)
			{
				least = in[k];
				which = k;
				side = d < 0.0 ? -1.0 : 1.0;
			}
		}
		if (least <= 0.0)
			continue;
		into = 0.0;
		for (k = 0; k < 3; k++)
		{
			self->x[i][k] += side * least * box->axis[which][k];
			into -= side * (self->v[i][k] - box->moves[k]) * box->axis[which][k];
		}
		if (into <= 0.0)
			continue;
		hit += into * mass;
		for (k = 0; k < 3; k++)
		{
			/* cloth does not bounce, and rubs with half of what it is pressed with */
			self->v[i][k] += side * into * box->axis[which][k];
		}
		{
			const gdouble slides[3] = { self->v[i][0] - box->moves[0], self->v[i][1] - box->moves[1], self->v[i][2] - box->moves[2] };
			const gdouble speed = make_length (slides);

			if (speed > 0.0)
				for (k = 0; k < 3; k++)
					self->v[i][k] = box->moves[k] + slides[k] * MAX (1.0 - 0.5 * into / speed, 0.0);
		}
	}
	return hit;
}

static void
hear (LrgStrap *self,
      guint     which,
      gdouble   force,
      gdouble   seconds)
{
	const gdouble sample = 1.0 / LRG_AIR_PULSE_RATE;
	Ear          *ear = &self->ears[which];
	gdouble       over = self->sample;

	if (ear->voice == NULL)
		return;
	if (!ear->begun)
	{
		ear->begun = TRUE;
		ear->base = force;
	}
	/* a slap lasts for about half a millisecond */
	ear->slap *= exp (-seconds / 0.0005);
	force += ear->slap - ear->base;
	while (over + seconds >= sample)
	{
		const gdouble part = sample - over;
		const gdouble full = (ear->sum + part * force) / sample;

		g_array_append_val (ear->force, full);
		ear->sum = 0.0;
		over = 0.0;
		seconds -= part;
	}
	ear->sum += seconds * force;
	/* nobody listens: keep the last ten seconds only */
	if (ear->force->len > 10u * LRG_AIR_PULSE_RATE)
		g_array_remove_range (ear->force, 0, ear->force->len - 5u * LRG_AIR_PULSE_RATE);
}

static void
shake (const LrgStrap *self,
       gdouble         time,
       gdouble        *out)
{
	guint i;

	out[0] = out[1] = out[2] = 0.0;
	for (i = 0; i < SHAKES; i++)
	{
		/* notes that have no common measure, each its own way */
		const gdouble f = self->shake_low + (self->shake_high - self->shake_low) * fmod (0.137 + 0.618034 * i, 1.0);
		const gdouble w = 2.0 * G_PI * f;
		const gdouble a = self->shake * sqrt (2.0 / SHAKES) / (w * w) * sin (w * time + 2.4 * i);

		out[0] += a * 0.5 * cos (1.1 * i);
		out[1] += a * 0.8;
		out[2] += a * 0.5 * sin (1.1 * i);
	}
}

static gboolean
move_line (LrgStrap *self,
           gdouble   seconds)
{
	const guint   n = self->n;
	const guint   weak = weak_segment (self);
	const gdouble rest = self->length / n;
	const gdouble short_term = 1.0 + self->decade * log10 (TEST_TIME / 0.01);
	const gdouble stiff = self->section / rest;
	gdouble       mass = self->mass * rest;
	gdouble       loose;
	gdouble       wave;
	gdouble       wanted;
	gdouble       along;
	gdouble       across;
	gdouble       drag;
	gdouble       from[2][3];
	gdouble       side[3];
	gdouble       chord[3];
	gdouble       sum = 0.0;
	gdouble       h;
	gdouble       fastest = 0.0;
	gdouble       shaken[2][3];
	gboolean      snaps = FALSE;
	guint         steps;
	guint         step;
	guint         i;
	guint         k;

	memcpy (from, self->ends, sizeof from);
	/* the part with torn strands gives more, over its own short length */
	loose = weak_length (self) / rest;
	wave = sqrt (stiff / mass);
	/* Four steps while a wave goes along one segment.  Two would be stable by the
	 * book, but a torn strap whose pieces go slack and taut gains energy then. */
	wanted = seconds * wave / 0.25;
	if (wanted > MOST_STEPS)
	{
		mass *= (wanted / MOST_STEPS) * (wanted / MOST_STEPS);
		wave = sqrt (stiff / mass);
		wanted = MOST_STEPS;
	}
	steps = (guint) ceil (MAX (wanted, seconds * 12000.0 > MOST_STEPS ? wanted : seconds * 12000.0));
	steps = MAX (steps, 1u);
	h = seconds / steps;
	/* what is lost of a wave each time it goes along the whole strap */
	along = MIN (self->loss * stiff * self->length / (G_PI * rest * wave), 0.2 * mass / h);
	/* Half of that is lost from its slowest swing each time, and more from faster
	 * ones, by threads that rub where it bends; a loose one as if it hung at a
	 * hundredth of its strength. */
	across = 0.5 * self->loss * G_PI / self->length * sqrt (MAX (self->tension, 0.01 * self->strength) / self->mass);
	across = MIN (across * mass * n * n / (G_PI * G_PI), 0.1 * mass / h);
	drag = 0.5 * self->air * 1.2 * MAX (self->width, self->thickness) * rest;
	for (k = 0; k < 3; k++)
		chord[k] = self->goes[1][k] - self->goes[0][k];
	h = MAX (h, 1e-12);
	for (i = 0; i < BOXES; i++)
		for (k = 0; k < 3; k++)
			self->boxes[i].moves[k] = self->boxes[i].used ? (self->boxes[i].at[k] - self->boxes[i].was[k]) / seconds : 0.0;
	{
		/* something square to it, up if that is square */
		const gdouble length = MAX (make_length (chord), 1e-9);
		const gdouble up = chord[1] / length;

		side[0] = -up * chord[0] / length;
		side[1] = 1.0 - up * up;
		side[2] = -up * chord[2] / length;
		if (make_length (side) < 0.1)
		{
			side[0] = 1.0;
			side[1] = side[2] = 0.0;
		}
	}
	for (step = 0; step < steps; step++)
	{
		const gdouble part = (step + 1.0) / steps;
		gdouble       f[MOST + 1u][3];
		gdouble       moved[3] = { 0.0, 0.0, 0.0 };
		gdouble       mean = 0.0;

		memset (f, 0, (n + 1u) * sizeof f[0]);
		for (i = 0; i < BOXES; i++)
			for (k = 0; k < 3 && self->boxes[i].used; k++)
				self->boxes[i].now[k] = self->boxes[i].was[k] + part * (self->boxes[i].at[k] - self->boxes[i].was[k]);
		if (self->shake > 0.0)
		{
			/* hundreds of hertz need no more than a point every eighth step */
			const guint eighth = step % 8u;

			if (eighth == 0)
			{
				if (step == 0)
					shake (self, self->clock, shaken[1]);
				memcpy (shaken[0], shaken[1], sizeof shaken[0]);
				shake (self, self->clock + (step + 8.0) * h, shaken[1]);
			}
			for (k = 0; k < 3; k++)
				moved[k] = shaken[0][k] + (eighth + 1.0) / 8.0 * (shaken[1][k] - shaken[0][k]);
		}
		for (k = 0; k < 3; k++)
		{
			const gdouble a = from[0][k] + part * (self->goes[0][k] - from[0][k]) + moved[k];
			const gdouble b = from[1][k] + part * (self->goes[1][k] - from[1][k]);

			self->v[0][k] = (a - self->x[0][k]) / h;
			self->v[n][k] = (b - self->x[n][k]) / h;
			self->x[0][k] = a;
			self->x[n][k] = b;
		}
		for (i = 0; i < n; i++)
		{
			gdouble d[3];
			gdouble l;
			gdouble pull;
			gdouble opens = 0.0;
			gdouble kept = 1.0;

			if (i == weak)
			{
				if (self->snapped)
					continue;
				kept = share_whole (self);
				kept = 1.0 / (1.0 - loose + loose / MAX (kept, 1e-3));
			}
			for (k = 0; k < 3; k++)
				d[k] = self->x[i + 1u][k] - self->x[i][k];
			l = make_length (d);
			for (k = 0; k < 3; k++)
			{
				const gdouble dv = self->v[i + 1u][k] - self->v[i][k];

				opens += dv * d[k];
				f[i][k] += across * dv;
				f[i + 1u][k] -= across * dv;
			}
			if (l <= rest)
				continue;
			pull = MAX (stiff * kept * (l - rest) + along * opens / l, 0.0);
			mean += pull;
			if (i == weak && tear_strands (self, stiff * kept * (l - rest), short_term))
			{
				self->snapped = TRUE;
				snaps = TRUE;
			}
			for (k = 0; k < 3; k++)
			{
				f[i][k] += pull * d[k] / l;
				f[i + 1u][k] -= pull * d[k] / l;
			}
		}
		sum += mean / n;
		for (i = 0; i < 2; i++)
			if (self->ears[i].voice != NULL)
			{
				const gdouble *at = f[i == 0 ? 0 : n];

				const gdouble *normal = self->ears[i].normal;
				const gdouble  square = make_length (normal) > 0.0 ? at[0] * normal[0] + at[1] * normal[1] + at[2] * normal[2] :
				                        0.7 * make_length (at) + 0.7 * (at[0] * side[0] + at[1] * side[1] + at[2] * side[2]);

				hear (self, i, square, h);
			}
		self->sample = fmod (self->sample + h, 1.0 / LRG_AIR_PULSE_RATE);
		for (i = 1; i < n; i++)
		{
			const gdouble speed = make_length (self->v[i]);
			gdouble       slows = h * drag * speed / mass;
			gdouble       hit;

			slows = 1.0 / (1.0 + slows);
			for (k = 0; k < 3; k++)
			{
				self->v[i][k] = (self->v[i][k] + h * (f[i][k] / mass + self->gravity[k])) * slows;
				self->x[i][k] += h * self->v[i][k];
			}
			hit = push_out (self, i, mass);
			if (hit > 0.0)
			{
				self->ears[0].slap += hit / 0.0005 * (1.0 - (gdouble) i / n);
				self->ears[1].slap += hit / 0.0005 * i / n;
			}
			fastest = MAX (fastest, speed);
		}
	}
	for (i = 0; i <= n; i++)
		for (k = 0; k < 3; k++)
			if (!isfinite (self->x[i][k]) || !isfinite (self->v[i][k]))
			{
				/* nothing should get here; begin again rather than spread it */
				self->laid = FALSE;
				i = n;
				break;
			}
	for (i = 0; i < BOXES; i++)
		memcpy (self->boxes[i].was, self->boxes[i].at, sizeof self->boxes[i].was);
	self->tension = sum / steps;
	self->still = fastest < 2e-3 && self->shake <= 0.0 ? self->still + 1u : 0;
	return snaps;
}

gboolean
lrg_strap_step (LrgStrap *self,
                gdouble   seconds)
{
	gboolean snaps = FALSE;

	g_return_val_if_fail (LRG_IS_STRAP (self), FALSE);
	if (!self->laid || !(seconds > 0.0) || !isfinite (seconds))
		return FALSE;
	seconds = MIN (seconds, 3600.0);
	if (memcmp (self->ends, self->goes, sizeof self->ends) != 0)
		self->still = 0;
	if (!self->lively && !self->snapped)
	{
		gdouble way[3];
		guint   k;

		for (k = 0; k < 3; k++)
			way[k] = self->goes[1][k] - self->goes[0][k];
		self->tension = lrg_strap_get_pull (self, make_length (way), NULL);
		snaps = tear_strands (self, self->tension, 1.0 + self->decade * log10 (TEST_TIME / 0.01));
		self->snapped = snaps;
		if (self->still++ == 0 && !snaps)
		{
			memcpy (self->ends, self->goes, sizeof self->ends);
			lay_out (self);
			self->still = 1;
		}
	}
	else if (self->still < 30u)
	{
		snaps = move_line (self, seconds);
		if (!self->laid)
		{
			memcpy (self->ends, self->goes, sizeof self->ends);
			lay_out (self);
		}
	}
	memcpy (self->ends, self->goes, sizeof self->ends);
	self->clock += seconds;
	if (!self->snapped && age_strands (self, self->tension, seconds))
	{
		self->snapped = TRUE;
		snaps = TRUE;
	}
	if (snaps)
	{
		self->still = 0;
		/* at once at an end that moves by itself from here on */
		if (!self->lively)
			self->tension = 0.0;
	}
	return snaps;
}

gdouble
lrg_strap_get_tension (LrgStrap *self)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	return self->snapped ? 0.0 : self->tension;
}

gdouble
lrg_strap_get_strength (LrgStrap *self)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	return strength_left (self, NULL);
}

gdouble
lrg_strap_get_whole (LrgStrap *self)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	return share_whole (self);
}

gboolean
lrg_strap_get_snapped (LrgStrap *self,
                       gdouble  *out_place)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), FALSE);
	if (out_place != NULL)
		*out_place = self->place;
	return self->snapped;
}

void
lrg_strap_cut (LrgStrap *self,
               gdouble   place,
               gdouble   share)
{
	guint cut;
	guint i;

	g_return_if_fail (LRG_IS_STRAP (self));
	share = make_within (share, 0.0, 1.0);
	if (share <= 0.0 || self->snapped)
		return;
	if (self->whole == STRANDS || share > 1.0 - share_whole (self))
		self->place = make_within (place, 0.0, 1.0);
	/* strong and weak ones alike */
	cut = (guint) lrint (share * STRANDS);
	for (i = 0; i < STRANDS && cut > 0; i++)
	{
		/* 37 has no common measure with 64: all come up once, evenly spread */
		const guint which = (i * 37u + 11u) % STRANDS;

		if (self->torn[which])
			continue;
		self->torn[which] = TRUE;
		self->whole--;
		cut--;
	}
	self->snapped = self->whole == 0;
	self->still = 0;
}

gdouble
lrg_strap_get_note (LrgStrap *self,
                    guint     mode)
{
	gdouble way[3];
	guint   k;

	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	for (k = 0; k < 3; k++)
		way[k] = self->ends[1][k] - self->ends[0][k];
	return make_length (way) > 0.0 ? 0.5 * mode / make_length (way) * sqrt (lrg_strap_get_tension (self) / self->mass) : 0.0;
}

guint
lrg_strap_get_n_points (LrgStrap *self)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), 0);
	return self->n + 1u;
}

void
lrg_strap_get_point (LrgStrap *self,
                     guint     index,
                     gdouble  *out_position,
                     gdouble  *out_velocity)
{
	g_return_if_fail (LRG_IS_STRAP (self) && index <= self->n && out_position != NULL);
	memcpy (out_position, self->x[index], sizeof self->x[index]);
	if (out_velocity != NULL)
		memcpy (out_velocity, self->v[index], sizeof self->v[index]);
}

guint
lrg_strap_get_break (LrgStrap *self)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), 0);
	return weak_segment (self);
}

gdouble
lrg_strap_get_energy (LrgStrap *self)
{
	const gdouble rest = self != NULL ? self->length / self->n : 0.0;
	gdouble       sum = 0.0;
	guint         i;
	guint         k;

	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	for (i = 0; i <= self->n; i++)
	{
		if (i > 0 && i < self->n)
			for (k = 0; k < 3; k++)
				sum += 0.5 * self->mass * rest * self->v[i][k] * self->v[i][k];
		if (i < self->n && !(self->snapped && i == weak_segment (self)))
		{
			gdouble d[3];
			gdouble over;

			for (k = 0; k < 3; k++)
				d[k] = self->x[i + 1u][k] - self->x[i][k];
			over = MAX (make_length (d) - rest, 0.0);
			sum += 0.5 * self->section / rest * over * over;
		}
	}
	return sum;
}

/* ==== what is heard ==== */

void
lrg_strap_set_plate (LrgStrap               *self,
                     guint                   end,
                     const LrgSoundingPlate *plate)
{
	Ear *ear;

	g_return_if_fail (LRG_IS_STRAP (self) && end < 2);
	ear = &self->ears[end];
	g_clear_pointer (&ear->voice, _lrg_make_voice_free);
	g_clear_pointer (&ear->force, g_array_unref);
	ear->begun = FALSE;
	ear->sum = ear->slap = 0.0;
	if (plate == NULL)
		return;
	ear->voice = _lrg_make_voice_new (plate);
	ear->force = g_array_new (FALSE, FALSE, sizeof (gdouble));
}

void
lrg_strap_set_normal (LrgStrap      *self,
                      guint          end,
                      const gdouble *normal)
{
	gdouble length;
	guint   k;

	g_return_if_fail (LRG_IS_STRAP (self) && end < 2 && normal != NULL);
	length = make_length (normal);
	for (k = 0; k < 3; k++)
		self->ears[end].normal[k] = isfinite (length) && length > 0.0 ? normal[k] / length : 0.0;
}

LrgAirPulse *
lrg_strap_make_sound (LrgStrap *self,
                      guint     end,
                      gdouble   time)
{
	g_autofree gdouble *sound = NULL;
	g_autofree gfloat  *samples = NULL;
	Ear                *ear;
	gfloat              at[3];
	gdouble             loudest = 0.0;
	guint               n;
	guint               i;

	g_return_val_if_fail (LRG_IS_STRAP (self) && end < 2, NULL);
	ear = &self->ears[end];
	if (ear->voice == NULL || ear->force->len == 0)
		return NULL;
	n = ear->force->len;
	sound = g_new0 (gdouble, n);
	samples = g_new (gfloat, n);
	_lrg_make_voice_run (ear->voice, (const gdouble *) (gpointer) ear->force->data, n, sound);
	g_array_set_size (ear->force, 0);
	for (i = 0; i < n; i++)
	{
		samples[i] = (gfloat) sound[i];
		loudest = MAX (loudest, fabs (sound[i]));
	}
	if (loudest < 2e-5)
		return NULL;
	for (i = 0; i < 3; i++)
		at[i] = (gfloat) self->ends[end][i];
	return lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, samples, n, at, time);
}

/* ==== its past ==== */

void
lrg_strap_repair (LrgStrap *self)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	memset (self->torn, 0, sizeof self->torn);
	memset (self->ages, 0, sizeof self->ages);
	self->whole = STRANDS;
	self->snapped = FALSE;
	self->laid = FALSE;
	self->tension = 0.0;
	self->still = 0;
}

void
lrg_strap_save_state (LrgStrap       *self,
                      LrgStateBuffer *buffer)
{
	guint i;
	guint k;

	g_return_if_fail (LRG_IS_STRAP (self) && LRG_IS_STATE_BUFFER (buffer));
	lrg_state_buffer_write_uint32 (buffer, self->n);
	lrg_state_buffer_write_double (buffer, self->length);
	lrg_state_buffer_write_double (buffer, self->place);
	lrg_state_buffer_write_double (buffer, self->clock);
	lrg_state_buffer_write_double (buffer, self->tension);
	lrg_state_buffer_write_boolean (buffer, self->snapped);
	lrg_state_buffer_write_boolean (buffer, self->laid);
	lrg_state_buffer_write_uint32 (buffer, self->still);
	for (i = 0; i < STRANDS; i++)
	{
		lrg_state_buffer_write_boolean (buffer, self->torn[i]);
		lrg_state_buffer_write_double (buffer, self->ages[i]);
	}
	for (i = 0; i <= self->n; i++)
		for (k = 0; k < 3; k++)
		{
			lrg_state_buffer_write_double (buffer, self->x[i][k]);
			lrg_state_buffer_write_double (buffer, self->v[i][k]);
		}
	for (k = 0; k < 3; k++)
	{
		lrg_state_buffer_write_double (buffer, self->ends[0][k]);
		lrg_state_buffer_write_double (buffer, self->ends[1][k]);
	}
}

gboolean
lrg_strap_load_state (LrgStrap        *self,
                      LrgStateBuffer  *buffer,
                      GError         **error)
{
	gdouble  numbers[4];
	gboolean flags[2];
	gboolean torn[STRANDS];
	gdouble  ages[STRANDS];
	gdouble  x[MOST + 1u][3];
	gdouble  v[MOST + 1u][3];
	gdouble  ends[2][3];
	gboolean good = TRUE;
	guint    whole = 0;
	guint    still;
	guint    n;
	guint    i;
	guint    k;

	g_return_val_if_fail (LRG_IS_STRAP (self) && LRG_IS_STATE_BUFFER (buffer), FALSE);
	n = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < 4; i++)
	{
		numbers[i] = lrg_state_buffer_read_double (buffer);
		good = good && isfinite (numbers[i]);
	}
	flags[0] = lrg_state_buffer_read_boolean (buffer);
	flags[1] = lrg_state_buffer_read_boolean (buffer);
	still = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < STRANDS; i++)
	{
		torn[i] = lrg_state_buffer_read_boolean (buffer);
		ages[i] = lrg_state_buffer_read_double (buffer);
		whole += !torn[i];
		good = good && isfinite (ages[i]);
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n == self->n)
	{
		for (i = 0; i <= n; i++)
			for (k = 0; k < 3; k++)
			{
				x[i][k] = lrg_state_buffer_read_double (buffer);
				v[i][k] = lrg_state_buffer_read_double (buffer);
				good = good && isfinite (x[i][k]) && isfinite (v[i][k]);
			}
		for (k = 0; k < 3; k++)
		{
			ends[0][k] = lrg_state_buffer_read_double (buffer);
			ends[1][k] = lrg_state_buffer_read_double (buffer);
			good = good && isfinite (ends[0][k]) && isfinite (ends[1][k]);
		}
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
	}
	if (n != self->n || !good || !(numbers[0] > 0.0) || numbers[1] < 0.0 || numbers[1] > 1.0)
	{
		g_set_error_literal (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_INVALID, "this is not the state of such a strap");
		return FALSE;
	}
	self->length = numbers[0];
	self->place = numbers[1];
	self->clock = numbers[2];
	self->tension = numbers[3];
	self->snapped = flags[0] || whole == 0;
	self->laid = flags[1];
	self->still = still;
	self->whole = whole;
	memcpy (self->torn, torn, sizeof torn);
	memcpy (self->ages, ages, sizeof ages);
	memcpy (self->x, x, (n + 1u) * sizeof x[0]);
	memcpy (self->v, v, (n + 1u) * sizeof v[0]);
	memcpy (self->ends, ends, sizeof ends);
	memcpy (self->goes, ends, sizeof ends);
	return TRUE;
}
