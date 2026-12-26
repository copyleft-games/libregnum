/* lrg-living-asset.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../animation/lrg-rig-private.h"
#include "../substance/lrg-body-build.h"
#include "../substance/lrg-handling.h"
#include "lrg-living-private.h"

/* How far the joints of a person go, rad from standing straight with the arms a little
 * away, and what tendons and skin hold against slow turns, N m.  Round numbers of
 * handbooks of anatomy: guesses in their last digit. */
static const struct
{
	gfloat twist[2];
	gfloat swing[2];
	gfloat friction;
} joints[] = {
	[LRG_BODY_SEGMENT_HEAD] = { { -0.6f, 0.6f }, { 0.40f, 0.40f }, 0.5f },
	[LRG_BODY_SEGMENT_TRUNK] = { { -0.25f, 0.25f }, { 0.35f, 0.35f }, 2.0f },
	[LRG_BODY_SEGMENT_UPPER_ARM] = { { -1.2f, 1.2f }, { 1.90f, 1.90f }, 0.5f },
	[LRG_BODY_SEGMENT_FOREARM] = { { 0.0f, 2.5f }, { 0.10f, 0.10f }, 0.3f },
	[LRG_BODY_SEGMENT_HAND] = { { -0.5f, 0.5f }, { 1.0f, 1.0f }, 0.2f },
	[LRG_BODY_SEGMENT_THIGH] = { { -0.35f, 2.1f }, { 0.60f, 0.70f }, 1.0f },
	[LRG_BODY_SEGMENT_SHANK] = { { -2.4f, 0.0f }, { 0.06f, 0.06f }, 0.6f },
	[LRG_BODY_SEGMENT_FOOT] = { { -0.8f, 0.55f }, { 0.25f, 0.35f }, 0.3f }
};

static void
from_axis (guint         axis,
           const gfloat *way,
           gfloat       *q)
{
	gfloat x[3] = { 0.0f, 0.0f, 0.0f };
	gfloat y[3] = { 0.0f, 0.0f, 0.0f };
	gfloat to[3];
	gfloat across[3] = { 0.0f, 0.0f, 1.0f };

	x[axis] = 1.0f;
	memcpy (to, way, sizeof to);
	v3_unit (to);
	/* anything across will do: the least turn */
	v3_cross (x, to, across);
	if (!v3_unit (across))
	{
		across[0] = across[1] = 0.0f;
		across[2] = 1.0f;
	}
	memcpy (y, across, sizeof y);
	_living_quat_between (x, y, to, y, q);
}

/* by @build, or without one by @mass and @female, all as a mean body is */
static LrgPhysicsAsset *
make (LrgRig              *rig,
      const LrgBodyBuild  *build,
      gdouble              mass,
      gdouble              female,
      GError             **error)
{
	g_autoptr(LrgPhysicsAsset) asset = NULL;
	const LrgRigBone          *bones;
	gboolean                   has[8][2];
	guint                      feet = 0;
	gfloat                     thin = 0.025f;
	guint                      n;
	guint                      i;
	guint                      k;

	asset = lrg_physics_asset_new ();
	bones = _lrg_rig_get_bones (rig, &n);
	memset (has, 0, sizeof has);
	/* what is too thin for a part of its own, fingers and toes; less for a child */
	for (i = 0; i < n; i++)
		if (bones[i].parent < 0 && bones[i].at[1] > 0.0f)
			thin = MIN (thin, 0.025f * bones[i].at[1] / 0.90f);
	for (i = 0; i < n; i++)
	{
		const LrgRigBone              *bone = &bones[i];
		g_autoptr(LrgPhysicsAssetPart) part = NULL;
		LrgBodySegment                 segment;
		gfloat                         way[3];
		gfloat                         length;
		gint                           side;

		if (bone->radius < thin || bone->twist_of >= 0 || bone->follows >= 0 || !lrg_body_segment_from_bone (bone->name, &segment)
		    || strstr (bone->name, "clavicle") != NULL)
			continue;
		side = g_str_has_suffix (bone->name, ".R");
		if (segment != LRG_BODY_SEGMENT_TRUNK && segment != LRG_BODY_SEGMENT_HEAD)
		{
			if (has[segment][side])
				continue;
			has[segment][side] = TRUE;
		}
		v3_sub (bone->to, bone->at, way);
		/* a forearm goes on to the hand, where a bone that twists has its other half */
		for (k = 0; segment == LRG_BODY_SEGMENT_FOREARM && k < n; k++)
		{
			LrgBodySegment next;

			if (bones[k].parent == (gint) i && bones[k].twist_of < 0 && lrg_body_segment_from_bone (bones[k].name, &next) && next == LRG_BODY_SEGMENT_HAND)
				v3_sub (bones[k].at, bone->at, way);
		}
		/* and a head to its crown */
		if (segment == LRG_BODY_SEGMENT_HEAD && strstr (bone->name, "eck") == NULL)
			v3_add (way, way, 0.6f * bone->radius / MAX (v3_length (way), 0.01f), way);
		length = v3_length (way);
		if (length < 0.01f)
			continue;
		part = lrg_physics_asset_part_new (bone->name);
		for (k = 0; k < 3; k++)
			part->offset[k] = 0.5f * way[k];
		if (segment == LRG_BODY_SEGMENT_TRUNK)
		{
			part->shape = LRG_PHYSICS_ASSET_SHAPE_BOX;
			part->half_extents[0] = 0.75f * bone->radius;
			part->half_extents[1] = 0.48f * length;
			part->half_extents[2] = 1.15f * bone->radius;
		}
		else if (segment == LRG_BODY_SEGMENT_FOOT)
		{
			/* a sole from the heel to the tips of the toes: 0.152 of the height long, of
			 * which a quarter lies behind the ankle, and 0.055 of it wide (Drillis and
			 * Contini 1966, as Winter has them: from memory, a guess) */
			const gfloat tall = bone->at[1] / 0.0483f;
			const gfloat sole = 0.150f * tall;

			part->shape = LRG_PHYSICS_ASSET_SHAPE_BOX;
			part->half_extents[0] = 0.5f * sole;
			part->half_extents[1] = 0.5f * MAX (0.7f * bone->at[1], 0.02f);
			part->half_extents[2] = 0.0265f * tall;
			part->offset[0] = 0.25f * sole;
			part->offset[1] = part->half_extents[1] - bone->at[1];
			part->offset[2] = 0.3f * way[2];
			feet++;
		}
		else
		{
			part->shape = LRG_PHYSICS_ASSET_SHAPE_CAPSULE;
			part->radius = MIN (0.85f * bone->radius, 0.5f * length);
			part->half_height = MAX (0.5f * length - 0.5f * part->radius, 0.005f);
			from_axis (1, way, part->rotation);
		}
		part->joint = LRG_JOINT_SWING_TWIST;
		/* legs and feet turn about the line from side to side, the elbow about one across
		 * the arm, all else about itself */
		if (segment == LRG_BODY_SEGMENT_THIGH || segment == LRG_BODY_SEGMENT_SHANK || segment == LRG_BODY_SEGMENT_FOOT)
		{
			const gfloat across[3] = { 0.0f, 0.0f, 1.0f };

			from_axis (0, across, part->joint_rotation);
		}
		else if (segment == LRG_BODY_SEGMENT_FOREARM)
		{
			const gfloat across[3] = { 0.0f, way[2], -way[1] };

			from_axis (0, across, part->joint_rotation);
		}
		else
			from_axis (0, way, part->joint_rotation);
		part->twist_min = joints[segment].twist[0];
		part->twist_max = joints[segment].twist[1];
		part->swing_y = joints[segment].swing[0];
		part->swing_z = joints[segment].swing[1];
		part->friction = joints[segment].friction;
		if (lrg_physics_asset_add_part (asset, part, error) < 0)
			return NULL;
	}
	if (feet < 2 || !has[LRG_BODY_SEGMENT_THIGH][0] || !has[LRG_BODY_SEGMENT_THIGH][1] || !has[LRG_BODY_SEGMENT_SHANK][0] || !has[LRG_BODY_SEGMENT_SHANK][1]
	    || !(build != NULL ? lrg_physics_asset_set_person_build (asset, build) : lrg_physics_asset_set_person_mass (asset, mass, female)))
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_SKELETON, "\"%s\" has not the bones of a person with two legs", lrg_rig_get_name (rig));
		return NULL;
	}
	return g_steal_pointer (&asset);
}

LrgPhysicsAsset *
lrg_physics_asset_new_for_person (LrgRig   *rig,
                                  gdouble   mass,
                                  gdouble   female,
                                  GError  **error)
{
	g_return_val_if_fail (LRG_IS_RIG (rig), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return make (rig, NULL, mass, female, error);
}

LrgPhysicsAsset *
lrg_physics_asset_new_for_build (LrgRig              *rig,
                                 const LrgBodyBuild  *build,
                                 GError             **error)
{
	g_return_val_if_fail (LRG_IS_RIG (rig), NULL);
	g_return_val_if_fail (build != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return make (rig, build, build->mass, build->female, error);
}
