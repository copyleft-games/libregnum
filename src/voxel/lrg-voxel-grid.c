/* lrg-voxel-grid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Moving voxel grids (0.34): a private LrgVoxelWorld in grid space plus a
 * pose (the pivot's world position and a turn about +Y). Everything the
 * world can do (states, box shapes, meshing, ray casts, the AABB mover)
 * is done there; this file converts between world and grid space.
 *
 * Grid space is in voxels (cell (x, y, z) spans [x, x + 1)); the private
 * world has the grid's voxel size, so "local units" (what the world API
 * takes) are grid space times that size.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-voxel-grid.h"
#include "lrg-voxel-grid-private.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define GRID_MAGIC "LVG1"

struct _LrgVoxelGrid
{
	GObject          parent_instance;

	LrgVoxelWorld   *world;       /* (owned) the cells, grid space */
	guint            size[3];
	gfloat           voxel_size;
	gdouble          pivot[3];    /* grid space (voxels) */
	gdouble          position[3]; /* the pivot's world position */
	gdouble          yaw;         /* radians about +Y */
	guint            serial;      /* bumped on every cell change */
	LrgVoxelGridGpu  gpu;         /* the renderer's meshes */
};

G_DEFINE_FINAL_TYPE (LrgVoxelGrid, lrg_voxel_grid, G_TYPE_OBJECT)

/* ==========================================================================
 * The rotation
 * ========================================================================== */

/* turn:
 * Rotates the horizontal part of @v by @yaw (raylib MatrixRotateY:
 * x' = cos x + sin z, z' = -sin x + cos z). */
static void
turn (gdouble        yaw,
      const gdouble *v,
      gdouble       *out)
{
	gdouble c = cos (yaw);
	gdouble s = sin (yaw);
	gdouble x = v[0];
	gdouble z = v[2];

	out[0] = c * x + s * z;
	out[1] = v[1];
	out[2] = -s * x + c * z;
}

/* to_local_at:
 * A world point in grid space for the pose (@pos, @yaw). */
static void
to_local_at (LrgVoxelGrid  *self,
             const gdouble *pos,
             gdouble        yaw,
             const gdouble *w,
             gdouble       *out)
{
	gdouble d[3];
	gdouble r[3];
	guint   a;

	for (a = 0; a < 3; a++)
		d[a] = w[a] - pos[a];
	turn (-yaw, d, r);
	for (a = 0; a < 3; a++)
		out[a] = r[a] / (gdouble) self->voxel_size + self->pivot[a];
}

/* to_world_at:
 * A grid point in world space for the pose (@pos, @yaw). */
static void
to_world_at (LrgVoxelGrid  *self,
             const gdouble *pos,
             gdouble        yaw,
             const gdouble *l,
             gdouble       *out)
{
	gdouble d[3];
	gdouble r[3];
	guint   a;

	for (a = 0; a < 3; a++)
		d[a] = (l[a] - self->pivot[a]) * (gdouble) self->voxel_size;
	turn (yaw, d, r);
	for (a = 0; a < 3; a++)
		out[a] = pos[a] + r[a];
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

/* on_cells_changed:
 * Any id or state written into the grid: a new serial. */
static void
on_cells_changed (LrgVoxelGrid *self)
{
	self->serial++;
}

static void
lrg_voxel_grid_finalize (GObject *object)
{
	LrgVoxelGrid *self = LRG_VOXEL_GRID (object);

	if (self->world != NULL)
		g_signal_handlers_disconnect_by_data (self->world, self);
	g_clear_object (&self->world);
	g_clear_pointer (&self->gpu.opaque, g_ptr_array_unref);
	g_clear_pointer (&self->gpu.transparent, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_voxel_grid_parent_class)->finalize (object);
}

static void
lrg_voxel_grid_class_init (LrgVoxelGridClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_grid_finalize;
}

static void
lrg_voxel_grid_init (LrgVoxelGrid *self)
{
	self->voxel_size = 1.0f;
}

LrgVoxelGrid *
lrg_voxel_grid_new (LrgVoxelBlockRegistry *registry,
                    guint                  size_x,
                    guint                  size_y,
                    guint                  size_z,
                    gfloat                 voxel_size)
{
	LrgVoxelGrid *self;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry), NULL);
	g_return_val_if_fail (voxel_size > 0.0f, NULL);

	if (size_x == 0 || size_y == 0 || size_z == 0 || size_x > LRG_VOXEL_GRID_MAX_EDGE ||
	    size_y > LRG_VOXEL_GRID_MAX_EDGE || size_z > LRG_VOXEL_GRID_MAX_EDGE)
		return NULL;
	self = g_object_new (LRG_TYPE_VOXEL_GRID, NULL);
	self->world = lrg_voxel_world_new ();
	lrg_voxel_world_set_registry (self->world, registry);
	lrg_voxel_world_set_voxel_size (self->world, voxel_size);
	self->voxel_size = voxel_size;
	self->size[0] = size_x;
	self->size[1] = size_y;
	self->size[2] = size_z;
	self->pivot[0] = (gdouble) size_x * 0.5;
	self->pivot[1] = 0.0;
	self->pivot[2] = (gdouble) size_z * 0.5;
	/* every way a cell changes bumps the serial (batches report at the end) */
	g_signal_connect_swapped (self->world, "voxel-changed", G_CALLBACK (on_cells_changed), self);
	g_signal_connect_swapped (self->world, "voxel-state-changed", G_CALLBACK (on_cells_changed), self);
	g_signal_connect_swapped (self->world, "chunk-changed", G_CALLBACK (on_cells_changed), self);
	return self;
}

LrgVoxelWorld *
lrg_voxel_grid_get_world (LrgVoxelGrid *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), NULL);
	return self->world;
}

void
lrg_voxel_grid_get_size (LrgVoxelGrid *self,
                         guint        *out_x,
                         guint        *out_y,
                         guint        *out_z)
{
	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	if (out_x != NULL)
		*out_x = self->size[0];
	if (out_y != NULL)
		*out_y = self->size[1];
	if (out_z != NULL)
		*out_z = self->size[2];
}

gfloat
lrg_voxel_grid_get_voxel_size (LrgVoxelGrid *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), 1.0f);
	return self->voxel_size;
}

gboolean
lrg_voxel_grid_contains (LrgVoxelGrid *self,
                         gint          x,
                         gint          y,
                         gint          z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), FALSE);
	return x >= 0 && y >= 0 && z >= 0 && (guint) x < self->size[0] && (guint) y < self->size[1] &&
	       (guint) z < self->size[2];
}

gboolean
lrg_voxel_grid_set_voxel (LrgVoxelGrid *self,
                          gint          x,
                          gint          y,
                          gint          z,
                          guint16       id,
                          guint16       state)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), FALSE);

	if (!lrg_voxel_grid_contains (self, x, y, z))
		return FALSE;
	lrg_voxel_world_set_voxel_full (self->world, x, y, z, id, state);
	return TRUE;
}

guint16
lrg_voxel_grid_get_voxel (LrgVoxelGrid *self,
                          gint          x,
                          gint          y,
                          gint          z,
                          guint16      *out_state)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), LRG_VOXEL_AIR);

	if (out_state != NULL)
		*out_state = 0;
	if (!lrg_voxel_grid_contains (self, x, y, z))
		return LRG_VOXEL_AIR;
	if (out_state != NULL)
		*out_state = lrg_voxel_world_get_state (self->world, x, y, z);
	return lrg_voxel_world_get_voxel (self->world, x, y, z);
}

guint
lrg_voxel_grid_get_serial (LrgVoxelGrid *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), 0);
	return self->serial;
}

void
lrg_voxel_grid_set_pivot (LrgVoxelGrid *self,
                          gdouble       x,
                          gdouble       y,
                          gdouble       z)
{
	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	self->pivot[0] = x;
	self->pivot[1] = y;
	self->pivot[2] = z;
}

void
lrg_voxel_grid_get_pivot (LrgVoxelGrid *self,
                          gdouble      *out)
{
	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	g_return_if_fail (out != NULL);
	memcpy (out, self->pivot, sizeof self->pivot);
}

void
lrg_voxel_grid_set_pose (LrgVoxelGrid *self,
                         gdouble       x,
                         gdouble       y,
                         gdouble       z,
                         gdouble       yaw)
{
	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	self->position[0] = x;
	self->position[1] = y;
	self->position[2] = z;
	self->yaw = yaw;
}

void
lrg_voxel_grid_get_pose (LrgVoxelGrid *self,
                         gdouble      *out_position,
                         gdouble      *out_yaw)
{
	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	if (out_position != NULL)
		memcpy (out_position, self->position, sizeof self->position);
	if (out_yaw != NULL)
		*out_yaw = self->yaw;
}

void
lrg_voxel_grid_to_local (LrgVoxelGrid  *self,
                         const gdouble *world_point,
                         gdouble       *out_local)
{
	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	g_return_if_fail (world_point != NULL && out_local != NULL);
	to_local_at (self, self->position, self->yaw, world_point, out_local);
}

void
lrg_voxel_grid_to_world (LrgVoxelGrid  *self,
                         const gdouble *local_point,
                         gdouble       *out_world)
{
	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	g_return_if_fail (local_point != NULL && out_world != NULL);
	to_world_at (self, self->position, self->yaw, local_point, out_world);
}

gboolean
lrg_voxel_grid_contains_point (LrgVoxelGrid  *self,
                               const gdouble *world_point,
                               gdouble        margin)
{
	gdouble l[3];
	guint   a;

	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), FALSE);
	g_return_val_if_fail (world_point != NULL, FALSE);

	to_local_at (self, self->position, self->yaw, world_point, l);
	for (a = 0; a < 3; a++)
		if (l[a] < -margin || l[a] > (gdouble) self->size[a] + margin)
			return FALSE;
	return TRUE;
}

void
lrg_voxel_grid_carry (LrgVoxelGrid  *self,
                      const gdouble *previous_position,
                      gdouble        previous_yaw,
                      gdouble       *point,
                      gdouble       *out_yaw_delta)
{
	gdouble l[3];

	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	g_return_if_fail (previous_position != NULL && point != NULL);

	/* where the point was in the grid, then where that is now */
	to_local_at (self, previous_position, previous_yaw, point, l);
	to_world_at (self, self->position, self->yaw, l, point);
	if (out_yaw_delta != NULL)
		*out_yaw_delta = self->yaw - previous_yaw;
}

/* ==========================================================================
 * Collision and ray casts, through the private world
 * ========================================================================== */

/* local_units:
 * A world point in the private world's units (grid space * voxel size). */
static void
local_units (LrgVoxelGrid  *self,
             const gdouble *w,
             gdouble       *out)
{
	guint a;

	to_local_at (self, self->position, self->yaw, w, out);
	for (a = 0; a < 3; a++)
		out[a] *= (gdouble) self->voxel_size;
}

/* world_from_units:
 * The inverse of local_units(). */
static void
world_from_units (LrgVoxelGrid  *self,
                  const gdouble *u,
                  gdouble       *out)
{
	gdouble l[3];
	guint   a;

	for (a = 0; a < 3; a++)
		l[a] = u[a] / (gdouble) self->voxel_size;
	to_world_at (self, self->position, self->yaw, l, out);
}

void
lrg_voxel_grid_move_aabb_d (LrgVoxelGrid  *self,
                            const gdouble *feet,
                            gdouble        half_width,
                            gdouble        height,
                            const gdouble *motion,
                            gdouble        step_height,
                            LrgVoxelMoveD *out)
{
	gdouble lf[3];
	gdouble lm[3];
	gdouble wp[3];

	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	g_return_if_fail (feet != NULL && motion != NULL && out != NULL);

	/* the box and its move into grid space (rotation only for the move) */
	local_units (self, feet, lf);
	turn (-self->yaw, motion, lm);
	lrg_voxel_world_move_aabb_d (self->world, lf, half_width, height, lm, step_height, out);
	/* and back */
	world_from_units (self, out->position, wp);
	memcpy (out->position, wp, sizeof wp);
}

gboolean
lrg_voxel_grid_box_is_clear_d (LrgVoxelGrid  *self,
                               const gdouble *feet,
                               gdouble        half_width,
                               gdouble        height)
{
	gdouble lf[3];

	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), TRUE);
	g_return_val_if_fail (feet != NULL, TRUE);

	local_units (self, feet, lf);
	return lrg_voxel_world_box_is_clear_d (self->world, lf, half_width, height);
}

gboolean
lrg_voxel_grid_raycast (LrgVoxelGrid      *self,
                        LrgVoxelRayFilter  filter,
                        const gdouble     *origin,
                        const gdouble     *direction,
                        gdouble            max_distance,
                        LrgVoxelRayHit    *out_hit)
{
	gdouble lo[3];
	gdouble ld[3];
	gdouble wp[3];

	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL && out_hit != NULL, FALSE);

	local_units (self, origin, lo);
	turn (-self->yaw, direction, ld);
	if (ld[0] == 0.0 && ld[1] == 0.0 && ld[2] == 0.0)
		return FALSE;
	/* the turn keeps lengths: the distance is the same in both spaces */
	if (!lrg_voxel_world_raycast (self->world, filter, lo[0], lo[1], lo[2], ld[0], ld[1], ld[2], max_distance,
	                              out_hit))
		return FALSE;
	if (!lrg_voxel_grid_contains (self, out_hit->x, out_hit->y, out_hit->z))
		return FALSE;
	world_from_units (self, out_hit->point, wp);
	memcpy (out_hit->point, wp, sizeof wp);
	return TRUE;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

gboolean
lrg_voxel_grid_mesh (LrgVoxelGrid     *self,
                     LrgVoxelMesher   *mesher,
                     LrgVoxelMeshData *opaque,
                     LrgVoxelMeshData *transparent)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (mesher), FALSE);

	return lrg_voxel_mesher_mesh_region (mesher, LRG_VOXEL_SOURCE (self->world), 0, 0, 0,
	                                     self->size[0], self->size[1], self->size[2], opaque, transparent);
}

void
lrg_voxel_grid_get_model_matrix (LrgVoxelGrid  *self,
                                 const gdouble *origin,
                                 gfloat        *out_matrix)
{
	gdouble c;
	gdouble s;
	gdouble v;
	gdouble t[3];
	gdouble p[3];
	gdouble r[3];
	guint   a;

	g_return_if_fail (LRG_IS_VOXEL_GRID (self));
	g_return_if_fail (out_matrix != NULL);

	/* M = T(position - origin) * R(yaw) * S(voxel) * T(-pivot) */
	c = cos (self->yaw);
	s = sin (self->yaw);
	v = (gdouble) self->voxel_size;
	for (a = 0; a < 3; a++)
		p[a] = -self->pivot[a] * v;
	turn (self->yaw, p, r);
	for (a = 0; a < 3; a++)
		t[a] = self->position[a] - ((origin != NULL) ? origin[a] : 0.0) + r[a];
	memset (out_matrix, 0, sizeof (gfloat) * 16);
	/* column-major (MatrixToFloat order): column 0, 1, 2, then translation */
	out_matrix[0] = (gfloat) (c * v);
	out_matrix[2] = (gfloat) (-s * v);
	out_matrix[5] = (gfloat) v;
	out_matrix[8] = (gfloat) (s * v);
	out_matrix[10] = (gfloat) (c * v);
	out_matrix[12] = (gfloat) t[0];
	out_matrix[13] = (gfloat) t[1];
	out_matrix[14] = (gfloat) t[2];
	out_matrix[15] = 1.0f;
}

LrgVoxelGridGpu *
lrg_voxel_grid_peek_gpu (LrgVoxelGrid *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), NULL);
	return &self->gpu;
}

/* ==========================================================================
 * Bytes: "LVG1", three u8 sizes, a pad byte, then runs of
 * (u16 count, u16 id, u16 state) little-endian, x fastest, then y, z.
 * ========================================================================== */

static void
put_u16 (GByteArray *b,
         guint16     v)
{
	guint8 d[2];

	d[0] = (guint8) (v & 0xff);
	d[1] = (guint8) (v >> 8);
	g_byte_array_append (b, d, 2);
}

static guint16
get_u16 (const guint8 *p)
{
	return (guint16) (p[0] | ((guint16) p[1] << 8));
}

GBytes *
lrg_voxel_grid_to_bytes (LrgVoxelGrid *self)
{
	GByteArray *b;
	guint8      head[8];
	guint16     run_id = 0;
	guint16     run_state = 0;
	guint       run = 0;
	guint       x;
	guint       y;
	guint       z;

	g_return_val_if_fail (LRG_IS_VOXEL_GRID (self), NULL);

	b = g_byte_array_new ();
	memcpy (head, GRID_MAGIC, 4);
	head[4] = (guint8) self->size[0];
	head[5] = (guint8) self->size[1];
	head[6] = (guint8) self->size[2];
	head[7] = 0;
	g_byte_array_append (b, head, sizeof head);
	for (z = 0; z < self->size[2]; z++)
		for (y = 0; y < self->size[1]; y++)
			for (x = 0; x < self->size[0]; x++)
			{
				guint16 id = lrg_voxel_world_get_voxel (self->world, (gint) x, (gint) y, (gint) z);
				guint16 st = (id != LRG_VOXEL_AIR) ? lrg_voxel_world_get_state (self->world, (gint) x, (gint) y, (gint) z) : 0;

				if (run > 0 && (id != run_id || st != run_state || run == G_MAXUINT16))
				{
					put_u16 (b, (guint16) run);
					put_u16 (b, run_id);
					put_u16 (b, run_state);
					run = 0;
				}
				run_id = id;
				run_state = st;
				run++;
			}
	if (run > 0)
	{
		put_u16 (b, (guint16) run);
		put_u16 (b, run_id);
		put_u16 (b, run_state);
	}
	return g_byte_array_free_to_bytes (b);
}

LrgVoxelGrid *
lrg_voxel_grid_new_from_bytes (LrgVoxelBlockRegistry  *registry,
                               GBytes                 *bytes,
                               gfloat                  voxel_size,
                               GError                **error)
{
	g_autoptr(LrgVoxelGrid) self = NULL;
	const guint8 *p;
	gsize         n;
	gsize         off;
	gsize         cell = 0;
	gsize         cells;
	guint         ids;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry), NULL);
	g_return_val_if_fail (bytes != NULL, NULL);

	p = g_bytes_get_data (bytes, &n);
	if (n < 8 || memcmp (p, GRID_MAGIC, 4) != 0)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, "not a voxel grid");
		return NULL;
	}
	self = lrg_voxel_grid_new (registry, p[4], p[5], p[6], voxel_size);
	if (self == NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, "bad voxel grid size %ux%ux%u",
		             (guint) p[4], (guint) p[5], (guint) p[6]);
		return NULL;
	}
	cells = (gsize) p[4] * p[5] * p[6];
	ids = lrg_voxel_block_registry_get_count (registry);
	lrg_voxel_world_begin_batch (self->world);
	for (off = 8; off + 6 <= n && cell < cells; off += 6)
	{
		guint16 count = get_u16 (p + off);
		guint16 id = get_u16 (p + off + 2);
		guint16 st = get_u16 (p + off + 4);
		guint   k;

		/* a run past the end, an empty run or an unknown block: refused */
		if (count == 0 || cell + count > cells || (id != LRG_VOXEL_AIR && id >= ids))
			break;
		for (k = 0; k < count; k++, cell++)
		{
			gint x = (gint) (cell % p[4]);
			gint y = (gint) ((cell / p[4]) % p[5]);
			gint z = (gint) (cell / ((gsize) p[4] * p[5]));

			if (id != LRG_VOXEL_AIR)
				lrg_voxel_world_set_voxel_full (self->world, x, y, z, id, st);
		}
	}
	lrg_voxel_world_end_batch (self->world);
	if (cell != cells || off != n)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, "voxel grid cells are corrupt");
		return NULL;
	}
	return g_steal_pointer (&self);
}
