/* lrg-fastened.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFastened.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-fastened.h"
#include "lrg-make-level-private.h"

#define TEST_TIME 300.0            /* s of the tests strengths come from */
#define ROUNDS    80u

typedef struct
{
	gdouble  x;
	gdouble  y;
	gdouble  slip;                  /* m it has given for good */
	gdouble  used;                  /* 0 to 1: of what it can give */
	gdouble  age;                   /* 0 to 1: used up by being loaded */
	gdouble  grip;                  /* 1: tight */
	gdouble  load;
	gdouble  turned[2];             /* the last heavy load, for when it turns round */
	gboolean gone;
	/* while it is worked out */
	gdouble  gives;                 /* secant stiffness by the elastic one */
	gdouble  shear[2];
	gdouble  pull;
	gdouble  moved;                 /* m beyond what is elastic */
} One;

struct _LrgFastened
{
	GObject           parent_instance;

	LrgFastening     *fastening;
	LrgStuff         *near;
	LrgStuff         *far;
	LrgStuff         *own;
	gdouble           near_thickness;
	gdouble           far_thickness;
	gdouble           near_grain;
	gdouble           far_grain;
	gdouble           axis_grain;
	guint             columns;
	guint             rows;
	gdouble           width;
	gdouble           height;
	GArray           *ones;                 /* One */

	LrgFasteningHold *hold;                 /* NULL: ask again */
	guint             revision;             /* of the fastening, at that time */
	gdouble           held_angle;           /* of the load, at that time */
	gdouble           held_pressure;
	const gchar      *way;
	gdouble           wettest;              /* kg/kg the wood has been at since it was made */
	gdouble           dried;                /* kg/kg it has lost since, at most */
	gdouble           work;                 /* J that went into it */

	gdouble           creaked;              /* m of slip not heard yet */
	gdouble           creaked_with;         /* N */
	gdouble           snapped[8];           /* N, let go and not heard yet */
	guint             n_snapped;
	guint64           random;
};

G_DEFINE_FINAL_TYPE (LrgFastened, lrg_fastened, G_TYPE_OBJECT)

static void
forget_hold (LrgFastened *self)
{
	g_clear_pointer (&self->hold, lrg_fastening_hold_free);
}

static void
lrg_fastened_finalize (GObject *object)
{
	LrgFastened *self = LRG_FASTENED (object);

	forget_hold (self);
	g_clear_object (&self->fastening);
	lrg_stuff_free (self->near);
	lrg_stuff_free (self->far);
	lrg_stuff_free (self->own);
	g_array_unref (self->ones);
	G_OBJECT_CLASS (lrg_fastened_parent_class)->finalize (object);
}

static void
lrg_fastened_class_init (LrgFastenedClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_fastened_finalize;
}

static void
lrg_fastened_init (LrgFastened *self)
{
	self->ones = g_array_new (FALSE, TRUE, sizeof (One));
	self->axis_grain = 0.5 * G_PI;
	self->way = "";
	self->random = 1;
}

LrgFastened *
lrg_fastened_new (LrgFastening   *fastening,
                  const LrgStuff *near,
                  gdouble         near_thickness,
                  const LrgStuff *far,
                  gdouble         far_thickness)
{
	LrgFastened *self;

	g_return_val_if_fail (LRG_IS_FASTENING (fastening) && near != NULL && far != NULL, NULL);
	self = g_object_new (LRG_TYPE_FASTENED, NULL);
	self->fastening = g_object_ref (fastening);
	self->near = lrg_stuff_copy (near);
	self->far = lrg_stuff_copy (far);
	self->near_thickness = make_within (near_thickness, 0.0, 1e3);
	self->far_thickness = make_within (far_thickness, 0.0, 1e3);
	lrg_fastened_set_layout (self, 1, 1, 0.1, 0.1);
	return self;
}

void
lrg_fastened_set_layout (LrgFastened *self,
                         guint        columns,
                         guint        rows,
                         gdouble      width,
                         gdouble      height)
{
	guint i;

	g_return_if_fail (LRG_IS_FASTENED (self));
	self->columns = CLAMP (columns, 1u, LRG_FASTENED_MAX);
	self->rows = CLAMP (rows, 1u, LRG_FASTENED_MAX / self->columns);
	self->width = make_within (width, 1e-6, 1e4);
	self->height = make_within (height, 1e-6, 1e4);
	g_array_set_size (self->ones, 0);
	g_array_set_size (self->ones, self->columns * self->rows);
	for (i = 0; i < self->ones->len; i++)
	{
		One *one = &g_array_index (self->ones, One, i);

		one->x = ((i % self->columns + 0.5) / self->columns - 0.5) * self->width;
		one->y = ((i / self->columns + 0.5) / self->rows - 0.5) * self->height;
		one->grip = 1.0;
	}
	forget_hold (self);
}

void
lrg_fastened_set_grain (LrgFastened *self,
                        gdouble      near,
                        gdouble      far,
                        gdouble      axis)
{
	g_return_if_fail (LRG_IS_FASTENED (self));
	if (!isfinite (near) || !isfinite (far) || !isfinite (axis))
		return;
	self->near_grain = near;
	self->far_grain = far;
	self->axis_grain = axis;
	forget_hold (self);
}

static const LrgStuff *
own_stuff (LrgFastened *self)
{
	return self->own != NULL ? self->own : lrg_fastening_get_stuff (self->fastening);
}

static gboolean
change_state (LrgStuff *stuff,
              gdouble   temperature,
              gdouble   wetness,
              gdouble   loss)
{
	gdouble was[3];
	gdouble now[3];

	lrg_stuff_get_state (stuff, &was[0], &was[1], &was[2]);
	lrg_stuff_set_state (stuff, temperature, wetness, loss);
	lrg_stuff_get_state (stuff, &now[0], &now[1], &now[2]);
	return memcmp (was, now, sizeof was) != 0;
}

void
lrg_fastened_set_state (LrgFastened *self,
                        gdouble      temperature,
                        gdouble      wetness,
                        gdouble      near_loss,
                        gdouble      far_loss,
                        gdouble      own_loss)
{
	gboolean changed;

	g_return_if_fail (LRG_IS_FASTENED (self));
	if (self->own == NULL)
		self->own = lrg_stuff_copy (lrg_fastening_get_stuff (self->fastening));
	changed = change_state (self->near, temperature, wetness, near_loss);
	changed |= change_state (self->far, temperature, wetness, far_loss);
	/* glue in wet wood is wet */
	changed |= change_state (self->own, temperature, wetness, own_loss);
	if (isfinite (wetness) && wetness >= 0.0)
	{
		self->wettest = MAX (self->wettest, wetness);
		self->dried = MAX (self->dried, self->wettest - wetness);
	}
	if (changed)
		forget_hold (self);
}

void
lrg_fastened_set_rot (LrgFastened *self,
                      gdouble      near,
                      gdouble      far)
{
	gdouble was[2];

	g_return_if_fail (LRG_IS_FASTENED (self));
	was[0] = lrg_stuff_get_rot (self->near);
	was[1] = lrg_stuff_get_rot (self->far);
	lrg_stuff_set_rot (self->near, near);
	lrg_stuff_set_rot (self->far, far);
	if (was[0] != lrg_stuff_get_rot (self->near) || was[1] != lrg_stuff_get_rot (self->far))
		forget_hold (self);
}

/* What is left of the pull of a nail in wood that has been wet and dry: all of it is
 * lost that can be from fibres full of water (28 %) to a dry room (12 %). */
static gdouble
shrunk (LrgFastened            *self,
        const LrgFasteningHold *hold)
{
	return 1.0 - hold->shrinks * CLAMP (self->dried / 0.16, 0.0, 1.0);
}

/* What one of them holds under a load that slides it at @angle against x. */
static const LrgFasteningHold *
get_hold (LrgFastened *self,
          gdouble      angle,
          gdouble      pressure)
{
	const guint revision = lrg_fastening_get_revision (self->fastening);

	if (revision != self->revision && self->own != NULL)
	{
		gdouble temperature;
		gdouble loss;

		lrg_stuff_get_state (self->own, &temperature, NULL, &loss);
		lrg_stuff_free (self->own);
		self->own = lrg_stuff_copy (lrg_fastening_get_stuff (self->fastening));
		lrg_stuff_set_state (self->own, temperature, NAN, loss);
	}
	if (self->hold == NULL || revision != self->revision || fabs (remainder (angle - self->held_angle, G_PI)) > 0.03 ||
	    fabs (pressure - self->held_pressure) > 0.02 * MAX (pressure, self->held_pressure))
	{
		LrgFasteningCase what = { 0 };

		forget_hold (self);
		what.fastening = self->fastening;
		what.own = own_stuff (self);
		what.near = self->near;
		what.far = self->far;
		what.near_thickness = self->near_thickness;
		what.far_thickness = self->far_thickness;
		what.near_angle = angle - self->near_grain;
		what.far_angle = angle - self->far_grain;
		what.axis_angle = self->axis_grain;
		what.line_angle = angle;
		what.area = self->width * self->height / self->ones->len;
		what.length = self->width / self->columns;
		what.columns = self->columns;
		what.rows = self->rows;
		what.column_spacing = self->width / self->columns;
		what.row_spacing = self->height / self->rows;
		what.pressure = pressure;
		self->hold = lrg_fastening_get_hold (self->fastening, &what);
		self->hold->pull *= shrunk (self, self->hold);
		self->revision = revision;
		self->held_angle = angle;
		self->held_pressure = pressure;
	}
	return self->hold;
}

/* A symmetric system of three: @a is xx, xy, xz, yy, yz, zz. */
static void
solve_three (const gdouble *a,
             const gdouble *b,
             gdouble       *x)
{
	const gdouble small = 1e-12 * (a[0] + a[3]) + 1e-300;
	const gdouble l00 = sqrt (MAX (a[0], small));
	const gdouble l10 = a[1] / l00;
	const gdouble l20 = a[2] / l00;
	const gdouble l11 = sqrt (MAX (a[3] - l10 * l10, small));
	const gdouble l21 = (a[4] - l20 * l10) / l11;
	const gdouble l22 = sqrt (MAX (a[5] - l20 * l20 - l21 * l21, 1e-14 * a[5] + 1e-300));
	const gdouble y0 = b[0] / l00;
	const gdouble y1 = (b[1] - l10 * y0) / l11;
	const gdouble y2 = (b[2] - l20 * y0 - l21 * y1) / l22;

	x[2] = y2 / l22;
	x[1] = (y1 - l21 * x[2]) / l11;
	x[0] = (y0 - l10 * x[1] - l20 * x[2]) / l00;
}

/* The two parts as stiff plates and what holds them as springs: who bears what.
 * Returns the most that any of them moves. */
static void
share_out (LrgFastened            *self,
           const LrgFasteningHold *hold,
           const gdouble          *force,
           const gdouble          *torque,
           gdouble                 arm)
{
	gdouble in[6] = { 0.0 };
	gdouble out[6] = { 0.0 };
	gdouble a[3];
	gdouble b[3];
	gdouble right[3];
	guint   i;

	for (i = 0; i < self->ones->len; i++)
	{
		const One    *one = &g_array_index (self->ones, One, i);
		const gdouble loose = 0.2 + 0.8 * one->grip;
		const gdouble ks = hold->shear_stiffness * one->gives * loose;
		/* what is pressed together bears on its faces, not on nails */
		const gdouble kp = hold->pull_stiffness * (one->pull < 0.0 ? 20.0 : one->gives);

		if (one->gone)
			continue;
		in[0] += ks;
		in[2] -= ks * one->y;
		in[3] += ks;
		in[4] += ks * one->x;
		in[5] += ks * (one->x * one->x + one->y * one->y + arm * arm);
		out[0] += kp;
		out[1] += kp * one->y;
		out[2] -= kp * one->x;
		out[3] += kp * (one->y * one->y + arm * arm);
		out[4] -= kp * one->x * one->y;
		out[5] += kp * (one->x * one->x + arm * arm);
	}
	right[0] = force[0];
	right[1] = force[1];
	right[2] = torque[2];
	solve_three (in, right, a);
	right[0] = force[2];
	right[1] = torque[0];
	right[2] = torque[1];
	solve_three (out, right, b);
	for (i = 0; i < self->ones->len; i++)
	{
		One          *one = &g_array_index (self->ones, One, i);
		const gdouble ks = hold->shear_stiffness * one->gives * (0.2 + 0.8 * one->grip);
		const gdouble kp = hold->pull_stiffness * (one->pull < 0.0 ? 20.0 : one->gives);
		const gdouble pries = kp * arm * hypot (b[1], b[2]);

		if (one->gone)
			continue;
		one->shear[0] = ks * (a[0] - a[2] * one->y);
		one->shear[1] = ks * (a[1] + a[2] * one->x);
		/* what it is twisted by itself goes round its rim, square to that on the
		 * whole */
		{
			const gdouble twist = ks * arm * a[2];
			const gdouble v = hypot (one->shear[0], one->shear[1]);
			const gdouble more = v > 0.0 ? hypot (v, twist) / v : 0.0;

			if (more > 0.0 && isfinite (more))
			{
				one->shear[0] *= more;
				one->shear[1] *= more;
			}
			else
				one->shear[0] = fabs (twist);
		}
		one->pull = kp * (b[0] + b[1] * one->y - b[2] * one->x);
		if (one->pull >= 0.0)
			one->pull = hypot (one->pull, pries);
	}
}

static gdouble
load_of (const One              *one,
         const LrgFasteningHold *hold,
         gboolean               *out_pulled)
{
	const gdouble v = hypot (one->shear[0], one->shear[1]);
	const gdouble p = MAX (one->pull, 0.0);
	const gdouble holds = hold->pull * one->grip;
	const gdouble a = p > 0.0 ? (holds > 0.0 ? p / holds : 1e9) : 0.0;
	const gdouble b = v > 0.0 ? (hold->shear > 0.0 ? v / hold->shear : 1e9) : 0.0;
	const gdouble most = MIN (MAX (a, b), 1e12);

	if (out_pulled != NULL)
		*out_pulled = a > b;
	return most > 0.0 ? most * pow (pow (MIN (a / most, 1.0), hold->power) + pow (MIN (b / most, 1.0), hold->power), 1.0 / hold->power) : 0.0;
}

static void
let_go (LrgFastened *self,
        One         *one)
{
	const gdouble with = sqrt (one->shear[0] * one->shear[0] + one->shear[1] * one->shear[1] + one->pull * one->pull);

	one->gone = TRUE;
	one->load = 0.0;
	if (self->n_snapped < G_N_ELEMENTS (self->snapped))
		self->snapped[self->n_snapped++] = with;
	else
		self->snapped[G_N_ELEMENTS (self->snapped) - 1u] = MAX (with, self->snapped[G_N_ELEMENTS (self->snapped) - 1u]);
}

guint
lrg_fastened_load (LrgFastened   *self,
                   const gdouble *force,
                   const gdouble *torque,
                   gdouble        seconds)
{
	const LrgFasteningHold *hold;
	One                    *ones;
	gdouble                 f[3];
	gdouble                 t[3];
	gdouble                 most;
	gdouble                 arm;
	gdouble                 slid;
	guint                   gone = 0;
	guint                   round;
	guint                   i;

	g_return_val_if_fail (LRG_IS_FASTENED (self) && force != NULL && torque != NULL, 0);
	seconds = make_within (seconds, 0.0, 1e12);
	for (i = 0; i < 3; i++)
	{
		f[i] = isfinite (force[i]) ? CLAMP (force[i], -1e15, 1e15) : 0.0;
		t[i] = isfinite (torque[i]) ? CLAMP (torque[i], -1e15, 1e15) : 0.0;
	}
	ones = (One *) (gpointer) self->ones->data;
	hold = get_hold (self, atan2 (f[1], f[0]), MAX (-f[2], 0.0) / (self->width * self->height));
	/* What a short load does not break may break when it stays: strengths are
	 * those of minutes, and a blow of a hundredth of a second may be larger. */
	most = 1.0 + hold->decade * log10 (TEST_TIME / 0.01);
	arm = self->ones->len > 1 ? 0.29 * MIN (self->width / self->columns, self->height / self->rows) : 0.29 * MIN (self->width, self->height);
	arm = MAX (hold->reach > 0.0 ? hold->reach : MIN (arm, 0.05), 1e-5);
	slid = lrg_fastened_get_slip (self);
	for (i = 0; i < self->ones->len; i++)
	{
		ones[i].gives = 1.0;
		ones[i].pull = 0.0;
	}
	for (;;)
	{
		gdouble  worst = 0.0;
		guint    which = G_MAXUINT;
		gboolean settled = FALSE;

		for (round = 0; round < ROUNDS && !settled; round++)
		{
			share_out (self, hold, f, t, arm);
			settled = TRUE;
			for (i = 0; i < self->ones->len; i++)
			{
				const gdouble load = ones[i].gone ? 0.0 : load_of (&ones[i], hold, NULL);

				if (load > most * 1.001)
				{
					/* it yields: bears its most, and moves on */
					ones[i].gives = MAX (ones[i].gives * most / load, 1e-9);
					settled = FALSE;
				}
			}
		}
		for (i = 0; i < self->ones->len; i++)
		{
			gboolean pulled;
			gdouble  gave;
			gdouble  room;

			if (ones[i].gone)
				continue;
			ones[i].load = load_of (&ones[i], hold, &pulled);
			gave = pulled ? MAX (ones[i].pull, 0.0) / hold->pull_stiffness : hypot (ones[i].shear[0], ones[i].shear[1]) / hold->shear_stiffness;
			ones[i].moved = gave * (1.0 / MAX (ones[i].gives, 1e-12) - 1.0);
			room = pulled ? hold->pull_slip : hold->shear_slip;
			gave = (ones[i].moved + 1e-12) / (room + 1e-9);
			if (ones[i].gives < 1.0 && (gave > worst || which == G_MAXUINT))
			{
				worst = gave;
				which = i;
			}
			if (which == i || i == 0)
				self->way = pulled ? hold->pull_way : hold->shear_way;
		}
		/* the one that has slipped too far goes; when all together are too weak the
		 * one that has slipped farthest does, and then the next */
		if (which == G_MAXUINT || (settled && worst <= 1.0))
			break;
		let_go (self, &ones[which]);
		gone++;
		for (i = 0; i < self->ones->len; i++)
			ones[i].gives = 1.0;
	}
	for (i = 0; i < self->ones->len; i++)
	{
		One          *one = &ones[i];
		gdouble       heavy;
		gdouble       room;

		if (one->gone)
			continue;
		if (one->moved > one->slip)
		{
			self->work += (make_within (one->moved, 0.0, 10.0) - one->slip) * sqrt (one->shear[0] * one->shear[0] + one->shear[1] * one->shear[1] + one->pull * one->pull);
			one->slip = make_within (one->moved, 0.0, 10.0);
		}
		if (hold->decade > 0.0 && one->load > 0.0 && seconds > 0.0)
		{
			const gdouble lasts = make_time_to_fail (one->load, hold->decade);
			const gdouble older = MIN (seconds / lasts, 2.0);

			room = one->pull > hypot (one->shear[0], one->shear[1]) ? hold->pull_slip : hold->shear_slip;
			one->age += older;
			one->slip += MIN (older, 1.0) * 0.5 * room;
			if (one->age >= 1.0)
			{
				let_go (self, one);
				gone++;
				continue;
			}
		}
		/* A heavy load that comes from the other side works it loose. */
		heavy = hypot (one->shear[0], one->shear[1]);
		if (heavy > 0.4 * hold->shear && hold->loosens > 0.0)
		{
			if (one->shear[0] * one->turned[0] + one->shear[1] * one->turned[1] < 0.0)
				one->grip *= 1.0 - hold->loosens;
			one->turned[0] = one->shear[0];
			one->turned[1] = one->shear[1];
		}
	}
	slid = lrg_fastened_get_slip (self) - slid;
	if (slid > 0.0)
	{
		self->creaked += slid;
		self->creaked_with = MAX (self->creaked_with, make_length (f) / MAX (lrg_fastened_get_left (self), 1u));
	}
	return gone;
}

void
lrg_fastened_get_limits (LrgFastened   *self,
                         const gdouble *force,
                         gdouble       *out_pull,
                         gdouble       *out_shear,
                         gdouble       *out_twist,
                         gdouble       *out_pry)
{
	const LrgFasteningHold *hold;
	gdouble                 most;
	gdouble                 arm;
	gdouble                 sums[5] = { 0.0 };
	guint                   i;

	g_return_if_fail (LRG_IS_FASTENED (self));
	hold = get_hold (self, force != NULL && hypot (force[0], force[1]) > 0.0 ? atan2 (force[1], force[0]) : self->held_angle,
	                 force != NULL ? make_within (-force[2], 0.0, 1e15) / (self->width * self->height) : 0.0);
	most = 1.0 + hold->decade * log10 (TEST_TIME / 0.01);
	arm = self->ones->len > 1 ? 0.29 * MIN (self->width / self->columns, self->height / self->rows) : 0.29 * MIN (self->width, self->height);
	arm = MAX (hold->reach > 0.0 ? hold->reach : MIN (arm, 0.05), 1e-5);
	for (i = 0; i < self->ones->len; i++)
	{
		const One    *one = &g_array_index (self->ones, One, i);
		const gdouble pull = hold->pull * one->grip * most;

		if (one->gone)
			continue;
		sums[0] += pull;
		sums[1] += hold->shear * most;
		sums[2] += hold->shear * most * hypot (hypot (one->x, one->y), arm);
		/* pried over an edge of the face: the weaker way counts */
		sums[3] += pull * (0.5 * self->height - fabs (one->y) + arm);
		sums[4] += pull * (0.5 * self->width - fabs (one->x) + arm);
	}
	if (out_pull != NULL)
		*out_pull = sums[0];
	if (out_shear != NULL)
		*out_shear = sums[1];
	if (out_twist != NULL)
		*out_twist = sums[2];
	if (out_pry != NULL)
		*out_pry = MIN (sums[3], sums[4]);
}

guint
lrg_fastened_slide (LrgFastened   *self,
                    const gdouble *move,
                    const gdouble *turn,
                    gdouble       *out_held)
{
	const LrgFasteningHold *hold;
	gdouble                 held = 0.0;
	gdouble                 most;
	guint                   gone = 0;
	guint                   i;

	if (out_held != NULL)
		*out_held = 1.0;
	g_return_val_if_fail (LRG_IS_FASTENED (self) && move != NULL && turn != NULL, 0);
	for (i = 0; i < 3; i++)
		if (!isfinite (move[i]) || !isfinite (turn[i]))
			return 0;
	hold = get_hold (self, hypot (move[0], move[1]) > 0.0 ? atan2 (move[1], move[0]) : self->held_angle, 0.0);
	most = 1.0 + hold->decade * log10 (TEST_TIME / 0.01);
	for (i = 0; i < self->ones->len; i++)
	{
		One          *one = &g_array_index (self->ones, One, i);
		const gdouble x = move[0] - turn[2] * one->y;
		const gdouble y = move[1] + turn[2] * one->x;
		const gdouble across = hypot (x, y);
		const gdouble out = MAX (move[2] + turn[0] * one->y - turn[1] * one->x, 0.0);
		const gdouble more = across / (hold->shear_slip + 1e-6) + out / (hold->pull_slip + 1e-6);
		const gdouble share = more > 0.0 ? MIN ((1.0 - one->used) / more, 1.0) : 1.0;

		if (one->gone)
			continue;
		one->shear[0] = across > 0.0 ? hold->shear * most * x / across : 0.0;
		one->shear[1] = across > 0.0 ? hold->shear * most * y / across : 0.0;
		one->pull = out > 0.0 ? hold->pull * one->grip * most : 0.0;
		if (across > 0.0 || out > 0.0)
			self->way = across > out ? hold->shear_way : hold->pull_way;
		self->work += MAX (share, 0.0) * (across * hold->shear * most + out * one->pull);
		one->slip += hypot (across, out);
		one->used += more;
		held = MAX (held, share);
		self->creaked += hypot (across, out) / self->ones->len;
		self->creaked_with = MAX (self->creaked_with, hypot (hold->shear, one->pull));
		if (one->used >= 1.0)
		{
			let_go (self, one);
			gone++;
		}
	}
	if (out_held != NULL)
		*out_held = MAX (held, 0.0);
	return gone;
}

void
_lrg_fastened_get_stiffness (LrgFastened *self,
                             gdouble     *out_pull,
                             gdouble     *out_shear)
{
	const LrgFasteningHold *hold = get_hold (self, self->held_angle, self->held_pressure);
	const guint             left = lrg_fastened_get_left (self);

	*out_pull = hold->pull_stiffness * left;
	*out_shear = hold->shear_stiffness * left;
}

gdouble
lrg_fastened_get_work (LrgFastened *self)
{
	g_return_val_if_fail (LRG_IS_FASTENED (self), 0.0);
	return self->work;
}

gdouble
lrg_fastened_get_play (LrgFastened *self)
{
	g_return_val_if_fail (LRG_IS_FASTENED (self), 0.0);
	return get_hold (self, self->held_angle, self->held_pressure)->play;
}

guint
lrg_fastened_load_bond (LrgFastened     *self,
                        LrgStressSolver *solver,
                        guint            bond,
                        gdouble          seconds)
{
	gdouble force[3];
	gdouble moment[3];
	gdouble normal[3];
	gdouble x[3];
	gdouble y[3];
	gdouble f[3];
	gdouble t[3];
	gdouble length;
	guint   thin = 0;
	guint   gone;
	guint   k;

	g_return_val_if_fail (LRG_IS_FASTENED (self) && LRG_IS_STRESS_SOLVER (solver), 0);
	if (lrg_stress_solver_is_bond_broken (solver, bond) || !lrg_stress_solver_get_bond_force (solver, bond, force, moment) ||
	    !lrg_stress_solver_get_bond_frame (solver, bond, NULL, normal, NULL))
		return 0;
	for (k = 0; k < 3; k++)
		if (fabs (normal[k]) < fabs (normal[thin]))
			thin = k;
	for (k = 0; k < 3; k++)
		x[k] = (k == thin ? 1.0 : 0.0) - normal[thin] * normal[k];
	length = MAX (make_length (x), 1e-9);
	for (k = 0; k < 3; k++)
		x[k] /= length;
	y[0] = normal[1] * x[2] - normal[2] * x[1];
	y[1] = normal[2] * x[0] - normal[0] * x[2];
	y[2] = normal[0] * x[1] - normal[1] * x[0];
	f[0] = force[0] * x[0] + force[1] * x[1] + force[2] * x[2];
	f[1] = force[0] * y[0] + force[1] * y[1] + force[2] * y[2];
	f[2] = force[0] * normal[0] + force[1] * normal[1] + force[2] * normal[2];
	t[0] = moment[0] * x[0] + moment[1] * x[1] + moment[2] * x[2];
	t[1] = moment[0] * y[0] + moment[1] * y[1] + moment[2] * y[2];
	t[2] = moment[0] * normal[0] + moment[1] * normal[1] + moment[2] * normal[2];
	gone = lrg_fastened_load (self, f, t, seconds);
	if (lrg_fastened_get_left (self) == 0)
		lrg_stress_solver_break_bond (solver, bond);
	return gone;
}

guint
lrg_fastened_get_count (LrgFastened *self)
{
	g_return_val_if_fail (LRG_IS_FASTENED (self), 0);
	return self->ones->len;
}

guint
lrg_fastened_get_left (LrgFastened *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_FASTENED (self), 0);
	for (i = 0; i < self->ones->len; i++)
		n += !g_array_index (self->ones, One, i).gone;
	return n;
}

gboolean
lrg_fastened_get_part (LrgFastened *self,
                       guint        index,
                       gdouble     *out_position,
                       gdouble     *out_load,
                       gdouble     *out_slip)
{
	const One *one;

	g_return_val_if_fail (LRG_IS_FASTENED (self) && index < self->ones->len, FALSE);
	one = &g_array_index (self->ones, One, index);
	if (out_position != NULL)
	{
		out_position[0] = one->x;
		out_position[1] = one->y;
	}
	if (out_load != NULL)
		*out_load = one->load;
	if (out_slip != NULL)
		*out_slip = one->slip;
	return !one->gone;
}

gdouble
lrg_fastened_get_load (LrgFastened *self)
{
	gdouble most = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_FASTENED (self), 0.0);
	for (i = 0; i < self->ones->len; i++)
		if (!g_array_index (self->ones, One, i).gone)
			most = MAX (most, g_array_index (self->ones, One, i).load);
	return most;
}

static gdouble
mean_of (LrgFastened *self,
         gboolean     grip)
{
	gdouble sum = 0.0;
	guint   n = 0;
	guint   i;

	for (i = 0; i < self->ones->len; i++)
	{
		const One *one = &g_array_index (self->ones, One, i);

		if (one->gone)
			continue;
		sum += grip ? one->grip : one->slip;
		n++;
	}
	return n > 0 ? sum / n : 0.0;
}

gdouble
lrg_fastened_get_slip (LrgFastened *self)
{
	g_return_val_if_fail (LRG_IS_FASTENED (self), 0.0);
	return mean_of (self, FALSE);
}

gdouble
lrg_fastened_get_looseness (LrgFastened *self)
{
	g_return_val_if_fail (LRG_IS_FASTENED (self), 0.0);
	return 1.0 - mean_of (self, TRUE);
}

gdouble
lrg_fastened_get_strength (LrgFastened *self,
                           gboolean     pulled)
{
	const LrgFasteningHold *hold;
	gdouble                 sum = 0.0;
	guint                   i;

	g_return_val_if_fail (LRG_IS_FASTENED (self), 0.0);
	hold = get_hold (self, 0.0, 0.0);
	for (i = 0; i < self->ones->len; i++)
	{
		const One *one = &g_array_index (self->ones, One, i);

		if (!one->gone)
			sum += pulled ? hold->pull * one->grip : hold->shear;
	}
	return sum;
}

const gchar *
lrg_fastened_get_way (LrgFastened *self)
{
	g_return_val_if_fail (LRG_IS_FASTENED (self), NULL);
	return self->way;
}

LrgAirPulse *
lrg_fastened_make_sound (LrgFastened            *self,
                         const LrgSoundingPlate *plate,
                         const gfloat           *position,
                         gdouble                 time)
{
	const gdouble       unit = 3e-5;        /* m of one little slip */
	g_autofree gdouble *steps = NULL;
	g_autofree gfloat  *force = NULL;
	LrgSoundingPlate    board;
	LrgAirPulse        *pulse;
	gdouble             now = 0.0;
	guint               n = LRG_AIR_PULSE_RATE / 100u;
	guint               slips;
	guint               i;

	g_return_val_if_fail (LRG_IS_FASTENED (self) && position != NULL, NULL);
	slips = (guint) MIN (self->creaked / unit, 60.0);
	if (slips == 0 && self->n_snapped == 0)
		return NULL;
	if (plate == NULL)
	{
		lrg_sounding_plate_init (&board, self->near, 1.0, 0.6, MAX (self->near_thickness, 0.001));
		plate = &board;
	}
	n += slips * LRG_AIR_PULSE_RATE / 250u + self->n_snapped * LRG_AIR_PULSE_RATE / 100u;
	steps = g_new0 (gdouble, n + 1u);
	/* Wood and steel stick and slip: each time a part of the load is let go in a
	 * moment and taken up again slowly. */
	for (i = 0; i < slips; i++)
		steps[(guint) (make_unit (&self->random) * slips * LRG_AIR_PULSE_RATE / 250.0)] += 0.04 * self->creaked_with * (0.3 + make_unit (&self->random));
	force = g_new0 (gfloat, n);
	for (i = 0; i < n; i++)
	{
		now = now * (1.0 - 1.0 / 400.0) + steps[i];
		force[i] = (gfloat) -now;
	}
	/* what lets go for good: the load is off within some tenths of a millisecond */
	for (i = 0; i < self->n_snapped; i++)
	{
		const guint from = slips * LRG_AIR_PULSE_RATE / 250u + (guint) ((i + 0.7 * make_unit (&self->random)) * LRG_AIR_PULSE_RATE / 100.0);
		guint       j;

		for (j = from; j < n; j++)
			force[j] -= (gfloat) (self->snapped[i] * (1.0 - exp (-(gdouble) (j - from) / 6.0)));
	}
	pulse = lrg_sounding_plate_strike (plate, force, n, position, time);
	self->creaked = 0.0;
	self->creaked_with = 0.0;
	self->n_snapped = 0;
	return pulse;
}

void
lrg_fastened_repair (LrgFastened *self)
{
	g_return_if_fail (LRG_IS_FASTENED (self));
	lrg_fastened_set_layout (self, self->columns, self->rows, self->width, self->height);
	self->creaked = 0.0;
	self->n_snapped = 0;
	self->dried = self->wettest = 0.0;
	self->work = 0.0;
	forget_hold (self);
}

void
lrg_fastened_save_state (LrgFastened    *self,
                         LrgStateBuffer *buffer)
{
	guint i;

	g_return_if_fail (LRG_IS_FASTENED (self) && LRG_IS_STATE_BUFFER (buffer));
	lrg_state_buffer_write_uint32 (buffer, self->ones->len);
	lrg_state_buffer_write_uint64 (buffer, self->random);
	lrg_state_buffer_write_double (buffer, self->dried);
	lrg_state_buffer_write_double (buffer, self->wettest);
	lrg_state_buffer_write_double (buffer, self->work);
	for (i = 0; i < self->ones->len; i++)
	{
		const One *one = &g_array_index (self->ones, One, i);

		lrg_state_buffer_write_boolean (buffer, one->gone);
		lrg_state_buffer_write_double (buffer, one->slip);
		lrg_state_buffer_write_double (buffer, one->used);
		lrg_state_buffer_write_double (buffer, one->age);
		lrg_state_buffer_write_double (buffer, one->grip);
		lrg_state_buffer_write_double (buffer, one->load);
		lrg_state_buffer_write_double (buffer, one->turned[0]);
		lrg_state_buffer_write_double (buffer, one->turned[1]);
	}
}

gboolean
lrg_fastened_load_state (LrgFastened     *self,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	g_autoptr(GArray) ones = NULL;
	guint64           random;
	gdouble           past[3];
	guint             n;
	guint             i;

	g_return_val_if_fail (LRG_IS_FASTENED (self) && LRG_IS_STATE_BUFFER (buffer), FALSE);
	n = lrg_state_buffer_read_uint32 (buffer);
	random = lrg_state_buffer_read_uint64 (buffer);
	for (i = 0; i < 3; i++)
		past[i] = make_within (lrg_state_buffer_read_double (buffer), 0.0, 1e15);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n != self->ones->len)
	{
		g_set_error (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_INVALID, "a joint of %u parts was saved, this one has %u", n, self->ones->len);
		return FALSE;
	}
	ones = g_array_copy (self->ones);
	for (i = 0; i < n; i++)
	{
		One *one = &g_array_index (ones, One, i);

		one->gone = lrg_state_buffer_read_boolean (buffer);
		one->slip = make_within (lrg_state_buffer_read_double (buffer), 0.0, 100.0);
		one->used = make_within (lrg_state_buffer_read_double (buffer), 0.0, 1.0);
		one->age = make_within (lrg_state_buffer_read_double (buffer), 0.0, 1.0);
		one->grip = make_within (lrg_state_buffer_read_double (buffer), 0.0, 1.0);
		one->load = make_within (lrg_state_buffer_read_double (buffer), 0.0, 1e9);
		one->turned[0] = lrg_state_buffer_read_double (buffer);
		one->turned[1] = lrg_state_buffer_read_double (buffer);
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	g_array_unref (self->ones);
	self->ones = g_steal_pointer (&ones);
	self->random = random;
	self->dried = past[0];
	self->wettest = past[1];
	self->work = past[2];
	forget_hold (self);
	return TRUE;
}
