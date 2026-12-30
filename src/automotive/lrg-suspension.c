/* lrg-suspension.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSuspension: what is between a body and the two wheels of one axle.
 *
 * Both kinds are one pair of equations for the heights of the two wheels.  Each has its
 * mass; a solid axle, which has an inertia about its middle, couples them through the
 * mass, and its springs sit further in than its wheels (find_seat()).  Springs, dampers
 * and stops are stiff against the mass of a wheel, so their forces are those at the end
 * of the step: Newton's way on two unknowns, whose forces only ever grow with height and
 * speed.  The push of the ground is given and stays as it is for the step.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-suspension.h"
#include "lrg-vehicle-setup-private.h"
#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"

#define STATE_VERSION 1u

/* Air that is pressed and has no time to give off its heat: 1.4; slowly: 1.  Between
 * them, as handbooks of commercial vehicles take it. */
#define BELLOWS 1.3

/* m that leaves give before they slip on each other; a guess */
#define LEAF_GIVES 0.002

/* s: a stop of rubber gives back about half of what it takes up; a guess */
#define STOP_LOSES 0.01

/* rounds of Newton's way; two are enough unless a corner of a law is passed */
#define ROUNDS 12

struct _LrgSuspension
{
	GObject           parent_instance;
	LrgSuspensionSpec spec;
	gdouble           height[2];  /* m above the place at rest, seen from the body */
	gdouble           speed[2];   /* m/s up, seen from the world */
	gdouble           rub[2];     /* N that the leaves hold with */
};

static void lrg_suspension_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSuspension, lrg_suspension, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_suspension_stateful_init))

G_DEFINE_QUARK (lrg-suspension-error-quark, lrg_suspension_error)

GType
lrg_suspension_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUSPENSION_KIND_INDEPENDENT, "LRG_SUSPENSION_KIND_INDEPENDENT", "independent" },
			{ LRG_SUSPENSION_KIND_SOLID, "LRG_SUSPENSION_KIND_SOLID", "solid" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSuspensionKind", values));
	}
	return type;
}

GType
lrg_suspension_spring_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUSPENSION_SPRING_COIL, "LRG_SUSPENSION_SPRING_COIL", "coil" },
			{ LRG_SUSPENSION_SPRING_LEAF, "LRG_SUSPENSION_SPRING_LEAF", "leaf" },
			{ LRG_SUSPENSION_SPRING_TORSION, "LRG_SUSPENSION_SPRING_TORSION", "torsion" },
			{ LRG_SUSPENSION_SPRING_AIR, "LRG_SUSPENSION_SPRING_AIR", "air" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSuspensionSpring", values));
	}
	return type;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

gboolean
lrg_suspension_spec_init (LrgSuspensionSpec *spec,
                          LrgSuspensionKind  kind,
                          gdouble            load,
                          gdouble            hertz)
{
	const gboolean solid = kind == LRG_SUSPENSION_KIND_SOLID;
	const gdouble  mass = load / 9.80665;
	const gdouble  swing = 2.0 * G_PI * hertz;

	g_return_val_if_fail (spec != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	if (!(load > 0.0 && load <= 1e7 && hertz >= 0.2 && hertz <= 20.0))
		return FALSE;
	spec->kind = kind;
	spec->spring = LRG_SUSPENSION_SPRING_COIL;
	spec->track = solid ? 1.8 : 1.5;
	spec->load = load;
	spec->rate = mass * swing * swing;
	/* shares of the damping at which nothing swings any more, 2 m w */
	spec->bump = 0.25 * 2.0 * mass * swing;
	spec->rebound = 0.42 * 2.0 * mass * swing;
	spec->knee = 0.15;
	spec->above = 0.5;
	spec->travel_up = 0.09;
	spec->travel_down = 0.09;
	spec->anti_roll = 0.3 * spec->rate;
	spec->wheel_mass = (solid ? 0.16 : 0.11) * mass;
	spec->camber_gain = solid ? 0.0 : -0.25;
	return TRUE;
}

static gboolean
is_between (gdouble value,
            gdouble least,
            gdouble most)
{
	return value >= least && value <= most;
}

/* NULL, or the name of the number that cannot be */
static const gchar *
find_wrong (const LrgSuspensionSpec *spec)
{
	if ((guint) spec->kind > LRG_SUSPENSION_KIND_SOLID)
		return "kind";
	if ((guint) spec->spring > LRG_SUSPENSION_SPRING_AIR)
		return "spring";
	if (!is_between (spec->track, 0.05, 20.0))
		return "track";
	if (!is_between (spec->spring_base, 0.0, 20.0))
		return "spring_base";
	if (!is_between (spec->rate, 1.0, 1e9))
		return "rate";
	if (!is_between (spec->progression, 0.0, 1000.0))
		return "progression";
	if (!is_between (spec->load, spec->spring == LRG_SUSPENSION_SPRING_AIR ? 1.0 : 0.0, 1e8))
		return "load";
	if (!is_between (spec->friction, 0.0, 1e8))
		return "friction";
	if (!is_between (spec->bump, 0.0, 1e8))
		return "bump";
	if (!is_between (spec->rebound, 0.0, 1e8))
		return "rebound";
	if (!is_between (spec->knee, 0.0, 100.0))
		return "knee";
	if (!is_between (spec->above, 0.0, 1.0))
		return "above";
	if (!is_between (spec->travel_up, 0.001, 10.0))
		return "travel_up";
	if (!is_between (spec->travel_down, 0.001, 10.0))
		return "travel_down";
	if (!is_between (spec->stop_rate, 0.0, 1e10))
		return "stop_rate";
	if (!is_between (spec->anti_roll, 0.0, 1e9))
		return "anti_roll";
	if (!is_between (spec->wheel_mass, 0.01, 1e6))
		return "wheel_mass";
	if (!is_between (spec->roll_inertia, 0.0, 1e8))
		return "roll_inertia";
	if (!is_between (spec->camber, -1.0, 1.0))
		return "camber";
	if (!is_between (spec->camber_gain, -10.0, 10.0))
		return "camber_gain";
	if (!is_between (spec->toe, -1.0, 1.0))
		return "toe";
	if (!is_between (spec->toe_gain, -10.0, 10.0))
		return "toe_gain";
	return NULL;
}

gboolean
lrg_suspension_spec_check (const LrgSuspensionSpec  *spec,
                           GError                  **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_SUSPENSION_ERROR, LRG_SUSPENSION_ERROR_VALUE, "There is no suspension with such a \"%s\"", wrong);
	return FALSE;
}

/* ==========================================================================
 * Laws: each gives a force that presses the wheel down, and how it grows
 * ========================================================================== */

static gdouble
find_spring (const LrgSuspensionSpec *spec,
             gdouble                  height,
             gdouble                 *slope)
{
	gdouble force;

	if (spec->spring == LRG_SUSPENSION_SPRING_AIR)
	{
		/* a column of air as high as gives it its rate at rest; never pressed to nothing */
		const gdouble column = BELLOWS * spec->load / spec->rate;
		const gdouble left = MAX (column - height, 0.05 * column);

		force = spec->load * lrg_det_pow (column / left, BELLOWS);
		*slope = BELLOWS * force / left;
		return force;
	}
	*slope = spec->rate;
	force = spec->load + spec->rate * height;
	if (height > 0.0)
	{
		force += 0.5 * spec->rate * spec->progression * height * height;
		*slope += spec->rate * spec->progression * height;
	}
	/* a coil only stands in its seat */
	if (force < 0.0 && spec->spring == LRG_SUSPENSION_SPRING_COIL)
	{
		*slope = 0.0;
		return 0.0;
	}
	return force;
}

static gdouble
find_damper (const LrgSuspensionSpec *spec,
             gdouble                  speed,
             gdouble                 *slope)
{
	const gdouble rate = speed > 0.0 ? spec->bump : spec->rebound;
	const gdouble fast = fabs (speed);
	gdouble       force = rate * fast;

	*slope = rate;
	if (spec->knee > 0.0 && fast > spec->knee)
	{
		*slope = rate * spec->above;
		force = rate * (spec->knee + spec->above * (fast - spec->knee));
	}
	return speed > 0.0 ? force : -force;
}

/* A stop holds and never pulls.  @by_height and @by_speed: how its force grows. */
static gdouble
find_stop (const LrgSuspensionSpec *spec,
           gdouble                  height,
           gdouble                  speed,
           gdouble                 *by_height,
           gdouble                 *by_speed)
{
	const gdouble rate = spec->stop_rate > 0.0 ? spec->stop_rate : 10.0 * spec->rate;
	gdouble       force = 0.0;

	*by_height = *by_speed = 0.0;
	if (height > spec->travel_up)
		force = MAX (rate * (height - spec->travel_up + STOP_LOSES * speed), 0.0);
	else if (height < -spec->travel_down)
		force = MIN (rate * (height + spec->travel_down + STOP_LOSES * speed), 0.0);
	if (force != 0.0)
	{
		*by_height = rate;
		*by_speed = rate * STOP_LOSES;
	}
	return force;
}

gdouble
lrg_suspension_get_force (LrgSuspension *self,
                          gdouble        height)
{
	gdouble slope, by_speed;

	g_return_val_if_fail (LRG_IS_SUSPENSION (self), 0.0);

	if (!isfinite (height))
		return 0.0;
	height = CLAMP (height, -100.0, 100.0);
	return find_spring (&self->spec, height, &slope) + find_stop (&self->spec, height, 0.0, &slope, &by_speed);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_suspension_class_init (LrgSuspensionClass *klass)
{
}

static void
lrg_suspension_init (LrgSuspension *self)
{
}

LrgSuspension *
lrg_suspension_new (const LrgSuspensionSpec  *spec,
                    GError                  **error)
{
	LrgSuspension *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_suspension_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_SUSPENSION, NULL);
	self->spec = *spec;
	return self;
}

void
lrg_suspension_get_spec (LrgSuspension     *self,
                         LrgSuspensionSpec *out)
{
	g_return_if_fail (LRG_IS_SUSPENSION (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

gboolean
lrg_suspension_set_spec (LrgSuspension            *self,
                         const LrgSuspensionSpec  *spec,
                         GError                  **error)
{
	guint i;

	g_return_val_if_fail (LRG_IS_SUSPENSION (self), FALSE);
	g_return_val_if_fail (spec != NULL, FALSE);

	if (!lrg_suspension_spec_check (spec, error))
		return FALSE;
	self->spec = *spec;
	for (i = 0; i < 2; i++)
		self->rub[i] = CLAMP (self->rub[i], -spec->friction, spec->friction);
	return TRUE;
}

/* what is asked for by numbers that are none, or by a slip of a caller */
static gdouble
tame (gdouble value,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, -most, most) : 0.0;
}

void
lrg_suspension_place (LrgSuspension *self,
                      gdouble        left,
                      gdouble        right,
                      gdouble        speed)
{
	guint i;

	g_return_if_fail (LRG_IS_SUSPENSION (self));

	self->height[0] = tame (left, 10.0);
	self->height[1] = tame (right, 10.0);
	for (i = 0; i < 2; i++)
	{
		self->speed[i] = tame (speed, 1000.0);
		self->rub[i] = 0.0;
	}
}

/* ==========================================================================
 * Step
 * ========================================================================== */

/* How much of its own wheel's height a spring feels; the rest is the other wheel's.  The
 * springs of a solid axle stand nearer to each other than its wheels. */
static gdouble
find_seat (const LrgSuspensionSpec *spec)
{
	if (spec->kind != LRG_SUSPENSION_KIND_SOLID)
		return 1.0;
	return 0.5 + 0.5 * (spec->spring_base > 0.0 ? spec->spring_base / spec->track : 0.7);
}

void
lrg_suspension_step (LrgSuspension            *self,
                     const LrgSuspensionInput *in,
                     gdouble                   seconds,
                     LrgSuspensionOutput      *out)
{
	const LrgSuspensionSpec *spec;
	gdouble                  body[2], ground[2], mate[2] = { 0.0, 0.0 }, next[2], height[2], pressed[2] = { 0.0, 0.0 };
	gdouble                  own, other, seat, cross, share, sticks, twist, heat = 0.0;
	gboolean                 stopped[2] = { FALSE, FALSE };
	guint                    i, round;

	g_return_if_fail (LRG_IS_SUSPENSION (self));
	g_return_if_fail (in != NULL);
	g_return_if_fail (out != NULL);

	spec = &self->spec;
	seconds = isfinite (seconds) ? CLAMP (seconds, 0.0, 0.1) : 0.0;
	seat = find_seat (spec);
	cross = 1.0 - seat;
	share = in->paired ? 0.5 : 1.0;
	sticks = spec->friction / LEAF_GIVES;

	/* the mass: of two wheels by themselves, or of a beam with an inertia */
	own = spec->wheel_mass;
	other = 0.0;
	if (spec->kind == LRG_SUSPENSION_KIND_SOLID && spec->roll_inertia > 0.0)
	{
		const gdouble turns = spec->roll_inertia / (spec->track * spec->track);

		own = 0.5 * spec->wheel_mass + turns;
		other = 0.5 * spec->wheel_mass - turns;
	}
	twist = spec->kind == LRG_SUSPENSION_KIND_SOLID ? tame (in->twist, 1e9) / spec->track : 0.0;
	for (i = 0; i < 2; i++)
	{
		body[i] = tame (in->body_speed[i], 1000.0);
		ground[i] = tame (in->push[i], 1e9) - spec->wheel_mass * tame (in->gravity, 1000.0) + (i == 0 ? -twist : twist);
		if (in->paired)
			mate[i] = tame (in->mate[i], 10.0);
		next[i] = self->speed[i];
	}

	/* the speeds at which mass, ground and springs agree at the end of the step */
	for (round = 0; round < ROUNDS; round++)
	{
		gdouble miss[2], slope[2], bar, by_bar, a, b, c, d, det, change[2];

		for (i = 0; i < 2; i++)
			height[i] = self->height[i] + seconds * (next[i] - body[i]);
		heat = 0.0;
		for (i = 0; i < 2; i++)
		{
			const guint   j = 1 - i;
			const gdouble speed = seat * (next[i] - body[i]) + cross * (next[j] - body[j]);
			const gdouble at = seat * height[i] + cross * height[j];
			const gdouble felt = in->paired ? 0.5 * (at + seat * mate[i] + cross * mate[j]) : at;
			gdouble       by_spring, by_damper, by_height, by_speed, spring, damper, stop, rub, by_rub = 0.0;

			spring = find_spring (spec, felt, &by_spring);
			damper = find_damper (spec, speed, &by_damper);
			stop = find_stop (spec, at, speed, &by_height, &by_speed);
			rub = self->rub[i] + sticks * speed * seconds;
			if (fabs (rub) < spec->friction)
				by_rub = sticks * seconds;
			else
			{
				rub = CLAMP (rub, -spec->friction, spec->friction);
				heat += rub * speed;
			}
			heat += damper * speed;
			stopped[i] = stop != 0.0;
			pressed[i] = spring + damper + stop + rub;
			/* by a change of speed at the spring */
			slope[i] = seconds * (share * by_spring + by_height) + by_damper + by_speed + by_rub;
		}

		/* back to the wheels: the same sum and the same moment */
		bar = spec->anti_roll * (height[0] - height[1]);
		by_bar = seconds * spec->anti_roll;
		{
			const gdouble left = seat * pressed[0] + cross * pressed[1] + bar;
			const gdouble right = cross * pressed[0] + seat * pressed[1] - bar;

			miss[0] = seconds * (ground[0] - left) - own * (next[0] - self->speed[0]) - other * (next[1] - self->speed[1]);
			miss[1] = seconds * (ground[1] - right) - own * (next[1] - self->speed[1]) - other * (next[0] - self->speed[0]);
			pressed[0] = left;
			pressed[1] = right;
		}
		a = own + seconds * (seat * seat * slope[0] + cross * cross * slope[1] + by_bar);
		d = own + seconds * (cross * cross * slope[0] + seat * seat * slope[1] + by_bar);
		b = c = other + seconds * (seat * cross * (slope[0] + slope[1]) - by_bar);
		det = a * d - b * c;
		if (!(det > 0.0) || fabs (miss[0]) + fabs (miss[1]) <= 1e-12 * (fabs (ground[0]) + fabs (ground[1]) + 1.0))
			break;
		change[0] = (d * miss[0] - b * miss[1]) / det;
		change[1] = (a * miss[1] - c * miss[0]) / det;
		if (round + 1 == ROUNDS)
			break;
		/* between two corners it could go to and fro for ever: go half of it then */
		next[0] += round < 6 ? change[0] : 0.5 * change[0];
		next[1] += round < 6 ? change[1] : 0.5 * change[1];
	}

	for (i = 0; i < 2; i++)
	{
		const guint   j = 1 - i;
		const gdouble speed = seat * (next[i] - body[i]) + cross * (next[j] - body[j]);

		self->rub[i] = CLAMP (self->rub[i] + sticks * speed * seconds, -spec->friction, spec->friction);
	}
	for (i = 0; i < 2; i++)
	{
		self->height[i] = height[i] = CLAMP (self->height[i] + seconds * (next[i] - body[i]), -10.0, 10.0);
		self->speed[i] = CLAMP (next[i], -1e4, 1e4);
	}
	for (i = 0; i < 2; i++)
	{
		/* a beam leans as a whole: when its left end is up, the top of the left wheel goes to the middle */
		const gdouble leans = spec->kind == LRG_SUSPENSION_KIND_SOLID ? lrg_det_atan ((height[i] - height[1 - i]) / spec->track) : 0.0;

		out->force[i] = pressed[i];
		out->height[i] = height[i];
		out->speed[i] = self->speed[i] - body[i];
		out->camber[i] = spec->camber + spec->camber_gain * height[i] - leans;
		out->toe[i] = spec->toe + spec->toe_gain * height[i];
		out->stopped[i] = stopped[i];
	}
	out->heat = heat;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_suspension_get_state_id (LrgSimStateful *stateful)
{
	return "suspension";
}

/* every number of @spec, in one order for writing and reading */
static guint
list_numbers (LrgSuspensionSpec *spec,
              gdouble          **out)
{
	guint n = 0;

	out[n++] = &spec->track;
	out[n++] = &spec->spring_base;
	out[n++] = &spec->rate;
	out[n++] = &spec->progression;
	out[n++] = &spec->load;
	out[n++] = &spec->friction;
	out[n++] = &spec->bump;
	out[n++] = &spec->rebound;
	out[n++] = &spec->knee;
	out[n++] = &spec->above;
	out[n++] = &spec->travel_up;
	out[n++] = &spec->travel_down;
	out[n++] = &spec->stop_rate;
	out[n++] = &spec->anti_roll;
	out[n++] = &spec->wheel_mass;
	out[n++] = &spec->roll_inertia;
	out[n++] = &spec->camber;
	out[n++] = &spec->camber_gain;
	out[n++] = &spec->toe;
	out[n++] = &spec->toe_gain;
	return n;
}

#define NUMBERS 20

static void
lrg_suspension_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	LrgSuspension *self = LRG_SUSPENSION (stateful);
	gdouble       *numbers[NUMBERS];
	const guint    n = list_numbers (&self->spec, numbers);
	guint          i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.kind);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.spring);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	for (i = 0; i < 2; i++)
	{
		lrg_state_buffer_write_double (buffer, self->height[i]);
		lrg_state_buffer_write_double (buffer, self->speed[i]);
		lrg_state_buffer_write_double (buffer, self->rub[i]);
	}
}

static gboolean
lrg_suspension_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	LrgSuspension    *self = LRG_SUSPENSION (stateful);
	const guint32     version = lrg_state_buffer_read_uint32 (buffer);
	LrgSuspensionSpec spec;
	gdouble          *numbers[NUMBERS];
	gdouble           height[2], speed[2], rub[2];
	gboolean          sane;
	guint             i, n;

	memset (&spec, 0, sizeof spec);
	spec.kind = (LrgSuspensionKind) lrg_state_buffer_read_uint8 (buffer);
	spec.spring = (LrgSuspensionSpring) lrg_state_buffer_read_uint8 (buffer);
	n = list_numbers (&spec, numbers);
	for (i = 0; i < n; i++)
		*numbers[i] = lrg_state_buffer_read_double (buffer);
	for (i = 0; i < 2; i++)
	{
		height[i] = lrg_state_buffer_read_double (buffer);
		speed[i] = lrg_state_buffer_read_double (buffer);
		rub[i] = lrg_state_buffer_read_double (buffer);
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION && find_wrong (&spec) == NULL;
	for (i = 0; i < 2; i++)
		sane = sane && fabs (height[i]) <= 10.0 && fabs (speed[i]) <= 1e4 && fabs (rub[i]) <= spec.friction;
	if (!sane)
	{
		g_set_error (error, LRG_SUSPENSION_ERROR, LRG_SUSPENSION_ERROR_STATE, "The state of a suspension is damaged, or of version %u and not %u",
		             version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	memcpy (self->height, height, sizeof height);
	memcpy (self->speed, speed, sizeof speed);
	memcpy (self->rub, rub, sizeof rub);
	return TRUE;
}

static void
lrg_suspension_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_suspension_get_state_id;
	iface->save_state = lrg_suspension_save_state;
	iface->load_state = lrg_suspension_load_state;
}

/* ==========================================================================
 * Another setup
 * ========================================================================== */

void
_lrg_suspension_take_over (LrgSuspension *self,
                           LrgSuspension *was)
{
	guint i;

	memcpy (self->height, was->height, sizeof self->height);
	memcpy (self->speed, was->speed, sizeof self->speed);
	for (i = 0; i < 2; i++)
		self->rub[i] = CLAMP (was->rub[i], -self->spec.friction, self->spec.friction);
}
