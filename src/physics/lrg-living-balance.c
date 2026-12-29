/* lrg-living-balance.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Staying up.  Somebody who stands is an upside down pendulum: with the centre of mass at
 * x, h above the ground and moving with v, it comes to rest over the point x + v sqrt (h / g),
 * the capture point (Pratt, Carff, Drakunov, Goswami 2006).  As long as that is within the
 * feet the ankles do: the pressure under the feet goes past it and pushes the body back.
 * Further out a foot has to go there, and when that one stands, and the point has run on,
 * the next.
 *
 * The ground gives what the feet ask of it, and no more than its friction: a force and the
 * place it presses at, for each foot.  What each joint of a leg has to give for it is that
 * force times its arm, less the weight of what is below.  Whether the muscles have as much
 * is their matter.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

/* Found by searches: standing and landing by one that rewarded staying up and coming to rest, steps
 * (EARLY to CROSS_AHEAD, HIPS_TURN, the swing) by one that rewarded moving as 17 recorded people did in
 * 663 pushes (Chatagnon et al. 2023, Zenodo 10512652, CC BY 4.0).  Fitted, and good together only. */
#define BACK (5.451f)     /* how far past the point of rest the pressure goes, 1/s */
#define HIGH_STIFF (72.78f)    /* 1/s2, back to the height of standing */
#define HIGH_DAMP   (23.24f)    /* 1/s */
#define TRUNK_STIFF (162.2f)    /* N m/rad */
#define TRUNK_DAMP  (60.25f)    /* N m s/rad */
#define OUTSIDE     (0.03321f)    /* m the point of rest may be outside of the feet before a step */
#define EARLY       (0.04449f)    /* m inside of the edge of the feet, where he steps already if he goes out */
#define EARLY_SPEED (0.12f)     /* faster than that, m/s */
#define LIFT_TIME (0.004993f)     /* s a foot goes up before it travels */
#define SWING_TIME  (0.3847f)   /* s of a step */
#define SWING_STIFF (3611.0f)   /* N m/rad of the leg that swings */
#define SWING_DAMP (78.2f)    /* N m s/rad */
#define STEP_PAST (0.01053f) /* m a step goes past where it has to */
#define STEP_ASIDE  (0.15f)   /* m to its own side */
#define STEP_APART (0.1163f)     /* m between the feet at least */
#define WIDE        (0.4822f)     /* m between the feet, from which on */
#define PAST_IT     (0.1181f)     /* a foot goes only so far past the weight, m */
#define CROSS_OVER  (0.6737f)     /* m past the other foot that a leg may cross to */
#define CROSS_MORE  (0.1226f)     /* m further than the weight goes */
#define AHEAD_FROM  (9.0f)     /* m ahead of the other foot, from which on it can be in line with it */
#define AHEAD_ASIDE (0.03f)     /* m beside the weight, on its own side, that it lands there */
#define CROSS_FROM  (0.1499f)     /* m that it has to be past it, to cross and not to stay beside */
#define CROSS_ROUND (0.2727f)     /* m ahead of that foot, or behind it, that it goes round it */
#define CROSS_LANDS (0.5114f)     /* the same where it comes down */
#define CROSS_AHEAD (0.05521f)     /* m that the weight has to go ahead for it to be in front */
#define SAME_AGAIN  (0.0f)      /* of cost for the foot that has just come down */
#define LOADED      (0.1606f)     /* of cost that a leg that bears everything has to be freed first */
#define SOLE_STIFF (0.2411f)   /* N m/rad that keep a sole flat */
#define SWING_LEAD  (0.03311f)  /* s the foot is ahead of its path */
#define SWING_HIGH (0.02655f)  /* m the ankle is lifted, besides what the toes need */
#define LEG_STIFF   (158.0f)    /* N m/rad of a leg that bears, besides what it carries */
#define LEG_DAMP    (12.5f)    /* N m s/rad */
#define SWING_SOFT  (0.8729f)   /* 0 for a foot that is fastest at once, 1 for one that starts gently */
#define TOES_CLEAR  (0.05559f)  /* m the toes are over the ground on their way */
#define RAISES (2.225f)       /* how early in a swing they are that high: in a third of it, */
#define SETS (2.103f)         /* and how late they come down */
#define DORSI       (0.488f)      /* rad an ankle bends up from a right angle */
#define LAND_BEND   (0.20f)     /* m the legs give in a landing from 0.3 m, by the energy more from higher: fitted, the forces of people in the score */
#define LAND_MOST   (2.0f)      /* times that at the most, as from 0.6 m */
#define LAND_HOLD   (0.484f)    /* of the holding of a leg, while it brakes a landing: fitted with it */
#define LAND_STEP   (0.35f)     /* m of need from which on a step is worth more than both legs braking: fitted with them */
#define HIPS_TURN   (0.5207f)     /* rad that it is asked for; 20 degrees come of it, as in the recordings */
#define HIPS_TURN_IN (0.03f)    /* s (a guess) */
#define REACHES     (0.9812f)    /* of the leg, that it is straight when it lands */
#define LOWERS_FOR  (0.1715f)     /* s in which the hips come down for that, */
#define LOWERS_LAST (0.111f)     /* and before it (guesses) */
#define HASTE       (0.8f)      /* s less for each m/s, */
#define HASTE_FROM  (0.3f)     /* that he is faster than so many m/s when it begins (guesses between two studies) */
#define SWING_LEAST (0.18f)     /* s */
/* The same of a step backwards: fitted to blows of 0.2 s from the front, with 0.2 s in the air for one
 * of 0.1 s (Hasegawa et al. 2021).  s, m, shares of a swing, of the leg, rad as above. */
#define BACK_TIME   (0.294f)
#define BACK_CLEAR  (0.05836f)
#define BACK_RAISES (4.438f)
#define BACK_SETS   (4.511f)
#define BACK_LOWERS (1.19f)      /* how far hips come down for it, by that of other steps */
#define BACK_AGAIN  (0.2915f)     /* s of one right after another */
#define BACK_PAST   (0.03055f)
#define BACK_ASIDE  (0.1233f)
#define BACK_LONGEST (0.4355f)
#define BACK_LEAN   (0.07598f)     /* rad the trunk bends ahead meanwhile */
#define SWING_AGAIN (0.3619f)     /* s of a step that has to come right after another */
#define CLOSE_TIME  (0.3f)     /* s the other foot takes that follows; people 0.4 to 0.5: slower, ours falls more often */
#define CLOSE_APART (0.2793f)     /* m beside the first it lands; people 0.19 */
#define CLOSE_NEAR  (0.1395f)     /* m the weight may be ahead of the first or behind, for it to land just beside */
#define CLOSE_OUT   (0.009725f)     /* m the weight may be from between the two when it lands */
#define CLOSE_WAITS (1.0f)      /* s until he gives that up, and stands as he does (a guess) */
#define CALM_TIME   (0.3562f)   /* s of a step in peace */
#define SHIFT_TIME  (0.6711f)      /* s the weight takes to go over one foot in peace */
#define SHIFTED     (0.04566f)  /* m the weight may be from the foot that stays when the other is lifted in peace */
#define LANDS_FROM  (0.5045f)      /* share of a step from which touching the ground is landing */
#define STOOP       (0.2336f)   /* rad bent over, by how low the hips are */

/* arms of somebody who steps, all by how much is missing */
#define ARM_TIME (0.06939f)        /* s until they go the way the step wants */
#define ARM_AHEAD (0.30f)       /* rad, nearly, of the one across from the leg that steps */
#define ARM_BACK (0.25f)        /* of the one beside it */
#define ARM_OUT (0.20f)         /* of both, to the sides */
#define ARM_AGAINST (0.4f)      /* by the m that are missing */
#define ARM_ELBOW (0.15f)       /* rad that elbows bend more */

/* how far the legs stand short of straight */
#define KNEES (0.999f)
#define STRAIGHTENS (1.0f)      /* of the height that is missing, in the angles that the leg is held at */
#define STRAIGHT_BY (2.0f)      /* by the share of the weight that it bears: one that bears nothing would push him over */
/* of the leg, how far a step goes */
#define LONGEST (0.6091f)

/* How wrongly one feels where one is, m and s, so that the pressure under the feet wanders as
 * it did under 14 people of 20 to 35 on a force plate (Santos and Duarte 2016). */
#define SWAY_WANDERS (6.0f)
#define SWAY_SMOOTH (1.5f)
#define SWAY_AHEAD (0.0035f)
#define SWAY_ASIDE (0.001f)

/* rad the trunk is off the vertical */
static gfloat tilt_of (LrgLivingBody *self);

/* ==========================================================================
 * Feet
 * ========================================================================== */

void
_living_feel_feet (LrgLivingBody *self,
                   gfloat         dt)
{
	guint i;
	guint k;

	_living_touch_self (self, dt);
	/* a bed bears who is still about to step: how fast he came is asked for before it is a fall */
	self->sank = MAX (self->sank * (1.0f - dt / (dt + 0.5f)), -v3_dot (self->vel, self->up));
	memset (self->ground, 0, sizeof self->ground);
	k = 0;
	for (i = 0; i < 2; i++)
	{
		LivingLeg         *leg = &self->legs[i];
		const LivingPart  *foot = &self->parts[leg->foot];
		LrgDynamicsContact contacts[8];
		gfloat             grips[8];
		gfloat             sole[3] = { 0.0f, -leg->half[1], 0.0f };
		const gfloat       x[3] = { 1.0f, 0.0f, 0.0f };
		gfloat             turn[4];
		guint              n;
		guint              c;

		lrg_dyn_quat_rotate (foot->q, sole, sole);
		v3_add (foot->at, sole, 1.0f, leg->sole);
		_living_quat_conj (foot->rest, turn);
		lrg_dyn_quat_mul (foot->q, turn, turn);
		lrg_dyn_quat_rotate (turn, x, leg->ahead);
		v3_level (leg->ahead, self->up);
		if (!v3_unit (leg->ahead))
			memcpy (leg->ahead, self->ahead, sizeof leg->ahead);
		leg->force = 0.0f;
		leg->down = FALSE;
		leg->ground = LRG_DYNAMICS_WORLD_BODY;
		memcpy (leg->normal, self->up, sizeof leg->normal);
		memset (leg->under, 0, sizeof leg->under);
		n = lrg_dyn_get_body_contacts (self->world, foot->body, contacts, grips, G_N_ELEMENTS (contacts));
		for (c = 0; c < n; c++)
		{
			const gfloat sign = contacts[c].body_a == foot->body ? -1.0f : 1.0f;
			const guint  other = contacts[c].body_a == foot->body ? contacts[c].body_b : contacts[c].body_a;
			gfloat       normal[3] = { sign * contacts[c].normal[0], sign * contacts[c].normal[1], sign * contacts[c].normal[2] };
			guint        p;

			for (p = 0; p < self->n && self->parts[p].body != other; p++)
				;
			if (p < self->n || v3_dot (normal, self->up) < 0.5f)
				continue;
			if (!leg->down || contacts[c].normal_impulse > leg->force)
			{
				gfloat w[3] = { 0.0f, 0.0f, 0.0f };
				gfloat at[3];

				memcpy (leg->normal, normal, sizeof leg->normal);
				leg->grip = grips[c];
				leg->ground = other;
				if (other != LRG_DYNAMICS_WORLD_BODY && lrg_dynamics_world_get_linear_velocity (self->world, other, leg->under, NULL)
				    && lrg_dynamics_world_get_angular_velocity (self->world, other, w, NULL)
				    && lrg_dynamics_world_get_position (self->world, other, at, NULL))
				{
					v3_sub (leg->sole, at, at);
					v3_cross (w, at, w);
					v3_add (leg->under, w, 1.0f, leg->under);
				}
			}
			leg->down = TRUE;
			leg->force += contacts[c].normal_impulse / dt;
		}
		if (leg->down)
		{
			v3_add (self->ground, leg->under, 1.0f, self->ground);
			k++;
		}
	}
	if (k > 1)
		for (i = 0; i < 3; i++)
			self->ground[i] *= 0.5f;
}

/* @at, near the sole, kept under it, @margin m from its rim, and no further ahead of the
 * ankle than the calf can bear with @share of the weight */
static void
within_sole (LrgLivingBody   *self,
             const LivingLeg *leg,
             gfloat           margin,
             gfloat           share,
             gfloat          *at)
{
	const LivingPart *foot = &self->parts[leg->foot];
	gfloat            side[3];
	gfloat            off[3];
	gfloat            x;
	gfloat            z;
	gfloat            ankle;
	gfloat            aside;
	gfloat            far_on = leg->half[0] - margin;
	gfloat            far_back = leg->half[0] - margin;
	gfloat            out[2] = { leg->half[2] - margin, leg->half[2] - margin };

	v3_cross (leg->ahead, self->up, side);
	v3_sub (foot->pivot, leg->sole, off);
	ankle = v3_dot (off, leg->ahead);
	aside = v3_dot (off, side);
	if (foot->muscle != NULL && share > 0.01f)
	{
		/* No further from the ankle than that can hold.  An ankle is strong for the ball of the
		 * foot, and weak for the heel and still more for the edges: who counts on them there falls
		 * by what is missing. */
		const gfloat load = share * self->mass * self->gravity / 0.92f;
		const gfloat edge = MIN (-foot->muscle->most[2][0], foot->muscle->most[2][1]) / load;

		far_on = MIN (far_on, ankle - foot->muscle->most[0][0] / load);
		far_back = MIN (far_back, foot->muscle->most[0][1] / load - ankle);
		out[0] = MIN (out[0], edge - aside);
		out[1] = MIN (out[1], edge + aside);
	}
	v3_sub (at, leg->sole, off);
	far_back = MAX (far_back, 0.0f);
	x = CLAMP (v3_dot (off, leg->ahead), -far_back, MAX (far_on, -far_back));
	z = CLAMP (v3_dot (off, side), -MAX (out[0], 0.0f), MAX (out[1], 0.0f));
	v3_add (leg->sole, leg->ahead, x, at);
	v3_add (at, side, z, at);
}

/* The point of what the feet cover that is nearest to @at, and how much of the weight
 * each has then. */
static void
press_at (LrgLivingBody *self,
          const gfloat  *at,
          gfloat         margin,
          gfloat        *shares,
          gfloat         where[2][3],
          gfloat        *sum)
{
	LivingLeg *l = &self->legs[0];
	LivingLeg *r = &self->legs[1];
	gfloat     way[3];
	gfloat     off[3];
	gfloat     rest[3];
	gfloat     length;
	gfloat     share;
	guint      i;
	guint      k;

	if (l->load + r->load <= 0.0f)
	{
		shares[0] = shares[1] = 0.0f;
		memcpy (where[0], l->sole, sizeof where[0]);
		memcpy (where[1], r->sole, sizeof where[1]);
		memcpy (sum, self->com, 3 * sizeof *sum);
		return;
	}
	v3_sub (r->sole, l->sole, way);
	v3_level (way, self->up);
	v3_sub (at, l->sole, off);
	length = v3_dot (way, way);
	share = length > 1e-4f ? CLAMP (v3_dot (off, way) / length, 0.0f, 1.0f) : 0.5f;
	/* one that is being lifted has no more than it is let have */
	share = CLAMP (share, 1.0f - l->load, r->load);
	shares[0] = 1.0f - share;
	shares[1] = share;
	/* what is left over both have to turn to */
	v3_add (off, way, -share, rest);
	v3_level (rest, self->up);
	memset (sum, 0, 3 * sizeof *sum);
	for (i = 0; i < 2; i++)
	{
		v3_add (self->legs[i].sole, rest, 1.0f, where[i]);
		within_sole (self, &self->legs[i], margin, shares[i], where[i]);
		for (k = 0; k < 3; k++)
			sum[k] += shares[i] * where[i][k];
	}
}

void
_living_place_foot (LrgLivingBody *self,
                    guint          index,
                    const gfloat  *hip,
                    const gfloat  *sole,
                    const gfloat  *normal,
                    const gfloat  *ahead,
                    gfloat         stiff,
                    gfloat         damp)
{
	LivingLeg       *leg = &self->legs[index];
	const gfloat     x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat     y[3] = { 0.0f, 1.0f, 0.0f };
	gfloat           foot[4];
	gfloat           thigh[4];
	gfloat           shank[4];
	gfloat           ankle[3];
	gfloat           way[3];
	gfloat           knee[3];
	gfloat           bend[3];
	gfloat           off[3];
	gfloat           length;
	gfloat           along;
	gfloat           out;

	/* the foot flat on it, and from there where the ankle is */
	_living_quat_between (y, x, normal, ahead, foot);
	off[0] = leg->ankle[0];
	off[1] = leg->ankle[1] + leg->half[1];
	off[2] = leg->ankle[2];
	lrg_dyn_quat_rotate (self->parts[leg->foot].rest, off, off);
	lrg_dyn_quat_rotate (foot, off, off);
	v3_add (sole, off, 1.0f, ankle);
	v3_sub (ankle, hip, way);
	length = CLAMP (v3_length (way), 0.35f * leg->reach, 0.998f * leg->reach);
	if (!v3_unit (way))
		return;
	/* the knee goes where the toes point */
	memcpy (bend, ahead, sizeof bend);
	v3_level (bend, way);
	if (!v3_unit (bend))
		memcpy (bend, self->ahead, sizeof bend);
	along = (leg->upper * leg->upper - leg->lower * leg->lower + length * length) / (2.0f * length);
	out = sqrtf (MAX (leg->upper * leg->upper - along * along, 0.0f));
	v3_add (hip, way, along, knee);
	v3_add (knee, bend, out, knee);
	v3_sub (knee, hip, off);
	_living_quat_between (leg->thigh_way, x, off, ahead, thigh);
	v3_add (hip, way, length, ankle);
	v3_sub (ankle, knee, off);
	_living_quat_between (leg->shank_way, x, off, ahead, shank);
	_living_aim_world (self, (guint) leg->thigh, thigh);
	/* the knee by the two bones as they are wanted, the ankle by the shank as it is */
	{
		LivingPart *lower = &self->parts[leg->shank];
		gfloat      a[4];
		gfloat      b[4];

		lrg_dyn_quat_mul (thigh, self->parts[leg->thigh].rest, a);
		lrg_dyn_quat_mul (a, lower->frame_a, a);
		lrg_dyn_quat_mul (shank, lower->rest, b);
		lrg_dyn_quat_mul (b, lower->frame_b, b);
		_living_quat_conj (a, a);
		lrg_dyn_quat_mul (a, b, lower->aim);
		lrg_dyn_quat_normalize (lower->aim);
	}
	_living_aim_world (self, (guint) leg->foot, foot);
	_living_hold (self, (guint) leg->thigh, stiff, damp);
	_living_hold (self, (guint) leg->shank, 0.8f * stiff, 0.8f * damp);
	_living_hold (self, (guint) leg->foot, 0.25f * stiff, 0.25f * damp);
}

/* ==========================================================================
 * Steps
 * ========================================================================== */

/* where the ground is under or over @at, from a metre above the soles */
static gboolean
find_ground (LrgLivingBody *self,
             gfloat        *at,
             gfloat        *normal)
{
	const gfloat down[3] = { -2.0f * self->up[0], -2.0f * self->up[1], -2.0f * self->up[2] };
	gfloat       from[3];
	LrgRayHit    hit;

	v3_add (at, self->up, 0.7f, from);
	lrg_ray_hit_reset (&hit);
	if (!lrg_dynamics_world_raycast (self->world, from, down, 1.0f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit))
		return FALSE;
	memcpy (at, hit.point, 3 * sizeof *at);
	if (normal != NULL)
		memcpy (normal, v3_dot (hit.normal, self->up) > 0.4f ? hit.normal : self->up, 3 * sizeof *normal);
	return TRUE;
}

/* where @leg would have to come down, @time from now, with the other one standing: into
 * @to as near to it as it gets; and how far the weight will then be from between the feet */
static gfloat
aim_step (LrgLivingBody *self,
          guint          index,
          const gfloat  *capture,
          gfloat         omega,
          gfloat         time,
          gfloat        *to)
{
	const LivingLeg *other = &self->legs[1 - index];
	const LivingPart *hips = &self->parts[self->role[ROLE_HIPS]];
	const gfloat     side_of = index == 0 ? -1.0f : 1.0f;
	gfloat           press[3];
	gfloat           off[3];
	gfloat           side[3];
	gfloat           from[3];
	gfloat           reach;
	gfloat           high;
	gfloat           x;
	gfloat           z;
	gfloat           past;
	gfloat           far_out;
	gfloat           then[3];

	v3_cross (self->ahead, self->up, side);
	/* the other foot does what it can meanwhile */
	memcpy (press, capture, sizeof press);
	within_sole (self, other, 0.02f, 1.0f, press);
	v3_sub (capture, press, off);
	v3_level (off, self->up);
	v3_add (press, off, (gfloat) lrg_det_exp (omega * time), to);
	memcpy (then, to, sizeof then);
	/* a little past it, and as wide as hips are */
	if (v3_length (self->need) > 0.005f)
		v3_add (to, self->need, self->size * (self->backwards ? BACK_PAST : STEP_PAST) / v3_length (self->need), to);
	v3_add (to, side, side_of * self->size * (self->backwards ? BACK_ASIDE : STEP_ASIDE), to);
	/* not through the other leg */
	v3_sub (to, other->sole, off);
	x = v3_dot (off, self->ahead);
	z = v3_dot (off, side) * side_of;
	/* where the weight itself will be, past the other foot: width would only draw it back */
	v3_sub (then, other->sole, off);
	past = v3_dot (off, side) * side_of;
	if (self->closing)
	{
		/* beside the first, on its own side again, and as far on as he still goes */
		z = MAX (past, (self->size * CLOSE_APART));
		x = v3_dot (off, self->ahead);
		x = fabsf (x) < (self->size * CLOSE_NEAR) ? 0.0f : x - (x < 0.0f ? -self->size * CLOSE_NEAR : (self->size * CLOSE_NEAR));
	}
	else if (!self->again && !self->backwards && x > self->size * AHEAD_FROM && past < self->size * STEP_APART)
	{
		/* It lands ahead of the other foot, so that nothing keeps it from being in one line with it. */
		const gfloat aside = CLAMP (past / (self->size * STEP_APART), 0.0f, 1.0f);

		z = past + self->size * (AHEAD_ASIDE + (STEP_ASIDE - AHEAD_ASIDE) * aside);
	}
	else if (past < -(self->size * CROSS_FROM))
	{
		/* Past it: pushed aside, people do that with the leg that is free, in front or, more often
		 * when it is a hard push, behind (recordings of Chatagnon et al. 2023). */
		z = MAX (past - (self->size * CROSS_MORE), -(self->size * CROSS_OVER));
		x = x > (self->size * CROSS_AHEAD) ? MAX (x, (self->size * CROSS_LANDS)) : MIN (x, -(self->size * CROSS_LANDS));
	}
	else if (self->again && z > self->size * WIDE)
		/* wide enough already: no further out than the weight goes */
		z = MAX (self->size * WIDE, MIN (z, past + self->size * PAST_IT));
	else if (z < (self->size * STEP_APART))
		z = (self->size * STEP_APART);
	v3_add (other->sole, self->ahead, x, to);
	v3_add (to, side, z * side_of, to);
	/* no further than the leg goes from where the hips will be */
	v3_add (hips->at, self->felt_vel, 0.8f * time, from);
	v3_sub (from, other->sole, off);
	high = MAX (v3_dot (off, self->up) - 0.09f, 0.3f);
	reach = (self->backwards ? BACK_LONGEST : LONGEST) * self->legs[index].reach;
	reach = sqrtf (MAX (reach * reach - MIN (high * high, 0.78f * reach * reach), 0.0f));
	v3_sub (to, from, off);
	v3_level (off, self->up);
	far_out = v3_length (off) - reach;
	if (far_out > 0.0f)
	{
		gfloat keep = v3_dot (other->sole, self->up);

		v3_unit (off);
		v3_add (from, off, reach, to);
		v3_add (to, self->up, keep - v3_dot (to, self->up), to);
	}
	/* where the weight is going to be, and how far that is from standing between the two */
	v3_sub (to, other->sole, off);
	v3_level (off, self->up);
	v3_sub (then, other->sole, from);
	v3_level (from, self->up);
	x = v3_dot (off, off);
	x = x > 1e-4f ? CLAMP (v3_dot (from, off) / x, 0.0f, 1.0f) : 0.0f;
	v3_add (from, off, -x, from);
	return MAX (v3_length (from) - 0.04f, 0.0f);
}

/* Backwards people step another way than ahead or aside: soon down again (0.2 s in the air, Hasegawa et
 * al. 2021), and with the foot lifted at once, for the toes hang behind. */
static gboolean
goes_back (LrgLivingBody *self,
           const gfloat  *capture)
{
	gfloat middle[3];
	gfloat way[3];
	gfloat side[3];
	guint  k;

	for (k = 0; k < 3; k++)
		middle[k] = 0.5f * (self->legs[0].sole[k] + self->legs[1].sole[k]);
	v3_cross (self->ahead, self->up, side);
	v3_sub (capture, middle, way);
	return v3_dot (way, self->ahead) < -fabsf (v3_dot (way, side));
}

static void
begin_step (LrgLivingBody *self,
            const gfloat  *capture,
            gfloat         omega)
{
	/* one that has to come right after another goes quicker: in the time that a step takes, what is
	 * missing grows to four times as much */
	const gboolean again = self->steps > 0 && self->follow_time < CLOSE_WAITS;
	/* The faster he goes already, the sooner it has to be there: 0.2 s after a blow of 0.1 s (Hasegawa
	 * et al. 2021), 0.4 after a push of 0.6 (Chatagnon et al. 2023). */
	const gfloat fast = v3_length (self->felt_vel) - HASTE_FROM * self->size / self->pace;
	const gboolean backwards = goes_back (self, capture);
	const gfloat time = self->pace * (backwards ? (again ? BACK_AGAIN : BACK_TIME) : MAX ((again ? SWING_AGAIN : SWING_TIME) - (again ? 0.0f : HASTE * MAX (fast, 0.0f)), MIN (SWING_LEAST, SWING_AGAIN)));
	gfloat       best = G_MAXFLOAT;
	guint  i;

	for (i = 0; i < 2; i++)
	{
		const LivingLeg *leg = &self->legs[i];
		const LivingLeg *other = &self->legs[1 - i];
		const gfloat     weight = MAX (self->mass * self->gravity, 1.0f);
		const gfloat     lift = (self->pace * LIFT_TIME) * CLAMP (0.35f + 1.3f * leg->force / weight, 0.35f, 1.0f);
		const gfloat     can = self->region[self->parts[other->thigh].region];
		gfloat           to[3];
		gfloat           out;
		gfloat           cost;
		gfloat           off[3];

		if (!other->down)
			continue;
		self->again = again;
		self->backwards = backwards;
		out = aim_step (self, i, capture, omega, lift + time, to);
		v3_sub (to, leg->sole, off);
		cost = 4.0f * out + 0.3f * v3_length (off) + lift + LOADED * CLAMP (2.0f * leg->force / weight - 1.0f, 0.0f, 1.0f);
		/* people go left, right, left */
		if (again && self->follow == (gint) (1u - i))
			cost += SAME_AGAIN;
		/* nobody stands on a leg that does not bear */
		if (can < 0.45f)
			cost += 4.0f * (0.45f - can);
		if (cost < best)
		{
			best = cost;
			self->swing = (gint) i;
			self->swing_lift = lift;
			memcpy (self->swing_to, to, sizeof self->swing_to);
		}
	}
	if (best == G_MAXFLOAT)
		return;
	self->again = again;
	self->shift = -1;
	self->swing_time = 0.0f;
	self->swing_calm = FALSE;
	self->swing_off = self->crossing = self->closing = FALSE;
	self->swing_aimed = FALSE;
	self->swing_dropped = FALSE;
	self->swing_done = 0.0f;
	self->swing_all = self->swing_lift + time;
	memcpy (self->swing_from, self->legs[self->swing].sole, sizeof self->swing_from);
	_living_set_state (self, LRG_LIVING_STEPS);
}

/* Quiet again, and the feet are where they landed: one of them goes beside the other.  The
 * weight goes over the one that stays first, else he would fall to the other side. */
static void
stand_better (LrgLivingBody *self,
              gfloat         dt)
{
	const LivingLeg *l = &self->legs[0];
	const LivingLeg *r = &self->legs[1];
	gfloat           side[3];
	gfloat           way[3];
	gfloat           x;
	gfloat           z;
	guint            i;

	if (!l->down || !r->down || self->low > 0.0f || v3_length (self->need) > 0.0f || v3_length (self->vel) > (self->shift >= 0 ? 0.40f : 0.18f))
	{
		self->steady = 0.0f;
		self->shift = -1;
		return;
	}
	self->steady += dt;
	if (self->steady < (self->turn_wish != 0.0f ? 0.05f : 0.45f) || self->region[LRG_LIVING_REGION_LEG_L] < 0.45f || self->region[LRG_LIVING_REGION_LEG_R] < 0.45f)
		return;
	v3_cross (self->ahead, self->up, side);
	v3_sub (r->sole, l->sole, way);
	x = v3_dot (way, self->ahead);
	z = v3_dot (way, side);
	if (self->shift < 0)
	{
		if (self->turn_wish == 0.0f && fabsf (x) < 0.09f * self->size && z > 0.12f * self->size && z < 0.30f * self->size)
			return;
		/* onto the one that bears more */
		self->shift = l->force < r->force ? 1 : 0;
		self->shifted = 0.0f;
		self->steady = 0.45f;
	}
	i = (guint) (1 - self->shift);
	v3_sub (self->felt_com, self->legs[self->shift].sole, way);
	v3_add (way, self->felt_vel, 0.3f, way);
	v3_level (way, self->up);
	/* over it, or the other one bears nothing any more */
	if (v3_length (way) > (self->size * SHIFTED) && self->steady < 0.45f + 2.0f
	    && !(self->legs[i].force < 0.12f * self->mass * self->gravity && v3_length (way) < 2.0f * self->size * SHIFTED))
		return;
	self->shift = -1;
	self->steady = 0.0f;
	self->swing = (gint) i;
	self->swing_lift = (self->pace * LIFT_TIME);
	self->swing_time = 0.0f;
	self->swing_off = self->crossing = FALSE;
	self->swing_aimed = FALSE;
	self->swing_dropped = FALSE;
	self->swing_done = 0.0f;
	self->swing_calm = TRUE;
	self->missing = 0.0f;
	self->swing_all = (self->pace * LIFT_TIME) + (self->pace * CALM_TIME);
	memcpy (self->swing_from, self->legs[i].sole, sizeof self->swing_from);
	v3_add (self->legs[1 - i].sole, side, self->size * (i == 0 ? -0.2f : 0.2f), self->swing_to);
	_living_set_state (self, LRG_LIVING_STEPS);
}

void
_living_step_beside (LrgLivingBody *self,
                     guint          leg)
{
	const LivingLeg *other = &self->legs[1 - leg];
	gfloat           side[3];

	v3_cross (self->ahead, self->up, side);
	self->swing = (gint) leg;
	self->shift = -1;
	self->swing_lift = (self->pace * LIFT_TIME);
	self->swing_time = 0.0f;
	self->swing_off = self->crossing = FALSE;
	self->swing_aimed = FALSE;
	self->swing_dropped = FALSE;
	self->swing_done = 0.0f;
	self->swing_calm = FALSE;
	self->missing = 0.0f;
	self->swing_all = (self->pace * LIFT_TIME) + (self->pace * SWING_TIME);
	self->crouch = self->turn_wish = self->lost = self->worry = 0.0f;
	memset (self->lean, 0, sizeof self->lean);
	memset (self->need, 0, sizeof self->need);
	memcpy (self->swing_from, self->legs[leg].sole, sizeof self->swing_from);
	v3_add (other->sole, side, self->size * (leg == 0 ? -0.2f : 0.2f), self->swing_to);
	/* as low and as bent as he is, and up from there */
	self->low = 0.5f;
	self->stooped = tilt_of (self);
	self->lean[0] = self->stooped;
	_living_set_state (self, LRG_LIVING_STEPS);
}

/* The second half of a recovery.  The foot behind leaves when the weight travels over the one that
 * caught him, and comes beside it (recordings of Chatagnon et al. 2023: from 0.1 s before that one
 * lands to 0.05 after). */
static void
close_up (LrgLivingBody *self,
          const gfloat  *capture,
          gfloat         omega)
{
	const guint      index = (guint) self->follow;
	const LivingLeg *first = &self->legs[1 - index];
	const LivingLeg *leg = &self->legs[index];
	gfloat           side[3];
	gfloat           now[3];
	gfloat           then[3];
	gfloat           to[3];
	gfloat           out;

	if (!first->down)
		return;
	/* He may if his weight will be between the two when it lands, and if they are nearer to each
	 * other then.  Not only when he is over the first: two straight legs far apart do not let him
	 * get there. */
	self->closing = TRUE;
	out = aim_step (self, index, capture, omega, self->pace * (LIFT_TIME + CLOSE_TIME), to);
	v3_cross (self->ahead, self->up, side);
	v3_sub (leg->sole, first->sole, now);
	v3_sub (to, first->sole, then);
	v3_level (now, self->up);
	v3_level (then, self->up);
	/* or if he can stand on the first alone as long as he likes */
	{
		gfloat press[3];

		memcpy (press, capture, sizeof press);
		within_sole (self, first, 0.02f, 1.0f, press);
		v3_sub (capture, press, press);
		v3_level (press, self->up);
		if (v3_length (press) < 0.005f)
			out = 0.0f;
	}
	if (out > self->size * CLOSE_OUT || (v3_length (then) > v3_length (now) - 0.05f * self->size && v3_dot (now, side) * (index == 0 ? -1.0f : 1.0f) > 0.1f * self->size))
	{
		self->closing = FALSE;
		return;
	}
	self->swing = self->follow;
	self->shift = -1;
	self->swing_lift = self->pace * LIFT_TIME;
	self->swing_time = 0.0f;
	self->swing_calm = FALSE;
	self->swing_off = self->crossing = FALSE;
	self->swing_aimed = FALSE;
	self->swing_dropped = FALSE;
	self->swing_done = 0.0f;
	self->missing = 0.0f;
	self->swing_all = self->pace * (LIFT_TIME + CLOSE_TIME);
	memcpy (self->swing_from, leg->sole, sizeof self->swing_from);
	memcpy (self->swing_to, to, sizeof self->swing_to);
	_living_set_state (self, LRG_LIVING_STEPS);
}

static void
end_step (LrgLivingBody *self)
{
	const guint which = (guint) MAX (self->swing, 0);

	self->follow = self->closing || self->swing_calm || self->swing_dropped || self->turn_wish != 0.0f ? -1 : (gint) (1u - which);
	self->follow_time = 0.0f;
	self->closing = FALSE;

	/* half of a turn of one foot is that of both */
	self->turn_wish -= 0.5f * CLAMP (self->turn_wish, -0.75f, 0.75f);
	if (fabsf (self->turn_wish) < 0.12f)
		self->turn_wish = 0.0f;
	self->swing = -1;
	self->steps++;
	g_signal_emit_by_name (self, "stepped", which, self->legs[which].force);
	_living_set_state (self, LRG_LIVING_STANDS);
}

/* ==========================================================================
 * All of it
 * ========================================================================== */

/* a number from a normal distribution, nearly, the same for the same @seed */
static gfloat
draw (guint seed)
{
	gfloat sum = 0.0f;
	guint  i;

	for (i = 0; i < 4; i++)
	{
		seed = seed * 1664525u + 1013904223u + i;
		seed ^= seed >> 15;
		seed *= 2246822519u;
		seed ^= seed >> 13;
		sum += (gfloat) (seed >> 8) / 16777216.0f - 0.5f;
	}
	return sum * 1.7320508f;
}

/* Nobody feels exactly where they are.  Who corrects what is not so, sways. */
void
_living_sway (LrgLivingBody *self,
              gfloat         dt)
{
	const gfloat keeps = (gfloat) lrg_det_exp (-dt / SWAY_WANDERS);
	const gfloat sizes[2] = { SWAY_AHEAD, SWAY_ASIDE };
	gfloat       side[3];
	guint        k;

	v3_cross (self->ahead, self->up, side);
	for (k = 0; k < 2; k++)
	{
		/* wanders, and is noticed by and by */
		self->sway_at[1][k] = keeps * self->sway_at[1][k] + sizes[k] * sqrtf (1.0f - keeps * keeps) * draw (2u * self->sway_seed + k);
		self->sway_at[0][k] += (self->sway_at[1][k] - self->sway_at[0][k]) * dt / (dt + SWAY_SMOOTH);
		v3_add (self->felt_com, k == 0 ? self->ahead : side, self->sway * self->sway_at[0][k], self->felt_com);
	}
	self->sway_seed = (self->sway_seed + 1u) & (guint) G_MAXINT;
}

/* arms, trunk and head: towards the pose, and bearing themselves */
static void
hold_upper (LrgLivingBody *self)
{
	guint i;

	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];

		if (part->muscle == NULL || part->role >= ROLE_THIGH)
			continue;
		memcpy (part->aim, part->wanted, sizeof part->aim);
		_living_carry (self, i, NULL, NULL, 0.0f, part->torque);
		switch (part->role)
		{
		case ROLE_TRUNK:
			if (self->flinch.now > 0.0f)
			{
				/* the back turns and bends with it */
				const gfloat bend[3] = { 0.30f * self->flinch.now * CLAMP (self->flinch.twist, -0.8f, 0.8f), 0.0f, -0.35f * self->flinch.now * MIN (self->flinch.bend, 0.8f) };
				gfloat       turn[4];

				_living_quat_from (bend, turn);
				lrg_dyn_quat_mul (part->aim, turn, part->aim);
			}
			_living_hold (self, i, 900.0f, 60.0f);
			break;
		case ROLE_NECK:
		case ROLE_HEAD:
			_living_hold (self, i, 60.0f, 4.0f);
			break;
		case ROLE_UPPER_ARM:
		case ROLE_UPPER_ARM_R:
			_living_hold (self, i, 40.0f, 4.0f);
			break;
		case ROLE_FOREARM:
		case ROLE_FOREARM_R:
			_living_hold (self, i, 20.0f, 1.5f);
			break;
		case ROLE_HAND:
		case ROLE_HAND_R:
		case ROLE_HIPS:
		case ROLE_THIGH:
		case ROLE_THIGH_R:
		case ROLE_SHANK:
		case ROLE_SHANK_R:
		case ROLE_FOOT:
		case ROLE_FOOT_R:
		case N_ROLES:
		default:
			_living_hold (self, i, 6.0f, 0.4f);
			break;
		}
	}
}

/* the turn from the bind pose that the trunk has, less the one it is to have */
static void
feel_trunk (LrgLivingBody *self,
            gfloat        *off,
            gfloat        *speed)
{
	const gint   which[2] = { self->role[ROLE_HIPS], self->top };
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat bent = self->lean[0] + 0.6f * self->flinch.now * self->flinch.bend;
	gfloat       upright[4];
	gfloat       tilt[3];
	gfloat       lean[4];
	gfloat       side[3];
	guint        i;

	v3_cross (self->ahead, self->up, side);
	_living_quat_between (y, x, self->up, self->ahead, upright);
	{
		const gfloat turned = self->flinch.now * self->flinch.twist + self->hips_turn;
		const gfloat about[3] = { turned * self->up[0], turned * self->up[1], turned * self->up[2] };

		_living_quat_from (about, lean);
		lrg_dyn_quat_mul (lean, upright, upright);
	}
	/* bent ahead is a turn about the left */
	tilt[0] = -side[0] * bent + self->ahead[0] * self->lean[1];
	tilt[1] = -side[1] * bent + self->ahead[1] * self->lean[1];
	tilt[2] = -side[2] * bent + self->ahead[2] * self->lean[1];
	_living_quat_from (tilt, lean);
	lrg_dyn_quat_mul (lean, upright, upright);
	_living_quat_conj (upright, upright);
	memset (off, 0, 3 * sizeof *off);
	memset (speed, 0, 3 * sizeof *speed);
	for (i = 0; i < 2; i++)
	{
		const LivingPart *part = &self->parts[which[i]];
		gfloat            turn[4];
		gfloat            one[3];

		_living_quat_conj (part->rest, turn);
		lrg_dyn_quat_mul (part->q, turn, turn);
		lrg_dyn_quat_mul (turn, upright, turn);
		_living_quat_vector (turn, one);
		v3_add (off, one, 0.5f, off);
		v3_add (speed, part->w, 0.5f, speed);
	}
}

/* A leg in the air.  Its ankle goes from where it left the ground to where it is to land;
 * the foot is as level as an ankle bends and points down for the rest, and all of it is
 * lifted by what the toes need to get past the ground. */
static void
swing_leg (LrgLivingBody *self,
           guint          index,
           gfloat         scale,
           gfloat         dt)
{
	LivingLeg       *leg = &self->legs[index];
	const LivingPart *foot = &self->parts[leg->foot];
	const LivingPart *hips = &self->parts[self->role[ROLE_HIPS]];
	const gint        joints[3] = { leg->thigh, leg->shank, leg->foot };
	const gfloat      x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat      y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat      t = CLAMP ((self->swing_time + SWING_LEAD - self->swing_lift) / MAX (self->swing_all - self->swing_lift, 0.05f), 0.0f, 1.0f);
	const gfloat      s = (1.0f - SWING_SOFT) * (gfloat) lrg_det_sin (0.5f * (gfloat) G_PI * t) + SWING_SOFT * t * t * (3.0f - 2.0f * t);
	const gfloat      late = MAX (self->swing_time - self->swing_all, 0.0f);
	gfloat            to[3];
	gfloat            normal[3];
	gfloat            toes[3];
	gfloat            hip[3];
	gfloat            local[3];
	gfloat            off[3];
	gfloat            ankle[3];
	gfloat            sole[3];
	gfloat            down[3];
	gfloat            ahead[3];
	gfloat            turn[4];
	gfloat            floor_at;
	gfloat            pitch = 0.0f;
	guint             i;
	guint             k;

	/* off now: from here */
	if (!self->swing_aimed)
		memcpy (self->swing_from, foot->pivot, sizeof self->swing_from);
	{
		/* the toes point where he wants to turn */
		const gfloat turned = CLAMP (self->turn_wish, -0.75f, 0.75f) * t;
		const gfloat about[3] = { turned * self->up[0], turned * self->up[1], turned * self->up[2] };

		_living_quat_from (about, turn);
		lrg_dyn_quat_rotate (turn, self->ahead, toes);
	}
	v3_add (self->parts[leg->thigh].pivot, hips->v, dt, hip);
	local[0] = leg->ankle[0];
	local[1] = leg->ankle[1] + leg->half[1];
	local[2] = leg->ankle[2];
	lrg_dyn_quat_rotate (foot->rest, local, local);

	/* where the ankle is then, and now */
	memcpy (to, self->swing_to, sizeof to);
	memcpy (normal, self->up, sizeof normal);
	(void) find_ground (self, to, normal);
	floor_at = v3_dot (to, self->up);
	_living_quat_between (y, x, normal, toes, turn);
	lrg_dyn_quat_rotate (turn, local, off);
	v3_add (to, off, 1.0f, to);
	for (k = 0; k < 3; k++)
		ankle[k] = self->swing_from[k] + (to[k] - self->swing_from[k]) * s;
	{
		/* round the other foot and not through it, on the side where it is already */
		const LivingLeg *other = &self->legs[1 - index];
		gfloat           side[3];
		gfloat           at[2][3];
		gfloat           z[2];

		v3_cross (self->ahead, self->up, side);
		v3_sub (self->swing_from, other->sole, at[0]);
		v3_sub (to, other->sole, at[1]);
		z[0] = v3_dot (at[0], side);
		z[1] = v3_dot (at[1], side);
		if (z[0] * z[1] < 0.0f)
		{
			const gfloat when = z[0] / (z[0] - z[1]);
			const gfloat x_then = v3_dot (at[0], self->ahead) + when * (v3_dot (at[1], self->ahead) - v3_dot (at[0], self->ahead));
			const gfloat way_round = v3_dot (at[1], self->ahead) + 0.5f * v3_dot (at[0], self->ahead) < 0.0f ? -1.0f : 1.0f;

			gfloat now[3];

			/* the hip of that leg comes round with it: thighs do not get past each other else */
			self->hips_turn_to = way_round * (index == 0 ? -HIPS_TURN : HIPS_TURN);
			v3_sub (leg->sole, other->sole, now);
			if (!self->crossing && v3_dot (now, side) * z[1] < 0.0f)
			{
				self->crossing = TRUE;
				self->passing = 0.0f;
				_living_let_legs_pass (self, 0x1ffu);
			}
			v3_add (ankle, self->ahead, way_round * MAX ((self->size * CROSS_ROUND) - way_round * x_then, 0.0f) * (gfloat) lrg_det_sin ((gfloat) G_PI * s), ankle);
		}
	}
	v3_add (ankle, self->up, (self->size * SWING_HIGH) * (gfloat) lrg_det_sin ((gfloat) G_PI * (gfloat) lrg_det_pow (t, 0.7f)) - 0.4f * late, ankle);

	for (i = 0; i < 3; i++)
	{
		gfloat way[3];
		gfloat bend[3];
		gfloat shank[3];
		gfloat length;
		gfloat along;
		gfloat out;
		gfloat short_of;

		/* how far the shank leans ahead with the ankle there */
		v3_sub (ankle, hip, way);
		length = CLAMP (v3_length (way), 0.35f * leg->reach, 0.998f * leg->reach);
		if (!v3_unit (way))
			break;
		memcpy (bend, toes, sizeof bend);
		v3_level (bend, way);
		if (!v3_unit (bend))
			break;
		along = (leg->upper * leg->upper - leg->lower * leg->lower + length * length) / (2.0f * length);
		out = sqrtf (MAX (leg->upper * leg->upper - along * along, 0.0f));
		for (k = 0; k < 3; k++)
			shank[k] = way[k] * (length - along) - bend[k] * out;
		pitch = CLAMP ((gfloat) lrg_det_atan2 (-v3_dot (shank, toes), -v3_dot (shank, self->up)) - DORSI, 0.0f, 1.2f);
		for (k = 0; k < 3; k++)
		{
			down[k] = normal[k] * (gfloat) lrg_det_cos (pitch) + toes[k] * (gfloat) lrg_det_sin (pitch);
			ahead[k] = toes[k] * (gfloat) lrg_det_cos (pitch) - normal[k] * (gfloat) lrg_det_sin (pitch);
		}
		_living_quat_between (y, x, down, ahead, turn);
		lrg_dyn_quat_rotate (turn, local, off);
		v3_add (ankle, off, -1.0f, sole);
		short_of = floor_at + self->size * (self->backwards ? BACK_CLEAR : TOES_CLEAR) * MIN (1.0f, MIN ((self->backwards ? BACK_RAISES : RAISES) * t, (self->backwards ? BACK_SETS : SETS) * (1.0f - t))) - v3_dot (sole, self->up) - leg->half[0] * v3_dot (ahead, self->up);
		if (short_of <= 0.0f || late > 0.0f)
			break;
		v3_add (ankle, self->up, short_of, ankle);
		v3_add (sole, self->up, short_of, sole);
	}
	if (pitch <= 0.0f)
	{
		memcpy (down, normal, sizeof down);
		memcpy (ahead, toes, sizeof ahead);
	}
	_living_place_foot (self, index, hip, sole, down, ahead, SWING_STIFF * scale, SWING_DAMP * scale);

	/* muscles that are to move something do not brake it: they go along at the speed that
	 * is wanted */
	for (k = 0; k < 3; k++)
	{
		LivingPart *part = &self->parts[joints[k]];

		_living_carry (self, (guint) joints[k], NULL, NULL, 0.0f, part->torque);
		if (self->swing_aimed)
		{
			gfloat step[3];
			gfloat speed;

			_living_quat_conj (self->swing_aim[k], turn);
			lrg_dyn_quat_mul (part->aim, turn, turn);
			_living_quat_vector (turn, step);
			speed = v3_length (step) / dt;
			v3_add (part->torque, step, part->damp / dt * MIN (1.0f, 14.0f / MAX (speed, 0.01f)), part->torque);
		}
		memcpy (self->swing_aim[k], part->aim, sizeof self->swing_aim[k]);
	}
	self->swing_aimed = TRUE;
	/* how much of the way the ankle has behind it, whatever was wanted */
	v3_sub (to, self->swing_from, off);
	v3_level (off, self->up);
	v3_sub (foot->pivot, self->swing_from, hip);
	{
		const gfloat way = v3_length (off);

		self->swing_done = way > 0.06f ? CLAMP (v3_dot (hip, off) / (way * way), 0.0f, 1.0f) : t;
	}
}

static void
balance (LrgLivingBody *self,
         gfloat         dt)
{
	LivingPart *hips = &self->parts[self->role[ROLE_HIPS]];
	const gfloat scale = self->heavy;
	gfloat      feet[3];
	gfloat      way[3];
	gfloat      capture[3];
	gfloat      wish[3];
	gfloat      press[3];
	gfloat      where[2][3];
	gfloat      shares[2] = { 0.0f, 0.0f };
	gfloat      off[3];
	gfloat      speed[3];
	gfloat      moment[3];
	gfloat      force[3];
	gfloat      side[3];
	gfloat      high;
	gfloat      omega;
	gfloat      up;
	gfloat      along;
	gfloat      turn;
	gfloat      stand_high = G_MAXFLOAT;
	gboolean    soon;
	gfloat      give;
	guint       i;
	guint       k;

	hold_upper (self);
	/* level in the world and not in line with the trunk */
	_living_hold_head (self, self->up, 60.0f);
	_living_flinch (self, dt);
	v3_add (self->legs[0].ahead, self->legs[1].ahead, 1.0f, self->ahead);
	v3_level (self->ahead, self->up);
	if (!v3_unit (self->ahead))
		memcpy (self->ahead, self->legs[0].ahead, sizeof self->ahead);
	v3_cross (self->ahead, self->up, side);

	/* which legs bear */
	for (i = 0; i < 2; i++)
		self->legs[i].load = self->legs[i].down ? 1.0f : 0.0f;
	if (self->swing >= 0)
	{
		self->swing_time += dt;
		self->legs[self->swing].load = MIN (self->legs[self->swing].load, MAX (1.0f - self->swing_time / self->swing_lift, 0.0f));
		if (self->swing_time > self->swing_lift)
			self->legs[self->swing].load = 0.0f;
	}

	if (self->swing < 0)
		self->hips_turn_to = 0.0f;
	self->hips_turn += (self->hips_turn_to - self->hips_turn) * dt / (dt + (self->pace * HIPS_TURN_IN));

	/* where it is going */
	for (k = 0; k < 3; k++)
		feet[k] = 0.0f;
	{
		gfloat sum = 0.0f;

		for (i = 0; i < 2; i++)
			if (self->legs[i].load > 0.0f || (self->swing != (gint) i && self->swing >= 0))
			{
				v3_add (feet, self->legs[i].sole, 1.0f, feet);
				sum += 1.0f;
			}
		if (sum <= 0.0f)
		{
			v3_add (self->legs[0].sole, self->legs[1].sole, 1.0f, feet);
			sum = 2.0f;
		}
		for (k = 0; k < 3; k++)
			feet[k] /= sum;
	}
	v3_sub (self->felt_com, feet, way);
	high = MAX (v3_dot (way, self->up), 0.3f);
	omega = sqrtf (self->gravity / high);
	v3_sub (self->felt_vel, self->ground, way);
	v3_level (way, self->up);
	v3_add (self->felt_com, way, 1.0f / omega, capture);
	v3_add (capture, self->up, v3_dot (feet, self->up) - v3_dot (capture, self->up), capture);
	v3_add (feet, self->ahead, -0.02f, self->stand);
	v3_add (self->stand, self->flinch.drift, 0.45f * self->flinch.now, self->stand);
	if (self->swing < 0)
		self->follow_time = MIN (self->follow_time + dt, 10.0f);
	if (self->follow >= 0 && self->swing < 0)
	{
		/* on over the foot that caught him, and not back between the two */
		memcpy (self->stand, self->legs[1 - self->follow].sole, sizeof self->stand);
		if (self->follow_time > CLOSE_WAITS)
			self->follow = -1;
	}
	else if (self->shift >= 0 && self->swing < 0)
	{
		/* gently: who throws himself onto a foot falls over it */
		self->shifted = MIN (self->shifted + dt / (self->turn_wish != 0.0f ? 0.4f * (self->pace * SHIFT_TIME) : (self->pace * SHIFT_TIME)), 1.0f);
		v3_sub (self->legs[self->shift].sole, self->stand, way);
		v3_level (way, self->up);
		v3_add (self->stand, way, self->shifted, self->stand);
	}

	press_at (self, capture, 0.005f, shares, where, press);
	v3_sub (capture, press, self->need);
	v3_level (self->need, self->up);
	if (v3_length (self->need) < 0.002f)
		memset (self->need, 0, sizeof self->need);

	/* People do not wait until their feet cannot do it any more: they step when it comes near the edge
	 * and still goes out. */
	{
		gfloat near_shares[2];
		gfloat near_where[2][3];
		gfloat inside[3];

		press_at (self, capture, (self->size * EARLY), near_shares, near_where, inside);
		v3_sub (capture, inside, way);
		v3_level (way, self->up);
		v3_sub (self->felt_vel, self->ground, off);
		soon = v3_length (way) > (self->size * OUTSIDE) && v3_dot (off, way) > EARLY_SPEED * v3_length (way);
	}

	/* the trunk stays upright, but for how bent it still is from a landing.  Throwing it to
	 * where he falls, as people are said to, was tried and caught nobody who fell without it. */
	self->stooped = MAX (self->stooped - 1.8f * dt, 0.0f);
	self->lean[0] += (self->stooped + (self->backwards && self->swing >= 0 ? BACK_LEAN : 0.0f) - self->lean[0]) * dt / (dt + 0.07f);
	self->lean[1] -= self->lean[1] * dt / (dt + 0.07f);
	/* arms go out as it gets serious, and down to the ground when it will not do */
	{
		const gfloat worry = CLAMP ((v3_length (self->need) - 0.03f) / 0.15f, 0.0f, 1.0f);
		const gfloat gone = CLAMP ((self->swing >= 0 ? self->missing : 0.0f) - 0.15f, 0.0f, 0.4f) / 0.4f;

		self->lost += (gone - self->lost) * dt / (dt + 0.06f);
		self->worry += (worry - self->worry) * dt / (dt + (worry > self->worry ? 0.10f : 0.45f));
		if (self->lost > 0.15f)
			_living_reach_ground (self, self->lost);
		else if (self->worry > 0.05f)
			for (i = 0; i < 2; i++)
			{
				gfloat       arm[3];
				gfloat       swings;

				/* Small, and each its own way: the one across from the leg that steps goes ahead,
				 * the other one back, and both elbows bend (Graham et al. 2017, let go from a
				 * lean).  Pushed as far as one step, people hardly move them (Chatagnon et al.
				 * 2023): it grows with what is missing.  And a little against where it goes. */
				self->arm_way += ((self->swing < 0 || self->swing_calm ? 0.0f : self->swing == 0 ? 1.0f : -1.0f) - self->arm_way) * dt / (dt + (self->swing < 0 ? 4.0f : 1.0f) * ARM_TIME) * 0.5f;
				swings = (i == 0 ? -1.0f : 1.0f) * self->arm_way;
				swings *= swings > 0.0f ? ARM_AHEAD : ARM_BACK;
				v3_add (self->up, side, (i == 0 ? ARM_OUT : -ARM_OUT) * self->worry, arm);
				v3_add (arm, self->need, ARM_AGAINST * self->worry, arm);
				v3_add (arm, self->ahead, -swings * self->worry, arm);
				for (k = 0; k < 3; k++)
					arm[k] = -arm[k];
				v3_unit (arm);
				_living_point_arm (self, i, arm, NULL, 0.3f + ARM_ELBOW * self->worry, 45.0f);
			}
		if (self->lost < 0.5f)
			_living_flinch_hand (self);
	}

	/* a foot that is needed elsewhere; one that only turns goes as in peace */
	if (self->swing < 0 && self->crouch > 0.0f && v3_dot (self->vel, self->up) - v3_dot (self->ground, self->up) < -0.35f && v3_length (self->need) < (self->size * LAND_STEP))
		;	/* it takes both to stop a landing */
	else if (self->swing < 0 && (v3_length (self->need) > (self->size * OUTSIDE) || (soon && !goes_back (self, capture) && self->follow < 0 && self->turn_wish == 0.0f && (self->steps == 0 || self->follow_time > CLOSE_WAITS))))
		begin_step (self, capture, omega);
	else if (self->swing < 0 && self->follow >= 0)
		close_up (self, capture, omega);
	else if (self->swing < 0)
		stand_better (self, dt);
	if (self->swing >= 0)
	{
		LivingLeg   *leg = &self->legs[self->swing];
		const gfloat left = self->swing_all - self->swing_time;

		if (leg->force < 8.0f && self->swing_time > self->swing_lift)
			self->swing_off = TRUE;
		if (self->swing_off && (self->swing_done > LANDS_FROM || self->swing_dropped) && leg->force > 25.0f)
			end_step (self);
		else if (self->swing_time > self->swing_all && leg->force > 0.15f * self->mass * self->gravity)
			end_step (self);
		else if (left > 0.05f)
		{
			if (self->swing_calm && v3_length (self->need) > 0.06f)
			{
				/* pushed while he stood on one leg in peace: that foot goes down where it is,
				 * and then the one goes that has to */
				self->swing_calm = FALSE;
				self->swing_dropped = TRUE;
				memcpy (self->swing_to, leg->sole, sizeof self->swing_to);
				self->swing_all = MIN (self->swing_all, self->swing_time + 0.10f);
			}
			if (self->closing && v3_length (self->need) <= (self->size * OUTSIDE))
			{
				gfloat beside[3];

				v3_cross (self->ahead, self->up, beside);
				v3_add (self->legs[1 - self->swing].sole, beside, self->swing == 0 ? -self->size * CLOSE_APART : (self->size * CLOSE_APART), self->swing_to);
				self->missing = 0.0f;
			}
			else if (!self->swing_calm && !self->swing_dropped)
				self->missing = aim_step (self, (guint) self->swing, capture, omega, left, self->swing_to);
		}
	}

	/* the pressure goes past the capture point and drives it back */
	v3_sub (capture, self->stand, way);
	v3_level (way, self->up);
	v3_add (capture, way, BACK / omega, wish);
	press_at (self, wish, 0.0f, shares, where, press);

	/* up and down: as high as the leg that reaches least far lets it */
	for (i = 0; i < 2; i++)
	{
		const LivingLeg *leg = &self->legs[i];
		gfloat           h[3];
		gfloat           across;

		if (leg->load < 0.5f)
			continue;
		v3_sub (self->parts[leg->thigh].pivot, self->parts[leg->foot].pivot, h);
		up = v3_dot (h, self->up);
		v3_level (h, self->up);
		across = MIN (v3_length (h), 0.8f * leg->reach);
		stand_high = MIN (stand_high, sqrtf (KNEES * KNEES * leg->reach * leg->reach - across * across) - up);
	}
	if (stand_high < G_MAXFLOAT && self->swing >= 0 && !self->swing_dropped)
	{
		/* and as low as the one in the air has to come down for its foot to get to the ground there:
		 * else he falls onto it, late and further on (people are 2 to 3 cm lower then) */
		const LivingLeg *leg = &self->legs[self->swing];
		const LivingLeg *other = &self->legs[1 - self->swing];
		const gfloat     left = MAX (self->swing_all - self->swing_time, 0.0f);
		const gfloat     reach = REACHES * leg->reach;
		gfloat           h[3];
		gfloat           across;

		v3_add (self->parts[leg->thigh].pivot, self->felt_vel, left, h);
		v3_sub (h, self->swing_to, h);
		v3_level (h, self->up);
		across = MIN (v3_length (h), 0.8f * leg->reach);
		v3_sub (self->parts[leg->thigh].pivot, self->parts[other->foot].pivot, h);
		across = sqrtf (reach * reach - across * across) - v3_dot (h, self->up);
		if (across < stand_high)
			stand_high += (across - stand_high) * CLAMP (1.0f - (left - (self->pace * LOWERS_LAST)) / (self->pace * LOWERS_FOR), 0.0f, 1.0f) * (self->backwards && !self->closing ? BACK_LOWERS : 1.0f);
	}
	if (stand_high == G_MAXFLOAT)
		stand_high = 0.0f;
	along = v3_dot (self->vel, self->up) - v3_dot (self->ground, self->up);
	if (self->crouch > 0.0f && along < -0.35f)
	{
		/* legs bend as it comes down, and stop it on the way that is left to them */
		self->low = MAX (stand_high, 0.0f);
		self->stooped = MIN (STOOP * self->low, 1.0f);
	}
	else
		/* on its way up from the ground: by no more than the legs are short of */
		self->low = MAX (MIN (self->low, MAX (stand_high, 0.0f)) - 0.55f * dt, 0.0f);
	stand_high -= self->low;
	if (self->crouch > 0.0f && along < -0.35f)
	{
		/* evenly over the bend that is meant, or whatever of the way is left; what the
		 * muscles cannot do makes it deeper */
		const gfloat now = _living_height (self);
		const gfloat end = MAX (self->landed_high, 0.56f * self->high);

		up = self->mass * (self->gravity + along * along / (2.0f * MAX (now - end, now > 0.62f * self->high ? 0.06f : 0.03f)));
	}
	else
		up = self->mass * MAX (self->gravity + HIGH_STIFF * stand_high - HIGH_DAMP * v3_dot (self->felt_vel, self->up), 0.0f);
	up = MIN (up, 9.0f * self->mass * self->gravity);

	/* the trunk upright */
	feel_trunk (self, off, speed);
	{
		for (k = 0; k < 3; k++)
			moment[k] = scale * (-TRUNK_STIFF * off[k] - TRUNK_DAMP * speed[k]);
	}
	if (self->help > 0.0f)
	{
		/* out of nowhere, for games that want it easier: named, counted, and off */
		gfloat torque[3] = { moment[0], moment[1], moment[2] };

		v3_level (torque, self->up);
		if (v3_length (torque) > self->help)
			v3_add (torque, torque, self->help / v3_length (torque) - 1.0f, torque);
		lrg_dynamics_world_apply_torque (self->world, hips->body, torque, NULL);
		self->help_used += v3_length (torque) * dt;
		v3_add (moment, torque, -1.0f, moment);
		self->muscles_used += v3_length (moment) * dt;
	}
	turn = CLAMP (v3_dot (moment, self->up), -45.0f * scale, 45.0f * scale);
	v3_level (moment, self->up);
	if (v3_length (moment) > 160.0f * scale)
		v3_add (moment, moment, 160.0f * scale / v3_length (moment) - 1.0f, moment);

	/* the force that comes of both */
	v3_sub (self->com, press, way);
	high = MAX (v3_dot (way, self->up), 0.3f);
	v3_level (way, self->up);
	v3_cross (moment, self->up, force);
	for (k = 0; k < 3; k++)
		force[k] = (up * way[k] - force[k]) / high;
	{
		gfloat grip = 0.0f;
		gfloat all = v3_length (force);

		for (i = 0; i < 2; i++)
			if (self->legs[i].load > 0.0f)
				grip = MAX (grip, self->legs[i].grip);
		if (all > 0.9f * grip * up)
			v3_add (force, force, 0.9f * grip * up / all - 1.0f, force);
	}
	v3_add (force, self->up, up, force);
	for (k = 0; k < 3; k++)
		self->expected[k] = self->legs[0].down || self->legs[1].down ? force[k] / self->mass - self->gravity * self->up[k] : -self->gravity * self->up[k];

	/* legs that brake a landing fold as they are let, and are not held besides */
	give = self->crouch > 0.0f && along < -0.35f ? LAND_HOLD : 1.0f;
	for (i = 0; i < 2; i++)
	{
		LivingLeg *leg = &self->legs[i];
		LivingPart *thigh = &self->parts[leg->thigh];
		gfloat     f[3];
		gfloat     hip[3];
		const gint joints[3] = { leg->thigh, leg->shank, leg->foot };

		if (self->swing == (gint) i && self->swing_time > self->swing_lift)
		{
			swing_leg (self, i, self->leg_heavy[i], dt);
			continue;
		}
		for (k = 0; k < 3; k++)
			f[k] = force[k] * shares[i];
		/* Straightened towards the height he is to stand at.  By force alone he sank: the nearer a leg is
		 * to straight, the less of what a knee pulls holds anybody up. */
		v3_add (thigh->pivot, self->up, self->crouch > 0.0f && along < -0.35f ? 0.0f : STRAIGHTENS * CLAMP (STRAIGHT_BY * shares[i], 0.0f, 1.0f) * CLAMP (stand_high, 0.0f, 0.05f), hip);
		_living_place_foot (self, i, hip, leg->sole, leg->normal, leg->ahead, LEG_STIFF * give * scale, LEG_DAMP * give * scale);
		/* no pull while it lies flat, and back to that when it tips */
		_living_hold (self, (guint) leg->foot, SOLE_STIFF * scale, 6.0f * give * scale);
		for (k = 0; k < 3; k++)
			_living_carry (self, (guint) joints[k], f, where[i], turn * shares[i], self->parts[joints[k]].torque);
	}
}

static void
expect_fall (LrgLivingBody *self)
{
	guint k;

	for (k = 0; k < 3; k++)
		self->expected[k] = -self->gravity * self->up[k];
}

static void
fall_over (LrgLivingBody *self)
{
	self->swing = -1;
	self->steady = 0.0f;
	self->lost = 1.0f;
	_living_set_state (self, LRG_LIVING_FALLS);
}

gfloat
_living_height (LrgLivingBody *self)
{
	return v3_dot (self->com, self->up) - MIN (v3_dot (self->legs[0].sole, self->up), v3_dot (self->legs[1].sole, self->up));
}

/* m of air under the lower foot, at most 2 */
gfloat
_living_air_below (LrgLivingBody *self)
{
	const guint  low = v3_dot (self->legs[0].sole, self->up) < v3_dot (self->legs[1].sole, self->up) ? 0 : 1;
	const gfloat down[3] = { -2.0f * self->up[0], -2.0f * self->up[1], -2.0f * self->up[2] };
	gfloat       from[3];
	LrgRayHit    hit;

	v3_add (self->legs[low].sole, self->up, 0.05f, from);
	lrg_ray_hit_reset (&hit);
	if (!lrg_dynamics_world_raycast (self->world, from, down, 1.0f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit))
		return 2.0f;
	return MAX (2.0f * hit.fraction - 0.05f, 0.0f);
}

/* rad the trunk is off the vertical */
static gfloat
tilt_of (LrgLivingBody *self)
{
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       turn[4];
	gfloat       top[3];

	_living_quat_conj (self->parts[self->role[ROLE_HIPS]].rest, turn);
	lrg_dyn_quat_mul (self->parts[self->role[ROLE_HIPS]].q, turn, turn);
	lrg_dyn_quat_rotate (turn, y, top);
	return (gfloat) lrg_det_acos (CLAMP (v3_dot (top, self->up), -1.0f, 1.0f));
}

void
_living_decide (LrgLivingBody *self,
                gfloat         dt)
{
	const gfloat   high = _living_height (self);
	const gfloat   tilt = tilt_of (self);
	const gboolean down = self->legs[0].down || self->legs[1].down;

	self->airborne = down ? 0.0f : self->airborne + dt;
	switch (self->state)
	{
	case LRG_LIVING_STANDS:
	case LRG_LIVING_STEPS:
		if (high < (self->low > 0.0f || self->crouch > 0.0f ? 0.30f : 0.62f) * self->high)
			fall_over (self);
		else if (tilt > 1.15f)
			fall_over (self);
		else if (self->airborne > 0.05f && _living_air_below (self) > 0.08f)
		{
			self->swing = -1;
			_living_set_state (self, tilt < 0.7f ? LRG_LIVING_FLIES : LRG_LIVING_FALLS);
		}
		break;
	case LRG_LIVING_FLIES:
		if (tilt > 0.9f)
			fall_over (self);
		else if (down)
		{
			/* legs bend to take it */
			self->crouch = 0.9f;
			/* the deeper the higher he comes from: by the energy there is to stop */
			self->landed_high = high - self->size * LAND_BEND * CLAMP (v3_dot (self->last_fall, self->up) * v3_dot (self->last_fall, self->up) / 5.9f, 0.3f, LAND_MOST);
			g_signal_emit_by_name (self, "landed", v3_dot (self->last_fall, self->up));
			_living_set_state (self, LRG_LIVING_STANDS);
		}
		break;
	case LRG_LIVING_FALLS:
	case LRG_LIVING_LIES:
	case LRG_LIVING_RISES:
	case LRG_LIVING_LIMP:
	default:
		break;
	}
	memcpy (self->last_fall, self->vel, sizeof self->last_fall);
	self->crouch = MAX (self->crouch - dt, 0.0f);
	switch (self->state)
	{
	case LRG_LIVING_FLIES:
		hold_upper (self);
		_living_fly (self, dt);
		expect_fall (self);
		break;
	case LRG_LIVING_FALLS:
		_living_fall (self, dt);
		expect_fall (self);
		break;
	case LRG_LIVING_RISES:
		_living_rise (self, dt);
		expect_fall (self);
		break;
	case LRG_LIVING_LIES:
		_living_lie (self, dt);
		expect_fall (self);
		/* longer after each time it did not work */
		if (self->rises && self->tries < MOST_TRIES && self->since > 0.9f * (gfloat) (1 + self->tries))
			_living_rise_begin (self);
		break;
	case LRG_LIVING_LIMP:
		_living_lie (self, dt);
		expect_fall (self);
		break;
	case LRG_LIVING_STANDS:
	case LRG_LIVING_STEPS:
	default:
		balance (self, dt);
		break;
	}
	_living_grip (self, dt);
}

gboolean
_living_foot_flat (LrgLivingBody *self,
                   guint          leg)
{
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	const gint   foot = self->legs[leg].foot;
	gfloat       turn[4];
	gfloat       top[3];

	_living_quat_conj (self->parts[foot].rest, turn);
	lrg_dyn_quat_mul (self->parts[foot].q, turn, turn);
	lrg_dyn_quat_rotate (turn, y, top);
	return self->legs[leg].down && v3_dot (top, self->legs[leg].normal) > 0.93f;
}
