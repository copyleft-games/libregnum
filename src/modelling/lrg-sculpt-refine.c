/* lrg-sculpt-refine.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Dynamic detail of LrgSculptCore: cutting long edges, joining the ends of
 * short ones and turning edges in thin triangles, only where asked.
 *
 * An edge that means something is a feature: the border of an open mesh, a
 * seam (uvs, hard normals), or a line between two submeshes or face sets.
 * Joining never moves a feature, except along itself where it is straight.
 */

#include "config.h"

#include <stdlib.h>
#include <string.h>

#include "lrg-sculpt-core-private.h"
#include "lrg-sculpt-topology-private.h"

/* one call changes no more edges than this */
#define MAX_CHANGES (1u << 20)

/* a joined point with more neighbours than this would make thin triangles */
#define MAX_VALENCE (16)

/* An edge waiting for its turn. */
typedef struct
{
	gdouble order;     /* the smallest first */
	guint32 a;
	guint32 b;
} Edge;

typedef struct
{
	LrgSculptCore *core;
	gdouble        center[3];
	gdouble        radius;
	gdouble        longest;
	gdouble        shortest;
	GArray        *heap;       /* Edge */
	GArray        *changed;    /* points */
	GArray        *near_a;     /* scratch */
	GArray        *near_b;
	guint          n_changes;
} Refine;

/* ==========================================================================
 * Queue
 * ========================================================================== */

static gboolean
before (const Edge *x,
        const Edge *y)
{
	if (x->order != y->order)
		return x->order < y->order;
	if (x->a != y->a)
		return x->a < y->a;
	return x->b < y->b;
}

static void
push (GArray  *heap,
      gdouble  order,
      guint32  a,
      guint32  b)
{
	Edge  edge;
	Edge *items;
	guint i;

	edge.order = order;
	edge.a = MIN (a, b);
	edge.b = MAX (a, b);
	g_array_append_val (heap, edge);
	items = (Edge *) (gpointer) heap->data;
	for (i = heap->len - 1; i > 0 && before (&edge, &items[(i - 1) / 2]); i = (i - 1) / 2)
		items[i] = items[(i - 1) / 2];
	items[i] = edge;
}

static gboolean
pop (GArray *heap,
     Edge   *out)
{
	Edge *items = (Edge *) (gpointer) heap->data;
	Edge  last;
	guint n;
	guint i = 0;

	if (heap->len == 0)
		return FALSE;
	*out = items[0];
	last = items[heap->len - 1];
	g_array_set_size (heap, heap->len - 1);
	n = heap->len;
	if (n == 0)
		return TRUE;
	for (;;)
	{
		guint child = i * 2 + 1;

		if (child >= n)
			break;
		if (child + 1 < n && before (&items[child + 1], &items[child]))
			child++;
		if (!before (&items[child], &last))
			break;
		items[i] = items[child];
		i = child;
	}
	items[i] = last;
	return TRUE;
}

/* ==========================================================================
 * Looking around
 * ========================================================================== */

static gdouble
length2 (const LrgSculptCore *core,
         guint32              a,
         guint32              b)
{
	const gfloat *p = _lrg_sculpt_core_position (core, a);
	const gfloat *q = _lrg_sculpt_core_position (core, b);
	gdouble       x = (gdouble) p[0] - q[0];
	gdouble       y = (gdouble) p[1] - q[1];
	gdouble       z = (gdouble) p[2] - q[2];

	return x * x + y * y + z * z;
}

static gboolean
is_near (const Refine *refine,
         guint32       a,
         guint32       b)
{
	return _lrg_sculpt_segment_distance2 (refine->center, _lrg_sculpt_core_position (refine->core, a),
	                                      _lrg_sculpt_core_position (refine->core, b)) <
	       refine->radius * refine->radius;
}

static inline guint32
corner_vertex (const LrgSculptCore *core,
               guint32              corner)
{
	return core->mesh->indices[corner];
}

static inline guint32
other_corner (guint32 corner,
              guint32 step)
{
	return corner / 3 * 3 + (corner + step) % 3;
}

/* The triangles at the edge @a-@b.  Up to @max corners at @a go to
 * @corners; returns how many there are.  -1 when one of them is
 * degenerate. */
static gint
edge_corners (const LrgSculptCore *core,
              guint32              a,
              guint32              b,
              guint32             *corners,
              gint                 max)
{
	gint    n = 0;
	guint32 c;

	for (c = core->first[a]; c != SC_NONE; c = core->next_corner[c])
	{
		guint32 p = _lrg_sculpt_core_corner_point (core, other_corner (c, 1));
		guint32 q = _lrg_sculpt_core_corner_point (core, other_corner (c, 2));

		if (p != b && q != b)
			continue;
		if (p == q || p == a || q == a)
			return -1;
		if (n < max)
			corners[n] = c;
		n++;
	}
	return n;
}

/* The vertices at @a and at @b of the triangle with corner @c at @a. */
static void
edge_vertices (const LrgSculptCore *core,
               guint32              c,
               guint32              b,
               guint32             *out_a,
               guint32             *out_b,
               guint32             *out_opposite)
{
	guint32 other = other_corner (c, 1);
	guint32 third = other_corner (c, 2);

	if (_lrg_sculpt_core_corner_point (core, other) != b)
	{
		guint32 swap = other;

		other = third;
		third = swap;
	}
	*out_a = corner_vertex (core, c);
	*out_b = corner_vertex (core, other);
	*out_opposite = corner_vertex (core, third);
}

static gboolean
is_feature (const LrgSculptCore *core,
            guint32              a,
            guint32              b)
{
	guint32 corners[2];
	guint32 v[2][3];
	guint32 t0;
	guint32 t1;

	if (edge_corners (core, a, b, corners, 2) != 2)
		return TRUE;
	t0 = corners[0] / 3;
	t1 = corners[1] / 3;
	edge_vertices (core, corners[0], b, &v[0][0], &v[0][1], &v[0][2]);
	edge_vertices (core, corners[1], b, &v[1][0], &v[1][1], &v[1][2]);
	return v[0][0] != v[1][0] || v[0][1] != v[1][1] || core->tri_submesh[t0] != core->tri_submesh[t1] ||
	       (core->sets != NULL && core->sets[t0] != core->sets[t1]);
}

gboolean
_lrg_sculpt_core_is_free (LrgSculptCore *self,
                          guint32        point,
                          GArray        *scratch)
{
	guint i;

	if (self->next[point] != SC_NONE || self->first[point] == SC_NONE)
		return FALSE;
	_lrg_sculpt_core_neighbours (self, point, TRUE, scratch, NULL);
	for (i = 0; i < scratch->len; i++)
		if (is_feature (self, point, g_array_index (scratch, guint32, i)))
			return FALSE;
	return TRUE;
}

static void
changed (Refine  *refine,
         guint32  point)
{
	g_array_append_val (refine->changed, point);
}

/* ==========================================================================
 * Vertices
 * ========================================================================== */

/* The skin of a vertex half way: the four strongest of both. */
static void
blend_skin (LrgMeshData *mesh,
            guint32      a,
            guint32      b,
            guint32      out)
{
	guint16 *joints = (guint16 *) mesh->attrs[LRG_MESH_ATTRIBUTE_JOINTS];
	gfloat  *weights = (gfloat *) mesh->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS];
	guint16  ids[8];
	gfloat   sums[8];
	gfloat   total = 0.0f;
	guint    n = 0;
	guint    i;
	guint    k;

	for (i = 0; i < 8; i++)
	{
		gsize  at = (gsize) (i < 4 ? a : b) * 4 + i % 4;
		gfloat w = weights[at];

		if (!(w > 0.0f))
			continue;
		for (k = 0; k < n && ids[k] != joints[at]; k++)
			;
		if (k == n)
		{
			ids[n] = joints[at];
			sums[n++] = 0.0f;
		}
		sums[k] += w;
	}
	if (n == 0)
	{
		memmove (joints + (gsize) out * 4, joints + (gsize) a * 4, 4 * sizeof (guint16));
		memmove (weights + (gsize) out * 4, weights + (gsize) a * 4, 4 * sizeof (gfloat));
		return;
	}
	memset (joints + (gsize) out * 4, 0, 4 * sizeof (guint16));
	memset (weights + (gsize) out * 4, 0, 4 * sizeof (gfloat));
	for (i = 0; i < 4 && i < n; i++)
	{
		guint   best = i;
		guint16 id;
		gfloat  sum;

		for (k = i + 1; k < n; k++)
			if (sums[k] > sums[best])
				best = k;
		id = ids[best];
		sum = sums[best];
		ids[best] = ids[i];
		sums[best] = sums[i];
		joints[(gsize) out * 4 + i] = id;
		weights[(gsize) out * 4 + i] = sum;
		total += sum;
	}
	for (i = 0; i < 4; i++)
		weights[(gsize) out * 4 + i] /= total;
}

/* Makes everything about vertex @out half way between @a and @b; @out may
 * be one of them. */
static void
blend_vertex (LrgSculptCore *core,
              guint32        a,
              guint32        b,
              guint32        out)
{
	LrgMeshData *mesh = core->mesh;
	guint        i;
	guint        k;

	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		guint   n = _lrg_mesh_attribute_components ((LrgMeshAttribute) i);
		gfloat *data = (gfloat *) mesh->attrs[i];

		if (data == NULL || i == LRG_MESH_ATTRIBUTE_JOINTS || i == LRG_MESH_ATTRIBUTE_WEIGHTS)
			continue;
		for (k = 0; k < n; k++)
			data[(gsize) out * n + k] = 0.5f * data[(gsize) a * n + k] + 0.5f * data[(gsize) b * n + k];
	}
	if (mesh->attrs[LRG_MESH_ATTRIBUTE_JOINTS] != NULL && mesh->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] != NULL)
		blend_skin (mesh, a, b, out);
	for (i = 0; i < mesh->layers->len; i++)
	{
		LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (mesh->layers, i);
		guint         n = layer->n_components;

		for (k = 0; k < n; k++)
			layer->data[(gsize) out * n + k] = 0.5f * layer->data[(gsize) a * n + k] +
			                                   0.5f * layer->data[(gsize) b * n + k];
	}
}

/* A new vertex half way between @a and @b, not yet in a chain. */
static guint32
add_vertex (LrgSculptCore *core,
            guint32        a,
            guint32        b)
{
	guint32 v = core->mesh->n_vertices;

	_lrg_sculpt_core_reserve (core, v + 1, 0);
	_lrg_sculpt_core_record_vertex (core, v);
	_lrg_mesh_data_resize_vertices (core->mesh, v + 1);
	blend_vertex (core, a, b, v);
	core->point[v] = core->group[v] = v;
	core->next[v] = SC_NONE;
	core->first[v] = SC_NONE;
	core->point_leaf[v] = SC_NONE;
	core->mark[v] = SC_NONE;
	return v;
}

/* ==========================================================================
 * Triangles
 * ========================================================================== */

/* The submeshes; none for a mesh that is all one. */
static LrgMeshSubmesh *
get_submeshes (LrgSculptCore *core,
               guint32       *n)
{
	*n = core->mesh->submeshes != NULL ? core->mesh->submeshes->len : 0;
	return *n > 0 ? (LrgMeshSubmesh *) (gpointer) core->mesh->submeshes->data : NULL;
}

/* Gives triangle @from the number @to.  Both are recorded; @to is free. */
static void
renumber_triangle (LrgSculptCore *core,
                   guint32        from,
                   guint32        to)
{
	guint32 leaf = core->tri_leaf[from];

	_lrg_sculpt_core_record_triangle (core, from);
	_lrg_sculpt_core_record_triangle (core, to);
	_lrg_sculpt_core_detach_triangle (core, from);
	memcpy (core->mesh->indices + (gsize) to * 3, core->mesh->indices + (gsize) from * 3, 3 * sizeof (guint32));
	if (core->sets != NULL)
		core->sets[to] = core->sets[from];
	core->tri_submesh[to] = core->tri_submesh[from];
	core->tri_flags[to] &= (guint8) ~SC_DEAD;
	_lrg_sculpt_core_attach_triangle (core, to, leaf);
}

/* Adds a triangle at the end of its submesh; the first triangle of every
 * later one makes room. */
static void
add_triangle (LrgSculptCore *core,
              const guint32 *v,
              guint32        submesh,
              guint32        set,
              guint32        leaf)
{
	guint32         n = (guint32) (core->mesh->n_indices / 3);
	guint32         hole = n;
	guint32         s;
	guint32         n_submeshes;
	LrgMeshSubmesh *all = get_submeshes (core, &n_submeshes);

	_lrg_sculpt_core_reserve (core, 0, n + 1);
	_lrg_sculpt_core_record_triangle (core, n);
	core->mesh->n_indices += 3;
	core->tri_leaf[n] = SC_NONE;
	core->tri_flags[n] &= (guint8) ~SC_DEAD;
	for (s = n_submeshes; all != NULL && s-- > submesh + 1; )
	{
		if (all[s].count > 0)
		{
			renumber_triangle (core, (guint32) (all[s].first / 3), hole);
			hole = (guint32) (all[s].first / 3);
		}
		all[s].first += 3;
	}
	if (all != NULL)
		all[submesh].count += 3;
	memcpy (core->mesh->indices + (gsize) hole * 3, v, 3 * sizeof (guint32));
	if (core->sets != NULL)
		core->sets[hole] = set;
	core->tri_submesh[hole] = submesh;
	_lrg_sculpt_core_attach_triangle (core, hole, leaf);
}

/* Closes the gap of a triangle that is in no list any more. */
static void
drop_triangle (LrgSculptCore *core,
               guint32        t)
{
	guint32         n = (guint32) (core->mesh->n_indices / 3);
	guint32         submesh = core->tri_submesh[t];
	guint32         hole = t;
	guint32         last;
	guint32         s;
	guint32         n_submeshes;
	LrgMeshSubmesh *all = get_submeshes (core, &n_submeshes);

	last = all != NULL ? (guint32) ((all[submesh].first + all[submesh].count) / 3 - 1) : n - 1;
	if (last != hole)
		renumber_triangle (core, last, hole);
	hole = last;
	if (all != NULL)
	{
		all[submesh].count -= 3;
		for (s = submesh + 1; s < n_submeshes; s++)
		{
			if (all[s].count > 0)
			{
				last = (guint32) ((all[s].first + all[s].count) / 3 - 1);
				if (last != hole)
					renumber_triangle (core, last, hole);
				hole = last;
			}
			all[s].first -= 3;
		}
	}
	_lrg_sculpt_core_record_triangle (core, hole);
	core->tri_flags[hole] &= (guint8) ~SC_DEAD;
	core->mesh->n_indices -= 3;
}

/* Takes triangle @t out of the mesh; its number stays until compact(). */
static void
kill_triangle (LrgSculptCore *core,
               guint32        t)
{
	_lrg_sculpt_core_record_triangle (core, t);
	_lrg_sculpt_core_detach_triangle (core, t);
	core->tri_flags[t] |= SC_DEAD;
	g_array_append_val (core->dead_triangles, t);
}

static void
kill_vertex (LrgSculptCore *core,
             guint32        v)
{
	_lrg_sculpt_core_record_vertex (core, v);
	if (core->point[v] == v)
		_lrg_sculpt_core_detach_point (core, v);
	core->vertex_flags[v] |= SC_DEAD;
	g_array_append_val (core->dead_vertices, v);
}

/* Gives vertex @from the number @to, which is free. */
static void
renumber_vertex (LrgSculptCore *core,
                 guint32        from,
                 guint32        to)
{
	LrgMeshData *mesh = core->mesh;
	guint32      head = core->point[from];
	guint32      v;
	guint32      c;
	guint        i;

	for (v = head; v != SC_NONE; v = core->next[v])
		_lrg_sculpt_core_record_vertex (core, v);
	_lrg_sculpt_core_record_vertex (core, to);
	for (c = core->first[head]; c != SC_NONE; c = core->next_corner[c])
	{
		_lrg_sculpt_core_record_triangle (core, c / 3);
		((ScLeaf *) g_ptr_array_index (core->leaves, core->tri_leaf[c / 3]))->topology_serial = core->serial;
		if (mesh->indices[c] == from)
			mesh->indices[c] = to;
	}
	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		gsize   stride = _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);
		guint8 *data = (guint8 *) mesh->attrs[i];

		if (data != NULL)
			memcpy (data + to * stride, data + from * stride, stride);
	}
	for (i = 0; i < mesh->layers->len; i++)
	{
		LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (mesh->layers, i);
		gsize         n = layer->n_components;

		memcpy (layer->data + to * n, layer->data + from * n, n * sizeof (gfloat));
	}
	core->next[to] = core->next[from];
	core->point[to] = head;
	core->group[to] = core->group[from];
	for (v = head; v != SC_NONE; v = core->next[v])
	{
		if (core->next[v] == from)
			core->next[v] = to;
		if (core->group[v] == from)
			core->group[v] = to;
	}
	if (core->group[to] == from)
		core->group[to] = to;
	if (head == from)
	{
		guint32 leaf = core->point_leaf[from];

		for (v = to; v != SC_NONE; v = core->next[v])
			core->point[v] = to;
		core->first[to] = core->first[from];
		core->first[from] = SC_NONE;
		memcpy (core->normals + (gsize) to * 3, core->normals + (gsize) from * 3, 3 * sizeof (gfloat));
		_lrg_sculpt_core_detach_point (core, from);
		_lrg_sculpt_core_attach_point (core, to, leaf);
	}
}

static int
compare_down (const void *a,
              const void *b)
{
	guint32 x = *(const guint32 *) a;
	guint32 y = *(const guint32 *) b;

	return x > y ? -1 : x < y;
}

/* Closes the gaps of everything dead. */
static void
compact (LrgSculptCore *core)
{
	guint i;

	g_array_sort (core->dead_triangles, compare_down);
	for (i = 0; i < core->dead_triangles->len; i++)
		drop_triangle (core, g_array_index (core->dead_triangles, guint32, i));
	g_array_set_size (core->dead_triangles, 0);
	g_array_sort (core->dead_vertices, compare_down);
	for (i = 0; i < core->dead_vertices->len; i++)
	{
		guint32 v = g_array_index (core->dead_vertices, guint32, i);
		guint32 last = core->mesh->n_vertices - 1;

		core->vertex_flags[v] &= (guint8) ~SC_DEAD;
		if (v != last)
			renumber_vertex (core, last, v);
		_lrg_mesh_data_resize_vertices (core->mesh, last);
	}
	g_array_set_size (core->dead_vertices, 0);
}

/* ==========================================================================
 * Cutting
 * ========================================================================== */

/* Cuts the edge @a-@b in the middle.  Returns the new point, or SC_NONE. */
static guint32
cut_edge (Refine  *refine,
          guint32  a,
          guint32  b)
{
	LrgSculptCore *core = refine->core;
	const gfloat  *p = _lrg_sculpt_core_position (core, a);
	const gfloat  *q = _lrg_sculpt_core_position (core, b);
	guint32        head = SC_NONE;
	guint32        tail = SC_NONE;
	guint32        leaf = SC_NONE;
	gboolean       apart_a = FALSE;
	gboolean       apart_b = FALSE;
	guint32        corner;
	gint           k;
	/* the pair of vertices each new vertex lies between; chains are short */
	g_autoptr(GArray) pairs = NULL;

	if (edge_corners (core, a, b, NULL, 0) <= 0)
		return SC_NONE;
	/* no room between them in floats */
	for (k = 0; k < 3; k++)
	{
		gfloat middle = 0.5f * p[k] + 0.5f * q[k];

		apart_a |= middle != p[k];
		apart_b |= middle != q[k];
	}
	if (!apart_a || !apart_b)
		return SC_NONE;

	pairs = g_array_new (FALSE, FALSE, 3 * sizeof (guint32));
	while (edge_corners (core, a, b, &corner, 1) > 0)
	{
		guint32 t = corner / 3;
		guint32 v[3];
		guint32 fresh[3];
		guint32 middle = SC_NONE;
		guint32 at_b;
		guint32 i;

		edge_vertices (core, corner, b, &v[0], &v[1], &v[2]);
		for (i = 0; i < pairs->len; i++)
		{
			const guint32 *pair = &((const guint32 *) (gpointer) pairs->data)[i * 3];

			if (pair[0] == v[0] && pair[1] == v[1])
				middle = pair[2];
		}
		if (middle == SC_NONE)
		{
			guint32 pair[3];

			middle = add_vertex (core, v[0], v[1]);
			if (head == SC_NONE)
			{
				head = middle;
				leaf = core->tri_leaf[t];
			}
			else
			{
				/* at the same place to the last bit */
				memcpy ((gfloat *) core->mesh->attrs[LRG_MESH_ATTRIBUTE_POSITION] + (gsize) middle * 3,
				        _lrg_sculpt_core_position (core, head), 3 * sizeof (gfloat));
				core->next[tail] = middle;
				core->point[middle] = head;
				for (i = 0; i < pairs->len; i++)
				{
					const guint32 *other = &((const guint32 *) (gpointer) pairs->data)[i * 3];

					if (core->group[other[0]] != core->group[v[0]] || core->group[other[1]] != core->group[v[1]])
						continue;
					core->group[middle] = core->group[other[2]];
					break;
				}
			}
			tail = middle;
			pair[0] = v[0];
			pair[1] = v[1];
			pair[2] = middle;
			g_array_append_vals (pairs, pair, 1);
		}

		/* a-b-c becomes a-m-c and m-b-c */
		_lrg_sculpt_core_record_triangle (core, t);
		memcpy (fresh, core->mesh->indices + (gsize) t * 3, sizeof fresh);
		for (at_b = t * 3; corner_vertex (core, at_b) != v[1]; at_b++)
			;
		fresh[corner % 3] = middle;
		_lrg_sculpt_core_unlink_corner (core, at_b);
		core->mesh->indices[at_b] = middle;
		_lrg_sculpt_core_link_corner (core, at_b);
		((ScLeaf *) g_ptr_array_index (core->leaves, core->tri_leaf[t]))->topology_serial = core->serial;
		add_triangle (core, fresh, core->tri_submesh[t], core->sets != NULL ? core->sets[t] : 0,
		              core->tri_leaf[t]);
		changed (refine, core->point[v[2]]);
	}
	_lrg_sculpt_core_attach_point (core, head, leaf);
	changed (refine, a);
	changed (refine, b);
	changed (refine, head);
	return head;
}

/* Puts the edges at @point that are too long on the heap. */
static void
push_long (Refine  *refine,
           guint32  point)
{
	guint i;

	_lrg_sculpt_core_neighbours (refine->core, point, TRUE, refine->near_a, NULL);
	for (i = 0; i < refine->near_a->len; i++)
	{
		guint32 other = g_array_index (refine->near_a, guint32, i);
		gdouble l2 = length2 (refine->core, point, other);

		if (l2 > refine->longest * refine->longest && is_near (refine, point, other))
			push (refine->heap, -l2, point, other);
	}
}

/* ==========================================================================
 * Joining
 * ========================================================================== */

/* The neighbours of @point over features: their number, and two of them. */
static guint
feature_neighbours (Refine       *refine,
                    guint32       point,
                    const GArray *around,
                    guint32      *out)
{
	guint n = 0;
	guint i;

	for (i = 0; i < around->len; i++)
	{
		guint32 other = g_array_index (around, guint32, i);

		if (!is_feature (refine->core, point, other))
			continue;
		if (n < 2)
			out[n] = other;
		n++;
	}
	return n;
}

/* Whether the triangles at @point stay as they are turned, and not longer
 * than allowed, when it moves to @to and @other goes. */
static gboolean
can_move (Refine       *refine,
          guint32       point,
          guint32       other,
          const gfloat *to)
{
	const LrgSculptCore *core = refine->core;
	guint32              c;

	for (c = core->first[point]; c != SC_NONE; c = core->next_corner[c])
	{
		guint32       p = _lrg_sculpt_core_corner_point (core, other_corner (c, 1));
		guint32       q = _lrg_sculpt_core_corner_point (core, other_corner (c, 2));
		const gfloat *b = _lrg_sculpt_core_position (core, p);
		const gfloat *d = _lrg_sculpt_core_position (core, q);
		gdouble       old[3];
		gdouble       now[3];
		gdouble       e1 = 0.0;
		gdouble       e2 = 0.0;
		gint          k;

		if (p == point || q == point || p == q)
			return FALSE;
		if (p == other || q == other)
			continue;
		_lrg_mv_triangle (_lrg_sculpt_core_position (core, point), b, d, old);
		_lrg_mv_triangle (to, b, d, now);
		if (!_lrg_mv_normalize (now))
			return FALSE;
		if (_lrg_mv_normalize (old) && _lrg_mv_dot (old, now) < 0.3)
			return FALSE;
		for (k = 0; k < 3; k++)
		{
			e1 += ((gdouble) b[k] - to[k]) * ((gdouble) b[k] - to[k]);
			e2 += ((gdouble) d[k] - to[k]) * ((gdouble) d[k] - to[k]);
		}
		if (MAX (e1, e2) > refine->longest * refine->longest)
			return FALSE;
	}
	return TRUE;
}

/* Whether vertex @v has a triangle that is not at the edge @a-@b. */
static gboolean
is_used_elsewhere (const LrgSculptCore *core,
                   guint32              v,
                   guint32              a,
                   guint32              b)
{
	guint32 c;

	for (c = core->first[core->point[v]]; c != SC_NONE; c = core->next_corner[c])
	{
		gboolean has_a = FALSE;
		gboolean has_b = FALSE;
		guint32  i;

		if (corner_vertex (core, c) != v)
			continue;
		for (i = 0; i < 3; i++)
		{
			has_a |= _lrg_sculpt_core_corner_point (core, c / 3 * 3 + i) == a;
			has_b |= _lrg_sculpt_core_corner_point (core, c / 3 * 3 + i) == b;
		}
		if (!has_a || !has_b)
			return TRUE;
	}
	return FALSE;
}

/* Joins @gone into @kept.  Returns FALSE, with nothing changed, when that
 * would harm the mesh. */
static gboolean
join_edge (Refine  *refine,
           guint32  kept,
           guint32  gone)
{
	LrgSculptCore *core = refine->core;
	guint32        features[2];
	guint32        corners[2];
	guint32        from[2];
	guint32        into[2];
	guint32        opposite[2];
	gfloat         to[3];
	gboolean       border_kept;
	gboolean       border_gone;
	gboolean       middle = FALSE;
	guint          n_kept;
	guint          n_gone;
	guint          common = 0;
	guint          i;
	guint          j;
	guint32        v;
	guint32        c;
	gint           n;
	gint           e;
	gint           k;

	n = edge_corners (core, kept, gone, corners, 2);
	if (n < 1 || n > 2)
		return FALSE;
	_lrg_sculpt_core_neighbours (core, kept, TRUE, refine->near_a, &border_kept);
	_lrg_sculpt_core_neighbours (core, gone, TRUE, refine->near_b, &border_gone);
	if (refine->near_a->len + refine->near_b->len > MAX_VALENCE + 4)
		return FALSE;

	/* what lies where */
	n_kept = feature_neighbours (refine, kept, refine->near_a, features);
	n_gone = feature_neighbours (refine, gone, refine->near_b, features);
	if (n_gone > 0)
	{
		const gfloat *p = _lrg_sculpt_core_position (core, gone);
		const gfloat *q;
		const gfloat *r;
		gdouble       e1[3];
		gdouble       e2[3];
		gdouble       bend;

		if (n_kept == 0)
			return FALSE;      /* the caller tries the other way round */
		/* only along a straight feature */
		if (n_gone != 2 || (features[0] != kept && features[1] != kept))
			return FALSE;
		q = _lrg_sculpt_core_position (core, features[0]);
		r = _lrg_sculpt_core_position (core, features[1]);
		for (k = 0; k < 3; k++)
		{
			e1[k] = (gdouble) q[k] - p[k];
			e2[k] = (gdouble) r[k] - p[k];
		}
		if (!_lrg_mv_normalize (e1) || !_lrg_mv_normalize (e2))
			return FALSE;
		bend = _lrg_mv_dot (e1, e2);
		if (bend > -0.95)
		{
			/* short pieces of a round line bend a lot and mean little */
			gdouble here[3] = { p[0], p[1], p[2] };

			if (bend > 0.0 || _lrg_sculpt_segment_distance2 (here, q, r) > 4e-4 * refine->longest * refine->longest)
				return FALSE;
		}
	}
	else
		middle = n_kept == 0;
	/* a chain without a feature is two sheets that touch in a point */
	if (n_gone == 0 && core->next[gone] != SC_NONE)
		return FALSE;
	if (n_kept == 0 && core->next[kept] != SC_NONE)
		return FALSE;

	/* the vertex each one at @gone becomes */
	for (e = 0; e < n; e++)
		edge_vertices (core, corners[e], gone, &into[e], &from[e], &opposite[e]);
	if (n == 2 && from[0] == from[1] && into[0] != into[1])
		return FALSE;
	for (v = gone; v != SC_NONE; v = core->next[v])
		if (v != from[0] && (n < 2 || v != from[1]))
			return FALSE;

	/* both share only the points across the edge, or two sheets would fall
	 * together */
	for (i = j = 0; i < refine->near_a->len && j < refine->near_b->len; )
	{
		guint32 x = g_array_index (refine->near_a, guint32, i);
		guint32 y = g_array_index (refine->near_b, guint32, j);

		common += x == y;
		i += x <= y;
		j += y <= x;
	}
	if (common != (guint) n)
		return FALSE;
	if (border_kept && border_gone && n != 1)
		return FALSE;
	for (e = 0; e < n; e++)
	{
		gboolean border = FALSE;

		if (n == 2 && core->point[opposite[0]] == core->point[opposite[1]])
			return FALSE;
		_lrg_sculpt_core_neighbours (core, core->point[opposite[e]], TRUE, refine->near_a, &border);
		if (refine->near_a->len <= (border ? 2u : 3u))
			return FALSE;
		if (!is_used_elsewhere (core, opposite[e], kept, gone))
			return FALSE;
		if (!is_used_elsewhere (core, into[e], kept, gone) && !is_used_elsewhere (core, from[e], kept, gone))
			return FALSE;
	}

	memcpy (to, _lrg_sculpt_core_position (core, kept), sizeof to);
	if (middle)
		for (k = 0; k < 3; k++)
			to[k] = 0.5f * to[k] + 0.5f * _lrg_sculpt_core_position (core, gone)[k];
	if (!can_move (refine, gone, kept, to) || (middle && !can_move (refine, kept, gone, to)))
		return FALSE;

	/* now it happens */
	if (middle)
	{
		_lrg_sculpt_core_record_vertex (core, kept);
		blend_vertex (core, kept, gone, kept);
	}
	for (e = 0; e < n; e++)
	{
		changed (refine, core->point[opposite[e]]);
		kill_triangle (core, corners[e] / 3);
	}
	while ((c = core->first[gone]) != SC_NONE)
	{
		guint32 old = corner_vertex (core, c);

		_lrg_sculpt_core_record_triangle (core, c / 3);
		_lrg_sculpt_core_unlink_corner (core, c);
		core->mesh->indices[c] = old == from[0] ? into[0] : into[1];
		_lrg_sculpt_core_link_corner (core, c);
		((ScLeaf *) g_ptr_array_index (core->leaves, core->tri_leaf[c / 3]))->topology_serial = core->serial;
	}
	for (v = gone; v != SC_NONE; v = core->next[v])
		kill_vertex (core, v);
	changed (refine, kept);
	return TRUE;
}

static void
push_short (Refine  *refine,
            guint32  point)
{
	guint i;

	_lrg_sculpt_core_neighbours (refine->core, point, TRUE, refine->near_a, NULL);
	for (i = 0; i < refine->near_a->len; i++)
	{
		guint32 other = g_array_index (refine->near_a, guint32, i);
		gdouble l2 = length2 (refine->core, point, other);

		if (l2 < refine->shortest * refine->shortest && is_near (refine, point, other))
			push (refine->heap, l2, point, other);
	}
}

/* ==========================================================================
 * Turning
 * ========================================================================== */

/* Cosine of the angle at @a in the triangle a, b, c. */
static gdouble
corner_cosine (const gfloat *a,
               const gfloat *b,
               const gfloat *c)
{
	gdouble e1[3];
	gdouble e2[3];
	gint    k;

	for (k = 0; k < 3; k++)
	{
		e1[k] = (gdouble) b[k] - a[k];
		e2[k] = (gdouble) c[k] - a[k];
	}
	if (!_lrg_mv_normalize (e1) || !_lrg_mv_normalize (e2))
		return 1.0;
	return _lrg_mv_dot (e1, e2);
}

/* Replaces the edge @a-@b by the other diagonal of its two triangles when
 * that makes them rounder and the surface is nearly flat there. */
static gboolean
turn_edge (Refine  *refine,
           guint32  a,
           guint32  b)
{
	LrgSculptCore *core = refine->core;
	guint32        corners[2];
	guint32        v[2][3];
	guint32        first;
	guint32        second;
	guint32        c;
	guint32        d;
	const gfloat  *pa;
	const gfloat  *pb;
	const gfloat  *pc;
	const gfloat  *pd;
	gdouble        n0[3];
	gdouble        n1[3];
	gdouble        m0[3];
	gdouble        m1[3];
	guint32        tri[2][3];
	guint32        leaves[2];
	gint           e;

	if (edge_corners (core, a, b, corners, 2) != 2 || is_feature (core, a, b))
		return FALSE;
	edge_vertices (core, corners[0], b, &v[0][0], &v[0][1], &v[0][2]);
	edge_vertices (core, corners[1], b, &v[1][0], &v[1][1], &v[1][2]);
	/* triangle 0 is a-b-c, triangle 1 is b-a-d */
	first = _lrg_sculpt_core_corner_point (core, other_corner (corners[0], 1)) == b ? 0 : 1;
	second = 1 - first;
	if (_lrg_sculpt_core_corner_point (core, other_corner (corners[second], 1)) == b)
		return FALSE;      /* turned against each other */
	c = core->point[v[first][2]];
	d = core->point[v[second][2]];
	if (c == d || edge_corners (core, c, d, NULL, 0) != 0)
		return FALSE;
	pa = _lrg_sculpt_core_position (core, a);
	pb = _lrg_sculpt_core_position (core, b);
	pc = _lrg_sculpt_core_position (core, c);
	pd = _lrg_sculpt_core_position (core, d);
	/* Delaunay: the angles across the edge together over 180 degrees */
	if (!(corner_cosine (pc, pa, pb) + corner_cosine (pd, pa, pb) < -1e-3))
		return FALSE;
	_lrg_mv_triangle (pa, pb, pc, n0);
	_lrg_mv_triangle (pb, pa, pd, n1);
	_lrg_mv_triangle (pa, pd, pc, m0);
	_lrg_mv_triangle (pd, pb, pc, m1);
	if (!_lrg_mv_normalize (m0) || !_lrg_mv_normalize (m1) || _lrg_mv_dot (m0, m1) < 0.94)
		return FALSE;
	if (_lrg_mv_normalize (n0) && (_lrg_mv_dot (n0, m0) < 0.94 || _lrg_mv_dot (n0, m1) < 0.94))
		return FALSE;
	if (_lrg_mv_normalize (n1) && (_lrg_mv_dot (n1, m0) < 0.94 || _lrg_mv_dot (n1, m1) < 0.94))
		return FALSE;
	/* a point on a border keeps two triangles, an inner one three */
	_lrg_sculpt_core_neighbours (core, a, TRUE, refine->near_a, NULL);
	_lrg_sculpt_core_neighbours (core, b, TRUE, refine->near_b, NULL);
	if (refine->near_a->len <= 3 || refine->near_b->len <= 3)
		return FALSE;

	tri[0][0] = v[0][0];
	tri[0][1] = v[second][2];
	tri[0][2] = v[first][2];
	tri[1][0] = v[second][2];
	tri[1][1] = v[0][1];
	tri[1][2] = v[first][2];
	for (e = 0; e < 2; e++)
	{
		_lrg_sculpt_core_record_triangle (core, corners[e] / 3);
		leaves[e] = core->tri_leaf[corners[e] / 3];
		_lrg_sculpt_core_detach_triangle (core, corners[e] / 3);
		memcpy (core->mesh->indices + (gsize) (corners[e] / 3) * 3, tri[e], sizeof tri[e]);
	}
	for (e = 0; e < 2; e++)
		_lrg_sculpt_core_attach_triangle (core, corners[e] / 3, leaves[e]);
	changed (refine, a);
	changed (refine, b);
	changed (refine, c);
	changed (refine, d);
	return TRUE;
}

/* ==========================================================================
 * All together
 * ========================================================================== */

/* Fills the heap with the edges of the triangles in the sphere: @which < 0
 * the short ones, > 0 the long ones, 0 all by number. */
static void
gather_edges (Refine *refine,
              gint    which)
{
	g_autoptr(GArray)    tris = g_array_new (FALSE, FALSE, sizeof (guint32));
	const LrgSculptCore *core = refine->core;
	guint                i;
	guint32              k;

	g_array_set_size (refine->heap, 0);
	_lrg_sculpt_core_find_triangles (refine->core, refine->center, refine->radius, tris);
	for (i = 0; i < tris->len; i++)
		for (k = 0; k < 3; k++)
		{
			guint32 corner = g_array_index (tris, guint32, i) * 3 + k;
			guint32 a = _lrg_sculpt_core_corner_point (core, corner);
			guint32 b = _lrg_sculpt_core_corner_point (core, other_corner (corner, 1));
			gdouble l2 = length2 (core, a, b);

			if (a == b)
				continue;
			if ((which > 0 && !(l2 > refine->longest * refine->longest)) ||
			    (which < 0 && !(l2 < refine->shortest * refine->shortest)) || !is_near (refine, a, b))
				continue;
			push (refine->heap, which > 0 ? -l2 : which < 0 ? l2 : 0.0, a, b);
		}
}

guint
_lrg_sculpt_core_refine (LrgSculptCore *self,
                         const gdouble *center,
                         gdouble        radius,
                         gdouble        longest,
                         gdouble        shortest,
                         guint          max_vertices)
{
	Refine refine;
	Edge   edge;
	guint  first_changes;
	guint  i;
	guint  n;

	g_return_val_if_fail (self->edit != NULL, 0);
	g_return_val_if_fail (longest > 0.0 && shortest < longest, 0);

	memset (&refine, 0, sizeof refine);
	refine.core = self;
	memcpy (refine.center, center, sizeof refine.center);
	refine.radius = radius;
	refine.longest = longest;
	refine.shortest = shortest;
	refine.heap = g_array_new (FALSE, FALSE, sizeof (Edge));
	refine.changed = g_array_new (FALSE, FALSE, sizeof (guint32));
	refine.near_a = g_array_new (FALSE, FALSE, sizeof (guint32));
	refine.near_b = g_array_new (FALSE, FALSE, sizeof (guint32));
	/* a triangle is at most half a vertex; numbers must not run out */
	max_vertices = MIN (max_vertices, self->max_vertices > 0 ? self->max_vertices : G_MAXUINT32 / 8);
	self->serial++;

	gather_edges (&refine, 1);
	while (refine.n_changes < MAX_CHANGES && self->mesh->n_vertices < max_vertices && pop (refine.heap, &edge))
	{
		guint32 middle;

		if (length2 (self, edge.a, edge.b) != -edge.order)
			continue;
		middle = cut_edge (&refine, edge.a, edge.b);
		if (middle == SC_NONE)
			continue;
		refine.n_changes++;
		push_long (&refine, middle);
	}
	if (shortest > 0.0)
	{
		first_changes = refine.n_changes;
		gather_edges (&refine, -1);
		while (refine.n_changes - first_changes < MAX_CHANGES && pop (refine.heap, &edge))
		{
			guint32 kept = edge.a;

			if ((self->vertex_flags[edge.a] | self->vertex_flags[edge.b]) & SC_DEAD ||
			    length2 (self, edge.a, edge.b) != edge.order)
				continue;
			if (!join_edge (&refine, edge.a, edge.b))
			{
				if (!join_edge (&refine, edge.b, edge.a))
					continue;
				kept = edge.b;
			}
			refine.n_changes++;
			push_short (&refine, kept);
		}
	}
	if (refine.n_changes > 0)
	{
		first_changes = refine.n_changes;
		gather_edges (&refine, 0);
		n = refine.heap->len * 2;
		while (refine.n_changes - first_changes < n && pop (refine.heap, &edge))
			refine.n_changes += turn_edge (&refine, edge.a, edge.b);

		/* normals while the numbers still hold, then close the gaps */
		for (i = n = 0; i < refine.changed->len; i++)
		{
			guint32 p = g_array_index (refine.changed, guint32, i);

			if (!(self->vertex_flags[p] & SC_DEAD))
				g_array_index (refine.changed, guint32, n++) = p;
		}
		_lrg_sculpt_core_moved (self, (const guint32 *) (gpointer) refine.changed->data, n);
		compact (self);
		/* now, not at the end of the stroke: what is drawn meanwhile has 16
		 * bit indices for each leaf */
		_lrg_sculpt_core_split_leaves (self);
		self->topology_changed = TRUE;
	}
	g_array_unref (refine.heap);
	g_array_unref (refine.changed);
	g_array_unref (refine.near_a);
	g_array_unref (refine.near_b);
	return refine.n_changes;
}
