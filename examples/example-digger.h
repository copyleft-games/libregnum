/* example-digger.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Works the levers of data/vehicles/excavator so that the teeth of its bucket go where one
 * wants them.  Shared by the example and by tests/test-machines-work.c.
 */

#pragma once

#include <libregnum.h>
#include <math.h>
#include <string.h>

typedef struct
{
	LrgEntity3D  *parts[4];        /* upper, boom, stick, bucket */
	LrgComponent *levers[4];       /* boom right and left, stick, bucket */
	LrgComponent *swing;
	gfloat        pins[4][2];      /* of the boom on the upper, then from pin to pin, last to the teeth */
	gfloat        turned;          /* rad of the upper on the undercarriage */
} Digger;

static inline LrgEntity3D *
digger_find (LrgEntity3D *root,
             const gchar *name)
{
	LrgEntity3D *found = lrg_entity3d_find_child (root, name, TRUE);

	if (found == NULL)
		g_error ("the excavator has no %s", name);
	return found;
}

/* Call it before the first step: the machine stands as it was modelled. */
static inline void
digger_init (Digger      *self,
             LrgEntity3D *root)
{
	static const gchar *const names[] = { "upper", "boom", "stick", "bucket" };
	static const gchar *const barrels[] = { "boom-cylinder-right-barrel", "boom-cylinder-left-barrel", "stick-cylinder-barrel", "bucket-cylinder-barrel" };
	gfloat at[5][3], here[3];
	guint  i;

	memset (self, 0, sizeof *self);
	for (i = 0; i < 4u; i++)
	{
		self->parts[i] = digger_find (root, names[i]);
		self->levers[i] = lrg_entity3d_get_component (digger_find (root, barrels[i]), LRG_TYPE_CYLINDER_COMPONENT);
		lrg_entity3d_get_world_position (self->parts[i], at[i]);
	}
	self->swing = lrg_entity3d_get_component (self->parts[0], LRG_TYPE_JOINT_COMPONENT);
	lrg_entity3d_get_world_position (digger_find (root, "bucket-tool"), at[4]);
	for (i = 0; i < 4u; i++)
	{
		gfloat to[3];

		lrg_entity3d_inverse_transform_point (self->parts[0], at[i], here);
		lrg_entity3d_inverse_transform_point (self->parts[0], at[i + 1u], to);
		self->pins[i][0] = i == 0 ? to[0] : to[0] - here[0];
		self->pins[i][1] = i == 0 ? to[1] : to[1] - here[1];
	}
}

/* rad of a part about the pin it hangs on */
static inline gfloat
digger_angle (Digger *self,
              guint   part)
{
	gfloat q[4];

	lrg_entity3d_get_rotation (self->parts[part], q);
	return remainderf (2.0f * (part == 0 ? atan2f (q[1], q[3]) : atan2f (q[2], q[3])), 2.0f * (gfloat) G_PI);
}

/* One step of the levers: the teeth to @x ahead of the swing and @y above the tracks, the
 * bucket turned by @tilt (0: as modelled, less: curled in), the upper by @swing.  @y counts
 * from the ground the machine was modelled on.  Returns how far the teeth are away (m), or
 * -1 when they cannot get there. */
static inline gfloat
digger_reach (Digger *self,
              gfloat  x,
              gfloat  y,
              gfloat  tilt,
              gfloat  swing)
{
	const gfloat high = 1.04f;      /* of the upper's origin */
	const gfloat ways[2] = { hypotf (self->pins[1][0], self->pins[1][1]), hypotf (self->pins[2][0], self->pins[2][1]) };
	const gfloat stands[2] = { atan2f (self->pins[1][1], self->pins[1][0]), atan2f (self->pins[2][1], self->pins[2][0]) };
	const gfloat c = cosf (tilt), s = sinf (tilt);
	const gfloat px = x - (c * self->pins[3][0] - s * self->pins[3][1]) - self->pins[0][0];
	const gfloat py = y - high - (s * self->pins[3][0] + c * self->pins[3][1]) - self->pins[0][1];
	const gfloat far = hypotf (px, py);
	const gfloat can = CLAMP (far, fabsf (ways[0] - ways[1]) + 0.05f, ways[0] + ways[1] - 0.02f);
	const gfloat opens = acosf (CLAMP ((ways[0] * ways[0] + can * can - ways[1] * ways[1]) / (2.0f * ways[0] * can), -1.0f, 1.0f));
	const gfloat boom_way = atan2f (py, px) + opens;
	const gfloat stick_way = atan2f (can * sinf (atan2f (py, px)) - ways[0] * sinf (boom_way), can * cosf (atan2f (py, px)) - ways[0] * cosf (boom_way));
	const gfloat boom = remainderf (boom_way - stands[0], 2.0f * (gfloat) G_PI);
	const gfloat stick = remainderf (stick_way - stands[1] - boom, 2.0f * (gfloat) G_PI);
	const gfloat bucket = remainderf (tilt - boom - stick, 2.0f * (gfloat) G_PI);
	const gfloat off[3] = { boom - digger_angle (self, 1), stick - digger_angle (self, 2), bucket - digger_angle (self, 3) };
	const gfloat round = remainderf (swing - digger_angle (self, 0), 2.0f * (gfloat) G_PI);

	/* rods that come out lift the boom, and curl stick and bucket in */
	g_object_set (self->levers[0], "lever", CLAMP (5.0f * off[0], -1.0f, 1.0f), NULL);
	g_object_set (self->levers[1], "lever", CLAMP (5.0f * off[0], -1.0f, 1.0f), NULL);
	g_object_set (self->levers[2], "lever", CLAMP (-5.0f * off[1], -1.0f, 1.0f), NULL);
	g_object_set (self->levers[3], "lever", CLAMP (-4.0f * off[2], -1.0f, 1.0f), NULL);
	g_object_set (self->swing, "motor-velocity", CLAMP (3.0f * round, -0.9f, 0.9f), NULL);
	if (fabsf (can - far) > 1e-3f)
		return -1.0f;
	return fabsf (off[0]) * ways[0] + fabsf (off[1]) * ways[1] + fabsf (off[2]) * 1.5f + fabsf (round) * x;
}
