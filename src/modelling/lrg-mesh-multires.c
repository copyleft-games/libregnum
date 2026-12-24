/* lrg-mesh-multires.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshMultires.  A level is the one below, subdivided, plus a movement
 * for each point.  The movement is kept in the frame of the subdivided
 * surface there (a normal and a direction along the surface), so it turns
 * with it.  Subdividing keeps the numbers of the old vertices, which is how
 * a change on a fine level is handed down.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mesh-multires.h"
#include "lrg-mesh-modify.h"
#include "lrg-mesh-sculpt-private.h"

#define MAX_LEVELS (8)
/* what lrg_mesh_data_subdivide() makes at most */
#define MAX_TRIANGLES (1u << 24)

/* bends of more than this stay sharp when subdividing */
#define CREASE (180.0f)

typedef struct
{
	LrgMeshData *mesh;        /* the shape at this level */
	gfloat      *movements;   /* 3 for each vertex, in its frame; NULL for level 0 */
} Level;

struct _LrgMeshMultires
{
	GObject        parent_instance;

	gboolean       smooth;
	GArray        *levels;
	guint          level;
	guint          current;       /* levels above this one are out of date */
	LrgMeshSculpt *sculpt;
	guint64        revision;      /* of the sculpt when it was taken over */
};

G_DEFINE_FINAL_TYPE (LrgMeshMultires, lrg_mesh_multires, G_TYPE_OBJECT)

static Level *
get_level (LrgMeshMultires *self,
           guint            level)
{
	return &g_array_index (self->levels, Level, level);
}

static void
level_clear (gpointer data)
{
	Level *level = (Level *) data;

	g_clear_pointer (&level->mesh, lrg_mesh_data_free);
	g_clear_pointer (&level->movements, g_free);
}

static void
lrg_mesh_multires_finalize (GObject *object)
{
	LrgMeshMultires *self = LRG_MESH_MULTIRES (object);

	g_clear_object (&self->sculpt);
	g_array_unref (self->levels);

	G_OBJECT_CLASS (lrg_mesh_multires_parent_class)->finalize (object);
}

static void
lrg_mesh_multires_class_init (LrgMeshMultiresClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_mesh_multires_finalize;
}

static void
lrg_mesh_multires_init (LrgMeshMultires *self)
{
	self->levels = g_array_new (FALSE, TRUE, sizeof (Level));
	g_array_set_clear_func (self->levels, level_clear);
}

/* ==========================================================================
 * Frames
 * ========================================================================== */

/* Three directions for each vertex, 9 floats; the vertices of a point have
 * the same. */
static gfloat *
get_frames (const LrgMeshData *mesh)
{
	guint                      n = lrg_mesh_data_get_n_vertices (mesh);
	g_autoptr(LrgMeshTopology) topology = _lrg_mesh_topology_new (mesh);
	g_autoptr(LrgMeshData)     round = lrg_mesh_data_copy (mesh);
	const gfloat              *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat              *normals;
	gfloat                    *frames = g_new (gfloat, MAX (n, 1) * (gsize) 9);
	guint32                    i;
	gint                       k;

	_lrg_modelling_group_normals (round, topology->ids, FALSE);
	normals = lrg_mesh_data_get_normals (round, NULL);
	for (i = 0; i < n; i++)
	{
		gfloat *frame = frames + (gsize) i * 9;
		gdouble up[3];
		gdouble along[3] = { 1.0, 0.0, 0.0 };
		gdouble side[3];
		gdouble height;

		if (topology->ids[i] != i)
		{
			memcpy (frame, frames + (gsize) topology->ids[i] * 9, 9 * sizeof (gfloat));
			continue;
		}
		for (k = 0; k < 3; k++)
			up[k] = normals[(gsize) i * 3 + (gsize) k];
		/* to the first neighbour, which is the same one whatever the shape */
		if (topology->first[i + 1] > topology->first[i])
			for (k = 0; k < 3; k++)
				along[k] = (gdouble) positions[(gsize) topology->around[topology->first[i]] * 3 + (gsize) k] -
				           positions[(gsize) i * 3 + (gsize) k];
		height = _lrg_mv_dot (along, up);
		for (k = 0; k < 3; k++)
			along[k] -= up[k] * height;
		if (!_lrg_mv_normalize (along))
		{
			/* any direction across the normal */
			along[0] = fabs (up[0]) < 0.9 ? 1.0 : 0.0;
			along[1] = fabs (up[0]) < 0.9 ? 0.0 : 1.0;
			along[2] = 0.0;
			height = _lrg_mv_dot (along, up);
			for (k = 0; k < 3; k++)
				along[k] -= up[k] * height;
			_lrg_mv_normalize (along);
		}
		_lrg_mv_cross (up, along, side);
		for (k = 0; k < 3; k++)
		{
			frame[k] = (gfloat) along[k];
			frame[3 + k] = (gfloat) side[k];
			frame[6 + k] = (gfloat) up[k];
		}
	}
	return frames;
}

/* The level below, subdivided. */
static LrgMeshData *
predict (LrgMeshMultires  *self,
         guint             level,
         GError          **error)
{
	LrgMeshData *mesh = lrg_mesh_data_copy (get_level (self, level - 1)->mesh);

	if (!lrg_mesh_data_subdivide (mesh, 1, self->smooth, CREASE, error))
		g_clear_pointer (&mesh, lrg_mesh_data_free);
	return mesh;
}

/* Works the movements of @level out from its shape and the level below. */
static void
measure (LrgMeshMultires *self,
         guint            level)
{
	Level                 *own = get_level (self, level);
	g_autoptr(LrgMeshData) base = predict (self, level, NULL);
	g_autofree gfloat     *frames = NULL;
	const gfloat          *from;
	const gfloat          *to;
	guint                  n;
	gsize                  i;
	gint                   a;

	g_return_if_fail (base != NULL);

	frames = get_frames (base);
	from = lrg_mesh_data_get_positions (base, NULL);
	to = lrg_mesh_data_get_positions (own->mesh, NULL);
	n = lrg_mesh_data_get_n_vertices (base);
	for (i = 0; i < n; i++)
		for (a = 0; a < 3; a++)
		{
			const gfloat *way = frames + i * 9 + a * 3;

			own->movements[i * 3 + (gsize) a] = way[0] * (to[i * 3] - from[i * 3]) +
			                                    way[1] * (to[i * 3 + 1] - from[i * 3 + 1]) +
			                                    way[2] * (to[i * 3 + 2] - from[i * 3 + 2]);
		}
}

/* Makes the shape of @level from its movements and the level below. */
static void
rebuild (LrgMeshMultires *self,
         guint            level)
{
	Level                 *own = get_level (self, level);
	g_autoptr(LrgMeshData) base = predict (self, level, NULL);
	g_autofree gfloat     *frames = NULL;
	const gfloat          *from;
	gfloat                *to;
	guint                  n;
	gsize                  i;
	gint                   k;

	g_return_if_fail (base != NULL);

	frames = get_frames (base);
	from = lrg_mesh_data_get_positions (base, NULL);
	to = lrg_mesh_data_edit_positions (own->mesh);
	n = lrg_mesh_data_get_n_vertices (base);
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
			to[i * 3 + (gsize) k] = from[i * 3 + (gsize) k] +
			                        frames[i * 9 + (gsize) k] * own->movements[i * 3] +
			                        frames[i * 9 + 3 + (gsize) k] * own->movements[i * 3 + 1] +
			                        frames[i * 9 + 6 + (gsize) k] * own->movements[i * 3 + 2];
	{
		g_autofree guint32 *ids = _lrg_modelling_position_ids (own->mesh);
		g_autofree guint32 *groups = _lrg_modelling_shading_groups (base, ids);

		_lrg_modelling_group_normals (own->mesh, groups, FALSE);
	}
}

/* ==========================================================================
 * Going between levels
 * ========================================================================== */

/* Works on @level, with the brush there was. */
static gboolean
start_sculpt (LrgMeshMultires  *self,
              guint             level,
              GError          **error)
{
	g_autoptr(LrgSculptSettings) settings = NULL;
	LrgMeshSculpt               *sculpt;

	if (self->sculpt != NULL)
		settings = (LrgSculptSettings *) g_object_ref (lrg_mesh_sculpt_get_settings (self->sculpt));
	sculpt = lrg_mesh_sculpt_new (get_level (self, level)->mesh, error);
	if (sculpt == NULL)
		return FALSE;
	if (settings != NULL)
		lrg_mesh_sculpt_set_settings (sculpt, settings);
	g_clear_object (&self->sculpt);
	self->sculpt = sculpt;
	self->level = level;
	self->revision = lrg_mesh_sculpt_get_revision (sculpt);
	return TRUE;
}

/* Takes over what the sculpt did, and hands it down. */
static gboolean
commit (LrgMeshMultires  *self,
        GError          **error)
{
	Level                 *own = get_level (self, self->level);
	const LrgMeshData     *now;
	g_autoptr(LrgMeshData) before = NULL;
	guint                  level;

	if (lrg_mesh_sculpt_get_revision (self->sculpt) == self->revision)
		return TRUE;
	now = lrg_mesh_sculpt_get_mesh (self->sculpt);
	self->revision = lrg_mesh_sculpt_get_revision (self->sculpt);
	if (self->sculpt->core->topology_changed)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "the triangles were changed: levels need brushes without detail");
		start_sculpt (self, self->level, NULL);
		return FALSE;
	}
	before = own->mesh;
	own->mesh = lrg_mesh_data_copy (now);
	self->current = self->level;

	/* the points of coarser levels move as much as they did here */
	for (level = self->level; level > 0; level--)
	{
		LrgMeshData  *coarse = get_level (self, level - 1)->mesh;
		gfloat       *to = lrg_mesh_data_edit_positions (coarse);
		const gfloat *old = lrg_mesh_data_get_positions (before, NULL);
		const gfloat *fresh = lrg_mesh_data_get_positions (now, NULL);
		gsize         i;

		for (i = 0; i < (gsize) lrg_mesh_data_get_n_vertices (coarse) * 3; i++)
			if (fresh[i] != old[i])
				to[i] += fresh[i] - old[i];
	}
	for (level = 1; level <= self->level; level++)
		measure (self, level);
	return TRUE;
}

/* Brings a finer level up to date. */
static void
catch_up (LrgMeshMultires *self,
          guint            level)
{
	while (self->current < level)
		rebuild (self, ++self->current);
}

LrgMeshMultires *
lrg_mesh_multires_new (const LrgMeshData  *mesh,
                       gboolean            smooth,
                       GError            **error)
{
	LrgMeshMultires *self;
	Level            level = { NULL, NULL };

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!_lrg_modelling_check_mesh (mesh, error))
		return NULL;
	self = (LrgMeshMultires *) g_object_new (LRG_TYPE_MESH_MULTIRES, NULL);
	self->smooth = !!smooth;
	level.mesh = lrg_mesh_data_copy (mesh);
	g_array_append_val (self->levels, level);
	if (!start_sculpt (self, 0, error))
		g_clear_object (&self);
	return self;
}

gboolean
lrg_mesh_multires_add_level (LrgMeshMultires  *self,
                             GError          **error)
{
	Level level = { NULL, NULL };
	guint top;

	g_return_val_if_fail (LRG_IS_MESH_MULTIRES (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	top = self->levels->len;
	if (top > MAX_LEVELS || lrg_mesh_data_get_n_triangles (get_level (self, top - 1)->mesh) > MAX_TRIANGLES / 4)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT, "too many levels");
		return FALSE;
	}
	if (!commit (self, error))
		return FALSE;
	catch_up (self, top - 1);
	level.mesh = predict (self, top, error);
	if (level.mesh == NULL)
		return FALSE;
	level.movements = g_new0 (gfloat, (gsize) lrg_mesh_data_get_n_vertices (level.mesh) * 3);
	g_array_append_val (self->levels, level);
	self->current = top;
	return start_sculpt (self, top, error);
}

guint
lrg_mesh_multires_get_n_levels (LrgMeshMultires *self)
{
	g_return_val_if_fail (LRG_IS_MESH_MULTIRES (self), 0);

	return self->levels->len;
}

static gboolean
check_level (LrgMeshMultires  *self,
             guint             level,
             GError          **error)
{
	if (level < self->levels->len)
		return TRUE;
	g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING, "there is no level %u", level);
	return FALSE;
}

gboolean
lrg_mesh_multires_set_level (LrgMeshMultires  *self,
                             guint             level,
                             GError          **error)
{
	gboolean kept;

	g_return_val_if_fail (LRG_IS_MESH_MULTIRES (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!check_level (self, level, error))
		return FALSE;
	kept = commit (self, error);
	catch_up (self, level);
	return start_sculpt (self, level, kept ? error : NULL) && kept;
}

guint
lrg_mesh_multires_get_level (LrgMeshMultires *self)
{
	g_return_val_if_fail (LRG_IS_MESH_MULTIRES (self), 0);

	return self->level;
}

LrgMeshSculpt *
lrg_mesh_multires_get_sculpt (LrgMeshMultires *self)
{
	g_return_val_if_fail (LRG_IS_MESH_MULTIRES (self), NULL);

	return self->sculpt;
}

LrgMeshData *
lrg_mesh_multires_get_mesh (LrgMeshMultires  *self,
                            guint             level,
                            GError          **error)
{
	g_return_val_if_fail (LRG_IS_MESH_MULTIRES (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!check_level (self, level, error))
		return NULL;
	if (!commit (self, error))
		return NULL;
	catch_up (self, level);
	return lrg_mesh_data_copy (get_level (self, level)->mesh);
}

LrgMeshBaker *
lrg_mesh_multires_create_baker (LrgMeshMultires  *self,
                                guint             level,
                                GError          **error)
{
	g_autoptr(LrgMeshData) low = NULL;
	g_autoptr(LrgMeshData) high = NULL;

	g_return_val_if_fail (LRG_IS_MESH_MULTIRES (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	low = lrg_mesh_multires_get_mesh (self, level, error);
	if (low == NULL)
		return NULL;
	high = lrg_mesh_multires_get_mesh (self, self->levels->len - 1, error);
	return high != NULL ? lrg_mesh_baker_new (low, high, error) : NULL;
}
