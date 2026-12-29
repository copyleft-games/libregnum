/* lrg-living-limp.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody who is no longer there.  What steers the muscles stops at once; the muscles let go by
 * and by.  And what then is left is no empty joint: tendons, ligaments, skin and muscles that
 * nobody tenses pull back, next to nothing about the middle of a joint and more and more towards
 * its ends.  They do not hold anybody up: 2 to 5 N m where a knee would need a hundred.
 *
 * Who is awake has nothing of this: the torques that were measured of people at full strength
 * contain it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-living-private.h"

/* Legs: Silder, Whittington, Heiderscheit, Thelen 2007, "Identification of passive elastic joint
 * moment-angle relationships in the lower extremity", J Biomech 40(12), 2628 (PMC2020832), the
 * means of 20 people: 1 N m x exp (gain x (angle - offset)), gains read as by the radian, flexion
 * and toes up above 0.  Those that go over two joints pull at both.  The calf that goes over the
 * knee is left out: the sign of its term, as far as it could be read, is not that of its anatomy. */
#define PEOPLE_WEIGHED    (67.5f)       /* kg, their mean */
#define DEGREES           (0.017453293f)
#define RECTUS_HIP        (3.1f)
#define RECTUS_KNEE       (1.9f)
#define RECTUS_AT         (24.4f * DEGREES)
#define HAMSTRINGS_HIP    (5.1f)
#define HAMSTRINGS_KNEE   (3.9f)
#define HAMSTRINGS_AT     (30.8f * DEGREES)
#define HIP_FLEXORS       (5.1f)
#define HIP_FLEXORS_AT    (19.5f * DEGREES)
#define HIP_EXTENSORS     (2.0f)
#define HIP_EXTENSORS_AT  (27.3f * DEGREES)
#define KNEE_FLEXORS      (5.8f)
#define KNEE_FLEXORS_AT   (12.8f * DEGREES)
#define KNEE_EXTENSORS    (3.5f)
#define KNEE_EXTENSORS_AT (101.9f * DEGREES)
#define ANKLE_DOWN        (4.9f)
#define ANKLE_DOWN_AT     (-3.4f * DEGREES)
/* where the curves end, N m of one of them: further than anybody was turned (a guess) */
#define MOST_OF_ONE       (150.0f)

/* a (exp (b |angle|) - 1): N m and 1/rad */
typedef struct
{
	gfloat a, b;
} Curve;

/* The trunk: McGill, Seguin, Bennett 1994, 37 people with silent muscles, as tabled in PMC9293810:
 * 0.29 N m/degree at 2 degrees of bending forwards to 1.34 at 16, backwards 0.17 to 0.86 at 22,
 * sideways 0.32 to 2.16 at 20, turning 0.13 to 0.64 at 24.  Exponentials through the first and the last. */
static const Curve trunk_forward = { 2.13f, 6.26f }, trunk_back = { 1.79f, 4.64f }, trunk_side = { 2.43f, 6.08f }, trunk_turn = { 1.55f, 4.15f };
/* The neck: people bore some 10 N m at most when it was bent for them (McGill, Jones, Bennett,
 * Bishop 1994); that this is at 50 degrees, and the shape, are guesses. */
static const Curve neck = { 0.52f, 3.44f };
/* Guesses: 10 N m at 90 degrees of a shoulder, at 40 of a hip that goes aside or turns, and at 25
 * of an ankle that tips. */
static const Curve shoulder = { 0.45f, 2.0f }, hip_aside = { 1.2f, 3.2f }, ankle_aside = { 1.0f, 5.5f };
/* N m/rad: elbow 0.4 to 1.8 in 19 people (Wiegner and Watts 1986), wrist 1.72 (PMC7739808) */
#define ELBOW             (1.1f)
#define ELBOW_AT          (0.35f)       /* rad: how a slack arm hangs (a guess) */
#define WRIST             (1.72f)

/* N m s/rad: 0.24 for the knee (Valle et al. 2006, PMC1693559: 0.014 height^5, 1.76 m); the others are
 * guesses beside it */
static const gfloat brakes[N_ROLES] = {
	[ROLE_HIPS] = 1.0f, [ROLE_TRUNK] = 1.0f, [ROLE_NECK] = 0.2f, [ROLE_HEAD] = 0.2f,
	[ROLE_UPPER_ARM] = 0.2f, [ROLE_UPPER_ARM_R] = 0.2f, [ROLE_FOREARM] = 0.1f, [ROLE_FOREARM_R] = 0.1f, [ROLE_HAND] = 0.03f, [ROLE_HAND_R] = 0.03f,
	[ROLE_THIGH] = 0.5f, [ROLE_THIGH_R] = 0.5f, [ROLE_SHANK] = 0.24f, [ROLE_SHANK_R] = 0.24f, [ROLE_FOOT] = 0.1f, [ROLE_FOOT_R] = 0.1f
};

/* one of the exponentials: adds @way times it, and how it changes with the angle by @by */
static void
pull (gfloat  exponent,
      gfloat  way,
      gfloat  by,
      gfloat *torque,
      gfloat *stiffness)
{
	const gfloat most = (gfloat) lrg_det_log (MOST_OF_ONE);
	const gfloat size = (gfloat) lrg_det_exp (MIN (exponent, most));

	*torque += way * size;
	if (exponent < most)
		*stiffness += fabsf (way * by) * size;
}

/* @joints in a row share the angle */
static void
bend (const Curve *curve,
      gfloat       angle,
      gfloat       joints,
      gfloat      *torque,
      gfloat      *stiffness)
{
	const gfloat grown = (gfloat) lrg_det_exp (MIN (curve->b * joints * fabsf (angle), (gfloat) lrg_det_log (MOST_OF_ONE / curve->a)));

	*torque -= (angle < 0.0f ? -1.0f : 1.0f) * curve->a * (grown - 1.0f);
	*stiffness += joints * curve->a * curve->b * grown;
}

static gfloat
angle_of (const LrgLivingBody *self,
          LivingRole           role)
{
	return self->role[role] >= 0 ? self->parts[self->role[role]].angle[0] : 0.0f;
}

/* N m in the frame of the joint that its tissue pulls with, and N m/rad against more of it */
static void
find_tissue (LrgLivingBody *self,
             guint          index,
             const gfloat  *joints,
             gfloat        *torque,
             gfloat        *stiffness)
{
	const LivingPart *part = &self->parts[index];
	const gfloat     *angle = part->angle;
	const gboolean    right = part->role == ROLE_THIGH_R || part->role == ROLE_SHANK_R || part->role == ROLE_FOOT_R;
	/* flexion of the knee is below 0 in its joint */
	const gfloat      hip = angle_of (self, right ? ROLE_THIGH_R : ROLE_THIGH), knee = -angle_of (self, right ? ROLE_SHANK_R : ROLE_SHANK);
	const gfloat      rectus = -RECTUS_HIP * (hip - RECTUS_AT) + RECTUS_KNEE * knee;
	const gfloat      hamstrings = HAMSTRINGS_HIP * (hip - HAMSTRINGS_AT) - HAMSTRINGS_KNEE * knee;

	switch (part->role)
	{
	case ROLE_THIGH:
	case ROLE_THIGH_R:
		pull (rectus, 1.0f, RECTUS_HIP, &torque[0], &stiffness[0]);
		pull (-HIP_FLEXORS * (hip - HIP_FLEXORS_AT), 1.0f, HIP_FLEXORS, &torque[0], &stiffness[0]);
		pull (hamstrings, -1.0f, HAMSTRINGS_HIP, &torque[0], &stiffness[0]);
		pull (HIP_EXTENSORS * (hip - HIP_EXTENSORS_AT), -1.0f, HIP_EXTENSORS, &torque[0], &stiffness[0]);
		bend (&hip_aside, angle[1], 1.0f, &torque[1], &stiffness[1]);
		bend (&hip_aside, angle[2], 1.0f, &torque[2], &stiffness[2]);
		break;
	case ROLE_SHANK:
	case ROLE_SHANK_R:
		pull (rectus, RECTUS_KNEE / RECTUS_HIP, RECTUS_KNEE, &torque[0], &stiffness[0]);
		pull (KNEE_EXTENSORS * (knee - KNEE_EXTENSORS_AT), 1.0f, KNEE_EXTENSORS, &torque[0], &stiffness[0]);
		pull (hamstrings, -HAMSTRINGS_KNEE / HAMSTRINGS_HIP, HAMSTRINGS_KNEE, &torque[0], &stiffness[0]);
		pull (-KNEE_FLEXORS * (knee - KNEE_FLEXORS_AT), -1.0f, KNEE_FLEXORS, &torque[0], &stiffness[0]);
		break;
	case ROLE_FOOT:
	case ROLE_FOOT_R:
		pull (ANKLE_DOWN * (angle[0] - ANKLE_DOWN_AT), -1.0f, ANKLE_DOWN, &torque[0], &stiffness[0]);
		bend (&ankle_aside, angle[1], 1.0f, &torque[1], &stiffness[1]);
		bend (&ankle_aside, angle[2], 1.0f, &torque[2], &stiffness[2]);
		break;
	case ROLE_HIPS:
	case ROLE_TRUNK:
		bend (&trunk_turn, angle[0], joints[0], &torque[0], &stiffness[0]);
		bend (&trunk_side, angle[1], joints[0], &torque[1], &stiffness[1]);
		bend (angle[2] < 0.0f ? &trunk_forward : &trunk_back, angle[2], joints[0], &torque[2], &stiffness[2]);
		break;
	case ROLE_NECK:
	case ROLE_HEAD:
		bend (&neck, angle[0], joints[1], &torque[0], &stiffness[0]);
		bend (&neck, angle[1], joints[1], &torque[1], &stiffness[1]);
		bend (&neck, angle[2], joints[1], &torque[2], &stiffness[2]);
		break;
	case ROLE_UPPER_ARM:
	case ROLE_UPPER_ARM_R:
		bend (&shoulder, angle[0], 1.0f, &torque[0], &stiffness[0]);
		bend (&shoulder, angle[1], 1.0f, &torque[1], &stiffness[1]);
		bend (&shoulder, angle[2], 1.0f, &torque[2], &stiffness[2]);
		break;
	case ROLE_FOREARM:
	case ROLE_FOREARM_R:
		torque[0] -= ELBOW * (angle[0] - ELBOW_AT);
		stiffness[0] += ELBOW;
		break;
	case ROLE_HAND:
	case ROLE_HAND_R:
		torque[1] -= WRIST * angle[1];
		torque[2] -= WRIST * angle[2];
		stiffness[1] += WRIST;
		stiffness[2] += WRIST;
		break;
	case N_ROLES:
	default:
		break;
	}
}

/* before a step: what tissue does in it to who is limp; nothing to anybody else */
void
_living_slacken (LrgLivingBody *self)
{
	const gboolean limp = !self->awake && self->tissue > 0.0f;
	const gfloat   size = self->tissue * self->body_mass / PEOPLE_WEIGHED;
	gfloat         joints[2] = { 0.0f, 0.0f };
	guint          i, k;

	for (i = 0; limp && i < self->n; i++)
		if (self->parts[i].muscle != NULL)
		{
			joints[0] += self->parts[i].role == ROLE_HIPS || self->parts[i].role == ROLE_TRUNK;
			joints[1] += self->parts[i].role == ROLE_NECK || self->parts[i].role == ROLE_HEAD;
		}
	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];

		if (part->muscle == NULL)
			continue;
		part->muscle->slack = limp && part->role != N_ROLES;
		if (!part->muscle->slack)
			continue;
		memset (part->muscle->tissue, 0, sizeof part->muscle->tissue);
		memset (part->muscle->firm, 0, sizeof part->muscle->firm);
		find_tissue (self, i, joints, part->muscle->tissue, part->muscle->firm);
		for (k = 0; k < 3; k++)
		{
			part->muscle->tissue[k] *= size;
			part->muscle->firm[k] *= size;
			part->muscle->brake[k] = size * brakes[part->role];
		}
	}
}
