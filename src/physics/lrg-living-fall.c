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

#include "../core/lrg-detmath-private.h"
#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

/* how arms meet the ground: they brake just before they are there (Tan et al. 2006), and bend from
 * some 30 degrees to 90 and more; angles and times are guesses */
#define ARM_LENGTH  (0.55f)     /* m from the shoulder to the palm */
#define BRAKES_FOR  (0.25f)     /* s before it is there that the elbow begins to give */
#define ELBOWS_OUT  (0.50f)     /* rad */
#define ELBOWS_GIVE (0.90f)     /* rad more */
/* once something bears him: who has come down on a bed does not hold the pose of a fall, or he sits up
 * again by it (guesses) */
#define LEAST_FALL  (0.6f)      /* m/s down that make it a fall that can end */
#define ENDS_BELOW  (0.4f)      /* of the fastest */
#define EASES_FOR   (0.20f)     /* s until the tension is gone */
#define STAYS_TAUT  (0.12f)     /* of it */

/* Found by a search that rewarded landing on the feet from up to 1.5 m, on floors that
 * bounce and that do not, with the published forces of landings from 0.3 and 0.6 m in the
 * score: fitted to all of that, not measured of anybody. */
#define TOES_FIRST  (0.92f)     /* rad the toes point down in the air; the ankle ends it before */
#define REACH_DOWN  (0.92f)     /* of the leg, hip to ankle: bent, for a straight one is a pole when it meets the ground */
#define REACH_AHEAD (0.0f)      /* m the ankles are ahead of the weight then: behind it, he tips over them */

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
	v3_add (axis, axis, (gfloat) lrg_det_acos (CLAMP ((one * one + length * length - two * two) / (2.0f * one * length), -1.0f, 1.0f)) - 1.0f, axis);
	_living_quat_from (axis, turn);
	v3_add (self->parts[upper].pivot, way, length, fore);
	lrg_dyn_quat_rotate (turn, way, way);
	v3_add (fore, way, -one, fore);
	v3_sub (fore, self->parts[upper].pivot, fore);
	_living_point_arm (self, arm, way, fore, (gfloat) G_PI - (gfloat) lrg_det_acos (CLAMP ((one * one + two * two - length * length) / (2.0f * one * two), -1.0f, 1.0f)), stiff);
}

/* head and neck turn their top to @way, as far as they go */
void
_living_hold_head (LrgLivingBody *self,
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
	gfloat       ahead;
	gfloat       sinks;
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
	ahead = v3_dot (fall, self->ahead);
	sinks = MAX (v3_dot (self->ground, self->up) - v3_dot (self->parts[self->top].v, self->up), 0.0f);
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
		/* ahead of the shoulder, on its way down; outwards, but for a fall ahead: there the hands
		 * meet the ground as wide as the shoulders are */
		v3_add (fall, self->up, -0.75f, way);
		v3_add (way, side, side_of[i] * (0.28f - 0.18f * CLAMP (ahead, 0.0f, 1.0f)), way);
		v3_unit (way);
		/* just before the hand is there the elbows give, so that the arm is a spring and no pole */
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
		_living_point_arm (self, i, way, NULL, ELBOWS_OUT + ELBOWS_GIVE * CLAMP (1.0f - (high - ARM_LENGTH) / MAX (sinks * BRAKES_FOR, 0.01f), 0.0f, 1.0f), 70.0f + 60.0f * much);
	}
	/* the head away from where it goes, once it is a fall; until then it stays level */
	v3_add (self->up, fall, self->state == LRG_LIVING_FALLS ? -1.1f * much : 0.0f, head);
	v3_unit (head);
	_living_hold_head (self, head, 60.0f + 60.0f * much);
}

/* no foot will get there any more */
void
_living_fall (LrgLivingBody *self,
              gfloat         dt)
{
	gfloat fall[3];
	gfloat along;
	gfloat back;
	gfloat taut;
	gfloat sinks;
	gfloat high;

	v3_sub (self->vel, self->ground, fall);
	along = v3_dot (fall, self->ahead);
	sinks = -v3_dot (fall, self->up);
	if (self->since <= dt * 1.5f)
		self->carried = 0.0f;
	if (self->carried > 0.0f || (self->sank > LEAST_FALL && sinks < ENDS_BELOW * self->sank))
		self->carried = MIN (self->carried + dt / EASES_FOR, 1.0f);
	taut = 1.0f - (1.0f - STAYS_TAUT) * self->carried;
	carry_all (self, 0.5f * taut);
	/* Knees and hips give.  Who falls back sits down, bent ahead, chin and back round; who falls
	 * ahead comes down on hands and knees, and hardly bends at the hips. */
	back = CLAMP (0.5f - 1.25f * along, 0.0f, 1.0f);
	fold_leg (self, 0, 0.35f + 1.15f * back, 0.65f + 0.85f * back, 55.0f * taut);
	fold_leg (self, 1, 0.25f + 1.15f * back, 0.55f + 0.85f * back, 55.0f * taut);
	curl (self, -0.05f + 0.6f * back, 260.0f * taut);
	_living_reach_ground (self, taut);
	high = _living_height (self);
	if (self->since > 0.25f && v3_length (self->vel) < 0.25f && (high < 0.55f * self->high || self->carried >= 1.0f))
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
		/* arms are let go of: a forearm that stands upright else stays there, held by next to nothing */
		const gboolean arm = part->role == ROLE_UPPER_ARM || part->role == ROLE_UPPER_ARM_R || part->role == ROLE_FOREARM || part->role == ROLE_FOREARM_R;
		const gfloat   loose = part->role == ROLE_TRUNK ? 60.0f : part->role >= ROLE_THIGH ? 12.0f : arm ? 5.0f * give : 5.0f;

		if (part->muscle == NULL)
			continue;
		memset (part->torque, 0, sizeof part->torque);
		_living_hold (self, i, loose * (0.3f + give), 0.12f * loose + 0.3f);
	}
}

/* in the air: feet under where the weight will be, legs straight, toes first */
void
_living_fly (LrgLivingBody *self,
             gfloat         dt)
{
	gfloat side[3];
	gfloat way[3];
	guint  i;

	carry_all (self, 1.0f);
	v3_cross (self->ahead, self->up, side);
	v3_sub (self->vel, self->ground, way);
	v3_level (way, self->up);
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

		/* the ankle under where the weight will be, as far down as the leg goes */
		v3_add (self->com, way, 0.22f, ankle);
		v3_add (ankle, side, i == 0 ? -0.11f : 0.11f, ankle);
		v3_add (ankle, self->ahead, REACH_AHEAD, ankle);
		v3_add (ankle, self->up, v3_dot (hip, self->up) - v3_dot (ankle, self->up) - REACH_DOWN * leg->reach, ankle);
		/* and the toes first */
		for (k = 0; k < 3; k++)
		{
			down[k] = self->up[k] * (gfloat) lrg_det_cos (TOES_FIRST) + self->ahead[k] * (gfloat) lrg_det_sin (TOES_FIRST);
			ahead[k] = self->ahead[k] * (gfloat) lrg_det_cos (TOES_FIRST) - self->up[k] * (gfloat) lrg_det_sin (TOES_FIRST);
		}
		off[0] = leg->ankle[0];
		off[1] = leg->ankle[1] + leg->half[1];
		off[2] = leg->ankle[2];
		lrg_dyn_quat_rotate (self->parts[leg->foot].rest, off, off);
		_living_quat_between (y, x, down, ahead, turn);
		lrg_dyn_quat_rotate (turn, off, off);
		v3_add (ankle, off, -1.0f, sole);
		_living_place_foot (self, i, hip, sole, down, ahead, 350.0f, 18.0f);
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
