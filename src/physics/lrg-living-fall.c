/* lrg-living-fall.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * On the way down: what arms, head, back and legs do when no foot can get there in time,
 * in the air of a jump, and on the ground.  All of it are poses that are wanted, with
 * muscles that pull towards them; how it lands is the physics of it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

/* Found by a search that rewarded staying up, coming to rest and landing on the feet, from
 * many stances: fitted to that, not measured of anybody, and good together only. */
#define REACH_DOWN  (0.94f)     /* of the leg, hip to ankle, as it meets the ground: knees bent by some 40 degrees */
#define DRAW_FOR    (0.06f)     /* s before the ground comes */
#define DRAW_IN     (0.6f)      /* of the speed of the fall */
#define TOES_FIRST  (0.40f)     /* rad the toes point down then */
#define REACH_AHEAD (0.04f)     /* m the feet are ahead of the weight then */

/* an arm points along @way, its elbow bent by @elbow rad, the forearm going to @toward
 * (nullable: as the shoulder turns least) */
void
_living_point_arm (LrgLivingBody *self,
                   guint          arm,
                   const gfloat  *way,
                   const gfloat  *toward,
                   gfloat         elbow,
                   gfloat         stiff)
{
	const gint   upper = self->role[ROLE_UPPER_ARM + arm];
	const gint   lower = self->role[ROLE_FOREARM + arm];
	const gfloat bend[3] = { elbow, 0.0f, 0.0f };
	gfloat       along[3] = { 1.0f, 0.0f, 0.0f };
	gfloat       to[3];
	gfloat       across[3];
	gfloat       to_joint[4];
	LivingPart  *part;

	if (upper < 0 || self->parts[upper].muscle == NULL)
		return;
	part = &self->parts[upper];
	if (toward != NULL && lower >= 0)
	{
		/* the arm, and across it the way the forearm goes when it bends, as they were made
		 * and as they are to be */
		const LivingPart *fore = &self->parts[lower];
		const LivingPart *trunk = &self->parts[part->parent];
		const gfloat      x[3] = { 1.0f, 0.0f, 0.0f };
		gfloat            q[4];
		gfloat            was[3];
		gfloat            hinge[3];
		gfloat            folds[3];

		lrg_dyn_quat_mul (trunk->rest, part->frame_a, q);
		lrg_dyn_quat_rotate (q, x, was);
		lrg_dyn_quat_mul (part->rest, fore->frame_a, q);
		lrg_dyn_quat_rotate (q, x, hinge);
		v3_cross (hinge, was, folds);
		_living_quat_between (was, folds, way, toward, q);
		_living_aim_world (self, (guint) upper, q);
	}
	else
	{
		/* in the frame of the shoulder x is where the arm points in the bind pose */
		lrg_dyn_quat_inv_rotate (part->wa, way, to);
		if (!v3_unit (to))
			return;
		v3_cross (along, to, across);
		if (!v3_unit (across))
		{
			across[0] = 0.0f;
			across[1] = 1.0f;
			across[2] = 0.0f;
		}
		_living_quat_between (along, across, to, across, to_joint);
		memcpy (part->aim, to_joint, sizeof part->aim);
	}
	_living_hold (self, (guint) upper, stiff, 0.07f * stiff);
	if (lower >= 0)
	{
		_living_quat_from (bend, self->parts[lower].aim);
		_living_hold (self, (guint) lower, 0.6f * stiff, 0.045f * stiff);
	}
}

/* The wrist of an arm at @at, the elbow off the straight line towards @elbow. */
void
_living_put_hand (LrgLivingBody *self,
                  guint          arm,
                  const gfloat  *at,
                  const gfloat  *elbow,
                  gfloat         stiff)
{
	const gint upper = self->role[ROLE_UPPER_ARM + arm];
	const gint lower = self->role[ROLE_FOREARM + arm];
	const gint hand = self->role[ROLE_HAND + arm];
	gfloat     way[3];
	gfloat     axis[3];
	gfloat     fore[3];
	gfloat     turn[4];
	gfloat     length;
	gfloat     one;
	gfloat     two;

	if (upper < 0 || lower < 0 || hand < 0)
		return;
	v3_sub (self->parts[lower].pivot, self->parts[upper].pivot, way);
	one = v3_length (way);
	v3_sub (self->parts[hand].pivot, self->parts[lower].pivot, way);
	two = v3_length (way);
	v3_sub (at, self->parts[upper].pivot, way);
	length = CLAMP (v3_length (way), 0.35f * one, 0.995f * (one + two));
	if (!v3_unit (way))
		return;
	v3_cross (way, elbow, axis);
	if (!v3_unit (axis))
		return;
	v3_add (axis, axis, acosf (CLAMP ((one * one + length * length - two * two) / (2.0f * one * length), -1.0f, 1.0f)) - 1.0f, axis);
	_living_quat_from (axis, turn);
	v3_add (self->parts[upper].pivot, way, length, fore);
	lrg_dyn_quat_rotate (turn, way, way);
	v3_add (fore, way, -one, fore);
	v3_sub (fore, self->parts[upper].pivot, fore);
	_living_point_arm (self, arm, way, fore, (gfloat) G_PI - acosf (CLAMP ((one * one + two * two - length * length) / (2.0f * one * two), -1.0f, 1.0f)), stiff);
}

/* head and neck turn their top to @way, as far as they go */
static void
hold_head (LrgLivingBody *self,
           const gfloat  *way,
           gfloat         stiff)
{
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	guint        i;

	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];
		gfloat      trunk[4];
		gfloat      ahead[3];
		gfloat      turn[4];
		gfloat      off[3];

		if (part->muscle == NULL || (part->role != ROLE_NECK && part->role != ROLE_HEAD))
			continue;
		/* it looks where the chest looks */
		_living_quat_conj (self->parts[self->top].rest, trunk);
		lrg_dyn_quat_mul (self->parts[self->top].q, trunk, trunk);
		lrg_dyn_quat_rotate (trunk, x, ahead);
		_living_quat_between (y, x, way, ahead, turn);
		_living_aim_world (self, i, turn);
		/* no further than a neck goes */
		_living_quat_vector (part->aim, off);
		if (v3_length (off) > 0.38f)
			v3_add (off, off, 0.38f / v3_length (off) - 1.0f, off);
		_living_quat_from (off, part->aim);
		_living_hold (self, i, stiff, 0.07f * stiff);
	}
}

/* back and belly bend by @ahead rad all together, and are held as stiffly */
static void
curl (LrgLivingBody *self,
      gfloat         ahead,
      gfloat         stiff)
{
	guint i;

	for (i = 0; i < self->n; i++)
	{
		LivingPart  *part = &self->parts[i];
		const gfloat bend[3] = { 0.0f, 0.0f, -0.5f * ahead };

		if (part->role != ROLE_TRUNK || part->muscle == NULL)
			continue;
		_living_quat_from (bend, part->aim);
		_living_hold (self, i, stiff, 0.08f * stiff);
	}
}

/* a leg bent by so much at hip and knee, whatever is under it */
static void
fold_leg (LrgLivingBody *self,
          guint          index,
          gfloat         hip,
          gfloat         knee,
          gfloat         stiff)
{
	const LivingLeg *leg = &self->legs[index];
	const gfloat     bends[3] = { hip, -knee, 0.0f };
	const gint       joints[3] = { leg->thigh, leg->shank, leg->foot };
	guint            k;

	for (k = 0; k < 3; k++)
	{
		LivingPart  *part = &self->parts[joints[k]];
		const gfloat bend[3] = { bends[k], 0.0f, 0.0f };

		_living_quat_from (bend, part->aim);
		_living_hold (self, (guint) joints[k], (k == 2 ? 0.2f : 1.0f) * stiff, (k == 2 ? 0.02f : 0.08f) * stiff);
	}
}

/* no torques but those that hold a limb against its own weight, @share of them */
static void
carry_all (LrgLivingBody *self,
           gfloat         share)
{
	guint i;
	guint a;

	for (i = 0; i < self->n; i++)
	{
		if (self->parts[i].muscle == NULL)
			continue;
		_living_carry (self, i, NULL, NULL, 0.0f, self->parts[i].torque);
		for (a = 0; a < 3; a++)
			self->parts[i].torque[a] *= share;
	}
}

/* the parts of the ground that a hand should meet: where the shoulder is falling to */
void
_living_reach_ground (LrgLivingBody *self,
                      gfloat         much)
{
	const gfloat side_of[2] = { -1.0f, 1.0f };
	gfloat       side[3];
	gfloat       trunk[4];
	gfloat       x[3] = { 0.0f, 0.0f, 1.0f };
	gfloat       fall[3];
	gfloat       head[3];
	gfloat       fast;
	guint        i;

	_living_quat_conj (self->parts[self->top].rest, trunk);
	lrg_dyn_quat_mul (self->parts[self->top].q, trunk, trunk);
	lrg_dyn_quat_rotate (trunk, x, side);
	v3_sub (self->parts[self->top].v, self->ground, fall);
	v3_level (fall, self->up);
	fast = v3_length (fall);
	if (fast > 0.05f)
		v3_add (fall, fall, MIN (1.0f, fast / 0.8f) / fast - 1.0f, fall);
	else
		memset (fall, 0, sizeof fall);
	for (i = 0; i < 2; i++)
	{
		const gint upper = self->role[ROLE_UPPER_ARM + i];
		gfloat     way[3];
		gfloat     hang[3];
		gfloat     high;
		LrgRayHit  hit;
		gfloat     down[3];

		if (upper < 0)
			continue;
		/* ahead of the shoulder, on its way down, a little outwards */
		v3_add (fall, self->up, -0.75f, way);
		v3_add (way, side, side_of[i] * 0.28f, way);
		v3_unit (way);
		/* close to the ground the elbows give, so that the arm is a spring and no pole */
		down[0] = -1.5f * self->up[0];
		down[1] = -1.5f * self->up[1];
		down[2] = -1.5f * self->up[2];
		lrg_ray_hit_reset (&hit);
		high = lrg_dynamics_world_raycast (self->world, self->parts[upper].pivot, down, 1.0f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit)
		           ? 1.5f * hit.fraction : 1.5f;
		if (much < 1.0f)
		{
			lrg_dyn_quat_rotate (self->parts[upper].wa, (gfloat[3]) { 1.0f, 0.0f, 0.0f }, hang);
			v3_add (hang, way, much / MAX (1.0f - much, 0.01f), way);
			v3_unit (way);
		}
		_living_point_arm (self, i, way, NULL, 0.30f + 1.1f * CLAMP (1.0f - high / 0.55f, 0.0f, 1.0f), 70.0f + 60.0f * much);
	}
	/* the head away from where it goes */
	v3_add (self->up, fall, -1.1f * much, head);
	v3_unit (head);
	hold_head (self, head, 60.0f + 60.0f * much);
}

/* no foot will get there any more */
void
_living_fall (LrgLivingBody *self,
              gfloat         dt)
{
	gfloat fall[3];
	gfloat along;
	gfloat high;

	v3_sub (self->vel, self->ground, fall);
	along = v3_dot (fall, self->ahead);
	carry_all (self, 0.5f);
	/* knees and hips give; backwards and sideways the back is made round */
	fold_leg (self, 0, 0.7f, 1.0f, 55.0f);
	fold_leg (self, 1, 0.6f, 0.9f, 55.0f);
	curl (self, along < 0.3f ? 0.45f : -0.05f, 260.0f);
	_living_reach_ground (self, 1.0f);
	high = _living_height (self);
	if (self->since > 0.25f && v3_length (self->vel) < 0.25f && high < 0.55f * self->high)
	{
		self->steady += dt;
		if (self->steady > 0.12f)
			_living_set_state (self, LRG_LIVING_LIES);
	}
	else
		self->steady = 0.0f;
}

/* at rest on the ground: hardly held */
void
_living_lie (LrgLivingBody *self,
             gfloat         dt)
{
	gfloat give = CLAMP (1.0f - self->since / 0.6f, 0.0f, 1.0f);
	guint  i;

	(void) dt;
	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];
		const gfloat loose = part->role == ROLE_TRUNK ? 60.0f : part->role >= ROLE_THIGH ? 12.0f : 5.0f;

		if (part->muscle == NULL)
			continue;
		memset (part->torque, 0, sizeof part->torque);
		_living_hold (self, i, loose * (0.3f + give), 0.12f * loose + 0.3f);
	}
}

/* in the air: feet under where the weight will be, nearly straight, toes first */
void
_living_fly (LrgLivingBody *self,
             gfloat         dt)
{
	gfloat side[3];
	gfloat way[3];
	gfloat down_with = -v3_dot (self->vel, self->up);
	gfloat drawn;
	guint  i;

	carry_all (self, 1.0f);
	v3_cross (self->ahead, self->up, side);
	v3_sub (self->vel, self->ground, way);
	v3_level (way, self->up);
	/* shortly before they touch the legs draw in, some of the speed of the fall, so that
	 * they fold already when the ground comes */
	{
		const gfloat left = down_with > 0.5f ? _living_air_below (self) / down_with : 1.0f;

		drawn = left < DRAW_FOR ? DRAW_IN * down_with : 0.0f;
		self->drawn = MIN (self->drawn + drawn * dt, 0.16f);
	}
	for (i = 0; i < 2; i++)
	{
		const LivingLeg *leg = &self->legs[i];
		const gfloat    *hip = self->parts[leg->thigh].pivot;
		const gfloat     x[3] = { 1.0f, 0.0f, 0.0f };
		const gfloat     y[3] = { 0.0f, 1.0f, 0.0f };
		gfloat           ankle[3];
		gfloat           sole[3];
		gfloat           down[3];
		gfloat           ahead[3];
		gfloat           off[3];
		gfloat           turn[4];
		guint            k;

		/* the ankle under where the weight will be, the knee bent already, so that it can
		 * give: on a straight leg the bones take it and not the muscles */
		v3_add (self->com, way, 0.22f, ankle);
		v3_add (ankle, side, i == 0 ? -0.11f : 0.11f, ankle);
		v3_add (ankle, self->ahead, REACH_AHEAD, ankle);
		v3_add (ankle, self->up, v3_dot (hip, self->up) - v3_dot (ankle, self->up) - REACH_DOWN * leg->reach + self->drawn, ankle);
		/* and the toes first */
		for (k = 0; k < 3; k++)
		{
			down[k] = self->up[k] * cosf (TOES_FIRST) + self->ahead[k] * sinf (TOES_FIRST);
			ahead[k] = self->ahead[k] * cosf (TOES_FIRST) - self->up[k] * sinf (TOES_FIRST);
		}
		off[0] = leg->ankle[0];
		off[1] = leg->ankle[1] + leg->half[1];
		off[2] = leg->ankle[2];
		lrg_dyn_quat_rotate (self->parts[leg->foot].rest, off, off);
		_living_quat_between (y, x, down, ahead, turn);
		lrg_dyn_quat_rotate (turn, off, off);
		v3_add (ankle, off, -1.0f, sole);
		{
			/* where the joints are to be a step later, for the speed they are to have */
			const gint joints[3] = { leg->thigh, leg->shank, leg->foot };
			gfloat     then[3][4];
			gfloat     later[3];
			gfloat     step[3];

			v3_add (sole, self->up, drawn * dt, later);
			_living_place_foot (self, i, hip, later, down, ahead, 350.0f, 18.0f);
			for (k = 0; k < 3; k++)
				memcpy (then[k], self->parts[joints[k]].aim, sizeof then[k]);
			_living_place_foot (self, i, hip, sole, down, ahead, 350.0f, 18.0f);
			for (k = 0; k < 3; k++)
			{
				LivingPart *part = &self->parts[joints[k]];

				_living_quat_conj (part->aim, turn);
				lrg_dyn_quat_mul (then[k], turn, turn);
				_living_quat_vector (turn, step);
				v3_add (part->torque, step, part->damp / dt, part->torque);
			}
		}
		_living_hold (self, (guint) leg->foot, 60.0f, 4.0f);
	}
	for (i = 0; i < 2; i++)
	{
		gfloat arm[3];

		v3_add (self->ahead, side, i == 0 ? -0.7f : 0.7f, arm);
		v3_add (arm, self->up, -0.9f, arm);
		v3_unit (arm);
		_living_point_arm (self, i, arm, NULL, 0.5f, 50.0f);
	}
}
