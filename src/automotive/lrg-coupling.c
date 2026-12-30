/* lrg-coupling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A coupling: a point that both bodies share, which is a joint of the world, and three
 * angles that end somewhere.
 *
 * The angles are those of the thing itself.  The pin of the trailer stands on its up axis:
 * it turns about that (yaw).  The plate of a tractor nods about the axis across it (pitch).
 * So the pin may leave the vertical of the vehicle ahead only by nodding, but for some
 * play (roll).  This way a tractor can nod under a trailer that stands across it, which
 * three angles that are taken one after the other do not allow.
 *
 * Each end is a stiff spring with much damping, by backward Euler, so that nothing jumps
 * when a jack-knifing trailer gets there.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-joint-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-coupling.h"
#include "lrg-tow-gear-private.h"

#define STATE_VERSION 1u
#define GRAVITY 9.80665
/* m/s at which the rest of the gap closes */
#define CLOSES 0.15
/* m/s below which an overrun brake is off: standing, the vehicle ahead holds both.  A guess */
#define BACKS 0.2
/* s: a blow that is over sooner bends the frames of the two and tears nothing.  Rigid bodies
 * know no such frames and put all of a blow into one step.  A guess */
#define TEARS (0.05)
/* rad that the end of an angle gives when the moment is there at which it breaks: a guess */
#define GIVES 0.03

/* ==== the ends of the angles ==== */

#define LRG_TYPE_COUPLING_ENDS (lrg_coupling_ends_get_type ())
G_DECLARE_FINAL_TYPE (LrgCouplingEnds, lrg_coupling_ends, LRG, COUPLING_ENDS, LrgPhysicsConstraint)

struct _LrgCouplingEnds
{
	LrgPhysicsConstraint parent_instance;
	gdouble              most[3];         /* rad: yaw, pitch, roll */
	gdouble              moment;
	gdouble              angles[3];
	gdouble              turned[3];       /* N m s, what each gave in the last step */
	gdouble              strain;          /* s that it has been at its moment */
	gboolean             too_much;
	/* of this step */
	gfloat               axis[3][3];
	gdouble              sign[3];         /* which end it is at, 0: at none */
	gdouble              mass[3], soft[3], bias[3];
};

G_DEFINE_FINAL_TYPE (LrgCouplingEnds, lrg_coupling_ends, LRG_TYPE_PHYSICS_CONSTRAINT)

static gdouble
dot (const gfloat *a,
     const gfloat *b)
{
	return (gdouble) a[0] * (gdouble) b[0] + (gdouble) a[1] * (gdouble) b[1] + (gdouble) a[2] * (gdouble) b[2];
}

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* The angles of @b beside @a, and the axes that they are about. */
static void
find_angles (const LrgSolverBody *a,
             const LrgSolverBody *b,
             gdouble             *angles,
             gfloat               axis[3][3])
{
	static const gfloat x[3] = { 1.0f, 0.0f, 0.0f }, y[3] = { 0.0f, 1.0f, 0.0f }, z[3] = { 0.0f, 0.0f, 1.0f };
	gfloat              ahead[3], up[3], across[3], ahead_b[3], up_b[3], across_b[3];
	gdouble             size;
	guint               k;

	lrg_solver_body_rotate_to_world (a, x, ahead);
	lrg_solver_body_rotate_to_world (a, y, up);
	lrg_solver_body_rotate_to_world (a, z, across);
	lrg_solver_body_rotate_to_world (b, x, ahead_b);
	lrg_solver_body_rotate_to_world (b, y, up_b);
	lrg_solver_body_rotate_to_world (b, z, across_b);
	/* about the pin; ahead and across of the vehicle ahead, seen in the plane of the trailer */
	angles[0] = lrg_det_atan2 (dot (ahead, across_b), dot (across, across_b));
	angles[1] = lrg_det_atan2 (-dot (up_b, ahead), dot (up_b, up));
	angles[2] = lrg_det_asin (CLAMP (dot (up_b, across), -1.0, 1.0));
	memcpy (axis[0], up_b, sizeof up_b);
	memcpy (axis[1], across, sizeof across);
	/* up_b leaves the plane that it may nod in by turning about this */
	cross (across, up_b, axis[2]);
	size = sqrt (dot (axis[2], axis[2]));
	for (k = 0; k < 3; k++)
		axis[2][k] = size > 1e-3 ? (gfloat) ((gdouble) axis[2][k] / size) : ahead[k];
	for (k = 0; k < 3; k++)
		axis[2][k] = -axis[2][k];
}

static void
twist (LrgCouplingEnds *self,
       guint            i,
       LrgSolverBody   *a,
       LrgSolverBody   *b,
       gdouble          by)
{
	gfloat to_a[3], to_b[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		to_b[k] = (gfloat) (by * (gdouble) self->axis[i][k]);
		to_a[k] = -to_b[k];
	}
	lrg_solver_body_apply_angular_impulse (a, to_a);
	lrg_solver_body_apply_angular_impulse (b, to_b);
}

static void
ends_setup (LrgPhysicsConstraint *constraint,
            LrgSolverBody        *a,
            LrgSolverBody        *b,
            gfloat                dt)
{
	LrgCouplingEnds *self = LRG_COUPLING_ENDS (constraint);
	guint            i;

	find_angles (a, b, self->angles, self->axis);
	for (i = 0; i < 3; i++)
	{
		const gdouble over = fabs (self->angles[i]) - self->most[i];
		const gdouble k = self->moment / GIVES;
		gfloat        way_a[3], way_b[3];
		gdouble       light, c, hard;

		/* it is asked for from a step ahead of its end */
		self->sign[i] = over > -0.1 ? (self->angles[i] < 0.0 ? -1.0 : 1.0) : 0.0;
		if (self->sign[i] == 0.0)
		{
			self->turned[i] = 0.0;
			continue;
		}
		lrg_solver_body_mul_inv_inertia (a, self->axis[i], way_a);
		lrg_solver_body_mul_inv_inertia (b, self->axis[i], way_b);
		light = dot (self->axis[i], way_a) + dot (self->axis[i], way_b);
		if (!(light > 0.0))
		{
			self->sign[i] = 0.0;
			continue;
		}
		c = over > 0.0 ? 2.0 * sqrt (k / light) : 0.0;
		hard = k * dt + c;
		self->bias[i] = k * over / hard;
		self->soft[i] = 1.0 / (hard * dt);
		self->mass[i] = 1.0 / (light + self->soft[i]);
	}
}

static void
ends_warm_start (LrgPhysicsConstraint *constraint,
                 LrgSolverBody        *a,
                 LrgSolverBody        *b,
                 gfloat                ratio)
{
	LrgCouplingEnds *self = LRG_COUPLING_ENDS (constraint);
	guint            i;

	for (i = 0; i < 3; i++)
		if (self->sign[i] != 0.0)
		{
			self->turned[i] *= ratio;
			/* it only ever turns back */
			if (self->turned[i] * self->sign[i] > 0.0)
				self->turned[i] = 0.0;
			twist (self, i, a, b, self->turned[i]);
		}
}

static gboolean
ends_solve_velocity (LrgPhysicsConstraint *constraint,
                     LrgSolverBody        *a,
                     LrgSolverBody        *b,
                     gfloat                dt)
{
	LrgCouplingEnds *self = LRG_COUPLING_ENDS (constraint);
	gboolean         any = FALSE;
	guint            i;

	for (i = 0; i < 3; i++)
	{
		gdouble rate, was, next;

		if (self->sign[i] == 0.0)
			continue;
		/* rad/s further out, and what holds against that, both more than 0 */
		rate = self->sign[i] * (dot (self->axis[i], b->angular_velocity) - dot (self->axis[i], a->angular_velocity));
		was = -self->sign[i] * self->turned[i];
		next = was + self->mass[i] * (rate + self->bias[i] - self->soft[i] * was);
		next = CLAMP (next, 0.0, self->moment * dt);
		if (next == was)
			continue;
		self->turned[i] = -self->sign[i] * next;
		twist (self, i, a, b, -self->sign[i] * (next - was));
		any = TRUE;
	}
	return any;
}

static void
ends_post_solve (LrgPhysicsConstraint *constraint,
                 LrgSolverBody        *a,
                 LrgSolverBody        *b,
                 gfloat                dt)
{
	LrgCouplingEnds *self = LRG_COUPLING_ENDS (constraint);
	gboolean         full = FALSE;
	guint            i;

	(void) a;
	(void) b;
	for (i = 0; i < 3; i++)
		full |= self->sign[i] != 0.0 && fabs (self->turned[i]) >= self->moment * (gdouble) dt * (1.0 - 1e-6);
	self->strain = full ? self->strain + (gdouble) dt : MAX (self->strain - (gdouble) dt, 0.0);
	if (self->strain >= TEARS)
		self->too_much = TRUE;
}

static void
ends_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	memset (LRG_COUPLING_ENDS (constraint)->turned, 0, sizeof LRG_COUPLING_ENDS (constraint)->turned);
}

static void
lrg_coupling_ends_class_init (LrgCouplingEndsClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	constraint_class->setup = ends_setup;
	constraint_class->warm_start = ends_warm_start;
	constraint_class->solve_velocity = ends_solve_velocity;
	constraint_class->post_solve = ends_post_solve;
	constraint_class->reset_warm_start = ends_reset_warm_start;
}

static void
lrg_coupling_ends_init (LrgCouplingEnds *self)
{
	(void) self;
}

/* ==== the coupling ==== */

struct _LrgCoupling
{
	GObject           parent_instance;
	LrgCouplingSpec   spec;
	LrgDynamicsWorld *world;         /* while locked */
	LrgJoint         *pin;
	LrgCouplingEnds  *ends;
	gboolean          broken;
	gboolean          was_on;        /* it has had a trailer, whose brake is set since */
	gdouble           place[3];
	gdouble           gap[3];        /* m that are still between the parts, in the frame of the first body */
	gdouble           force[3];
	gdouble           borne;        /* N, evened out: at the strength of it, it tears */
	gboolean          loaded;        /* that is from a state: the pin has not pushed yet */
	gdouble           goes;          /* m/s ahead, of the trailer */
	gdouble           brake;
	gdouble           pushed;        /* N, evened out */
	/* two that were on it pass through each other until they are apart */
	LrgDynamicsWorld *passing_in;
	guint             passing[2];
};

static void lrg_coupling_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCoupling, lrg_coupling, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_coupling_stateful_init))

enum
{
	SIGNAL_BROKEN,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_coupling_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COUPLING_KIND_BALL, "LRG_COUPLING_KIND_BALL", "ball" },
			{ LRG_COUPLING_KIND_DRAWBAR, "LRG_COUPLING_KIND_DRAWBAR", "drawbar" },
			{ LRG_COUPLING_KIND_FIFTH_WHEEL, "LRG_COUPLING_KIND_FIFTH_WHEEL", "fifth-wheel" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCouplingKind", values));
	}
	return type;
}

GType
lrg_coupling_brake_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COUPLING_BRAKE_NONE, "LRG_COUPLING_BRAKE_NONE", "none" },
			{ LRG_COUPLING_BRAKE_OVERRUN, "LRG_COUPLING_BRAKE_OVERRUN", "overrun" },
			{ LRG_COUPLING_BRAKE_ELECTRIC, "LRG_COUPLING_BRAKE_ELECTRIC", "electric" },
			{ LRG_COUPLING_BRAKE_AIR, "LRG_COUPLING_BRAKE_AIR", "air" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCouplingBrake", values));
	}
	return type;
}

void
lrg_coupling_spec_init (LrgCouplingSpec *spec,
                        LrgCouplingKind  kind,
                        gdouble          towing,
                        gdouble          trailer)
{
	/* UN Regulation 55 asks for at least so much freedom.  Ball and drawbar: 90 degrees to
	 * the sides, 20 up and down, 25 of leaning.  Fifth wheel: 90 to the sides, and its axial
	 * rotation may be held to 3 degrees.  That it nods by 15 is a guess. */
	static const gdouble angles[3][3] = { { 90.0, 20.0, 25.0 }, { 90.0, 20.0, 25.0 }, { 90.0, 15.0, 3.0 } };
	const guint          i = MIN ((guint) kind, 2u);

	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	if (!(towing > 0.0) || !isfinite (towing))
		towing = 1500.0;
	if (!(trailer > 0.0) || !isfinite (trailer))
		trailer = 750.0;
	spec->kind = (LrgCouplingKind) i;
	/* UN Regulation 55 rates them by g T R / (T + R), what goes through one when both are
	 * shaken by 1 g.  It has to bear that a million times; that it breaks at eight times as
	 * much is a guess, and never below what a trailer weighs */
	spec->strength = MAX (8.0 * GRAVITY * towing * trailer / (towing + trailer), 2.0 * GRAVITY * trailer);
	/* a lever of half a metre: a guess */
	spec->moment = 0.5 * spec->strength;
	spec->yaw = angles[i][0] * G_PI / 180.0;
	spec->pitch = angles[i][1] * G_PI / 180.0;
	spec->roll = angles[i][2] * G_PI / 180.0;
	spec->reach = i == LRG_COUPLING_KIND_FIFTH_WHEEL ? 0.25 : 0.12;
	spec->gain = 1.0;
	lrg_coupling_spec_set_brake (spec, trailer < 750.0 ? LRG_COUPLING_BRAKE_NONE : trailer <= 3500.0 ? LRG_COUPLING_BRAKE_OVERRUN : LRG_COUPLING_BRAKE_AIR);
	/* Regulation 13, annex 12: it begins at 0.02 to 0.04 of the weight.  That all of it is
	 * there at a tenth is a guess */
	spec->push_least = 0.03 * GRAVITY * trailer;
	spec->push_full = 0.10 * GRAVITY * trailer;
}

void
lrg_coupling_spec_set_brake (LrgCouplingSpec  *spec,
                             LrgCouplingBrake  brake)
{
	g_return_if_fail (spec != NULL);

	spec->brake = brake;
	/* Regulation 13 allows air 0.6 s to three quarters of its pressure at the worst wheel, and
	 * an overrun device has a damper.  All three here are guesses */
	spec->delay = brake == LRG_COUPLING_BRAKE_AIR ? 0.3 : brake == LRG_COUPLING_BRAKE_ELECTRIC ? 0.1 : 0.25;
}

gboolean
lrg_coupling_spec_check (const LrgCouplingSpec  *spec,
                         GError                **error)
{
	const struct { const gchar *name; gdouble value, least, most; } bounds[] = {
		{ "kind", spec != NULL ? (gdouble) spec->kind : -1.0, 0.0, LRG_COUPLING_KIND_FIFTH_WHEEL },
		{ "strength", spec != NULL ? spec->strength : -1.0, 1.0, 1e9 },
		{ "moment", spec != NULL ? spec->moment : -1.0, 1.0, 1e9 },
		{ "yaw", spec != NULL ? spec->yaw : -1.0, 0.01, 3.0 },
		{ "pitch", spec != NULL ? spec->pitch : -1.0, 0.01, 1.5 },
		{ "roll", spec != NULL ? spec->roll : -1.0, 0.01, 1.5 },
		{ "reach", spec != NULL ? spec->reach : -1.0, 0.001, 5.0 },
		{ "brake", spec != NULL ? (gdouble) spec->brake : -1.0, 0.0, LRG_COUPLING_BRAKE_AIR },
		{ "gain", spec != NULL ? spec->gain : -1.0, 0.0, 10.0 },
		{ "delay", spec != NULL ? spec->delay : -1.0, 0.0, 10.0 },
		{ "least push", spec != NULL ? spec->push_least : -1.0, 0.0, 1e8 },
		{ "full push", spec != NULL ? spec->push_full : -1.0, 0.0, 1e9 },
	};
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (bounds); i++)
		if (!(bounds[i].value >= bounds[i].least && bounds[i].value <= bounds[i].most))
		{
			g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "%s of a coupling is %g, not within %g and %g",
			             bounds[i].name, bounds[i].value, bounds[i].least, bounds[i].most);
			return FALSE;
		}
	if (spec->brake == LRG_COUPLING_BRAKE_OVERRUN && !(spec->push_full > spec->push_least))
	{
		g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "A trailer cannot brake fully at %g N when it begins to at %g N", spec->push_full, spec->push_least);
		return FALSE;
	}
	return TRUE;
}

/* Two that have left a coupling touch each other again, once nothing of one is in the other:
 * the nose of a semi-trailer hangs over the tractor for some metres. */
static void
part (LrgCoupling *self)
{
	gfloat   low[2][3], high[2][3];
	gboolean there = TRUE;
	guint    k;

	if (self->passing_in == NULL)
		return;
	for (k = 0; k < 2; k++)
		there = there && lrg_dynamics_world_get_body_aabb (self->passing_in, self->passing[k], low[k], high[k], NULL);
	if (there)
	{
		gboolean inside = TRUE;

		for (k = 0; k < 3; k++)
			inside = inside && low[0][k] <= high[1][k] && low[1][k] <= high[0][k];
		if (inside)
			return;
		(void) lrg_dynamics_world_set_collision_between (self->passing_in, self->passing[0], self->passing[1], TRUE, NULL);
	}
	g_clear_object (&self->passing_in);
}

static void
lrg_coupling_dispose (GObject *object)
{
	lrg_coupling_unlock (LRG_COUPLING (object));
	part (LRG_COUPLING (object));
	g_clear_object (&LRG_COUPLING (object)->passing_in);
	G_OBJECT_CLASS (lrg_coupling_parent_class)->dispose (object);
}

static void
lrg_coupling_class_init (LrgCouplingClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_coupling_dispose;

	/**
	 * LrgCoupling::broken:
	 * @self: the coupling
	 *
	 * It was torn apart.  Said from lrg_coupling_step(), so between two steps of the world.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_BROKEN] = g_signal_new ("broken", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_coupling_init (LrgCoupling *self)
{
	lrg_coupling_spec_init (&self->spec, LRG_COUPLING_KIND_BALL, 1500.0, 750.0);
}

LrgCoupling *
lrg_coupling_new (const LrgCouplingSpec  *spec,
                  GError                **error)
{
	LrgCoupling *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_coupling_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_COUPLING, NULL);
	self->spec = *spec;
	return self;
}

void
lrg_coupling_get_spec (LrgCoupling     *self,
                       LrgCouplingSpec *out)
{
	g_return_if_fail (LRG_IS_COUPLING (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

/* the ball is where the head was when it closed, and comes to its place */
static void
place_pin (LrgCoupling *self)
{
	static const gfloat straight[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat              at[3];
	guint               k;

	for (k = 0; k < 3; k++)
		at[k] = (gfloat) (self->place[k] + self->gap[k]);
	_lrg_joint_set_frame_a (self->pin, at, straight);
}

/* @anyhow: also over a distance; the state that is loaded next says what is between them */
static gboolean
lock (LrgCoupling       *self,
      LrgDynamicsWorld  *world,
      guint              towing,
      const gfloat      *place,
      guint              trailer,
      const gfloat      *trailer_place,
      gboolean           anyhow,
      GError           **error)
{
	LrgSolverBody a, b;
	gdouble       angles[3];
	gfloat        axis[3][3], here[3], there[3], away[3], unit[3];
	gdouble       apart, most[3];
	guint         k, m;

	if (self->broken || self->pin != NULL)
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_REACH, self->broken ? "This coupling is broken" : "This coupling has a trailer already");
		return FALSE;
	}
	for (k = 0; k < 3; k++)
		if (!isfinite (place[k]) || !isfinite (trailer_place[k]))
			towing = trailer;
	if (towing == trailer || towing == LRG_DYNAMICS_WORLD_BODY || trailer == LRG_DYNAMICS_WORLD_BODY ||
	    !lrg_dynamics_world_get_solver_body (world, towing, &a, NULL) || !lrg_dynamics_world_get_solver_body (world, trailer, &b, NULL))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_BODY, "A coupling needs two bodies that are there");
		return FALSE;
	}
	lrg_solver_body_local_to_world (&a, place, here);
	lrg_solver_body_local_to_world (&b, trailer_place, there);
	for (k = 0; k < 3; k++)
		away[k] = there[k] - here[k];
	apart = sqrt (dot (away, away));
	if (!anyhow && !(apart <= self->spec.reach))
	{
		g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_REACH, "The two parts of the coupling are %.2f m apart, and it closes from %.2f m", apart, self->spec.reach);
		return FALSE;
	}
	find_angles (&a, &b, angles, axis);
	most[0] = self->spec.yaw;
	most[1] = self->spec.pitch;
	most[2] = self->spec.roll;
	for (k = 0; k < 3; k++)
		if (!anyhow && fabs (angles[k]) > most[k] + 0.05)
		{
			g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_REACH, "The trailer stands at %.0f, %.0f and %.0f degrees to it: too much to close",
			             angles[0] * 180.0 / G_PI, angles[1] * 180.0 / G_PI, angles[2] * 180.0 / G_PI);
			return FALSE;
		}

	/* what is between them, in the frame of the first */
	for (k = 0; k < 3; k++)
	{
		gfloat way[3];

		for (m = 0; m < 3; m++)
			unit[m] = m == k ? 1.0f : 0.0f;
		lrg_solver_body_rotate_to_world (&a, unit, way);
		self->place[k] = (gdouble) place[k];
		self->gap[k] = dot (away, way);
	}
	if (self->passing_in != NULL && (self->passing_in != world || self->passing[0] != towing || self->passing[1] != trailer))
		(void) lrg_dynamics_world_set_collision_between (self->passing_in, self->passing[0], self->passing[1], TRUE, NULL);
	self->pin = lrg_joint_new (LRG_JOINT_POINT, towing, trailer, place, NULL, trailer_place, NULL);
	place_pin (self);
	self->ends = g_object_new (LRG_TYPE_COUPLING_ENDS, NULL);
	(void) lrg_physics_constraint_set_bodies (LRG_PHYSICS_CONSTRAINT (self->ends), towing, trailer);
	memcpy (self->ends->most, most, sizeof most);
	memcpy (self->ends->angles, angles, sizeof angles);
	self->ends->moment = self->spec.moment;
	if (!lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (self->pin), NULL, error))
	{
		g_clear_object (&self->pin);
		g_clear_object (&self->ends);
		return FALSE;
	}
	(void) lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (self->ends), NULL, NULL);
	(void) lrg_dynamics_world_set_collision_between (world, towing, trailer, FALSE, NULL);
	self->world = g_object_ref (world);
	g_clear_object (&self->passing_in);
	memset (self->force, 0, sizeof self->force);
	self->pushed = 0.0;
	self->loaded = FALSE;
	self->was_on = TRUE;
	return TRUE;
}

gboolean
lrg_coupling_lock (LrgCoupling       *self,
                   LrgDynamicsWorld  *world,
                   guint              towing,
                   const gfloat      *place,
                   guint              trailer,
                   const gfloat      *trailer_place,
                   GError           **error)
{
	g_return_val_if_fail (LRG_IS_COUPLING (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), FALSE);
	g_return_val_if_fail (place != NULL && trailer_place != NULL, FALSE);

	return lock (self, world, towing, place, trailer, trailer_place, FALSE, error);
}

gboolean
_lrg_coupling_lock_anyhow (LrgCoupling       *self,
                           LrgDynamicsWorld  *world,
                           guint              towing,
                           const gfloat      *place,
                           guint              trailer,
                           const gfloat      *trailer_place,
                           GError           **error)
{
	return lock (self, world, towing, place, trailer, trailer_place, TRUE, error);
}

void
lrg_coupling_unlock (LrgCoupling *self)
{
	g_return_if_fail (LRG_IS_COUPLING (self));

	if (self->pin == NULL)
		return;
	if (self->world != NULL)
	{
		g_set_object (&self->passing_in, self->world);
		self->passing[0] = lrg_physics_constraint_get_body_a (LRG_PHYSICS_CONSTRAINT (self->pin));
		self->passing[1] = lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (self->pin));
		(void) lrg_dynamics_world_remove_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self->pin));
		(void) lrg_dynamics_world_remove_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self->ends));
	}
	g_clear_object (&self->pin);
	g_clear_object (&self->ends);
	g_clear_object (&self->world);
	memset (self->force, 0, sizeof self->force);
	self->borne = 0.0;
	memset (self->gap, 0, sizeof self->gap);
	/* the cable is pulled, the air is gone: its brakes are on */
	self->pushed = 0.0;
	self->brake = self->spec.brake != LRG_COUPLING_BRAKE_NONE ? 1.0 : 0.0;
}

gboolean
lrg_coupling_is_locked (LrgCoupling *self)
{
	g_return_val_if_fail (LRG_IS_COUPLING (self), FALSE);

	return self->pin != NULL && !self->broken;
}

gboolean
lrg_coupling_is_broken (LrgCoupling *self)
{
	g_return_val_if_fail (LRG_IS_COUPLING (self), FALSE);

	return self->broken;
}

void
lrg_coupling_mend (LrgCoupling *self)
{
	g_return_if_fail (LRG_IS_COUPLING (self));

	self->broken = FALSE;
}

/* N on the vehicle ahead, in the frame of the trailer */
static void
read_force (LrgCoupling *self)
{
	LrgSolverBody b;
	gfloat        f[3], unit[3], way[3];
	guint         k, m;

	self->goes = 0.0;
	if (!lrg_dynamics_world_get_solver_body (self->world, lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (self->pin)), &b, NULL))
		return;
	lrg_joint_get_applied_force (self->pin, f);
	for (k = 0; k < 3; k++)
	{
		for (m = 0; m < 3; m++)
			unit[m] = m == k ? 1.0f : 0.0f;
		lrg_solver_body_rotate_to_world (&b, unit, way);
		if (!self->loaded)
			self->force[k] = -dot (f, way);
		if (k == 0)
			self->goes = dot (b.linear_velocity, way);
	}
}

void
lrg_coupling_step (LrgCoupling *self,
                   gdouble      pedal,
                   gdouble      hand_brake,
                   gdouble      seconds)
{
	const LrgCouplingSpec *is;
	gdouble                wants = 0.0, share, size = 0.0;
	guint                  k;

	g_return_if_fail (LRG_IS_COUPLING (self));
	g_return_if_fail (seconds > 0.0 && isfinite (seconds) && isfinite (pedal) && isfinite (hand_brake));

	is = &self->spec;
	if (self->pin != NULL)
	{
		gfloat f[3];

		lrg_joint_get_applied_force (self->pin, f);
		self->borne += (sqrt (dot (f, f)) - self->borne) * seconds / (TEARS + seconds);
	}
	if (self->pin != NULL && (self->borne > is->strength || self->ends->too_much))
	{
		self->broken = TRUE;
		lrg_coupling_unlock (self);
		g_signal_emit (self, signals[SIGNAL_BROKEN], 0);
	}
	if (self->pin == NULL)
	{
		self->brake = self->was_on && is->brake != LRG_COUPLING_BRAKE_NONE ? 1.0 : 0.0;
		self->pushed = 0.0;
		part (self);
		return;
	}
	read_force (self);
	self->loaded = FALSE;
	for (k = 0; k < 3; k++)
		size += self->gap[k] * self->gap[k];
	if (size > 0.0)
	{
		size = sqrt (size);
		for (k = 0; k < 3; k++)
			self->gap[k] *= MAX (1.0 - CLOSES * seconds / size, 0.0);
		place_pin (self);
	}

	share = is->delay > 0.0 ? seconds / (is->delay + seconds) : 1.0;
	switch (is->brake)
	{
	case LRG_COUPLING_BRAKE_OVERRUN:
		/* Its damper evens out the push.  Shoes that are turned backward let go by
		 * themselves, or nobody could back such a trailer up */
		self->pushed += ((self->goes > BACKS ? self->force[0] : 0.0) - self->pushed) * share;
		self->brake = CLAMP ((self->pushed - is->push_least) / (is->push_full - is->push_least), 0.0, 1.0);
		return;
	case LRG_COUPLING_BRAKE_ELECTRIC:
		wants = CLAMP (is->gain * pedal, 0.0, 1.0);
		break;
	case LRG_COUPLING_BRAKE_AIR:
		wants = MAX (CLAMP (is->gain * pedal, 0.0, 1.0), CLAMP (hand_brake, 0.0, 1.0));
		break;
	case LRG_COUPLING_BRAKE_NONE:
	default:
		break;
	}
	self->brake += (wants - self->brake) * share;
	/* all the way off, or a wheel would never quite be free */
	if (wants == 0.0 && self->brake < 1e-4)
		self->brake = 0.0;
}

gdouble
lrg_coupling_get_brake (LrgCoupling *self)
{
	g_return_val_if_fail (LRG_IS_COUPLING (self), 0.0);

	return self->brake;
}

void
lrg_coupling_get_force (LrgCoupling *self,
                        gdouble     *out)
{
	g_return_if_fail (LRG_IS_COUPLING (self));
	g_return_if_fail (out != NULL);

	if (self->pin != NULL)
		read_force (self);
	memcpy (out, self->force, sizeof self->force);
}

void
lrg_coupling_get_angles (LrgCoupling *self,
                         gdouble     *yaw,
                         gdouble     *pitch,
                         gdouble     *roll)
{
	static const gdouble none[3] = { 0.0, 0.0, 0.0 };
	const gdouble       *is;

	g_return_if_fail (LRG_IS_COUPLING (self));

	is = self->ends != NULL ? self->ends->angles : none;
	if (yaw != NULL)
		*yaw = is[0];
	if (pitch != NULL)
		*pitch = is[1];
	if (roll != NULL)
		*roll = is[2];
}

/* ==== state ==== */

static const gchar *
lrg_coupling_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "coupling";
}

static void
lrg_coupling_save_state (LrgSimStateful *stateful,
                         LrgStateBuffer *buffer)
{
	LrgCoupling *self = LRG_COUPLING (stateful);
	gfloat       pushes[LRG_JOINT_N_PUSHES];
	guint        i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (self->pin != NULL ? 1u : 0u) | (self->broken ? 2u : 0u) | (self->was_on ? 4u : 0u) |
	                               (self->ends != NULL && self->ends->too_much ? 16u : 0u));
	lrg_state_buffer_write_double (buffer, self->brake);
	lrg_state_buffer_write_double (buffer, self->pushed);
	if (self->pin == NULL)
		return;
	read_force (self);
	for (i = 0; i < 3; i++)
		lrg_state_buffer_write_double (buffer, self->gap[i]);
	for (i = 0; i < 3; i++)
		lrg_state_buffer_write_double (buffer, self->force[i]);
	for (i = 0; i < 3; i++)
		lrg_state_buffer_write_double (buffer, self->ends->angles[i]);
	for (i = 0; i < 3; i++)
		lrg_state_buffer_write_double (buffer, self->ends->turned[i]);
	lrg_state_buffer_write_double (buffer, self->borne);
	lrg_state_buffer_write_double (buffer, self->ends->strain);
	_lrg_joint_get_pushes (self->pin, pushes);
	for (i = 0; i < LRG_JOINT_N_PUSHES; i++)
		lrg_state_buffer_write_float (buffer, pushes[i]);
}

static gboolean
lrg_coupling_load_state (LrgSimStateful  *stateful,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	static const gdouble most[14] = { 10.0, 10.0, 10.0, 1e10, 1e10, 1e10, 7.0, 7.0, 7.0, 1e10, 1e10, 1e10, 1e10, 1.0 };
	LrgCoupling         *self = LRG_COUPLING (stateful);
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const guint32        bits = lrg_state_buffer_read_uint32 (buffer);
	const gdouble        brake = lrg_state_buffer_read_double (buffer);
	const gdouble        pushed = lrg_state_buffer_read_double (buffer);
	gdouble              is[14];
	gfloat               pushes[LRG_JOINT_N_PUSHES];
	gboolean             fine;
	guint                i;

	fine = version == STATE_VERSION && (bits & ~23u) == 0 && brake >= 0.0 && brake <= 1.0 && fabs (pushed) <= 1e10;
	/* a coupling that has a trailer here, and had none there, opens; the other way round
	 * somebody has to lock it first: which trailer it was is not in here */
	fine = fine && ((bits & 1u) == 0 ? (bits & 16u) == 0 : self->pin != NULL);
	if (fine && (bits & 1u) != 0)
	{
		for (i = 0; i < G_N_ELEMENTS (is); i++)
		{
			is[i] = lrg_state_buffer_read_double (buffer);
			fine = fine && fabs (is[i]) <= most[i];
		}
		for (i = 0; i < LRG_JOINT_N_PUSHES; i++)
		{
			pushes[i] = lrg_state_buffer_read_float (buffer);
			fine = fine && fabsf (pushes[i]) <= 1e10f;
		}
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!fine)
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this coupling, or it had a trailer that it does not have now");
		return FALSE;
	}
	self->broken = (bits & 2u) != 0;
	self->was_on = (bits & 4u) != 0;
	self->brake = brake;
	self->pushed = pushed;
	if ((bits & 1u) == 0)
	{
		lrg_coupling_unlock (self);
		self->brake = brake;
		self->pushed = pushed;
		return TRUE;
	}
	memcpy (self->gap, is, sizeof self->gap);
	memcpy (self->force, is + 3, sizeof self->force);
	self->loaded = TRUE;
	memcpy (self->ends->angles, is + 6, sizeof self->ends->angles);
	memcpy (self->ends->turned, is + 9, sizeof self->ends->turned);
	self->borne = is[12];
	self->ends->strain = is[13];
	self->ends->too_much = (bits & 16u) != 0;
	_lrg_joint_set_pushes (self->pin, pushes);
	place_pin (self);
	/* those that are new to their world would forget what they pushed with */
	(void) lrg_dyn_constraint_take_dirty (LRG_PHYSICS_CONSTRAINT (self->pin));
	(void) lrg_dyn_constraint_take_dirty (LRG_PHYSICS_CONSTRAINT (self->ends));
	return TRUE;
}

static void
lrg_coupling_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_coupling_get_state_id;
	iface->save_state = lrg_coupling_save_state;
	iface->load_state = lrg_coupling_load_state;
}
