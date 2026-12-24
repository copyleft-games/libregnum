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
 *
 * Box blocks (0.31) stop the ray only where their boxes are: in such a
 * cell the ray is clipped to the cell (from the distance it entered to
 * the one it leaves) and tested against each turned box with the slab
 * method; a miss walks on.
 */

#include "config.h"

#include <math.h>

#include "lrg-voxel-raycast.h"
#include "lrg-voxel-private.h"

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

/* ray_boxes:
 * Tests the ray (@o + t @d) inside cell @cell, between @t_in and @t_out,
 * against the boxes of the box block @id there (render boxes, or the
 * collision boxes for @collision), turned by the cell's facing. On a hit
 * sets *out_t to the nearest entry distance (clamped to @t_in) and
 * *out_face to the box face entered (%LRG_VOXEL_FACE_NONE when the ray
 * is inside the box at @t_in). */
static gboolean
ray_boxes (LrgVoxelSource           *source,
           const LrgVoxelBlockEntry *entries,
           guint                     n_entries,
           const LrgVoxelBlockEntry *e,
           gboolean                  collision,
           const gint               *cell,
           const gdouble            *o,
           const gdouble            *d,
           gdouble                   t_in,
           gdouble                   t_out,
           gdouble                  *out_t,
           LrgVoxelFace             *out_face)
{
	LrgVoxelBox  bx[LRG_VOXEL_BOX_MAX];
	guint        facing = 0;
	guint        n;
	guint        k;
	gboolean     found = FALSE;
	gdouble      best = G_MAXDOUBLE;
	LrgVoxelFace best_face = LRG_VOXEL_FACE_NONE;

	/* only a world has block states, and so facings */
	if (e->facing && LRG_IS_VOXEL_WORLD (source))
		facing = lrg_voxel_block_entry_facing (e, lrg_voxel_world_get_state (LRG_VOXEL_WORLD (source),
		                                                                     cell[0], cell[1], cell[2]));
	if (e->connects != 0 && e->n_boxes > 0 && !collision)
	{
		/* 0.34: a pipe is hit wherever it is drawn, its arms too */
		guint16 near[6];
		gint    f;

		for (f = 0; f < 6; f++)
		{
			gint nn[3];

			lrg_voxel_face_get_normal ((LrgVoxelFace) f, &nn[0], &nn[1], &nn[2]);
			near[f] = lrg_voxel_source_get_voxel (source, cell[0] + nn[0], cell[1] + nn[1], cell[2] + nn[2]);
		}
		n = lrg_voxel_block_entry_connected_boxes (entries, n_entries, e, near, bx);
	}
	else
		n = lrg_voxel_block_entry_boxes (e, facing, collision, bx);
	for (k = 0; k < n; k++)
	{
		gdouble      lo = t_in;
		gdouble      hi = t_out;
		LrgVoxelFace face = LRG_VOXEL_FACE_NONE;
		gboolean     miss = FALSE;
		gint         a;

		for (a = 0; a < 3 && !miss; a++)
		{
			gdouble bmin = (gdouble) cell[a] + (gdouble) bx[k].min[a];
			gdouble bmax = (gdouble) cell[a] + (gdouble) bx[k].max[a];
			gdouble t0;
			gdouble t1;
			LrgVoxelFace enter;

			if (d[a] == 0.0)
			{
				/* parallel to this slab: inside it or never */
				miss = o[a] < bmin || o[a] >= bmax;
				continue;
			}
			if (d[a] > 0.0)
			{
				t0 = (bmin - o[a]) / d[a];
				t1 = (bmax - o[a]) / d[a];
				enter = (LrgVoxelFace) (a * 2 + 1);   /* the -a face */
			}
			else
			{
				t0 = (bmax - o[a]) / d[a];
				t1 = (bmin - o[a]) / d[a];
				enter = (LrgVoxelFace) (a * 2);       /* the +a face */
			}
			/* entering at the clip start counts too: a box face lying on
			 * the cell's boundary is entered where the cell is */
			if (t0 >= lo)
			{
				lo = t0;
				face = enter;
			}
			if (t1 < hi)
				hi = t1;
			miss = lo > hi;
		}
		if (miss || lo >= best)
			continue;
		best = lo;
		best_face = face;
		found = TRUE;
	}
	if (found)
	{
		*out_t = best;
		*out_face = best_face;
	}
	return found;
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
		if (stops (registry, filter, id) && registry != NULL &&
		    lrg_voxel_block_registry_get_shape (registry, id) == LRG_VOXEL_SHAPE_BOXES)
		{
			/* 0.31: a box block stops the ray only where its boxes are;
			 * the collidable filter asks for what collides */
			const LrgVoxelBlockEntry *entries;
			guint        n_entries;
			gdouble      t_out = MIN (t_max[0], MIN (t_max[1], t_max[2]));
			gdouble      th;
			LrgVoxelFace fh;

			entries = lrg_voxel_block_registry_peek_entries (registry, &n_entries);
			if (id < n_entries &&
			    ray_boxes (source, entries, n_entries, &entries[id], filter == LRG_VOXEL_RAY_COLLIDABLE, cell, o, d, t,
			               MIN (t_out, max_distance), &th, &fh))
			{
				gint n[3];

				lrg_voxel_face_get_normal (fh, &n[0], &n[1], &n[2]);
				out_hit->x = cell[0];
				out_hit->y = cell[1];
				out_hit->z = cell[2];
				/* the cell the hit face looks into (where a block placed
				 * against it goes); the cell itself when the ray began
				 * inside the box */
				out_hit->prev_x = cell[0] + n[0];
				out_hit->prev_y = cell[1] + n[1];
				out_hit->prev_z = cell[2] + n[2];
				out_hit->face = fh;
				out_hit->distance = th;
				out_hit->point[0] = o[0] + d[0] * th;
				out_hit->point[1] = o[1] + d[1] * th;
				out_hit->point[2] = o[2] + d[2] * th;
				out_hit->id = id;
				return TRUE;
			}
		}
		else if (stops (registry, filter, id))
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
