/* lrg-person-limp.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How somebody sinks down is an animation that physics carries out: knees and hips give
 * way in the pose, muscles of real strength pull towards it, weaker and weaker, and the
 * floor does the rest.  That legs still take part of the weight on the way down is a limit
 * to how fast the hips go down, no muscle of ours.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../substance/lrg-handling.h"
#include "lrg-person-limp-private.h"

struct _PersonLimp
{
	LrgRagdoll       *ragdoll;
	LrgSkeleton      *skeleton;    /* what the physics writes into */
	LrgSkeleton      *wanted;      /* what the muscles want */
	LrgBonePose       root;
	guint             n_bones;
	gint              hips;        /* its part, -1 */
	gfloat            bend[3];     /* rad: hips, knees, back, when all of it gives way */
	gint             *kind;        /* a bone: 0 none, 1 thigh, 2 shank, 3 back */
	gfloat            strength;    /* as the motors have it */
	gfloat           *torque;      /* N m of each part at full strength */
	gboolean         *upper;       /* a part: of trunk or head */
};

/* What joints of a person allow, radians, and what the muscles over them pull with, N m:
 * round numbers of what handbooks of ergonomics have for grown up people. */
static const struct
{
	gfloat twist[2];
	gfloat swing;
	gfloat torque;
	gfloat friction;
} joints[] = {
	[LRG_BODY_SEGMENT_HEAD] = { { -0.5f, 0.5f }, 0.45f, 25.0f, 1.5f },
	[LRG_BODY_SEGMENT_TRUNK] = { { -0.20f, 0.20f }, 0.30f, 200.0f, 12.0f },
	[LRG_BODY_SEGMENT_UPPER_ARM] = { { -0.9f, 0.9f }, 1.35f, 60.0f, 3.0f },
	[LRG_BODY_SEGMENT_FOREARM] = { { 0.0f, 2.4f }, 0.08f, 50.0f, 2.0f },
	[LRG_BODY_SEGMENT_HAND] = { { -0.4f, 0.4f }, 0.6f, 8.0f, 0.5f },
	[LRG_BODY_SEGMENT_THIGH] = { { -0.25f, 2.0f }, 0.35f, 180.0f, 8.0f },
	[LRG_BODY_SEGMENT_SHANK] = { { -2.4f, 0.0f }, 0.05f, 150.0f, 6.0f },
	[LRG_BODY_SEGMENT_FOOT] = { { -0.6f, 0.5f }, 0.20f, 100.0f, 3.0f }
};

/* The least turn from x to @way. */
static void
from_x (const gfloat *way,
        gfloat       *q)
{
	const gfloat length = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	const gfloat w = 1.0f + way[0] / MAX (length, 1e-9f);
	gfloat       n;

	if (w < 1e-4f)
	{
		q[0] = q[1] = q[3] = 0.0f;
		q[2] = 1.0f;
		return;
	}
	q[0] = 0.0f;
	q[1] = -way[2] / MAX (length, 1e-9f);
	q[2] = way[1] / MAX (length, 1e-9f);
	q[3] = w;
	n = sqrtf (q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	q[1] /= n;
	q[2] /= n;
	q[3] /= n;
}

static void
from_y (const gfloat *way,
        gfloat       *q)
{
	const gfloat length = MAX (sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-9f);
	const gfloat w = 1.0f + way[1] / length;
	gfloat       n;

	if (w < 1e-4f)
	{
		q[0] = 1.0f;
		q[1] = q[2] = q[3] = 0.0f;
		return;
	}
	q[0] = way[2] / length;
	q[1] = 0.0f;
	q[2] = -way[0] / length;
	q[3] = w;
	n = sqrtf (q[0] * q[0] + q[2] * q[2] + q[3] * q[3]);
	q[0] /= n;
	q[2] /= n;
	q[3] /= n;
}

/* Bones that carry a part: one for each limb, and those of the trunk that have flesh. */
static LrgPhysicsAsset *
make_asset (LrgRig *rig,
            gint   *kind,
            GError **error)
{
	LrgPhysicsAsset  *asset = lrg_physics_asset_new ();
	guint             n;
	const LrgRigBone *bones = _lrg_rig_get_bones (rig, &n);
	gboolean          has[8][2];
	guint             i;
	guint             k;

	memset (has, 0, sizeof has);
	for (i = 0; i < n; i++)
	{
		const LrgRigBone              *bone = &bones[i];
		g_autoptr(LrgPhysicsAssetPart) part = NULL;
		LrgBodySegment                 segment;
		gfloat                         way[3];
		gfloat                         length = 0.0f;
		gint                           side;

		if (bone->radius < 0.025f || bone->twist_of >= 0 || bone->follows >= 0 || !lrg_body_segment_from_bone (bone->name, &segment)
		    || strstr (bone->name, "clavicle") != NULL)
			continue;
		side = g_str_has_suffix (bone->name, ".R");
		if (segment != LRG_BODY_SEGMENT_TRUNK && segment != LRG_BODY_SEGMENT_HEAD)
		{
			if (has[segment][side])
				continue;
			has[segment][side] = TRUE;
		}
		for (k = 0; k < 3; k++)
		{
			way[k] = bone->to[k] - bone->at[k];
			length += way[k] * way[k];
		}
		length = sqrtf (length);
		if (length < 0.01f)
			continue;
		part = lrg_physics_asset_part_new (bone->name);
		for (k = 0; k < 3; k++)
			part->offset[k] = 0.5f * way[k];
		if (segment == LRG_BODY_SEGMENT_TRUNK)
		{
			part->shape = LRG_PHYSICS_ASSET_SHAPE_BOX;
			part->half_extents[0] = 0.70f * bone->radius;
			part->half_extents[1] = 0.48f * length;
			part->half_extents[2] = 1.10f * bone->radius;
			kind[i] = bone->parent >= 0 ? 3 : 0;
		}
		else
		{
			part->shape = LRG_PHYSICS_ASSET_SHAPE_CAPSULE;
			part->radius = MIN (0.85f * bone->radius, 0.5f * length);
			part->half_height = MAX (0.5f * length - 0.5f * part->radius, 0.005f);
			from_y (way, part->rotation);
			kind[i] = segment == LRG_BODY_SEGMENT_THIGH ? 1 : segment == LRG_BODY_SEGMENT_SHANK ? 2 : 0;
		}
		part->joint = LRG_JOINT_SWING_TWIST;
		/* legs and feet turn about the line from side to side, the elbow about one across
		 * the arm, all else about itself */
		if (segment == LRG_BODY_SEGMENT_THIGH || segment == LRG_BODY_SEGMENT_SHANK || segment == LRG_BODY_SEGMENT_FOOT)
		{
			const gfloat across[3] = { 0.0f, 0.0f, 1.0f };

			from_x (across, part->joint_rotation);
		}
		else if (segment == LRG_BODY_SEGMENT_FOREARM)
		{
			const gfloat across[3] = { 0.0f, way[2], -way[1] };

			from_x (across, part->joint_rotation);
		}
		else
			from_x (way, part->joint_rotation);
		part->twist_min = joints[segment].twist[0];
		part->twist_max = joints[segment].twist[1];
		part->swing_y = part->swing_z = joints[segment].swing;
		part->friction = joints[segment].friction;
		part->motor_max_torque = joints[segment].torque;
		part->motor_frequency = 3.0f;
		part->motor_damping = 3.0f;
		if (lrg_physics_asset_add_part (asset, part, error) < 0)
		{
			g_object_unref (asset);
			return NULL;
		}
	}
	if (lrg_physics_asset_get_part_count (asset) < 6)
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_SKELETON, "too few of the bones of \"%s\" have names of a body", lrg_rig_get_name (rig));
		g_object_unref (asset);
		return NULL;
	}
	return asset;
}

/* What has a front and a back pair of legs falls with other joints: how far each turns about
 * the line across, from how the rig stands, by eye. */
static const struct
{
	const gchar *limb;
	gfloat       turns[3][2];    /* the upper bone, the lower one, that to the hoof */
} beast_legs[] = {
	{ "front_foot.L", { { -0.7f, 0.8f }, { -0.3f, 1.3f }, { -1.7f, 0.1f } } },
	{ "front_foot.R", { { -0.7f, 0.8f }, { -0.3f, 1.3f }, { -1.7f, 0.1f } } },
	{ "back_foot.L", { { -0.6f, 0.8f }, { -1.1f, 0.4f }, { -0.3f, 1.2f } } },
	{ "back_foot.R", { { -0.6f, 0.8f }, { -1.1f, 0.4f }, { -0.3f, 1.2f } } }
};

static gdouble
volume_of (const LrgPhysicsAssetPart *part)
{
	const gdouble r = part->radius;

	return G_PI * r * r * (2.0 * part->half_height + 4.0 / 3.0 * r);
}

/* All of it weighs the same a litre. */
static LrgPhysicsAsset *
make_beast (LrgRig  *rig,
            gdouble  mass,
            GError **error)
{
	g_autoptr(LrgPhysicsAsset) asset = lrg_physics_asset_new ();
	const gfloat               across[3] = { 0.0f, 0.0f, 1.0f };
	guint                      n;
	const LrgRigBone          *bones = _lrg_rig_get_bones (rig, &n);
	gdouble                    sum = 0.0;
	guint                      i;
	guint                      k;

	for (i = 0; i < n; i++)
	{
		const LrgRigBone              *bone = &bones[i];
		g_autoptr(LrgPhysicsAssetPart) part = NULL;
		const gfloat                  *turns = NULL;
		gfloat                         way[3];
		gfloat                         length = 0.0f;
		guint                          l;

		for (l = 0; l < G_N_ELEMENTS (beast_legs) && turns == NULL; l++)
		{
			const gint limb = _lrg_rig_find_limb (rig, beast_legs[l].limb);

			for (k = 0; k < 3 && limb >= 0; k++)
				if (g_array_index (rig->limbs, LrgRigLimb, limb).bones[k] == (gint) i)
					turns = beast_legs[l].turns[k];
		}
		if (turns == NULL && strcmp (bone->name, "hips") != 0 && strcmp (bone->name, "spine") != 0 && strcmp (bone->name, "chest") != 0
		    && strcmp (bone->name, "head") != 0 && !g_str_has_prefix (bone->name, "neck"))
			continue;
		for (k = 0; k < 3; k++)
		{
			way[k] = bone->to[k] - bone->at[k];
			length += way[k] * way[k];
		}
		length = sqrtf (length);
		if (length < 1e-3f || !(bone->radius > 0.0f))
			continue;
		part = lrg_physics_asset_part_new (bone->name);
		for (k = 0; k < 3; k++)
			part->offset[k] = 0.5f * way[k];
		part->shape = LRG_PHYSICS_ASSET_SHAPE_CAPSULE;
		/* legs do not touch each other when they are straight */
		part->radius = 0.9f * bone->radius;
		part->half_height = MAX (0.5f * length - 0.5f * part->radius, 0.005f);
		from_y (way, part->rotation);
		part->joint = LRG_JOINT_SWING_TWIST;
		from_x (turns != NULL ? across : way, part->joint_rotation);
		part->twist_min = turns != NULL ? turns[0] : -0.35f;
		part->twist_max = turns != NULL ? turns[1] : 0.35f;
		part->swing_y = part->swing_z = turns != NULL ? 0.12f : g_str_has_prefix (bone->name, "neck") ? 0.8f : strcmp (bone->name, "head") == 0 ? 0.6f : 0.3f;
		part->friction = (gfloat) mass * (turns != NULL ? 0.03f : 0.06f);
		part->motor_max_torque = (gfloat) mass * 2.5f;
		part->motor_frequency = 3.0f;
		part->motor_damping = 3.0f;
		sum += volume_of (part);
		if (lrg_physics_asset_add_part (asset, part, error) < 0)
			return NULL;
	}
	for (i = 0; i < lrg_physics_asset_get_part_count (asset); i++)
	{
		g_autoptr(LrgPhysicsAssetPart) part = lrg_physics_asset_part_copy (lrg_physics_asset_get_part (asset, i));

		part->mass = (gfloat) (mass * volume_of (part) / sum);
		if (!lrg_physics_asset_set_part (asset, i, part, error))
			return NULL;
	}
	return g_steal_pointer (&asset);
}

static void
into_skeleton (LrgSkeleton       *skeleton,
               const LrgBonePose *local,
               guint              n)
{
	guint i;

	for (i = 0; i < n; i++)
		lrg_bone_set_local_pose (lrg_skeleton_get_bone (skeleton, (gint) i), &local[i]);
	lrg_skeleton_calculate_world_poses (skeleton);
}

PersonLimp *
_lrg_person_limp_new (LrgRig            *rig,
                      gdouble            mass,
                      const LrgBonePose *local,
                      const LrgBonePose *root,
                      const gfloat      *velocity,
                      LrgDynamicsWorld  *world,
                      GError           **error)
{
	PersonLimp                *self = g_new0 (PersonLimp, 1);
	g_autoptr(LrgPhysicsAsset) asset = NULL;
	gboolean                   beast;
	guint                      i;

	(void) _lrg_rig_get_bones (rig, &self->n_bones);
	self->kind = g_new0 (gint, self->n_bones);
	self->root = *root;
	self->hips = -1;
	self->strength = -1.0f;
	self->bend[0] = 1.15f;
	self->bend[1] = 1.90f;
	self->bend[2] = 0.16f;
	self->skeleton = lrg_rig_create_skeleton (rig);
	self->wanted = lrg_rig_create_skeleton (rig);
	into_skeleton (self->skeleton, local, self->n_bones);
	beast = _lrg_rig_find_limb (rig, "front_foot.L") >= 0 && _lrg_rig_find_limb (rig, "back_foot.L") >= 0;
	asset = beast ? make_beast (rig, mass, error) : make_asset (rig, self->kind, error);
	if (asset == NULL)
	{
		_lrg_person_limp_free (self);
		return NULL;
	}
	if (!beast)
		(void) lrg_physics_asset_set_person_mass (asset, mass, 0.5);
	self->ragdoll = lrg_ragdoll_new (asset, self->skeleton, error);
	if (self->ragdoll != NULL)
		lrg_ragdoll_set_root_transform (self->ragdoll, root);
	if (self->ragdoll == NULL || !lrg_ragdoll_add_to_world (self->ragdoll, world, error))
	{
		_lrg_person_limp_free (self);
		return NULL;
	}
	lrg_ragdoll_set_mode (self->ragdoll, LRG_RAGDOLL_POWERED);
	lrg_ragdoll_set_linear_velocity (self->ragdoll, velocity);
	self->torque = g_new0 (gfloat, lrg_ragdoll_get_part_count (self->ragdoll));
	self->upper = g_new0 (gboolean, lrg_ragdoll_get_part_count (self->ragdoll));
	for (i = 0; i < lrg_ragdoll_get_part_count (self->ragdoll); i++)
	{
		LrgBodySegment segment;

		self->torque[i] = lrg_physics_asset_get_part (asset, i)->motor_max_torque;
		self->upper[i] = lrg_body_segment_from_bone (lrg_physics_asset_get_part (asset, i)->bone, &segment)
		                 && (segment == LRG_BODY_SEGMENT_TRUNK || segment == LRG_BODY_SEGMENT_HEAD);
		if (lrg_ragdoll_get_part_parent (self->ragdoll, i) < 0 && self->hips < 0)
			self->hips = (gint) i;
	}
	return self;
}

void
_lrg_person_limp_free (PersonLimp *self)
{
	if (self == NULL)
		return;
	if (self->ragdoll != NULL && lrg_ragdoll_get_world (self->ragdoll) != NULL)
		lrg_ragdoll_remove_from_world (self->ragdoll);
	g_clear_object (&self->ragdoll);
	g_clear_object (&self->skeleton);
	g_clear_object (&self->wanted);
	g_free (self->kind);
	g_free (self->torque);
	g_free (self->upper);
	g_free (self);
}

/* @q = the turn by @angle about z, then @q */
static void
bend (gfloat *q,
      gfloat  angle)
{
	const gfloat s = sinf (0.5f * angle);
	const gfloat c = cosf (0.5f * angle);
	const gfloat x = q[0];
	const gfloat y = q[1];
	const gfloat z = q[2];
	const gfloat w = q[3];

	q[0] = c * x - s * y;
	q[1] = c * y + s * x;
	q[2] = c * z + s * w;
	q[3] = c * w - s * z;
}

void
_lrg_person_limp_drive (PersonLimp        *self,
                        const LrgBonePose *local,
                        gfloat             strength)
{
	LrgDynamicsWorld *world = lrg_ragdoll_get_world (self->ragdoll);
	const guint       n_parts = lrg_ragdoll_get_part_count (self->ragdoll);
	/* half of the strength gone, and nobody stands any more */
	const gfloat      gives = isfinite (strength) ? CLAMP (2.0f * (1.0f - strength), 0.0f, 1.0f) : 1.0f;
	guint             i;
	guint             k;

	if (world == NULL)
		return;
	strength = CLAMP (strength, 0.0f, 1.0f);
	for (i = 0; i < self->n_bones; i++)
	{
		LrgBonePose pose = local[i];

		if (self->kind[i] == 1)
			bend (&pose.rotation_x, gives * self->bend[0]);
		else if (self->kind[i] == 2)
			bend (&pose.rotation_x, -gives * self->bend[1]);
		else if (self->kind[i] == 3)
			bend (&pose.rotation_x, -gives * self->bend[2]);
		lrg_bone_set_local_pose (lrg_skeleton_get_bone (self->wanted, (gint) i), &pose);
	}
	lrg_skeleton_calculate_world_poses (self->wanted);
	if (strength > 0.0f)
		lrg_ragdoll_drive_to_pose (self->ragdoll, self->wanted);
	if (fabsf (strength - self->strength) > 0.01f || (strength <= 0.0f && self->strength > 0.0f))
	{
		self->strength = strength;
		if (strength <= 0.0f)
			lrg_ragdoll_set_mode (self->ragdoll, LRG_RAGDOLL_PASSIVE);
		for (i = 0; i < n_parts && strength > 0.0f; i++)
		{
			LrgJoint *joint = lrg_ragdoll_get_joint (self->ragdoll, i);

			for (k = LRG_JOINT_AXIS_ROTATION_X; joint != NULL && k <= LRG_JOINT_AXIS_ROTATION_Z; k++)
				lrg_joint_set_motor (joint, (LrgJointAxis) k, LRG_JOINT_MOTOR_POSITION, self->torque[i] * strength);
		}
	}
	if (strength <= 0.0f)
		return;
	/* legs that still take a part of the weight: nobody who faints that way drops */
	for (i = 0; i < n_parts; i++)
	{
		const guint  body = lrg_ragdoll_get_body (self->ragdoll, i);
		const gfloat down = 0.15f + 0.45f * (1.0f - strength);
		const gfloat aside = 0.20f + 0.70f * (1.0f - strength);
		gfloat       v[3];
		gfloat       across;

		if (!self->upper[i] || !lrg_dynamics_world_get_linear_velocity (world, body, v, NULL))
			continue;
		across = sqrtf (v[0] * v[0] + v[2] * v[2]);
		if (v[1] >= -down && across <= aside)
			continue;
		v[1] = MAX (v[1], -down);
		if (across > aside)
		{
			v[0] *= aside / across;
			v[2] *= aside / across;
		}
		lrg_dynamics_world_set_linear_velocity (world, body, v, NULL);
	}
	if (self->hips >= 0)
	{
		const guint body = lrg_ragdoll_get_body (self->ragdoll, (guint) self->hips);
		gfloat      q[4];
		gfloat      w[3];

		if (lrg_dynamics_world_get_orientation (world, body, q, NULL) && lrg_dynamics_world_get_angular_velocity (world, body, w, NULL))
		{
			/* up of the hips, by where it leans to; the turn that brings it upright is
			 * that times the vertical.  So weak that no step makes it swing */
			const gfloat up[3] = { 2.0f * (q[0] * q[1] - q[3] * q[2]), 1.0f - 2.0f * (q[0] * q[0] + q[2] * q[2]), 2.0f * (q[1] * q[2] + q[3] * q[0]) };
			const gfloat torque[3] = { strength * (-150.0f * up[2] - 4.0f * w[0]), -4.0f * strength * w[1], strength * (150.0f * up[0] - 4.0f * w[2]) };

			lrg_dynamics_world_apply_torque (world, body, torque, NULL);
		}
	}
}

void
_lrg_person_limp_read (PersonLimp  *self,
                       LrgBonePose *local)
{
	guint i;

	/* bones without a part stay as the animation has them: fingers, a face */
	into_skeleton (self->skeleton, local, self->n_bones);
	lrg_ragdoll_write_pose (self->ragdoll);
	for (i = 0; i < self->n_bones; i++)
		local[i] = *lrg_bone_get_local_pose (lrg_skeleton_get_bone (self->skeleton, (gint) i));
}

const LrgBonePose *
_lrg_person_limp_get_root (PersonLimp *self)
{
	return &self->root;
}

LrgRagdoll *
_lrg_person_limp_get_ragdoll (PersonLimp *self)
{
	return self->ragdoll;
}
