/* lrg-limb-touch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "lrg-limb-touch-private.h"

G_DEFINE_FINAL_TYPE (LrgLimbTouch, _lrg_limb_touch, LRG_TYPE_PHYSICS_CONSTRAINT)

static void
limb_touch_setup (LrgPhysicsConstraint *constraint,
                  LrgSolverBody        *a,
                  LrgSolverBody        *b,
                  gfloat                dt)
{
	LrgLimbTouch *self = LRG_LIMB_TOUCH (constraint);
	const gfloat  hold = self->damping + dt * self->stiffness;
	gfloat        k;

	self->mass = self->impulse = 0.0f;
	if (!(self->depth > 0.0f) || !(hold > 1e-6f))
		return;
	k = lrg_solver_body_get_effective_mass_inv (a, self->point, self->normal) + lrg_solver_body_get_effective_mass_inv (b, self->point, self->normal);
	if (!(k > 0.0f))
		return;
	self->soft = 1.0f / (dt * hold);
	self->bias = -self->stiffness * self->depth / hold;
	self->mass = 1.0f / (k + self->soft);
}

static gboolean
limb_touch_solve_velocity (LrgPhysicsConstraint *constraint,
                           LrgSolverBody        *a,
                           LrgSolverBody        *b,
                           gfloat                dt)
{
	LrgLimbTouch *self = LRG_LIMB_TOUCH (constraint);
	gfloat        one[3];
	gfloat        other[3];
	gfloat        speed;
	gfloat        now;
	gfloat        push[3];
	guint         k;

	(void) dt;
	if (self->mass <= 0.0f)
		return FALSE;
	lrg_solver_body_get_point_velocity (a, self->point, one);
	lrg_solver_body_get_point_velocity (b, self->point, other);
	speed = (one[0] - other[0]) * self->normal[0] + (one[1] - other[1]) * self->normal[1] + (one[2] - other[2]) * self->normal[2];
	now = MAX (self->impulse - self->mass * (speed + self->bias + self->soft * self->impulse), 0.0f);
	for (k = 0; k < 3; k++)
		push[k] = (now - self->impulse) * self->normal[k];
	lrg_solver_body_apply_impulse (a, push, self->point);
	for (k = 0; k < 3; k++)
		push[k] = -push[k];
	lrg_solver_body_apply_impulse (b, push, self->point);
	self->impulse = now;
	return TRUE;
}

static void
limb_touch_post_solve (LrgPhysicsConstraint *constraint,
                       LrgSolverBody        *a,
                       LrgSolverBody        *b,
                       gfloat                dt)
{
	LrgLimbTouch *self = LRG_LIMB_TOUCH (constraint);

	(void) a;
	(void) b;
	self->force = dt > 0.0f ? self->impulse / dt : 0.0f;
}

static void
_lrg_limb_touch_class_init (LrgLimbTouchClass *klass)
{
	LrgPhysicsConstraintClass *constraint = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	constraint->setup = limb_touch_setup;
	constraint->solve_velocity = limb_touch_solve_velocity;
	constraint->post_solve = limb_touch_post_solve;
}

static void
_lrg_limb_touch_init (LrgLimbTouch *self)
{
	(void) self;
}

LrgLimbTouch *
_lrg_limb_touch_new (guint body_a,
                     guint body_b)
{
	return g_object_new (LRG_TYPE_LIMB_TOUCH, "body-a", body_a, "body-b", body_b, NULL);
}
