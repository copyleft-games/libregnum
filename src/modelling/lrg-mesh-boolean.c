/* lrg-mesh-boolean.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lrg_mesh_data_boolean_exact(): union, difference and intersection of
 * closed meshes that keep their triangles.
 *
 * The method is that of Julian Smith, "Towards robust inexact geometric
 * computation" (Cambridge, 2009), as also used by the Manifold library.
 * Whether an edge of one mesh goes through a triangle of the other is not
 * asked with one geometric test, which rounding could make contradict its
 * neighbours.  It is put together from smaller questions, down to "is this
 * vertex left of that one", and every part of the meshes that shares a
 * question gets the same answer.  So the result is closed however things are
 * rounded.  Things at exactly the same place count as a hair apart, moved
 * along the normals of the first mesh: outwards for a union, inwards
 * otherwise, which joins faces that touch and leaves no skins between them.
 *
 * Names: P is the first mesh, Q the second.  A shadow or a crossing of a
 * thing of a dimensions with one of b dimensions is called ab: 01 is a
 * vertex and an edge, 11 two edges, 02 a vertex and a triangle, 12 an edge
 * and a triangle, 03 a vertex and a whole mesh.
 */

#include "config.h"

#include <float.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-mesh-modify.h"
#include "lrg-modelling-private.h"
#include "../scene/lrg-mesh-data-private.h"

#define NONE (G_MAXUINT32)

/* An empty array has no memory, which qsort() must not be given. */
static void
sort_array (GArray *array,
            int   (*compare) (const void *, const void *))
{
	if (array->len > 1)
		qsort (array->data, array->len, g_array_get_element_size (array), compare);
}

/* A closed mesh as half edges: number h runs from start[h] to the start of
 * the next corner of its triangle, h / 3; pair[h] is the same edge the other
 * way round. */
typedef struct
{
	guint    n_points;
	guint    n_edges;        /* 3 for each triangle */
	gdouble *points;         /* 3 */
	gdouble *normals;        /* 3 for each point, smooth */
	guint32 *start;
	guint32 *pair;
	guint32 *source;         /* the triangle of the mesh */
	guint32 *order;          /* of the triangles in the tree */
	gdouble *boxes;          /* 6 for each node of the tree */
	guint    n_leaves;       /* a power of two */
} Solid;

typedef struct
{
	const Solid *p;
	const Solid *q;
	gdouble      expand;     /* 1 or -1: which way P grows a hair */
} Pair;

/* An edge going through a triangle. */
typedef struct
{
	guint32 edge;
	guint32 tri;
	gint    x;
	gdouble at[3];
} Crossing;

#define TREE_LEAF (4)

static inline guint32
next_edge (guint32 h)
{
	return h % 3 == 2 ? h - 2 : h + 1;
}

static inline guint32
edge_end (const Solid *solid,
          guint32      h)
{
	return solid->start[next_edge (h)];
}

static inline gboolean
is_forward (const Solid *solid,
            guint32      h)
{
	guint32 a = solid->start[h];
	guint32 b = edge_end (solid, h);

	return a < b || (a == b && h < solid->pair[h]);
}

static void
solid_free (Solid *solid)
{
	if (solid == NULL)
		return;
	g_free (solid->points);
	g_free (solid->normals);
	g_free (solid->start);
	g_free (solid->pair);
	g_free (solid->source);
	g_free (solid->order);
	g_free (solid->boxes);
	g_free (solid);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Solid, solid_free)

/* ==========================================================================
 * A tree of boxes
 * ========================================================================== */

typedef struct
{
	gdouble at;
	guint32 tri;
} Place;

static int
compare_places (const void *a,
                const void *b)
{
	const Place *x = (const Place *) a;
	const Place *y = (const Place *) b;

	if (x->at != y->at)
		return x->at < y->at ? -1 : 1;
	return x->tri < y->tri ? -1 : x->tri > y->tri;
}

static void
grow (gdouble       *box,
      const gdouble *other)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		box[k] = MIN (box[k], other[k]);
		box[3 + k] = MAX (box[3 + k], other[3 + k]);
	}
}

static void
tri_box (const Solid *solid,
         guint32      t,
         gdouble     *box)
{
	gint c;
	gint k;

	for (k = 0; k < 3; k++)
	{
		box[k] = G_MAXDOUBLE;
		box[3 + k] = -G_MAXDOUBLE;
	}
	for (c = 0; c < 3; c++)
	{
		const gdouble *p = solid->points + (gsize) solid->start[t * 3 + (guint32) c] * 3;

		for (k = 0; k < 3; k++)
		{
			box[k] = MIN (box[k], p[k]);
			box[3 + k] = MAX (box[3 + k], p[k]);
		}
	}
}

/* Triangles [first, last) under @node, cut in halves along the longest side
 * until there are few. */
static void
build_tree (Solid  *solid,
            Place  *places,
            guint   node,
            guint   first,
            guint   last,
            guint   n_leaves)
{
	gdouble *box = solid->boxes + (gsize) node * 6;
	guint    i;
	gint     k;
	gint     axis = 0;

	for (k = 0; k < 3; k++)
	{
		box[k] = G_MAXDOUBLE;
		box[3 + k] = -G_MAXDOUBLE;
	}
	for (i = first; i < last; i++)
	{
		gdouble other[6];

		tri_box (solid, solid->order[i], other);
		grow (box, other);
	}
	if (node >= n_leaves || first >= last)
	{
		if (node < n_leaves)
		{
			build_tree (solid, places, node * 2, first, first, n_leaves);
			build_tree (solid, places, node * 2 + 1, first, first, n_leaves);
		}
		return;
	}
	for (k = 1; k < 3; k++)
		if (box[3 + k] - box[k] > box[3 + axis] - box[axis])
			axis = k;
	for (i = first; i < last; i++)
	{
		gdouble other[6];

		tri_box (solid, solid->order[i], other);
		places[i].at = other[axis] + other[3 + axis];
		places[i].tri = solid->order[i];
	}
	qsort (places + first, last - first, sizeof (Place), compare_places);
	for (i = first; i < last; i++)
		solid->order[i] = places[i].tri;
	i = first + (last - first) / 2;
	build_tree (solid, places, node * 2, first, i, n_leaves);
	build_tree (solid, places, node * 2 + 1, i, last, n_leaves);
}

/* The triangles whose boxes touch @box, in the order of the tree. */
static void
find_boxes (const Solid   *solid,
            const gdouble *box,
            GArray        *out)
{
	/* the range of a node follows from the way the halves were made */
	struct { guint node; guint first; guint last; } stack[64];
	guint n = 1;

	g_array_set_size (out, 0);
	stack[0].node = 1;
	stack[0].first = 0;
	stack[0].last = solid->n_edges / 3;
	while (n > 0)
	{
		guint          node = stack[--n].node;
		guint          first = stack[n].first;
		guint          last = stack[n].last;
		const gdouble *own = solid->boxes + (gsize) node * 6;
		guint          middle;

		if (first >= last || own[0] > box[3] || own[3] < box[0] || own[1] > box[4] || own[4] < box[1] ||
		    own[2] > box[5] || own[5] < box[2])
			continue;
		if (node >= solid->n_leaves)
		{
			for (; first < last; first++)
			{
				gdouble other[6];

				tri_box (solid, solid->order[first], other);
				if (!(other[0] > box[3] || other[3] < box[0] || other[1] > box[4] || other[4] < box[1] ||
				      other[2] > box[5] || other[5] < box[2]))
					g_array_append_val (out, solid->order[first]);
			}
			continue;
		}
		middle = first + (last - first) / 2;
		stack[n].node = node * 2 + 1;
		stack[n].first = middle;
		stack[n++].last = last;
		stack[n].node = node * 2;
		stack[n].first = first;
		stack[n++].last = middle;
	}
}

/* ==========================================================================
 * From a mesh
 * ========================================================================== */

typedef struct
{
	guint64 key;
	guint32 h;
	guint32 back;
} EdgeKey;

static int
compare_edges (const void *a,
               const void *b)
{
	const EdgeKey *x = (const EdgeKey *) a;
	const EdgeKey *y = (const EdgeKey *) b;

	if (x->key != y->key)
		return x->key < y->key ? -1 : 1;
	if (x->back != y->back)
		return x->back < y->back ? -1 : 1;
	return x->h < y->h ? -1 : x->h > y->h;
}

static Solid *
solid_new (const LrgMeshData  *mesh,
           const gchar        *which,
           GError            **error)
{
	g_autoptr(Solid)    solid = NULL;
	g_autofree guint32 *ids = NULL;
	g_autofree guint32 *numbers = NULL;
	g_autofree EdgeKey *keys = NULL;
	g_autofree Place   *places = NULL;
	const gfloat       *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const guint32      *indices;
	gsize               n_indices;
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	guint32             i;
	guint32             end;
	guint               t;
	gint                k;

	if (!_lrg_modelling_check_mesh (mesh, error))
		return NULL;
	solid = g_new0 (Solid, 1);
	ids = _lrg_modelling_position_ids (mesh);
	numbers = g_new (guint32, n);
	memset (numbers, 0xff, n * sizeof (guint32));
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	solid->points = g_new (gdouble, (gsize) n * 3);
	solid->start = g_new (guint32, n_indices);
	solid->source = g_new (guint32, n_indices / 3);
	for (i = 0; i < n_indices; i += 3)
	{
		guint32 v[3];

		for (k = 0; k < 3; k++)
			v[k] = ids[indices[i + (guint32) k]];
		/* two corners at one place: its edges cancel out */
		if (v[0] == v[1] || v[1] == v[2] || v[2] == v[0])
			continue;
		solid->source[solid->n_edges / 3] = i / 3;
		for (k = 0; k < 3; k++)
		{
			if (numbers[v[k]] == NONE)
			{
				numbers[v[k]] = solid->n_points;
				solid->points[(gsize) solid->n_points * 3] = positions[(gsize) v[k] * 3];
				solid->points[(gsize) solid->n_points * 3 + 1] = positions[(gsize) v[k] * 3 + 1];
				solid->points[(gsize) solid->n_points * 3 + 2] = positions[(gsize) v[k] * 3 + 2];
				solid->n_points++;
			}
			solid->start[solid->n_edges++] = numbers[v[k]];
		}
	}

	/* pairs */
	keys = g_new (EdgeKey, MAX (solid->n_edges, 1));
	solid->pair = g_new (guint32, MAX (solid->n_edges, 1));
	for (i = 0; i < solid->n_edges; i++)
	{
		guint32 a = solid->start[i];
		guint32 b = edge_end (solid, i);

		keys[i].key = _lrg_modelling_edge_key (a, b);
		keys[i].h = i;
		keys[i].back = a > b;
	}
	qsort (keys, solid->n_edges, sizeof (EdgeKey), compare_edges);
	for (i = 0; i < solid->n_edges; i = end)
	{
		guint32 half = i;

		for (end = i; end < solid->n_edges && keys[end].key == keys[i].key; end++)
			half += !keys[end].back;
		if ((half - i) * 2 != end - i)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "the %s mesh does not enclose a volume: an edge has %u triangles one way round and %u the other",
			             which, half - i, end - half);
			return NULL;
		}
		for (; half < end; i++, half++)
		{
			solid->pair[keys[i].h] = keys[half].h;
			solid->pair[keys[half].h] = keys[i].h;
		}
	}

	/* normals */
	solid->normals = g_new0 (gdouble, (gsize) MAX (solid->n_points, 1) * 3);
	for (i = 0; i < solid->n_edges; i++)
	{
		const gdouble *a = solid->points + (gsize) solid->start[i] * 3;
		const gdouble *b = solid->points + (gsize) edge_end (solid, i) * 3;
		const gdouble *c = solid->points + (gsize) solid->start[next_edge (next_edge (i))] * 3;
		gdouble        e1[3];
		gdouble        e2[3];
		gdouble        face[3];
		gdouble        angle;

		for (k = 0; k < 3; k++)
		{
			e1[k] = b[k] - a[k];
			e2[k] = c[k] - a[k];
		}
		_lrg_mv_cross (e1, e2, face);
		if (!_lrg_mv_normalize (face) || !_lrg_mv_normalize (e1) || !_lrg_mv_normalize (e2))
			continue;
		angle = acos (CLAMP (_lrg_mv_dot (e1, e2), -1.0, 1.0));
		for (k = 0; k < 3; k++)
			solid->normals[(gsize) solid->start[i] * 3 + (gsize) k] += face[k] * angle;
	}

	/* the tree */
	t = solid->n_edges / 3;
	solid->n_leaves = 1;
	while (solid->n_leaves * TREE_LEAF < t)
		solid->n_leaves *= 2;
	solid->order = g_new (guint32, MAX (t, 1));
	for (i = 0; i < t; i++)
		solid->order[i] = i;
	solid->boxes = g_new0 (gdouble, (gsize) solid->n_leaves * 2 * 6);
	places = g_new (Place, MAX (t, 1));
	build_tree (solid, places, 1, 0, t, solid->n_leaves);
	return (Solid *) g_steal_pointer (&solid);
}

/* ==========================================================================
 * Shadows
 * ========================================================================== */

/* The place on the line from @a to @b where the first coordinate is @x: the
 * other two.  Exact at both ends. */
static void
interpolate (const gdouble *a,
             const gdouble *b,
             gdouble        x,
             gdouble       *out)
{
	gdouble  left = x - a[0];
	gdouble  right = x - b[0];
	gboolean use_left = fabs (left) < fabs (right);
	gdouble  share = (use_left ? left : right) / (b[0] - a[0]);
	gint     k;

	for (k = 0; k < 2; k++)
	{
		if (!isfinite (share))
			out[k] = a[1 + k];
		else
			out[k] = (use_left ? a[1 + k] : b[1 + k]) + share * (b[1 + k] - a[1 + k]);
	}
}

/* Where two lines over the same first coordinate meet in the second:
 * @out is x, y and the third coordinates of both. */
static void
intersect (const gdouble *pl,
           const gdouble *pr,
           const gdouble *ql,
           const gdouble *qr,
           gdouble       *out)
{
	gdouble  left = ql[1] - pl[1];
	gdouble  right = qr[1] - pr[1];
	gboolean use_left = fabs (left) < fabs (right);
	gdouble  share = (use_left ? left : right) / (left - right);
	gdouble  p = pr[1] - pl[1];
	gdouble  q = qr[1] - ql[1];
	gboolean use_p = fabs (p) < fabs (q);

	if (!isfinite (share))
		share = 0.0;
	out[0] = (use_left ? pl[0] : pr[0]) + share * (pr[0] - pl[0]);
	out[1] = (use_left ? (use_p ? pl[1] : ql[1]) : (use_p ? pr[1] : qr[1])) + share * (use_p ? p : q);
	out[2] = (use_left ? pl[2] : pr[2]) + share * (pr[2] - pl[2]);
	out[3] = (use_left ? ql[2] : qr[2]) + share * (qr[2] - ql[2]);
}

/* Whether p is before q; at the same place @way decides. */
static inline gboolean
shadows (gdouble p,
         gdouble q,
         gdouble way)
{
	return p == q ? way < 0.0 : p < q;
}

static inline gdouble
distance2 (const gdouble *a,
           const gdouble *b)
{
	gdouble x = a[0] - b[0];
	gdouble y = a[1] - b[1];
	gdouble z = a[2] - b[2];

	return x * x + y * y + z * z;
}

/* Vertex @v and edge @e of the other mesh; with @reverse the vertex is one
 * of Q.  Gives the y and z of the edge at the x of the vertex; the result
 * is whether the edge passes beyond the vertex there (with a sign for its
 * direction).  FALSE when they are not over each other in x. */
static gboolean
shadow01 (const Pair *pair,
          guint32     v,
          guint32     e,
          gboolean    reverse,
          gint       *out_s,
          gdouble    *out_yz)
{
	const Solid   *own = reverse ? pair->q : pair->p;
	const Solid   *other = reverse ? pair->p : pair->q;
	const gdouble *normals = pair->p->normals;
	guint32        from = other->start[e];
	guint32        to = edge_end (other, e);
	const gdouble *at = own->points + (gsize) v * 3;
	const gdouble *a = other->points + (gsize) from * 3;
	const gdouble *b = other->points + (gsize) to * 3;
	gint           s;

	if (reverse)
		s = (gint) shadows (a[0], at[0], pair->expand * normals[(gsize) from * 3]) -
		    (gint) shadows (b[0], at[0], pair->expand * normals[(gsize) to * 3]);
	else
		s = (gint) shadows (at[0], b[0], pair->expand * normals[(gsize) v * 3]) -
		    (gint) shadows (at[0], a[0], pair->expand * normals[(gsize) v * 3]);
	*out_s = s;
	if (s == 0)
		return FALSE;
	interpolate (a, b, at[0], out_yz);
	if (reverse)
	{
		gdouble way = distance2 (a, at) < distance2 (b, at) ? normals[(gsize) from * 3 + 1]
		                                                    : normals[(gsize) to * 3 + 1];

		if (!shadows (out_yz[0], at[1], pair->expand * way))
			*out_s = 0;
	}
	else if (!shadows (at[1], out_yz[0], pair->expand * normals[(gsize) v * 3 + 1]))
		*out_s = 0;
	return TRUE;
}

/* Edges @p of P and @q of Q, seen along z: x, y and both z where they
 * cross.  FALSE when they do not. */
static gboolean
shadow11 (const Pair *pair,
          guint32     p,
          guint32     q,
          gint       *out_s,
          gdouble    *out_xyzz)
{
	guint32  ends_p[2];
	guint32  ends_q[2];
	gdouble  on_p[2][3];
	gdouble  on_q[2][3];
	gboolean shadow = FALSE;
	gint     s = 0;
	gint     n = 0;
	gint     i;

	ends_p[0] = pair->p->start[p];
	ends_p[1] = edge_end (pair->p, p);
	ends_q[0] = pair->q->start[q];
	ends_q[1] = edge_end (pair->q, q);
	for (i = 0; i < 4; i++)
	{
		gboolean reverse = i >= 2;
		gint     one;
		gdouble  yz[2];

		if (!(reverse ? shadow01 (pair, ends_q[i - 2], p, TRUE, &one, yz)
		              : shadow01 (pair, ends_p[i], q, FALSE, &one, yz)))
			continue;
		s += one * (i % 2 == 0 ? -1 : 1);
		if (n < 2 && (n == 0 || (one != 0) != shadow))
		{
			gdouble *own = reverse ? on_q[n] : on_p[n];
			gdouble *other = reverse ? on_p[n] : on_q[n];

			shadow = one != 0;
			memcpy (own, reverse ? pair->q->points + (gsize) ends_q[i - 2] * 3
			                     : pair->p->points + (gsize) ends_p[i] * 3, 3 * sizeof (gdouble));
			other[0] = own[0];
			other[1] = yz[0];
			other[2] = yz[1];
			n++;
		}
	}
	*out_s = s;
	if (s == 0 || n < 2)
	{
		*out_s = 0;
		return FALSE;
	}
	intersect (on_p[0], on_p[1], on_q[0], on_q[1], out_xyzz);
	{
		const gdouble *a = pair->p->points + (gsize) ends_p[0] * 3;
		const gdouble *b = pair->p->points + (gsize) ends_p[1] * 3;
		guint32        near = distance2 (a, out_xyzz) < distance2 (b, out_xyzz) ? ends_p[0] : ends_p[1];

		if (!shadows (out_xyzz[2], out_xyzz[3], pair->expand * pair->p->normals[(gsize) near * 3 + 2]))
			*out_s = 0;
	}
	return TRUE;
}

/* Vertex @v and triangle @t of the other mesh, seen along z: the z of the
 * triangle over the vertex.  With @forward the vertex is one of P. */
static gboolean
shadow02 (const Pair *pair,
          guint32     v,
          guint32     t,
          gboolean    forward,
          gint       *out_s,
          gdouble    *out_z)
{
	const Solid   *own = forward ? pair->p : pair->q;
	const Solid   *other = forward ? pair->q : pair->p;
	const gdouble *at = own->points + (gsize) v * 3;
	gdouble        lines[2][3];
	gdouble        z[2];
	gdouble        nearest = G_MAXDOUBLE;
	guint32        near = 0;
	gboolean       shadow = FALSE;
	gint           s = 0;
	gint           n = 0;
	guint32        i;

	for (i = t * 3; i < t * 3 + 3; i++)
	{
		gboolean ahead = is_forward (other, i);
		guint32  e = ahead ? i : other->pair[i];
		gint     one;
		gdouble  yz[2];

		if (!forward)
		{
			guint32 from = other->start[e];
			gdouble d = distance2 (at, other->points + (gsize) from * 3);

			if (d < nearest)
			{
				nearest = d;
				near = from;
			}
		}
		if (!shadow01 (pair, v, e, !forward, &one, yz))
			continue;
		s += one * (forward == ahead ? -1 : 1);
		if (n < 2 && (n == 0 || (one != 0) != shadow))
		{
			shadow = one != 0;
			lines[n][0] = yz[0];
			lines[n][1] = lines[n][2] = yz[1];
			n++;
		}
	}
	*out_s = s;
	if (s == 0 || n < 2)
	{
		*out_s = 0;
		return FALSE;
	}
	interpolate (lines[0], lines[1], at[1], z);
	*out_z = z[1];
	if (forward ? !shadows (at[2], z[1], pair->expand * pair->p->normals[(gsize) v * 3 + 2])
	            : !shadows (z[1], at[2], pair->expand * pair->p->normals[(gsize) near * 3 + 2]))
		*out_s = 0;
	return TRUE;
}

/* Edge @e (a forward one) and triangle @t of the other mesh.  With @forward
 * the edge is one of P.  How often it goes through, and where. */
static gint
crossing12 (const Pair *pair,
            guint32     e,
            guint32     t,
            gboolean    forward,
            gdouble    *out)
{
	const Solid *own = forward ? pair->p : pair->q;
	const Solid *other = forward ? pair->q : pair->p;
	gdouble      low[2][3];       /* x, z and y */
	gdouble      high[2][3];
	gdouble      met[4];
	gboolean     shadow = FALSE;
	gint         x = 0;
	gint         n = 0;
	guint32      i;

	for (i = 0; i < 2; i++)
	{
		guint32 v = i == 0 ? own->start[e] : edge_end (own, e);
		gint    s;
		gdouble z;

		if (!shadow02 (pair, v, t, forward, &s, &z))
			continue;
		x += s * ((i == 0) == forward ? 1 : -1);
		if (n < 2 && (n == 0 || (s != 0) != shadow))
		{
			const gdouble *at = own->points + (gsize) v * 3;

			shadow = s != 0;
			low[n][0] = high[n][0] = at[0];
			low[n][1] = at[2];
			low[n][2] = high[n][2] = at[1];
			high[n][1] = z;
			n++;
		}
	}
	for (i = t * 3; i < t * 3 + 3; i++)
	{
		gboolean ahead = is_forward (other, i);
		guint32  f = ahead ? i : other->pair[i];
		gint     s;
		gdouble  xyzz[4];

		if (!shadow11 (pair, forward ? e : f, forward ? f : e, &s, xyzz))
			continue;
		x -= s * (ahead ? 1 : -1);
		if (n < 2 && (n == 0 || (s != 0) != shadow))
		{
			shadow = s != 0;
			low[n][0] = high[n][0] = xyzz[0];
			low[n][2] = high[n][2] = xyzz[1];
			low[n][1] = forward ? xyzz[2] : xyzz[3];
			high[n][1] = forward ? xyzz[3] : xyzz[2];
			n++;
		}
	}
	if (x == 0 || n < 2)
		return 0;
	intersect (low[0], low[1], high[0], high[1], met);
	out[0] = met[0];
	out[1] = met[2];
	out[2] = met[1];
	return x;
}

/* ==========================================================================
 * All crossings, and what is inside
 * ========================================================================== */

typedef struct
{
	const Pair *pair;
	gboolean    forward;
	gsize       grain;
	GArray    **found;       /* Crossing, one list for each piece */
} CrossingJob;

static void
find_crossings (gsize    first,
                gsize    last,
                gpointer user_data)
{
	const CrossingJob *job = (const CrossingJob *) user_data;
	const Solid       *own = job->forward ? job->pair->p : job->pair->q;
	const Solid       *other = job->forward ? job->pair->q : job->pair->p;
	g_autoptr(GArray)  near = g_array_new (FALSE, FALSE, sizeof (guint32));
	gsize              h;
	guint              i;

	for (h = first; h < last; h++)
	{
		const gdouble *a;
		const gdouble *b;
		gdouble        box[6];
		GArray       **list = &job->found[h / job->grain];
		gint           k;

		if (!is_forward (own, (guint32) h))
			continue;
		a = own->points + (gsize) own->start[h] * 3;
		b = own->points + (gsize) edge_end (own, (guint32) h) * 3;
		for (k = 0; k < 3; k++)
		{
			box[k] = MIN (a[k], b[k]);
			box[3 + k] = MAX (a[k], b[k]);
		}
		find_boxes (other, box, near);
		for (i = 0; i < near->len; i++)
		{
			Crossing one;

			one.edge = (guint32) h;
			one.tri = g_array_index (near, guint32, i);
			one.x = crossing12 (job->pair, one.edge, one.tri, job->forward, one.at);
			if (one.x == 0)
				continue;
			if (*list == NULL)
				*list = g_array_new (FALSE, FALSE, sizeof (Crossing));
			g_array_append_val (*list, one);
		}
	}
}

static GArray *
get_crossings (const Pair *pair,
               gboolean    forward)
{
	const Solid        *own = forward ? pair->p : pair->q;
	GArray             *all = g_array_new (FALSE, FALSE, sizeof (Crossing));
	g_autofree GArray **found = NULL;
	CrossingJob         job;
	gsize               n;
	gsize               i;

	job.pair = pair;
	job.forward = forward;
	job.grain = 3072;
	n = own->n_edges / job.grain + 1;
	job.found = found = g_new0 (GArray *, n);
	_lrg_modelling_parallel (own->n_edges, job.grain, _lrg_modelling_n_threads (0), find_crossings, &job);
	for (i = 0; i < n; i++)
		if (found[i] != NULL)
		{
			g_array_append_vals (all, found[i]->data, found[i]->len);
			g_array_unref (found[i]);
		}
	return all;
}

static guint32
find_root (guint32 *parents,
           guint32  i)
{
	while (parents[i] != i)
		i = parents[i] = parents[parents[i]];
	return i;
}

/* How often every vertex is inside the other mesh.  Vertices joined by
 * edges that go through nothing are all the same, so one of them is asked. */
static gint *
get_windings (const Pair   *pair,
              gboolean      forward,
              const GArray *crossings)
{
	const Solid        *own = forward ? pair->p : pair->q;
	const Solid        *other = forward ? pair->q : pair->p;
	gint               *windings = g_new0 (gint, MAX (own->n_points, 1));
	g_autofree guint32 *parents = g_new (guint32, MAX (own->n_points, 1));
	g_autofree guint8  *cut = g_new0 (guint8, MAX (own->n_edges, 1));
	g_autoptr(GArray)   near = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint32             i;
	guint               j;

	for (i = 0; i < crossings->len; i++)
		cut[g_array_index (crossings, Crossing, i).edge] = TRUE;
	for (i = 0; i < own->n_points; i++)
		parents[i] = i;
	for (i = 0; i < own->n_edges; i++)
		if (is_forward (own, i) && !cut[i])
		{
			guint32 a = find_root (parents, own->start[i]);
			guint32 b = find_root (parents, edge_end (own, i));

			parents[MAX (a, b)] = MIN (a, b);
		}
	for (i = 0; i < own->n_points; i++)
	{
		const gdouble *at = own->points + (gsize) i * 3;
		gdouble        box[6];

		if (find_root (parents, i) != i)
		{
			/* a root is the lowest of its group */
			windings[i] = windings[find_root (parents, i)];
			continue;
		}
		box[0] = box[3] = at[0];
		box[1] = box[4] = at[1];
		box[2] = -G_MAXDOUBLE;
		box[5] = G_MAXDOUBLE;
		find_boxes (other, box, near);
		for (j = 0; j < near->len; j++)
		{
			gint    s;
			gdouble z;

			if (shadow02 (pair, i, g_array_index (near, guint32, j), forward, &s, &z))
				windings[i] += forward ? s : -s;
		}
	}
	return windings;
}

/* ==========================================================================
 * Putting the result together
 * ========================================================================== */

/* An end of a piece of an edge. */
typedef struct
{
	gdouble at;
	guint32 vertex;
	guint32 number;    /* keeps equal places in order */
	guint32 is_start;
} EdgeEnd;

/* An end on the line where triangle @p meets triangle @q. */
typedef struct
{
	guint32 p;
	guint32 q;
	EdgeEnd end;
} NewEnd;

/* An edge of a face of the result; its other half belongs to another face. */
typedef struct
{
	guint32 face;
	guint32 from;
	guint32 to;
} FaceEdge;

typedef struct
{
	const Solid *p;
	const Solid *q;
	GArray      *points;      /* 3 gdouble */
	guint32     *vertex_p;    /* the first of its copies in the result */
	guint32     *vertex_q;
	gint        *in_p;        /* how many copies, negative turned round */
	gint        *in_q;
	GArray      *edges;       /* FaceEdge; faces of Q come after those of P */
} Result;

static int
compare_ends (const void *a,
              const void *b)
{
	const EdgeEnd *x = (const EdgeEnd *) a;
	const EdgeEnd *y = (const EdgeEnd *) b;

	if (x->is_start != y->is_start)
		return x->is_start ? -1 : 1;
	if (x->at != y->at)
		return x->at < y->at ? -1 : 1;
	return x->number < y->number ? -1 : x->number > y->number;
}

static void
add_edge (Result  *result,
          guint32  left,
          guint32  right,
          guint32  from,
          guint32  to)
{
	FaceEdge edge;

	edge.face = left;
	edge.from = from;
	edge.to = to;
	g_array_append_val (result->edges, edge);
	edge.face = right;
	edge.from = to;
	edge.to = from;
	g_array_append_val (result->edges, edge);
}

/* Joins starts with ends in the order they lie on the line. */
static void
pair_up (Result  *result,
         EdgeEnd *ends,
         guint    n,
         guint32  left,
         guint32  right)
{
	guint i;

	for (i = 0; i < n; i++)
		ends[i].number = i;
	qsort (ends, n, sizeof (EdgeEnd), compare_ends);
	/* there are as many of both, or the windings would contradict the
	 * crossings, which they cannot */
	for (i = 0; i < n / 2; i++)
		if (ends[i].vertex != ends[i + n / 2].vertex)
			add_edge (result, left, right, ends[i].vertex, ends[i + n / 2].vertex);
}

static inline const gdouble *
result_point (const Result *result,
              guint32       v)
{
	return &((const gdouble *) (gpointer) result->points->data)[(gsize) v * 3];
}

/* The edges of one mesh, cut where crossings are and without what is not
 * wanted.  @crossings are sorted by edge; vertices[i] is the first vertex
 * made for crossing i. */
static void
add_old_edges (Result        *result,
               gboolean       forward,
               const GArray  *crossings,
               const guint32 *vertices,
               gint           sign)
{
	const Solid       *own = forward ? result->p : result->q;
	const gint        *in = forward ? result->in_p : result->in_q;
	const guint32     *map = forward ? result->vertex_p : result->vertex_q;
	guint32            offset = forward ? 0 : result->p->n_edges / 3;
	g_autoptr(GArray)  ends = g_array_new (FALSE, FALSE, sizeof (EdgeEnd));
	guint32            h;
	guint              c = 0;
	gint               j;

	for (h = 0; h < own->n_edges; h++)
	{
		guint32        a = own->start[h];
		guint32        b = edge_end (own, h);
		guint32        left = offset + h / 3;
		guint32        right = offset + own->pair[h] / 3;
		gdouble        along[3];
		EdgeEnd        end;
		gint           k;

		if (!is_forward (own, h))
			continue;
		if (c >= crossings->len || g_array_index (crossings, Crossing, c).edge != h)
		{
			/* whole or not at all */
			for (j = 0; j < ABS (in[a]); j++)
			{
				if (in[a] > 0)
					add_edge (result, left, right, map[a] + (guint32) j, map[b] + (guint32) j);
				else
					add_edge (result, left, right, map[b] + (guint32) j, map[a] + (guint32) j);
			}
			continue;
		}
		g_array_set_size (ends, 0);
		for (k = 0; k < 3; k++)
			along[k] = own->points[(gsize) b * 3 + (gsize) k] - own->points[(gsize) a * 3 + (gsize) k];
		memset (&end, 0, sizeof end);
		for (; c < crossings->len && g_array_index (crossings, Crossing, c).edge == h; c++)
		{
			gint x = sign * g_array_index (crossings, Crossing, c).x;

			end.is_start = x < 0;
			for (j = 0; j < ABS (x); j++)
			{
				end.vertex = vertices[c] + (guint32) j;
				end.at = _lrg_mv_dot (result_point (result, end.vertex), along);
				g_array_append_val (ends, end);
			}
		}
		for (k = 0; k < 2; k++)
		{
			guint32 v = k == 0 ? a : b;

			end.is_start = (in[v] > 0) == (k == 0);
			for (j = 0; j < ABS (in[v]); j++)
			{
				end.vertex = map[v] + (guint32) j;
				end.at = _lrg_mv_dot (result_point (result, end.vertex), along);
				g_array_append_val (ends, end);
			}
		}
		pair_up (result, (EdgeEnd *) (gpointer) ends->data, ends->len, left, right);
	}
}

static int
compare_new_ends (const void *a,
                  const void *b)
{
	const NewEnd *x = (const NewEnd *) a;
	const NewEnd *y = (const NewEnd *) b;

	if (x->p != y->p)
		return x->p < y->p ? -1 : 1;
	if (x->q != y->q)
		return x->q < y->q ? -1 : 1;
	return x->end.number < y->end.number ? -1 : x->end.number > y->end.number;
}

/* The lines where triangles of both meshes meet. */
static void
add_new_edges (Result        *result,
               const GArray  *crossings[2],
               const guint32 *vertices[2],
               gint           sign)
{
	g_autoptr(GArray) all = g_array_new (FALSE, FALSE, sizeof (NewEnd));
	g_autoptr(GArray) ends = g_array_new (FALSE, FALSE, sizeof (EdgeEnd));
	guint             side;
	guint             i;
	guint             last;
	gint              j;
	gint              k;

	for (side = 0; side < 2; side++)
	{
		gboolean     forward = side == 0;
		const Solid *own = forward ? result->p : result->q;

		for (i = 0; i < crossings[side]->len; i++)
		{
			const Crossing *one = &g_array_index (crossings[side], Crossing, i);
			gint            x = sign * one->x;
			guint           half;

			/* the triangle on the right of the edge, then the one on its
			 * left */
			for (half = 0; half < 2; half++)
				for (j = 0; j < ABS (x); j++)
				{
					guint32 tri = (half == 0 ? own->pair[one->edge] : one->edge) / 3;
					NewEnd  end;

					memset (&end, 0, sizeof end);
					end.p = forward ? tri : one->tri;
					end.q = forward ? one->tri : tri;
					end.end.vertex = vertices[side][i] + (guint32) j;
					end.end.number = all->len;
					end.end.is_start = (x < 0) == ((half == 0) == forward);
					g_array_append_val (all, end);
				}
		}
	}
	sort_array (all, compare_new_ends);
	for (i = 0; i < all->len; i = last)
	{
		const NewEnd *first = &g_array_index (all, NewEnd, i);
		gdouble       low[3] = { G_MAXDOUBLE, G_MAXDOUBLE, G_MAXDOUBLE };
		gdouble       high[3] = { -G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
		gint          axis = 0;
		guint         e;

		g_array_set_size (ends, 0);
		for (last = i; last < all->len && g_array_index (all, NewEnd, last).p == first->p &&
		     g_array_index (all, NewEnd, last).q == first->q; last++)
		{
			const NewEnd  *one = &g_array_index (all, NewEnd, last);
			const gdouble *at = result_point (result, one->end.vertex);

			for (k = 0; k < 3; k++)
			{
				low[k] = MIN (low[k], at[k]);
				high[k] = MAX (high[k], at[k]);
			}
			g_array_append_val (ends, one->end);
		}
		for (k = 1; k < 3; k++)
			if (high[k] - low[k] > high[axis] - low[axis])
				axis = k;
		for (e = 0; e < ends->len; e++)
			g_array_index (ends, EdgeEnd, e).at = result_point (result, g_array_index (ends, EdgeEnd, e).vertex)[axis];
		pair_up (result, (EdgeEnd *) (gpointer) ends->data, ends->len, first->p,
		         result->p->n_edges / 3 + first->q);
	}
}

/* ==========================================================================
 * Faces to triangles
 * ========================================================================== */

/* Always makes n - 2 triangles from a loop of n, whatever it looks like:
 * leaving one out would tear a hole. */

typedef struct
{
	guint32 vertex;    /* of the result */
	gdouble x;
	gdouble y;
	guint32 before;
	guint32 after;
	guint32 stamp;     /* counts changes of its neighbours */
	gboolean gone;
} Corner;

typedef struct
{
	gdouble quality;
	guint32 corner;
	guint32 stamp;
} Ear;

static inline gdouble
turn (const Corner *a,
      const Corner *b,
      const Corner *c)
{
	return (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
}

static gboolean
better_ear (const Ear *a,
            const Ear *b)
{
	return a->quality != b->quality ? a->quality > b->quality : a->corner < b->corner;
}

static void
push_ear (GArray     *heap,
          const Ear  *ear)
{
	Ear   *items;
	guint  i;

	g_array_append_vals (heap, ear, 1);
	items = (Ear *) (gpointer) heap->data;
	for (i = heap->len - 1; i > 0 && better_ear (ear, &items[(i - 1) / 2]); i = (i - 1) / 2)
		items[i] = items[(i - 1) / 2];
	items[i] = *ear;
}

static gboolean
pop_ear (GArray *heap,
         Ear    *out)
{
	Ear   *items = (Ear *) (gpointer) heap->data;
	Ear    last;
	guint  i = 0;

	if (heap->len == 0)
		return FALSE;
	*out = items[0];
	last = items[heap->len - 1];
	g_array_set_size (heap, heap->len - 1);
	for (;;)
	{
		guint child = i * 2 + 1;

		if (child >= heap->len)
			break;
		if (child + 1 < heap->len && better_ear (&items[child + 1], &items[child]))
			child++;
		if (!better_ear (&items[child], &last))
			break;
		items[i] = items[child];
		i = child;
	}
	if (heap->len > 0)
		items[i] = last;
	return TRUE;
}

/* How good a triangle the corner makes: above 0 for a proper ear. */
static gdouble
judge_ear (const GArray *corners,
           guint32       index)
{
	const Corner *all = (const Corner *) (gpointer) corners->data;
	const Corner *b = &all[index];
	const Corner *a = &all[b->before];
	const Corner *c = &all[b->after];
	gdouble       area = turn (a, b, c);
	gdouble       ab = (a->x - b->x) * (a->x - b->x) + (a->y - b->y) * (a->y - b->y);
	gdouble       bc = (b->x - c->x) * (b->x - c->x) + (b->y - c->y) * (b->y - c->y);
	gdouble       ca = (c->x - a->x) * (c->x - a->x) + (c->y - a->y) * (c->y - a->y);
	gdouble       longest = MAX (ab, MAX (bc, ca));
	guint32       i;

	/* two corners at one place: a triangle without area that hurts nothing,
	 * and closes the gap where faces of both meshes lay on each other */
	if (ab == 0.0 || bc == 0.0 || ca == 0.0)
		return 2.0;
	if (fabs (area) <= 1e-12 * longest)
		/* on one line: a spike goes at once, a point on a straight edge
		 * when nothing better is left */
		return (b->x - a->x) * (c->x - b->x) + (b->y - a->y) * (c->y - b->y) < 0.0 ? 1.5 : -0.1;
	if (area <= 0.0)
		return area / longest - 1.0;
	for (i = c->after; i != b->before; i = all[i].after)
	{
		const Corner *p = &all[i];

		if (MAX (a->x, MAX (b->x, c->x)) < p->x || MIN (a->x, MIN (b->x, c->x)) > p->x ||
		    MAX (a->y, MAX (b->y, c->y)) < p->y || MIN (a->y, MIN (b->y, c->y)) > p->y)
			continue;
		if ((p->x == a->x && p->y == a->y) || (p->x == b->x && p->y == b->y) || (p->x == c->x && p->y == c->y))
		{
			/* the loop comes back to a corner of the ear: in the way when it
			 * goes on into the ear from there */
			guint side;

			for (side = 0; side < 2; side++)
			{
				const Corner *q = &all[side == 0 ? p->before : p->after];
				gboolean      ab_in = turn (a, b, q) > 0.0;
				gboolean      bc_in = turn (b, c, q) > 0.0;
				gboolean      ca_in = turn (c, a, q) > 0.0;

				if ((p->x == b->x && p->y == b->y && ab_in && bc_in) ||
				    (p->x == a->x && p->y == a->y && ab_in && ca_in) ||
				    (p->x == c->x && p->y == c->y && bc_in && ca_in))
					return -0.9 + 0.25 * area / longest;
			}
			continue;
		}
		if (turn (a, b, p) >= 0.0 && turn (b, c, p) >= 0.0 && turn (c, a, p) >= 0.0)
			return -0.9 + 0.25 * area / longest;
	}
	return area / longest;
}

static void
clip_loop (GArray  *corners,
           guint32  first,
           guint    n,
           GArray  *out)
{
	Corner           *all = (Corner *) (gpointer) corners->data;
	g_autoptr(GArray) heap = g_array_new (FALSE, FALSE, sizeof (Ear));
	guint32           i = first;
	guint             k;
	gboolean          again = FALSE;

	for (k = 0; k < n; k++, i = all[i].after)
	{
		Ear ear = { 0.0, i, all[i].stamp };

		ear.quality = judge_ear (corners, i);
		push_ear (heap, &ear);
	}
	while (n > 2)
	{
		Ear     ear;
		Corner *b;

		if (!pop_ear (heap, &ear))
			return;      /* cannot be: every corner left has an ear */
		b = &all[ear.corner];
		if (b->gone || b->stamp != ear.stamp)
			continue;
		if (ear.quality <= 0.0 && !again)
		{
			/* corners that were in the way may be gone: look at all once
			 * more before a bad one is taken */
			g_array_set_size (heap, 0);
			for (k = 0, i = ear.corner; k < n; k++, i = all[i].after)
			{
				Ear fresh = { 0.0, i, all[i].stamp };

				fresh.quality = judge_ear (corners, i);
				push_ear (heap, &fresh);
			}
			again = TRUE;
			continue;
		}
		again = FALSE;
		{
			guint32 tri[3] = { all[b->before].vertex, b->vertex, all[b->after].vertex };

			g_array_append_vals (out, tri, 3);
		}
		b->gone = TRUE;
		all[b->before].after = b->after;
		all[b->after].before = b->before;
		n--;
		for (k = 0; k < 2 && n > 2; k++)
		{
			Ear fresh;

			fresh.corner = k == 0 ? b->before : b->after;
			fresh.stamp = ++all[fresh.corner].stamp;
			fresh.quality = judge_ear (corners, fresh.corner);
			push_ear (heap, &fresh);
		}
	}
}

typedef struct
{
	guint32 first;
	guint   n;
	gdouble area;
	guint32 right;      /* the corner farthest to the right */
	gdouble x;          /* where that is */
	gboolean joined;
} Loop;

/* Whether the segment between two places crosses an edge of a loop. */
static gboolean
is_blocked (const GArray *corners,
            const Loop   *loop,
            const Corner *a,
            const Corner *b)
{
	const Corner *all = (const Corner *) (gpointer) corners->data;
	guint32       i = loop->first;

	do
	{
		const Corner *p = &all[i];
		const Corner *q = &all[p->after];

		if (!((p->x == a->x && p->y == a->y) || (q->x == a->x && q->y == a->y) || (p->x == b->x && p->y == b->y) ||
		      (q->x == b->x && q->y == b->y)) &&
		    (turn (a, b, p) > 0.0) != (turn (a, b, q) > 0.0) && (turn (p, q, a) > 0.0) != (turn (p, q, b) > 0.0))
			return TRUE;
		i = p->after;
	} while (i != loop->first);
	return FALSE;
}

/* The same for all loops that are not part of another. */
static gboolean
is_blocked_by_any (const GArray *corners,
                   const GArray *loops,
                   const Corner *a,
                   const Corner *b)
{
	guint i;

	for (i = 0; i < loops->len; i++)
		if (!g_array_index (loops, Loop, i).joined && is_blocked (corners, &g_array_index (loops, Loop, i), a, b))
			return TRUE;
	return FALSE;
}

/* Whether going from corner @index of a loop towards @to leads into the
 * face, which is on the left of every loop, also of a hole. */
static gboolean
looks_in (const Corner *all,
          guint32       index,
          const Corner *to)
{
	const Corner *a = &all[all[index].before];
	const Corner *b = &all[index];
	const Corner *c = &all[b->after];
	gboolean      left = turn (a, b, to) > 0.0;
	gboolean      right = turn (b, c, to) > 0.0;

	return turn (a, b, c) > 0.0 ? left && right : left || right;
}

/* A place a cut could go to. */
typedef struct
{
	gdouble distance;   /* squared */
	guint32 corner;
	guint32 order;      /* along the loop: decides between equal ones */
} Cut;

static int
compare_cuts (const void *a,
              const void *b)
{
	const Cut *x = (const Cut *) a;
	const Cut *y = (const Cut *) b;

	if (x->distance != y->distance)
		return x->distance < y->distance ? -1 : 1;
	return x->order < y->order ? -1 : x->order > y->order;
}

/* Joins a hole to a loop around it with a cut there and back. */
static void
join_loops (GArray       *corners,
            const GArray *loops,
            Loop         *outer,
            Loop         *hole)
{
	Corner  *all = (Corner *) (gpointer) corners->data;
	Corner   copy;
	guint32  from = hole->right;
	guint32  free_from = hole->right;
	guint32  best = outer->first;
	guint32  free_best = NONE;
	gdouble  nearest = G_MAXDOUBLE;
	guint32  i = outer->first;
	guint32  after;
	guint32  hole_before;
	guint    k;

	/* the best cut has no length: where they touch */
	if ((guint64) outer->n * hole->n < 4000000)
	{
		guint32 j = hole->first;

		do
		{
			do
			{
				if (all[i].x == all[j].x && all[i].y == all[j].y)
				{
					free_best = i;
					from = j;
				}
				i = all[i].after;
			} while (i != outer->first && free_best == NONE);
			j = all[j].after;
		} while (j != hole->first && free_best == NONE);
	}
	/* else the shortest from the right end, which can always see something,
	 * unless it lies on an edge: then from the next corner that can */
	if (free_best == NONE)
	{
		g_autoptr(GArray) cuts = g_array_new (FALSE, FALSE, sizeof (Cut));
		guint32           j = hole->right;

		do
		{
			g_array_set_size (cuts, 0);
			i = outer->first;
			do
			{
				gdouble d = (all[i].x - all[j].x) * (all[i].x - all[j].x) +
				            (all[i].y - all[j].y) * (all[i].y - all[j].y);

				if (d < nearest)
				{
					nearest = d;
					best = i;
					from = j;
				}
				if (looks_in (all, i, &all[j]) && looks_in (all, j, &all[i]))
				{
					Cut cut = { 0.0, i, cuts->len };

					cut.distance = d;
					g_array_append_val (cuts, cut);
				}
				i = all[i].after;
			} while (i != outer->first);
			/* what blocks a cut takes a look at every corner of the face, so
			 * the nearest first: it is mostly free */
			sort_array (cuts, compare_cuts);
			for (k = 0; k < cuts->len && free_best == NONE; k++)
			{
				i = g_array_index (cuts, Cut, k).corner;
				if (!is_blocked_by_any (corners, loops, &all[i], &all[j]))
				{
					free_best = i;
					free_from = j;
				}
			}
			j = all[j].after;
		} while (j != hole->right && free_best == NONE);
		if (free_best != NONE)
			from = free_from;
	}
	if (free_best != NONE)
		best = free_best;

	/* best -> from ... hole ... from' -> best' -> after */
	copy = all[from];
	g_array_append_val (corners, copy);
	all = (Corner *) (gpointer) corners->data;
	copy = all[best];
	g_array_append_val (corners, copy);
	all = (Corner *) (gpointer) corners->data;
	after = all[best].after;
	hole_before = all[from].before;
	i = corners->len - 2;       /* from' */
	all[best].after = from;
	all[from].before = best;
	all[hole_before].after = i;
	all[i].before = hole_before;
	all[i].after = i + 1;
	all[i + 1].before = i;
	all[i + 1].after = after;
	all[after].before = i + 1;
	outer->n += hole->n + 2;
}

/* 1 for a loop with a corner inside @outer, 0 for one with all on its edge,
 * -1 for one outside. */
static gint
where_is (const GArray *corners,
          const Loop   *loop,
          const Loop   *outer)
{
	const Corner *all = (const Corner *) (gpointer) corners->data;
	const gdouble epsilon = 1e-12 * outer->area;
	gboolean      on_edge = TRUE;
	guint32       i = loop->first;

	do
	{
		const Corner *p = &all[i];
		gboolean      inside = FALSE;
		gboolean      on = FALSE;
		guint32       c = outer->first;

		do
		{
			const Corner *a = &all[c];
			const Corner *b = &all[a->after];
			gdouble       side = turn (a, b, p);

			if (fabs (side) <= epsilon && (a->x - p->x) * (b->x - p->x) + (a->y - p->y) * (b->y - p->y) <= epsilon)
				on = TRUE;
			if ((a->y > p->y) != (b->y > p->y) && p->x < (b->x - a->x) * (p->y - a->y) / (b->y - a->y) + a->x)
				inside = !inside;
			c = a->after;
		} while (c != outer->first);
		if (inside && !on)
			return 1;
		on_edge = on_edge && on;
		i = p->after;
	} while (i != loop->first);
	return on_edge ? 0 : -1;
}

static int
compare_from (const void *a,
              const void *b)
{
	const FaceEdge *x = (const FaceEdge *) a;
	const FaceEdge *y = (const FaceEdge *) b;

	if (x->face != y->face)
		return x->face < y->face ? -1 : 1;
	if (x->from != y->from)
		return x->from < y->from ? -1 : 1;
	return x->to < y->to ? -1 : x->to > y->to;
}

static int
compare_loops (const void *a,
               const void *b)
{
	const Loop *x = (const Loop *) a;
	const Loop *y = (const Loop *) b;

	/* outlines first, then the holes from right to left: then a cut to the
	 * right only meets what is joined already */
	if ((x->area > 0.0) != (y->area > 0.0))
		return x->area > 0.0 ? -1 : 1;
	return x->x > y->x ? -1 : x->x < y->x;
}

/* Triangles of one face, from its edges in any order. */
static void
fill_face (const Result   *result,
           const FaceEdge *edges,
           guint           n,
           const gdouble  *normal,
           GArray         *out)
{
	g_autoptr(GArray)  corners = NULL;
	g_autoptr(GArray)  loops = NULL;
	g_autofree guint8 *used = NULL;
	gint               ax;
	gint               ay;
	gdouble            flip;
	guint              i;
	guint              l;

	if (n == 3 && edges[0].from != edges[1].from && edges[1].from != edges[2].from)
	{
		/* most faces */
		guint32 second = edges[0].to;
		guint   s = edges[1].from == second ? 1 : 2;

		if (edges[s].from == second && edges[3 - s].from == edges[s].to && edges[3 - s].to == edges[0].from)
		{
			guint32 tri[3] = { edges[0].from, second, edges[s].to };

			g_array_append_vals (out, tri, 3);
			return;
		}
	}

	/* seen along the largest axis of the normal */
	if (fabs (normal[0]) >= fabs (normal[1]) && fabs (normal[0]) >= fabs (normal[2]))
	{
		ax = 1;
		ay = 2;
		flip = normal[0];
	}
	else if (fabs (normal[1]) >= fabs (normal[2]))
	{
		ax = 2;
		ay = 0;
		flip = normal[1];
	}
	else
	{
		ax = 0;
		ay = 1;
		flip = normal[2];
	}
	corners = g_array_new (FALSE, FALSE, sizeof (Corner));
	loops = g_array_new (FALSE, FALSE, sizeof (Loop));
	used = g_new0 (guint8, n);
	for (i = 0; i < n; i++)
	{
		Loop    loop;
		guint   e = i;
		Corner *all;

		if (used[i])
			continue;
		memset (&loop, 0, sizeof loop);
		loop.first = loop.right = corners->len;
		/* edges are sorted by where they begin */
		for (;;)
		{
			const gdouble *at = result_point (result, edges[e].from);
			Corner         corner;
			guint          low = 0;
			guint          high = n;

			used[e] = TRUE;
			memset (&corner, 0, sizeof corner);
			corner.vertex = edges[e].from;
			corner.x = flip < 0.0 ? -at[ax] : at[ax];
			corner.y = at[ay];
			corner.before = corners->len - 1;
			corner.after = corners->len + 1;
			g_array_append_val (corners, corner);
			loop.n++;
			if (edges[e].to == edges[i].from)
				break;
			while (low < high)
			{
				guint middle = (low + high) / 2;

				if (edges[middle].from < edges[e].to)
					low = middle + 1;
				else
					high = middle;
			}
			while (low < n && edges[low].from == edges[e].to && used[low])
				low++;
			if (low == n || edges[low].from != edges[e].to)
				break;      /* cannot be: as many edges leave as arrive */
			e = low;
		}
		all = (Corner *) (gpointer) corners->data;
		all[loop.first].before = corners->len - 1;
		all[corners->len - 1].after = loop.first;
		for (e = loop.first; e < corners->len; e++)
		{
			loop.area += all[e].x * all[all[e].after].y - all[e].y * all[all[e].after].x;
			if (all[e].x > all[loop.right].x)
				loop.right = e;
		}
		loop.x = all[loop.right].x;
		g_array_append_val (loops, loop);
	}

	sort_array (loops, compare_loops);
	for (l = 0; l < loops->len; l++)
	{
		Loop         *hole = &g_array_index (loops, Loop, l);
		Loop         *best = NULL;
		Loop         *touching = NULL;
		guint         m;

		if (hole->area > 0.0)
			continue;
		/* the smallest loop around it.  A corner on an edge says nothing,
		 * so any one inside will do, or else all on the edge. */
		for (m = 0; m < l; m++)
		{
			Loop *outer = &g_array_index (loops, Loop, m);

			if (!(outer->area > 0.0) || outer->joined)
				continue;
			switch (where_is (corners, hole, outer))
			{
			case 1:
				if (best == NULL || outer->area < best->area)
					best = outer;
				break;
			case 0:
				touching = outer;
				break;
			default:
				break;
			}
		}
		if (best == NULL)
			best = touching;
		if (best == NULL)
			continue;      /* rounding turned a sliver round: a loop of its own */
		join_loops (corners, loops, best, hole);
		hole->joined = TRUE;
	}
	for (l = 0; l < loops->len; l++)
	{
		const Loop *loop = &g_array_index (loops, Loop, l);

		if (!loop->joined)
			clip_loop (corners, loop->first, loop->n, out);
	}
}

/* ==========================================================================
 * The mesh
 * ========================================================================== */

/* Where a point lies in a triangle, exactly 0 or 1 at a corner. */
static void
find_uv (const Solid   *solid,
         guint32        t,
         const gdouble *at,
         gfloat        *out_u,
         gfloat        *out_v)
{
	const gdouble *corners[3];
	gdouble        e1[3];
	gdouble        e2[3];
	gdouble        to[3];
	gdouble        d00;
	gdouble        d01;
	gdouble        d11;
	gdouble        d20;
	gdouble        d21;
	gdouble        det;
	gint           k;

	*out_u = *out_v = 0.0f;
	for (k = 0; k < 3; k++)
	{
		corners[k] = solid->points + (gsize) solid->start[t * 3 + (guint32) k] * 3;
		if (memcmp (corners[k], at, 3 * sizeof (gdouble)) == 0)
		{
			*out_u = k == 1 ? 1.0f : 0.0f;
			*out_v = k == 2 ? 1.0f : 0.0f;
			return;
		}
	}
	for (k = 0; k < 3; k++)
	{
		e1[k] = corners[1][k] - corners[0][k];
		e2[k] = corners[2][k] - corners[0][k];
		to[k] = at[k] - corners[0][k];
	}
	d00 = _lrg_mv_dot (e1, e1);
	d01 = _lrg_mv_dot (e1, e2);
	d11 = _lrg_mv_dot (e2, e2);
	d20 = _lrg_mv_dot (to, e1);
	d21 = _lrg_mv_dot (to, e2);
	det = d00 * d11 - d01 * d01;
	if (det > 0.0)
	{
		gdouble u = CLAMP ((d11 * d20 - d01 * d21) / det, 0.0, 1.0);
		gdouble v = CLAMP ((d00 * d21 - d01 * d20) / det, 0.0, 1.0);
		gdouble over = MAX (u + v, 1.0);

		*out_u = (gfloat) (u / over);
		*out_v = (gfloat) (v / over);
	}
}

/* The triangles in @corners (vertices of the result) with @faces, the
 * triangle of P or Q each one is part of, as a mesh. */
static LrgMeshData *
make_mesh (const Result      *result,
           const LrgMeshData *a,
           const LrgMeshData *b,
           const GArray      *corners,
           const GArray      *faces,
           gboolean           flip_q)
{
	g_autoptr(LrgMeshData)  both = lrg_mesh_data_copy (a);
	LrgMeshData            *out;
	g_autofree guint32     *order = NULL;
	g_autofree guint32     *indices = NULL;
	g_autofree gsize       *counts = NULL;
	guint                   n = faces->len;
	guint                   n_a = lrg_mesh_data_get_n_triangles (a);
	guint                   n_p = result->p->n_edges / 3;
	guint                   n_submeshes;
	gsize                   first = 0;
	guint                   i;
	guint                   s;
	guint                   k;

	/* one list of materials; the triangles of B come after those of A */
	lrg_mesh_data_append (both, b, NULL);
	n_submeshes = lrg_mesh_data_get_n_submeshes (both);
	counts = g_new0 (gsize, n_submeshes + 1);
	order = g_new (guint32, n);
#define SOURCE(face) ((face) < n_p ? result->p->source[face] : n_a + result->q->source[(face) - n_p])
	for (i = 0; i < n; i++)
		counts[lrg_mesh_data_get_triangle_submesh (both, SOURCE (g_array_index (faces, guint32, i))) + 1]++;
	for (s = 0; s < n_submeshes; s++)
		counts[s + 1] += counts[s];
	for (i = 0; i < n; i++)
		order[counts[lrg_mesh_data_get_triangle_submesh (both, SOURCE (g_array_index (faces, guint32, i)))]++] = i;

	out = lrg_mesh_data_copy (both);
	lrg_mesh_data_remove_attribute (out, LRG_MESH_ATTRIBUTE_TANGENT);
	_lrg_mesh_data_drop_faces (out);
	_lrg_mesh_data_resize_vertices (out, n * 3);
	indices = g_new (guint32, (gsize) n * 3);
	for (i = 0; i < n * 3; i++)
	{
		guint32        face = g_array_index (faces, guint32, order[i / 3]);
		guint32        source = SOURCE (face);
		guint32        vertex = g_array_index (corners, guint32, order[i / 3] * 3 + i % 3);
		const gdouble *at = result_point (result, vertex);
		gfloat         u;
		gfloat         v;
		guint          c;

		indices[i] = i;
		find_uv (face < n_p ? result->p : result->q, face < n_p ? face : face - n_p, at, &u, &v);
		for (c = 0; c < LRG_MESH_N_ATTRIBUTES; c++)
		{
			guint    size = _lrg_mesh_attribute_components ((LrgMeshAttribute) c);
			gfloat   value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			gfloat  *to;

			if (out->attrs[c] == NULL || c == LRG_MESH_ATTRIBUTE_JOINTS || c == LRG_MESH_ATTRIBUTE_WEIGHTS)
				continue;
			to = (gfloat *) out->attrs[c] + (gsize) i * size;
			lrg_mesh_data_interpolate (both, (LrgMeshAttribute) c, source, u, v, value);
			if (c == LRG_MESH_ATTRIBUTE_NORMAL && flip_q && face >= n_p)
				for (k = 0; k < 3; k++)
					value[k] = -value[k];
			if (c == LRG_MESH_ATTRIBUTE_POSITION)
				for (k = 0; k < 3; k++)
					value[k] = (gfloat) at[k];
			memcpy (to, value, size * sizeof (gfloat));
		}
		if (out->attrs[LRG_MESH_ATTRIBUTE_JOINTS] != NULL && out->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] != NULL)
			lrg_mesh_data_interpolate_skin (both, source, u, v,
			                                (guint16 *) out->attrs[LRG_MESH_ATTRIBUTE_JOINTS] + (gsize) i * 4,
			                                (gfloat *) out->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] + (gsize) i * 4);
		for (c = 0; c < out->layers->len; c++)
		{
			LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (out->layers, c);
			gfloat        value[4];

			lrg_mesh_data_interpolate_layer (both, layer->name, source, u, v, value);
			memcpy (layer->data + (gsize) i * layer->n_components, value, layer->n_components * sizeof (gfloat));
		}
	}
#undef SOURCE
	g_free (out->indices);
	out->indices = (guint32 *) g_steal_pointer (&indices);
	out->n_indices = out->cap_indices = (gsize) n * 3;
	if (out->submeshes != NULL)
		for (s = 0; s < n_submeshes; s++)
		{
			LrgMeshSubmesh *submesh = &g_array_index (out->submeshes, LrgMeshSubmesh, s);

			/* counts[] moved on to where each one ends */
			submesh->first = first;
			submesh->count = counts[s] * 3 - first;
			first = counts[s] * 3;
		}
	lrg_mesh_data_weld (out, 0.0f, 1e-6f);
	return out;
}

/* ==========================================================================
 * All together
 * ========================================================================== */

static int
compare_crossings (const void *a,
                   const void *b)
{
	const Crossing *x = (const Crossing *) a;
	const Crossing *y = (const Crossing *) b;

	if (x->edge != y->edge)
		return x->edge < y->edge ? -1 : 1;
	return x->tri < y->tri ? -1 : x->tri > y->tri;
}

/* Copies the vertices that stay into the result, as often as they do. */
static guint32 *
keep_vertices (Result      *result,
               const Solid *solid,
               const gint  *in)
{
	guint32 *map = g_new (guint32, MAX (solid->n_points, 1));
	guint32  i;
	gint     j;

	for (i = 0; i < solid->n_points; i++)
	{
		map[i] = result->points->len;
		for (j = 0; j < ABS (in[i]); j++)
			g_array_append_vals (result->points, solid->points + (gsize) i * 3, 1);
	}
	return map;
}

LrgMeshData *
lrg_mesh_data_boolean_exact (const LrgMeshData  *a,
                             const LrgMeshData  *b,
                             LrgMeshBoolean      operation,
                             GError            **error)
{
	g_autoptr(Solid)    p = NULL;
	g_autoptr(Solid)    q = NULL;
	g_autoptr(GArray)   first_crossings = NULL;
	g_autoptr(GArray)   second_crossings = NULL;
	g_autoptr(GArray)   points = NULL;
	g_autoptr(GArray)   edges = NULL;
	g_autoptr(GArray)   corners = NULL;
	g_autoptr(GArray)   faces = NULL;
	g_autofree gint    *in_p = NULL;
	g_autofree gint    *in_q = NULL;
	g_autofree guint32 *vertex_p = NULL;
	g_autofree guint32 *vertex_q = NULL;
	g_autofree guint32 *made_p = NULL;
	g_autofree guint32 *made_q = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	const GArray       *crossings[2];
	const guint32      *made[2];
	Pair                pair;
	Result              result;
	gint                sign;
	guint               side;
	guint               i;
	guint               last;

	g_return_val_if_fail (a != NULL && b != NULL, NULL);
	g_return_val_if_fail ((guint) operation <= LRG_MESH_BOOLEAN_INTERSECT, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	p = solid_new (a, "first", error);
	if (p == NULL)
		return NULL;
	q = solid_new (b, "second", error);
	if (q == NULL)
		return NULL;
	pair.p = p;
	pair.q = q;
	pair.expand = operation == LRG_MESH_BOOLEAN_UNION ? 1.0 : -1.0;
	first_crossings = get_crossings (&pair, TRUE);
	second_crossings = get_crossings (&pair, FALSE);
	sort_array (first_crossings, compare_crossings);
	sort_array (second_crossings, compare_crossings);
	in_p = get_windings (&pair, TRUE, first_crossings);
	in_q = get_windings (&pair, FALSE, second_crossings);

	/* what stays: outside of the other for a union, inside for an
	 * intersection; a difference turns the inner part of the second round */
	sign = operation == LRG_MESH_BOOLEAN_INTERSECT ? 1 : -1;
	for (i = 0; i < p->n_points; i++)
		in_p[i] = (operation == LRG_MESH_BOOLEAN_INTERSECT ? 0 : 1) + sign * in_p[i];
	for (i = 0; i < q->n_points; i++)
		in_q[i] = (operation == LRG_MESH_BOOLEAN_UNION ? 1 : 0) + sign * in_q[i];

	memset (&result, 0, sizeof result);
	result.p = p;
	result.q = q;
	result.points = points = g_array_new (FALSE, FALSE, 3 * sizeof (gdouble));
	result.edges = edges = g_array_new (FALSE, FALSE, sizeof (FaceEdge));
	result.in_p = in_p;
	result.in_q = in_q;
	result.vertex_p = vertex_p = keep_vertices (&result, p, in_p);
	result.vertex_q = vertex_q = keep_vertices (&result, q, in_q);
	crossings[0] = first_crossings;
	crossings[1] = second_crossings;
	made_p = g_new (guint32, MAX (first_crossings->len, 1));
	made_q = g_new (guint32, MAX (second_crossings->len, 1));
	made[0] = made_p;
	made[1] = made_q;
	for (side = 0; side < 2; side++)
		for (i = 0; i < crossings[side]->len; i++)
		{
			const Crossing *one = &g_array_index (crossings[side], Crossing, i);
			gint            j;

			(side == 0 ? made_p : made_q)[i] = points->len;
			for (j = 0; j < ABS (one->x); j++)
				g_array_append_vals (points, one->at, 1);
		}
	add_old_edges (&result, TRUE, first_crossings, made_p, sign);
	add_old_edges (&result, FALSE, second_crossings, made_q, sign);
	add_new_edges (&result, crossings, made, sign);

	/* the edges of every face, and its triangles */
	corners = g_array_new (FALSE, FALSE, sizeof (guint32));
	faces = g_array_new (FALSE, FALSE, sizeof (guint32));
	sort_array (edges, compare_from);
	for (i = 0; i < edges->len; i = last)
	{
		const FaceEdge *first = &g_array_index (edges, FaceEdge, i);
		const Solid    *solid = first->face < p->n_edges / 3 ? p : q;
		guint32         t = solid == p ? first->face : first->face - p->n_edges / 3;
		const gdouble  *c0 = solid->points + (gsize) solid->start[t * 3] * 3;
		const gdouble  *c1 = solid->points + (gsize) solid->start[t * 3 + 1] * 3;
		const gdouble  *c2 = solid->points + (gsize) solid->start[t * 3 + 2] * 3;
		gdouble         e1[3];
		gdouble         e2[3];
		gdouble         normal[3];
		gint            k;

		for (last = i; last < edges->len && g_array_index (edges, FaceEdge, last).face == first->face; last++)
			;
		for (k = 0; k < 3; k++)
		{
			e1[k] = c1[k] - c0[k];
			e2[k] = c2[k] - c0[k];
		}
		_lrg_mv_cross (e1, e2, normal);
		if (solid == q && operation == LRG_MESH_BOOLEAN_SUBTRACT)
			for (k = 0; k < 3; k++)
				normal[k] = -normal[k];
		fill_face (&result, first, last - i, normal, corners);
		while (faces->len < corners->len / 3)
			g_array_append_val (faces, first->face);
	}
	if (faces->len > 0)
		mesh = make_mesh (&result, a, b, corners, faces, operation == LRG_MESH_BOOLEAN_SUBTRACT);
	/* sheets without thickness fall together when they are welded */
	if (mesh == NULL || lrg_mesh_data_get_n_triangles (mesh) == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "nothing is left");
		return NULL;
	}
	return (LrgMeshData *) g_steal_pointer (&mesh);
}
