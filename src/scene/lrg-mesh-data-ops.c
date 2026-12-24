/* lrg-mesh-data-ops.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshData geometry: measuring, checking, normals and tangents,
 * winding, welding, splitting.
 *
 * Topology is found through positions, not vertex indices: two corners at
 * the same place are the same point even when a uv or normal seam split
 * the vertex (position_ids()).
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-mesh-data.h"
#include "lrg-mesh-data-private.h"
#include "../core/lrg-math3d.h"

/* ==========================================================================
 * Small vector helpers
 * ========================================================================== */

static const gfloat *
position (const LrgMeshData *self,
          guint32            vertex)
{
	return (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_POSITION] + (gsize) vertex * 3;
}

static gboolean
finite3 (const gfloat *p)
{
	return isfinite (p[0]) && isfinite (p[1]) && isfinite (p[2]);
}

static gdouble
dot3 (const gdouble *a,
      const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* Unit length in place; FALSE (and zero) for a zero or non-finite vector. */
static gboolean
normalize3 (gdouble *v)
{
	gdouble length = sqrt (dot3 (v, v));

	if (!(length > 0.0) || !isfinite (length))
	{
		v[0] = v[1] = v[2] = 0.0;
		return FALSE;
	}
	v[0] /= length;
	v[1] /= length;
	v[2] /= length;
	return TRUE;
}

/* cross (b - a, c - a): twice the area along the front normal.  Zero for a
 * triangle that is not finite. */
static void
triangle_cross (const LrgMeshData *self,
                gsize              triangle,
                gdouble           *out)
{
	const guint32 *tri = self->indices + triangle * 3;
	const gfloat  *a = position (self, tri[0]);
	const gfloat  *b = position (self, tri[1]);
	const gfloat  *c = position (self, tri[2]);
	gdouble        e1[3];
	gdouble        e2[3];
	gint           k;

	for (k = 0; k < 3; k++)
	{
		e1[k] = (gdouble) b[k] - a[k];
		e2[k] = (gdouble) c[k] - a[k];
	}
	out[0] = e1[1] * e2[2] - e1[2] * e2[1];
	out[1] = e1[2] * e2[0] - e1[0] * e2[2];
	out[2] = e1[0] * e2[1] - e1[1] * e2[0];
	if (!isfinite (out[0]) || !isfinite (out[1]) || !isfinite (out[2]))
		out[0] = out[1] = out[2] = 0.0;
}

/* The angle of @triangle at its corner @k, 0 when degenerate. */
static gdouble
corner_angle (const LrgMeshData *self,
              gsize              triangle,
              guint              k)
{
	const guint32 *tri = self->indices + triangle * 3;
	const gfloat  *p = position (self, tri[k]);
	const gfloat  *q = position (self, tri[(k + 1) % 3]);
	const gfloat  *r = position (self, tri[(k + 2) % 3]);
	gdouble        a[3];
	gdouble        b[3];
	gint           i;

	for (i = 0; i < 3; i++)
	{
		a[i] = (gdouble) q[i] - p[i];
		b[i] = (gdouble) r[i] - p[i];
	}
	if (!normalize3 (a) || !normalize3 (b))
		return 0.0;
	return acos (CLAMP (dot3 (a, b), -1.0, 1.0));
}

/* ==========================================================================
 * Topology
 * ========================================================================== */

/* Mixes 96 bits into a table slot. */
static guint32
hash3 (guint32 x,
       guint32 y,
       guint32 z)
{
	guint32 h = x * 0x9e3779b1u;

	h = ((h << 13) | (h >> 19)) ^ (y * 0x85ebca77u);
	h = ((h << 13) | (h >> 19)) ^ (z * 0xc2b2ae3du);
	h ^= h >> 16;
	h *= 0x85ebca6bu;
	h ^= h >> 13;
	h *= 0xc2b2ae35u;
	h ^= h >> 16;
	return h;
}

/* A power of two at least twice @n. */
static gsize
table_size (gsize n)
{
	gsize size = 16;

	while (size < n * 2)
		size *= 2;
	return size;
}

/* The lowest vertex at the same position, for every vertex.  Vertices that
 * are not finite stay alone. */
static guint32 *
position_ids (const LrgMeshData *self)
{
	guint32            *ids = g_new (guint32, MAX (self->n_vertices, 1));
	gsize               size = table_size (self->n_vertices);
	g_autofree guint32 *table = g_new (guint32, size);
	guint32             i;

	memset (table, 0xff, size * sizeof (guint32));
	for (i = 0; i < self->n_vertices; i++)
	{
		const gfloat *p = position (self, i);
		gfloat        key[3];
		guint32       bits[3];
		gsize         slot;

		ids[i] = i;
		if (!finite3 (p))
			continue;
		/* + 0 turns -0 into 0 */
		key[0] = p[0] + 0.0f;
		key[1] = p[1] + 0.0f;
		key[2] = p[2] + 0.0f;
		memcpy (bits, key, sizeof bits);
		slot = hash3 (bits[0], bits[1], bits[2]) & (size - 1);
		while (table[slot] != G_MAXUINT32)
		{
			const gfloat *q = position (self, table[slot]);

			if (q[0] == p[0] && q[1] == p[1] && q[2] == p[2])
			{
				ids[i] = table[slot];
				break;
			}
			slot = (slot + 1) & (size - 1);
		}
		if (table[slot] == G_MAXUINT32)
			table[slot] = i;
	}
	return ids;
}

/* One side of a triangle, between position ids. */
typedef struct
{
	guint32 lo;
	guint32 hi;
	guint32 triangle;
	guint8  side;       /* from corner side to corner side + 1 */
	guint8  forward;    /* runs from lo to hi */
} Edge;

static int
compare_edges (const void *a,
               const void *b)
{
	const Edge *x = (const Edge *) a;
	const Edge *y = (const Edge *) b;

	if (x->lo != y->lo)
		return x->lo < y->lo ? -1 : 1;
	if (x->hi != y->hi)
		return x->hi < y->hi ? -1 : 1;
	if (x->triangle != y->triangle)
		return x->triangle < y->triangle ? -1 : 1;
	return (gint) x->side - (gint) y->side;
}

/* Every triangle side, sorted so that sides of one edge are neighbours.
 * Sides without length are left out. */
static Edge *
collect_edges (const LrgMeshData *self,
               const guint32     *ids,
               gsize             *n_edges)
{
	Edge *edges = g_new (Edge, MAX (self->n_indices, 1));
	gsize n = 0;
	gsize i;

	for (i = 0; i < self->n_indices; i++)
	{
		gsize   t = i / 3;
		guint   k = (guint) (i % 3);
		guint32 from = ids[self->indices[i]];
		guint32 to = ids[self->indices[t * 3 + (k + 1) % 3]];

		if (from == to)
			continue;
		edges[n].lo = MIN (from, to);
		edges[n].hi = MAX (from, to);
		edges[n].triangle = (guint32) t;
		edges[n].side = (guint8) k;
		edges[n].forward = from < to;
		n++;
	}
	qsort (edges, n, sizeof (Edge), compare_edges);
	*n_edges = n;
	return edges;
}

/* Union-find with path halving; the lower root wins, so results do not
 * depend on the order of the unions. */
static guint32
find_root (guint32 *parent,
           guint32  i)
{
	while (parent[i] != i)
	{
		parent[i] = parent[parent[i]];
		i = parent[i];
	}
	return i;
}

static void
unite (guint32 *parent,
       guint32  a,
       guint32  b)
{
	a = find_root (parent, a);
	b = find_root (parent, b);
	if (a < b)
		parent[b] = a;
	else
		parent[a] = b;
}

/* ==========================================================================
 * Measuring and checking
 * ========================================================================== */

gboolean
lrg_mesh_data_get_bounds (const LrgMeshData *self,
                          gfloat            *out_min,
                          gfloat            *out_max)
{
	gboolean found = FALSE;
	guint    i;
	gint     k;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	memset (out_min, 0, 3 * sizeof (gfloat));
	memset (out_max, 0, 3 * sizeof (gfloat));
	for (i = 0; i < self->n_vertices; i++)
	{
		const gfloat *p = position (self, i);

		if (!finite3 (p))
			continue;
		for (k = 0; k < 3; k++)
		{
			out_min[k] = found ? MIN (out_min[k], p[k]) : p[k];
			out_max[k] = found ? MAX (out_max[k], p[k]) : p[k];
		}
		found = TRUE;
	}
	return found;
}

/* TRUE when the corners of @triangle exist (for the const measurements,
 * which skip bad triangles instead of warning). */
static gboolean
triangle_in_range (const LrgMeshData *self,
                   gsize              triangle)
{
	const guint32 *tri = self->indices + triangle * 3;

	return tri[0] < self->n_vertices && tri[1] < self->n_vertices && tri[2] < self->n_vertices;
}

gdouble
lrg_mesh_data_get_surface_area (const LrgMeshData *self)
{
	gdouble area = 0.0;
	gsize   t;

	g_return_val_if_fail (self != NULL, 0.0);

	for (t = 0; t < self->n_indices / 3; t++)
	{
		gdouble n[3];

		if (!triangle_in_range (self, t))
			continue;
		triangle_cross (self, t, n);
		area += 0.5 * sqrt (dot3 (n, n));
	}
	return area;
}

/* Six times the signed volume between @origin and @triangle. */
static gdouble
triangle_volume6 (const LrgMeshData *self,
                  gsize              triangle,
                  const gdouble     *origin)
{
	const gfloat *p = position (self, self->indices[triangle * 3]);
	gdouble       n[3];
	gdouble       d[3];
	gdouble       volume;

	triangle_cross (self, triangle, n);
	d[0] = p[0] - origin[0];
	d[1] = p[1] - origin[1];
	d[2] = p[2] - origin[2];
	volume = dot3 (d, n);
	return isfinite (volume) ? volume : 0.0;
}

gdouble
lrg_mesh_data_get_volume (const LrgMeshData *self)
{
	gdouble volume = 0.0;
	gdouble origin[3];
	gfloat  lo[3];
	gfloat  hi[3];
	gsize   t;

	g_return_val_if_fail (self != NULL, 0.0);

	/* measured from the middle: exact enough far from the origin too */
	lrg_mesh_data_get_bounds (self, lo, hi);
	origin[0] = 0.5 * ((gdouble) lo[0] + hi[0]);
	origin[1] = 0.5 * ((gdouble) lo[1] + hi[1]);
	origin[2] = 0.5 * ((gdouble) lo[2] + hi[2]);
	for (t = 0; t < self->n_indices / 3; t++)
		if (triangle_in_range (self, t))
			volume += triangle_volume6 (self, t, origin);
	return volume / 6.0;
}

/* The first value that is not finite, or @n. */
static gsize
find_not_finite (const gfloat *values,
                 gsize         n)
{
	gsize i;

	for (i = 0; i < n; i++)
		if (!isfinite (values[i]))
			break;
	return i;
}

gboolean
lrg_mesh_data_validate (const LrgMeshData  *self,
                        GError            **error)
{
	guint i;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!_lrg_mesh_data_check_indices (self, NULL, error))
		return FALSE;
	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		guint n = _lrg_mesh_attribute_components ((LrgMeshAttribute) i);
		gsize bad;

		if (self->attrs[i] == NULL || i == LRG_MESH_ATTRIBUTE_JOINTS)
			continue;
		bad = find_not_finite ((const gfloat *) self->attrs[i], (gsize) self->n_vertices * n);
		if (bad < (gsize) self->n_vertices * n)
		{
			g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_MESH_ATTRIBUTE);

			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "The %s of vertex %" G_GSIZE_FORMAT " is not finite",
			             g_enum_get_value (klass, (gint) i)->value_nick, bad / n);
			return FALSE;
		}
	}
	for (i = 0; i < self->layers->len; i++)
	{
		const LrgMeshLayer *layer = (const LrgMeshLayer *) g_ptr_array_index (self->layers, i);
		gsize               n = (gsize) self->n_vertices * layer->n_components;
		gsize               bad = find_not_finite (layer->data, n);

		if (bad < n)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "Layer \"%s\" of vertex %" G_GSIZE_FORMAT " is not finite",
			             layer->name, bad / layer->n_components);
			return FALSE;
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Removing
 * ========================================================================== */

guint
lrg_mesh_data_remove_triangles (LrgMeshData    *self,
                                const gboolean *remove,
                                gsize           n_triangles)
{
	gsize kept = 0;
	gsize t;
	guint i;

	g_return_val_if_fail (self != NULL, 0);
	g_return_val_if_fail (n_triangles == self->n_indices / 3, 0);
	g_return_val_if_fail (remove != NULL || n_triangles == 0, 0);

	for (t = 0; t < n_triangles && !remove[t]; t++)
		;
	if (t == n_triangles)
		return 0;

	_lrg_mesh_data_drop_faces (self);
	for (i = 0; i < (self->submeshes != NULL ? self->submeshes->len : 1); i++)
	{
		LrgMeshSubmesh *submesh = NULL;
		gsize           begin = 0;
		gsize           end = self->n_indices;
		gsize           first = kept;

		if (self->submeshes != NULL)
		{
			submesh = &g_array_index (self->submeshes, LrgMeshSubmesh, i);
			begin = submesh->first;
			end = submesh->first + submesh->count;
		}
		for (t = begin / 3; t < end / 3; t++)
		{
			if (remove[t])
				continue;
			memmove (self->indices + kept, self->indices + t * 3, 3 * sizeof (guint32));
			kept += 3;
		}
		if (submesh != NULL)
		{
			submesh->first = first;
			submesh->count = kept - first;
		}
	}
	self->n_indices = kept;
	return (guint) (n_triangles - kept / 3);
}

guint
lrg_mesh_data_remove_unused_vertices (LrgMeshData *self)
{
	g_autofree guint32 *new_id = NULL;
	g_autofree guint32 *source = NULL;
	guint               n = 0;
	guint               removed;
	guint               i;
	gsize               k;

	g_return_val_if_fail (self != NULL, 0);

	if (!_lrg_mesh_data_check_indices (self, G_STRFUNC, NULL))
		return 0;
	new_id = g_new0 (guint32, MAX (self->n_vertices, 1));
	for (k = 0; k < self->n_indices; k++)
		new_id[self->indices[k]] = 1;
	source = g_new (guint32, MAX (self->n_vertices, 1));
	for (i = 0; i < self->n_vertices; i++)
	{
		if (new_id[i] == 0)
			continue;
		source[n] = i;
		new_id[i] = n++;
	}
	removed = self->n_vertices - n;
	if (removed == 0)
		return 0;
	_lrg_mesh_data_drop_faces (self);
	for (k = 0; k < self->n_indices; k++)
		self->indices[k] = new_id[self->indices[k]];
	_lrg_mesh_data_gather_vertices (self, source, n);
	return removed;
}

/* Replaces values that are not finite with @fallback (per component). */
static void
repair_values (gfloat       *values,
               guint         n_vertices,
               guint         n_components,
               const gfloat *fallback)
{
	gsize i;

	for (i = 0; i < (gsize) n_vertices * n_components; i++)
		if (!isfinite (values[i]))
			values[i] = fallback[i % n_components];
}

guint
lrg_mesh_data_clean (LrgMeshData *self)
{
	static const gfloat  zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	static const gfloat  one[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	static const gfloat  first[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	g_autofree gboolean *remove = NULL;
	gsize                n_triangles;
	guint                removed;
	gsize                t;
	guint                i;

	g_return_val_if_fail (self != NULL, 0);

	n_triangles = self->n_indices / 3;
	remove = g_new0 (gboolean, MAX (n_triangles, 1));
	for (t = 0; t < n_triangles; t++)
	{
		const guint32 *tri = self->indices + t * 3;
		gdouble        n[3];

		if (!triangle_in_range (self, t))
		{
			remove[t] = TRUE;
			continue;
		}
		triangle_cross (self, t, n);
		remove[t] = tri[0] == tri[1] || tri[1] == tri[2] || tri[2] == tri[0] || !(dot3 (n, n) > 0.0);
	}
	removed = lrg_mesh_data_remove_triangles (self, remove, n_triangles);
	lrg_mesh_data_remove_unused_vertices (self);

	for (i = 1; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		const gfloat *fallback = zero;

		if (self->attrs[i] == NULL || i == LRG_MESH_ATTRIBUTE_JOINTS)
			continue;
		if (i == LRG_MESH_ATTRIBUTE_COLOR)
			fallback = one;
		else if (i == LRG_MESH_ATTRIBUTE_WEIGHTS)
			fallback = first;
		repair_values ((gfloat *) self->attrs[i], self->n_vertices,
		               _lrg_mesh_attribute_components ((LrgMeshAttribute) i), fallback);
	}
	for (i = 0; i < self->layers->len; i++)
	{
		LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (self->layers, i);
		gfloat        fallback[4];
		gint          k;

		for (k = 0; k < 4; k++)
			fallback[k] = isfinite (layer->default_value) ? layer->default_value : 0.0f;
		repair_values (layer->data, self->n_vertices, layer->n_components, fallback);
	}
	return removed;
}

/* ==========================================================================
 * Transform and winding
 * ========================================================================== */

/* Swaps the last two corners of a triangle. */
static void
reverse_triangle (LrgMeshData *self,
                  gsize        triangle)
{
	guint32 *tri = self->indices + triangle * 3;
	guint32  tmp = tri[1];

	tri[1] = tri[2];
	tri[2] = tmp;
}

static void
reverse_all (LrgMeshData *self)
{
	gsize t;

	if (self->faces_authored)
	{
		/* keeps the polygons: the flag reverses their fans */
		lrg_mesh_data_set_reverse_winding (self, !self->reverse_winding);
		return;
	}
	_lrg_mesh_data_drop_faces (self);
	for (t = 0; t < self->n_indices / 3; t++)
		reverse_triangle (self, t);
}

void
lrg_mesh_data_transform (LrgMeshData  *self,
                         const gfloat *matrix)
{
	gfloat  *positions;
	gfloat  *normals;
	gfloat  *tangents;
	gdouble  c[9];
	gdouble  det;
	guint    i;

	g_return_if_fail (self != NULL);
	g_return_if_fail (matrix != NULL);

	/* The cofactors of the upper 3x3 are its inverse transpose times the
	 * determinant: they also work for a flattening matrix.  Column major,
	 * m[column * 4 + row]. */
#define M(row, column) ((gdouble) matrix[(column) * 4 + (row)])
	c[0] = M (1, 1) * M (2, 2) - M (1, 2) * M (2, 1);
	c[1] = M (1, 2) * M (2, 0) - M (1, 0) * M (2, 2);
	c[2] = M (1, 0) * M (2, 1) - M (1, 1) * M (2, 0);
	c[3] = M (2, 1) * M (0, 2) - M (2, 2) * M (0, 1);
	c[4] = M (2, 2) * M (0, 0) - M (2, 0) * M (0, 2);
	c[5] = M (2, 0) * M (0, 1) - M (2, 1) * M (0, 0);
	c[6] = M (0, 1) * M (1, 2) - M (0, 2) * M (1, 1);
	c[7] = M (0, 2) * M (1, 0) - M (0, 0) * M (1, 2);
	c[8] = M (0, 0) * M (1, 1) - M (0, 1) * M (1, 0);
	det = M (0, 0) * c[0] + M (0, 1) * c[1] + M (0, 2) * c[2];
#undef M

	positions = (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_POSITION];
	normals = (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_NORMAL];
	tangents = (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_TANGENT];
	for (i = 0; i < self->n_vertices; i++)
	{
		gfloat *p = positions + (gsize) i * 3;
		gfloat  in[3];

		memcpy (in, p, sizeof in);
		lrg_math3d_transform_point (matrix, in, p);
		if (normals != NULL)
		{
			gfloat  *n = normals + (gsize) i * 3;
			gdouble  out[3];
			gdouble  sign = det < 0.0 ? -1.0 : 1.0;

			out[0] = sign * (c[0] * n[0] + c[1] * n[1] + c[2] * n[2]);
			out[1] = sign * (c[3] * n[0] + c[4] * n[1] + c[5] * n[2]);
			out[2] = sign * (c[6] * n[0] + c[7] * n[1] + c[8] * n[2]);
			if (normalize3 (out))
			{
				n[0] = (gfloat) out[0];
				n[1] = (gfloat) out[1];
				n[2] = (gfloat) out[2];
			}
		}
		if (tangents != NULL)
		{
			gfloat  *t = tangents + (gsize) i * 4;
			gfloat   dir[3];
			gdouble  out[3];

			memcpy (in, t, sizeof in);
			lrg_math3d_transform_direction (matrix, in, dir);
			out[0] = dir[0];
			out[1] = dir[1];
			out[2] = dir[2];
			if (normalize3 (out))
			{
				t[0] = (gfloat) out[0];
				t[1] = (gfloat) out[1];
				t[2] = (gfloat) out[2];
			}
			if (det < 0.0)
				t[3] = -t[3];
		}
	}
	if (det < 0.0)
		reverse_all (self);
}

void
lrg_mesh_data_flip (LrgMeshData *self)
{
	gfloat *normals;
	gfloat *tangents;
	gsize   i;

	g_return_if_fail (self != NULL);

	reverse_all (self);
	normals = (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_NORMAL];
	if (normals != NULL)
		for (i = 0; i < (gsize) self->n_vertices * 3; i++)
			normals[i] = -normals[i];
	/* cross (normal, tangent) changed sign, the uvs did not */
	tangents = (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_TANGENT];
	if (tangents != NULL && normals != NULL)
		for (i = 0; i < self->n_vertices; i++)
			tangents[i * 4 + 3] = -tangents[i * 4 + 3];
}

guint
lrg_mesh_data_orient_to_normals (LrgMeshData *self)
{
	const gfloat *normals;
	guint         reversed = 0;
	gsize         t;

	g_return_val_if_fail (self != NULL, 0);

	normals = (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_NORMAL];
	if (normals == NULL || !_lrg_mesh_data_check_indices (self, G_STRFUNC, NULL))
		return 0;
	for (t = 0; t < self->n_indices / 3; t++)
	{
		const guint32 *tri = self->indices + t * 3;
		gdouble        n[3];
		gdouble        facing = 0.0;
		gint           k;

		triangle_cross (self, t, n);
		for (k = 0; k < 3; k++)
		{
			const gfloat *vn = normals + (gsize) tri[k] * 3;

			facing += n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2];
		}
		if (facing < 0.0)
		{
			if (reversed == 0)
				_lrg_mesh_data_drop_faces (self);
			reverse_triangle (self, t);
			reversed++;
		}
	}
	return reversed;
}

/* A neighbour across an edge used by exactly two triangles. */
typedef struct
{
	guint32  triangle;     /* G_MAXUINT32: none */
	gboolean opposed;      /* its winding contradicts ours */
} Neighbour;

guint
lrg_mesh_data_orient_outward (LrgMeshData *self)
{
	g_autofree guint32   *ids = NULL;
	g_autofree Edge      *edges = NULL;
	g_autofree Neighbour *neighbours = NULL;
	g_autofree guint32   *queue = NULL;
	g_autofree guint8    *state = NULL;   /* 0 unseen, 1 keep, 2 reverse */
	gsize                 n_triangles;
	gsize                 n_edges;
	gsize                 i;
	gsize                 seed;
	guint                 reversed = 0;

	g_return_val_if_fail (self != NULL, 0);

	n_triangles = self->n_indices / 3;
	if (n_triangles == 0 || !_lrg_mesh_data_check_indices (self, G_STRFUNC, NULL))
		return 0;

	ids = position_ids (self);
	edges = collect_edges (self, ids, &n_edges);
	neighbours = g_new (Neighbour, self->n_indices);
	for (i = 0; i < self->n_indices; i++)
	{
		neighbours[i].triangle = G_MAXUINT32;
		neighbours[i].opposed = FALSE;
	}
	for (i = 0; i < n_edges;)
	{
		gsize end = i + 1;

		while (end < n_edges && edges[end].lo == edges[i].lo && edges[end].hi == edges[i].hi)
			end++;
		if (end - i == 2)
		{
			const Edge *a = &edges[i];
			const Edge *b = &edges[i + 1];
			gboolean    opposed = a->forward == b->forward;
			gsize       ka = (gsize) a->triangle * 3 + a->side;
			gsize       kb = (gsize) b->triangle * 3 + b->side;

			neighbours[ka].triangle = b->triangle;
			neighbours[ka].opposed = opposed;
			neighbours[kb].triangle = a->triangle;
			neighbours[kb].opposed = opposed;
		}
		i = end;
	}

	queue = g_new (guint32, n_triangles);
	state = g_new0 (guint8, n_triangles);
	for (seed = 0; seed < n_triangles; seed++)
	{
		gsize    head = 0;
		gsize    tail = 0;
		gsize    n_reverse = 0;
		gdouble  origin[3] = { 0.0, 0.0, 0.0 };
		gdouble  volume = 0.0;
		gboolean closed = TRUE;
		gboolean turn;

		if (state[seed] != 0)
			continue;
		/* flood the part, making every triangle agree with the seed */
		state[seed] = 1;
		queue[tail++] = (guint32) seed;
		while (head < tail)
		{
			guint32 t = queue[head++];
			gint    k;

			if (state[t] == 2)
				n_reverse++;
			for (k = 0; k < 3; k++)
			{
				const Neighbour *next = &neighbours[(gsize) t * 3 + (gsize) k];

				if (next->triangle == G_MAXUINT32)
				{
					closed = FALSE;
					continue;
				}
				if (state[next->triangle] != 0)
					continue;
				state[next->triangle] = next->opposed ? (guint8) (3 - state[t]) : state[t];
				queue[tail++] = next->triangle;
			}
		}

		/* then decide for the part as a whole */
		if (closed)
		{
			const gfloat *p = position (self, self->indices[seed * 3]);

			if (finite3 (p))
			{
				origin[0] = p[0];
				origin[1] = p[1];
				origin[2] = p[2];
			}
			for (i = 0; i < tail; i++)
				volume += triangle_volume6 (self, queue[i], origin) *
				          (state[queue[i]] == 2 ? -1.0 : 1.0);
		}
		turn = volume != 0.0 ? volume < 0.0 : n_reverse * 2 > tail;
		for (i = 0; i < tail; i++)
		{
			if ((state[queue[i]] == 2) == turn)
				continue;
			if (reversed == 0)
				_lrg_mesh_data_drop_faces (self);
			reverse_triangle (self, queue[i]);
			reversed++;
		}
	}
	return reversed;
}

/* ==========================================================================
 * Normals
 * ========================================================================== */

/* Unit front normal of every triangle, zero for degenerate ones. */
static gdouble *
face_normals (const LrgMeshData *self)
{
	gsize    n = self->n_indices / 3;
	gdouble *out = g_new (gdouble, MAX (n, 1) * 3);
	gsize    t;

	for (t = 0; t < n; t++)
	{
		triangle_cross (self, t, out + t * 3);
		normalize3 (out + t * 3);
	}
	return out;
}

static void
store_normal (gfloat        *normals,
              guint32        vertex,
              const gdouble *n)
{
	normals[(gsize) vertex * 3] = (gfloat) n[0];
	normals[(gsize) vertex * 3 + 1] = (gfloat) n[1];
	normals[(gsize) vertex * 3 + 2] = (gfloat) n[2];
}

void
_lrg_mesh_data_smooth_normals (LrgMeshData *self)
{
	static const gdouble  up[3] = { 0.0, 1.0, 0.0 };
	g_autofree guint32   *ids = NULL;
	g_autofree gdouble   *faces = NULL;
	g_autofree gdouble   *shared = NULL;   /* sum per position, and weight */
	g_autofree gdouble   *own = NULL;      /* sum per vertex index */
	g_autofree guint32   *any = NULL;      /* a face of each vertex */
	gfloat               *normals;
	gsize                 i;
	gint                  k;

	normals = (gfloat *) _lrg_mesh_data_ensure_attribute (self, LRG_MESH_ATTRIBUTE_NORMAL);
	if (!_lrg_mesh_data_check_indices (self, G_STRFUNC, NULL))
		return;
	ids = position_ids (self);
	faces = face_normals (self);
	shared = g_new0 (gdouble, MAX (self->n_vertices, 1) * (gsize) 4);
	own = g_new0 (gdouble, MAX (self->n_vertices, 1) * (gsize) 3);
	any = g_new (guint32, MAX (self->n_vertices, 1));
	memset (any, 0xff, self->n_vertices * sizeof (guint32));
	for (i = 0; i < self->n_indices; i++)
	{
		const gdouble *n = faces + i / 3 * 3;
		guint32        v = self->indices[i];
		gdouble        w = corner_angle (self, i / 3, (guint) (i % 3));

		if (dot3 (n, n) == 0.0)
			continue;
		for (k = 0; k < 3; k++)
		{
			shared[(gsize) ids[v] * 4 + (gsize) k] += n[k] * w;
			own[(gsize) v * 3 + (gsize) k] += n[k] * w;
		}
		shared[(gsize) ids[v] * 4 + 3] += w;
		if (any[v] == G_MAXUINT32)
			any[v] = (guint32) (i / 3);
	}
	for (i = 0; i < self->n_vertices; i++)
	{
		const gdouble *sum = shared + (gsize) ids[i] * 4;
		gdouble        n[3];

		/* Faces back to back at one place (the two sides of a leaf)
		 * cancel out: such a vertex follows only its own faces. */
		memcpy (n, sum, sizeof n);
		if (sqrt (dot3 (n, n)) <= 1e-4 * sum[3])
			memcpy (n, own + i * 3, sizeof n);
		if (!normalize3 (n))
			memcpy (n, any[i] != G_MAXUINT32 ? faces + (gsize) any[i] * 3 : up, sizeof n);
		store_normal (normals, (guint32) i, n);
	}
}

/* Groups the triangle corners around each position that are joined by
 * edges flatter than the crease; returns the group of every corner. */
static guint32 *
smoothing_groups (const LrgMeshData *self,
                  const gdouble     *faces,
                  gdouble            crease_cos)
{
	g_autofree guint32 *ids = position_ids (self);
	g_autofree Edge    *edges = NULL;
	guint32            *parent = g_new (guint32, MAX (self->n_indices, 1));
	gsize               n_edges;
	gsize               begin;
	gsize               i;

	for (i = 0; i < self->n_indices; i++)
		parent[i] = (guint32) i;
	edges = collect_edges (self, ids, &n_edges);
	for (begin = 0; begin < n_edges;)
	{
		gsize end = begin + 1;
		gsize a;
		gsize b;

		while (end < n_edges && edges[end].lo == edges[begin].lo &&
		       edges[end].hi == edges[begin].hi)
			end++;
		/* every pair around the edge; on an edge shared by very many
		 * triangles only near ones, to stay linear */
		for (a = begin; a < end; a++)
		{
			for (b = a + 1; b < end && b - a <= 8; b++)
			{
				const Edge *x = &edges[a];
				const Edge *y = &edges[b];
				gsize       x_from = (gsize) x->triangle * 3 + x->side;
				gsize       x_to = (gsize) x->triangle * 3 + (x->side + 1u) % 3u;
				gsize       y_from = (gsize) y->triangle * 3 + y->side;
				gsize       y_to = (gsize) y->triangle * 3 + (y->side + 1u) % 3u;
				const gdouble *nx = faces + (gsize) x->triangle * 3;
				const gdouble *ny = faces + (gsize) y->triangle * 3;

				if (dot3 (nx, nx) == 0.0 || dot3 (ny, ny) == 0.0 ||
				    dot3 (nx, ny) < crease_cos - 1e-6)
					continue;
				unite (parent, (guint32) (x->forward ? x_from : x_to),
				       (guint32) (y->forward ? y_from : y_to));
				unite (parent, (guint32) (x->forward ? x_to : x_from),
				       (guint32) (y->forward ? y_to : y_from));
			}
		}
		begin = end;
	}
	for (i = 0; i < self->n_indices; i++)
		parent[i] = find_root (parent, (guint32) i);
	return parent;
}

void
lrg_mesh_data_compute_normals (LrgMeshData *self,
                               gfloat       crease_angle)
{
	static const gdouble  up[3] = { 0.0, 1.0, 0.0 };
	g_autofree gdouble   *faces = NULL;
	g_autofree guint32   *groups = NULL;
	g_autofree gdouble   *sums = NULL;
	g_autofree guint32   *next = NULL;     /* chain of splits of a vertex */
	g_autofree guint8    *assigned = NULL;
	g_autofree gdouble   *chosen = NULL;   /* normal of each (new) vertex */
	g_autofree guint32   *source = NULL;   /* original of each split */
	gfloat               *normals;
	guint                 n_old;
	guint                 n_new;
	gsize                 i;
	gint                  k;

	g_return_if_fail (self != NULL);

	g_clear_pointer (&self->attrs[LRG_MESH_ATTRIBUTE_TANGENT], g_free);
	if (!_lrg_mesh_data_check_indices (self, G_STRFUNC, NULL))
		return;
	if (!(crease_angle < 180.0f))
	{
		_lrg_mesh_data_smooth_normals (self);
		return;
	}

	faces = face_normals (self);
	groups = smoothing_groups (self, faces, cos (MAX (crease_angle, 0.0f) * G_PI / 180.0));
	sums = g_new0 (gdouble, MAX (self->n_indices, 1) * 3);
	for (i = 0; i < self->n_indices; i++)
	{
		gdouble w = corner_angle (self, i / 3, (guint) (i % 3));

		for (k = 0; k < 3; k++)
			sums[(gsize) groups[i] * 3 + (gsize) k] += faces[i / 3 * 3 + (gsize) k] * w;
	}
	for (i = 0; i < self->n_indices; i++)
		if (groups[i] == i && !normalize3 (sums + i * 3))
			memcpy (sums + i * 3, faces + i / 3 * 3, 3 * sizeof (gdouble));

	/* Give each vertex the normal of its first corner; corners with
	 * another normal move to a copy.  At most one vertex per corner. */
	n_old = self->n_vertices;
	n_new = n_old;
	next = g_new (guint32, n_old + self->n_indices + 1);
	assigned = g_new0 (guint8, MAX (n_old, 1));
	chosen = g_new (gdouble, (n_old + self->n_indices + 1) * 3);
	source = g_new (guint32, MAX (self->n_indices, 1));
	for (i = 0; i < n_old; i++)
	{
		next[i] = G_MAXUINT32;
		memcpy (chosen + i * 3, up, sizeof up);
	}
	for (i = 0; i < self->n_indices; i++)
	{
		const gdouble *n = sums + (gsize) groups[i] * 3;
		guint32        origin = self->indices[i];
		guint32        v = origin;

		/* a degenerate triangle takes whatever its vertex has */
		if (dot3 (n, n) == 0.0)
			continue;
		if (!assigned[origin])
		{
			assigned[origin] = TRUE;
			memcpy (chosen + (gsize) origin * 3, n, 3 * sizeof (gdouble));
			continue;
		}
		while (dot3 (chosen + (gsize) v * 3, n) < 1.0 - 1e-7)
		{
			if (next[v] == G_MAXUINT32)
			{
				next[v] = n_new;
				source[n_new - n_old] = origin;
				next[n_new] = G_MAXUINT32;
				memcpy (chosen + (gsize) n_new * 3, n, 3 * sizeof (gdouble));
				v = n_new++;
				break;
			}
			v = next[v];
		}
		self->indices[i] = v;
	}

	if (n_new > n_old)
	{
		_lrg_mesh_data_drop_faces (self);
		_lrg_mesh_data_duplicate_vertices (self, source, n_new - n_old);
	}
	normals = (gfloat *) _lrg_mesh_data_ensure_attribute (self, LRG_MESH_ATTRIBUTE_NORMAL);
	for (i = 0; i < n_new; i++)
		store_normal (normals, (guint32) i, chosen + i * 3);
}

/* ==========================================================================
 * Tangents
 * ========================================================================== */

/* Unit direction of increasing u of a triangle, and which way its uvs
 * turn: 1 like the triangle, -1 against it, 0 when they have no area. */
static gint
triangle_tangent (const LrgMeshData *self,
                  gsize              triangle,
                  gdouble           *out_u)
{
	const guint32 *tri = self->indices + triangle * 3;
	const gfloat  *uvs = (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_UV];
	const gfloat  *a = position (self, tri[0]);
	const gfloat  *b = position (self, tri[1]);
	const gfloat  *c = position (self, tri[2]);
	const gfloat  *ta = uvs + (gsize) tri[0] * 2;
	const gfloat  *tb = uvs + (gsize) tri[1] * 2;
	const gfloat  *tc = uvs + (gsize) tri[2] * 2;
	gdouble        du1 = (gdouble) tb[0] - ta[0];
	gdouble        dv1 = (gdouble) tb[1] - ta[1];
	gdouble        du2 = (gdouble) tc[0] - ta[0];
	gdouble        dv2 = (gdouble) tc[1] - ta[1];
	gdouble        det = du1 * dv2 - du2 * dv1;
	gint           k;

	out_u[0] = out_u[1] = out_u[2] = 0.0;
	if (!isfinite (det) || det == 0.0)
		return 0;
	for (k = 0; k < 3; k++)
		out_u[k] = (((gdouble) b[k] - a[k]) * dv2 - ((gdouble) c[k] - a[k]) * dv1) / det;
	if (!normalize3 (out_u))
		return 0;
	return det > 0.0 ? 1 : -1;
}

gboolean
lrg_mesh_data_compute_tangents (LrgMeshData  *self,
                                GError      **error)
{
	g_autofree gdouble *directions = NULL; /* of each triangle */
	g_autofree gint8   *hands = NULL;      /* of each triangle */
	g_autofree gint8   *hand = NULL;       /* of each vertex */
	g_autofree guint32 *mirror = NULL;     /* its split, G_MAXUINT32: none */
	g_autofree guint32 *source = NULL;
	g_autofree gdouble *sums = NULL;
	const gfloat       *normals;
	gfloat             *tangents;
	guint               n_old;
	guint               n_added = 0;
	gsize               n_triangles;
	gsize               i;
	gint                k;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->attrs[LRG_MESH_ATTRIBUTE_UV] == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		                     "Tangents need texture coordinates");
		return FALSE;
	}
	if (!_lrg_mesh_data_check_indices (self, NULL, error))
		return FALSE;
	if (self->attrs[LRG_MESH_ATTRIBUTE_NORMAL] == NULL)
		_lrg_mesh_data_smooth_normals (self);

	n_triangles = self->n_indices / 3;
	directions = g_new (gdouble, MAX (n_triangles, 1) * 3);
	hands = g_new (gint8, MAX (n_triangles, 1));
	for (i = 0; i < n_triangles; i++)
		hands[i] = (gint8) triangle_tangent (self, i, directions + i * 3);

	/* Split vertices used by both mirrored and unmirrored uvs. */
	n_old = self->n_vertices;
	hand = g_new0 (gint8, MAX (n_old, 1));
	mirror = g_new (guint32, MAX (n_old, 1));
	memset (mirror, 0xff, n_old * sizeof (guint32));
	source = g_new (guint32, MAX (n_old, 1));
	for (i = 0; i < self->n_indices; i++)
	{
		gint8   h = hands[i / 3];
		guint32 v = self->indices[i];

		if (h == 0)
			continue;
		if (hand[v] == 0)
			hand[v] = h;
		if (hand[v] == h)
			continue;
		if (mirror[v] == G_MAXUINT32)
		{
			mirror[v] = n_old + n_added;
			source[n_added++] = v;
		}
		self->indices[i] = mirror[v];
	}
	if (n_added > 0)
	{
		_lrg_mesh_data_drop_faces (self);
		_lrg_mesh_data_duplicate_vertices (self, source, n_added);
	}

	/* Average around each vertex, then make it perpendicular. */
	sums = g_new0 (gdouble, MAX (self->n_vertices, 1) * (gsize) 4);
	for (i = 0; i < self->n_indices; i++)
	{
		const gdouble *u = directions + i / 3 * 3;
		gdouble       *sum = sums + (gsize) self->indices[i] * 4;
		gdouble        w;

		if (hands[i / 3] == 0)
			continue;
		w = corner_angle (self, i / 3, (guint) (i % 3));
		for (k = 0; k < 3; k++)
			sum[k] += u[k] * w;
		sum[3] = hands[i / 3];
	}
	normals = (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_NORMAL];
	tangents = (gfloat *) _lrg_mesh_data_ensure_attribute (self, LRG_MESH_ATTRIBUTE_TANGENT);
	for (i = 0; i < self->n_vertices; i++)
	{
		gdouble *t = sums + i * 4;
		gdouble  n[3];
		gdouble  along;

		n[0] = normals[i * 3];
		n[1] = normals[i * 3 + 1];
		n[2] = normals[i * 3 + 2];
		along = dot3 (n, t);
		for (k = 0; k < 3; k++)
			t[k] -= n[k] * along;
		if (!normalize3 (t))
		{
			/* no uv direction here: any perpendicular one */
			gdouble axis[3] = { 0.0, 0.0, 0.0 };

			axis[fabs (n[0]) < 0.9 ? 0 : 1] = 1.0;
			along = dot3 (n, axis);
			for (k = 0; k < 3; k++)
				t[k] = axis[k] - n[k] * along;
			normalize3 (t);
		}
		for (k = 0; k < 3; k++)
			tangents[i * 4 + (gsize) k] = (gfloat) t[k];
		/* glTF: the bitangent points to the top of the image, against
		 * increasing v, so unmirrored uvs (clockwise as numbers, v
		 * runs down) get w = 1 */
		tangents[i * 4 + 3] = t[3] > 0.0 ? -1.0f : 1.0f;
	}
	return TRUE;
}

/* ==========================================================================
 * Welding
 * ========================================================================== */

/* TRUE when everything but the position of two vertices is within
 * @tolerance. */
static gboolean
vertices_match (const LrgMeshData *self,
                guint32            a,
                guint32            b,
                gfloat             tolerance)
{
	guint i;
	guint k;

	for (i = 1; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		guint n = _lrg_mesh_attribute_components ((LrgMeshAttribute) i);

		if (self->attrs[i] == NULL)
			continue;
		if (i == LRG_MESH_ATTRIBUTE_JOINTS || i == LRG_MESH_ATTRIBUTE_WEIGHTS)
		{
			gsize         stride = _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);
			const guint8 *bytes = (const guint8 *) self->attrs[i];

			if (memcmp (bytes + a * stride, bytes + b * stride, stride) != 0)
				return FALSE;
			continue;
		}
		for (k = 0; k < n; k++)
		{
			const gfloat *values = (const gfloat *) self->attrs[i];

			if (!(fabsf (values[(gsize) a * n + k] - values[(gsize) b * n + k]) <= tolerance))
				return FALSE;
		}
	}
	for (i = 0; i < self->layers->len; i++)
	{
		const LrgMeshLayer *layer = (const LrgMeshLayer *) g_ptr_array_index (self->layers, i);
		guint               n = layer->n_components;

		for (k = 0; k < n; k++)
			if (!(fabsf (layer->data[(gsize) a * n + k] - layer->data[(gsize) b * n + k]) <= tolerance))
				return FALSE;
	}
	return TRUE;
}

/* The table slot of a grid cell. */
static gsize
cell_slot (const gdouble *cell,
           gsize          size)
{
	guint32 h[3];
	gint    k;

	for (k = 0; k < 3; k++)
	{
		gdouble value = cell[k] + 0.0;   /* no -0 */
		guint32 bits[2];

		memcpy (bits, &value, sizeof bits);
		h[k] = bits[0] ^ (bits[1] * 0x9e3779b1u);
	}
	return hash3 (h[0], h[1], h[2]) & (size - 1);
}

guint
lrg_mesh_data_weld (LrgMeshData *self,
                    gfloat       distance,
                    gfloat       tolerance)
{
	g_autofree guint32  *new_id = NULL;
	g_autofree guint32  *source = NULL;
	g_autofree guint32  *head = NULL;      /* of the chain of each cell slot */
	g_autofree guint32  *chain = NULL;
	g_autofree gboolean *remove = NULL;
	gdouble              cell_size;
	gdouble              limit;
	gsize                size;
	gint                 reach;
	guint                n = 0;
	guint                removed;
	guint                i;
	gsize                k;

	g_return_val_if_fail (self != NULL, 0);
	g_return_val_if_fail (distance >= 0.0f, 0);

	if (!_lrg_mesh_data_check_indices (self, G_STRFUNC, NULL))
		return 0;

	/* Keep the first vertex of each cluster in a hash grid.  Cells are as
	 * wide as the distance, so matches are in the 27 around a vertex; for
	 * equal positions the position itself is the cell. */
	limit = (gdouble) distance * distance;
	cell_size = distance;
	reach = distance > 0.0f ? 1 : 0;
	size = table_size (self->n_vertices);
	head = g_new (guint32, size);
	memset (head, 0xff, size * sizeof (guint32));
	chain = g_new (guint32, MAX (self->n_vertices, 1));
	new_id = g_new (guint32, MAX (self->n_vertices, 1));
	source = g_new (guint32, MAX (self->n_vertices, 1));
	for (i = 0; i < self->n_vertices; i++)
	{
		const gfloat *p = position (self, i);
		guint32       match = G_MAXUINT32;
		gdouble       cell[3];
		gint          x;
		gint          y;
		gint          z;

		if (!finite3 (p))
		{
			source[n] = i;
			new_id[i] = n++;
			continue;
		}
		for (k = 0; k < 3; k++)
			cell[k] = reach > 0 ? floor (p[k] / cell_size) : (gdouble) p[k];
		for (x = -reach; x <= reach; x++)
			for (y = -reach; y <= reach; y++)
				for (z = -reach; z <= reach; z++)
				{
					gdouble around[3];
					guint32 c;

					around[0] = cell[0] + x;
					around[1] = cell[1] + y;
					around[2] = cell[2] + z;
					for (c = head[cell_slot (around, size)]; c != G_MAXUINT32; c = chain[c])
					{
						const gfloat *q = position (self, c);
						gdouble       d[3];

						if (c >= match)
							continue;
						d[0] = (gdouble) p[0] - q[0];
						d[1] = (gdouble) p[1] - q[1];
						d[2] = (gdouble) p[2] - q[2];
						if (dot3 (d, d) <= limit &&
						    (tolerance < 0.0f || vertices_match (self, i, c, tolerance)))
							match = c;
					}
				}
		if (match != G_MAXUINT32)
		{
			new_id[i] = new_id[match];
			continue;
		}
		k = cell_slot (cell, size);
		chain[i] = head[k];
		head[k] = i;
		source[n] = i;
		new_id[i] = n++;
	}
	removed = self->n_vertices - n;
	if (removed == 0)
		return 0;

	_lrg_mesh_data_drop_faces (self);
	for (k = 0; k < self->n_indices; k++)
		self->indices[k] = new_id[self->indices[k]];
	_lrg_mesh_data_gather_vertices (self, source, n);

	remove = g_new (gboolean, MAX (self->n_indices / 3, 1));
	for (k = 0; k < self->n_indices / 3; k++)
	{
		const guint32 *tri = self->indices + k * 3;

		remove[k] = tri[0] == tri[1] || tri[1] == tri[2] || tri[2] == tri[0];
	}
	lrg_mesh_data_remove_triangles (self, remove, self->n_indices / 3);
	return removed;
}

/* ==========================================================================
 * Splitting
 * ========================================================================== */

/* A mesh of the given corners (indices into @self): gathers @n_source
 * vertices and takes over the submesh's name and slot. */
static LrgMeshData *
make_part (const LrgMeshData *self,
           const guint32     *source,
           guint              n_source,
           const guint32     *indices,
           gsize              n_indices,
           const gchar       *name,
           guint              slot)
{
	LrgMeshData *part = lrg_mesh_data_new ();
	guint        i;

	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		gsize         stride = _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);
		const guint8 *from = (const guint8 *) self->attrs[i];
		guint8       *to;
		gsize         k;

		if (from == NULL)
			continue;
		g_free (part->attrs[i]);
		to = (guint8 *) g_malloc_n (MAX (n_source, 1), stride);
		for (k = 0; k < n_source; k++)
			memcpy (to + k * stride, from + (gsize) source[k] * stride, stride);
		part->attrs[i] = to;
	}
	part->n_vertices = n_source;
	part->cap_vertices = n_source;
	for (i = 0; i < self->layers->len; i++)
	{
		const LrgMeshLayer *layer = (const LrgMeshLayer *) g_ptr_array_index (self->layers, i);
		gsize               n = layer->n_components;
		gfloat             *to;
		gsize               k;

		lrg_mesh_data_add_layer (part, layer->name, layer->n_components, layer->default_value);
		to = lrg_mesh_data_edit_layer (part, layer->name);
		for (k = 0; k < n_source; k++)
			memcpy (to + k * n, layer->data + (gsize) source[k] * n, n * sizeof (gfloat));
	}
	for (i = 0; i < self->slots->len; i++)
		lrg_mesh_data_set_material_slot_name (part, i, lrg_mesh_data_get_material_slot_name (self, i));
	if (name != NULL || slot != 0 || self->submeshes != NULL)
		lrg_mesh_data_begin_submesh (part, name, slot);
	lrg_mesh_data_add_indices (part, indices, n_indices);
	part->smooth = self->smooth;
	return part;
}

/* Cuts one submesh into parts of at most @max_vertices. */
static void
split_submesh (const LrgMeshData *self,
               guint              index,
               guint              max_vertices,
               guint32           *local,      /* scratch, all G_MAXUINT32 */
               GPtrArray         *out)
{
	g_autoptr(GArray) source = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray) indices = g_array_new (FALSE, FALSE, sizeof (guint32));
	const gchar      *name;
	guint             slot;
	gsize             first;
	gsize             count;
	gsize             i;
	guint             k;

	lrg_mesh_data_get_submesh (self, index, &name, &slot, &first, &count);
	for (i = first; i <= first + count; i += 3)
	{
		gboolean last = i == first + count;
		guint    fresh = 0;

		if (!last)
			for (k = 0; k < 3; k++)
				if (local[self->indices[i + k]] == G_MAXUINT32)
					fresh++;
		if (indices->len > 0 && (last || source->len + fresh > max_vertices))
		{
			g_ptr_array_add (out, make_part (self, (const guint32 *) (gpointer) source->data,
			                                 source->len,
			                                 (const guint32 *) (gpointer) indices->data,
			                                 indices->len, name, slot));
			for (k = 0; k < source->len; k++)
				local[g_array_index (source, guint32, k)] = G_MAXUINT32;
			g_array_set_size (source, 0);
			g_array_set_size (indices, 0);
		}
		if (last)
			break;
		for (k = 0; k < 3; k++)
		{
			guint32 v = self->indices[i + k];

			if (local[v] == G_MAXUINT32)
			{
				local[v] = source->len;
				g_array_append_val (source, v);
			}
			g_array_append_val (indices, local[v]);
		}
	}
}

GPtrArray *
lrg_mesh_data_split_chunks (const LrgMeshData *self,
                            guint              max_vertices)
{
	g_autofree guint32 *local = NULL;
	GPtrArray          *out;
	guint               i;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (max_vertices >= 3, NULL);

	out = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_mesh_data_free);
	if (!_lrg_mesh_data_check_indices (self, G_STRFUNC, NULL))
		return out;
	local = g_new (guint32, MAX (self->n_vertices, 1));
	memset (local, 0xff, self->n_vertices * sizeof (guint32));
	for (i = 0; i < lrg_mesh_data_get_n_submeshes (self); i++)
		split_submesh (self, i, max_vertices, local, out);
	return out;
}

LrgMeshData *
lrg_mesh_data_extract_submesh (const LrgMeshData *self,
                               guint              index)
{
	g_autofree guint32   *local = NULL;
	g_autoptr(GPtrArray)  parts = NULL;
	const gchar          *name;
	guint                 slot;

	g_return_val_if_fail (self != NULL, NULL);

	if (!lrg_mesh_data_get_submesh (self, index, &name, &slot, NULL, NULL) ||
	    !_lrg_mesh_data_check_indices (self, NULL, NULL))
		return NULL;
	parts = g_ptr_array_new ();
	local = g_new (guint32, MAX (self->n_vertices, 1));
	memset (local, 0xff, self->n_vertices * sizeof (guint32));
	split_submesh (self, index, G_MAXUINT32, local, parts);
	if (parts->len == 0)
		return make_part (self, NULL, 0, NULL, 0, name, slot);
	return (LrgMeshData *) g_ptr_array_index (parts, 0);
}
