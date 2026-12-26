/* lrg-flight.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A top in a wind.  The air pushes on a bullet before its middle and wants to turn it
 * over, sin (yaw) as strongly as it is turned; its spin makes it go round its way instead
 * (precession) and nod while it does (nutation).  Whether that holds is one number, the
 * gyroscopic stability; Miller's rule gives it for a bullet of a known length and twist,
 * and from it follows here how strong the push of the air is.  Then it is mechanics.
 */

#include "config.h"

#include <string.h>

#include "lrg-flight-private.h"

/* below this much of a swing, and held by its spin, it is two circles that shrink */
#define SMALL     (0.12)
/* one thing at a time: steps of a tumbling flight between two things, at most */
#define MOST      (6000u)
#define GRAIN     (6.479891e-5)      /* kg */
#define INCH      (0.0254)           /* m */
#define USUAL     (853.44)           /* m/s, 2800 feet per second: Miller's */

G_DEFINE_BOXED_TYPE (LrgFlight, lrg_flight, lrg_flight_copy, lrg_flight_free)

LrgFlight *
lrg_flight_copy (const LrgFlight *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_flight_free (LrgFlight *self)
{
	g_free (self);
}

static LrgFlightMeeting *
meeting_copy (LrgFlightMeeting *self)
{
	return g_memdup2 (self, sizeof *self);
}

G_DEFINE_BOXED_TYPE (LrgFlightMeeting, lrg_flight_meeting, meeting_copy, g_free)

/* ==========================================================================
 * What it is
 * ========================================================================== */

void
_lrg_flight_inertia (const LrgLoad *load,
                     gdouble       *along,
                     gdouble       *across)
{
	*along = MAX (load->mass * load->diameter * load->diameter / 8.0, 1e-30);
	*across = MAX (load->mass * (load->length * load->length / 12.0 + load->diameter * load->diameter / 16.0), 1e-30);
}

gdouble
_lrg_flight_shown (const LrgLoad *load,
                   gdouble        yaw)
{
	/* the same as in LrgAnatomy: from the side a bullet is nine tenths of its box */
	const gdouble front = 0.25 * G_PI * load->diameter * load->diameter;
	const gdouble side = MAX (0.9 * load->length * load->diameter, front);
	const gdouble a = front * lrg_det_cos (yaw);
	const gdouble b = side * lrg_det_sin (yaw);

	return sqrt (a * a + b * b);
}

/* What turns it over: N m by the sine of its yaw, in air of 1 kg/m3 at @speed.  Miller's
 * rule is a stability for a spin; the push of the air is what makes it that. */
static gdouble
overturning (const LrgLoad       *load,
             gdouble              speed,
             const LrgBallistics *rules)
{
	const gdouble d = load->diameter / INCH;
	const gdouble l = load->length / load->diameter;
	gdouble       along;
	gdouble       across;
	gdouble       by_twist;       /* stability times the square of the twist in calibres */
	gdouble       spin;           /* times that twist */

	/* a ball has no nose */
	if (!(l > 1.1) || !(speed > 0.0))
		return 0.0;
	_lrg_flight_inertia (load, &along, &across);
	by_twist = _lrg_ballistics_k (rules, BALLISTICS_STABILITY) * (load->mass / GRAIN) / (d * d * d * l * (1.0 + l * l)) * lrg_det_cbrt (speed / USUAL);
	spin = 2.0 * G_PI * speed / load->diameter;
	return along * along * spin * spin / (4.0 * across * by_twist * LRG_FLIGHT_AIR);
}

gdouble
lrg_flight_get_yaw (const LrgFlight *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return lrg_det_acos (CLAMP (flight_dot (self->axis, self->way), -1.0, 1.0));
}

gdouble
lrg_flight_get_spin (const LrgFlight *self)
{
	gdouble along;
	gdouble across;

	g_return_val_if_fail (self != NULL, 0.0);
	_lrg_flight_inertia (&self->load, &along, &across);
	return flight_dot (self->momentum, self->axis) / along;
}

gdouble
lrg_flight_get_turning (const LrgFlight *self)
{
	gdouble along;
	gdouble across;
	gdouble spin;

	g_return_val_if_fail (self != NULL, 0.0);
	_lrg_flight_inertia (&self->load, &along, &across);
	spin = flight_dot (self->momentum, self->axis);
	return sqrt (MAX (flight_dot (self->momentum, self->momentum) - spin * spin, 0.0)) / across;
}

gdouble
lrg_flight_get_stability (const LrgFlight     *self,
                          gdouble              density,
                          const LrgBallistics *rules)
{
	gdouble along;
	gdouble across;
	gdouble spin;
	gdouble push;

	g_return_val_if_fail (self != NULL, 0.0);
	push = overturning (&self->load, self->load.speed, rules) * density;
	if (!(push > 0.0))
		return INFINITY;
	_lrg_flight_inertia (&self->load, &along, &across);
	spin = flight_dot (self->momentum, self->axis);
	return spin * spin / (4.0 * across * push);
}

gboolean
lrg_flight_is_tumbling (const LrgFlight     *self,
                        gdouble              density,
                        const LrgBallistics *rules)
{
	gdouble       along;
	gdouble       across;
	gdouble       spin;
	gdouble       swing;
	gdouble       yaw;
	gdouble       holds;

	g_return_val_if_fail (self != NULL, FALSE);
	yaw = lrg_flight_get_yaw (self);
	if (yaw > 0.25 * G_PI)
		return TRUE;
	_lrg_flight_inertia (&self->load, &along, &across);
	spin = fabs (flight_dot (self->momentum, self->axis));
	swing = lrg_flight_get_turning (self) * across;
	/* how far a top goes round that is pushed so: twice the angle of its cone */
	holds = lrg_flight_get_stability (self, density, rules);
	if (holds > 1.0)
		return isfinite (holds) && yaw + 2.0 * lrg_det_atan2 (swing, spin * sqrt (1.0 - 1.0 / holds)) > 0.25 * G_PI;
	return yaw > 0.1 || swing > spin;
}

gdouble
lrg_flight_get_shown (const LrgFlight *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return _lrg_flight_shown (&self->load, lrg_flight_get_yaw (self));
}

void
lrg_flight_make_load (const LrgFlight *self,
                      LrgLoad         *load)
{
	g_return_if_fail (self != NULL && load != NULL);
	*load = self->load;
	load->yaw = lrg_flight_get_yaw (self);
	memcpy (load->axis, self->axis, sizeof load->axis);
}

void
_lrg_flight_set_shape (LrgFlight *self,
                       gdouble    mass,
                       gdouble    diameter,
                       gdouble    length)
{
	gdouble along[2];
	gdouble across[2];
	gdouble spin;
	guint   k;

	_lrg_flight_inertia (&self->load, &along[0], &across[0]);
	self->load.mass = mass;
	self->load.diameter = MAX (diameter, 1e-6);
	self->load.length = MAX (length, 1e-6);
	_lrg_flight_inertia (&self->load, &along[1], &across[1]);
	/* what falls off takes its share along */
	spin = flight_dot (self->momentum, self->axis);
	for (k = 0; k < 3; k++)
		self->momentum[k] = (self->momentum[k] - spin * self->axis[k]) * across[1] / across[0] + spin * along[1] / along[0] * self->axis[k];
}

void
lrg_flight_init (LrgFlight           *self,
                 const LrgLoad       *load,
                 const gdouble       *way,
                 gdouble              twist,
                 gdouble              wear,
                 const LrgBallistics *rules,
                 guint64              seed)
{
	gdouble along;
	gdouble across;
	gdouble spin = 0.0;
	gdouble swing;
	gdouble holds;
	gdouble x[3];
	gdouble y[3];
	gdouble round;
	guint   k;

	g_return_if_fail (self != NULL && load != NULL && way != NULL);
	memset (self, 0, sizeof *self);
	self->load = *load;
	self->load.mass = failure_sane (load->mass, 1e-9, 1e9);
	self->load.diameter = failure_sane (load->diameter, 1e-6, 1e4);
	self->load.speed = failure_sane (load->speed, 0.0, 1e5);
	self->load.length = failure_sane (load->length, 0.0, 1e4);
	if (!(self->load.length > 0.0))
		self->load.length = self->load.mass / (1e4 * 0.25 * G_PI * self->load.diameter * self->load.diameter);
	memcpy (self->way, way, sizeof self->way);
	if (!flight_unit (self->way))
	{
		self->way[0] = self->way[1] = 0.0;
		self->way[2] = -1.0;
	}
	memcpy (self->axis, self->way, sizeof self->axis);
	self->luck = seed;
	wear = failure_sane (wear, 0.0, 1.0);
	_lrg_flight_inertia (&self->load, &along, &across);
	if (fabs (twist) > 1e-6 && isfinite (twist))
		spin = along * 2.0 * G_PI * self->load.speed / twist * (1.0 - wear);
	/* It is let go turning a little, any way: so fast that a stable one swings out by
	 * that much, and one that nothing holds has it for a beginning. */
	swing = _lrg_ballistics_k (rules, BALLISTICS_LAUNCH);
	swing = (swing + wear * (_lrg_ballistics_k (rules, BALLISTICS_WORN_LAUNCH) - swing)) * sqrt (-2.0 * lrg_det_log (MAX (1.0 - failure_unit (&self->luck), 1e-9))) / 1.2533;
	round = 2.0 * G_PI * failure_unit (&self->luck);
	flight_across (self->way, x, y);
	for (k = 0; k < 3; k++)
		self->momentum[k] = spin * self->axis[k];
	if (!(self->load.length > 1.1 * self->load.diameter))
		return;
	holds = lrg_flight_get_stability (self, LRG_FLIGHT_AIR, rules);
	{
		const gdouble push = overturning (&self->load, self->load.speed, rules) * LRG_FLIGHT_AIR;
		const gdouble turning = holds > 1.0 ? 0.5 * swing * fabs (spin) * sqrt (1.0 - 1.0 / holds) : swing * sqrt (push * across);

		for (k = 0; k < 3; k++)
			self->momentum[k] += turning * (lrg_det_cos (round) * x[k] + lrg_det_sin (round) * y[k]);
	}
}

/* ==========================================================================
 * Letting it fly
 * ========================================================================== */

/* Over @t seconds: turned freely, exactly, about its angular momentum, between two halves of
 * the push that wants to turn it over, @push N m by the sine of its yaw. */
static void
turn (LrgFlight *self,
      gdouble    push,
      gdouble    across,
      gdouble    t)
{
	gdouble by[3];
	guint   k;

	flight_cross (self->way, self->axis, by);
	for (k = 0; k < 3; k++)
		self->momentum[k] += 0.5 * t * push * by[k];
	{
		gdouble       round[3] = { self->momentum[0], self->momentum[1], self->momentum[2] };
		const gdouble whole = sqrt (flight_dot (round, round));

		if (flight_unit (round))
			flight_rotate (self->axis, round, fmod (whole / across * t, 2.0 * G_PI));
	}
	(void) flight_unit (self->axis);
	flight_cross (self->way, self->axis, by);
	for (k = 0; k < 3; k++)
		self->momentum[k] += 0.5 * t * push * by[k];
}

/* what is across its axis of its angular momentum goes down to @left of it */
static void
calm (LrgFlight *self,
      gdouble    left)
{
	const gdouble spin = flight_dot (self->momentum, self->axis);
	guint         k;

	for (k = 0; k < 3; k++)
		self->momentum[k] = spin * self->axis[k] + left * (self->momentum[k] - spin * self->axis[k]);
}

/* A small swing that the spin holds is z = K1 exp (i w1 t) + K2 exp (i w2 t) across the
 * way, with w = (P +- sqrt (P^2 - 4 M)) / 2, both shrinking.  FALSE when it is not small or
 * not held.  @square: of the sine of its yaw in the mean. */
static gboolean
swing (LrgFlight *self,
       gdouble    push,
       gdouble    across,
       gdouble    t,
       gdouble    left,
       gdouble   *square)
{
	const gdouble spin = flight_dot (self->momentum, self->axis);
	const gdouble p = spin / across;
	const gdouble root = p * p - 4.0 * push / across;
	gdouble       x[3];
	gdouble       y[3];
	gdouble       rate[3];
	gdouble       z[2];
	gdouble       v[2];
	gdouble       one[2];
	gdouble       two[2];
	gdouble       w1;
	gdouble       w2;
	gdouble       a;
	gdouble       b;
	guint         k;

	if (!(root > 1e-4 * p * p) || flight_dot (self->axis, self->way) < 0.9)
		return FALSE;
	flight_across (self->way, x, y);
	flight_cross (self->momentum, self->axis, rate);
	z[0] = flight_dot (self->axis, x);
	z[1] = flight_dot (self->axis, y);
	v[0] = flight_dot (rate, x) / across;
	v[1] = flight_dot (rate, y) / across;
	w1 = 0.5 * (p + sqrt (root));
	w2 = 0.5 * (p - sqrt (root));
	/* K2 = (v - i w1 z) / (i (w2 - w1)) */
	a = v[0] + w1 * z[1];
	b = v[1] - w1 * z[0];
	two[0] = b / (w2 - w1);
	two[1] = -a / (w2 - w1);
	one[0] = z[0] - two[0];
	one[1] = z[1] - two[1];
	a = one[0] * one[0] + one[1] * one[1];
	b = two[0] * two[0] + two[1] * two[1];
	if (sqrt (a) + sqrt (b) > SMALL)
		return FALSE;
	*square = (a + b) * 0.5 * (1.0 + left * left);
	{
		const gdouble c1 = lrg_det_cos (fmod (w1 * t, 2.0 * G_PI)) * left;
		const gdouble s1 = lrg_det_sin (fmod (w1 * t, 2.0 * G_PI)) * left;
		const gdouble c2 = lrg_det_cos (fmod (w2 * t, 2.0 * G_PI)) * left;
		const gdouble s2 = lrg_det_sin (fmod (w2 * t, 2.0 * G_PI)) * left;
		gdouble       k1[2];
		gdouble       k2[2];
		gdouble       turned[3];

		k1[0] = one[0] * c1 - one[1] * s1;
		k1[1] = one[1] * c1 + one[0] * s1;
		k2[0] = two[0] * c2 - two[1] * s2;
		k2[1] = two[1] * c2 + two[0] * s2;
		z[0] = k1[0] + k2[0];
		z[1] = k1[1] + k2[1];
		v[0] = -w1 * k1[1] - w2 * k2[1];
		v[1] = w1 * k1[0] + w2 * k2[0];
		a = sqrt (MAX (1.0 - z[0] * z[0] - z[1] * z[1], 0.0));
		for (k = 0; k < 3; k++)
		{
			self->axis[k] = a * self->way[k] + z[0] * x[k] + z[1] * y[k];
			rate[k] = v[0] * x[k] + v[1] * y[k];
		}
		(void) flight_unit (self->axis);
		b = flight_dot (rate, self->axis);
		for (k = 0; k < 3; k++)
			rate[k] -= b * self->axis[k];
		flight_cross (self->axis, rate, turned);
		for (k = 0; k < 3; k++)
			self->momentum[k] = across * turned[k] + spin * self->axis[k];
	}
	return TRUE;
}

/* how much more of the air it feels, turned so that the sine of its yaw has that square */
static gdouble
more_drag (const LrgLoad       *load,
           gdouble              square,
           const LrgBallistics *rules)
{
	const gdouble front = 0.25 * G_PI * load->diameter * load->diameter;
	const gdouble side = MAX (0.9 * load->length * load->diameter, front);

	if (!(load->length > 1.1 * load->diameter))
		return 1.0;
	return 1.0 + MAX (side / front * _lrg_ballistics_k (rules, BALLISTICS_SIDE_DRAG) - 1.0, 0.0) * square;
}

gdouble
lrg_flight_advance (LrgFlight           *self,
                    gdouble              length,
                    gdouble              reach,
                    gdouble              density,
                    const LrgBallistics *rules)
{
	gdouble along;
	gdouble across;
	gdouble damping;       /* 1/m */
	gdouble slows;         /* 1/m, nose first */
	gdouble time = 0.0;
	gdouble left;
	guint   steps = 0;

	g_return_val_if_fail (self != NULL, 0.0);
	left = failure_sane (length, 0.0, 1e7);
	density = failure_sane (density, 0.0, 1e5);
	slows = reach > 0.0 ? 1.0 / reach : 0.0;
	_lrg_flight_inertia (&self->load, &along, &across);
	damping = _lrg_ballistics_k (rules, BALLISTICS_DAMPING) * density * 0.25 * G_PI * self->load.diameter * self->load.diameter / (2.0 * self->load.mass);
	while (left > 0.0 && self->load.speed > 0.0)
	{
		const gdouble v = self->load.speed;
		const gdouble push = overturning (&self->load, v, rules) * density;
		/* the speed changes, and with it the push: not more than a twentieth at once */
		gdouble       step = slows > 0.0 ? MIN (left, 0.05 / slows) : left;
		gdouble       square = 0.0;
		gdouble       k;

		if (!(self->load.length > 1.1 * self->load.diameter))
			step = left;
		else if (!swing (self, push, across, step / v, lrg_det_exp (-damping * step), &square))
		{
			const gdouble rate = sqrt (flight_dot (self->momentum, self->momentum)) / across + sqrt (push / across);

			step = MIN (left, MAX (0.3 * v / MAX (rate, 1e-9), steps < MOST ? 0.0 : left));
			if (steps < MOST)
				step = MAX (step, left / (MOST - steps));
			turn (self, push, across, step / v);
			calm (self, lrg_det_exp (-2.0 * damping * step));
			square = 1.0 - CLAMP (flight_dot (self->axis, self->way) * flight_dot (self->axis, self->way), 0.0, 1.0);
			steps++;
		}
		k = slows * more_drag (&self->load, square, rules);
		if (k > 0.0)
		{
			const gdouble gone = lrg_det_exp (-k * step);

			time += (1.0 / gone - 1.0) / (k * v);
			self->load.speed = v * gone;
		}
		else
			time += step / v;
		left -= step;
	}
	return time;
}

/* ==========================================================================
 * Pushed about
 * ========================================================================== */

void
lrg_flight_push (LrgFlight     *self,
                 const gdouble *impulse,
                 const gdouble *arm)
{
	gdouble by[3];
	gdouble v[3];
	guint   k;

	g_return_if_fail (self != NULL && impulse != NULL && arm != NULL);
	flight_cross (arm, impulse, by);
	for (k = 0; k < 3; k++)
	{
		self->momentum[k] += by[k];
		v[k] = self->way[k] * self->load.speed + impulse[k] / self->load.mass;
	}
	self->load.speed = sqrt (flight_dot (v, v));
	if (flight_unit (v))
		memcpy (self->way, v, sizeof v);
}

/* its way turned towards @side, a unit vector across it; its speed stays */
static void
bend (LrgFlight     *self,
      const gdouble *side,
      gdouble        angle)
{
	guint k;

	angle = CLAMP (angle, -0.35, 0.35);
	for (k = 0; k < 3; k++)
		self->way[k] = self->way[k] * lrg_det_cos (angle) + side[k] * lrg_det_sin (angle);
	(void) flight_unit (self->way);
}

/* The engine's own law. */
static void
push_aside (LrgFlight              *self,
            const LrgFlightMeeting *meeting,
            const LrgBallistics    *rules)
{
	const gdouble factor = _lrg_ballistics_factor (rules);
	const gdouble lost = self->load.mass * MAX (meeting->speed_in - meeting->speed_out, 0.0);
	const gdouble lift = _lrg_ballistics_k (rules, BALLISTICS_LIFT);
	const gdouble side = MAX (0.9 * self->load.length * self->load.diameter, 0.25 * G_PI * self->load.diameter * self->load.diameter);
	gdouble       along;
	gdouble       across;
	gdouble       left = MAX (meeting->path, 0.0);
	gdouble       x[3];
	gdouble       y[3];
	guint         k;
	guint         half;

	_lrg_flight_inertia (&self->load, &along, &across);
	/* One push as it goes in, one as it comes out: any way, by chance, and towards the
	 * normal from a slanted face, which its nose meets on one side first. */
	for (half = 0; half < 2; half++)
	{
		const gdouble into = -flight_dot (self->way, meeting->normal);
		const gdouble chance = 0.7071 * factor * _lrg_ballistics_k (rules, BALLISTICS_SCATTER) * lost;
		const gdouble slant = 0.5 * factor * _lrg_ballistics_k (rules, BALLISTICS_SLANT) * lost
		                      * MIN (sqrt (MAX (1.0 - into * into, 0.0)) / MAX (into, 0.05) * MIN (self->load.diameter / MAX (meeting->path, 1e-9), 1.0), 1.0);
		const gdouble a = 0.8 * chance * flight_gauss (&self->luck);
		const gdouble b = 0.8 * chance * flight_gauss (&self->luck);
		gdouble       push[3];
		gdouble       arm[3];
		gdouble       turned[3];
		gdouble       size;

		flight_across (self->way, x, y);
		for (k = 0; k < 3; k++)
		{
			gdouble towards = -(meeting->normal[k] + into * self->way[k]);

			push[k] = a * x[k] + b * y[k] + slant * towards;
			arm[k] = _lrg_ballistics_k (rules, BALLISTICS_PUSH_ARM) * self->load.length * self->axis[k];
		}
		flight_cross (arm, push, turned);
		for (k = 0; k < 3; k++)
			self->momentum[k] += turned[k];
		size = sqrt (flight_dot (push, push));
		if (flight_unit (push))
			bend (self, push, size / (self->load.mass * MAX (0.5 * (meeting->speed_in + meeting->speed_out), 1.0)));
		if (half == 0 && self->load.length > 1.1 * self->load.diameter)
		{
			/* what is dense turns it over as air does */
			const gdouble whole = left;
			guint         i = 0;

			while (left > 0.0 && i++ < 1000u)
			{
				const gdouble v = MAX (meeting->speed_out + (meeting->speed_in - meeting->speed_out) * left / whole, 1.0);
				const gdouble push_by = factor * _lrg_ballistics_k (rules, BALLISTICS_OVERTURN) * meeting->density * overturning (&self->load, v, rules);
				const gdouble rate = sqrt (flight_dot (self->momentum, self->momentum)) / across + sqrt (push_by / across);
				const gdouble step = MAX (MIN (left, 0.2 * v / MAX (rate, 1e-9)), whole / 900.0);
				const gdouble c = flight_dot (self->axis, self->way);
				gdouble       aside[3];
				gdouble       s;

				for (k = 0; k < 3; k++)
					aside[k] = self->axis[k] - c * self->way[k];
				s = sqrt (flight_dot (aside, aside));
				if (flight_unit (aside))
					bend (self, aside, factor * lift * meeting->density * side / (2.0 * self->load.mass) * s * c * step);
				turn (self, push_by, across, step / v);
				left -= step;
			}
		}
	}
}

void
_lrg_flight_leave_tissue (LrgFlight           *self,
                          gdouble              yaw_out,
                          gdouble              depth,
                          gdouble              density,
                          const LrgBallistics *rules)
{
	const gdouble yaw = CLAMP (lrg_flight_get_yaw (self), 1e-4, 3.13);
	const gdouble side = 0.9 * self->load.length * self->load.diameter;
	const gdouble spin = flight_dot (self->momentum, self->axis);
	gdouble       by;
	gdouble       aside[3];
	gdouble       round[3];
	gdouble       along;
	gdouble       across;
	guint         k;

	yaw_out = CLAMP (yaw_out, 1e-4, 3.13);
	for (k = 0; k < 3; k++)
		aside[k] = self->axis[k] - flight_dot (self->axis, self->way) * self->way[k];
	if (!flight_unit (aside))
	{
		gdouble       y[3];
		const gdouble any = 2.0 * G_PI * failure_unit (&self->luck);

		flight_across (self->way, aside, y);
		for (k = 0; k < 3; k++)
			aside[k] = aside[k] * lrg_det_cos (any) + y[k] * lrg_det_sin (any);
	}
	/* there tan (yaw / 2) grows with e^(by s), so that what pushes it aside, sin cos, adds up
	 * to the change of its sine by @by */
	by = lrg_det_log (lrg_det_sin (0.5 * yaw_out) * lrg_det_cos (0.5 * yaw) / (lrg_det_cos (0.5 * yaw_out) * lrg_det_sin (0.5 * yaw))) / MAX (depth, 1e-6);
	flight_cross (self->way, aside, round);
	for (k = 0; k < 3; k++)
		self->axis[k] = lrg_det_cos (yaw_out) * self->way[k] + lrg_det_sin (yaw_out) * aside[k];
	_lrg_flight_inertia (&self->load, &along, &across);
	for (k = 0; k < 3; k++)
		self->momentum[k] = spin * self->axis[k] + across * by * lrg_det_sin (yaw_out) * self->load.speed * round[k];
	if (fabs (by) > 1e-6)
		bend (self, aside, _lrg_ballistics_factor (rules) * _lrg_ballistics_k (rules, BALLISTICS_LIFT) * density * side / (2.0 * self->load.mass)
		                   * (lrg_det_sin (yaw_out) - lrg_det_sin (yaw)) / by);
}

/* ==========================================================================
 * Laws of what is gone through
 * ========================================================================== */

static BallisticsLaws disturbances;

void
lrg_flight_disturb (LrgFlight              *self,
                    const LrgFlightMeeting *meeting,
                    const LrgBallistics    *rules)
{
	g_autoptr(GPtrArray) laws = NULL;
	guint                i;

	g_return_if_fail (self != NULL && meeting != NULL);
	laws = _lrg_ballistics_laws_ref (&disturbances);
	for (i = laws != NULL ? laws->len : 0; i > 0; i--)
	{
		const BallisticsLaw *law = g_ptr_array_index (laws, i - 1u);

		if (((LrgFlightDisturbance) law->func) (self, meeting, rules, law->user_data))
			break;
	}
	if (i == 0)
		push_aside (self, meeting, rules);
	self->load.speed = MIN (failure_sane (meeting->speed_out, 0.0, 1e5), MAX (meeting->speed_in, 0.0));
	if (!flight_unit (self->way) || !flight_unit (self->axis) || !isfinite (flight_dot (self->momentum, self->momentum)))
	{
		/* a law of somebody's own that went wrong */
		self->way[0] = self->way[1] = self->axis[0] = self->axis[1] = 0.0;
		self->way[2] = self->axis[2] = -1.0;
		memset (self->momentum, 0, sizeof self->momentum);
	}
}

void
lrg_flight_register_disturbance (const gchar          *name,
                                 LrgFlightDisturbance  func,
                                 gpointer              user_data,
                                 GDestroyNotify        destroy)
{
	g_return_if_fail (name != NULL && *name != '\0' && func != NULL);
	(void) _lrg_ballistics_laws_put (&disturbances, name, (GCallback) func, user_data, destroy);
}

gboolean
lrg_flight_unregister_disturbance (const gchar *name)
{
	g_return_val_if_fail (name != NULL, FALSE);
	return _lrg_ballistics_laws_put (&disturbances, name, NULL, NULL, NULL);
}

gchar **
lrg_flight_list_disturbances (void)
{
	return _lrg_ballistics_laws_list (&disturbances, "pushed-aside");
}
