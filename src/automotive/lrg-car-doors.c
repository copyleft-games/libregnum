/* lrg-car-doors.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-car-doors-private.h"
#include "lrg-motor-vehicle.h"
#include "../core/lrg-math3d.h"

/* s from shut to open; a guess */
#define TAKES 0.9
/* m beside the middle: a rear door whose hinge is there opens to the side */
#define ASIDE 0.3f

typedef struct
{
	const gchar *name;
	gfloat       axis[3];
	gfloat       wide;       /* radians when it is open */
} Kind;

static const Kind kinds[LRG_CAR_DOOR_LAST] = {
	{ "door-left", { 0.0f, 1.0f, 0.0f }, -1.15f },
	{ "door-right", { 0.0f, 1.0f, 0.0f }, 1.15f },
	{ "door-rear-left", { 0.0f, 1.0f, 0.0f }, -1.15f },
	{ "door-rear-right", { 0.0f, 1.0f, 0.0f }, 1.15f },
	{ "bonnet", { 0.0f, 0.0f, 1.0f }, 0.95f },
	{ "boot", { 0.0f, 0.0f, 1.0f }, -1.2f }
};

const gchar *
_lrg_car_door_get_name (guint door)
{
	return door < LRG_CAR_DOOR_LAST ? kinds[door].name : NULL;
}

guint
_lrg_car_door_find (const gchar *name)
{
	guint i;

	for (i = 0; i < LRG_CAR_DOOR_LAST && strcmp (kinds[i].name, name) != 0; i++)
		;
	return i;
}

gboolean
_lrg_car_doors_are_any (const LrgCarDoors *self)
{
	guint i;

	for (i = 0; i < LRG_CAR_DOOR_LAST; i++)
		if (self->wants[i] > 0.0 || self->is[i] > 0.0)
			return TRUE;
	return FALSE;
}

void
_lrg_car_doors_step (LrgCarDoors *self,
                     gdouble      seconds)
{
	guint i;

	for (i = 0; i < LRG_CAR_DOOR_LAST; i++)
		if (self->is[i] < self->wants[i])
			self->is[i] = MIN (self->is[i] + seconds / TAKES, self->wants[i]);
		else if (self->is[i] > self->wants[i])
			self->is[i] = MAX (self->is[i] - seconds / TAKES, self->wants[i]);
}

void
_lrg_car_doors_find (LrgCarDoors *self,
                     LrgEntity3D *car)
{
	guint i;

	for (i = 0; i < LRG_CAR_DOOR_LAST; i++)
	{
		g_set_weak_pointer (&self->parts[i], lrg_entity3d_find_child (car, kinds[i].name, TRUE));
		if (self->parts[i] != NULL)
			lrg_entity3d_get_rotation (self->parts[i], self->rest[i]);
		self->moved[i] = FALSE;
	}
}

void
_lrg_car_doors_drop (LrgCarDoors *self)
{
	guint i;

	for (i = 0; i < LRG_CAR_DOOR_LAST; i++)
	{
		if (self->parts[i] != NULL && self->moved[i])
			lrg_entity3d_set_rotation (self->parts[i], self->rest[i]);
		self->moved[i] = FALSE;
		g_clear_weak_pointer (&self->parts[i]);
	}
}

void
_lrg_car_doors_put (LrgCarDoors *self)
{
	guint i;

	for (i = 0; i < LRG_CAR_DOOR_LAST; i++)
	{
		gfloat turn[4], turned[4], at[3], axis[3], wide = kinds[i].wide;

		if (self->parts[i] == NULL || (!self->moved[i] && !(self->is[i] > 0.0)))
			continue;
		memcpy (axis, kinds[i].axis, sizeof axis);
		if (i == LRG_CAR_DOOR_BOOT)
		{
			lrg_entity3d_get_position (self->parts[i], at);
			if (fabsf (at[2]) > ASIDE)
			{
				axis[1] = 1.0f;
				axis[2] = 0.0f;
				wide = at[2] > 0.0f ? 1.5f : -1.5f;
			}
		}
		/* it starts and stops gently */
		lrg_math3d_quat_from_axis_angle (axis, wide * (gfloat) (self->is[i] * self->is[i] * (3.0 - 2.0 * self->is[i])), turn);
		lrg_math3d_quat_multiply (self->rest[i], turn, turned);
		lrg_entity3d_set_rotation (self->parts[i], turned);
		self->moved[i] = self->is[i] > 0.0;
	}
}

void
_lrg_car_doors_save (const LrgCarDoors *self,
                     LrgStateBuffer    *buffer)
{
	guint i;

	for (i = 0; i < LRG_CAR_DOOR_LAST; i++)
	{
		lrg_state_buffer_write_double (buffer, self->wants[i]);
		lrg_state_buffer_write_double (buffer, self->is[i]);
	}
}

gboolean
_lrg_car_doors_load (LrgCarDoors     *self,
                     LrgStateBuffer  *buffer,
                     GError         **error)
{
	gdouble  wants[LRG_CAR_DOOR_LAST], is[LRG_CAR_DOOR_LAST];
	gboolean good = TRUE;
	guint    i;

	for (i = 0; i < LRG_CAR_DOOR_LAST; i++)
	{
		wants[i] = lrg_state_buffer_read_double (buffer);
		is[i] = lrg_state_buffer_read_double (buffer);
		good = good && wants[i] >= 0.0 && wants[i] <= 1.0 && is[i] >= 0.0 && is[i] <= 1.0;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "Doors cannot be as far open as that");
		return FALSE;
	}
	memcpy (self->wants, wants, sizeof wants);
	memcpy (self->is, is, sizeof is);
	return TRUE;
}
