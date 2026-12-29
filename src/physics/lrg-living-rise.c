/* lrg-living-rise.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Getting up as people do: over onto the belly, the hands beside the chest, the knees under
 * the belly, upright on them, one foot ahead, the hand on that knee, the weight over the
 * foot, and up; then the other foot goes beside it, which is a step like any other, and the
 * balance has him again.  A single leg that rises from the knee needs half the torque that
 * two out of a squat need (Nagura et al. 2002), and that is within what legs have.
 *
 * Rolling over is a row of poses that are wanted, by muscles as strong as they are.  From
 * there on it is the law of standing with more than two feet: a force and a moment that
 * would bring the body where it is to be, shared out to what touches the ground, which only
 * pushes and only as hard as its friction lets it; and the torques in arms and legs that
 * make it so.  What hands, knees and feet do not give may come from nowhere, a little of it
 * (rise_help), by name and counted; with 0 nobody gets up yet.  Who is too weak or lies
 * under something does not get there, rests and tries again.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

/* Found by a search that rewarded getting onto the feet, from falls to all sides, on floors
 * with a friction from 0.3 to 0.8, with a rise-help of 0 to 0.25: fitted to that, not measured
 * of anybody, and good together only.  The torques are those muscles have: none of that is here. */
/* the roll */
#define FLAT_ARM_UP   (-0.1576f)    /* rad, 0 beside the body */
#define FLAT_ARM_OUT  (0.7935f)     /* rad */
#define FLAT_ELBOW    (-0.2155f)    /* rad */
#define ROLL_AGAIN    (0.35f)       /* s on the side after the last pose, then it swings once more */
/* all of it */
#define OVER_STIFF    (142.5f)      /* 1/s2, the weight to where it is to be */
#define KNEES_LEVEL   (218.6f)      /* N m/rad that level the trunk */
#define KNEES_BRAKE   (36.83f)      /* N m s/rad */
#define TURN_MOST     (204.6f)      /* N m, ahead and back */
#define PUSH_ALONG    (0.3154f)     /* of the weight, the most along the floor */
/* hands beside the chest, knees under the belly */
#define HANDS_FOR     (0.4823f)     /* s */
#define HAND_AHEAD    (-0.154f)     /* m before the shoulders */
#define HAND_ASIDE    (0.1372f)     /* m */
#define HANDS_THROUGH (0.06043f)    /* m into the floor, which is what straightens an arm */
#define PUSH_STIFF    (51.41f)      /* N m/rad of the arms */
#define TUCK_FOR      (0.4337f)     /* s */
#define TUCK_HIP      (2.727f)      /* rad */
#define TUCK_STIFF    (236.8f)      /* N m/rad */
#define TUCK_PUSH     (0.2211f)     /* of the weight the hands may have while the knees come */
#define TUCK_BACK     (0.2023f)     /* m behind the knees */
#define TUCK_HIGH     (0.2748f)     /* m of the weight over the floor */
#define TUCK_LEAN     (1.26f)       /* rad */
#define TUCK_ANKLE    (-0.5764f)    /* rad, toes pointed */
#define TUCK_CURL     (0.3446f)     /* rad each joint of the back is bent */
#define SHIN_UP       (0.5986f)     /* rad: the ankle is over the floor, as far as toes point */
/* upright on the knees */
#define KNEEL_FOR     (0.4142f)     /* s until the weight is over the shins */
#define KNEEL_FIRST   (0.2031f)     /* of that before the trunk comes up */
#define CURL_LESS     (0.8715f)     /* of that, then the back is straight again */
#define KNEEL_BACK    (0.01152f)    /* m behind the knees */
#define KNEEL_LEAN    (0.1383f)     /* rad */
#define KNEEL_HIGH    (0.5797f)     /* m of the weight */
#define KNEEL_UP      (84.39f)      /* 1/s2 */
#define KNEEL_STIFF   (137.6f)      /* N m/rad */
#define KNEEL_TILT    (0.1713f)     /* rad the thighs lean back */
#define KNEES_APART   (0.1315f)     /* rad */
/* a foot ahead */
#define SHIFT_FOR     (0.4757f)     /* s the weight goes over one knee */
#define SWING_FOR     (1.068f)      /* s */
#define STEP_LEAN     (0.1075f)     /* rad */
#define KNEE_ASIDE    (-0.04038f)   /* rad the trunk leans over the knee */
#define FRONT_THIGH   (1.894f)      /* rad */
#define FRONT_KNEE    (1.721f)      /* rad */
#define FRONT_OUT     (-0.01606f)   /* rad */
#define FRONT_STIFF   (106.2f)      /* N m/rad */
/* and up */
#define OVER_FOR      (0.3181f)     /* s until the weight is over the foot */
#define RISE_NEAR     (0.1793f)     /* m from there it goes up */
#define RISE_OVER     (-0.08799f)   /* m before the middle of the sole */
#define RISE_INSIDE   (-0.002789f)  /* m to its inner side */
#define RISE_LEAN     (0.3652f)     /* rad */
#define RISE_RATE     (0.4356f)     /* m/s */
#define RISE_UP       (57.22f)      /* 1/s2 */
#define RISE_HIPS     (0.0912f)     /* m the hips are behind the foot at first */
#define RISE_STIFF    (360.0f)      /* N m/rad */
#define TOES_MOST     (0.4613f)     /* of the weight on the toes behind */
#define OVER_AT       (0.9574f)     /* of the height of standing at which the other foot goes */

/* over; the hands beside the chest; the knees under the belly; upright on them; a foot ahead; the weight
 * over it; and up */
enum { STAGE_ROLL, STAGE_HANDS, STAGE_TUCK, STAGE_KNEEL, STAGE_STEP, STAGE_FRONT, STAGE_RISE };
#define ROOM (0.62f)      /* m a foot needs before the knees */
#define TURNS_BY (1.4f)   /* rad on the knees where there is none */
#define TURNS_WITH (1.6f) /* rad/s */
#define FLAT (0.25f)      /* sine of how far over the side somebody may still lie to push up */
#define ROLL_FOR (3.0f)   /* s, then it is tried however they lie */
#define HELP_TURN (160.0f) /* N m of which rise_help is a share: what the balance asks for at most */
#define PROPS (6)     /* hands, knees, feet */

/* what an arm or a leg stands on */
typedef struct
{
	gboolean down;
	gint     part;         /* what touches: a hand, a forearm, a shin, a foot */
	gfloat   at[3];
	gfloat   normal[3];
	gfloat   grip;
	gfloat   most;         /* N it is let press with */
	gfloat   force[3];
} Prop;


/* the poses of rolling over: s, then the hip, knee and ankle of the leg that goes over and
 * of the other one, legs apart, trunk bent and turned, thighs turned, arms up and out,
 * elbows.  Found by the same search. */
static const gfloat _living_roll[RISE_POSES][RISE_NUMBERS] = {
	{ 0.357f, 0.727f, 1.008f, 0.134f, -0.161f, 1.327f, -0.647f, -0.199f, 0.228f, 0.593f, 0.596f, 0.977f, 0.273f, 0.031f },
	{ 0.229f, 1.009f, 0.013f, 0.505f, 1.935f, 0.040f, 0.546f, 0.014f, 0.592f, 0.574f, -0.492f, 0.586f, -0.454f, 1.427f },
	{ 0.246f, -0.055f, 0.712f, 0.291f, -0.264f, 1.725f, -0.058f, -0.125f, -0.143f, -0.177f, -0.426f, 0.625f, -0.460f, 1.481f },
	{ 0.604f, 0.541f, 0.814f, 0.527f, 0.547f, 0.507f, 0.535f, -0.150f, 0.386f, 0.585f, -0.390f, 2.525f, 1.209f, 2.268f },
	{ 0.171f, -0.150f, 2.302f, 0.215f, 0.025f, 0.085f, 0.459f, 0.418f, 0.594f, 0.301f, -0.542f, 1.687f, 0.464f, 2.202f },
	{ 0.699f, 0.540f, 0.044f, -0.244f, 0.792f, 0.804f, 0.541f, -0.067f, -0.117f, 0.069f, -0.579f, 1.619f, 0.127f, 1.689f }
};

/* The same for who lies on the side and did not get over: a swing back and one ahead. Found by a search
 * over 98 who had got stuck like that. */
static const gfloat _living_roll_again[RISE_AGAIN][RISE_NUMBERS] = {
	{ 0.15f, 1.872f, 0.2087f, 0.1893f, 0.8503f, 0.9793f, -0.1635f, -0.1087f, 0.5587f, -0.5827f, -0.3979f, 0.631f, -0.2863f, 0.5384f },
	{ 0.1543f, 0.6595f, 1.812f, 0.5038f, -0.1521f, 0.07871f, -0.1079f, 0.04069f, 0.2793f, 0.5438f, 0.6f, 0.1902f, -0.4249f, 0.1489f },
	{ 0.6444f, -0.2767f, 0.4471f, -0.03783f, -0.1401f, 0.202f, -0.1483f, -0.04423f, -0.06642f, 0.3985f, 0.07778f, 0.4612f, -0.5f, 0.6915f }
};

/* flat on the belly, arms beside the body */
static const gfloat flat[RISE_NUMBERS] = { 0.0f, 0.05f, 0.1f, -0.4f, 0.05f, 0.1f, -0.4f, 0.08f, -0.15f, 0.0f, 0.0f, FLAT_ARM_UP, FLAT_ARM_OUT, FLAT_ELBOW };

static void turn_of (LrgLivingBody *self, gint part, gfloat *turn);

/* what holds up the body there, if anything does: the contact with the largest force */
static void
feel_prop (LrgLivingBody *self,
           gint           part,
           Prop          *prop)
{
	LrgDynamicsContact contacts[6];
	gfloat             grips[6];
	guint              n;
	guint              i;
	guint              k;
	gfloat             best = -1.0f;

	if (part < 0)
		return;
	n = lrg_dyn_get_body_contacts (self->world, self->parts[part].body, contacts, grips, G_N_ELEMENTS (contacts));
	for (i = 0; i < n; i++)
	{
		const guint  own = self->parts[part].body;
		const gfloat sign = contacts[i].body_a == own ? -1.0f : 1.0f;
		const guint  other = contacts[i].body_a == own ? contacts[i].body_b : contacts[i].body_a;

		for (k = 0; k < self->n && self->parts[k].body != other; k++)
			;
		if (k < self->n || sign * v3_dot (contacts[i].normal, self->up) < 0.5f || contacts[i].normal_impulse <= best)
			continue;
		best = contacts[i].normal_impulse;
		prop->down = TRUE;
		prop->part = part;
		prop->grip = grips[i];
		memcpy (prop->at, contacts[i].point, sizeof prop->at);
		for (k = 0; k < 3; k++)
			prop->normal[k] = sign * contacts[i].normal[k];
	}
}

/* Shares @force and @moment (about the centre of mass) out to the props, which only push:
 * the least squares of both, a few rounds from one prop to the next. */
static void
share_out (LrgLivingBody *self,
           Prop          *props,
           const gfloat  *force,
           const gfloat  *moment)
{
	const gfloat turn = 1.0f / (0.3f * 0.3f);
	gfloat       f[3] = { -force[0], -force[1], -force[2] };
	gfloat       m[3] = { -moment[0], -moment[1], -moment[2] };
	guint        round;
	guint        i;
	guint        k;

	for (i = 0; i < PROPS; i++)
		memset (props[i].force, 0, sizeof props[i].force);
	for (round = 0; round < 24; round++)
		for (i = 0; i < PROPS; i++)
		{
			Prop  *prop = &props[i];
			gfloat arm[3];
			gfloat lever[3];
			gfloat now[3];
			gfloat step;
			gfloat into;
			gfloat along;

			if (!prop->down || prop->most <= 0.0f)
				continue;
			v3_sub (prop->at, self->com, arm);
			v3_cross (m, arm, lever);
			step = 1.0f / (1.02f + turn * v3_dot (arm, arm));
			for (k = 0; k < 3; k++)
				now[k] = prop->force[k] - step * (f[k] + turn * lever[k] + 0.02f * prop->force[k]);
			into = CLAMP (v3_dot (now, prop->normal), 0.0f, prop->most);
			v3_level (now, prop->normal);
			along = v3_length (now);
			if (along > 0.7f * prop->grip * into)
				v3_add (now, now, 0.7f * prop->grip * into / MAX (along, 1e-6f) - 1.0f, now);
			v3_add (now, prop->normal, into, now);
			v3_sub (now, prop->force, lever);
			memcpy (prop->force, now, sizeof now);
			v3_add (f, lever, 1.0f, f);
			v3_cross (arm, lever, now);
			v3_add (m, now, 1.0f, m);
		}
}

/* The weight over @to, @high over the floor, and the trunk leaning ahead by @lean: the force
 * and the moment for that, less what comes from nowhere, shared out to the props. */
static void
bring_weight (LrgLivingBody *self,
              Prop          *props,
              const gfloat  *to,
              gfloat         high,
              gfloat         floor_at,
              gfloat         lean,
              gfloat         aside,
              gfloat         up_stiff,
              gfloat         dt)
{
	const gfloat scale = self->body_mass / 75.0f;
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       side[3];
	gfloat       off[3];
	gfloat       wish[4];
	gfloat       turn[4];
	gfloat       force[3];
	gfloat       moment[3];
	gfloat       tilt[3];
	gfloat       spin[3];
	guint        i;
	guint        k;

	v3_cross (self->ahead, self->up, side);
	/* the trunk: as far ahead as it is to lean, and level from side to side */
	for (k = 0; k < 3; k++)
		tilt[k] = -side[k] * lean + self->ahead[k] * aside;
	_living_quat_from (tilt, turn);
	_living_quat_between (y, x, self->up, self->ahead, wish);
	lrg_dyn_quat_mul (turn, wish, wish);
	_living_quat_conj (wish, wish);
	memset (tilt, 0, sizeof tilt);
	memset (spin, 0, sizeof spin);
	for (i = 0; i < 2; i++)
	{
		const gint part = i == 0 ? self->role[ROLE_HIPS] : self->top;
		gfloat     one[3];

		turn_of (self, part, turn);
		lrg_dyn_quat_mul (turn, wish, turn);
		_living_quat_vector (turn, one);
		v3_add (tilt, one, 0.5f, tilt);
		v3_add (spin, self->parts[part].w, 0.5f, spin);
	}
	v3_sub (to, self->com, off);
	for (k = 0; k < 3; k++)
	{
		moment[k] = scale * (-KNEES_LEVEL * tilt[k] - KNEES_BRAKE * spin[k]);
		force[k] = self->mass * (OVER_STIFF * off[k] - 1.7f * sqrtf (OVER_STIFF) * self->vel[k]);
	}
	v3_level (force, self->up);
	{
		/* no more than hands and knees that slide could give */
		const gfloat most = PUSH_ALONG * self->mass * self->gravity;
		const gfloat most_turn = TURN_MOST * scale;

		if (v3_length (force) > most)
			v3_add (force, force, most / v3_length (force) - 1.0f, force);
		/* ahead and back; what rights him from side to side is not to be less for it */
		{
			const gfloat ahead = v3_dot (moment, side);

			v3_add (moment, side, CLAMP (ahead, -most_turn, most_turn) - ahead, moment);
			v3_add (moment, side, -CLAMP (ahead, -most_turn, most_turn), tilt);
			if (v3_length (tilt) > most_turn)
				v3_add (moment, tilt, most_turn / v3_length (tilt) - 1.0f, moment);
		}
	}
	v3_add (force, self->up, self->mass * MAX (self->gravity + up_stiff * (high + floor_at - v3_dot (self->com, self->up)) - 1.8f * sqrtf (up_stiff) * v3_dot (self->vel, self->up), 0.0f), force);
	if (self->rise_stage == STAGE_HANDS)
		for (i = 0; i < PROPS; i++)
			props[i].down = FALSE;
	/* What comes from nowhere: only what hands, knees and feet do not give, and never more than
	 * that share of the weight, and of 160 N m; named, counted, and 0 when a game says so. */
	if (self->rise_help > 0.0f && self->rise_stage > STAGE_HANDS)
	{
		const guint  two[2] = { (guint) self->role[ROLE_HIPS], (guint) self->top };
		const gfloat most = self->rise_help * self->mass * self->gravity;
		const gfloat most_turn = self->rise_help * HELP_TURN * scale;
		gfloat       pull[3];
		gfloat       turns[3];

		share_out (self, props, force, moment);
		memcpy (pull, force, sizeof pull);
		memcpy (turns, moment, sizeof turns);
		for (i = 0; i < PROPS; i++)
		{
			gfloat arm[3];
			gfloat about[3];

			v3_sub (props[i].at, self->com, arm);
			v3_cross (arm, props[i].force, about);
			v3_sub (pull, props[i].force, pull);
			v3_sub (turns, about, turns);
		}
		if (v3_length (pull) > most)
			v3_add (pull, pull, most / v3_length (pull) - 1.0f, pull);
		if (v3_length (turns) > most_turn)
			v3_add (turns, turns, most_turn / v3_length (turns) - 1.0f, turns);
		v3_sub (force, pull, force);
		v3_sub (moment, turns, moment);
		self->rise_lifted += v3_length (pull) * dt;
		for (i = 0; i < 2; i++)
		{
			gfloat half[3] = { 0.5f * pull[0], 0.5f * pull[1], 0.5f * pull[2] };
			gfloat half_turn[3] = { 0.5f * turns[0], 0.5f * turns[1], 0.5f * turns[2] };

			lrg_dynamics_world_apply_force (self->world, self->parts[two[i]].body, half, NULL);
			lrg_dynamics_world_apply_torque (self->world, self->parts[two[i]].body, half_turn, NULL);
		}
	}
	share_out (self, props, force, moment);
}

/* the torques of arm or leg @i that press with what the props were given */
static void
bear (LrgLivingBody *self,
      const Prop    *props,
      guint          i)
{
	const gint chain[2][3] = { { self->role[ROLE_UPPER_ARM + i], self->role[ROLE_FOREARM + i], self->role[ROLE_HAND + i] },
		                       { self->legs[i].thigh, self->legs[i].shank, self->legs[i].foot } };
	guint      limb;
	guint      k;

	for (limb = 0; limb < 3; limb++)
	{
		const Prop *prop = &props[2 * limb + i];
		const gint *links = chain[MIN (limb, 1)];

		for (k = 0; k < 3 && prop->down; k++)
		{
			if (links[k] < 0)
				break;
			/* a leg may stand on two: what hangs on the joint weighs once */
			if (limb == 2 && props[2 + i].down)
			{
				gfloat arm_of[3];
				gfloat about[3];
				gfloat own[3];

				v3_sub (prop->at, self->parts[links[k]].pivot, arm_of);
				v3_cross (arm_of, prop->force, about);
				lrg_dyn_quat_inv_rotate (self->parts[links[k]].wa, about, own);
				v3_add (self->parts[links[k]].torque, own, -1.0f, self->parts[links[k]].torque);
			}
			else
				_living_carry (self, (guint) links[k], prop->force, prop->at, 0.0f, self->parts[links[k]].torque);
			if (links[k] == prop->part)
				break;
		}
	}
}

/* the turn of a part from the bind pose */
static void
turn_of (LrgLivingBody *self,
         gint           part,
         gfloat        *turn)
{
	_living_quat_conj (self->parts[part].rest, turn);
	lrg_dyn_quat_mul (self->parts[part].q, turn, turn);
}

/* -1 on the belly .. 1 on the back; @side: how far the left side is up */
static gfloat
faces_up (LrgLivingBody *self,
          gfloat        *side)
{
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat z[3] = { 0.0f, 0.0f, 1.0f };
	gfloat       turn[4];
	gfloat       front[3];
	gfloat       right[3];

	turn_of (self, self->top, turn);
	lrg_dyn_quat_rotate (turn, x, front);
	lrg_dyn_quat_rotate (turn, z, right);
	*side = -v3_dot (right, self->up);
	return v3_dot (front, self->up);
}

/* a turn of the bind pose that looks ahead: @pitch rad with the lower end ahead, @out with it to the right */
static void
limb_turn (LrgLivingBody *self,
           gfloat         pitch,
           gfloat         out,
           gfloat        *turn)
{
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       side[3];
	gfloat       about[3];
	gfloat       upright[4];
	guint        k;

	v3_cross (self->ahead, self->up, side);
	for (k = 0; k < 3; k++)
		about[k] = side[k] * pitch + self->ahead[k] * -out;
	_living_quat_between (y, x, self->up, self->ahead, upright);
	_living_quat_from (about, turn);
	lrg_dyn_quat_mul (turn, upright, turn);
}

static void
give_up (LrgLivingBody *self)
{
	self->tries++;
	self->steady = 0.0f;
	_living_set_state (self, LRG_LIVING_LIES);
}

gboolean
_living_rise_wants_hold (LrgLivingBody *self)
{
	return self->rise_stage >= STAGE_STEP || (self->rise_stage == STAGE_KNEEL && self->rise_time > 0.35f * KNEEL_FOR);
}

/* m of room before the knees along @way, up to ROOM */
static gfloat
room_along (LrgLivingBody *self,
            const gfloat  *from,
            const gfloat  *way)
{
	const gfloat far_on[3] = { ROOM * way[0], ROOM * way[1], ROOM * way[2] };
	LrgRayHit    hit;

	lrg_ray_hit_reset (&hit);
	return lrg_dynamics_world_raycast (self->world, from, far_on, 1.0f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit) ? ROOM * hit.fraction : ROOM;
}

/* Whether a foot has room ahead.  If not, he turns on his knees to the side that has more. */
static gboolean
has_room (LrgLivingBody *self,
          gfloat         knee[2][3],
          const gfloat  *side)
{
	const gfloat back[3] = { -side[0], -side[1], -side[2] };
	gfloat       from[3];
	gfloat       right;
	gfloat       left;
	guint        k;

	for (k = 0; k < 3; k++)
		from[k] = 0.5f * (knee[0][k] + knee[1][k]) + 0.08f * self->up[k];
	if (room_along (self, from, self->ahead) >= ROOM || self->rise_turned)
		return TRUE;
	right = room_along (self, from, side);
	left = room_along (self, from, back);
	if (MAX (right, left) < ROOM)
		return TRUE;
	/* a turn about up is to the left */
	self->rise_turn = right > left || (right >= left && self->rise_mirrored) ? -TURNS_BY : TURNS_BY;
	self->rise_turned = TRUE;
	return FALSE;
}

/* On the knees, a foot ahead, and up over it: as people do it. */
static void
on_knees (LrgLivingBody *self,
          gfloat         dt)
{
	const gfloat scale = self->body_mass / 75.0f;
	const gfloat tall = self->height / 1.76f;
	const gfloat weight = self->mass * self->gravity;
	const guint  f = self->rise_front;
	const guint  r = 1 - f;
	Prop         props[PROPS];
	gfloat       knee[2][3];
	gfloat       to[3];
	gfloat       off[3];
	gfloat       side[3];
	gfloat       turn[4];
	gfloat       floor_at = G_MAXFLOAT;
	gfloat       lean = 0.0f;
	gfloat       aside = 0.0f;
	gfloat       high = 0.0f;
	gfloat       up_stiff = KNEEL_UP;
	gfloat       go;
	gfloat       com_up;
	gfloat       away;
	guint        i;
	guint        k;

	v3_cross (self->ahead, self->up, side);
	memset (props, 0, sizeof props);
	for (i = 0; i < 2; i++)
	{
		gfloat held = 0.6f * weight;

		if (_living_holds (self, i, props[i].at, &held))
		{
			/* a hand that holds pulls as well, but what is shared out are pushes: up */
			props[i].down = TRUE;
			props[i].part = self->role[ROLE_HAND + i];
			props[i].grip = 1.6f;
			memcpy (props[i].normal, self->up, sizeof props[i].normal);
		}
		else
			feel_prop (self, self->role[ROLE_HAND + i], &props[i]);
		if (!props[i].down)
			feel_prop (self, self->role[ROLE_FOREARM + i], &props[i]);
		if (props[i].down && self->role[ROLE_FOREARM + i] >= 0)
		{
			const LivingPart *upper = &self->parts[self->role[ROLE_UPPER_ARM + i]];
			const LivingPart *lower = &self->parts[self->role[ROLE_FOREARM + i]];

			props[i].most = MIN (0.6f * weight, held);
			v3_sub (lower->pivot, props[i].at, off);
			v3_level (off, self->up);
			props[i].most = MIN (props[i].most, 0.9f * MIN (-lower->muscle->most[0][0], lower->muscle->most[0][1]) / MAX (v3_length (off), 0.03f));
			v3_sub (upper->pivot, props[i].at, off);
			v3_level (off, self->up);
			props[i].most = MIN (props[i].most, 0.9f * upper->muscle->most[1][1] / MAX (v3_length (off), 0.03f));
			props[i].grip *= 0.6f;
		}
		feel_prop (self, self->legs[i].foot, &props[4 + i]);
		memcpy (knee[i], self->parts[self->legs[i].shank].pivot, sizeof knee[i]);
		feel_prop (self, self->legs[i].shank, &props[2 + i]);
		if (!props[2 + i].down)
			feel_prop (self, self->legs[i].thigh, &props[2 + i]);
		if (props[2 + i].down)
		{
			/* what bears of a shin is the knee; the toes have the other end */
			v3_sub (knee[i], props[2 + i].at, off);
			if (v3_dot (off, self->up) < 0.16f * tall)
				v3_add (knee[i], self->up, -v3_dot (off, self->up), props[2 + i].at);
			else
				props[2 + i].down = FALSE;
		}
		for (k = 0; k < 2; k++)
			if (props[2 + i + 2 * k].down)
				floor_at = MIN (floor_at, v3_dot (props[2 + i + 2 * k].at, self->up));
		props[2 + i].most = 1.5f * weight;
		props[4 + i].most = TOES_MOST * weight;
	}
	if (floor_at == G_MAXFLOAT)
		floor_at = v3_dot (self->legs[r].sole, self->up);
	com_up = v3_dot (self->com, self->up) - floor_at;
	memcpy (to, self->com, sizeof to);

	switch (self->rise_stage)
	{
	case STAGE_HANDS:
	{
		/* flat, and the hands go beside the chest */
		gfloat worst = 0.0f;

		for (i = 0; i < 2; i++)
		{
			v3_sub (self->parts[self->role[ROLE_HAND + i]].pivot, self->rise_hands[i], off);
			worst = MAX (worst, v3_length (off));
			props[i].most = 0.0f;
		}
		if (self->rise_time > HANDS_FOR && (worst < 0.10f || self->rise_time > HANDS_FOR + 0.6f))
		{
			self->rise_stage = STAGE_TUCK;
			self->rise_time = 0.0f;
		}
		lean = 0.5f * (gfloat) G_PI;
		high = com_up;
		break;
	}
	case STAGE_TUCK:
		/* the knees come under the belly, the hips up and back */
		go = CLAMP (self->rise_time / TUCK_FOR, 0.0f, 1.0f);
		for (k = 0; k < 3; k++)
			to[k] = 0.5f * (knee[0][k] + knee[1][k]) - TUCK_BACK * tall * self->ahead[k];
		lean = 0.5f * (gfloat) G_PI + (TUCK_LEAN - 0.5f * (gfloat) G_PI) * go;
		high = TUCK_HIGH * tall;
		for (i = 0; i < 2; i++)
		{
			props[i].most = MIN (props[i].most, TUCK_PUSH * weight);
		}
		if (self->rise_time > TUCK_FOR)
		{
			self->rise_stage = STAGE_KNEEL;
			self->rise_time = 0.0f;
			memcpy (self->rise_from, self->com, sizeof self->rise_from);
			self->rise_high = com_up;
		}
		break;
	case STAGE_KNEEL:
		if (self->rise_turn != 0.0f)
		{
			const gfloat by = CLAMP (self->rise_turn, -TURNS_WITH * dt, TURNS_WITH * dt);
			const gfloat about[3] = { by * self->up[0], by * self->up[1], by * self->up[2] };

			_living_quat_from (about, turn);
			lrg_dyn_quat_rotate (turn, self->ahead, self->ahead);
			self->rise_turn -= by;
			self->steady = 0.0f;
			/* all of that time is his */
			self->rise_time = MIN (self->rise_time, 1.2f);
		}
		go = CLAMP (self->rise_time / KNEEL_FOR, 0.0f, 1.0f);
		for (k = 0; k < 3; k++)
			off[k] = 0.5f * (knee[0][k] + knee[1][k]) - KNEEL_BACK * tall * self->ahead[k];
		for (k = 0; k < 3; k++)
			to[k] = self->rise_from[k] + (off[k] - self->rise_from[k]) * MIN (1.4f * go, 1.0f);
		lean = TUCK_LEAN + (KNEEL_LEAN - TUCK_LEAN) * CLAMP ((go - KNEEL_FIRST) / (1.0f - KNEEL_FIRST), 0.0f, 1.0f);
		high = self->rise_high + (KNEEL_HIGH * tall - self->rise_high) * go;
		v3_sub (self->com, off, off);
		v3_level (off, self->up);
		if (go >= 1.0f && v3_length (off) < 0.09f && com_up > 0.88f * KNEEL_HIGH * tall && v3_length (self->vel) < 0.3f && props[2].down && props[3].down)
			self->steady += dt;
		else
			self->steady = 0.0f;
		if (self->steady > 0.08f && has_room (self, knee, side))
		{
			self->rise_stage = STAGE_STEP;
			self->rise_time = 0.0f;
			self->steady = 0.0f;
			/* the leg that has less to bear goes, the stronger one if one is hurt */
			self->rise_front = self->region[LRG_LIVING_REGION_LEG_L] > self->region[LRG_LIVING_REGION_LEG_R] + 0.05f ? 0
			                   : self->region[LRG_LIVING_REGION_LEG_R] > self->region[LRG_LIVING_REGION_LEG_L] + 0.05f ? 1 : self->rise_mirrored ? 0 : 1;
		}
		else if (self->rise_time > 3.5f || (self->rise_time > 1.2f && com_up < 0.22f * tall))
		{
			give_up (self);
			return;
		}
		break;
	case STAGE_STEP:
	{
		const gfloat over = CLAMP (self->rise_time / SHIFT_FOR, 0.0f, 1.0f);

		for (k = 0; k < 3; k++)
			off[k] = knee[r][k] - KNEEL_BACK * tall * self->ahead[k];
		for (k = 0; k < 3; k++)
			to[k] = 0.5f * (knee[0][k] + knee[1][k]) - KNEEL_BACK * tall * self->ahead[k];
		for (k = 0; k < 3; k++)
			to[k] += (off[k] - to[k]) * over;
		go = CLAMP ((self->rise_time - SHIFT_FOR) / SWING_FOR, 0.0f, 1.0f);
		lean = STEP_LEAN;
		aside = (f == 0 ? 1.0f : -1.0f) * KNEE_ASIDE * over;
		high = KNEEL_HIGH * tall;
		if (go > 0.0f)
			props[2 + f].most = 0.0f;
		if (go < 0.7f)
			props[4 + f].most = 0.0f;
		if (go > 0.6f && _living_foot_flat (self, f) && self->legs[f].force > 20.0f)
		{
			self->rise_stage = STAGE_FRONT;
			self->rise_time = 0.0f;
			self->rise_high = com_up;
			memcpy (self->rise_from, self->com, sizeof self->rise_from);
		}
		else if (self->rise_time > SHIFT_FOR + SWING_FOR + 1.2f || com_up < 0.3f * tall)
		{
			give_up (self);
			return;
		}
		break;
	}
	case STAGE_FRONT:
	case STAGE_RISE:
	default:
		go = CLAMP (self->rise_time / OVER_FOR, 0.0f, 1.0f);
		go = go * go * (3.0f - 2.0f * go);
		floor_at = v3_dot (self->legs[f].sole, self->up);
		com_up = v3_dot (self->com, self->up) - floor_at;
		for (k = 0; k < 3; k++)
			off[k] = self->legs[f].sole[k] + RISE_OVER * tall * self->ahead[k] + (f == 0 ? 1.0f : -1.0f) * RISE_INSIDE * tall * side[k];
		for (k = 0; k < 3; k++)
			to[k] = self->rise_from[k] + (off[k] - self->rise_from[k]) * go;
		v3_sub (self->com, off, off);
		v3_level (off, self->up);
		away = v3_length (off);
		if (away < RISE_NEAR)
			self->rise_stage = STAGE_RISE;
		if (self->rise_stage == STAGE_RISE)
			self->rise_high = MIN (self->rise_high + RISE_RATE * tall * dt, MIN (0.97f * self->high, com_up + 0.15f));
		high = self->rise_high;
		up_stiff = RISE_UP;
		lean = STEP_LEAN + (RISE_LEAN - STEP_LEAN) * go;
		{
			/* upright again as it gets high */
			const gfloat done = CLAMP ((com_up - 0.60f * self->high) / (0.37f * self->high), 0.0f, 1.0f);

			lean *= 1.0f - 0.8f * done;
		}
		props[4 + f].most = 1.5f * weight;
		if (com_up > OVER_AT * self->high && away < 0.12f)
		{
			self->tries = 0;
			self->steady = 0.0f;
			_living_step_beside (self, r);
			return;
		}
		if (self->rise_time > 4.5f || com_up < 0.3f * tall)
		{
			give_up (self);
			return;
		}
		break;
	}
	{
		gfloat s;

		(void) faces_up (self, &s);
		if (fabsf (s) > 0.75f && self->rise_stage > STAGE_HANDS)
		{
			/* over on the side: from there anew */
			give_up (self);
			return;
		}
	}
	bring_weight (self, props, to, high, floor_at, lean, aside, up_stiff, dt);

	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];

		if (part->muscle == NULL)
			continue;
		_living_carry (self, i, NULL, NULL, 0.0f, part->torque);
		memset (part->aim, 0, 3 * sizeof *part->aim);
		part->aim[3] = 1.0f;
		if (part->role == ROLE_TRUNK && self->rise_stage >= STAGE_TUCK && self->rise_stage <= STAGE_KNEEL)
		{
			/* a round back brings the hips over the knees */
			const gfloat t = self->rise_time;
			const gfloat bend[3] = { 0.0f, 0.0f, -TUCK_CURL * (self->rise_stage == STAGE_TUCK ? MIN (2.0f * t / TUCK_FOR, 1.0f) : CLAMP (1.0f - t / (CURL_LESS * KNEEL_FOR), 0.0f, 1.0f)) };

			_living_quat_from (bend, part->aim);
		}
		_living_hold (self, i, part->role == ROLE_TRUNK ? 800.0f : 60.0f, part->role == ROLE_TRUNK ? 55.0f : 4.0f);
	}
	for (i = 0; i < 2; i++)
	{
		const LivingLeg *leg = &self->legs[i];
		const gfloat     out = i == 0 ? -1.0f : 1.0f;
		gfloat           arm[3];

		/* arms: on the floor as long as they get there, else on the knee that is up, or
		 * ahead for balance */
		v3_sub (self->rise_hands[i], self->parts[self->role[ROLE_UPPER_ARM + i]].pivot, off);
		if (self->rise_stage <= STAGE_KNEEL && v3_length (off) < 0.68f * tall)
		{
			memcpy (off, self->rise_hands[i], sizeof off);
			if (self->rise_stage == STAGE_HANDS)
				v3_add (off, self->up, 0.10f * CLAMP (1.0f - self->rise_time / (0.8f * HANDS_FOR), 0.0f, 1.0f), off);
			else
				v3_add (off, self->up, -HANDS_THROUGH, off);
			v3_add (self->up, self->ahead, -0.6f, arm);
			v3_add (arm, side, 0.8f * out, arm);
			_living_put_hand (self, i, off, arm, PUSH_STIFF);
		}
		else if (self->rise_stage >= STAGE_FRONT && i == f)
		{
			memcpy (off, knee[f], sizeof off);
			v3_add (off, self->up, 0.07f * tall, off);
			v3_add (off, self->ahead, -0.04f * tall, off);
			v3_add (self->up, side, 1.2f * out, arm);
			v3_add (arm, self->ahead, -0.6f, arm);
			_living_put_hand (self, i, off, arm, 90.0f);
		}
		else
		{
			v3_add (self->ahead, self->up, -1.1f, arm);
			v3_add (arm, side, 0.35f * out, arm);
			v3_unit (arm);
			_living_point_arm (self, i, arm, NULL, 0.5f, 45.0f);
		}

		if (self->rise_stage <= STAGE_TUCK)
		{
			const gfloat t = self->rise_stage == STAGE_HANDS ? 0.0f : CLAMP (self->rise_time / (0.8f * TUCK_FOR), 0.0f, 1.0f);
			const gfloat hip[3] = { TUCK_HIP * t, 0.0f, -KNEES_APART * out };
			const gfloat ankle[3] = { TUCK_ANKLE, 0.0f, 0.0f };

			_living_quat_from (hip, self->parts[leg->thigh].aim);
			limb_turn (self, -0.5f * (gfloat) G_PI - SHIN_UP, 0.0f, turn);
			_living_aim_world (self, (guint) leg->shank, turn);
			_living_quat_from (ankle, self->parts[leg->foot].aim);
			_living_hold (self, (guint) leg->thigh, TUCK_STIFF * scale, 0.09f * TUCK_STIFF * scale);
			_living_hold (self, (guint) leg->shank, 0.7f * TUCK_STIFF * scale, 0.06f * TUCK_STIFF * scale);
			_living_hold (self, (guint) leg->foot, 30.0f * scale, 2.0f * scale);
		}
		else if (self->rise_stage == STAGE_KNEEL || (self->rise_stage == STAGE_STEP && (i == r || self->rise_time < SHIFT_FOR)))
		{
			const gfloat ankle[3] = { 0.35f, 0.0f, 0.0f };

			limb_turn (self, KNEEL_TILT, KNEES_APART * out, turn);
			_living_aim_world (self, (guint) leg->thigh, turn);
			/* the shin flat on the floor */
			limb_turn (self, -0.5f * (gfloat) G_PI - SHIN_UP, 0.0f, turn);
			_living_aim_world (self, (guint) leg->shank, turn);
			_living_quat_from (ankle, self->parts[leg->foot].aim);
			_living_hold (self, (guint) leg->thigh, KNEEL_STIFF * scale, 0.09f * KNEEL_STIFF * scale);
			_living_hold (self, (guint) leg->shank, 0.7f * KNEEL_STIFF * scale, 0.06f * KNEEL_STIFF * scale);
			_living_hold (self, (guint) leg->foot, 30.0f * scale, 2.0f * scale);
		}
		else if (self->rise_stage == STAGE_STEP)
		{
			/* the thigh comes up with the shin folded under it, and then the foot goes down ahead */
			const gfloat t = CLAMP ((self->rise_time - SHIFT_FOR) / SWING_FOR, 0.0f, 1.0f);
			const gfloat lift = CLAMP (1.5f * t, 0.0f, 1.0f);
			const gfloat open = CLAMP (2.2f * t - 1.2f, 0.0f, 1.0f);
			/* where the ground is lower there, the leg goes on down until it meets it */
			const gfloat late = CLAMP ((self->rise_time - SHIFT_FOR - SWING_FOR - 0.15f) / 0.8f, 0.0f, 1.0f);
			const gfloat bend[3] = { -2.35f + (2.35f - FRONT_KNEE) * open + 0.3f * late, 0.0f, 0.0f };

			limb_turn (self, (FRONT_THIGH + 0.15f * (1.0f - open)) * lift * (2.0f - lift) * (1.0f - 0.55f * late), FRONT_OUT * out, turn);
			_living_aim_world (self, (guint) leg->thigh, turn);
			_living_quat_from (bend, self->parts[leg->shank].aim);
			limb_turn (self, 0.0f, 0.0f, turn);
			_living_aim_world (self, (guint) leg->foot, turn);
			_living_hold (self, (guint) leg->thigh, FRONT_STIFF * scale, 0.09f * FRONT_STIFF * scale);
			_living_hold (self, (guint) leg->shank, 0.7f * FRONT_STIFF * scale, 0.06f * FRONT_STIFF * scale);
			_living_hold (self, (guint) leg->foot, 40.0f * scale, 3.0f * scale);
		}
		else if (i == f)
		{
			const gfloat *now = self->parts[leg->thigh].pivot;
			gfloat        hip[3];

			/* the hip where it is when the weight is there */
			memcpy (hip, leg->sole, sizeof hip);
			v3_add (hip, self->ahead, -RISE_HIPS * tall * (1.0f - CLAMP ((high - 0.55f * self->high) / (0.45f * self->high), 0.0f, 1.0f)), hip);
			v3_add (hip, side, -0.09f * tall * out, hip);
			v3_add (hip, self->up, v3_dot (now, self->up) + (high - com_up) - v3_dot (hip, self->up), hip);
			if (self->rise_stage == STAGE_FRONT)
				memcpy (hip, now, sizeof hip);
			_living_place_foot (self, i, hip, leg->sole, leg->normal, leg->ahead, RISE_STIFF * scale, 0.055f * RISE_STIFF * scale);
		}
		else
		{
			/* the leg behind pushes with its toes, and trails */
			const gfloat up = CLAMP ((com_up - 0.5f * self->high) / (0.35f * self->high), 0.0f, 1.0f);
			const gfloat bend[3] = { -1.65f + 1.05f * up, 0.0f, 0.0f };
			const gfloat ankle[3] = { 0.35f - 0.7f * up, 0.0f, 0.0f };

			limb_turn (self, -0.35f * up, 0.05f * out, turn);
			_living_aim_world (self, (guint) leg->thigh, turn);
			_living_quat_from (bend, self->parts[leg->shank].aim);
			_living_quat_from (ankle, self->parts[leg->foot].aim);
			_living_hold (self, (guint) leg->thigh, 0.5f * RISE_STIFF * scale, 0.04f * RISE_STIFF * scale);
			_living_hold (self, (guint) leg->shank, 0.4f * RISE_STIFF * scale, 0.03f * RISE_STIFF * scale);
			_living_hold (self, (guint) leg->foot, 60.0f * scale, 3.0f * scale);
		}
		bear (self, props, i);
	}
}

/* on the belly: which way it will go, and where the hands go */
static void
gather (LrgLivingBody *self)
{
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       turn[4];
	gfloat       way[3];
	gfloat       side[3];
	guint        i;

	/* the head is ahead of it */
	turn_of (self, self->top, turn);
	lrg_dyn_quat_rotate (turn, y, way);
	v3_level (way, self->up);
	if (v3_unit (way))
		memcpy (self->ahead, way, sizeof self->ahead);
	v3_cross (self->ahead, self->up, side);
	for (i = 0; i < 2; i++)
	{
		const gint   upper = self->role[ROLE_UPPER_ARM + i];
		const gfloat down[3] = { -1.2f * self->up[0], -1.2f * self->up[1], -1.2f * self->up[2] };
		LrgRayHit    hit;

		if (upper < 0)
			continue;
		v3_add (self->parts[upper].pivot, self->ahead, HAND_AHEAD, self->rise_hands[i]);
		v3_add (self->rise_hands[i], side, (i == 0 ? -1.0f : 1.0f) * HAND_ASIDE, self->rise_hands[i]);
		v3_add (self->rise_hands[i], self->up, 0.3f, self->rise_hands[i]);
		lrg_ray_hit_reset (&hit);
		if (lrg_dynamics_world_raycast (self->world, self->rise_hands[i], down, 1.0f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit))
			memcpy (self->rise_hands[i], hit.point, sizeof hit.point);
		v3_add (self->rise_hands[i], self->up, 0.03f, self->rise_hands[i]);
	}
	self->rise_stage = STAGE_HANDS;
	self->rise_time = 0.0f;
	self->steady = 0.0f;
}

void
_living_rise_begin (LrgLivingBody *self)
{
	gfloat side;

	(void) faces_up (self, &side);

	/* over the side it half lies on, else over either */
	self->rise_mirrored = fabsf (side) > 0.2f ? side < 0.0f : (self->steps & 1u) != 0u;
	self->rise_pose = 0;
	self->rise_again = self->rise_turned = FALSE;
	self->rise_turn = 0.0f;
	self->rise_time = 0.0f;
	self->steady = 0.0f;
	self->rise_stage = STAGE_ROLL;
	self->rise_flat = 0.0f;
	self->rise_lifted = 0.0f;
	_living_set_state (self, LRG_LIVING_RISES);
}

void
_living_rise (LrgLivingBody *self,
              gfloat         dt)
{
	const gfloat (*poses)[RISE_NUMBERS];
	guint         n_poses;
	const gfloat *now;
	gfloat        pose[RISE_NUMBERS];
	gfloat        trunk[4];
	gfloat        axes[3][3];
	gfloat        faces;
	gfloat        side;
	gfloat        t;
	guint         i;
	guint         k;

	faces = faces_up (self, &side);
	if (self->rise_stage == STAGE_ROLL)
	{
		/* flat on the belly and not turning any more: arms that go to their places while
		 * the body still rolls get under it */
		if (faces < -0.7f && v3_length (self->parts[self->top].w) < 0.8f && v3_length (self->vel) < 0.3f)
			/* a bed gives, and who lies still on it may lie aslant */
			self->steady += fabsf (side) < FLAT ? dt : 0.25f * dt;
		else
			self->steady = 0.0f;
		if ((self->steady > 0.2f && self->rise_flat >= 1.0f) || (faces < -0.7f && self->since > ROLL_FOR))
			gather (self);
	}
	if (self->rise_stage != STAGE_ROLL)
	{
		self->rise_time += dt;
		on_knees (self, dt);
		return;
	}
	poses = self->rise_again ? _living_roll_again : _living_roll;
	n_poses = self->rise_again ? RISE_AGAIN : RISE_POSES;
	self->rise_time += dt;
	if (self->rise_pose >= n_poses && self->rise_time > (self->rise_again ? 0.05f : ROLL_AGAIN) && faces > -0.45f)
	{
		/* half over and no further: with a swing once more, over the side it lies on */
		if (fabsf (side) > 0.2f)
			self->rise_mirrored = side < 0.0f;
		else
			self->rise_mirrored = !self->rise_mirrored;
		self->rise_again = fabsf (side) > 0.6f && !self->rise_again;
		self->rise_pose = 0;
		self->rise_time = 0.0f;
	}
	while (self->rise_pose < n_poses && self->rise_time > poses[self->rise_pose][0])
	{
		self->rise_time -= poses[self->rise_pose][0];
		self->rise_pose++;
	}
	k = MIN (self->rise_pose, n_poses - 1);
	now = poses[k];
	t = self->rise_pose < n_poses ? CLAMP (1.4f * self->rise_time / MAX (now[0], 0.05f), 0.0f, 1.0f) : 1.0f;
	t = t * t * (3.0f - 2.0f * t);
	for (i = 0; i < RISE_NUMBERS; i++)
	{
		const gfloat before = k > 0 ? poses[k - 1][i] : 0.4f * now[i];

		pose[i] = before + (now[i] - before) * t;
	}

	/* over: whatever the roll still wanted */
	self->rise_flat = CLAMP (self->rise_flat + (faces < -0.45f ? dt : -dt) / 0.3f, 0.0f, 1.0f);
	for (i = 0; i < RISE_NUMBERS; i++)
		pose[i] += (flat[i] - pose[i]) * self->rise_flat;

	/* it does not work out: rest, and once more */
	if (self->since > 11.0f)
	{
		self->tries++;
		self->steady = 0.0f;
		_living_set_state (self, LRG_LIVING_LIES);
		return;
	}

	turn_of (self, self->top, trunk);
	for (i = 0; i < 3; i++)
	{
		gfloat axis[3] = { 0.0f, 0.0f, 0.0f };

		axis[i] = 1.0f;
		lrg_dyn_quat_rotate (trunk, axis, axes[i]);
	}
	for (i = 0; i < self->n; i++)
	{
		LivingPart    *part = &self->parts[i];
		const gboolean right = part->role == ROLE_THIGH_R || part->role == ROLE_SHANK_R || part->role == ROLE_FOOT_R || part->role == ROLE_UPPER_ARM_R;
		/* that of the first three numbers: the left one when it goes over the right side */
		const guint    leg = right == self->rise_mirrored ? 1 : 4;
		const gfloat   out = right ? 1.0f : -1.0f;
		const gfloat   way = self->rise_mirrored ? -1.0f : 1.0f;
		gfloat         bend[3] = { 0.0f, 0.0f, 0.0f };
		gfloat         stiff;

		if (part->muscle == NULL)
			continue;
		_living_carry (self, i, NULL, NULL, 0.0f, part->torque);
		for (k = 0; k < 3; k++)
			part->torque[k] *= 0.6f;
		switch (part->role)
		{
		case ROLE_THIGH:
		case ROLE_THIGH_R:
			bend[0] = pose[leg];
			bend[2] = -out * pose[7] - way * pose[10];
			stiff = 300.0f;
			break;
		case ROLE_SHANK:
		case ROLE_SHANK_R:
			bend[0] = -pose[leg + 1];
			stiff = 300.0f;
			break;
		case ROLE_FOOT:
		case ROLE_FOOT_R:
			bend[0] = pose[leg + 2];
			stiff = 110.0f;
			break;
		case ROLE_TRUNK:
			bend[0] = -0.5f * way * pose[9];
			bend[2] = -0.5f * pose[8];
			stiff = 600.0f;
			break;
		case ROLE_UPPER_ARM:
		case ROLE_UPPER_ARM_R:
		{
			/* the arms of a roll go over with it */
			const gfloat aside = pose[12] - out * way * pose[9];
			gfloat       to[3];

			for (k = 0; k < 3; k++)
				to[k] = (gfloat) lrg_det_cos (aside) * ((gfloat) lrg_det_sin (pose[11]) * axes[0][k] - (gfloat) lrg_det_cos (pose[11]) * axes[1][k]) + out * (gfloat) lrg_det_sin (aside) * axes[2][k];
			/* the one it goes over lies past the head, else it ends up under the body */
			if (part->role == (self->rise_mirrored ? ROLE_UPPER_ARM_R : ROLE_UPPER_ARM))
			{
				for (k = 0; k < 3; k++)
					to[k] = 0.25f * axes[0][k] + axes[1][k] + out * 0.15f * axes[2][k];
				_living_point_arm (self, right, to, NULL, 0.2f, 160.0f);
				continue;
			}
			_living_point_arm (self, right, to, NULL, pose[13], 160.0f);
			continue;
		}
		case ROLE_FOREARM:
		case ROLE_FOREARM_R:
			continue;
		case ROLE_NECK:
		case ROLE_HEAD:
			stiff = 60.0f;
			break;
		case ROLE_HAND:
		case ROLE_HAND_R:
		case ROLE_HIPS:
		case N_ROLES:
		default:
			stiff = 12.0f;
			break;
		}
		_living_quat_from (bend, part->aim);
		_living_hold (self, i, stiff, 0.09f * stiff);
	}
}
