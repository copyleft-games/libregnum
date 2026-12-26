/* lrg-living-touch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody's own limbs on each other.  Most of them stop each other as any two bodies do.  Two
 * do not: an upper arm and the ribs, which are joined at the shoulder, and legs while one goes
 * past the other.  Those press on each other as flesh does, more the deeper, and round each
 * other: what goes by ahead stays ahead.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

/* N/m of two thighs, or an arm and ribs, pressed on each other up to where flesh is flat, and from
 * there on (guesses: 60 N dent it by 1.5 cm) */
#define FLESH_STIFF (4000.0f)
#define FLESH_FLAT  (0.030f)
#define FLAT_STIFF  (100000.0f)
/* N s/m: hardly any bounce for a leg of 10 kg */
#define FLESH_DAMP  (150.0f)
/* s that a leg has to pass the other */
#define PASSES_FOR  (0.15f)
/* of an upper arm, from the shoulder on, that lies in the trunk by how it is joined */
#define IN_SHOULDER (0.45f)

/* a limb as a line with a thickness: a capsule, or a foot along its sole */
static void
find_limb (LrgLivingBody *self,
           guint          part,
           gfloat         ends[2][3],
           gfloat        *radius)
{
	const LivingPart *it = &self->parts[part];
	LrgPhysicsShape  *shape = lrg_dynamics_world_get_shape (self->world, it->body);
	gfloat            way[3] = { 0.0f, 1.0f, 0.0f };
	gfloat            matrix[16];
	gfloat            half;
	guint             k;

	if (!lrg_dynamics_world_get_transform (self->world, it->body, matrix, NULL))
		memcpy (matrix + 12, it->at, sizeof way);
	else
		memcpy (way, matrix + 4, sizeof way);
	if (it->role == ROLE_FOOT || it->role == ROLE_FOOT_R)
	{
		const LivingLeg *leg = &self->legs[it->role == ROLE_FOOT ? 0 : 1];

		*radius = MIN (leg->half[1], leg->half[2]);
		half = leg->half[0] - *radius;
		memcpy (way, leg->ahead, sizeof way);
	}
	else
	{
		*radius = lrg_physics_shape_get_radius (shape);
		half = lrg_physics_shape_get_half_height (shape);
	}
	for (k = 0; k < 3; k++)
	{
		ends[0][k] = matrix[12 + k] - half * way[k];
		ends[1][k] = matrix[12 + k] + half * way[k];
	}
}

/* The nearest places of two lines, and whether they are on both of them and not at an end: only
 * then can one have gone through the other. */
static gboolean
nearest_places (gfloat  a[2][3],
                gfloat  b[2][3],
                gfloat *on_a,
                gfloat *on_b)
{
	gfloat d1[3];
	gfloat d2[3];
	gfloat off[3];
	gfloat aa;
	gfloat bb;
	gfloat ab;
	gfloat ao;
	gfloat bo;
	gfloat den;
	gfloat s;
	gfloat t;

	v3_sub (a[1], a[0], d1);
	v3_sub (b[1], b[0], d2);
	v3_sub (a[0], b[0], off);
	aa = MAX (v3_dot (d1, d1), 1e-6f);
	bb = MAX (v3_dot (d2, d2), 1e-6f);
	ab = v3_dot (d1, d2);
	ao = v3_dot (d1, off);
	bo = v3_dot (d2, off);
	den = aa * bb - ab * ab;
	s = den > 1e-8f ? CLAMP ((ab * bo - ao * bb) / den, 0.0f, 1.0f) : 0.0f;
	t = (ab * s + bo) / bb;
	if (t < 0.0f || t > 1.0f)
	{
		t = CLAMP (t, 0.0f, 1.0f);
		s = CLAMP ((t * ab - ao) / aa, 0.0f, 1.0f);
	}
	v3_add (a[0], d1, s, on_a);
	v3_add (b[0], d2, t, on_b);
	return s > 0.0f && s < 1.0f && t > 0.0f && t < 1.0f;
}

/* as deep as that they press on each other, at the place in between */
static void
press (LrgLimbTouch *touch,
       gfloat        depth,
       const gfloat *normal,
       const gfloat *one,
       const gfloat *other)
{
	guint k;

	touch->depth = depth;
	memcpy (touch->normal, normal, sizeof touch->normal);
	if (!(depth > 0.0f))
		return;
	for (k = 0; k < 3; k++)
		touch->point[k] = 0.5f * (one[k] + other[k]);
	touch->stiffness = depth < FLESH_FLAT ? FLESH_STIFF : (FLESH_STIFF * FLESH_FLAT + FLAT_STIFF * (depth - FLESH_FLAT)) / depth;
	touch->damping = FLESH_DAMP;
}

/* ==========================================================================
 * Legs
 * ========================================================================== */

static void
parts_of_pair (LrgLivingBody *self,
               guint          pair,
               guint         *one,
               guint         *other)
{
	const LivingLeg *l = &self->legs[0];
	const LivingLeg *r = &self->legs[1];

	*one = (guint) (pair % 3 == 0 ? l->thigh : pair % 3 == 1 ? l->shank : l->foot);
	*other = (guint) (pair / 3 == 0 ? r->thigh : pair / 3 == 1 ? r->shank : r->foot);
}

void
_living_let_legs_pass (LrgLivingBody *self,
                       guint          pairs)
{
	guint i;

	for (i = 0; i < 9; i++)
	{
		guint one;
		guint other;

		if (((self->legs_pass ^ pairs) >> i & 1u) == 0)
			continue;
		parts_of_pair (self, i, &one, &other);
		(void) lrg_dynamics_world_set_collision_between (self->world, self->parts[one].body, self->parts[other].body, (pairs >> i & 1u) == 0, NULL);
		self->leg_touch[i]->depth = 0.0f;
		memset (self->leg_touch[i]->normal, 0, sizeof self->leg_touch[i]->normal);
	}
	self->legs_pass = pairs;
}

/* A leg that crosses the other goes round it: the two press on each other softly meanwhile, back to
 * the side each came from, however deep it is.  Each two
 * limbs that are clear of each other are hard for each other again. */
static void
touch_legs (LrgLivingBody *self,
            gfloat         dt)
{
	guint    pairs = self->legs_pass;
	gboolean on_the_way = FALSE;
	guint    i;
	guint    k;

	if (pairs == 0)
	{
		self->passing = 0.0f;
		return;
	}
	self->passing += dt;
	if (self->crossing && self->swing >= 0)
	{
		const LivingLeg *leg = &self->legs[self->swing];
		const LivingLeg *other = &self->legs[1 - self->swing];
		gfloat           side[3];
		gfloat           now[3];
		gfloat           then[3];

		v3_cross (self->ahead, self->up, side);
		v3_sub (leg->sole, other->sole, now);
		v3_sub (self->swing_to, other->sole, then);
		on_the_way = v3_dot (now, side) * v3_dot (then, side) < 0.0f && self->passing < 2.0f * PASSES_FOR;
	}
	if (!on_the_way)
		self->crossing = FALSE;
	for (i = 0; i < 9; i++)
	{
		gfloat   a[2][3];
		gfloat   b[2][3];
		gfloat   r[2];
		gfloat   on_a[3];
		gfloat   on_b[3];
		gfloat   way[3];
		gfloat   gap;
		gboolean across;
		guint    one;
		guint    other;
		LrgLimbTouch *touch = self->leg_touch[i];

		if ((pairs >> i & 1u) == 0)
			continue;
		parts_of_pair (self, i, &one, &other);
		find_limb (self, one, a, &r[0]);
		find_limb (self, other, b, &r[1]);
		across = nearest_places (a, b, on_a, on_b);
		v3_sub (on_a, on_b, way);
		gap = v3_length (way);
		if (!v3_unit (way))
			memcpy (way, touch->normal, sizeof way);
		if (across)
		{
			gfloat d1[3];
			gfloat d2[3];
			gfloat n[3];

			v3_sub (a[1], a[0], d1);
			v3_sub (b[1], b[0], d2);
			v3_cross (d1, d2, n);
			/* across both, however near they are; lines side by side cross nowhere */
			if (v3_length (n) > 0.05f * v3_length (d1) * v3_length (d2) && v3_unit (n))
			{
				const gfloat sign = v3_dot (n, way) < 0.0f ? -1.0f : 1.0f;

				for (k = 0; k < 3; k++)
					way[k] = sign * n[k];
			}
		}
		/* From one step to the next it only turns: when it points the other way the lines have gone
		 * through each other, and that is as deep as it gets. */
		if (v3_dot (way, touch->normal) < 0.0f)
		{
			for (k = 0; k < 3; k++)
				way[k] = -way[k];
			gap = -gap;
		}
		gap -= r[0] + r[1];
		press (touch, -gap, way, on_a, on_b);
		if (gap > 0.002f && !on_the_way)
		{
			pairs &= ~(1u << i);
			continue;
		}
	}
	_living_let_legs_pass (self, pairs);
}

/* ==========================================================================
 * Arms
 * ========================================================================== */

/* The part of an upper arm below the shoulder, and the box of the chest it is joined to. */
static void
touch_arms (LrgLivingBody *self)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		LrgLimbTouch    *touch = self->arm_touch[i];
		const gint       arm = self->role[ROLE_UPPER_ARM + i];
		LrgPhysicsShape *box;
		gfloat           ends[2][3];
		gfloat           matrix[16];
		gfloat           half[3];
		gfloat           radius;
		gfloat           deepest = 0.0f;
		gfloat           normal[3] = { 0.0f, 0.0f, 0.0f };
		gfloat           place[3] = { 0.0f, 0.0f, 0.0f };
		guint            chest;
		guint            j;
		guint            k;

		if (touch == NULL)
			continue;
		touch->depth = 0.0f;
		chest = self->parts[self->parts[arm].parent].body;
		box = lrg_dynamics_world_get_shape (self->world, chest);
		if (!lrg_dynamics_world_get_transform (self->world, chest, matrix, NULL))
			continue;
		lrg_physics_shape_get_half_extents (box, half);
		find_limb (self, (guint) arm, ends, &radius);
		for (j = 0; j <= 8; j++)
		{
			const gfloat s = IN_SHOULDER + (1.0f - IN_SHOULDER) * (gfloat) j / 8.0f;
			gfloat       at[3];
			gfloat       in[3];
			gfloat       out[3];
			gfloat       depth;
			gfloat       n[3] = { 0.0f, 0.0f, 0.0f };
			gfloat       length;

			for (k = 0; k < 3; k++)
				at[k] = ends[0][k] + s * (ends[1][k] - ends[0][k]);
			v3_sub (at, matrix + 12, in);
			for (k = 0; k < 3; k++)
			{
				out[k] = v3_dot (in, matrix + 4 * k);
				n[k] = out[k] - CLAMP (out[k], -half[k], half[k]);
			}
			length = v3_length (n);
			if (length > 1e-5f)
			{
				depth = radius - length;
				v3_unit (n);
			}
			else
			{
				/* its line is in the ribs: out to the side where the shoulder is, or by the front or
				 * the back when that is much nearer */
				const gfloat side = i == 0 ? -1.0f : 1.0f;
				const gfloat aside = half[2] - side * out[2];
				const gfloat front = half[0] - fabsf (out[0]);

				memset (n, 0, sizeof n);
				if (front < 0.5f * aside)
				{
					n[0] = out[0] < 0.0f ? -1.0f : 1.0f;
					depth = radius + front;
				}
				else
				{
					n[2] = side;
					depth = radius + aside;
				}
			}
			if (depth <= deepest)
				continue;
			deepest = depth;
			memset (normal, 0, sizeof normal);
			for (k = 0; k < 3; k++)
				v3_add (normal, matrix + 4 * k, n[k], normal);
			v3_add (at, normal, -radius + 0.5f * depth, place);
		}
		press (touch, deepest, normal, place, place);
	}
}

/* ==========================================================================
 * All of it
 * ========================================================================== */

gboolean
_living_touch_begin (LrgLivingBody  *self,
                     GError        **error)
{
	guint i;

	for (i = 0; i < 9; i++)
	{
		guint one;
		guint other;

		parts_of_pair (self, i, &one, &other);
		self->leg_touch[i] = _lrg_limb_touch_new (self->parts[one].body, self->parts[other].body);
		if (!lrg_dynamics_world_add_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self->leg_touch[i]), NULL, error))
			return FALSE;
	}
	for (i = 0; i < 2; i++)
	{
		const gint arm = self->role[ROLE_UPPER_ARM + i];

		if (arm < 0 || self->parts[arm].parent < 0
		    || lrg_physics_shape_get_kind (lrg_dynamics_world_get_shape (self->world, self->parts[self->parts[arm].parent].body)) != LRG_PHYSICS_SHAPE_KIND_BOX
		    || lrg_physics_shape_get_kind (lrg_dynamics_world_get_shape (self->world, self->parts[arm].body)) != LRG_PHYSICS_SHAPE_KIND_CAPSULE)
			continue;
		self->arm_touch[i] = _lrg_limb_touch_new (self->parts[arm].body, self->parts[self->parts[arm].parent].body);
		if (!lrg_dynamics_world_add_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self->arm_touch[i]), NULL, error))
			return FALSE;
	}
	return TRUE;
}

static void
forget (LrgLivingBody *self,
        LrgLimbTouch **touch)
{
	if (*touch != NULL && self->world != NULL && lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (*touch)))
		lrg_dynamics_world_remove_constraint (self->world, LRG_PHYSICS_CONSTRAINT (*touch));
	g_clear_object (touch);
}

void
_living_touch_end (LrgLivingBody *self)
{
	guint i;

	for (i = 0; i < 9; i++)
		forget (self, &self->leg_touch[i]);
	for (i = 0; i < 2; i++)
		forget (self, &self->arm_touch[i]);
}

void
_living_touch_self (LrgLivingBody *self,
                    gfloat         dt)
{
	touch_legs (self, dt);
	touch_arms (self);
}
