/* lrg-mesh-field.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshField: distance through the BVH of an LrgMeshSurface, sign
 * through the winding number.  Far groups of triangles count as one dipole
 * (Barill et al., "Fast Winding Numbers for Soups and Clouds", 2018).
 */

#include "config.h"

#include <float.h>
#include <string.h>

#include "lrg-mesh-field.h"
#include "lrg-modelling-private.h"

#define LEAF_TRIANGLES (8)
#define MAX_DEPTH      (64)

/* a group closer than this many times its radius is opened */
#define OPENING (2.5)

typedef struct
{
	gdouble center[3];    /* area-weighted */
	gdouble normal[3];    /* sum of normal * area */
	gdouble radius;       /* farthest corner from center */
	guint32 first;        /* leaf: into order; else: the first child */
	guint32 count;        /* 0 for an inner node (children first, first + 1) */
} Group;

struct _LrgMeshField
{
	GObject         parent_instance;

	LrgMeshSurface *surface;
	const gfloat   *positions;
	const guint32  *indices;
	guint32        *order;       /* triangles, grouped */
	GArray         *groups;
};

G_DEFINE_FINAL_TYPE (LrgMeshField, lrg_mesh_field, G_TYPE_OBJECT)

static void
lrg_mesh_field_finalize (GObject *object)
{
	LrgMeshField *self = LRG_MESH_FIELD (object);

	g_clear_object (&self->surface);
	g_free (self->order);
	g_clear_pointer (&self->groups, g_array_unref);

	G_OBJECT_CLASS (lrg_mesh_field_parent_class)->finalize (object);
}

static void
lrg_mesh_field_class_init (LrgMeshFieldClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_mesh_field_finalize;
}

static void
lrg_mesh_field_init (LrgMeshField *self)
{
}

/* ==========================================================================
 * Groups
 * ========================================================================== */

static gfloat
centroid (const LrgMeshField *self,
          guint32             triangle,
          gint                axis)
{
	const guint32 *t = self->indices + (gsize) triangle * 3;

	return self->positions[(gsize) t[0] * 3 + (gsize) axis] +
	       self->positions[(gsize) t[1] * 3 + (gsize) axis] +
	       self->positions[(gsize) t[2] * 3 + (gsize) axis];
}

/* Partially sorts order[first, first + count) so that the half with the
 * lower centroids comes first. */
static void
split_middle (LrgMeshField *self,
              guint32       first,
              guint32       count,
              gint          axis)
{
	gint64 lo = first;
	gint64 hi = (gint64) first + count - 1;
	gint64 middle = (gint64) first + count / 2;

	while (lo < hi)
	{
		gfloat pivot = centroid (self, self->order[(lo + hi) / 2], axis);
		gint64 i = lo;
		gint64 j = hi;

		while (i <= j)
		{
			while (centroid (self, self->order[i], axis) < pivot)
				i++;
			while (centroid (self, self->order[j], axis) > pivot)
				j--;
			if (i <= j)
			{
				guint32 swap = self->order[i];

				self->order[i] = self->order[j];
				self->order[j] = swap;
				i++;
				j--;
			}
		}
		if (middle <= j)
			hi = j;
		else if (middle >= i)
			lo = i;
		else
			return;
	}
}

static void
measure_group (LrgMeshField *self,
               Group        *group,
               guint32       first,
               guint32       count)
{
	gdouble area = 0.0;
	gdouble plain[3] = { 0.0, 0.0, 0.0 };
	guint32 i;
	gint    c;
	gint    k;

	memset (group, 0, sizeof *group);
	for (i = first; i < first + count; i++)
	{
		const guint32 *t = self->indices + (gsize) self->order[i] * 3;
		gdouble        n[3];
		gdouble        a;

		_lrg_mv_triangle (self->positions + (gsize) t[0] * 3, self->positions + (gsize) t[1] * 3,
		                  self->positions + (gsize) t[2] * 3, n);
		a = 0.5 * sqrt (_lrg_mv_dot (n, n));
		area += a;
		for (k = 0; k < 3; k++)
		{
			gdouble mid = centroid (self, self->order[i], k) / 3.0;

			group->normal[k] += 0.5 * n[k];
			group->center[k] += mid * a;
			plain[k] += mid;
		}
	}
	for (k = 0; k < 3; k++)
		group->center[k] = area > 0.0 ? group->center[k] / area : plain[k] / count;
	for (i = first; i < first + count; i++)
		for (c = 0; c < 3; c++)
		{
			const gfloat *p = self->positions + (gsize) self->indices[(gsize) self->order[i] * 3 + (gsize) c] * 3;
			gdouble       d[3];

			for (k = 0; k < 3; k++)
				d[k] = p[k] - group->center[k];
			group->radius = MAX (group->radius, sqrt (_lrg_mv_dot (d, d)));
		}
}

static void
build_group (LrgMeshField *self,
             guint         at,
             guint32       first,
             guint32       count)
{
	Group   group;
	Group   blank;
	gfloat  lo[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
	gfloat  hi[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
	guint32 i;
	guint   children;
	gint    axis = 0;
	gint    k;

	measure_group (self, &group, first, count);
	if (count <= LEAF_TRIANGLES)
	{
		group.first = first;
		group.count = count;
		g_array_index (self->groups, Group, at) = group;
		return;
	}
	for (i = first; i < first + count; i++)
		for (k = 0; k < 3; k++)
		{
			gfloat c = centroid (self, self->order[i], k);

			lo[k] = MIN (lo[k], c);
			hi[k] = MAX (hi[k], c);
		}
	for (k = 1; k < 3; k++)
		if (hi[k] - lo[k] > hi[axis] - lo[axis])
			axis = k;
	split_middle (self, first, count, axis);
	children = self->groups->len;
	memset (&blank, 0, sizeof blank);
	g_array_append_val (self->groups, blank);
	g_array_append_val (self->groups, blank);
	group.first = children;
	g_array_index (self->groups, Group, at) = group;
	build_group (self, children, first, count / 2);
	build_group (self, children + 1, first + count / 2, count - count / 2);
}

LrgMeshField *
lrg_mesh_field_new (const LrgMeshData  *mesh,
                    GError            **error)
{
	g_autoptr(LrgMeshField) self = NULL;
	Group                   blank;
	guint                   n;
	guint                   i;

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!_lrg_modelling_check_mesh (mesh, error))
		return NULL;
	self = (LrgMeshField *) g_object_new (LRG_TYPE_MESH_FIELD, NULL);
	self->surface = lrg_mesh_surface_new (mesh, NULL, error);
	if (self->surface == NULL)
		return NULL;
	mesh = lrg_mesh_surface_get_mesh (self->surface);
	self->positions = lrg_mesh_data_get_positions (mesh, NULL);
	self->indices = lrg_mesh_data_get_indices (mesh, NULL);
	n = lrg_mesh_data_get_n_triangles (mesh);
	self->order = g_new (guint32, n);
	for (i = 0; i < n; i++)
		self->order[i] = i;
	self->groups = g_array_new (FALSE, FALSE, sizeof (Group));
	memset (&blank, 0, sizeof blank);
	g_array_append_val (self->groups, blank);
	build_group (self, 0, 0, n);
	return (LrgMeshField *) g_steal_pointer (&self);
}

/* ==========================================================================
 * Queries
 * ========================================================================== */

/* The solid angle of a triangle (Van Oosterom and Strackee). */
static gdouble
solid_angle (const gfloat *pa,
             const gfloat *pb,
             const gfloat *pc,
             const gfloat *q)
{
	gdouble a[3];
	gdouble b[3];
	gdouble c[3];
	gdouble n[3];
	gdouble la;
	gdouble lb;
	gdouble lc;
	gint    k;

	for (k = 0; k < 3; k++)
	{
		a[k] = (gdouble) pa[k] - q[k];
		b[k] = (gdouble) pb[k] - q[k];
		c[k] = (gdouble) pc[k] - q[k];
	}
	_lrg_mv_cross (b, c, n);
	la = sqrt (_lrg_mv_dot (a, a));
	lb = sqrt (_lrg_mv_dot (b, b));
	lc = sqrt (_lrg_mv_dot (c, c));
	return 2.0 * atan2 (_lrg_mv_dot (a, n),
	                    la * lb * lc + _lrg_mv_dot (a, b) * lc + _lrg_mv_dot (b, c) * la +
	                    _lrg_mv_dot (c, a) * lb);
}

gfloat
lrg_mesh_field_winding (LrgMeshField *self,
                        const gfloat *point)
{
	guint32 stack[MAX_DEPTH];
	guint   depth = 0;
	gdouble sum = 0.0;

	g_return_val_if_fail (LRG_IS_MESH_FIELD (self), 0.0f);
	g_return_val_if_fail (point != NULL, 0.0f);

	stack[depth++] = 0;
	while (depth > 0)
	{
		const Group *group = &g_array_index (self->groups, Group, stack[--depth]);
		gdouble      d[3];
		gdouble      r2;
		guint32      i;
		gint         k;

		for (k = 0; k < 3; k++)
			d[k] = group->center[k] - point[k];
		r2 = _lrg_mv_dot (d, d);
		if (r2 > OPENING * OPENING * group->radius * group->radius && r2 > 0.0)
		{
			sum += _lrg_mv_dot (d, group->normal) / (r2 * sqrt (r2));
			continue;
		}
		if (group->count == 0)
		{
			/* the tree halves its triangles: its depth is under 33 */
			stack[depth++] = group->first;
			stack[depth++] = group->first + 1;
			continue;
		}
		for (i = group->first; i < group->first + group->count; i++)
		{
			const guint32 *t = self->indices + (gsize) self->order[i] * 3;

			sum += solid_angle (self->positions + (gsize) t[0] * 3, self->positions + (gsize) t[1] * 3,
			                    self->positions + (gsize) t[2] * 3, point);
		}
	}
	return (gfloat) (sum / (4.0 * G_PI));
}

gfloat
lrg_mesh_field_distance (LrgMeshField *self,
                         const gfloat *point)
{
	LrgBakeHit hit;
	gfloat     winding;

	g_return_val_if_fail (LRG_IS_MESH_FIELD (self), G_MAXFLOAT);
	g_return_val_if_fail (point != NULL, G_MAXFLOAT);

	if (!lrg_bake_bvh_closest_point (lrg_mesh_surface_get_bvh (self->surface), point, G_MAXFLOAT, &hit))
		return G_MAXFLOAT;
	winding = fabsf (lrg_mesh_field_winding (self, point));
	/* exactly on a face inside another part: still inside, and -0 is not */
	if (winding > 0.75f)
		return -MAX (hit.t, FLT_MIN);
	return winding > 0.5f ? -hit.t : hit.t;
}

LrgMeshSurface *
lrg_mesh_field_get_surface (LrgMeshField *self)
{
	g_return_val_if_fail (LRG_IS_MESH_FIELD (self), NULL);

	return self->surface;
}

gfloat
lrg_mesh_field_func (const gfloat p[3],
                     gpointer     user_data)
{
	return lrg_mesh_field_distance ((LrgMeshField *) user_data, p);
}
