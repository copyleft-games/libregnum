/* lrg-voxel-body.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Carving, island detection and voxel rigid bodies.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-body.h"
#include "lrg-voxel-private.h"
#include "../physics/lrg-physics-shape.h"
#include "../lrg-log.h"

#define ISLAND_MAX_EDGE (256)

guint
lrg_voxel_world_carve_sphere (LrgVoxelWorld      *world,
                              gdouble             x,
                              gdouble             y,
                              gdouble             z,
                              gdouble             radius,
                              LrgVoxelEditBatch **out_undo)
{
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	guint removed;

	if (out_undo != NULL)
		*out_undo = NULL;
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), 0);
	g_return_val_if_fail (radius >= 0.0 && radius <= 64.0, 0);

	lrg_voxel_edit_batch_fill_sphere (batch, x, y, z, radius, LRG_VOXEL_AIR);
	undo = lrg_voxel_edit_batch_apply (batch, world);
	/* the undo batch holds exactly the cells that held something */
	removed = lrg_voxel_edit_batch_get_count (undo);
	if (out_undo != NULL)
		*out_undo = g_steal_pointer (&undo);
	return removed;
}

/* ==========================================================================
 * LrgVoxelBody
 * ========================================================================== */

typedef struct
{
	gint lo[3];
	gint hi[3];   /* exclusive */
} Box;

struct _LrgVoxelBody
{
	GObject           parent_instance;

	LrgVoxelVolume   *volume;
	gint              origin[3];
	gfloat            voxel_size;
	gfloat            center[3];    /* voxel units, volume space */
	guint             count;
	GArray           *boxes;        /* Box */
	gfloat            position[3];  /* world centre */
	gfloat            rotation[4];  /* xyzw */
	LrgDynamicsWorld *dynamics;
	guint             body;
};

G_DEFINE_FINAL_TYPE (LrgVoxelBody, lrg_voxel_body, G_TYPE_OBJECT)

static void
lrg_voxel_body_dispose (GObject *object)
{
	lrg_voxel_body_remove_from_dynamics (LRG_VOXEL_BODY (object));
	G_OBJECT_CLASS (lrg_voxel_body_parent_class)->dispose (object);
}

static void
lrg_voxel_body_finalize (GObject *object)
{
	LrgVoxelBody *self = LRG_VOXEL_BODY (object);

	g_clear_object (&self->volume);
	g_array_unref (self->boxes);

	G_OBJECT_CLASS (lrg_voxel_body_parent_class)->finalize (object);
}

static void
lrg_voxel_body_class_init (LrgVoxelBodyClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_voxel_body_dispose;
	object_class->finalize = lrg_voxel_body_finalize;
}

static void
lrg_voxel_body_init (LrgVoxelBody *self)
{
	self->boxes = g_array_new (FALSE, FALSE, sizeof (Box));
	self->rotation[3] = 1.0f;
	self->body = G_MAXUINT;
}

/* decompose:
 * Greedy boxes over the solid cells: extend along X, then Y, then Z. */
static void
decompose (LrgVoxelBody *self)
{
	const guint16     *ids = lrg_voxel_volume_get_data (self->volume, NULL);
	g_autofree guint8 *used = NULL;
	guint sx;
	guint sy;
	guint sz;
	guint x;
	guint y;
	guint z;

	lrg_voxel_volume_get_size (self->volume, &sx, &sy, &sz);
	used = g_malloc0 ((gsize) sx * sy * sz);
#define CELL(i, j, k) ((gsize) (i) + (gsize) sx * ((gsize) (j) + (gsize) sy * (gsize) (k)))
#define FREE_SOLID(i, j, k) (ids[CELL (i, j, k)] != 0 && !used[CELL (i, j, k)])
	for (z = 0; z < sz; z++)
		for (y = 0; y < sy; y++)
			for (x = 0; x < sx; x++)
			{
				guint    w;
				guint    h;
				guint    d;
				guint    i;
				guint    j;
				gboolean ok;
				Box      b;

				if (!FREE_SOLID (x, y, z))
					continue;
				for (w = 1; x + w < sx && FREE_SOLID (x + w, y, z); w++)
					;
				for (h = 1, ok = TRUE; ok && y + h < sy; )
				{
					for (i = 0; i < w && ok; i++)
						ok = FREE_SOLID (x + i, y + h, z);
					if (ok)
						h++;
				}
				for (d = 1, ok = TRUE; ok && z + d < sz; )
				{
					for (j = 0; j < h && ok; j++)
						for (i = 0; i < w && ok; i++)
							ok = FREE_SOLID (x + i, y + j, z + d);
					if (ok)
						d++;
				}
				{
					guint k;

					for (k = 0; k < d; k++)
						for (j = 0; j < h; j++)
							for (i = 0; i < w; i++)
								used[CELL (x + i, y + j, z + k)] = 1;
				}
				b.lo[0] = (gint) x;
				b.lo[1] = (gint) y;
				b.lo[2] = (gint) z;
				b.hi[0] = (gint) (x + w);
				b.hi[1] = (gint) (y + h);
				b.hi[2] = (gint) (z + d);
				g_array_append_val (self->boxes, b);
			}
#undef FREE_SOLID
#undef CELL
}

LrgVoxelBody *
lrg_voxel_body_new (LrgVoxelVolume *volume,
                    const gint     *origin,
                    gfloat          voxel_size)
{
	LrgVoxelBody *self;
	guint sx;
	guint sy;
	guint sz;
	guint a;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (volume), NULL);
	g_return_val_if_fail (origin != NULL, NULL);
	g_return_val_if_fail (voxel_size > 0.0f, NULL);

	if (lrg_voxel_volume_count_non_air (volume) == 0)
		return NULL;
	self = g_object_new (LRG_TYPE_VOXEL_BODY, NULL);
	self->volume = lrg_voxel_volume_copy (volume);
	memcpy (self->origin, origin, sizeof self->origin);
	self->voxel_size = voxel_size;
	self->count = (guint) lrg_voxel_volume_count_non_air (volume);
	lrg_voxel_volume_get_size (volume, &sx, &sy, &sz);
	self->center[0] = (gfloat) sx * 0.5f;
	self->center[1] = (gfloat) sy * 0.5f;
	self->center[2] = (gfloat) sz * 0.5f;
	for (a = 0; a < 3; a++)
		self->position[a] = ((gfloat) origin[a] + self->center[a]) * voxel_size;
	decompose (self);
	return self;
}

LrgVoxelVolume *
lrg_voxel_body_get_volume (LrgVoxelBody *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BODY (self), NULL);
	return self->volume;
}

guint
lrg_voxel_body_get_voxel_count (LrgVoxelBody *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BODY (self), 0);
	return self->count;
}

guint
lrg_voxel_body_get_box_count (LrgVoxelBody *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BODY (self), 0);
	return self->boxes->len;
}

void
lrg_voxel_body_get_center (LrgVoxelBody *self,
                           gfloat       *out_center)
{
	g_return_if_fail (LRG_IS_VOXEL_BODY (self));
	g_return_if_fail (out_center != NULL);
	memcpy (out_center, self->center, sizeof self->center);
}

gboolean
lrg_voxel_body_add_to_dynamics (LrgVoxelBody      *self,
                                LrgDynamicsWorld  *dynamics,
                                gfloat             mass_per_voxel,
                                GError           **error)
{
	g_autoptr(LrgPhysicsShape) compound = NULL;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_BODY (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (dynamics), FALSE);
	g_return_val_if_fail (mass_per_voxel > 0.0f, FALSE);

	lrg_voxel_body_remove_from_dynamics (self);
	/* a single box needs no compound */
	if (self->boxes->len == 1)
	{
		Box   *b = &g_array_index (self->boxes, Box, 0);
		gfloat half[3];
		guint  a;

		for (a = 0; a < 3; a++)
			half[a] = (gfloat) (b->hi[a] - b->lo[a]) * 0.5f * self->voxel_size;
		compound = lrg_physics_shape_new_compound ();
		{
			g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (half[0], half[1], half[2]);
			gfloat at[3];

			for (a = 0; a < 3; a++)
				at[a] = ((gfloat) (b->lo[a] + b->hi[a]) * 0.5f - self->center[a]) * self->voxel_size;
			lrg_physics_shape_compound_add_child (compound, box, at, NULL);
		}
	}
	else
	{
		compound = lrg_physics_shape_new_compound ();
		for (i = 0; i < self->boxes->len; i++)
		{
			Box   *b = &g_array_index (self->boxes, Box, i);
			gfloat at[3];
			guint  a;
			g_autoptr(LrgPhysicsShape) box = NULL;

			for (a = 0; a < 3; a++)
				at[a] = ((gfloat) (b->lo[a] + b->hi[a]) * 0.5f - self->center[a]) * self->voxel_size;
			box = lrg_physics_shape_new_box ((gfloat) (b->hi[0] - b->lo[0]) * 0.5f * self->voxel_size,
			                                 (gfloat) (b->hi[1] - b->lo[1]) * 0.5f * self->voxel_size,
			                                 (gfloat) (b->hi[2] - b->lo[2]) * 0.5f * self->voxel_size);
			lrg_physics_shape_compound_add_child (compound, box, at, NULL);
		}
	}
	if (!lrg_dynamics_world_add_body (dynamics, compound, LRG_DYNAMICS_BODY_DYNAMIC,
	                                  mass_per_voxel * (gfloat) self->count, self->position, self->rotation,
	                                  &self->body, error))
	{
		self->body = G_MAXUINT;
		return FALSE;
	}
	self->dynamics = g_object_ref (dynamics);
	return TRUE;
}

void
lrg_voxel_body_remove_from_dynamics (LrgVoxelBody *self)
{
	g_return_if_fail (LRG_IS_VOXEL_BODY (self));

	if (self->dynamics != NULL && self->body != G_MAXUINT)
		lrg_dynamics_world_remove_body (self->dynamics, self->body, NULL);
	self->body = G_MAXUINT;
	g_clear_object (&self->dynamics);
}

guint
lrg_voxel_body_get_body_id (LrgVoxelBody *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BODY (self), G_MAXUINT);
	return self->body;
}

gboolean
lrg_voxel_body_sync (LrgVoxelBody *self)
{
	gboolean asleep = FALSE;

	g_return_val_if_fail (LRG_IS_VOXEL_BODY (self), FALSE);

	if (self->dynamics == NULL || self->body == G_MAXUINT)
		return TRUE;
	lrg_dynamics_world_get_position (self->dynamics, self->body, self->position, NULL);
	lrg_dynamics_world_get_orientation (self->dynamics, self->body, self->rotation, NULL);
	lrg_dynamics_world_get_sleeping (self->dynamics, self->body, &asleep, NULL);
	return asleep;
}

void
lrg_voxel_body_get_pose (LrgVoxelBody *self,
                         gfloat       *out_position,
                         gfloat       *out_rotation)
{
	g_return_if_fail (LRG_IS_VOXEL_BODY (self));
	if (out_position != NULL)
		memcpy (out_position, self->position, sizeof self->position);
	if (out_rotation != NULL)
		memcpy (out_rotation, self->rotation, sizeof self->rotation);
}

void
lrg_voxel_body_get_transform (LrgVoxelBody *self,
                              gfloat       *out_matrix)
{
	gfloat x;
	gfloat y;
	gfloat z;
	gfloat w;

	g_return_if_fail (LRG_IS_VOXEL_BODY (self));
	g_return_if_fail (out_matrix != NULL);

	x = self->rotation[0];
	y = self->rotation[1];
	z = self->rotation[2];
	w = self->rotation[3];
	/* column-major rotation from the quaternion, then the translation */
	out_matrix[0] = 1.0f - 2.0f * (y * y + z * z);
	out_matrix[1] = 2.0f * (x * y + z * w);
	out_matrix[2] = 2.0f * (x * z - y * w);
	out_matrix[3] = 0.0f;
	out_matrix[4] = 2.0f * (x * y - z * w);
	out_matrix[5] = 1.0f - 2.0f * (x * x + z * z);
	out_matrix[6] = 2.0f * (y * z + x * w);
	out_matrix[7] = 0.0f;
	out_matrix[8] = 2.0f * (x * z + y * w);
	out_matrix[9] = 2.0f * (y * z - x * w);
	out_matrix[10] = 1.0f - 2.0f * (x * x + y * y);
	out_matrix[11] = 0.0f;
	out_matrix[12] = self->position[0];
	out_matrix[13] = self->position[1];
	out_matrix[14] = self->position[2];
	out_matrix[15] = 1.0f;
}

void
lrg_voxel_body_mesh (LrgVoxelBody     *self,
                     LrgVoxelMesher   *mesher,
                     LrgVoxelMeshData *opaque,
                     LrgVoxelMeshData *transparent)
{
	g_autoptr(LrgVoxelMeshData) o = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();
	gfloat s;

	g_return_if_fail (LRG_IS_VOXEL_BODY (self));
	g_return_if_fail (LRG_IS_VOXEL_MESHER (mesher));
	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (opaque));

	if (!lrg_voxel_mesher_mesh_volume (mesher, self->volume, o, t))
		return;
	s = self->voxel_size;
	lrg_voxel_mesh_data_transform (o, s, -self->center[0] * s, -self->center[1] * s, -self->center[2] * s);
	lrg_voxel_mesh_data_transform (t, s, -self->center[0] * s, -self->center[1] * s, -self->center[2] * s);
	lrg_voxel_mesh_data_append (opaque, o, 0.0f, 0.0f, 0.0f);
	lrg_voxel_mesh_data_append ((transparent != NULL) ? transparent : opaque, t, 0.0f, 0.0f, 0.0f);
}

guint
lrg_voxel_body_settle_into_world (LrgVoxelBody  *self,
                                  LrgVoxelWorld *world)
{
	const guint16 *ids;
	gfloat m[16];
	guint  sx;
	guint  sy;
	guint  sz;
	guint  x;
	guint  y;
	guint  z;
	guint  written = 0;
	gfloat s;
	gfloat ws;

	g_return_val_if_fail (LRG_IS_VOXEL_BODY (self), 0);
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), 0);

	lrg_voxel_body_get_transform (self, m);
	ids = lrg_voxel_volume_get_data (self->volume, NULL);
	lrg_voxel_volume_get_size (self->volume, &sx, &sy, &sz);
	s = self->voxel_size;
	ws = lrg_voxel_world_get_voxel_size (world);
	lrg_voxel_world_begin_batch (world);
	for (z = 0; z < sz; z++)
		for (y = 0; y < sy; y++)
			for (x = 0; x < sx; x++)
			{
				guint16 id = ids[x + (gsize) sx * (y + (gsize) sy * z)];
				gfloat  l[3];
				gfloat  w[3];
				gint    c[3];
				guint   a;

				if (id == 0)
					continue;
				/* the voxel centre in body space, then the world, then a cell */
				l[0] = ((gfloat) x + 0.5f - self->center[0]) * s;
				l[1] = ((gfloat) y + 0.5f - self->center[1]) * s;
				l[2] = ((gfloat) z + 0.5f - self->center[2]) * s;
				for (a = 0; a < 3; a++)
					w[a] = m[a] * l[0] + m[4 + a] * l[1] + m[8 + a] * l[2] + m[12 + a];
				for (a = 0; a < 3; a++)
					c[a] = (gint) floorf (w[a] / ws);
				if (lrg_voxel_world_get_voxel (world, c[0], c[1], c[2]) != LRG_VOXEL_AIR)
					continue;
				lrg_voxel_world_set_voxel (world, c[0], c[1], c[2], id);
				written++;
			}
	lrg_voxel_world_end_batch (world);
	return written;
}

/* ==========================================================================
 * Islands
 * ========================================================================== */

GPtrArray *
lrg_voxel_world_detach_islands (LrgVoxelWorld  *world,
                                const gint     *min,
                                const gint     *max,
                                guint           max_voxels,
                                GError        **error)
{
	g_autofree guint16 *ids = NULL;
	g_autofree gint32  *label = NULL;
	g_autoptr(GArray)   stack = NULL;
	g_autoptr(GArray)   members = NULL;
	GPtrArray *bodies;
	gint   size[3];
	gsize  cells;
	gsize  c;
	guint  a;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);
	g_return_val_if_fail (min != NULL && max != NULL, NULL);

	for (a = 0; a < 3; a++)
	{
		size[a] = max[a] - min[a] + 1;
		if (size[a] < 1 || size[a] > ISLAND_MAX_EDGE)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
			             "islands: the box spans %d cells on an axis (1..%d)", size[a], ISLAND_MAX_EDGE);
			return NULL;
		}
	}
	cells = (gsize) size[0] * size[1] * size[2];
	ids = g_new (guint16, cells);
	{
		gint x;
		gint y;
		gint z;

		for (z = 0; z < size[2]; z++)
			for (y = 0; y < size[1]; y++)
				for (x = 0; x < size[0]; x++)
					ids[x + (gsize) size[0] * (y + (gsize) size[1] * z)] =
						lrg_voxel_world_get_voxel (world, min[0] + x, min[1] + y, min[2] + z);
	}

	/* label face-connected components; -1 unvisited, 0 air */
	label = g_new (gint32, cells);
	for (c = 0; c < cells; c++)
		label[c] = (ids[c] != 0) ? -1 : 0;
	stack = g_array_new (FALSE, FALSE, sizeof (gsize));
	members = g_array_new (FALSE, FALSE, sizeof (gsize));
	bodies = g_ptr_array_new_with_free_func (g_object_unref);
	{
		gint32 next = 1;

		for (c = 0; c < cells; c++)
		{
			gboolean touches = FALSE;
			gint     lo[3];
			gint     hi[3];
			gsize    i;

			if (label[c] != -1)
				continue;
			g_array_set_size (stack, 0);
			g_array_set_size (members, 0);
			g_array_append_val (stack, c);
			label[c] = next;
			lo[0] = lo[1] = lo[2] = G_MAXINT;
			hi[0] = hi[1] = hi[2] = G_MININT;
			while (stack->len > 0)
			{
				gsize p = g_array_index (stack, gsize, stack->len - 1);
				gint  q[3];
				guint d;

				g_array_set_size (stack, stack->len - 1);
				g_array_append_val (members, p);
				q[0] = (gint) (p % (gsize) size[0]);
				q[1] = (gint) ((p / (gsize) size[0]) % (gsize) size[1]);
				q[2] = (gint) (p / ((gsize) size[0] * size[1]));
				for (a = 0; a < 3; a++)
				{
					lo[a] = MIN (lo[a], q[a]);
					hi[a] = MAX (hi[a], q[a]);
					/* a cell on the box's faces is held by the world outside */
					if (q[a] == 0 || q[a] == size[a] - 1)
						touches = TRUE;
				}
				for (d = 0; d < 6; d++)
				{
					gint  n[3];
					gsize np;

					memcpy (n, q, sizeof n);
					n[d / 2] += (d & 1) ? -1 : 1;
					if (n[0] < 0 || n[1] < 0 || n[2] < 0 || n[0] >= size[0] || n[1] >= size[1] || n[2] >= size[2])
						continue;
					np = (gsize) n[0] + (gsize) size[0] * ((gsize) n[1] + (gsize) size[1] * (gsize) n[2]);
					if (label[np] != -1)
						continue;
					label[np] = next;
					g_array_append_val (stack, np);
				}
			}
			next++;
			if (touches || (max_voxels != 0 && members->len > max_voxels))
				continue;

			/* a free island: copy it out as a body */
			{
				g_autoptr(LrgVoxelVolume) v = lrg_voxel_volume_new ((guint) (hi[0] - lo[0] + 1),
				                                                    (guint) (hi[1] - lo[1] + 1),
				                                                    (guint) (hi[2] - lo[2] + 1));
				gint          origin[3];
				LrgVoxelBody *body;

				for (i = 0; i < members->len; i++)
				{
					gsize p = g_array_index (members, gsize, i);
					gint  q[3];

					q[0] = (gint) (p % (gsize) size[0]);
					q[1] = (gint) ((p / (gsize) size[0]) % (gsize) size[1]);
					q[2] = (gint) (p / ((gsize) size[0] * size[1]));
					lrg_voxel_volume_set (v, q[0] - lo[0], q[1] - lo[1], q[2] - lo[2], ids[p]);
				}
				for (a = 0; a < 3; a++)
					origin[a] = min[a] + lo[a];
				body = lrg_voxel_body_new (v, origin, lrg_voxel_world_get_voxel_size (world));
				if (body != NULL)
					g_ptr_array_add (bodies, body);
			}
		}
	}

	/* clear the detached voxels from the world in one batch */
	if (bodies->len > 0)
	{
		guint b;

		lrg_voxel_world_begin_batch (world);
		for (b = 0; b < bodies->len; b++)
		{
			LrgVoxelBody  *body = g_ptr_array_index (bodies, b);
			const guint16 *vid = lrg_voxel_volume_get_data (body->volume, NULL);
			guint sx;
			guint sy;
			guint sz;
			guint x;
			guint y;
			guint z;

			lrg_voxel_volume_get_size (body->volume, &sx, &sy, &sz);
			for (z = 0; z < sz; z++)
				for (y = 0; y < sy; y++)
					for (x = 0; x < sx; x++)
						if (vid[x + (gsize) sx * (y + (gsize) sy * z)] != 0)
							lrg_voxel_world_set_voxel (world, body->origin[0] + (gint) x, body->origin[1] + (gint) y,
							                           body->origin[2] + (gint) z, LRG_VOXEL_AIR);
		}
		lrg_voxel_world_end_batch (world);
	}
	return bodies;
}
