/* lrg-living-rise.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Getting up.  A row of poses is wanted one after the other, by muscles as strong as they
 * are; floor, hands, knees and feet do the rest: over onto the belly, up on hands and
 * knees, the hips up and back until the feet lie flat.  When those have the weight and it
 * is over them, standing up is the matter of lrg-living-balance.c.  Who is too weak or lies
 * under something does not get there, rests and tries again.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

enum { ROLL, PUSH, N_ROWS };

/*TUNE*/
gfloat _living_rises[N_ROWS][RISE_POSES][RISE_NUMBERS] = {
	{
		{ 0.45f, 1.00f, 1.40f, 0.00f, 0.00f, 0.10f, 0.00f, 0.10f, 0.20f, -0.20f, 0.20f, 1.20f, 0.30f, 0.60f },
		{ 0.45f, 1.30f, 1.20f, 0.00f, 0.00f, 0.10f, 0.00f, 0.10f, 0.20f, 0.50f, -0.50f, 1.60f, -0.20f, 0.30f },
		{ 0.45f, 0.90f, 1.00f, 0.00f, 0.00f, 0.10f, 0.00f, 0.10f, 0.10f, 0.50f, -0.50f, 1.60f, -0.20f, 0.50f },
		{ 0.40f, 0.30f, 0.40f, 0.00f, 0.10f, 0.20f, 0.00f, 0.10f, 0.00f, 0.20f, 0.00f, 1.20f, 0.20f, 1.20f },
		{ 0.40f, 0.10f, 0.30f, 0.20f, 0.10f, 0.30f, 0.20f, 0.10f, 0.00f, 0.00f, 0.00f, 0.90f, 0.40f, 1.90f },
		{ 0.40f, 0.10f, 0.30f, 0.20f, 0.10f, 0.30f, 0.20f, 0.10f, 0.00f, 0.00f, 0.00f, 0.90f, 0.40f, 1.90f }
	},
	{
		{ 0.50f, 0.10f, 0.30f, 0.40f, 0.10f, 0.30f, 0.40f, 0.10f, 0.00f, 0.00f, 0.00f, 0.90f, 0.50f, 2.00f },
		{ 0.70f, 1.30f, 1.50f, 0.50f, 1.30f, 1.50f, 0.50f, 0.10f, 0.10f, 0.00f, 0.00f, 1.40f, 0.30f, 1.00f },
		{ 0.50f, 1.60f, 1.60f, 0.50f, 1.60f, 1.60f, 0.50f, 0.10f, 0.10f, 0.00f, 0.00f, 1.60f, 0.20f, 0.20f },
		{ 0.70f, 2.00f, 0.90f, 0.40f, 2.00f, 0.90f, 0.40f, 0.12f, 0.20f, 0.00f, 0.00f, 2.00f, 0.20f, 0.10f },
		{ 0.60f, 2.10f, 1.10f, 0.50f, 2.10f, 1.10f, 0.50f, 0.12f, 0.30f, 0.00f, 0.00f, 2.40f, 0.20f, 0.10f },
		{ 0.60f, 2.10f, 1.20f, 0.50f, 2.10f, 1.20f, 0.50f, 0.12f, 0.30f, 0.00f, 0.00f, 2.40f, 0.20f, 0.10f }
	}
};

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

static void
begin_row (LrgLivingBody *self,
           guint          row)
{
	self->rise_from = row;
	self->rise_pose = 0;
	self->rise_time = 0.0f;
	self->steady = 0.0f;
}

void
_living_rise_begin (LrgLivingBody *self)
{
	gfloat       side;
	const gfloat faces = faces_up (self, &side);

	/* over the side it half lies on, else over either */
	self->rise_mirrored = fabsf (side) > 0.2f ? side < 0.0f : (self->steps & 1u) != 0u;
	begin_row (self, faces < -0.55f ? PUSH : ROLL);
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
	gfloat        feet[3];
	gfloat        off[3];
	gfloat        weight;
	gfloat        faces;
	gfloat        side;
	gfloat        t;
	guint         i;
	guint         k;

	faces = faces_up (self, &side);
	if (self->rise_from == ROLL && faces < -0.7f)
		begin_row (self, PUSH);
	poses = (const gfloat (*)[RISE_NUMBERS]) (self->rise_table != NULL ? self->rise_table + self->rise_from * RISE_POSES * RISE_NUMBERS : &_living_rises[self->rise_from][0][0]);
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

	/* over the feet, they lie flat and bear: up */
	for (k = 0; k < 3; k++)
		feet[k] = 0.5f * (self->legs[0].sole[k] + self->legs[1].sole[k]);
	v3_sub (self->com, feet, off);
	v3_add (off, self->vel, 0.3f, off);
	v3_level (off, self->up);
	weight = (self->legs[0].force + self->legs[1].force) / MAX (self->mass * self->gravity, 1.0f);
	if (_living_foot_flat (self, 0) && _living_foot_flat (self, 1) && weight > 0.6f && v3_length (off) < 0.15f && _living_height (self) > 0.3f * self->high)
		self->steady += dt;
	else
		self->steady = 0.0f;
	if (self->steady > 0.03f)
	{
		_living_stand_up (self);
		return;
	}
	/* it does not work out: rest, and once more */
	if (self->since > 7.0f)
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
			const gfloat aside = pose[12] + (self->rise_from == ROLL ? -out * way * pose[9] : 0.0f);
			gfloat       to[3];

			for (k = 0; k < 3; k++)
				to[k] = cosf (aside) * (sinf (pose[11]) * axes[0][k] - cosf (pose[11]) * axes[1][k]) + out * sinf (aside) * axes[2][k];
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

__attribute__((visibility("default"))) void _living_debug_table (LrgLivingBody *self, const gfloat *table);
void
_living_debug_table (LrgLivingBody *self,	/* DEBUG */
                     const gfloat  *table)
{
	self->rise_table = table;
}
