/* lrg-vehicle-part.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "../world3d/lrg-entity3d.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-sound-private.h"

LrgMotorVehicle *
_lrg_vehicle_part_find (LrgComponent  *component,
                        LrgEntity3D  **out_entity)
{
	LrgEntity3D *entity;

	for (entity = lrg_component_get_entity (component); entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *is = lrg_entity3d_get_component (entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);

		if (is == NULL)
			continue;
		if (out_entity != NULL)
			*out_entity = entity;
		if (!lrg_component_get_enabled (is) || !lrg_entity3d_is_active_in_hierarchy (entity))
			return NULL;
		return lrg_motor_vehicle_component_get_vehicle (LRG_MOTOR_VEHICLE_COMPONENT (is));
	}
	return NULL;
}

/* A guess for the friction that component.org names: asphalt 1, in the rain 0.7, gravel
 * 0.6, packed snow 0.3, ice 0.1.  What grips less than its water explains is loose; coarse
 * if it still grips and smooth if it does not; ice is smooth and holds together. */
void
_lrg_vehicle_part_judge_ground (const LrgMotorGround *ground,
                                VehicleGround        *out)
{
	const gfloat friction = (gfloat) ground->friction;

	out->wetness = CLAMP ((gfloat) ground->wetness, 0.0f, 1.0f);
	out->looseness = sound_ease ((0.85f - 0.3f * out->wetness - friction) / 0.25f) * sound_ease ((friction - 0.05f) / 0.2f);
	out->roughness = 0.3f * (1.0f - out->looseness) * sound_ease (friction / 0.5f)
	                 + 0.9f * out->looseness * sound_ease ((friction - 0.3f) / 0.3f);
}

guint32
_lrg_vehicle_part_get_seed (LrgEntity3D *vehicle,
                            guint        own)
{
	const gchar *name = vehicle != NULL ? lrg_entity3d_get_name (vehicle) : NULL;

	return (guint32) (g_str_hash (name != NULL ? name : "") ^ (own * 2654435761u));
}
