/* lrg-mesh-sculpt.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSculpt: brushes over the points of a mesh.  A "point" is a
 * position id (lrg-modelling-private.h): the vertices doubled at a seam
 * are one point and always move together.
 */

#include "config.h"

#include <float.h>
#include <string.h>

#include "lrg-mesh-sculpt.h"
#include "lrg-modelling-private.h"

#define MAX_UNDO (128)

/* and most changed points in them (36 bytes each), but the last stroke is
 * always kept */
#define MAX_UNDO_POINTS (1u << 23)

/* how far a dab of full strength moves the centre, in radii */
#define DAB_HEIGHT (0.1)
#define PINCH      (0.25)

/* distance between the dabs of a line, in radii */
#define DAB_SPACING (0.25)

/* a longer line of points gets fewer dabs, farther apart */
#define MAX_DABS (65536.0)

typedef struct
{
	guint32 point;
	gfloat  before[4];    /* position and mask */
	gfloat  after[4];
} Change;

/* What one dab does to a point. */
typedef struct
{
	guint32 point;
	gdouble move[3];
	gdouble mask;
	gdouble weight;       /* sum over the mirrored dabs */
	gdouble most;         /* largest of them */
} Dab;

struct _LrgMeshSculpt
{
	GObject            parent_instance;

	LrgMeshData       *mesh;
	LrgMeshTopology   *topology;
	guint32           *groups;
	guint32           *next;            /* vertices of a point, a chain */
	guint32           *first_corner;    /* n + 1 offsets into corners */
	guint32           *corners;         /* triangle corners at a point */
	gfloat            *normals;         /* smooth, one for each point */

	LrgSculptBrush     brush;
	gfloat             radius;
	gfloat             strength;
	LrgSculptFalloff   falloff;
	LrgSculptSymmetry  symmetry;
	gboolean           front_only;

	gboolean           in_stroke;
	GArray            *stroke;          /* Change */
	guint32           *change_of;       /* index into stroke + 1, 0 for none */
	GPtrArray         *history;         /* GArray of Change */
	guint              history_at;      /* strokes that are done */
};

G_DEFINE_FINAL_TYPE (LrgMeshSculpt, lrg_mesh_sculpt, G_TYPE_OBJECT)

GType
lrg_sculpt_brush_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_SCULPT_BRUSH_DRAW, "LRG_SCULPT_BRUSH_DRAW", "draw" },
		{ LRG_SCULPT_BRUSH_INFLATE, "LRG_SCULPT_BRUSH_INFLATE", "inflate" },
		{ LRG_SCULPT_BRUSH_SMOOTH, "LRG_SCULPT_BRUSH_SMOOTH", "smooth" },
		{ LRG_SCULPT_BRUSH_FLATTEN, "LRG_SCULPT_BRUSH_FLATTEN", "flatten" },
		{ LRG_SCULPT_BRUSH_CREASE, "LRG_SCULPT_BRUSH_CREASE", "crease" },
		{ LRG_SCULPT_BRUSH_GRAB, "LRG_SCULPT_BRUSH_GRAB", "grab" },
		{ LRG_SCULPT_BRUSH_MASK, "LRG_SCULPT_BRUSH_MASK", "mask" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgSculptBrush"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

GType
lrg_sculpt_falloff_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_SCULPT_FALLOFF_SMOOTH, "LRG_SCULPT_FALLOFF_SMOOTH", "smooth" },
		{ LRG_SCULPT_FALLOFF_SPHERE, "LRG_SCULPT_FALLOFF_SPHERE", "sphere" },
		{ LRG_SCULPT_FALLOFF_LINEAR, "LRG_SCULPT_FALLOFF_LINEAR", "linear" },
		{ LRG_SCULPT_FALLOFF_SHARP, "LRG_SCULPT_FALLOFF_SHARP", "sharp" },
		{ LRG_SCULPT_FALLOFF_CONSTANT, "LRG_SCULPT_FALLOFF_CONSTANT", "constant" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgSculptFalloff"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

GType
lrg_sculpt_symmetry_get_type (void)
{
	static gsize type_id = 0;
	static const GFlagsValue values[] = {
		{ LRG_SCULPT_SYMMETRY_NONE, "LRG_SCULPT_SYMMETRY_NONE", "none" },
		{ LRG_SCULPT_SYMMETRY_X, "LRG_SCULPT_SYMMETRY_X", "x" },
		{ LRG_SCULPT_SYMMETRY_Y, "LRG_SCULPT_SYMMETRY_Y", "y" },
		{ LRG_SCULPT_SYMMETRY_Z, "LRG_SCULPT_SYMMETRY_Z", "z" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_flags_register_static (g_intern_static_string ("LrgSculptSymmetry"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_mesh_sculpt_finalize (GObject *object)
{
	LrgMeshSculpt *self = LRG_MESH_SCULPT (object);

	g_clear_pointer (&self->mesh, lrg_mesh_data_free);
	g_clear_pointer (&self->topology, _lrg_mesh_topology_free);
	g_free (self->groups);
	g_free (self->next);
	g_free (self->first_corner);
	g_free (self->corners);
	g_free (self->normals);
	g_free (self->change_of);
	g_array_unref (self->stroke);
	g_ptr_array_unref (self->history);

	G_OBJECT_CLASS (lrg_mesh_sculpt_parent_class)->finalize (object);
}

static void
lrg_mesh_sculpt_class_init (LrgMeshSculptClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_mesh_sculpt_finalize;
}

static void
lrg_mesh_sculpt_init (LrgMeshSculpt *self)
{
	self->radius = 1.0f;
	self->strength = 0.5f;
	self->stroke = g_array_new (FALSE, FALSE, sizeof (Change));
	self->history = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
}

/* ==========================================================================
 * Normals
 * ========================================================================== */

/* Computes the normals at a point again, of the point and its vertices. */
static void
update_point_normals (LrgMeshSculpt *self,
                      guint32        point)
{
	const gfloat  *positions = lrg_mesh_data_get_positions (self->mesh, NULL);
	const guint32 *indices = lrg_mesh_data_get_indices (self->mesh, NULL);
	gfloat        *normals = lrg_mesh_data_edit_normals (self->mesh);
	gdouble        total[3] = { 0.0, 0.0, 0.0 };
	guint32        v;
	guint32        i;
	gint           k;

	for (v = point; v != G_MAXUINT32; v = self->next[v])
	{
		gdouble sum[3] = { 0.0, 0.0, 0.0 };

		if (self->groups[v] != v)
			continue;
		for (i = self->first_corner[point]; i < self->first_corner[point + 1]; i++)
		{
			guint32       corner = self->corners[i];
			guint32       base = corner / 3 * 3;
			const gfloat *a = positions + (gsize) indices[corner] * 3;
			const gfloat *b = positions + (gsize) indices[base + (corner + 1) % 3] * 3;
			const gfloat *c = positions + (gsize) indices[base + (corner + 2) % 3] * 3;
			gdouble       face[3];
			gdouble       e1[3];
			gdouble       e2[3];
			gdouble       angle;

			if (self->groups[indices[corner]] != v)
				continue;
			_lrg_mv_triangle (a, b, c, face);
			for (k = 0; k < 3; k++)
			{
				e1[k] = (gdouble) b[k] - a[k];
				e2[k] = (gdouble) c[k] - a[k];
			}
			if (!_lrg_mv_normalize (face) || !_lrg_mv_normalize (e1) || !_lrg_mv_normalize (e2))
				continue;
			angle = acos (CLAMP (_lrg_mv_dot (e1, e2), -1.0, 1.0));
			for (k = 0; k < 3; k++)
				sum[k] += face[k] * angle;
		}
		for (k = 0; k < 3; k++)
			total[k] += sum[k];
		if (_lrg_mv_dot (sum, sum) > 1e-16 && _lrg_mv_normalize (sum))
			for (k = 0; k < 3; k++)
				normals[(gsize) v * 3 + (gsize) k] = (gfloat) sum[k];
	}
	for (v = point; v != G_MAXUINT32; v = self->next[v])
		if (self->groups[v] != v)
			memcpy (normals + (gsize) v * 3, normals + (gsize) self->groups[v] * 3, 3 * sizeof (gfloat));
	if (_lrg_mv_dot (total, total) > 1e-16 && _lrg_mv_normalize (total))
		for (k = 0; k < 3; k++)
			self->normals[(gsize) point * 3 + (gsize) k] = (gfloat) total[k];
}

/* The normals of points that moved and of their neighbours. */
static void
update_normals (LrgMeshSculpt *self,
                const guint32 *points,
                guint          n_points)
{
	g_autoptr(GHashTable) dirty = g_hash_table_new (g_direct_hash, g_direct_equal);
	const guint32        *indices = lrg_mesh_data_get_indices (self->mesh, NULL);
	GHashTableIter        iter;
	gpointer              key;
	guint                 i;
	guint32               c;
	gint                  k;

	for (i = 0; i < n_points; i++)
		for (c = self->first_corner[points[i]]; c < self->first_corner[points[i] + 1]; c++)
			for (k = 0; k < 3; k++)
				g_hash_table_add (dirty, GUINT_TO_POINTER (
					self->topology->ids[indices[self->corners[c] / 3 * 3 + (guint32) k]]));
	g_hash_table_iter_init (&iter, dirty);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		update_point_normals (self, GPOINTER_TO_UINT (key));
}

LrgMeshSculpt *
lrg_mesh_sculpt_new (const LrgMeshData  *mesh,
                     GError            **error)
{
	LrgMeshSculpt *self;
	const guint32 *indices;
	gsize          n_indices;
	gsize          c;
	gfloat         min[3];
	gfloat         max[3];
	guint          n;
	guint32        i;

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!_lrg_modelling_check_mesh (mesh, error))
		return NULL;
	self = (LrgMeshSculpt *) g_object_new (LRG_TYPE_MESH_SCULPT, NULL);
	self->mesh = lrg_mesh_data_copy (mesh);
	lrg_mesh_data_remove_attribute (self->mesh, LRG_MESH_ATTRIBUTE_TANGENT);
	n = lrg_mesh_data_get_n_vertices (mesh);
	self->topology = _lrg_mesh_topology_new (self->mesh);
	self->groups = _lrg_modelling_shading_groups (self->mesh, self->topology->ids);
	_lrg_modelling_group_normals (self->mesh, self->groups, FALSE);
	lrg_mesh_data_set_smooth (self->mesh, TRUE);

	self->next = g_new (guint32, n);
	memset (self->next, 0xff, n * sizeof (guint32));
	for (i = n; i-- > 0; )
	{
		guint32 id = self->topology->ids[i];

		if (id != i)
		{
			self->next[i] = self->next[id];
			self->next[id] = i;
		}
	}
	indices = lrg_mesh_data_get_indices (self->mesh, &n_indices);
	self->first_corner = g_new0 (guint32, (gsize) n + 2);
	self->corners = g_new (guint32, n_indices);
	/* counted one place ahead, so that filling leaves the offsets right */
	for (c = 0; c < n_indices; c++)
		self->first_corner[self->topology->ids[indices[c]] + 2]++;
	for (i = 0; i < n; i++)
		self->first_corner[i + 2] += self->first_corner[i + 1];
	for (c = 0; c < n_indices; c++)
		self->corners[self->first_corner[self->topology->ids[indices[c]] + 1]++] = (guint32) c;

	self->normals = g_new0 (gfloat, (gsize) n * 3);
	for (i = 0; i < n; i++)
		if (self->topology->ids[i] == i)
			update_point_normals (self, i);
	self->change_of = g_new0 (guint32, n);
	lrg_mesh_data_get_bounds (mesh, min, max);
	self->radius = 0.1f * MAX (max[0] - min[0], MAX (max[1] - min[1], max[2] - min[2]));
	if (!(self->radius > 0.0f))
		self->radius = 1.0f;
	return self;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

const LrgMeshData *
lrg_mesh_sculpt_get_mesh (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), NULL);

	return self->mesh;
}

void
lrg_mesh_sculpt_set_brush (LrgMeshSculpt  *self,
                           LrgSculptBrush  brush)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail ((guint) brush <= LRG_SCULPT_BRUSH_MASK);

	self->brush = brush;
}

LrgSculptBrush
lrg_mesh_sculpt_get_brush (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), LRG_SCULPT_BRUSH_DRAW);

	return self->brush;
}

void
lrg_mesh_sculpt_set_radius (LrgMeshSculpt *self,
                            gfloat         radius)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (isfinite (radius) && radius > 0.0f);

	self->radius = radius;
}

gfloat
lrg_mesh_sculpt_get_radius (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0.0f);

	return self->radius;
}

void
lrg_mesh_sculpt_set_strength (LrgMeshSculpt *self,
                              gfloat         strength)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (isfinite (strength));

	self->strength = CLAMP (strength, -1.0f, 1.0f);
}

gfloat
lrg_mesh_sculpt_get_strength (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0.0f);

	return self->strength;
}

void
lrg_mesh_sculpt_set_falloff (LrgMeshSculpt    *self,
                             LrgSculptFalloff  falloff)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail ((guint) falloff <= LRG_SCULPT_FALLOFF_CONSTANT);

	self->falloff = falloff;
}

LrgSculptFalloff
lrg_mesh_sculpt_get_falloff (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), LRG_SCULPT_FALLOFF_SMOOTH);

	return self->falloff;
}

void
lrg_mesh_sculpt_set_symmetry (LrgMeshSculpt     *self,
                              LrgSculptSymmetry  symmetry)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	self->symmetry = (LrgSculptSymmetry) (symmetry & 7);
}

LrgSculptSymmetry
lrg_mesh_sculpt_get_symmetry (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), LRG_SCULPT_SYMMETRY_NONE);

	return self->symmetry;
}

void
lrg_mesh_sculpt_set_front_only (LrgMeshSculpt *self,
                                gboolean       front_only)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	self->front_only = !!front_only;
}

gboolean
lrg_mesh_sculpt_get_front_only (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);

	return self->front_only;
}

/* ==========================================================================
 * Strokes
 * ========================================================================== */

static gfloat *
get_mask (LrgMeshSculpt *self)
{
	guint n = 0;

	if (lrg_mesh_data_get_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER, &n, NULL) == NULL || n != 1)
		return NULL;
	return lrg_mesh_data_edit_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER);
}

/* Moves all vertices of a point. */
static void
write_point (LrgMeshSculpt *self,
             guint32        point,
             const gfloat  *values)
{
	gfloat *positions = lrg_mesh_data_edit_positions (self->mesh);
	gfloat *mask = get_mask (self);
	guint32 v;

	for (v = point; v != G_MAXUINT32; v = self->next[v])
	{
		memcpy (positions + (gsize) v * 3, values, 3 * sizeof (gfloat));
		if (mask != NULL)
			mask[v] = values[3];
	}
}

void
lrg_mesh_sculpt_begin_stroke (LrgMeshSculpt *self)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (!self->in_stroke);

	self->in_stroke = TRUE;
	g_array_set_size (self->stroke, 0);
}

void
lrg_mesh_sculpt_end_stroke (LrgMeshSculpt *self)
{
	guint64 points = 0;
	guint   i;

	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (self->in_stroke);

	self->in_stroke = FALSE;
	for (i = 0; i < self->stroke->len; i++)
		self->change_of[g_array_index (self->stroke, Change, i).point] = 0;
	if (self->stroke->len == 0)
		return;
	/* a new stroke ends what could be done again */
	g_ptr_array_set_size (self->history, (gint) self->history_at);
	g_ptr_array_add (self->history, self->stroke);
	self->stroke = g_array_new (FALSE, FALSE, sizeof (Change));
	for (i = 0; i < self->history->len; i++)
		points += ((const GArray *) g_ptr_array_index (self->history, i))->len;
	while (self->history->len > MAX_UNDO || (self->history->len > 1 && points > MAX_UNDO_POINTS))
	{
		points -= ((const GArray *) g_ptr_array_index (self->history, 0))->len;
		g_ptr_array_remove_index (self->history, 0);
	}
	self->history_at = self->history->len;
}

static void
record_point (LrgMeshSculpt *self,
              guint32        point,
              const gfloat  *after)
{
	const gfloat *position = lrg_mesh_data_get_positions (self->mesh, NULL) + (gsize) point * 3;
	const gfloat *mask = get_mask (self);
	Change       *change;

	if (self->change_of[point] == 0)
	{
		Change fresh;

		fresh.point = point;
		memcpy (fresh.before, position, 3 * sizeof (gfloat));
		fresh.before[3] = mask != NULL ? mask[point] : 0.0f;
		g_array_append_val (self->stroke, fresh);
		self->change_of[point] = self->stroke->len;
	}
	change = &g_array_index (self->stroke, Change, self->change_of[point] - 1);
	memcpy (change->after, after, sizeof change->after);
}

static void
replay (LrgMeshSculpt *self,
        const GArray  *stroke,
        gboolean       back)
{
	g_autofree guint32 *points = g_new (guint32, stroke->len);
	guint               i;

	for (i = 0; i < stroke->len; i++)
	{
		const Change *change = &g_array_index (stroke, Change, i);

		points[i] = change->point;
		write_point (self, change->point, back ? change->before : change->after);
	}
	update_normals (self, points, stroke->len);
}

gboolean
lrg_mesh_sculpt_undo (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);
	g_return_val_if_fail (!self->in_stroke, FALSE);

	if (self->history_at == 0)
		return FALSE;
	replay (self, (const GArray *) g_ptr_array_index (self->history, --self->history_at), TRUE);
	return TRUE;
}

gboolean
lrg_mesh_sculpt_redo (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);
	g_return_val_if_fail (!self->in_stroke, FALSE);

	if (self->history_at >= self->history->len)
		return FALSE;
	replay (self, (const GArray *) g_ptr_array_index (self->history, self->history_at++), FALSE);
	return TRUE;
}

/* ==========================================================================
 * Brushes
 * ========================================================================== */

/* 1 at the centre, 0 at the edge. */
static gdouble
fade (LrgSculptFalloff falloff,
      gdouble          t)
{
	gdouble s = 1.0 - t;

	switch (falloff)
	{
	case LRG_SCULPT_FALLOFF_SPHERE:
		return sqrt (MAX (1.0 - t * t, 0.0));
	case LRG_SCULPT_FALLOFF_LINEAR:
		return s;
	case LRG_SCULPT_FALLOFF_SHARP:
		return s * s;
	case LRG_SCULPT_FALLOFF_CONSTANT:
		return 1.0;
	case LRG_SCULPT_FALLOFF_SMOOTH:
	default:
		return s * s * (3.0 - 2.0 * s);
	}
}

typedef struct
{
	guint32 point;
	gdouble fade;
} Touched;

/* Adds what one dab at @center does to @dabs (@dab_of finds a point's). */
static void
dab (LrgMeshSculpt *self,
     const gdouble *center,
     const gdouble *direction,
     const gfloat  *mask,
     GArray        *dabs,
     GHashTable    *dab_of)
{
	g_autoptr(GArray) touched = g_array_new (FALSE, FALSE, sizeof (Touched));
	const gfloat     *positions = lrg_mesh_data_get_positions (self->mesh, NULL);
	const guint32    *ids = self->topology->ids;
	gdouble           r = self->radius;
	gdouble           strength = self->strength;
	gdouble           normal[3] = { 0.0, 0.0, 0.0 };
	gdouble           middle[3] = { 0.0, 0.0, 0.0 };
	gdouble           total = 0.0;
	guint32           p;
	guint             i;
	gint              k;

	for (p = 0; p < self->topology->n; p++)
	{
		const gfloat *at = positions + (gsize) p * 3;
		gdouble       x = at[0] - center[0];
		gdouble       y = at[1] - center[1];
		gdouble       z = at[2] - center[2];
		gdouble       d2 = x * x + y * y + z * z;
		Touched       t;

		if (d2 >= r * r || ids[p] != p)
			continue;
		t.point = p;
		t.fade = fade (self->falloff, sqrt (d2) / r);
		g_array_append_val (touched, t);
	}

	/* the surface under the brush, which its middle knows best */
	for (i = 0; i < touched->len; i++)
	{
		const Touched *t = &g_array_index (touched, Touched, i);
		gdouble        w = t->fade * t->fade;

		for (k = 0; k < 3; k++)
		{
			normal[k] += w * self->normals[(gsize) t->point * 3 + (gsize) k];
			middle[k] += w * positions[(gsize) t->point * 3 + (gsize) k];
		}
		total += w;
	}
	if (!(total > 0.0))
		return;
	for (k = 0; k < 3; k++)
		middle[k] /= total;
	if (!_lrg_mv_normalize (normal))
		normal[0] = normal[1] = normal[2] = 0.0;
	if (self->front_only && self->brush == LRG_SCULPT_BRUSH_FLATTEN)
	{
		/* the plane of the near side only */
		gdouble front[3] = { 0.0, 0.0, 0.0 };
		gdouble sum = 0.0;

		for (i = 0; i < touched->len; i++)
		{
			const Touched *t = &g_array_index (touched, Touched, i);
			const gfloat  *n = self->normals + (gsize) t->point * 3;

			if (n[0] * normal[0] + n[1] * normal[1] + n[2] * normal[2] < 0.0)
				continue;
			for (k = 0; k < 3; k++)
				front[k] += t->fade * t->fade * positions[(gsize) t->point * 3 + (gsize) k];
			sum += t->fade * t->fade;
		}
		for (k = 0; k < 3 && sum > 0.0; k++)
			middle[k] = front[k] / sum;
	}

	for (i = 0; i < touched->len; i++)
	{
		const Touched *t = &g_array_index (touched, Touched, i);
		const gfloat  *at = positions + (gsize) t->point * 3;
		const gfloat  *own = self->normals + (gsize) t->point * 3;
		gdouble        w = t->fade * strength;
		gdouble        move[3] = { 0.0, 0.0, 0.0 };
		gdouble        paint = 0.0;
		gdouble        height;
		gdouble        size;
		gpointer       found;
		Dab           *out;

		if (self->front_only && own[0] * normal[0] + own[1] * normal[1] + own[2] * normal[2] < 0.0)
			continue;
		if (mask != NULL && self->brush != LRG_SCULPT_BRUSH_MASK)
			w *= 1.0 - CLAMP (mask[t->point], 0.0f, 1.0f);
		size = fabs (w);
		if (size <= 0.0)
			continue;
		switch (self->brush)
		{
		case LRG_SCULPT_BRUSH_DRAW:
			for (k = 0; k < 3; k++)
				move[k] = normal[k] * w * r * DAB_HEIGHT;
			break;
		case LRG_SCULPT_BRUSH_INFLATE:
			for (k = 0; k < 3; k++)
				move[k] = own[k] * w * r * DAB_HEIGHT;
			break;
		case LRG_SCULPT_BRUSH_SMOOTH:
		{
			guint32 first = self->topology->first[t->point];
			guint32 count = self->topology->first[t->point + 1] - first;
			guint32 j;

			for (j = first; j < first + count; j++)
				for (k = 0; k < 3; k++)
					move[k] += ((gdouble) positions[(gsize) self->topology->around[j] * 3 + (gsize) k] -
					            at[k]) / count * size;
			break;
		}
		case LRG_SCULPT_BRUSH_FLATTEN:
			height = 0.0;
			for (k = 0; k < 3; k++)
				height += (at[k] - middle[k]) * normal[k];
			for (k = 0; k < 3; k++)
				move[k] = -normal[k] * height * size;
			break;
		case LRG_SCULPT_BRUSH_CREASE:
			height = 0.0;
			for (k = 0; k < 3; k++)
				height += (at[k] - center[k]) * normal[k];
			for (k = 0; k < 3; k++)
				move[k] = -normal[k] * w * t->fade * r * DAB_HEIGHT +
				          (center[k] + normal[k] * height - at[k]) * size * PINCH;
			break;
		case LRG_SCULPT_BRUSH_GRAB:
			for (k = 0; k < 3; k++)
				move[k] = direction[k] * size;
			break;
		case LRG_SCULPT_BRUSH_MASK:
		default:
			paint = w;
			break;
		}

		found = g_hash_table_lookup (dab_of, GUINT_TO_POINTER (t->point + 1));
		if (found == NULL)
		{
			Dab fresh;

			memset (&fresh, 0, sizeof fresh);
			fresh.point = t->point;
			g_array_append_val (dabs, fresh);
			found = GUINT_TO_POINTER (dabs->len);
			g_hash_table_insert (dab_of, GUINT_TO_POINTER (t->point + 1), found);
		}
		out = &g_array_index (dabs, Dab, GPOINTER_TO_UINT (found) - 1);
		for (k = 0; k < 3; k++)
			out->move[k] += move[k];
		out->mask += paint;
		out->weight += size;
		out->most = MAX (out->most, size);
	}
}

guint
lrg_mesh_sculpt_apply (LrgMeshSculpt *self,
                       const gfloat  *center,
                       const gfloat  *direction)
{
	g_autoptr(GArray)     dabs = g_array_new (FALSE, FALSE, sizeof (Dab));
	g_autoptr(GHashTable) dab_of = g_hash_table_new (g_direct_hash, g_direct_equal);
	g_autofree guint32   *points = NULL;
	const gfloat         *mask;
	const gfloat         *positions;
	gboolean              alone;
	guint                 side;
	guint                 i;
	gint                  k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);
	g_return_val_if_fail (center != NULL, 0);
	g_return_val_if_fail (isfinite (center[0]) && isfinite (center[1]) && isfinite (center[2]), 0);
	g_return_val_if_fail (self->brush != LRG_SCULPT_BRUSH_GRAB || direction != NULL, 0);
	g_return_val_if_fail (direction == NULL || (isfinite (direction[0]) && isfinite (direction[1]) &&
	                                            isfinite (direction[2])), 0);

	if (self->brush == LRG_SCULPT_BRUSH_MASK && get_mask (self) == NULL)
	{
		lrg_mesh_data_remove_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER);
		lrg_mesh_data_add_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER, 1, 0.0f);
	}
	mask = get_mask (self);

	/* all sides see the same shape, so that they stay the same */
	for (side = 0; side < 8; side++)
	{
		gdouble c[3];
		gdouble d[3] = { 0.0, 0.0, 0.0 };

		if ((side & ~(guint) self->symmetry) != 0)
			continue;
		for (k = 0; k < 3; k++)
		{
			gdouble sign = (side >> k) & 1 ? -1.0 : 1.0;

			c[k] = sign * center[k];
			if (direction != NULL)
				d[k] = sign * direction[k];
		}
		dab (self, c, d, mask, dabs, dab_of);
	}
	if (dabs->len == 0)
		return 0;

	alone = !self->in_stroke;
	if (alone)
		lrg_mesh_sculpt_begin_stroke (self);
	points = g_new (guint32, dabs->len);
	positions = lrg_mesh_data_get_positions (self->mesh, NULL);
	for (i = 0; i < dabs->len; i++)
	{
		const Dab *one = &g_array_index (dabs, Dab, i);
		/* where sides overlap the brush is no stronger than one of them */
		gdouble    share = one->most / one->weight;
		gfloat     after[4];

		points[i] = one->point;
		for (k = 0; k < 3; k++)
			after[k] = (gfloat) (positions[(gsize) one->point * 3 + (gsize) k] + one->move[k] * share);
		after[3] = mask != NULL ? (gfloat) CLAMP (mask[one->point] + one->mask * share, 0.0, 1.0) : 0.0f;
		record_point (self, one->point, after);
		write_point (self, one->point, after);
	}
	if (self->brush != LRG_SCULPT_BRUSH_MASK)
		update_normals (self, points, dabs->len);
	if (alone)
		lrg_mesh_sculpt_end_stroke (self);
	return dabs->len;
}

guint
lrg_mesh_sculpt_stroke (LrgMeshSculpt *self,
                        const gfloat  *points,
                        gsize          n_floats)
{
	gboolean alone;
	gdouble  spacing;
	gdouble  whole = 0.0;
	gdouble  left = 0.0;      /* to the next dab */
	gfloat   last[3];
	guint    n = 0;
	gsize    i;
	gint     k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);
	g_return_val_if_fail (points != NULL && n_floats >= 3 && n_floats % 3 == 0, 0);

	for (i = 0; i < n_floats; i++)
	{
		g_return_val_if_fail (isfinite (points[i]), 0);

		/* at least as long as the line */
		if (i >= 3)
			whole += fabs ((gdouble) points[i] - points[i - 3]);
	}

	alone = !self->in_stroke;
	if (alone)
		lrg_mesh_sculpt_begin_stroke (self);
	spacing = MAX (self->radius * DAB_SPACING, whole / MAX_DABS);
	memcpy (last, points, sizeof last);
	if (self->brush != LRG_SCULPT_BRUSH_GRAB)
	{
		lrg_mesh_sculpt_apply (self, points, NULL);
		n++;
	}
	left = spacing;
	for (i = 3; i < n_floats; i += 3)
	{
		const gfloat *a = points + i - 3;
		const gfloat *b = points + i;
		gdouble       length = 0.0;
		gdouble       at;

		for (k = 0; k < 3; k++)
			length += ((gdouble) b[k] - a[k]) * ((gdouble) b[k] - a[k]);
		length = sqrt (length);
		if (length <= 0.0)
			continue;
		/* a grab must also arrive at the end of the line */
		for (at = left; at <= length || (self->brush == LRG_SCULPT_BRUSH_GRAB && at < length + spacing);
		     at += spacing)
		{
			gdouble t = MIN (at / length, 1.0);
			gfloat  here[3];
			gfloat  step[3];

			for (k = 0; k < 3; k++)
			{
				here[k] = (gfloat) (a[k] + ((gdouble) b[k] - a[k]) * t);
				step[k] = here[k] - last[k];
			}
			lrg_mesh_sculpt_apply (self, self->brush == LRG_SCULPT_BRUSH_GRAB ? last : here, step);
			memcpy (last, here, sizeof last);
			n++;
		}
		left = self->brush == LRG_SCULPT_BRUSH_GRAB ? spacing : at - length;
	}
	if (alone)
		lrg_mesh_sculpt_end_stroke (self);
	return n;
}

void
lrg_mesh_sculpt_clear_mask (LrgMeshSculpt *self)
{
	const gfloat *mask;
	gboolean      alone;
	guint32       p;

	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	mask = get_mask (self);
	if (mask == NULL)
		return;
	alone = !self->in_stroke;
	if (alone)
		lrg_mesh_sculpt_begin_stroke (self);
	for (p = 0; p < self->topology->n; p++)
	{
		gfloat after[4];

		if (self->topology->ids[p] != p || mask[p] == 0.0f)
			continue;
		memcpy (after, lrg_mesh_data_get_positions (self->mesh, NULL) + (gsize) p * 3, 3 * sizeof (gfloat));
		after[3] = 0.0f;
		record_point (self, p, after);
		write_point (self, p, after);
	}
	if (alone)
		lrg_mesh_sculpt_end_stroke (self);
}

gboolean
lrg_mesh_sculpt_ray_cast (LrgMeshSculpt *self,
                          const gfloat  *origin,
                          const gfloat  *direction,
                          LrgMeshPoint  *out_point)
{
	const gfloat  *positions;
	const guint32 *indices;
	gsize          n_indices;
	gsize          t;
	gdouble        d[3];
	gdouble        nearest = G_MAXDOUBLE;
	gdouble        length;
	gint           k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL && out_point != NULL, FALSE);

	memset (out_point, 0, sizeof *out_point);
	for (k = 0; k < 3; k++)
		d[k] = direction[k];
	length = sqrt (_lrg_mv_dot (d, d));
	if (!_lrg_mv_normalize (d))
		return FALSE;
	positions = lrg_mesh_data_get_positions (self->mesh, NULL);
	indices = lrg_mesh_data_get_indices (self->mesh, &n_indices);
	for (t = 0; t < n_indices; t += 3)
	{
		const gfloat *a = positions + (gsize) indices[t] * 3;
		const gfloat *b = positions + (gsize) indices[t + 1] * 3;
		const gfloat *c = positions + (gsize) indices[t + 2] * 3;
		gdouble       e1[3];
		gdouble       e2[3];
		gdouble       s[3];
		gdouble       h[3];
		gdouble       q[3];
		gdouble       det;
		gdouble       u;
		gdouble       v;
		gdouble       at;

		for (k = 0; k < 3; k++)
		{
			e1[k] = (gdouble) b[k] - a[k];
			e2[k] = (gdouble) c[k] - a[k];
			s[k] = (gdouble) origin[k] - a[k];
		}
		_lrg_mv_cross (d, e2, h);
		det = _lrg_mv_dot (e1, h);
		if (!(det > 0.0))
			continue;      /* the back, or edge on */
		u = _lrg_mv_dot (s, h) / det;
		_lrg_mv_cross (s, e1, q);
		v = _lrg_mv_dot (d, q) / det;
		at = _lrg_mv_dot (e2, q) / det;
		if (u < 0.0 || v < 0.0 || u + v > 1.0 || at < 0.0 || at >= nearest)
			continue;
		nearest = at;
		out_point->triangle = (guint) (t / 3);
		out_point->u = (gfloat) u;
		out_point->v = (gfloat) v;
	}
	if (nearest == G_MAXDOUBLE)
		return FALSE;
	{
		const guint32 *c = indices + (gsize) out_point->triangle * 3;
		gdouble        face[3];
		gdouble        smooth[3];
		gfloat         normal[4];

		_lrg_mv_triangle (positions + (gsize) c[0] * 3, positions + (gsize) c[1] * 3,
		                  positions + (gsize) c[2] * 3, face);
		_lrg_mv_normalize (face);
		lrg_mesh_data_interpolate (self->mesh, LRG_MESH_ATTRIBUTE_NORMAL, out_point->triangle, out_point->u,
		                           out_point->v, normal);
		for (k = 0; k < 3; k++)
			smooth[k] = normal[k];
		if (!_lrg_mv_normalize (smooth))
			memcpy (smooth, face, sizeof smooth);
		for (k = 0; k < 3; k++)
		{
			out_point->position[k] = (gfloat) (origin[k] + d[k] * nearest);
			out_point->normal[k] = (gfloat) smooth[k];
			out_point->face_normal[k] = (gfloat) face[k];
		}
		/* in units of the direction's length, as other rays */
		out_point->distance = (gfloat) (nearest / length);
	}
	return TRUE;
}
