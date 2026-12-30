/* lrg-body-state.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A body exactly as the physics have it.
 */

#include "config.h"

#include <math.h>

#include "lrg-body-state-private.h"
#include "lrg-dynamics-private.h"

gboolean
_lrg_body_state_get (LrgDynamicsWorld *physics,
                     guint             body,
                     LrgBodyState     *out)
{
	return physics != NULL && lrg_dyn_get_body_exact_pose (physics, body, out->numbers, out->numbers + 3) &&
	       lrg_dynamics_world_get_linear_velocity (physics, body, out->numbers + 7, NULL) &&
	       lrg_dynamics_world_get_angular_velocity (physics, body, out->numbers + 10, NULL) &&
	       lrg_dyn_get_body_rest (physics, body, &out->quiet, &out->sleeping, &out->frozen);
}

void
_lrg_body_state_put (LrgDynamicsWorld   *physics,
                     guint               body,
                     const LrgBodyState *state)
{
	(void) lrg_dyn_set_body_exact_pose (physics, body, state->numbers, state->numbers + 3);
	(void) lrg_dynamics_world_set_linear_velocity (physics, body, state->numbers + 7, NULL);
	(void) lrg_dynamics_world_set_angular_velocity (physics, body, state->numbers + 10, NULL);
	/* last: setting speeds wakes it */
	(void) lrg_dyn_set_body_rest (physics, body, state->quiet, state->sleeping, state->frozen);
}

gboolean
_lrg_body_state_is_sane (const LrgBodyState *state)
{
	const gfloat *turn = state->numbers + 3;
	const gdouble length = (gdouble) (turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3]);
	guint         k;

	for (k = 0; k < G_N_ELEMENTS (state->numbers); k++)
		if (!isfinite (state->numbers[k]) || fabsf (state->numbers[k]) > 1e9f)
			return FALSE;
	return length > 0.9995 && length < 1.0005;
}

void
_lrg_body_state_write (const LrgBodyState *state,
                       LrgStateBuffer     *buffer)
{
	guint k;

	for (k = 0; k < G_N_ELEMENTS (state->numbers); k++)
		lrg_state_buffer_write_float (buffer, state->numbers[k]);
	lrg_state_buffer_write_uint32 (buffer, state->quiet);
	lrg_state_buffer_write_boolean (buffer, state->sleeping);
	lrg_state_buffer_write_boolean (buffer, state->frozen);
}

void
_lrg_body_state_read (LrgBodyState   *out,
                      LrgStateBuffer *buffer)
{
	guint k;

	for (k = 0; k < G_N_ELEMENTS (out->numbers); k++)
		out->numbers[k] = lrg_state_buffer_read_float (buffer);
	out->quiet = lrg_state_buffer_read_uint32 (buffer);
	out->sleeping = lrg_state_buffer_read_boolean (buffer);
	out->frozen = lrg_state_buffer_read_boolean (buffer);
}
