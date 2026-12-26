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
#define BENDS      LRG_STRAP_MOST_BENDS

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
	gdouble    stuck;               /* N it had when it slipped last; 0: not known */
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
	gdouble    creaks;              /* share of its pull it sticks by */
	gdouble    pace[3];             /* damping, ageing, sawing: times those of nature */
	gdouble    edge_radius;
	gdouble    edge_hardness;       /* Pa; 0: soft, it saws nothing */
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
	guint      n_bends;
	gdouble    bends[BENDS][3];
	guint      pins[BENDS];         /* the point that lies on each */
	gdouble    sawn[BENDS];         /* share of its thickness */
	gdouble    leant[BENDS];        /* N beside each when it was looked at last; below 0: not yet */
	guint      cut_there;           /* strands the deepest of those has cut */
	gdouble    shares[MOST];        /* of its length, each segment */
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
	self->loss = make_within (self->pace[0] * lrg_stuff_ask_or (self->stuff, "damping", 0.02), 1e-4, 1.0);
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

/* What it pulled with beside its bends is not known any more. */
static void
forget_leaning (LrgStrap *self)
{
	guint i;

	for (i = 0; i < BENDS; i++)
		self->leant[i] = -1.0;
}

static void
lrg_strap_init (LrgStrap *self)
{
	self->make[0] = self->make[1] = self->make[2] = 1.0;
	self->pace[0] = self->pace[1] = self->pace[2] = 1.0;
	self->edge_radius = 0.005;
	self->gravity[1] = -MAKE_GRAVITY;
	self->air = 1.204;
	self->n = 16;
	self->lively = TRUE;
	self->whole = STRANDS;
	self->place = 0.5;
	forget_leaning (self);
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
lrg_strap_set_pace (LrgStrap *self,
                    gdouble   damping,
                    gdouble   ageing,
                    gdouble   sawing)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->pace[0] = make_within (damping, 0.0, 1e3);
	self->pace[1] = make_within (ageing, 0.0, 1e12);
	self->pace[2] = make_within (sawing, 0.0, 1e12);
	work_out (self);
}

void
lrg_strap_set_creaks (LrgStrap *self,
                      gdouble   share)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->creaks = make_within (share, 0.0, 10.0);
}

void
lrg_strap_set_edge (LrgStrap *self,
                    gdouble   radius,
                    gdouble   hardness)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->edge_radius = make_within (radius, 1e-5, 100.0);
	self->edge_hardness = make_within (hardness, 0.0, 1e13);
}

void
lrg_strap_set_segments (LrgStrap *self,
                        guint     segments)
{
	g_return_if_fail (LRG_IS_STRAP (self));
	self->n = CLAMP (segments, 4u, MOST);
	/* each edge has a piece on both sides of it: with fewer pieces than that it hangs
	 * free until it is led over them again */
	if (self->n_bends > self->n - 1u)
	{
		self->n_bends = 0;
		memset (self->sawn, 0, sizeof self->sawn);
		self->cut_there = 0;
	}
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

static gdouble way_along (const LrgStrap *self);

/* Along a line with bends: straight from one to the next, a point on each. */
static void
lay_over (LrgStrap *self)
{
	gdouble spans[BENDS + 1u];
	guint   cells[BENDS + 1u];
	gdouble all = 0.0;
	guint   given = 0;
	guint   at = 0;
	guint   i;
	guint   j;
	guint   k;

	for (i = 0; i <= self->n_bends; i++)
	{
		const gdouble *a = i == 0 ? self->ends[0] : self->bends[i - 1u];
		const gdouble *b = i == self->n_bends ? self->ends[1] : self->bends[i];
		const gdouble  d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };

		spans[i] = MAX (make_length (d), 1e-6);
		all += spans[i];
	}
	for (i = 0; i <= self->n_bends; i++)
	{
		cells[i] = MAX ((guint) (spans[i] / all * self->n), 1u);
		given += cells[i];
	}
	/* what is over goes where the segments are longest, what is too many comes from
	 * where they are shortest */
	while (given != self->n)
	{
		guint best = 0;

		for (i = 1; i <= self->n_bends; i++)
			if (given < self->n ? spans[i] / cells[i] > spans[best] / cells[best] : cells[best] == 1u || (cells[i] > 1u && spans[i] / cells[i] < spans[best] / cells[best]))
				best = i;
		if (given > self->n)
		{
			cells[best]--;
			given--;
		}
		else
		{
			cells[best]++;
			given++;
		}
	}
	for (i = 0; i <= self->n_bends; i++)
	{
		const gdouble *a = i == 0 ? self->ends[0] : self->bends[i - 1u];
		const gdouble *b = i == self->n_bends ? self->ends[1] : self->bends[i];

		for (j = 0; j < cells[i]; j++, at++)
		{
			self->shares[at] = spans[i] / all / cells[i];
			for (k = 0; k < 3; k++)
				self->x[at][k] = a[k] + (b[k] - a[k]) * j / cells[i];
		}
		if (i < self->n_bends)
			self->pins[i] = at;
	}
	memcpy (self->x[self->n], self->ends[1], sizeof self->x[0]);
	memset (self->v, 0, sizeof self->v);
	self->laid = TRUE;
	forget_leaning (self);
	self->still = 0;
}

/* The share of its length each segment has, when it lies over the bends as it does. */
static void
share_length (LrgStrap *self)
{
	const gdouble all = MAX (way_along (self), 1e-9);
	guint         from = 0;
	guint         i;
	guint         j;

	for (i = 0; i <= self->n_bends; i++)
	{
		const gdouble *a = i == 0 ? self->goes[0] : self->bends[i - 1u];
		const gdouble *b = i == self->n_bends ? self->goes[1] : self->bends[i];
		const guint    to = i == self->n_bends ? self->n : self->pins[i];
		const gdouble  d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };

		for (j = from; j < to; j++)
			self->shares[j] = MAX (make_length (d), 1e-6) / all / (to - from);
		from = to;
	}
}

/* m along its bends, from end to end */
static gdouble
way_along (const LrgStrap *self)
{
	const gdouble *a = self->goes[0];
	gdouble        all = 0.0;
	guint          i;

	for (i = 0; i <= self->n_bends; i++)
	{
		const gdouble *b = i == self->n_bends ? self->goes[1] : self->bends[i];
		const gdouble  d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };

		all += make_length (d);
		a = b;
	}
	return all;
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

	if (self->n_bends > 0)
	{
		lay_over (self);
		return;
	}
	for (i = 0; i < self->n; i++)
		self->shares[i] = 1.0 / self->n;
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
	forget_leaning (self);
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

void
lrg_strap_set_bends (LrgStrap      *self,
                     const gdouble *points,
                     guint          n_points)
{
	guint i;

	g_return_if_fail (LRG_IS_STRAP (self) && (points != NULL || n_points == 0));
	n_points = MIN (n_points, MIN (BENDS, self->n - 1u));
	for (i = 0; i < 3u * n_points; i++)
		if (!isfinite (points[i]) || fabs (points[i]) > 1e9)
			return;
	if (self->snapped)
		return;
	if (n_points != self->n_bends)
	{
		/* it lies another way now; where it was sawn is somewhere else */
		self->laid = FALSE;
		memset (self->sawn, 0, sizeof self->sawn);
		self->cut_there = 0;
	}
	else if (n_points > 0 && memcmp (self->bends, points, 3u * n_points * sizeof (gdouble)) != 0)
	{
		self->still = 0;
		for (i = 0; i < n_points; i++)
		{
			const gdouble d[3] = { points[3u * i] - self->bends[i][0], points[3u * i + 1u] - self->bends[i][1], points[3u * i + 2u] - self->bends[i][2] };

			/* it has jumped to another edge */
			if (make_length (d) > 0.5 * self->length / self->n)
				self->laid = FALSE;
		}
	}
	self->n_bends = n_points;
	if (n_points > 0)
		memcpy (self->bends, points, 3u * n_points * sizeof (gdouble));
}

/* The section of the thing with that plane, and the hull of it and the two ends. */
guint
lrg_strap_find_way (const gdouble *from,
                    const gdouble *to,
                    const gdouble *corners,
                    guint          n_corners,
                    const gdouble *over,
                    gdouble       *out_bends,
                    guint          max_bends)
{
	gdouble  along[3];
	gdouble  up[3];
	gdouble  across[3];
	gdouble  span;
	gdouble  size;
	gdouble  dot = 0.0;
	gdouble  hull[2u * BENDS + 2u][2];
	gdouble  now[2] = { 0.0, 0.0 };
	gdouble *points;
	guint    n_points = 0;
	guint    n = 0;
	guint    i;
	guint    j;
	guint    k;

	g_return_val_if_fail (from != NULL && to != NULL && over != NULL && out_bends != NULL && (corners != NULL || n_corners == 0), 0);
	for (k = 0; k < 3; k++)
		along[k] = to[k] - from[k];
	span = make_length (along);
	if (!(span > 1e-9) || !isfinite (span) || n_corners < 2 || n_corners > 4096u)
		return 0;
	for (k = 0; k < 3; k++)
	{
		along[k] /= span;
		dot += along[k] * over[k];
	}
	for (k = 0; k < 3; k++)
		up[k] = over[k] - dot * along[k];
	size = make_length (up);
	if (!(size > 1e-6) || !isfinite (size))
		return 0;
	for (k = 0; k < 3; k++)
		up[k] /= size;
	across[0] = along[1] * up[2] - along[2] * up[1];
	across[1] = along[2] * up[0] - along[0] * up[2];
	across[2] = along[0] * up[1] - along[1] * up[0];
	/* every line between two corners lies in the thing: where it goes through the plane
	 * there is a point of the section, and all its corners are among them */
	points = g_new (gdouble, (gsize) n_corners * (n_corners + 1u));
	for (i = 0; i < n_corners; i++)
	{
		gdouble a[3];
		gdouble side;

		for (k = 0; k < 3; k++)
			a[k] = corners[3u * i + k] - from[k];
		side = a[0] * across[0] + a[1] * across[1] + a[2] * across[2];
		for (j = i; j < n_corners; j++)
		{
			gdouble b[3];
			gdouble other;
			gdouble s;
			gdouble u = 0.0;
			gdouble v = 0.0;

			for (k = 0; k < 3; k++)
				b[k] = corners[3u * j + k] - from[k];
			other = b[0] * across[0] + b[1] * across[1] + b[2] * across[2];
			if (j == i ? fabs (side) > 1e-9 : side * other >= 0.0)
				continue;
			s = j == i ? 0.0 : side / (side - other);
			for (k = 0; k < 3; k++)
			{
				const gdouble p = a[k] + s * (b[k] - a[k]);

				u += p * along[k];
				v += p * up[k];
			}
			if (!isfinite (u) || !isfinite (v) || v <= 1e-9)
				continue;
			points[2u * n_points] = u;
			points[2u * n_points + 1u] = v;
			n_points++;
		}
	}
	/* wrapped round it: from the start always on to what lies farthest over */
	while (n < G_N_ELEMENTS (hull))
	{
		gdouble best[2] = { span, 0.0 };
		gdouble steepest = atan2 (-now[1], span - now[0]);
		gdouble reach = hypot (span - now[0], now[1]);
		gboolean found = FALSE;

		for (i = 0; i < n_points; i++)
		{
			const gdouble u = points[2u * i] - now[0];
			const gdouble v = points[2u * i + 1u] - now[1];
			const gdouble far = hypot (u, v);
			gdouble       angle = atan2 (v, u);

			if (far < 1e-6)
				continue;
			/* it only ever turns one way */
			if (n > 0)
			{
				const gdouble last = atan2 (now[1] - (n > 1 ? hull[n - 2u][1] : 0.0), now[0] - (n > 1 ? hull[n - 2u][0] : 0.0));

				if (angle > last + 1e-9)
					continue;
			}
			if (angle > steepest + 1e-9 || (angle > steepest - 1e-9 && far > reach))
			{
				steepest = angle;
				reach = far;
				best[0] = points[2u * i];
				best[1] = points[2u * i + 1u];
				found = TRUE;
			}
		}
		if (!found)
			break;
		memcpy (hull[n], best, sizeof best);
		memcpy (now, best, sizeof now);
		n++;
	}
	g_free (points);
	/* where it hardly turns it does not bend; which of such places there are is chance */
	for (i = 0; i < n;)
	{
		const gdouble *a = i > 0 ? hull[i - 1u] : NULL;
		const gdouble  x0 = a != NULL ? a[0] : 0.0;
		const gdouble  y0 = a != NULL ? a[1] : 0.0;
		const gdouble  x2 = i + 1u < n ? hull[i + 1u][0] : span;
		const gdouble  y2 = i + 1u < n ? hull[i + 1u][1] : 0.0;
		const gdouble  turns = atan2 (hull[i][1] - y0, hull[i][0] - x0) - atan2 (y2 - hull[i][1], x2 - hull[i][0]);

		if (fabs (remainder (turns, 2.0 * G_PI)) > 0.02)
		{
			i++;
			continue;
		}
		memmove (hull[i], hull[i + 1u < G_N_ELEMENTS (hull) ? i + 1u : i], (n - 1u - i) * sizeof hull[0]);
		n--;
	}
	/* something round has more corners than there is room for: every other one goes */
	while (n > MIN (max_bends, BENDS))
	{
		for (i = 0; 2u * i + 1u < n; i++)
			memcpy (hull[i], hull[2u * i + 1u], sizeof hull[0]);
		n /= 2u;
	}
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
			out_bends[3u * i + k] = from[k] + hull[i][0] * along[k] + hull[i][1] * up[k];
	return n;
}

gdouble
lrg_strap_get_way (LrgStrap *self)
{
	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	return way_along (self);
}

/* An edge it lies on saws at it while it slides there: Archard's law, with the
 * pressure T / (w r) of a band round an edge, up to where the threads are squeezed flat.
 * A sharp edge cuts, a hundredth of what it goes over; a round one only polishes, a few
 * millionths.  Those are usual sizes for something hard on a plastic; that it falls with
 * the square of the radius, from half a millimetre on, is a guess. */
static void
saw (LrgStrap *self,
     guint     bend,
     gdouble   tension,
     gdouble   slides)
{
	const gdouble hard = make_within (lrg_stuff_ask_or (self->stuff, "hardness", 1e8), 1e5, 1e12);
	const gdouble harder = self->edge_hardness / (self->edge_hardness + hard);
	const gdouble pressed = MIN (tension / (MAX (self->width, 1e-6) * self->edge_radius * hard), 1.0);
	const gdouble cuts = 0.01 * pow (0.0005 / (0.0005 + self->edge_radius), 2.0);
	const gdouble place = (gdouble) self->pins[bend] / self->n;
	guint         through;

	if (self->snapped || !(slides > 0.0) || self->edge_hardness <= 0.0)
		return;
	self->sawn[bend] += cuts * self->pace[2] * harder * pressed * slides / MAX (self->thickness, 1e-6);
	through = (guint) MIN (self->sawn[bend] * STRANDS, STRANDS);
	/* it is as weak as where it is sawn deepest: others beside that count nothing */
	if (through <= self->cut_there)
		return;
	lrg_strap_cut (self, place, (gdouble) (through - self->cut_there) / STRANDS);
	self->cut_there = through;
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
	if (self->creaks > 0.0 && !self->snapped)
	{
		if (ear->stuck == 0.0)
			ear->stuck = force;
		if (fabs (force - ear->stuck) > self->creaks * fabs (ear->stuck) + 0.01)
		{
			ear->slap += force - ear->stuck;
			ear->stuck = force;
		}
	}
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
	gdouble       rest = self->length / n;  /* the shortest */
	const gdouble short_term = 1.0 + self->decade * log10 (TEST_TIME / 0.01);
	gdouble       stiff;
	gdouble       rubbed[BENDS] = { 0.0 };
	gdouble       mass;
	gdouble       heavier = 1.0;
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

	if (self->n_bends > 0 && !self->snapped)
		share_length (self);
	if (self->n_bends > 0)
		for (i = 0; i < n; i++)
			rest = MIN (rest, self->length * self->shares[i]);
	rest = MAX (rest, 1e-9);
	stiff = self->section / rest;
	mass = self->mass * rest;
	memcpy (from, self->ends, sizeof from);
	/* the part with torn strands gives more, over its own short length */
	loose = weak_length (self) / rest;
	wave = sqrt (stiff / mass);
	/* Four steps while a wave goes along one segment.  Two would be stable by the
	 * book, but a torn strap whose pieces go slack and taut gains energy then. */
	wanted = seconds * wave / 0.25;
	if (wanted > MOST_STEPS)
	{
		heavier = (wanted / MOST_STEPS) * (wanted / MOST_STEPS);
		mass *= heavier;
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
			const gdouble own = self->n_bends > 0 ? MAX (self->length * self->shares[i], 1e-9) : rest;
			const gdouble holds = self->section / own;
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
			if (l <= own)
				continue;
			pull = MAX (holds * kept * (l - own) + along * opens / l, 0.0);
			mean += pull;
			if (i == weak && tear_strands (self, holds * kept * (l - own), short_term))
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
		for (i = 0; i < self->n_bends && !self->snapped; i++)
		{
			/* what it stretches more or less on one side slides over the edge */
			const guint   at = self->pins[i];
			gdouble       d[3];
			gdouble       pull;

			for (k = 0; k < 3; k++)
				d[k] = self->x[at][k] - self->x[at - 1u][k];
			pull = self->section * MAX (make_length (d) / MAX (self->length * self->shares[at - 1u], 1e-9) - 1.0, 0.0);
			if (self->leant[i] >= 0.0)
				rubbed[i] += fabs (pull - self->leant[i]) * self->length * MIN (at, n - at) / (n * self->section);
			self->leant[i] = pull;
		}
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
			gdouble       own = mass;
			gdouble       slows;
			gdouble       hit;
			guint         pinned = 0;

			if (self->n_bends > 0)
			{
				/* on an edge it is held by it, until it is torn */
				while (!self->snapped && pinned < self->n_bends && self->pins[pinned] != i)
					pinned++;
				if (!self->snapped && pinned < self->n_bends)
				{
					for (k = 0; k < 3; k++)
					{
						const gdouble goes = part >= 1.0 ? self->bends[pinned][k] : self->x[i][k] + (self->bends[pinned][k] - self->x[i][k]) / (steps - step);

						self->v[i][k] = (goes - self->x[i][k]) / h;
						self->x[i][k] = goes;
					}
					continue;
				}
				own = heavier * self->mass * self->length * 0.5 * (self->shares[i - 1u] + self->shares[i]);
			}
			slows = h * drag * speed / own;

			slows = 1.0 / (1.0 + slows);
			for (k = 0; k < 3; k++)
			{
				self->v[i][k] = (self->v[i][k] + h * (f[i][k] / own + self->gravity[k])) * slows;
				self->x[i][k] += h * self->v[i][k];
			}
			hit = push_out (self, i, own);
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
	for (i = 0; i < self->n_bends && !self->snapped; i++)
		saw (self, i, self->tension, rubbed[i]);
	if (self->whole == 0 && !snaps && !self->snapped)
		snaps = self->snapped = TRUE;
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
		const gdouble before = self->tension;
		guint         i;

		self->tension = lrg_strap_get_pull (self, way_along (self), NULL);
		for (i = 0; i < self->n_bends && before > 0.0; i++)
			saw (self, i, self->tension, fabs (self->tension - before) * self->length * MIN (self->pins[i], self->n - self->pins[i]) / (self->n * self->section));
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
	if (!self->snapped && age_strands (self, self->tension, seconds * self->pace[1]))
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
	gdouble       rest = self != NULL ? self->length / self->n : 0.0;
	gdouble       sum = 0.0;
	guint         i;
	guint         k;

	g_return_val_if_fail (LRG_IS_STRAP (self), 0.0);
	for (i = 0; i <= self->n; i++)
	{
		if (self->n_bends > 0 && i < self->n)
			rest = MAX (self->length * self->shares[i], 1e-9);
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
	memset (self->sawn, 0, sizeof self->sawn);
	self->cut_there = 0;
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
	lrg_state_buffer_write_uint32 (buffer, self->n_bends);
	for (i = 0; i < self->n_bends; i++)
	{
		lrg_state_buffer_write_uint32 (buffer, self->pins[i]);
		lrg_state_buffer_write_double (buffer, self->sawn[i]);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, self->bends[i][k]);
	}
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
	gdouble  bends[BENDS][3];
	gdouble  sawn[BENDS];
	guint    pins[BENDS];
	guint    n_bends;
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
	n_bends = lrg_state_buffer_read_uint32 (buffer);
	good = good && n_bends <= BENDS && n_bends < MAX (n, 1u);
	for (i = 0; i < MIN (n_bends, BENDS); i++)
	{
		pins[i] = lrg_state_buffer_read_uint32 (buffer);
		sawn[i] = lrg_state_buffer_read_double (buffer);
		good = good && pins[i] > (i > 0 ? pins[i - 1u] : 0u) && pins[i] < n && isfinite (sawn[i]) && sawn[i] >= 0.0;
		for (k = 0; k < 3; k++)
		{
			bends[i][k] = lrg_state_buffer_read_double (buffer);
			good = good && isfinite (bends[i][k]);
		}
	}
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
	/* as long as lrg_strap_set_length() lets it be */
	if (n != self->n || !good || !(numbers[0] >= 1e-3) || numbers[0] > 1e5 || numbers[1] < 0.0 || numbers[1] > 1.0)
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
	self->n_bends = n_bends;
	memset (self->sawn, 0, sizeof self->sawn);
	self->cut_there = 0;
	for (i = 0; i < n_bends; i++)
		self->cut_there = MAX (self->cut_there, (guint) MIN (sawn[i] * STRANDS, STRANDS));
	for (i = 0; i < n; i++)
		self->shares[i] = 1.0 / n;
	if (n_bends > 0)
	{
		memcpy (self->bends, bends, n_bends * sizeof bends[0]);
		memcpy (self->pins, pins, n_bends * sizeof pins[0]);
		memcpy (self->sawn, sawn, n_bends * sizeof sawn[0]);
		share_length (self);
	}
	forget_leaning (self);
	return TRUE;
}
