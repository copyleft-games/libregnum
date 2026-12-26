/* lrg-living-rise.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Getting up: over onto the belly, up on hands and knees, both feet in under the body, the
 * hips up, and the trunk after them until all of it is over flat soles; there the balance
 * takes over.  Muscles alone do not manage it yet: a share of the effort comes from nowhere
 * (rise_help), by name and counted, and with 0 nobody gets up.
 *
 * Rolling over and pushing off are rows of poses that are wanted, by muscles as strong as
 * they are.  From hands and knees on it is the law of standing with more than two feet: a
 * force and a moment that would bring the body where it is to be, shared out to what
 * touches the ground, which only pushes and only as hard as its friction lets it; and the
 * torques in arms and legs that make it so.  Who is too weak or lies under something does
 * not get there, rests and tries again.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

/* Found by a search that rewarded getting onto the feet, from falls to all sides, on
 * floors with a friction from 0.27 to 0.8, with a rise-help of 0.3: fitted to that, not
 * measured of anybody, and good together only. */
#define FOURS_LEAN    (0.9129f)   /* rad */
#define FOURS_HIGH    (0.314f)    /* m of the weight over the place */
#define PUSH_OFF      (0.1071f)   /* s the toes push */
#define FOLD_FOR      (0.03438f)  /* s the legs fold */
#define BEHIND_HANDS  (0.04089f)  /* m the weight stays behind the hands */
#define LEVEL_STIFF   (218.8f)    /* N m/rad that level the trunk */
#define HANDS_AHEAD   (-0.08516f) /* m before the shoulders */
#define HANDS_ASIDE   (0.1593f)   /* m */
#define GATHER_FOR    (0.6995f)   /* s */
#define HAND_STIFF    (83.25f)    /* N m/rad */
#define GATHER_HIP    (0.5098f)   /* rad */
#define GATHER_KNEE   (3.532f)    /* rad */
#define OVER_STIFF    (107.8f)    /* 1/s2, the weight to where it is to be */
#define UP_STIFF      (4.531f)    /* 1/s2 */
#define HOP_LEAN      (3.448f)    /* rad */
#define HOP_HIGH      (-0.05293f) /* m of the weight over the place */
#define HANDS_THROUGH (0.06214f)  /* m */
#define PUSH_HIP      (0.6061f)   /* rad */
#define PUSH_KNEE     (0.6087f)   /* rad */
#define FOLD_KNEE     (1.319f)    /* rad */
#define HOP_STIFF     (21.17f)    /* N m/rad */
#define UNFOLD_FOR    (0.1225f)   /* s */
#define HIPS_HIGH     (1.133f)    /* m */
#define HIPS_BACK     (0.1253f)   /* m */
#define UP_LEAN       (-0.4181f)  /* rad */
#define UP_HIGH       (-0.07437f) /* m of the weight over the place */
#define UP_LEGS       (482.3f)    /* N m/rad */
#define FLAT_ARM_UP   (-0.03662f) /* rad, 0 beside the body */
#define FLAT_ARM_OUT  (1.052f)    /* rad */
#define FLAT_ELBOW    (0.1514f)   /* rad */

enum { STAGE_ROLL, STAGE_GATHER, STAGE_FOURS, STAGE_HOP, STAGE_UP };
#define FLAT (0.25f)      /* sine of how far over the side somebody may still lie to push up */
#define ROLL_FOR (3.0f)   /* s, then it is tried however they lie */
#define FOURS_FOR (3.0f)  /* s to get steady on hands and knees */
#define UP_FOR (2.5f)   /* s to get upright from hands and feet */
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

/* the weight is where the feet can take it, or one step ahead of there */
static gboolean
over_feet (LrgLivingBody *self,
           const gfloat  *between,
           gfloat         press)
{
	const gchar *t = g_getenv ("HO"); const gfloat ahead_most = t ? (gfloat) atof (t) : -1.0f;
	const gchar *q = g_getenv ("HP"); const gfloat press_least = q ? (gfloat) atof (q) : 0.4f;
	gfloat way[3];
	gfloat along;

	if (ahead_most < 0.0f || press < press_least * self->mass * self->gravity)
		return FALSE;
	v3_sub (self->com, between, way);
	v3_add (way, self->vel, 0.30f, way);
	along = v3_dot (way, self->ahead);
	v3_level (way, self->up);
	return along > -0.10f && v3_length (way) < ahead_most;
}

/* on hands, knees and feet */
static void
on_fours (LrgLivingBody *self,
          gfloat         dt)
{
	const gfloat scale = self->body_mass / 75.0f;
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	Prop         props[PROPS];
	gfloat       side[3];
	gfloat       to[3];
	gfloat       off[3];
	gfloat       wish[4];
	gfloat       turn[4];
	gfloat       force[3];
	gfloat       moment[3];
	gfloat       tilt[3];
	gfloat       spin[3];
	gfloat       floor_at;
	gfloat       lean;
	gfloat       high;
	gfloat       bent[2];
	guint        i;
	guint        k;

	v3_cross (self->ahead, self->up, side);
	memset (props, 0, sizeof props);
	for (i = 0; i < 2; i++)
	{
		feel_prop (self, self->role[ROLE_HAND + i], &props[i]);
		if (!props[i].down)
			feel_prop (self, self->role[ROLE_FOREARM + i], &props[i]);
		props[i].most = 0.6f * self->mass * self->gravity;
		bent[i] = 0.0f;
		if (props[i].down && self->role[ROLE_FOREARM + i] >= 0)
		{
			/* no more than elbow and shoulder hold, by how far each is beside the force */
			const LivingPart *upper = &self->parts[self->role[ROLE_UPPER_ARM + i]];
			const LivingPart *lower = &self->parts[self->role[ROLE_FOREARM + i]];

			bent[i] = lower->angle[0];
			v3_sub (lower->pivot, props[i].at, off);
			v3_level (off, self->up);
			props[i].most = MIN (props[i].most, 0.9f * MIN (-lower->muscle->most[0][0], lower->muscle->most[0][1]) / MAX (v3_length (off), 0.03f));
			v3_sub (upper->pivot, props[i].at, off);
			v3_level (off, self->up);
			props[i].most = MIN (props[i].most, 0.9f * upper->muscle->most[1][1] / MAX (v3_length (off), 0.03f));
			props[i].grip *= 0.6f;
		}
		/* the foot, and the knee unless the foot lies flat */
		feel_prop (self, self->legs[i].foot, &props[4 + i]);
		if (!_living_foot_flat (self, i))
			feel_prop (self, self->legs[i].shank, &props[2 + i]);
		props[2 + i].most = 1.5f * self->mass * self->gravity;
		/* toes that press lift the knees: only as much as keeps them from tipping back */
		props[4 + i].most = (_living_foot_flat (self, i) ? 1.5f : 0.0f) * self->mass * self->gravity;
	}
	floor_at = G_MAXFLOAT;
	memset (to, 0, sizeof to);
	{
		gfloat sum = 0.0f;

		for (i = 0; i < PROPS; i++)
			if (props[i].down)
			{
				/* bent arms bear little: the weight stays over the knees until they are straight */
				const gfloat share = i < 2 ? 1.1f * CLAMP (1.25f - bent[i], 0.15f, 1.0f) : i < 4 ? 1.0f : 0.0f;

				floor_at = MIN (floor_at, v3_dot (props[i].at, self->up));
				v3_add (to, props[i].at, share, to);
				sum += share;
			}
		if (sum <= 0.0f)
		{
			memcpy (to, self->com, sizeof to);
			floor_at = v3_dot (self->com, self->up) - 0.3f;
		}
		else
			for (k = 0; k < 3; k++)
				to[k] /= sum;
	}
	lean = FOURS_LEAN;
	high = FOURS_HIGH;

	switch (self->rise_stage)
	{
	case STAGE_GATHER:
		/* the knees come under the belly, the hands beside the shoulders */
		if (self->rise_time > GATHER_FOR)
		{
			self->rise_stage = STAGE_FOURS;
			self->rise_time = 0.0f;
		}
		break;
	case STAGE_FOURS:
		if (self->rise_time > 0.25f && v3_dot (self->com, self->up) - floor_at > 0.80f * high && v3_length (self->vel) < 0.25f && props[0].down && props[1].down && MAX (bent[0], bent[1]) < 0.65f)
			self->steady += dt;
		else
			self->steady = 0.0f;
		if (self->steady > 0.10f)
		{
			self->rise_stage = STAGE_HOP;
			self->rise_pose = 0;
			self->rise_time = 0.0f;
			self->steady = 0.0f;
		}
		break;
	case STAGE_HOP:
	{
		/* both feet at once in under the body: the toes push off, the hands bear, the legs
		 * fold and come down flat behind the hands */
		const gfloat off_at = PUSH_OFF;
		const gfloat down_at = off_at + FOLD_FOR;

		lean = HOP_LEAN;
		high = HOP_HIGH;
		for (k = 0; k < 3; k++)
			to[k] = 0.5f * (props[0].at[k] + props[1].at[k]);
		if (!props[0].down || !props[1].down)
			for (k = 0; k < 3; k++)
				to[k] = 0.5f * (self->rise_hands[0][k] + self->rise_hands[1][k]);
		v3_add (to, self->ahead, -BEHIND_HANDS, to);
		for (i = 0; i < 2; i++)
		{
			props[2 + i].most = 0.0f;
			if (!_living_foot_flat (self, i))
				props[4 + i].most = self->rise_time < off_at ? 0.6f * self->mass * self->gravity : 0.0f;
		}
		if (self->rise_time > down_at)
		{
			self->rise_stage = STAGE_UP;
			self->rise_time = 0.0f;
			for (i = 0; i < 2; i++)
				for (k = 0; k < 3; k++)
					self->rise_feet[i][k] = self->legs[i].sole[k];
		}
		break;
	}
	case STAGE_UP:
	{
		/* the hips up and back until the soles lie flat; the hands push the weight over them */
		const gfloat go = CLAMP (self->rise_time / UNFOLD_FOR, 0.0f, 1.0f);
		gfloat       between[3];
		gfloat       press = 0.0f;

		for (i = 0; i < 2; i++)
		{
			props[2 + i].most *= MAX (1.0f - 3.0f * go, 0.0f);
			props[4 + i].most = (_living_foot_flat (self, i) ? 1.5f : 0.8f) * self->mass * self->gravity;
			if (_living_foot_flat (self, i))
				press += self->legs[i].force;
		}
		for (k = 0; k < 3; k++)
			between[k] = 0.5f * (self->legs[0].sole[k] + self->legs[1].sole[k]);
		for (k = 0; k < 3; k++)
			to[k] = self->com[k] + (between[k] - self->com[k]) * MIN (1.5f * go, 1.0f);
		lean = HOP_LEAN + (UP_LEAN - HOP_LEAN) * go;
		high = HOP_HIGH + (UP_HIGH - HOP_HIGH) * go;
		/* both soles flat, upright and nearly at rest: from here on it is standing, and
		 * nothing helps any more */
		if (go >= 1.0f && press > 0.2f * self->mass * self->gravity && v3_length (self->vel) < 0.35f
		    && v3_dot (self->com, self->up) - v3_dot (between, self->up) > 0.88f * self->high)
			self->steady += dt;
		else
			self->steady = 0.0f;
		if (self->steady > 0.1f || over_feet (self, between, press))
		{
			gfloat turn_now[4];
			gfloat top[3];

			self->tries = 0;
			self->steady = 0.0f;
			self->swing = self->shift = -1;
			self->swing_off = FALSE;
			self->crouch = self->turn_wish = 0.0f;
			memset (self->lean, 0, sizeof self->lean);
			memset (self->need, 0, sizeof self->need);
			/* as low and as bent as it is, and up from there by the balance */
			self->low = MAX (0.98f * self->high - (v3_dot (self->com, self->up) - v3_dot (between, self->up)), 0.0f);
			turn_of (self, self->role[ROLE_HIPS], turn_now);
			lrg_dyn_quat_rotate (turn_now, y, top);
			self->stooped = CLAMP (atan2f (v3_dot (top, self->ahead), v3_dot (top, self->up)), 0.0f, 1.8f);
			self->lean[0] = self->stooped;
			_living_set_state (self, LRG_LIVING_STANDS);
			return;
		}
		break;
	}
	default:
		break;
	}

	if (self->since > 9.0f || (self->rise_stage > STAGE_GATHER && self->rise_time > 0.6f && v3_dot (self->com, self->up) - floor_at < 0.17f)
	    || (self->rise_stage == STAGE_FOURS && self->rise_time > FOURS_FOR)
	    || (self->rise_stage == STAGE_UP && self->rise_time > UP_FOR))
	{
		/* it does not work out: rest, and once more */
		self->tries++;
		self->steady = 0.0f;
		_living_set_state (self, LRG_LIVING_LIES);
		return;
	}

	/* the trunk: as far ahead as it is to lean, and level from side to side */
	for (k = 0; k < 3; k++)
		tilt[k] = -side[k] * lean;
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
		moment[k] = scale * (-LEVEL_STIFF * tilt[k] - 38.0f * spin[k]);
		force[k] = self->mass * (OVER_STIFF * off[k] - 1.7f * sqrtf (OVER_STIFF) * self->vel[k]);
	}
	v3_level (force, self->up);
	v3_add (force, self->up, self->mass * MAX (self->gravity + UP_STIFF * (high + floor_at - v3_dot (self->com, self->up)) - 11.0f * v3_dot (self->vel, self->up), 0.0f), force);
	if (self->rise_stage == STAGE_GATHER)
		for (i = 0; i < PROPS; i++)
			props[i].down = FALSE;
	/* that share of it that comes from nowhere: named, counted, and 0 when a game says so */
	if (self->rise_help > 0.0f && self->rise_stage > STAGE_GATHER)
	{
		const guint two[2] = { (guint) self->role[ROLE_HIPS], (guint) self->top };
		gfloat      pull[3];
		gfloat      turns[3];

		for (k = 0; k < 3; k++)
		{
			pull[k] = 0.5f * self->rise_help * force[k];
			turns[k] = 0.5f * self->rise_help * moment[k];
			force[k] *= 1.0f - self->rise_help;
			moment[k] *= 1.0f - self->rise_help;
		}
		for (i = 0; i < 2; i++)
		{
			lrg_dynamics_world_apply_force (self->world, self->parts[two[i]].body, pull, NULL);
			lrg_dynamics_world_apply_torque (self->world, self->parts[two[i]].body, turns, NULL);
		}
		self->rise_lifted += 2.0f * v3_length (pull) * dt;
	}
	share_out (self, props, force, moment);

	/* arms and legs: towards a shape, and with the force each has to give */
	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];

		if (part->muscle == NULL)
			continue;
		_living_carry (self, i, NULL, NULL, 0.0f, part->torque);
		memset (part->aim, 0, 3 * sizeof *part->aim);
		part->aim[3] = 1.0f;
		_living_hold (self, i, part->role == ROLE_TRUNK ? 800.0f : 60.0f, part->role == ROLE_TRUNK ? 55.0f : 4.0f);
	}
	for (i = 0; i < 2; i++)
	{
		const gint chain[2][3] = { { self->role[ROLE_UPPER_ARM + i], self->role[ROLE_FOREARM + i], self->role[ROLE_HAND + i] },
			                       { self->legs[i].thigh, self->legs[i].shank, self->legs[i].foot } };
		gfloat     arm[3];
		guint      limb;

			/* the hands stay where they are; on the way there they are lifted */
			memcpy (off, self->rise_hands[i], sizeof off);
			if (self->rise_stage == STAGE_GATHER)
				v3_add (off, self->up, 0.10f * CLAMP (1.0f - self->rise_time / 0.45f, 0.0f, 1.0f), off);
			else
				/* through the floor, which is what straightens an arm */
				v3_add (off, self->up, -HANDS_THROUGH, off);
			/* elbows back and out */
			v3_add (self->up, self->ahead, -0.6f, arm);
			v3_add (arm, side, i == 0 ? -0.8f : 0.8f, arm);
			_living_put_hand (self, i, off, arm, HAND_STIFF);
		if (self->rise_stage == STAGE_HOP)
		{
			const gfloat t = self->rise_time - PUSH_OFF;

			if (t < FOLD_FOR)
			{
				/* off with the toes, then folded as far as it goes */
				const gfloat hip[3] = { t < 0.0f ? PUSH_HIP : 2.1f, 0.0f, i == 0 ? 0.10f : -0.10f };
				const gfloat knee[3] = { t < 0.0f ? -PUSH_KNEE : -FOLD_KNEE, 0.0f, 0.0f };
				const gfloat ankle[3] = { t < 0.0f ? -0.5f : 0.5f, 0.0f, 0.0f };

				_living_quat_from (hip, self->parts[chain[1][0]].aim);
				_living_quat_from (knee, self->parts[chain[1][1]].aim);
				_living_quat_from (ankle, self->parts[chain[1][2]].aim);
				_living_hold (self, (guint) chain[1][0], HOP_STIFF * scale, 0.05f * HOP_STIFF * scale);
				_living_hold (self, (guint) chain[1][1], HOP_STIFF * scale, 0.04f * HOP_STIFF * scale);
				_living_hold (self, (guint) chain[1][2], 70.0f * scale, 3.0f * scale);
			}
		}
		else if (self->rise_stage >= STAGE_UP)
		{
			/* the legs as they are when the hips are where they are to be */
			const gfloat go = CLAMP (self->rise_time / UNFOLD_FOR, 0.0f, 1.0f);
			const gfloat *now = self->parts[chain[1][0]].pivot;
			gfloat       hip[3];
			gfloat       goal[3];
			gfloat       sole[3];

			/* the hips over that foot */
			memcpy (goal, self->rise_feet[i], sizeof goal);
			v3_add (goal, self->ahead, -HIPS_BACK, goal);
			v3_add (goal, self->up, floor_at + HIPS_HIGH - v3_dot (goal, self->up), goal);
			for (k = 0; k < 3; k++)
				hip[k] = now[k] + (goal[k] - now[k]) * go;
			memcpy (sole, self->rise_feet[i], sizeof sole);
			v3_add (sole, self->up, floor_at - v3_dot (sole, self->up), sole);
			_living_place_foot (self, i, hip, sole, self->up, self->ahead, UP_LEGS * scale, 0.055f * UP_LEGS * scale);
		}
		else
		{
			/* a thigh that stands on its knee, the toes tucked */
			const gfloat knee[3] = { self->rise_stage == STAGE_GATHER ? -GATHER_KNEE : -1.45f, 0.0f, 0.0f };
			const gfloat ankle[3] = { 0.35f, 0.0f, 0.0f };

			if (self->rise_stage == STAGE_GATHER)
			{
				const gfloat hip[3] = { GATHER_HIP * CLAMP (self->rise_time / (0.8f * GATHER_FOR), 0.0f, 1.0f), 0.0f, 0.0f };

				_living_quat_from (hip, self->parts[chain[1][0]].aim);
			}
			else
			{
				/* upright over the knee */
				_living_quat_between (y, x, self->up, self->ahead, turn);
				_living_aim_world (self, (guint) chain[1][0], turn);
			}
			_living_quat_from (knee, self->parts[chain[1][1]].aim);
			_living_quat_from (ankle, self->parts[chain[1][2]].aim);
			_living_hold (self, (guint) chain[1][0], (self->rise_stage == STAGE_GATHER ? 260.0f : 90.0f) * scale, (self->rise_stage == STAGE_GATHER ? 24.0f : 9.0f) * scale);
			_living_hold (self, (guint) chain[1][1], (self->rise_stage == STAGE_GATHER ? 180.0f : 60.0f) * scale, (self->rise_stage == STAGE_GATHER ? 15.0f : 5.0f) * scale);
			_living_hold (self, (guint) chain[1][2], 30.0f * scale, 2.0f * scale);
		}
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
		v3_add (self->parts[upper].pivot, self->ahead, HANDS_AHEAD, self->rise_hands[i]);
		v3_add (self->rise_hands[i], side, i == 0 ? -HANDS_ASIDE : HANDS_ASIDE, self->rise_hands[i]);
		v3_add (self->rise_hands[i], self->up, 0.3f, self->rise_hands[i]);
		lrg_ray_hit_reset (&hit);
		if (lrg_dynamics_world_raycast (self->world, self->rise_hands[i], down, 1.0f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit))
			memcpy (self->rise_hands[i], hit.point, sizeof hit.point);
		v3_add (self->rise_hands[i], self->up, 0.03f, self->rise_hands[i]);
	}
	self->rise_stage = STAGE_GATHER;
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
		if (faces < -0.7f && fabsf (side) < FLAT && v3_length (self->parts[self->top].w) < 0.8f && v3_length (self->vel) < 0.3f)
			self->steady += dt;
		else
			self->steady = 0.0f;
		if ((self->steady > 0.2f && self->rise_flat >= 1.0f) || (faces < -0.7f && self->since > ROLL_FOR))
			gather (self);
	}
	if (self->rise_stage != STAGE_ROLL)
	{
		self->rise_time += dt;
		on_fours (self, dt);
		return;
	}
	poses = _living_roll;
	self->rise_time += dt;
	while (self->rise_pose < RISE_POSES && self->rise_time > poses[self->rise_pose][0])
	{
		self->rise_time -= poses[self->rise_pose][0];
		self->rise_pose++;
	}
	k = MIN (self->rise_pose, RISE_POSES - 1);
	now = poses[k];
	t = self->rise_pose < RISE_POSES ? CLAMP (1.4f * self->rise_time / MAX (now[0], 0.05f), 0.0f, 1.0f) : 1.0f;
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
				to[k] = cosf (aside) * (sinf (pose[11]) * axes[0][k] - cosf (pose[11]) * axes[1][k]) + out * sinf (aside) * axes[2][k];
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
