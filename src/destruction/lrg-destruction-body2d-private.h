/* lrg-destruction-body2d-private.h - The 2D destructibles' piece bodies
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The falling pieces of the 2D destructibles (terrain islands, debris
 * tiles, sprite shards) are transient bodies: their LrgPhysicsWorld's
 * state leaves them out, and their owner saves and recreates them, so a
 * rollback restores them whichever of the two loads first. These write
 * and read one body's motion: position, rotation, velocity and spin,
 * plus the mass, friction and restitution a recreated body needs.
 */

#pragma once

#include <math.h>
#include "../physics/lrg-rigid-body.h"
#include "../replay/lrg-state-buffer.h"

#define LRG_BODY2D_FLOATS (9)

static inline void
lrg_body2d_write (LrgStateBuffer *buf,
                  LrgRigidBody   *body)
{
	gfloat x = 0.0f;
	gfloat y = 0.0f;
	gfloat vx = 0.0f;
	gfloat vy = 0.0f;

	if (body != NULL)
	{
		lrg_rigid_body_get_position (body, &x, &y);
		lrg_rigid_body_get_velocity (body, &vx, &vy);
	}
	lrg_state_buffer_write_float (buf, x);
	lrg_state_buffer_write_float (buf, y);
	lrg_state_buffer_write_float (buf, body != NULL ? lrg_rigid_body_get_rotation (body) : 0.0f);
	lrg_state_buffer_write_float (buf, vx);
	lrg_state_buffer_write_float (buf, vy);
	lrg_state_buffer_write_float (buf, body != NULL ? lrg_rigid_body_get_angular_velocity (body) : 0.0f);
	lrg_state_buffer_write_float (buf, body != NULL ? lrg_rigid_body_get_mass (body) : 0.0f);
	lrg_state_buffer_write_float (buf, body != NULL ? lrg_rigid_body_get_friction (body) : 0.0f);
	lrg_state_buffer_write_float (buf, body != NULL ? lrg_rigid_body_get_restitution (body) : 0.0f);
}

/* lrg_body2d_read:
 * Nine finite floats into @out; FALSE when the buffer is short or a
 * value is not finite. */
static inline gboolean
lrg_body2d_read (LrgStateBuffer *buf,
                 gfloat         *out)
{
	guint k;

	for (k = 0; k < LRG_BODY2D_FLOATS; k++)
	{
		out[k] = lrg_state_buffer_read_float (buf);
		if (!isfinite (out[k]))
			return FALSE;
	}
	return lrg_state_buffer_check (buf, NULL);
}

/* lrg_body2d_apply:
 * The read motion onto a body whose shape is set; it becomes transient. */
static inline void
lrg_body2d_apply (LrgRigidBody *body,
                  const gfloat *f)
{
	lrg_rigid_body_set_transient (body, TRUE);
	if (f[6] > 0.0f)
		lrg_rigid_body_set_mass (body, f[6]);
	lrg_rigid_body_set_friction (body, f[7]);
	lrg_rigid_body_set_restitution (body, f[8]);
	lrg_rigid_body_set_position (body, f[0], f[1]);
	lrg_rigid_body_set_rotation (body, f[2]);
	lrg_rigid_body_set_velocity (body, f[3], f[4]);
	lrg_rigid_body_set_angular_velocity (body, f[5]);
}
