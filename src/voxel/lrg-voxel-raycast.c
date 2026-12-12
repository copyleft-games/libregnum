/* lrg-voxel-raycast.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Amanatides & Woo grid traversal. t_max[a] is the ray distance at
 * which the next boundary on axis a is crossed, t_delta[a] the distance
 * between two boundaries; each step crosses the nearest boundary, so
 * every cell the ray touches is visited exactly once, in order.
 */

#include "config.h"

#include <math.h>

#include "lrg-voxel-raycast.h"

G_DEFINE_BOXED_TYPE (LrgVoxelRayHit, lrg_voxel_ray_hit, lrg_voxel_ray_hit_copy,
                     lrg_voxel_ray_hit_free)

GType
lrg_voxel_ray_filter_get_type (void)
{
	static gsize once = 0;

	if (g_once_init_enter (&once))
	{
		static const GEnumValue values[] = {
			{ LRG_VOXEL_RAY_ANY, "LRG_VOXEL_RAY_ANY", "any" },
			{ LRG_VOXEL_RAY_VISIBLE, "LRG_VOXEL_RAY_VISIBLE", "visible" },
			{ LRG_VOXEL_RAY_COLLIDABLE, "LRG_VOXEL_RAY_COLLIDABLE", "collidable" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static (g_intern_static_string ("LrgVoxelRayFilter"), values);

		g_once_init_leave (&once, type);
	}
	return (GType) once;
}

LrgVoxelRayHit *
lrg_voxel_ray_hit_copy (const LrgVoxelRayHit *hit)
{
	g_return_val_if_fail (hit != NULL, NULL);

	return g_memdup2 (hit, sizeof (*hit));
}

void
lrg_voxel_ray_hit_free (LrgVoxelRayHit *hit)
{
	g_free (hit);
}

/* stops:
 * Whether voxel @id stops a ray under @filter. */
static gboolean
stops (LrgVoxelBlockRegistry *registry,
       LrgVoxelRayFilter      filter,
       guint16                id)
{
	if (id == LRG_VOXEL_AIR)
		return FALSE;
	if (registry == NULL || filter == LRG_VOXEL_RAY_ANY)
		return TRUE;
	if (filter == LRG_VOXEL_RAY_COLLIDABLE)
		return lrg_voxel_block_registry_is_collidable (registry, id);
	return lrg_voxel_block_registry_get_render_mode (registry, id) != LRG_VOXEL_RENDER_INVISIBLE;
}

gboolean
lrg_voxel_raycast (LrgVoxelSource        *source,
                   LrgVoxelBlockRegistry *registry,
                   LrgVoxelRayFilter      filter,
                   gdouble                ox,
                   gdouble                oy,
                   gdouble                oz,
                   gdouble                dx,
                   gdouble                dy,
                   gdouble                dz,
                   gdouble                max_distance,
                   LrgVoxelRayHit        *out_hit)
{
	gdouble len;
	gdouble o[3];
	gdouble d[3];
	gint    cell[3];
	gint    step[3];
	gdouble t_max[3];
	gdouble t_delta[3];
	gint    prev[3];
	gdouble t;
	LrgVoxelFace face;
	guint64 steps;
	guint64 max_steps;
	gint    a;
	guint16 id;

	g_return_val_if_fail (LRG_IS_VOXEL_SOURCE (source), FALSE);
	g_return_val_if_fail (out_hit != NULL, FALSE);

	len = sqrt (dx * dx + dy * dy + dz * dz);
	if (!(len > 0.0) || !isfinite (len) || !isfinite (ox) || !isfinite (oy) || !isfinite (oz) ||
	    !(max_distance >= 0.0))
		return FALSE;
	if (!isfinite (max_distance))
		max_distance = 1e7;

	o[0] = ox; o[1] = oy; o[2] = oz;
	d[0] = dx / len; d[1] = dy / len; d[2] = dz / len;

	/* starting cell, step direction and boundary distances per axis */
	for (a = 0; a < 3; a++)
	{
		cell[a] = (gint) floor (o[a]);
		if (d[a] > 0.0)
		{
			step[a] = 1;
			t_delta[a] = 1.0 / d[a];
			t_max[a] = ((gdouble) cell[a] + 1.0 - o[a]) / d[a];
		}
		else if (d[a] < 0.0)
		{
			step[a] = -1;
			t_delta[a] = -1.0 / d[a];
			t_max[a] = (o[a] - (gdouble) cell[a]) / -d[a];
		}
		else
		{
			step[a] = 0;
			t_delta[a] = G_MAXDOUBLE;
			t_max[a] = G_MAXDOUBLE;
		}
		prev[a] = cell[a];
	}

	t = 0.0;
	face = LRG_VOXEL_FACE_NONE;
	/* a ray crosses at most this many boundaries before max_distance */
	max_steps = (guint64) (3.0 * (max_distance + 2.0)) + 3;
	for (steps = 0; steps <= max_steps; steps++)
	{
		id = lrg_voxel_source_get_voxel (source, cell[0], cell[1], cell[2]);
		if (stops (registry, filter, id))
		{
			out_hit->x = cell[0];
			out_hit->y = cell[1];
			out_hit->z = cell[2];
			out_hit->prev_x = prev[0];
			out_hit->prev_y = prev[1];
			out_hit->prev_z = prev[2];
			out_hit->face = face;
			out_hit->distance = t;
			out_hit->point[0] = o[0] + d[0] * t;
			out_hit->point[1] = o[1] + d[1] * t;
			out_hit->point[2] = o[2] + d[2] * t;
			out_hit->id = id;
			return TRUE;
		}

		/* cross the nearest boundary (ties: lowest axis first) */
		a = 0;
		if (t_max[1] < t_max[a])
			a = 1;
		if (t_max[2] < t_max[a])
			a = 2;
		t = t_max[a];
		if (t > max_distance)
			return FALSE;
		prev[0] = cell[0];
		prev[1] = cell[1];
		prev[2] = cell[2];
		cell[a] += step[a];
		t_max[a] += t_delta[a];
		/* entering through the face that points back at the ray */
		if (a == 0)
			face = (step[0] > 0) ? LRG_VOXEL_FACE_NEG_X : LRG_VOXEL_FACE_POS_X;
		else if (a == 1)
			face = (step[1] > 0) ? LRG_VOXEL_FACE_NEG_Y : LRG_VOXEL_FACE_POS_Y;
		else
			face = (step[2] > 0) ? LRG_VOXEL_FACE_NEG_Z : LRG_VOXEL_FACE_POS_Z;
	}
	return FALSE;
}

gboolean
lrg_voxel_world_raycast (LrgVoxelWorld     *world,
                         LrgVoxelRayFilter  filter,
                         gdouble            ox,
                         gdouble            oy,
                         gdouble            oz,
                         gdouble            dx,
                         gdouble            dy,
                         gdouble            dz,
                         gdouble            max_distance,
                         LrgVoxelRayHit    *out_hit)
{
	gdouble s;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), FALSE);
	g_return_val_if_fail (out_hit != NULL, FALSE);

	s = (gdouble) lrg_voxel_world_get_voxel_size (world);
	if (!lrg_voxel_raycast (LRG_VOXEL_SOURCE (world), lrg_voxel_world_get_registry (world), filter,
	                        ox / s, oy / s, oz / s, dx, dy, dz, max_distance / s, out_hit))
		return FALSE;
	out_hit->distance *= s;
	out_hit->point[0] *= s;
	out_hit->point[1] *= s;
	out_hit->point[2] *= s;
	return TRUE;
}
