/* lrg-living-hit.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody is hit.  Three causes, kept apart:
 *
 *  1. Momentum: mass times speed that stayed, at the place, and not a bit more.  Little:
 *     0.01 to 0.18 m/s for a body of 80 kg (Karger and Kneubuehl 1996).
 *  2. What fails: brain and the spine of the neck take all muscles, the spine of the back
 *     those of the legs, a broken bone that limb.  By the way LrgAnatomy found.
 *  3. What they do themselves: a behaviour that is chosen, no physics.  It comes after a
 *     time to react, through their own muscles and feet, differs by person and luck, and a
 *     game says how much.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

GType
lrg_living_loss_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_LIVING_LOSS_NONE, "LRG_LIVING_LOSS_NONE", "none" },
			{ LRG_LIVING_LOSS_ALL, "LRG_LIVING_LOSS_ALL", "all" },
			{ LRG_LIVING_LOSS_LEGS, "LRG_LIVING_LOSS_LEGS", "legs" },
			{ LRG_LIVING_LOSS_LEG_L, "LRG_LIVING_LOSS_LEG_L", "leg-l" },
			{ LRG_LIVING_LOSS_LEG_R, "LRG_LIVING_LOSS_LEG_R", "leg-r" },
			{ LRG_LIVING_LOSS_ARM_L, "LRG_LIVING_LOSS_ARM_L", "arm-l" },
			{ LRG_LIVING_LOSS_ARM_R, "LRG_LIVING_LOSS_ARM_R", "arm-r" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_flags_register_static ("LrgLivingLoss", values));
	}
	return type;
}

/* The cord in the spine of LrgAnatomy's own person, on the body as it was made, from the
 * head down to where it ends in the small of the back, and the roots below.  Data that
 * LrgAnatomy has not: it knows the bones around it. */
static const struct
{
	gfloat at[3];
	guint  loss;           /* of the piece down to the next */
} cord[] = {
	{ { -0.030f, 1.560f, 0.0f }, LRG_LIVING_LOSS_ALL },
	{ { -0.046f, 1.440f, 0.0f }, LRG_LIVING_LOSS_LEGS },
	{ { -0.068f, 1.210f, 0.0f }, LRG_LIVING_LOSS_LEGS },
	{ { -0.062f, 1.000f, 0.0f }, 0 }
};

/* m between two pieces of line */
static gfloat
between_lines (const gfloat *a,
               const gfloat *b,
               const gfloat *c,
               const gfloat *d)
{
	gfloat best = G_MAXFLOAT;
	guint  i;

	/* 40 points are close enough for a bone of 4 cm */
	for (i = 0; i <= 40; i++)
	{
		gfloat p[3];
		gfloat way[3];
		gfloat off[3];
		gfloat length;
		gfloat t;

		v3_sub (b, a, way);
		v3_add (a, way, (gfloat) i / 40.0f, p);
		v3_sub (d, c, way);
		v3_sub (p, c, off);
		length = MAX (v3_dot (way, way), 1e-9f);
		t = CLAMP (v3_dot (off, way) / length, 0.0f, 1.0f);
		v3_add (off, way, -t, off);
		best = MIN (best, v3_length (off));
	}
	return best;
}

LrgLivingLoss
lrg_living_loss_of_track (const LrgWoundTrack *track,
                          gdouble              height)
{
	const gfloat scale = height > 0.0 && isfinite (height) ? (gfloat) (height / 1.76) : 1.0f;
	guint        loss = LRG_LIVING_LOSS_NONE;
	gboolean     right;
	guint        i;

	g_return_val_if_fail (track != NULL, LRG_LIVING_LOSS_NONE);
	if (track->outcome == LRG_WOUND_OUTCOME_STOPPED || track->outcome == LRG_WOUND_OUTCOME_BRUISE)
		return LRG_LIVING_LOSS_NONE;
	if (track->through[LRG_TISSUE_BRAIN] > 0.0)
		return LRG_LIVING_LOSS_ALL;
	right = g_str_has_suffix (track->region, ".R");
	if (track->bone_hit)
	{
		if (g_str_has_prefix (track->region, "thigh") || g_str_has_prefix (track->region, "calf"))
			loss |= right ? LRG_LIVING_LOSS_LEG_R : LRG_LIVING_LOSS_LEG_L;
		if (g_str_has_prefix (track->region, "shoulder") || g_str_has_prefix (track->region, "upper-arm") || g_str_has_prefix (track->region, "forearm"))
			loss |= right ? LRG_LIVING_LOSS_ARM_R : LRG_LIVING_LOSS_ARM_L;
		for (i = 0; i + 1 < G_N_ELEMENTS (cord); i++)
		{
			gfloat a[3];
			gfloat b[3];

			v3_add (cord[i].at, cord[i].at, scale - 1.0f, a);
			v3_add (cord[i + 1].at, cord[i + 1].at, scale - 1.0f, b);
			if (between_lines (track->entry_rest, track->exit_rest, a, b) < 0.016f * scale)
				loss |= cord[i].loss;
		}
	}
	return (LrgLivingLoss) loss;
}

void
lrg_living_body_lose (LrgLivingBody *self,
                      LrgLivingLoss  loss)
{
	guint i;
	static const struct { guint loss; guint region; } limbs[] = {
		{ LRG_LIVING_LOSS_LEG_L, LRG_LIVING_REGION_LEG_L }, { LRG_LIVING_LOSS_LEG_R, LRG_LIVING_REGION_LEG_R },
		{ LRG_LIVING_LOSS_ARM_L, LRG_LIVING_REGION_ARM_L }, { LRG_LIVING_LOSS_ARM_R, LRG_LIVING_REGION_ARM_R }
	};

	g_return_if_fail (LRG_IS_LIVING_BODY (self));
	if ((loss & LRG_LIVING_LOSS_ALL) != 0)
		g_object_set (self, "awake", FALSE, NULL);
	for (i = 0; i < G_N_ELEMENTS (limbs); i++)
		if ((loss & limbs[i].loss) != 0)
			self->region[limbs[i].region] = 0.0f;
}

void
lrg_living_body_flinch (LrgLivingBody *self,
                        const gchar   *bone,
                        const gfloat  *at,
                        const gfloat  *direction,
                        gfloat         drama,
                        guint          seed)
{
	g_autoptr(GRand) luck = g_rand_new_with_seed (seed);
	const gint       part = bone != NULL ? lrg_physics_asset_find_part (lrg_ragdoll_get_asset (self->ragdoll), bone) : -1;
	LivingRole       role;
	gfloat           way[3];
	gfloat           off[3];
	gfloat           side[3];
	gfloat           arm;
	gfloat           inverse[4];
	gfloat           hard;
	gfloat           chance[6];
	guint            i;

	g_return_if_fail (LRG_IS_LIVING_BODY (self));
	g_return_if_fail (at != NULL && direction != NULL);

	/* always as many draws, whatever comes of them */
	for (i = 0; i < 6; i++)
		chance[i] = (gfloat) g_rand_double (luck);
	if (!(drama > 0.0f) || part < 0 || !self->awake)
		return;
	drama = MIN (drama, 3.0f);
	hard = drama * (0.55f + 0.9f * chance[0]);
	role = self->parts[part].role;
	memcpy (way, direction, sizeof way);
	v3_level (way, self->up);
	if (!v3_unit (way))
		memset (way, 0, sizeof way);
	v3_cross (self->ahead, self->up, side);
	v3_sub (at, self->parts[self->top].at, off);
	v3_level (off, self->up);
	/* pain is slower than a stumble: 0.15 to 0.3 s until something is done about it */
	memset (&self->flinch, 0, sizeof self->flinch);
	self->flinch.wait = 0.15f + 0.15f * chance[1];
	self->flinch.left = (0.7f + 1.6f * chance[2]) * CLAMP (hard, 0.5f, 1.6f);
	self->flinch.hold = self->flinch.left + 1.5f + 2.5f * chance[2];
	/* the side that is hit turns away from where it came from; some turn towards it */
	v3_cross (off, way, inverse);
	arm = CLAMP (v3_dot (inverse, self->up) / 0.16f, -1.0f, 1.0f);
	self->flinch.twist = 0.75f * hard * arm * (chance[3] < 0.12f ? -0.8f : 1.0f);
	if (role == ROLE_UPPER_ARM || role == ROLE_UPPER_ARM_R || role == ROLE_TRUNK)
		self->flinch.turn = fabsf (arm) > 0.4f && hard > 0.7f ? 1.2f * self->flinch.twist : 0.0f;
	/* a step or two the way it flew, or whichever way */
	v3_add (way, side, 0.8f * (chance[4] - 0.5f), self->flinch.drift);
	v3_add (self->flinch.drift, self->flinch.drift, 0.42f * hard * (0.4f + chance[5]) - 1.0f, self->flinch.drift);
	self->flinch.hand = -1;
	switch (role)
	{
	case ROLE_THIGH:
	case ROLE_SHANK:
	case ROLE_FOOT:
		self->flinch.bend = 0.45f * hard;
		self->flinch.hand = 0;
		self->flinch.twist *= 0.3f;
		break;
	case ROLE_THIGH_R:
	case ROLE_SHANK_R:
	case ROLE_FOOT_R:
		self->flinch.bend = 0.45f * hard;
		self->flinch.hand = 1;
		self->flinch.twist *= 0.3f;
		break;
	case ROLE_UPPER_ARM:
	case ROLE_FOREARM:
	case ROLE_HAND:
		self->flinch.hand = 1;
		self->flinch.bend = 0.12f * hard;
		break;
	case ROLE_UPPER_ARM_R:
	case ROLE_FOREARM_R:
	case ROLE_HAND_R:
		self->flinch.hand = 0;
		self->flinch.bend = 0.12f * hard;
		break;
	case ROLE_HIPS:
	case ROLE_TRUNK:
		/* belly and hips: over it, with a hand on it; a hit high at the side is an arm's */
		self->flinch.hand = v3_dot (off, side) > 0.0f ? 0 : 1;
		self->flinch.bend = (v3_dot (self->parts[part].at, self->up) < v3_dot (self->parts[self->top].at, self->up) - 0.05f ? 0.75f : 0.25f) * hard;
		break;
	case ROLE_NECK:
	case ROLE_HEAD:
	case N_ROLES:
	default:
		self->flinch.bend = 0.2f * hard;
		self->flinch.hand = chance[4] < 0.5f ? 0 : 1;
		break;
	}
	if (self->flinch.hand >= 0 && self->region[LRG_LIVING_REGION_ARM_L + self->flinch.hand] < 0.3f)
		self->flinch.hand = -1;
	/* where the hand goes: the place, on the part it is on */
	self->flinch.part = part;
	v3_sub (at, self->parts[part].at, off);
	lrg_dyn_quat_inv_rotate (self->parts[part].q, off, self->flinch.place);
	lrg_dynamics_world_wake_body (self->world, self->parts[part].body, NULL);
}

/* the wishes of a flinch as they are now; they add to those of balance */
void
_living_flinch (LrgLivingBody *self,
                gfloat         dt)
{
	gfloat to = 0.0f;
	gfloat ease;

	if (self->flinch.wait > 0.0f)
		self->flinch.wait -= dt;
	else if (self->flinch.hold > 0.0f)
	{
		self->flinch.left -= dt;
		self->flinch.hold -= dt;
		to = self->flinch.left > 0.0f ? 1.0f : 0.0f;
		if (self->flinch.turn != 0.0f)
		{
			self->turn_wish += self->flinch.turn;
			self->flinch.turn = 0.0f;
		}
	}
	ease = dt / (dt + (to > self->flinch.now ? 0.10f : 0.45f));
	self->flinch.now += (to - self->flinch.now) * ease;
	if (self->flinch.now < 0.001f && to == 0.0f)
		self->flinch.now = 0.0f;
}

/* the hand that goes to the place */
void
_living_flinch_hand (LrgLivingBody *self)
{
	const LivingPart *part;
	const gint        hand = self->flinch.hand;
	gint              upper;
	gint              lower;
	gfloat            at[3];
	gfloat            way[3];
	gfloat            length;
	gfloat            one;
	gfloat            two;
	gfloat            elbow;

	if (hand < 0 || self->flinch.wait > 0.0f || self->flinch.hold <= 0.0f)
		return;
	upper = self->role[ROLE_UPPER_ARM + hand];
	lower = self->role[ROLE_FOREARM + hand];
	if (upper < 0 || lower < 0)
		return;
	part = &self->parts[self->flinch.part];
	lrg_dyn_quat_rotate (part->q, self->flinch.place, at);
	v3_add (part->at, at, 1.0f, at);
	v3_sub (at, self->parts[upper].pivot, way);
	length = v3_length (way);
	/* upper arm and forearm are a triangle over it, the elbow down and out */
	v3_sub (self->parts[lower].pivot, self->parts[upper].pivot, at);
	one = v3_length (at);
	two = 0.95f * one;
	length = CLAMP (length, 0.35f * one, 0.99f * (one + two));
	elbow = (gfloat) G_PI - acosf (CLAMP ((one * one + two * two - length * length) / (2.0f * one * two), -1.0f, 1.0f));
	{
		const gfloat lift = acosf (CLAMP ((one * one + length * length - two * two) / (2.0f * one * length), -1.0f, 1.0f));
		gfloat       across[3];
		gfloat       turn[4];
		gfloat       vector[3];
		gfloat       side[3];

		v3_cross (self->ahead, self->up, side);
		v3_unit (way);
		/* the elbow hangs: the upper arm is turned down from the straight line */
		v3_add (self->up, side, hand == 0 ? 0.4f : -0.4f, across);
		/* and ahead, so that the forearm comes round the belly */
		v3_add (across, self->ahead, -0.8f, across);
		v3_cross (across, way, vector);
		if (!v3_unit (vector))
			return;
		v3_add (vector, vector, lift - 1.0f, vector);
		_living_quat_from (vector, turn);
		lrg_dyn_quat_rotate (turn, way, way);
	}
	{
		gfloat fore[3];

		lrg_dyn_quat_rotate (part->q, self->flinch.place, at);
		v3_add (part->at, at, 1.0f, at);
		v3_add (self->parts[upper].pivot, way, one, fore);
		v3_sub (at, fore, fore);
		_living_point_arm (self, (guint) hand, way, fore, MIN (elbow, 2.4f), 70.0f);
	}
}
