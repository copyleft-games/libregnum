/* lrg-shooter-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gun is the master: it is put where eye, sights and target want it, pushed about by its
 * shots, and then arms bring the hands to its grips.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../animation/lrg-rig-private.h"
#include "../core/lrg-math3d.h"
#include "../foot/lrg-walker-component.h"
#include "../person/lrg-person-component-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-firearm-systems.h"
#include "lrg-shooter-component-private.h"

#define RAISES (0.35f)     /* s from low to the eye */
#define BLADED (0.62f)     /* radians that who has a long gun turns away from the target */
#define POCKET (0.05f)     /* m from the joint of the shoulder to its front, where the butt lies */

struct _LrgShooterComponent
{
	LrgComponent         parent_instance;
	gchar               *gun_name;
	gchar               *target;
	gboolean             raised;
	LrgAimStance         stance;
	gfloat               skill;
	gfloat               strength;
	guint                hands;
	gboolean             holds_breath;
	LrgFirearmPreset     systems;

	LrgPersonComponent  *person;      /* weak */
	LrgFirearmComponent *gun;         /* weak */
	gulong               fired;
	gfloat               axis;        /* m that its barrel is above where its entity is; under 0: unknown */
	LrgAim               aim;
	gfloat               high;        /* 0 low to 1 at the eye */
	gboolean             has_point;
	gfloat               point[3];
	guint                said;
	gboolean             asked;
	gboolean             on;
};

G_DEFINE_FINAL_TYPE (LrgShooterComponent, lrg_shooter_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_GUN,
	PROP_TARGET,
	PROP_RAISED,
	PROP_STANCE,
	PROP_SKILL,
	PROP_STRENGTH,
	PROP_HANDS,
	PROP_HOLDS_BREATH,
	PROP_SYSTEMS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static gfloat
ease (gfloat x)
{
	x = CLAMP (x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

static void
normalize (gfloat *v)
{
	const gfloat size = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	guint        k;

	for (k = 0; k < 3; k++)
		v[k] /= MAX (size, 1e-9f);
}

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	const gfloat x = a[1] * b[2] - a[2] * b[1];
	const gfloat y = a[2] * b[0] - a[0] * b[2];
	const gfloat z = a[0] * b[1] - a[1] * b[0];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

/* the hand of @self that has nothing else to do, and what it does */
static LrgActionReading
read_gun (LrgShooterComponent *self)
{
	LrgActionReading now;
	LrgAction       *action = self->gun != NULL ? lrg_firearm_component_get_action (self->gun) : NULL;

	memset (&now, 0, sizeof now);
	if (action != NULL)
		lrg_action_read (action, &now);
	return now;
}

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          LrgShooterComponent *self)
{
	LrgFirearm        *kind = lrg_firearm_component_get_firearm (gun);
	LrgFirearmHandling handling;
	LrgInteriorShot    shot;
	LrgAimBody         body;

	(void) speed;
	(void) time;
	if (!self->on || kind == NULL || !lrg_action_get_shot (lrg_firearm_component_get_action (gun), &shot))
		return;
	lrg_firearm_get_handling (kind, &handling);
	lrg_aim_body_init (&body);
	body.skill = (gdouble) self->skill;
	body.strength = (gdouble) self->strength;
	body.hands = MIN (self->hands, handling.hands);
	body.stance = self->stance;
	{
		gfloat quiet = 0.0f;

		/* gas that has slowed down in a tube pushes less */
		g_object_get (gun, "suppressor", &quiet, NULL);
		lrg_aim_kick (&self->aim, &handling, &body, quiet > 0.0f ? 0.8 * shot.push : shot.push);
	}
}

/* ==========================================================================
 * The body
 * ========================================================================== */

/* turns a bone, and all that hangs on it, by @q in the space of the body */
static void
turn_bone (LrgRig       *rig,
           const gchar  *name,
           const gfloat *axis,
           gfloat        angle,
           LrgBonePose  *local,
           LrgBonePose  *world)
{
	const gint        bone = lrg_rig_find_bone (rig, name);
	const LrgRigBone *bones;
	guint             n;
	gfloat            q[4], now[4], back[4], up[4];

	if (bone < 0 || !(fabsf (angle) > 1e-5f))
		return;
	bones = _lrg_rig_get_bones (rig, &n);
	lrg_math3d_quat_from_axis_angle (axis, angle, q);
	memcpy (now, &world[bone].rotation_x, sizeof now);
	lrg_math3d_quat_multiply (q, now, now);
	if (bones[bone].parent >= 0)
	{
		memcpy (up, &world[bones[bone].parent].rotation_x, sizeof up);
		lrg_math3d_quat_invert (up, back);
		lrg_math3d_quat_multiply (back, now, now);
	}
	lrg_math3d_quat_normalize (now, now);
	memcpy (&local[bone].rotation_x, now, sizeof now);
	_lrg_rig_to_world (rig, local, world, (guint) bone);
}

/* turns the head so that the face looks along @ahead of the world, a part of it with the neck */
static void
face (LrgRig            *rig,
      const LrgBonePose *root,
      const gfloat      *ahead,
      gfloat             weight,
      LrgBonePose       *local,
      LrgBonePose       *world)
{
	static const gchar *const bones[2] = { "neck", "head" };
	const gint                head = lrg_rig_find_bone (rig, "head");
	gfloat                    back[4], m[16], want[3];
	guint                     i, k;

	if (head < 0)
		return;
	memcpy (back, &root->rotation_x, sizeof back);
	lrg_math3d_quat_invert (back, back);
	lrg_math3d_quat_to_matrix (back, m);
	for (k = 0; k < 3; k++)
		want[k] = m[k] * ahead[0] + m[4 + k] * ahead[1] + m[8 + k] * ahead[2];
	for (i = 0; i < 2; i++)
	{
		gfloat axis[3], now[3], size, angle;

		/* at rest a face looks along +X */
		lrg_math3d_quat_to_matrix (&world[head].rotation_x, m);
		for (k = 0; k < 3; k++)
			now[k] = m[k];
		cross (now, want, axis);
		size = sqrtf (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
		if (size < 1e-5f)
			return;
		angle = atan2f (size, now[0] * want[0] + now[1] * want[1] + now[2] * want[2]);
		for (k = 0; k < 3; k++)
			axis[k] /= size;
		/* nobody turns their head further than that */
		turn_bone (rig, bones[i], axis, CLAMP (angle, 0.0f, 1.2f) * (i == 0 ? 0.4f : 1.0f) * weight, local, world);
	}
}

/* a place, or with @way a direction, of the body in the world */
static void
to_world (const LrgBonePose *root,
          gfloat             scale,
          const gfloat      *in,
          gboolean           way,
          gfloat            *out)
{
	gfloat m[16];
	gfloat v[3];
	guint  k;

	lrg_math3d_quat_to_matrix (&root->rotation_x, m);
	for (k = 0; k < 3; k++)
		v[k] = in[k] * (way ? 1.0f : scale);
	for (k = 0; k < 3; k++)
		out[k] = m[k] * v[0] + m[4 + k] * v[1] + m[8 + k] * v[2] + (way ? 0.0f : (&root->position_x)[k]);
}

/* A grip that an entity of the gun says. */
static gboolean
find_grip (LrgEntity3D *gun,
           const gchar *name,
           guint        side,
           gfloat       thick,
           PersonGrip  *out)
{
	LrgEntity3D *entity = lrg_entity3d_find_child (gun, name, TRUE);
	gfloat       m[16];
	guint        k;

	memset (out, 0, sizeof *out);
	if (entity == NULL)
		return FALSE;
	lrg_entity3d_get_world_matrix (entity, m);
	for (k = 0; k < 3; k++)
	{
		out->at[k] = m[12 + k];
		out->along[k] = m[4 + k];
		out->want[k] = -m[8 + k];
		/* the right hand lies on the right side */
		out->palm[k] = (side == 0 ? 1.0f : -1.0f) * m[k];
	}
	normalize (out->along);
	normalize (out->want);
	normalize (out->palm);
	out->thick = thick;
	out->weight = 1.0f;
	return TRUE;
}

/* from one grip to another */
static void
mix_grip (PersonGrip       *grip,
          const PersonGrip *other,
          gfloat            share)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		grip->at[k] += share * (other->at[k] - grip->at[k]);
		grip->along[k] += share * (other->along[k] - grip->along[k]);
		grip->want[k] += share * (other->want[k] - grip->want[k]);
		grip->palm[k] += share * (other->palm[k] - grip->palm[k]);
	}
	grip->thick += share * (other->thick - grip->thick);
	normalize (grip->along);
	normalize (grip->want);
	normalize (grip->palm);
}

/* What the free hand does while the action asks for it: it goes there, does it, and comes
 * back.  @side: which hand it is */
static void
lend_hand (LrgEntity3D            *gun,
           const LrgActionReading *now,
           const LrgBonePose      *root,
           gfloat                  scale,
           const LrgActionSpec    *action,
           guint                   side,
           PersonGrip             *grip)
{
	const gfloat part = (gfloat) now->hand_part;
	/* there by a quarter, away from the last quarter on */
	gfloat       share = ease (MIN (part / 0.22f, (1.0f - part) / 0.18f));
	PersonGrip   to;

	switch (now->hand)
	{
	case LRG_ACTION_HAND_RACK:
	case LRG_ACTION_HAND_POUND:
	case LRG_ACTION_HAND_PUSH:
		if (action->kind == LRG_ACTION_KIND_PUMP)
			return;
		/* it lets go of a slide where that runs forward by itself */
		if (action->kind <= LRG_ACTION_KIND_GAS)
			share = ease (MIN (part / 0.22f, (1.0f - part) / 0.2f));
		if (find_grip (gun, "GripSlide", side, 0.013f, &to))
			mix_grip (grip, &to, share);
		break;
	case LRG_ACTION_HAND_TAP:
		if (find_grip (gun, "GripMagazine", side, 0.015f, &to))
			mix_grip (grip, &to, ease (1.0f - fabsf (2.0f * part - 1.0f)));
		break;
	case LRG_ACTION_HAND_DROP:
	case LRG_ACTION_HAND_INSERT:
	{
		/* the magazine goes to and comes from the belt */
		const gfloat belt[3] = { 0.10f, 0.98f, side == 0 ? -0.19f : 0.19f };
		gfloat       at[3];
		const gfloat far = now->hand == LRG_ACTION_HAND_DROP ? part : 1.0f - part;

		if (!find_grip (gun, "GripMagazine", side, 0.015f, &to))
			return;
		to_world (root, scale, belt, FALSE, at);
		{
			const gfloat away = ease ((far - 0.45f) / 0.55f);
			guint        k;
			LrgEntity3D *magazine = lrg_entity3d_get_parent (lrg_entity3d_find_child (gun, "GripMagazine", TRUE));
			gfloat       place[3];

			/* and the magazine goes with the hand */
			if (magazine != NULL && magazine != gun)
				lrg_entity3d_get_world_position (magazine, place);
			for (k = 0; k < 3; k++)
			{
				place[k] += away * (at[k] - to.at[k]);
				to.at[k] += away * (at[k] - to.at[k]);
			}
			if (magazine != NULL && magazine != gun && away > 0.0f)
				lrg_entity3d_set_world_position (magazine, place);
		}
		mix_grip (grip, &to, now->hand == LRG_ACTION_HAND_DROP ? ease (part / 0.25f) : ease ((1.0f - part) / 0.18f));
		break;
	}
	case LRG_ACTION_HAND_NONE:
	case LRG_ACTION_HAND_RELEASE:
	case LRG_ACTION_HAND_ROD:
	default:
		break;
	}
}

/* what they aim at, in the world */
static void
find_target (LrgShooterComponent *self,
             LrgEntity3D         *entity,
             const LrgBonePose   *root,
             const gfloat        *eye,
             gfloat              *out)
{
	LrgWorld3D  *world = lrg_entity3d_get_world (entity);
	LrgEntity3D *target = self->target != NULL && *self->target != '\0' && world != NULL ? lrg_world3d_find_by_name (world, self->target) : NULL;
	const gfloat ahead[3] = { 1.0f, 0.0f, 0.0f };
	guint        k;

	if (self->has_point)
		memcpy (out, self->point, 3 * sizeof (gfloat));
	else if (target != NULL)
		lrg_entity3d_get_world_position (target, out);
	else
	{
		to_world (root, 1.0f, ahead, TRUE, out);
		for (k = 0; k < 3; k++)
			out[k] = eye[k] + 50.0f * out[k];
	}
}

/* Called by the person with each update, once their legs stand. */
static void
hold (LrgPersonComponent *person,
      LrgRig             *rig,
      const LrgBonePose  *root,
      gfloat              scale,
      gfloat              delta,
      LrgBonePose        *local,
      LrgBonePose        *world,
      gpointer            data)
{
	LrgShooterComponent *self = data;
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D         *gun = self->gun != NULL ? lrg_component_get_entity (LRG_COMPONENT (self->gun)) : NULL;
	LrgFirearm          *kind = self->gun != NULL ? lrg_firearm_component_get_firearm (self->gun) : NULL;
	const gint           eye_bone = lrg_rig_find_bone (rig, "eye.R");
	LrgFirearmHandling   handling;
	LrgActionSpec        action;
	LrgActionReading     now;
	LrgAimBody           body;
	gdouble              sway[2] = { 0.0, 0.0 };
	gfloat               eye[3], target[3], ahead[3], up[3], right[3], m[16];
	gfloat               high, far, lower;
	guint                k;

	if (entity == NULL || gun == NULL || kind == NULL || eye_bone < 0)
		return;
	lrg_firearm_get_handling (kind, &handling);
	lrg_firearm_get_action (kind, &action);
	now = read_gun (self);
	self->high = CLAMP (self->high + (self->raised ? delta : -delta) / RAISES, 0.0f, 1.0f);
	high = ease (self->high);

	/* the head goes to where the sights are, the back leans into it */
	{
		const gfloat across[3] = { 0.0f, 0.0f, -1.0f };

		if (handling.stock)
		{
			/* the left shoulder goes ahead: the butt lies in the right one, and the
			 * left arm gets as far as the fore-end */
			const gfloat above[3] = { 0.0f, 1.0f, 0.0f };

			turn_bone (rig, "spine", above, -0.5f * BLADED * high, local, world);
			turn_bone (rig, "chest", above, -0.5f * BLADED * high, local, world);
		}
		turn_bone (rig, "spine", across, 0.07f * high, local, world);
		turn_bone (rig, "neck", across, (handling.stock ? 0.16f : 0.05f) * high, local, world);
	}
	to_world (root, scale, &world[eye_bone].position_x, FALSE, eye);
	find_target (self, entity, root, eye, target);
	for (k = 0; k < 3; k++)
		ahead[k] = target[k] - eye[k];
	normalize (ahead);
	face (rig, root, ahead, high, local, world);
	if (handling.stock)
	{
		/* the cheek goes to the stock */
		const gfloat along[3] = { 1.0f, 0.0f, 0.0f };

		turn_bone (rig, "head", along, 0.20f * high, local, world);
	}
	/* the eye has moved with the head */
	to_world (root, scale, &world[eye_bone].position_x, FALSE, eye);
	for (k = 0; k < 3; k++)
		ahead[k] = target[k] - eye[k];
	normalize (ahead);
	/* held low it looks at the ground some metres ahead */
	ahead[1] -= 0.75f * (1.0f - high);
	normalize (ahead);

	lrg_aim_body_init (&body);
	body.skill = (gdouble) self->skill;
	body.strength = (gdouble) self->strength;
	body.hands = MIN (self->hands, handling.hands);
	body.stance = self->stance;
	body.holds_breath = self->holds_breath;
	{
		LrgComponent *walker = lrg_entity3d_get_component (entity, LRG_TYPE_WALKER_COMPONENT);
		LrgEffort    *effort = walker != NULL ? lrg_walker_component_get_effort (LRG_WALKER_COMPONENT (walker)) : NULL;

		if (effort != NULL)
		{
			LrgEffortReading tired;

			lrg_effort_read (effort, &tired);
			body.pulse = tired.pulse;
			body.breath = CLAMP ((tired.pulse - 90.0) / 90.0, 0.0, 1.0);
		}
	}
	if (self->on)
	{
		lrg_aim_step (&self->aim, &handling, &body, (gdouble) delta);
		lrg_aim_get_sway (&self->aim, &handling, &body, &sway[0], &sway[1]);
	}

	/* the frame of the gun: it looks along -Z */
	up[0] = up[2] = 0.0f;
	up[1] = 1.0f;
	cross (ahead, up, right);
	normalize (right);
	cross (right, ahead, up);
	{
		const gfloat turns[3] = { (gfloat) (self->aim.up + sway[0]), (gfloat) (self->aim.left + sway[1]), (gfloat) self->aim.roll };
		gfloat       q[4], r[16];

		/* the line of sight goes through the eye */
		lower = (gfloat) handling.sight + (self->axis >= 0.0f ? self->axis : (gfloat) handling.above) + 0.24f * (1.0f - high);
		far = 0.41f;
		if (handling.stock)
		{
			const gint limb = _lrg_rig_find_limb (rig, "hand.R");
			gfloat     joint[3];

			/* the butt lies before the joint of the shoulder */
			far = 0.20f;
			if (limb >= 0)
			{
				to_world (root, scale, &world[g_array_index (rig->limbs, LrgRigLimb, (guint) limb).bones[0]].position_x, FALSE, joint);
				far = (gfloat) handling.butt + POCKET;
				for (k = 0; k < 3; k++)
					far += (joint[k] - eye[k]) * ahead[k];
			}
		}
		far *= 0.72f + 0.28f * high;
		memset (m, 0, sizeof m);
		m[15] = 1.0f;
		for (k = 0; k < 3; k++)
		{
			m[k] = right[k];
			m[4 + k] = up[k];
			m[8 + k] = -ahead[k];
			m[12 + k] = eye[k] + ahead[k] * (far - (gfloat) self->aim.back) - up[k] * lower;
		}
		/* arms go up with it */
		m[13] += 0.10f * turns[0];
		/* up, to the side, and about itself: about the hands */
		lrg_math3d_quat_from_axis_angle (right, turns[0], q);
		lrg_math3d_quat_to_matrix (q, r);
		{
			gfloat turned[16];
			guint  c, i;

			memcpy (turned, m, sizeof turned);
			for (c = 0; c < 3; c++)
				for (i = 0; i < 3; i++)
					turned[4 * c + i] = r[i] * m[4 * c] + r[4 + i] * m[4 * c + 1] + r[8 + i] * m[4 * c + 2];
			memcpy (m, turned, sizeof m);
			lrg_math3d_quat_from_axis_angle (up, turns[1], q);
			lrg_math3d_quat_to_matrix (q, r);
			for (c = 0; c < 3; c++)
				for (i = 0; i < 3; i++)
					turned[4 * c + i] = r[i] * m[4 * c] + r[4 + i] * m[4 * c + 1] + r[8 + i] * m[4 * c + 2];
			memcpy (m, turned, sizeof m);
			lrg_math3d_quat_from_axis_angle (ahead, turns[2], q);
			lrg_math3d_quat_to_matrix (q, r);
			for (c = 0; c < 3; c++)
				for (i = 0; i < 3; i++)
					turned[4 * c + i] = r[i] * m[4 * c] + r[4 + i] * m[4 * c + 1] + r[8 + i] * m[4 * c + 2];
			memcpy (m, turned, sizeof m);
		}
	}
	lrg_entity3d_set_world_matrix (gun, m);

	/* and the hands to it */
	{
		const gfloat *const elbows = handling.stock ? up : NULL;
		const guint  busy = action.kind == LRG_ACTION_KIND_BOLT ? 1u : 0u;
		LrgEntity3D *trigger = lrg_entity3d_find_child (gun, "TriggerPoint", TRUE);
		PersonGrip   grip;

		if (find_grip (gun, "GripRight", 1u, handling.stock ? 0.017f : 0.016f, &grip))
		{
			if (trigger != NULL)
			{
				grip.finger = TRUE;
				lrg_entity3d_get_world_position (trigger, grip.trigger);
				lrg_entity3d_get_up (gun, grip.upright);
			}
			if (busy == 1u)
			{
				lend_hand (gun, &now, root, scale, &action, 1u, &grip);
				grip.finger = grip.finger && now.hand == LRG_ACTION_HAND_NONE;
			}
			for (k = 0; elbows != NULL && k < 3; k++)
				grip.elbow[k] = 0.8f * right[k] - elbows[k];
			_lrg_person_component_grip (person, 1u, &grip);
		}
		if (body.hands > 1u && find_grip (gun, "GripLeft", 0u, handling.stock ? 0.024f : 0.030f, &grip))
		{
			if (busy == 0u || now.hand == LRG_ACTION_HAND_DROP || now.hand == LRG_ACTION_HAND_INSERT || now.hand == LRG_ACTION_HAND_TAP)
				lend_hand (gun, &now, root, scale, &action, 0u, &grip);
			for (k = 0; elbows != NULL && k < 3; k++)
				grip.elbow[k] = -0.35f * right[k] - elbows[k];
			_lrg_person_component_grip (person, 0u, &grip);
		}
	}
}

/* ==========================================================================
 * The component
 * ========================================================================== */

static void
let_go (LrgShooterComponent *self)
{
	if (self->person != NULL)
		_lrg_person_component_set_arms (self->person, NULL, NULL);
	g_clear_weak_pointer (&self->person);
	if (self->gun != NULL && self->fired != 0)
		g_signal_handler_disconnect (self->gun, self->fired);
	self->fired = 0;
	g_clear_weak_pointer (&self->gun);
}

/* finds who they are and what they hold; either may come later, or go */
static void
look_around (LrgShooterComponent *self,
             LrgEntity3D         *entity)
{
	LrgWorld3D   *world = lrg_entity3d_get_world (entity);
	LrgComponent *person = lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT);
	LrgEntity3D  *gun = world != NULL && self->gun_name != NULL && *self->gun_name != '\0' ? lrg_world3d_find_by_name (world, self->gun_name) : NULL;
	LrgComponent *is = gun != NULL ? lrg_entity3d_get_component (gun, LRG_TYPE_FIREARM_COMPONENT) : NULL;

	if ((LrgComponent *) self->person == person && (LrgComponent *) self->gun == is)
		return;
	let_go (self);
	g_set_weak_pointer (&self->person, (LrgPersonComponent *) person);
	g_set_weak_pointer (&self->gun, (LrgFirearmComponent *) is);
	if (person != NULL)
		_lrg_person_component_set_arms (self->person, hold, self);
	if (is != NULL)
		self->fired = g_signal_connect (is, "fired", G_CALLBACK (on_fired), self);
	self->axis = -1.0f;
	if (is != NULL && lrg_entity3d_find_child (gun, "Chamber", TRUE) != NULL)
	{
		gfloat at[3];

		/* now, while it is closed: a barrel that tilts takes this along */
		lrg_entity3d_get_world_position (lrg_entity3d_find_child (gun, "Chamber", TRUE), at);
		lrg_entity3d_inverse_transform_point (gun, at, at);
		self->axis = at[1];
	}
}

static void
lrg_shooter_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgShooterComponent *self = LRG_SHOOTER_COMPONENT (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);

	(void) step;
	if (entity == NULL)
		return;
	if (!self->asked || self->said != lrg_substance_parts_get_generation ())
	{
		self->asked = TRUE;
		self->said = lrg_substance_parts_get_generation ();
		self->on = lrg_firearm_system_is_on (G_OBJECT (entity), self->systems, LRG_FIREARM_SYSTEM_HANDLING);
		if (!self->on)
			lrg_aim_init (&self->aim, 1);
	}
	look_around (self, entity);
}

void
lrg_shooter_component_aim_at (LrgShooterComponent *self,
                              const gfloat        *point)
{
	g_return_if_fail (LRG_IS_SHOOTER_COMPONENT (self));
	self->has_point = point != NULL;
	if (point != NULL)
		memcpy (self->point, point, sizeof self->point);
}

LrgFirearmComponent *
lrg_shooter_component_get_gun (LrgShooterComponent *self)
{
	g_return_val_if_fail (LRG_IS_SHOOTER_COMPONENT (self), NULL);
	return self->gun;
}

void
lrg_shooter_component_get_aim (LrgShooterComponent *self,
                               LrgAim              *out)
{
	g_return_if_fail (LRG_IS_SHOOTER_COMPONENT (self));
	g_return_if_fail (out != NULL);
	*out = self->aim;
}

gfloat
_lrg_shooter_component_get_high (LrgShooterComponent *self)
{
	return self->high;
}

static void
lrg_shooter_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	(void) world;
	let_go (LRG_SHOOTER_COMPONENT (component));
}

static void
lrg_shooter_component_dispose (GObject *object)
{
	let_go (LRG_SHOOTER_COMPONENT (object));
	G_OBJECT_CLASS (lrg_shooter_component_parent_class)->dispose (object);
}

static void
lrg_shooter_component_finalize (GObject *object)
{
	LrgShooterComponent *self = LRG_SHOOTER_COMPONENT (object);

	g_free (self->gun_name);
	g_free (self->target);
	G_OBJECT_CLASS (lrg_shooter_component_parent_class)->finalize (object);
}

static void
lrg_shooter_component_get_property (GObject    *object,
                                    guint       id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgShooterComponent *self = LRG_SHOOTER_COMPONENT (object);

	switch (id)
	{
	case PROP_GUN:          g_value_set_string (value, self->gun_name); break;
	case PROP_TARGET:       g_value_set_string (value, self->target); break;
	case PROP_RAISED:       g_value_set_boolean (value, self->raised); break;
	case PROP_STANCE:       g_value_set_enum (value, self->stance); break;
	case PROP_SKILL:        g_value_set_float (value, self->skill); break;
	case PROP_STRENGTH:     g_value_set_float (value, self->strength); break;
	case PROP_HANDS:        g_value_set_uint (value, self->hands); break;
	case PROP_HOLDS_BREATH: g_value_set_boolean (value, self->holds_breath); break;
	case PROP_SYSTEMS:      g_value_set_enum (value, self->systems); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_shooter_component_set_property (GObject      *object,
                                    guint         id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgShooterComponent *self = LRG_SHOOTER_COMPONENT (object);

	switch (id)
	{
	case PROP_GUN:
		g_free (self->gun_name);
		self->gun_name = g_value_dup_string (value);
		break;
	case PROP_TARGET:
		g_free (self->target);
		self->target = g_value_dup_string (value);
		break;
	case PROP_RAISED:       self->raised = g_value_get_boolean (value); break;
	case PROP_STANCE:       self->stance = (LrgAimStance) g_value_get_enum (value); break;
	case PROP_SKILL:        self->skill = g_value_get_float (value); break;
	case PROP_STRENGTH:     self->strength = g_value_get_float (value); break;
	case PROP_HANDS:        self->hands = g_value_get_uint (value); break;
	case PROP_HOLDS_BREATH: self->holds_breath = g_value_get_boolean (value); break;
	case PROP_SYSTEMS:
		self->systems = g_value_get_enum (value);
		self->asked = FALSE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_shooter_component_class_init (LrgShooterComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_shooter_component_dispose;
	object_class->finalize = lrg_shooter_component_finalize;
	object_class->get_property = lrg_shooter_component_get_property;
	object_class->set_property = lrg_shooter_component_set_property;
	component_class->fixed_update = lrg_shooter_component_fixed_update;
	component_class->world_exited = lrg_shooter_component_world_exited;

	/**
	 * LrgShooterComponent:gun:
	 *
	 * The name of the entity with the `firearm3d` that they hold.
	 *
	 * Since: 0.52
	 */
	properties[PROP_GUN] = g_param_spec_string ("gun", NULL, "Entity of the gun", NULL, rw);
	/**
	 * LrgShooterComponent:target:
	 *
	 * The name of an entity that they aim at.  lrg_shooter_component_aim_at() goes before it.
	 *
	 * Since: 0.52
	 */
	properties[PROP_TARGET] = g_param_spec_string ("target", NULL, "Entity they aim at", NULL, rw);
	/**
	 * LrgShooterComponent:raised:
	 *
	 * Whether the sights are at the eye.  Else the gun is held low.
	 *
	 * Since: 0.52
	 */
	properties[PROP_RAISED] = g_param_spec_boolean ("raised", NULL, "Whether they aim", TRUE, rw);
	/**
	 * LrgShooterComponent:stance:
	 *
	 * How steadily they hold it.  How they stand is the business of their animation.
	 *
	 * Since: 0.52
	 */
	properties[PROP_STANCE] = g_param_spec_enum ("stance", NULL, "How steadily", LRG_TYPE_AIM_STANCE, LRG_AIM_STANCE_STANDING, rw);
	/**
	 * LrgShooterComponent:skill:
	 *
	 * 0 for somebody who never did it, 1 for one who does it every day.
	 *
	 * Since: 0.52
	 */
	properties[PROP_SKILL] = g_param_spec_float ("skill", NULL, "Skill", 0.0f, 1.0f, 0.5f, rw);
	/**
	 * LrgShooterComponent:strength:
	 *
	 * 1 for somebody in the mean.
	 *
	 * Since: 0.52
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "Strength", 0.2f, 3.0f, 1.0f, rw);
	/**
	 * LrgShooterComponent:hands:
	 *
	 * How many hands hold it, 1 or 2; no more than the gun is made for.
	 *
	 * Since: 0.52
	 */
	properties[PROP_HANDS] = g_param_spec_uint ("hands", NULL, "Hands on it", 1, 2, 2, rw);
	/**
	 * LrgShooterComponent:holds-breath:
	 *
	 * Whether they hold their breath: steadier for some seconds.
	 *
	 * Since: 0.52
	 */
	properties[PROP_HOLDS_BREATH] = g_param_spec_boolean ("holds-breath", NULL, "Whether they hold their breath", FALSE, rw);
	/**
	 * LrgShooterComponent:systems:
	 *
	 * Whether what they hold kicks and sways, whatever the level says: a list of systems.
	 *
	 * Since: 0.52
	 */
	properties[PROP_SYSTEMS] = g_param_spec_enum ("systems", NULL, "A list of systems", LRG_TYPE_FIREARM_PRESET, LRG_FIREARM_PRESET_UNSAID, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_shooter_component_init (LrgShooterComponent *self)
{
	self->raised = TRUE;
	self->high = 1.0f;
	self->stance = LRG_AIM_STANCE_STANDING;
	self->skill = 0.5f;
	self->strength = 1.0f;
	self->hands = 2;
	lrg_aim_init (&self->aim, 1);
}

LrgShooterComponent *
lrg_shooter_component_new (void)
{
	return g_object_new (LRG_TYPE_SHOOTER_COMPONENT, NULL);
}
