/* lrg-vehicle-part.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "../core/lrg-math3d.h"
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
 * if it still grips and smooth if it does not; ice is smooth and holds together.  Ground
 * that says that it is firm is not loose, and as rough as asphalt. */
void
_lrg_vehicle_part_judge_ground (const LrgMotorGround *ground,
                                VehicleGround        *out)
{
	const gfloat friction = (gfloat) ground->friction;
	const gfloat firm = CLAMP ((gfloat) ground->firm, 0.0f, 1.0f);

	out->wetness = CLAMP ((gfloat) ground->wetness, 0.0f, 1.0f);
	out->looseness = (1.0f - firm) * sound_ease ((0.85f - 0.3f * out->wetness - friction) / 0.25f) * sound_ease ((friction - 0.05f) / 0.2f);
	out->roughness = 0.3f * (1.0f - out->looseness) * sound_ease (MAX (friction / 0.5f, firm))
	                 + 0.9f * out->looseness * sound_ease ((friction - 0.3f) / 0.3f);
}

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	const gfloat size = sqrtf (MAX (powf (a[1] * b[2] - a[2] * b[1], 2.0f) + powf (a[2] * b[0] - a[0] * b[2], 2.0f) + powf (a[0] * b[1] - a[1] * b[0], 2.0f), 1e-12f));

	out[0] = (a[1] * b[2] - a[2] * b[1]) / size;
	out[1] = (a[2] * b[0] - a[0] * b[2]) / size;
	out[2] = (a[0] * b[1] - a[1] * b[0]) / size;
}

gboolean
_lrg_vehicle_part_get_foot (LrgMotorVehicle           *vehicle,
                            const LrgMotorVehicleSpec *spec,
                            guint                      axle,
                            guint                      side,
                            VehicleFoot               *out)
{
	static const gfloat right[3] = { 0.0f, 0.0f, 1.0f };
	LrgMotorWheel       is;
	LrgMotorGround      on;
	gdouble             width, length;
	gfloat              axis[3];
	guint               k;

	if (!lrg_motor_vehicle_get_wheel (vehicle, axle, side, &is) || !is.on_ground || !(is.load > 0.0) ||
	    !lrg_motor_vehicle_get_ground (vehicle, axle, side, &on))
		return FALSE;
	for (k = 0; k < 3; k++)
		if (!isfinite (is.contact[k]) || !isfinite (is.normal[k]))
			return FALSE;
	memcpy (out->at, is.contact, sizeof out->at);
	memcpy (out->normal, is.normal, sizeof out->normal);
	lrg_math3d_quat_rotate_vector (is.orientation, right, axis);
	cross (out->normal, axis, out->ahead);
	cross (out->ahead, out->normal, out->aside);
	out->twin = (gfloat) spec->axles[axle].twin;
	out->load = (gfloat) is.load * (out->twin > 0.0f ? 0.5f : 1.0f);
	out->nominal = (gfloat) MAX (spec->axles[axle].tire.nominal_load, 1.0);
	out->slide = (gfloat) is.slide_speed;
	out->body = is.ground_body;
	lrg_tire_get_footprint (lrg_motor_vehicle_get_tire (vehicle, axle, side), (gdouble) out->load, &length, &width, NULL);
	out->width = (gfloat) width;
	out->length = (gfloat) length;
	_lrg_vehicle_part_judge_ground (&on, &out->ground);
	return TRUE;
}

guint32
_lrg_vehicle_part_get_seed (LrgEntity3D *vehicle,
                            guint        own)
{
	const gchar *name = vehicle != NULL ? lrg_entity3d_get_name (vehicle) : NULL;

	return (guint32) (g_str_hash (name != NULL ? name : "") ^ (own * 2654435761u));
}
