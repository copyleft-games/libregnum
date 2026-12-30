/* lrg-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "lrg-look-private.h"
#include "../core/lrg-math3d.h"

void
_lrg_entity3d_look (LrgEntity3D  *entity,
                    const gfloat *to)
{
	const gfloat right[3] = { 0.0f, 0.0f, 1.0f };
	gfloat       at[3], q[4], x[3], y[3], z[3], size, along;
	guint        k;

	lrg_entity3d_get_world_position (entity, at);
	for (k = 0; k < 3u; k++)
		x[k] = to[k] - at[k];
	size = sqrtf (x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
	if (!(size > 1e-5f))
		return;
	lrg_entity3d_get_world_rotation (entity, q);
	lrg_math3d_quat_rotate_vector (q, right, z);
	for (k = 0; k < 3u; k++)
		x[k] /= size;
	along = x[0] * z[0] + x[1] * z[1] + x[2] * z[2];
	for (k = 0; k < 3u; k++)
		z[k] -= along * x[k];
	size = sqrtf (z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
	if (size < 1e-3f)
		return;
	for (k = 0; k < 3u; k++)
		z[k] /= size;
	y[0] = z[1] * x[2] - z[2] * x[1];
	y[1] = z[2] * x[0] - z[0] * x[2];
	y[2] = z[0] * x[1] - z[1] * x[0];
	/* the turn with those three as its axes, from its largest part */
	{
		const gfloat parts[4] = { 1.0f + x[0] - y[1] - z[2], 1.0f - x[0] + y[1] - z[2], 1.0f - x[0] - y[1] + z[2], 1.0f + x[0] + y[1] + z[2] };
		const gfloat sums[4][4] = {
			{ parts[0], y[0] + x[1], z[0] + x[2], y[2] - z[1] },
			{ y[0] + x[1], parts[1], z[1] + y[2], z[0] - x[2] },
			{ z[0] + x[2], z[1] + y[2], parts[2], x[1] - y[0] },
			{ y[2] - z[1], z[0] - x[2], x[1] - y[0], parts[3] }
		};
		guint best = 0;

		for (k = 1; k < 4u; k++)
			if (parts[k] > parts[best])
				best = k;
		size = 0.5f / sqrtf (parts[best]);
		for (k = 0; k < 4u; k++)
			q[k] = sums[best][k] * size;
	}
	lrg_entity3d_set_world_rotation (entity, q);
}
