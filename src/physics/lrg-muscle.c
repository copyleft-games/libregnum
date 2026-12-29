/* lrg-muscle.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-dynamics-private.h"
#include "lrg-muscle-private.h"

G_DEFINE_FINAL_TYPE (LrgMuscle, _lrg_muscle, LRG_TYPE_PHYSICS_CONSTRAINT)

static void
conjugate (const gfloat *q,
           gfloat       *out)
{
	out[0] = -q[0];
	out[1] = -q[1];
	out[2] = -q[2];
	out[3] = q[3];
}

/* An angular row with a spring: a velocity the bodies are to have along the axis, as
 * softly as stiffness and damping say, and an impulse between two limits. */
static void
muscle_setup (LrgPhysicsConstraint *constraint,
              LrgSolverBody        *a,
              LrgSolverBody        *b,
              gfloat                dt)
{
	LrgMuscle *self = LRG_MUSCLE (constraint);
	gfloat     fa[4];
	gfloat     fb[4];
	gfloat     inverse[4];
	gfloat     now[4];
	gfloat     off[4];
	gfloat     angle[3];
	gfloat     length;
	guint      i;

	lrg_dyn_quat_mul (a->orientation, self->frame_a, fa);
	lrg_dyn_quat_mul (b->orientation, self->frame_b, fb);
	conjugate (fa, inverse);
	lrg_dyn_quat_mul (inverse, fb, now);
	/* the turn from where it is wanted to where it is */
	conjugate (self->target, inverse);
	lrg_dyn_quat_mul (now, inverse, off);
	if (off[3] < 0.0f)
		for (i = 0; i < 4; i++)
			off[i] = -off[i];
	length = sqrtf (off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
	for (i = 0; i < 3; i++)
		angle[i] = length > 1e-6f ? off[i] / length * 2.0f * (gfloat) lrg_det_atan2 (length, off[3]) : 2.0f * off[i];
	for (i = 0; i < 3; i++)
	{
		gfloat unit[3] = { 0.0f, 0.0f, 0.0f };
		gfloat ia[3];
		gfloat ib[3];
		gfloat inverse_mass;
		const gfloat hold = self->damping[i] + dt * self->stiffness[i];

		unit[i] = 1.0f;
		lrg_dyn_quat_rotate (fa, unit, self->axis[i]);
		lrg_solver_body_mul_inv_inertia (a, self->axis[i], ia);
		lrg_solver_body_mul_inv_inertia (b, self->axis[i], ib);
		inverse_mass = self->axis[i][0] * (ia[0] + ib[0]) + self->axis[i][1] * (ia[1] + ib[1]) + self->axis[i][2] * (ia[2] + ib[2]);
		self->slack_mass[i] = self->slack_impulse[i] = 0.0f;
		if (self->slack && inverse_mass > 0.0f)
		{
			/* the torque at the end of the step, by how far it turns in it */
			const gfloat gives = MAX (self->brake[i] + dt * self->firm[i], 1e-4f);

			self->slack_soft[i] = 1.0f / (dt * gives);
			self->slack_bias[i] = -self->tissue[i] / gives;
			self->slack_mass[i] = 1.0f / (inverse_mass + self->slack_soft[i]);
		}
		self->least[i] = self->most[i][0] * dt;
		self->largest[i] = self->most[i][1] * dt;
		if (!(hold > 1e-6f) || !(inverse_mass > 0.0f))
		{
			/* a torque alone */
			self->mass[i] = 0.0f;
			self->impulse[i] = CLAMP (self->torque[i] * dt, self->least[i], self->largest[i]);
			continue;
		}
		self->soft[i] = 1.0f / (dt * hold);
		self->bias[i] = (self->stiffness[i] * angle[i] - self->torque[i]) / hold;
		self->mass[i] = 1.0f / (inverse_mass + self->soft[i]);
		self->impulse[i] = CLAMP (self->impulse[i], self->least[i], self->largest[i]);
	}
}

static void
muscle_apply (LrgMuscle     *self,
              LrgSolverBody *a,
              LrgSolverBody *b,
              guint          i,
              gfloat         impulse)
{
	const gfloat on_b[3] = { self->axis[i][0] * impulse, self->axis[i][1] * impulse, self->axis[i][2] * impulse };
	const gfloat on_a[3] = { -on_b[0], -on_b[1], -on_b[2] };

	lrg_solver_body_apply_angular_impulse (a, on_a);
	lrg_solver_body_apply_angular_impulse (b, on_b);
}

static void
muscle_warm_start (LrgPhysicsConstraint *constraint,
                   LrgSolverBody        *a,
                   LrgSolverBody        *b,
                   gfloat                ratio)
{
	LrgMuscle *self = LRG_MUSCLE (constraint);
	guint      i;

	for (i = 0; i < 3; i++)
		muscle_apply (self, a, b, i, self->impulse[i]);
}

static gboolean
muscle_solve_velocity (LrgPhysicsConstraint *constraint,
                       LrgSolverBody        *a,
                       LrgSolverBody        *b,
                       gfloat                dt)
{
	LrgMuscle *self = LRG_MUSCLE (constraint);
	guint      i;

	for (i = 0; i < 3; i++)
	{
		const gfloat *axis = self->axis[i];
		gfloat        speed;
		gfloat        now;

		if (self->mass[i] <= 0.0f && self->slack_mass[i] <= 0.0f)
			continue;
		speed = axis[0] * (b->angular_velocity[0] - a->angular_velocity[0]) + axis[1] * (b->angular_velocity[1] - a->angular_velocity[1])
		        + axis[2] * (b->angular_velocity[2] - a->angular_velocity[2]);
		if (self->slack_mass[i] > 0.0f)
		{
			const gfloat more = -self->slack_mass[i] * (speed + self->slack_bias[i] + self->slack_soft[i] * self->slack_impulse[i]);

			muscle_apply (self, a, b, i, more);
			self->slack_impulse[i] += more;
			if (self->mass[i] <= 0.0f)
				continue;
			speed = axis[0] * (b->angular_velocity[0] - a->angular_velocity[0]) + axis[1] * (b->angular_velocity[1] - a->angular_velocity[1])
			        + axis[2] * (b->angular_velocity[2] - a->angular_velocity[2]);
		}
		now = self->impulse[i] - self->mass[i] * (speed + self->bias[i] + self->soft[i] * self->impulse[i]);
		now = CLAMP (now, self->least[i], self->largest[i]);
		muscle_apply (self, a, b, i, now - self->impulse[i]);
		self->impulse[i] = now;
	}
	return TRUE;
}

static void
muscle_post_solve (LrgPhysicsConstraint *constraint,
                   LrgSolverBody        *a,
                   LrgSolverBody        *b,
                   gfloat                dt)
{
	LrgMuscle *self = LRG_MUSCLE (constraint);
	guint      i;

	for (i = 0; i < 3; i++)
		self->gave[i] = self->impulse[i] / dt;
}

static void
muscle_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	memset (LRG_MUSCLE (constraint)->impulse, 0, sizeof LRG_MUSCLE (constraint)->impulse);
}

static void
_lrg_muscle_class_init (LrgMuscleClass *klass)
{
	LrgPhysicsConstraintClass *constraint = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	constraint->setup = muscle_setup;
	constraint->warm_start = muscle_warm_start;
	constraint->solve_velocity = muscle_solve_velocity;
	constraint->post_solve = muscle_post_solve;
	constraint->reset_warm_start = muscle_reset_warm_start;
}

static void
_lrg_muscle_init (LrgMuscle *self)
{
	self->frame_a[3] = self->frame_b[3] = self->target[3] = 1.0f;
}

LrgMuscle *
_lrg_muscle_new (LrgJoint *joint)
{
	LrgMuscle *self = g_object_new (LRG_TYPE_MUSCLE, "body-a", lrg_physics_constraint_get_body_a (LRG_PHYSICS_CONSTRAINT (joint)), "body-b",
	                                lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (joint)), NULL);

	lrg_joint_get_frame_a (joint, NULL, self->frame_a);
	lrg_joint_get_frame_b (joint, NULL, self->frame_b);
	return self;
}

/* ==========================================================================
 * How strong
 * ========================================================================== */

/* Legs: Anderson, Madigan, Nussbaum 2007, "Maximum voluntary joint torque as a function
 * of joint angle and angular velocity", J Biomech 40(14), 3105 (PMC6820133), table 3,
 * people of 18 to 25: C1 (of weight times height), C2, C3 (rad), C4, C5 (rad/s), C6; men,
 * then women. */
static const gdouble legs[6][2][6] = {
	{ { 0.161, 0.958, 0.932, 1.578, 3.190, 0.242 }, { 0.181, 0.697, 1.242, 1.567, 3.164, 0.164 } },
	{ { 0.113, 0.738, -0.214, 2.095, 4.267, 0.218 }, { 0.127, 0.650, -0.350, 2.136, 4.349, 0.156 } },
	{ { 0.163, 1.258, 1.133, 1.517, 3.952, 0.095 }, { 0.159, 1.187, 1.274, 1.393, 3.623, 0.173 } },
	{ { 0.087, 0.869, 0.522, 2.008, 5.233, 0.304 }, { 0.080, 0.873, 0.635, 1.698, 4.412, 0.175 } },
	{ { 0.095, 1.391, 0.408, 0.987, 3.558, 0.295 }, { 0.104, 1.399, 0.424, 0.862, 3.109, 0.189 } },
	{ { 0.033, 1.510, -0.187, 0.699, 1.940, 0.828 }, { 0.027, 1.079, -0.302, 0.864, 2.399, 0.771 } }
};

/* All others, N m of a man and a woman of 75 kg and 1.76 m, whatever the angle.  Elbow
 * and wrist: Vidt et al. 2012 (PMC3246044), table 4, people over 65, so rather too little
 * for the young.  Shoulder: 68 are measured for pulling the arm down to the
 * side (there as well), 55 for lifting it; pushing ahead has more,
 * and 100 is a guess by which a man can do a push-up.  Trunk: the
 * upper ends of a review of people with a painful back, Reyes-Ferrada et al. 2021
 * (PMC7967351).  Hip and foot to the side, all turns and the neck are guesses. */
static const gdouble others[LRG_N_MUSCLES][2] = {
	[LRG_MUSCLE_HIP_SIDE] = { 130.0, 95.0 },
	[LRG_MUSCLE_HIP_TURN] = { 60.0, 45.0 },
	[LRG_MUSCLE_ANKLE_SIDE] = { 35.0, 25.0 },
	[LRG_MUSCLE_ANKLE_TURN] = { 35.0, 25.0 },
	[LRG_MUSCLE_TRUNK_EXTENSION] = { 240.0, 170.0 },
	[LRG_MUSCLE_TRUNK_FLEXION] = { 175.0, 120.0 },
	[LRG_MUSCLE_TRUNK_SIDE] = { 150.0, 105.0 },
	[LRG_MUSCLE_TRUNK_TURN] = { 100.0, 70.0 },
	[LRG_MUSCLE_NECK] = { 40.0, 25.0 },
	[LRG_MUSCLE_SHOULDER] = { 100.0, 66.0 },
	[LRG_MUSCLE_SHOULDER_TURN] = { 40.0, 25.0 },
	[LRG_MUSCLE_ELBOW_FLEXION] = { 53.5, 33.7 },
	[LRG_MUSCLE_ELBOW_EXTENSION] = { 46.2, 27.0 },
	[LRG_MUSCLE_WRIST] = { 13.7, 5.4 }
};

#define GRAVITY (9.81)

/* rad/s, between the 60 and the 75 degrees a second of the eccentric trials */
#define STRETCH_MEASURED (1.2)

static gdouble
leg_strength (const gdouble *c,
              gdouble        angle,
              gdouble        speed)
{
	const gdouble reach = CLAMP (c[1] * (angle - c[2]), -1.45, 1.45);
	const gdouble hold = lrg_det_cos (reach);
	/* As it is stretched they measured one speed, 60 or 75 degrees a second, and their
	 * curve falls to nothing at 9 rad/s, which no muscle does that is pulled: beyond what
	 * was measured it stays as it was there. An assumption, not their finding. */
	const gdouble fast = speed >= 0.0 ? MIN (speed, 20.0) : MIN (-speed, STRETCH_MEASURED);
	const gdouble share = MAX ((2.0 * c[3] * c[4] + fast * (c[4] - 3.0 * c[3])) / (2.0 * c[3] * c[4] + fast * (2.0 * c[4] - 4.0 * c[3])), 0.0);

	if (speed >= 0.0)
		return c[0] * hold * share;
	return c[0] * hold * MIN (share * (1.0 + c[5] * fast), 1.4);
}

gdouble
_lrg_muscle_get_strength (LrgMuscleKind kind,
                          gdouble       mass,
                          gdouble       height,
                          gdouble       female,
                          gdouble       angle,
                          gdouble       speed)
{
	gdouble strength;

	if (kind <= LRG_MUSCLE_ANKLE_UP)
		strength = mass * GRAVITY * height
		           * ((1.0 - female) * leg_strength (legs[kind][0], angle, speed) + female * leg_strength (legs[kind][1], angle, speed));
	else
	{
		/* Hill's curve with a quarter for its bend and 12 rad/s where nothing is left,
		 * round numbers of physiology: guesses for these joints */
		const gdouble fast = CLAMP (fabs (speed) / 12.0, 0.0, 1.0);
		const gdouble share = speed >= 0.0 ? (1.0 - fast) / (1.0 + 4.0 * fast) : 1.0 + 0.4 * MIN (4.0 * fast, 1.0);

		strength = ((1.0 - female) * others[kind][0] + female * others[kind][1]) * (mass / 75.0) * (height / 1.76) * share;
	}
	return MAX (strength, 0.0);
}

/* Xia and Frey-Law's three compartments with the rates of Frey-Law, Looft, Heitsman 2012,
 * J Biomech 45(10), 1803 (PMC3397684), table 1. */
void
_lrg_muscle_get_fatigue (LrgMuscleKind  kind,
                         gdouble       *tires,
                         gdouble       *rests)
{
	switch (kind)
	{
	case LRG_MUSCLE_ANKLE_DOWN:
	case LRG_MUSCLE_ANKLE_UP:
	case LRG_MUSCLE_ANKLE_SIDE:
	case LRG_MUSCLE_ANKLE_TURN:
		*tires = 0.00589;
		*rests = 0.00058;
		break;
	case LRG_MUSCLE_KNEE_EXTENSION:
	case LRG_MUSCLE_KNEE_FLEXION:
		*tires = 0.01500;
		*rests = 0.00149;
		break;
	case LRG_MUSCLE_SHOULDER:
	case LRG_MUSCLE_SHOULDER_TURN:
		*tires = 0.01820;
		*rests = 0.00168;
		break;
	case LRG_MUSCLE_ELBOW_EXTENSION:
	case LRG_MUSCLE_ELBOW_FLEXION:
		*tires = 0.00912;
		*rests = 0.00094;
		break;
	case LRG_MUSCLE_WRIST:
		*tires = 0.00980;
		*rests = 0.00064;
		break;
	case LRG_MUSCLE_HIP_EXTENSION:
	case LRG_MUSCLE_HIP_FLEXION:
	case LRG_MUSCLE_HIP_SIDE:
	case LRG_MUSCLE_HIP_TURN:
	case LRG_MUSCLE_NECK:
		*tires = 0.00970;
		*rests = 0.00091;
		break;
	case LRG_MUSCLE_TRUNK_EXTENSION:
	case LRG_MUSCLE_TRUNK_FLEXION:
	case LRG_MUSCLE_TRUNK_SIDE:
	case LRG_MUSCLE_TRUNK_TURN:
	case LRG_N_MUSCLES:
	default:
		*tires = 0.00755;
		*rests = 0.00075;
		break;
	}
}

void
_lrg_muscle_rest_advance (LrgMuscleRest *self,
                          gdouble        load,
                          gdouble        tires,
                          gdouble        rests,
                          gdouble        dt)
{
	const gdouble resting = MAX (1.0 - self->active - self->tired, 0.0);
	const gdouble follow = 1.0 - lrg_det_exp (-10.0 * dt);     /* their L, 10 a second */
	gdouble       change;
	gdouble       tired;

	load = CLAMP (load, 0.0, 1.0);
	change = follow * (load > self->active ? MIN (load - self->active, resting) : load - self->active);
	tired = dt * (tires * self->active - rests * self->tired);
	self->active = (gfloat) CLAMP (self->active + change - dt * tires * self->active, 0.0, 1.0);
	self->tired = (gfloat) CLAMP (self->tired + tired, 0.0, 1.0);
}
