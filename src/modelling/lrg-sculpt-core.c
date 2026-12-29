/* lrg-sculpt-core.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptCore: storage, search, normals and undo records of a mesh being
 * sculpted.  Changing triangles is in lrg-sculpt-refine.c.
 */

#include "config.h"

#include <float.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-mesh-sculpt.h"
#include "lrg-sculpt-core-private.h"
#include "lrg-sculpt-topology-private.h"

/* a leaf starts with at most LEAF_FILL triangles and is cut in two when it
 * has more than LEAF_MAX */
#define LEAF_FILL (6144)
#define LEAF_MAX  (16384)

/* fewer items than this are done by one thread */
#define PARALLEL_MIN (4096)

/* ==========================================================================
 * Lists
 * ========================================================================== */

guint
_lrg_sculpt_list_add (ScList  *list,
                      guint32  item)
{
	if (list->n == list->cap)
	{
		list->cap = MAX (list->cap * 2, 16);
		list->items = g_renew (guint32, list->items, list->cap);
	}
	list->items[list->n] = item;
	return list->n++;
}

/* Fills the gap with the last item; @slots is told its new place. */
static void
list_remove (ScList  *list,
             guint32  at,
             guint32 *slots)
{
	guint32 moved = list->items[--list->n];

	if (at < list->n)
	{
		list->items[at] = moved;
		slots[moved] = at;
	}
}

static void
leaf_free (gpointer data)
{
	ScLeaf *leaf = (ScLeaf *) data;

	g_free (leaf->tris.items);
	g_free (leaf->points.items);
	g_free (leaf);
}

/* ==========================================================================
 * Memory
 * ========================================================================== */

void
_lrg_sculpt_core_reserve (LrgSculptCore *self,
                          guint          n_vertices,
                          guint          n_triangles)
{
	if (n_vertices > self->cap_vertices)
	{
		guint old = self->cap_vertices;
		gsize cap = MAX ((gsize) old + old / 2, MAX (n_vertices, 16));

		self->cap_vertices = (guint) MIN (cap, G_MAXUINT32 - 1);
		cap = self->cap_vertices;
		self->point = g_renew (guint32, self->point, cap);
		self->next = g_renew (guint32, self->next, cap);
		self->group = g_renew (guint32, self->group, cap);
		self->first = g_renew (guint32, self->first, cap);
		self->point_leaf = g_renew (guint32, self->point_leaf, cap);
		self->point_slot = g_renew (guint32, self->point_slot, cap);
		self->mark = g_renew (guint32, self->mark, cap);
		self->vertex_flags = g_renew (guint8, self->vertex_flags, cap);
		self->normals = g_renew (gfloat, self->normals, cap * 3);
		memset (self->first + old, 0xff, (cap - old) * sizeof (guint32));
		memset (self->point_leaf + old, 0xff, (cap - old) * sizeof (guint32));
		memset (self->mark + old, 0xff, (cap - old) * sizeof (guint32));
		memset (self->vertex_flags + old, 0, cap - old);
		memset (self->normals + (gsize) old * 3, 0, (cap - old) * 3 * sizeof (gfloat));
	}
	if (n_triangles > self->cap_triangles)
	{
		guint old = self->cap_triangles;
		gsize cap = MAX ((gsize) old + old / 2, MAX (n_triangles, 16));

		self->cap_triangles = (guint) MIN (cap, G_MAXUINT32 / 3);
		cap = self->cap_triangles;
		self->next_corner = g_renew (guint32, self->next_corner, cap * 3);
		self->tri_submesh = g_renew (guint32, self->tri_submesh, cap);
		self->tri_leaf = g_renew (guint32, self->tri_leaf, cap);
		self->tri_slot = g_renew (guint32, self->tri_slot, cap);
		self->tri_flags = g_renew (guint8, self->tri_flags, cap);
		memset (self->tri_leaf + old, 0xff, (cap - old) * sizeof (guint32));
		memset (self->tri_flags + old, 0, cap - old);
		if (self->sets != NULL)
		{
			self->sets = g_renew (guint32, self->sets, cap);
			memset (self->sets + old, 0, (cap - old) * sizeof (guint32));
		}
	}
	if ((gsize) n_triangles * 3 > self->mesh->cap_indices)
	{
		self->mesh->cap_indices = (gsize) self->cap_triangles * 3;
		self->mesh->indices = g_renew (guint32, self->mesh->indices, self->mesh->cap_indices);
	}
}

/* ==========================================================================
 * Leaves
 * ========================================================================== */

static inline void
grow_box (ScLeaf       *leaf,
          const gfloat *p)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		leaf->min[k] = MIN (leaf->min[k], p[k]);
		leaf->max[k] = MAX (leaf->max[k], p[k]);
	}
}

static void
empty_box (ScLeaf *leaf)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		leaf->min[k] = G_MAXFLOAT;
		leaf->max[k] = -G_MAXFLOAT;
	}
}

static guint32
add_leaf (LrgSculptCore *self,
          guint32        submesh)
{
	ScLeaf *leaf = g_new0 (ScLeaf, 1);

	leaf->submesh = submesh;
	leaf->shape_serial = leaf->topology_serial = self->serial;
	empty_box (leaf);
	g_ptr_array_add (self->leaves, leaf);
	return self->leaves->len - 1;
}

static inline ScLeaf *
get_leaf (const LrgSculptCore *self,
          guint32              index)
{
	return (ScLeaf *) g_ptr_array_index (self->leaves, index);
}

static gfloat
tri_center (const LrgSculptCore *self,
            guint32              t,
            gint                 axis)
{
	const guint32 *v = self->mesh->indices + (gsize) t * 3;

	return _lrg_sculpt_core_position (self, v[0])[axis] + _lrg_sculpt_core_position (self, v[1])[axis] +
	       _lrg_sculpt_core_position (self, v[2])[axis];
}

/* Sorts so that the triangles before @middle lie below those after it along
 * the longest side of their box. */
static void
split_triangles (const LrgSculptCore *self,
                 guint32             *tris,
                 gsize                n,
                 gsize                middle)
{
	gfloat min[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat max[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gint   axis = 0;
	gsize  low = 0;
	gsize  high = n - 1;
	gsize  i;
	gint   k;

	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
		{
			gfloat c = tri_center (self, tris[i], k);

			min[k] = MIN (min[k], c);
			max[k] = MAX (max[k], c);
		}
	for (k = 1; k < 3; k++)
		if (max[k] - min[k] > max[axis] - min[axis])
			axis = k;
	while (low < high)
	{
		gfloat a = tri_center (self, tris[low], axis);
		gfloat b = tri_center (self, tris[low + (high - low) / 2], axis);
		gfloat c = tri_center (self, tris[high], axis);
		gfloat pivot = MAX (MIN (a, b), MIN (MAX (a, b), c));
		gsize  from = low;
		gsize  to = high;

		for (;;)
		{
			guint32 swap;

			while (tri_center (self, tris[from], axis) < pivot)
				from++;
			while (tri_center (self, tris[to], axis) > pivot)
				to--;
			if (from >= to)
				break;
			swap = tris[from];
			tris[from++] = tris[to];
			tris[to--] = swap;
		}
		/* everything up to "from" - 1 is at most the pivot, from "to" + 1
		 * at least */
		if (middle <= to)
			high = to;
		else
			low = to + 1;
	}
}

static void
build_leaves (LrgSculptCore *self,
              guint32       *tris,
              gsize          n,
              guint32        submesh)
{
	ScLeaf  *leaf;
	guint32  index;
	gsize    i;

	if (n > LEAF_FILL)
	{
		split_triangles (self, tris, n, n / 2);
		build_leaves (self, tris, n / 2, submesh);
		build_leaves (self, tris + n / 2, n - n / 2, submesh);
		return;
	}
	index = add_leaf (self, submesh);
	leaf = get_leaf (self, index);
	for (i = 0; i < n; i++)
	{
		self->tri_leaf[tris[i]] = index;
		self->tri_slot[tris[i]] = _lrg_sculpt_list_add (&leaf->tris, tris[i]);
	}
}

static void
tighten (gsize    first,
         gsize    last,
         gpointer user_data)
{
	LrgSculptCore *self = (LrgSculptCore *) user_data;
	gsize          i;
	guint          k;

	for (i = first; i < last; i++)
	{
		ScLeaf *leaf = get_leaf (self, (guint32) i);

		if (!leaf->loose)
			continue;
		leaf->loose = FALSE;
		empty_box (leaf);
		for (k = 0; k < leaf->tris.n * 3; k++)
			grow_box (leaf, _lrg_sculpt_core_position (self, self->mesh->indices[(gsize) leaf->tris.items[k / 3] * 3 +
			                                                                     k % 3]));
		for (k = 0; k < leaf->points.n; k++)
			grow_box (leaf, _lrg_sculpt_core_position (self, leaf->points.items[k]));
	}
}

/* Cuts a leaf that grew too large. */
static void
split_leaf (LrgSculptCore *self,
            guint32        index)
{
	g_autofree guint32 *tris = NULL;
	guint32             other = add_leaf (self, get_leaf (self, index)->submesh);
	ScLeaf             *a = get_leaf (self, index);
	ScLeaf             *b = get_leaf (self, other);
	guint               n = a->tris.n;
	guint               i;

	tris = (guint32 *) g_memdup2 (a->tris.items, n * sizeof (guint32));
	split_triangles (self, tris, n, n / 2);
	a->tris.n = 0;
	for (i = 0; i < n; i++)
	{
		ScLeaf *leaf = i < n / 2 ? a : b;

		self->tri_leaf[tris[i]] = i < n / 2 ? index : other;
		self->tri_slot[tris[i]] = _lrg_sculpt_list_add (&leaf->tris, tris[i]);
	}
	for (i = 0; i < a->points.n; )
	{
		guint32 p = a->points.items[i];
		guint32 c = self->first[p];

		while (c != SC_NONE && self->tri_leaf[c / 3] == index)
			c = self->next_corner[c];
		if (c == SC_NONE || self->tri_leaf[c / 3] != other)
		{
			i++;
			continue;
		}
		list_remove (&a->points, i, self->point_slot);
		self->point_leaf[p] = other;
		self->point_slot[p] = _lrg_sculpt_list_add (&b->points, p);
	}
	a->loose = b->loose = TRUE;
	a->topology_serial = b->topology_serial = self->serial;
	tighten (index, (gsize) index + 1, self);
	tighten (other, (gsize) other + 1, self);
}

void
_lrg_sculpt_core_split_leaves (LrgSculptCore *self)
{
	guint i;

	for (i = 0; i < self->leaves->len; i++)
		while (get_leaf (self, i)->tris.n > LEAF_MAX)
			split_leaf (self, i);
}

void
_lrg_sculpt_core_tidy_leaves (LrgSculptCore *self)
{
	_lrg_sculpt_core_split_leaves (self);
	_lrg_modelling_parallel (self->leaves->len, 4, _lrg_modelling_n_threads (self->n_threads), tighten, self);
}

void
_lrg_sculpt_core_attach_point (LrgSculptCore *self,
                               guint32        point,
                               guint32        leaf)
{
	self->point_leaf[point] = leaf;
	self->point_slot[point] = _lrg_sculpt_list_add (&get_leaf (self, leaf)->points, point);
	grow_box (get_leaf (self, leaf), _lrg_sculpt_core_position (self, point));
}

void
_lrg_sculpt_core_detach_point (LrgSculptCore *self,
                               guint32        point)
{
	if (self->point_leaf[point] == SC_NONE)
		return;
	list_remove (&get_leaf (self, self->point_leaf[point])->points, self->point_slot[point], self->point_slot);
	self->point_leaf[point] = SC_NONE;
}

/* ==========================================================================
 * Corners
 * ========================================================================== */

void
_lrg_sculpt_core_link_corner (LrgSculptCore *self,
                              guint32        corner)
{
	guint32 *link = &self->first[_lrg_sculpt_core_corner_point (self, corner)];

	while (*link < corner)      /* SC_NONE is the largest number */
		link = &self->next_corner[*link];
	self->next_corner[corner] = *link;
	*link = corner;
}

void
_lrg_sculpt_core_unlink_corner (LrgSculptCore *self,
                                guint32        corner)
{
	guint32 *link = &self->first[_lrg_sculpt_core_corner_point (self, corner)];

	while (*link != corner)
		link = &self->next_corner[*link];
	*link = self->next_corner[corner];
}

/* Adds triangle @t to the lists.  @leaf is where it was before, or
 * SC_NONE. */
void
_lrg_sculpt_core_attach_triangle (LrgSculptCore *self,
                                  guint32        t,
                                  guint32        leaf)
{
	const guint32 *v = self->mesh->indices + (gsize) t * 3;
	guint32        submesh = self->tri_submesh[t];
	ScLeaf        *into;
	guint32        i;

	if (leaf >= self->leaves->len || get_leaf (self, leaf)->submesh != submesh)
	{
		/* a neighbour's */
		guint32 c;

		leaf = SC_NONE;
		for (i = 0; i < 3 && leaf == SC_NONE; i++)
			for (c = self->first[self->point[v[i]]]; c != SC_NONE && leaf == SC_NONE; c = self->next_corner[c])
				if (self->tri_leaf[c / 3] != SC_NONE && self->tri_submesh[c / 3] == submesh)
					leaf = self->tri_leaf[c / 3];
		for (i = 0; i < self->leaves->len && leaf == SC_NONE; i++)
			if (get_leaf (self, i)->submesh == submesh)
				leaf = i;
		if (leaf == SC_NONE)
			leaf = add_leaf (self, submesh);
	}
	into = get_leaf (self, leaf);
	self->tri_leaf[t] = leaf;
	self->tri_slot[t] = _lrg_sculpt_list_add (&into->tris, t);
	into->topology_serial = self->serial;
	for (i = 0; i < 3; i++)
	{
		_lrg_sculpt_core_link_corner (self, t * 3 + i);
		grow_box (into, _lrg_sculpt_core_position (self, v[i]));
	}
}

void
_lrg_sculpt_core_detach_triangle (LrgSculptCore *self,
                                  guint32        t)
{
	ScLeaf *leaf = get_leaf (self, self->tri_leaf[t]);
	guint32 i;

	list_remove (&leaf->tris, self->tri_slot[t], self->tri_slot);
	leaf->topology_serial = self->serial;
	leaf->loose = TRUE;
	self->tri_leaf[t] = SC_NONE;
	for (i = 0; i < 3; i++)
		_lrg_sculpt_core_unlink_corner (self, t * 3 + i);
}

/* ==========================================================================
 * Normals
 * ========================================================================== */

/* What the parts of a normal are counted in.  Triangles get other numbers when some go,
 * and with them another order round a point; whole numbers have the same sum in any order,
 * so that a normal is the same to the bit whenever it is made. */
#define NORMAL_PARTS (1099511627776.0)   /* 2^40 to one */

/* Whether a face decides before another where all cancel out: the larger, and of two that
 * are as large one of them, whichever is met first. */
static gboolean
is_larger (gdouble        area,
           const gdouble *face,
           gdouble        size,
           const gdouble *largest)
{
	gint k;

	if (area != size)
		return area > size;
	for (k = 0; k < 3; k++)
		if (face[k] != largest[k])
			return face[k] > largest[k];
	return FALSE;
}

/* Computes the normals at a point again, of the point and its vertices. */
static void
update_point_normals (LrgSculptCore *self,
                      guint32        point)
{
	const guint32 *indices = self->mesh->indices;
	gfloat        *normals = (gfloat *) self->mesh->attrs[LRG_MESH_ATTRIBUTE_NORMAL];
	gint64         totals[3] = { 0, 0, 0 };
	gdouble        total[3];
	gdouble        largest[3] = { 0.0, 1.0, 0.0 };
	gdouble        size = 0.0;
	guint32        v;
	guint32        corner;
	gint           k;

	for (v = point; v != SC_NONE; v = self->next[v])
	{
		gint64  sums[3] = { 0, 0, 0 };
		gdouble sum[3];

		if (self->group[v] != v)
			continue;
		for (corner = self->first[point]; corner != SC_NONE; corner = self->next_corner[corner])
		{
			guint32       base = corner / 3 * 3;
			const gfloat *a;
			const gfloat *b;
			const gfloat *c;
			gdouble       face[3];
			gdouble       e1[3];
			gdouble       e2[3];
			gdouble       angle;
			gdouble       area;

			if (self->group[indices[corner]] != v)
				continue;
			a = _lrg_sculpt_core_position (self, indices[corner]);
			b = _lrg_sculpt_core_position (self, indices[base + (corner + 1) % 3]);
			c = _lrg_sculpt_core_position (self, indices[base + (corner + 2) % 3]);
			_lrg_mv_triangle (a, b, c, face);
			area = _lrg_mv_dot (face, face);
			for (k = 0; k < 3; k++)
			{
				e1[k] = (gdouble) b[k] - a[k];
				e2[k] = (gdouble) c[k] - a[k];
			}
			if (!_lrg_mv_normalize (face) || !_lrg_mv_normalize (e1) || !_lrg_mv_normalize (e2))
				continue;
			if (is_larger (area, face, size, largest))
			{
				size = area;
				memcpy (largest, face, sizeof largest);
			}
			angle = acos (CLAMP (_lrg_mv_dot (e1, e2), -1.0, 1.0));
			for (k = 0; k < 3; k++)
				sums[k] += llrint (face[k] * angle * NORMAL_PARTS);
		}
		for (k = 0; k < 3; k++)
		{
			totals[k] += sums[k];
			sum[k] = (gdouble) sums[k] / NORMAL_PARTS;
		}
		/* triangles that cancel out leave the largest to decide, so that the
		 * normal never depends on what it was before */
		if (!(_lrg_mv_dot (sum, sum) > 1e-16) || !_lrg_mv_normalize (sum))
			memcpy (sum, largest, sizeof sum);
		for (k = 0; k < 3; k++)
			normals[(gsize) v * 3 + (gsize) k] = (gfloat) sum[k];
	}
	for (v = point; v != SC_NONE; v = self->next[v])
		if (self->group[v] != v)
			memcpy (normals + (gsize) v * 3, normals + (gsize) self->group[v] * 3, 3 * sizeof (gfloat));
	for (k = 0; k < 3; k++)
		total[k] = (gdouble) totals[k] / NORMAL_PARTS;
	if (!(_lrg_mv_dot (total, total) > 1e-16) || !_lrg_mv_normalize (total))
		memcpy (total, largest, sizeof total);
	for (k = 0; k < 3; k++)
		self->normals[(gsize) point * 3 + (gsize) k] = (gfloat) total[k];
}

typedef struct
{
	LrgSculptCore *core;
	const guint32 *points;
} NormalJob;

static void
update_normals (gsize    first,
                gsize    last,
                gpointer user_data)
{
	const NormalJob *job = (const NormalJob *) user_data;
	gsize            i;

	for (i = first; i < last; i++)
		update_point_normals (job->core, job->points[i]);
}

guint
_lrg_sculpt_core_get_threads (LrgSculptCore *self,
                              gsize          n_items)
{
	return n_items < PARALLEL_MIN ? 1 : _lrg_modelling_n_threads (self->n_threads);
}

void
_lrg_sculpt_core_moved (LrgSculptCore *self,
                        const guint32 *points,
                        gsize          n_points)
{
	g_autoptr(GArray) dirty = g_array_new (FALSE, FALSE, sizeof (guint32));
	NormalJob         job;
	guint32           c;
	guint32           j;
	gsize             i;

	if (n_points == 0)
		return;
	self->serial++;
	for (i = 0; i < n_points; i++)
	{
		const gfloat *at = _lrg_sculpt_core_position (self, points[i]);

		if (self->point_leaf[points[i]] != SC_NONE)
		{
			grow_box (get_leaf (self, self->point_leaf[points[i]]), at);
			get_leaf (self, self->point_leaf[points[i]])->loose = TRUE;
		}
		if (self->mark[points[i]] == SC_NONE)
		{
			self->mark[points[i]] = 0;
			g_array_append_val (dirty, points[i]);
		}
		for (c = self->first[points[i]]; c != SC_NONE; c = self->next_corner[c])
		{
			ScLeaf *leaf = get_leaf (self, self->tri_leaf[c / 3]);

			grow_box (leaf, at);
			leaf->loose = TRUE;
			for (j = c / 3 * 3; j < c / 3 * 3 + 3; j++)
			{
				guint32 p = _lrg_sculpt_core_corner_point (self, j);

				if (self->mark[p] != SC_NONE)
					continue;
				self->mark[p] = 0;
				g_array_append_val (dirty, p);
			}
		}
	}
	job.core = self;
	job.points = (const guint32 *) (gpointer) dirty->data;
	_lrg_modelling_parallel (dirty->len, 1024, _lrg_sculpt_core_get_threads (self, dirty->len), update_normals, &job);
	for (i = 0; i < dirty->len; i++)
		self->mark[job.points[i]] = SC_NONE;
	_lrg_sculpt_core_touched (self, job.points, dirty->len);
}

void
_lrg_sculpt_core_touched (LrgSculptCore *self,
                          const guint32 *points,
                          gsize          n_points)
{
	guint32 c;
	gsize   i;

	if (n_points == 0)
		return;
	self->serial++;
	for (i = 0; i < n_points; i++)
		for (c = self->first[points[i]]; c != SC_NONE; c = self->next_corner[c])
			get_leaf (self, self->tri_leaf[c / 3])->shape_serial = self->serial;
}

/* ==========================================================================
 * Life
 * ========================================================================== */

/* Whether every vertex is once in the chain of its head, at its place. */
static gboolean
check_links (const LrgMeshData  *mesh,
             const guint32      *point,
             const guint32      *next,
             const guint32      *group,
             GError            **error)
{
	const gfloat      *positions = lrg_mesh_data_get_positions (mesh, NULL);
	guint              n = lrg_mesh_data_get_n_vertices (mesh);
	g_autofree guint8 *seen = g_new0 (guint8, MAX (n, 1));
	guint              n_seen = 0;
	guint32            i;
	guint32            v;

	for (i = 0; i < n; i++)
	{
		if (point[i] >= n || group[i] >= n || point[point[i]] != point[i] || group[group[i]] != group[i] ||
		    point[group[i]] != point[i])
			break;
		if (point[i] != i)
			continue;
		for (v = i; v < n && !seen[v] && point[v] == i &&
		     memcmp (positions + (gsize) v * 3, positions + (gsize) i * 3, 12) == 0; v = next[v])
		{
			seen[v] = TRUE;
			n_seen++;
		}
		if (v != SC_NONE)
			break;
	}
	if (i == n && n_seen == n)
		return TRUE;
	g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
	                     "the points do not belong to the mesh");
	return FALSE;
}

LrgSculptCore *
_lrg_sculpt_core_new (const LrgMeshData  *mesh,
                      GError            **error)
{
	return _lrg_sculpt_core_new_linked (mesh, NULL, NULL, NULL, error);
}

LrgSculptCore *
_lrg_sculpt_core_new_linked (const LrgMeshData  *mesh,
                             const guint32      *point,
                             const guint32      *next,
                             const guint32      *group,
                             GError            **error)
{
	LrgSculptCore      *self;
	g_autofree guint32 *tris = NULL;
	guint               n;
	guint               n_triangles;
	guint               n_submeshes;
	guint               s;
	guint32             i;

	if (!_lrg_modelling_check_mesh (mesh, error) ||
	    (point != NULL && !check_links (mesh, point, next, group, error)))
		return NULL;
	self = g_new0 (LrgSculptCore, 1);
	self->mesh = lrg_mesh_data_copy (mesh);
	self->leaves = g_ptr_array_new_with_free_func (leaf_free);
	self->dead_vertices = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->dead_triangles = g_array_new (FALSE, FALSE, sizeof (guint32));
	lrg_mesh_data_remove_attribute (self->mesh, LRG_MESH_ATTRIBUTE_TANGENT);
	n = lrg_mesh_data_get_n_vertices (mesh);
	n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	_lrg_sculpt_core_reserve (self, n, n_triangles);

	if (point != NULL)
	{
		memcpy (self->point, point, n * sizeof (guint32));
		memcpy (self->next, next, n * sizeof (guint32));
		memcpy (self->group, group, n * sizeof (guint32));
	}
	else
	{
		/* numbers of the first vertex at each place, which is the head */
		g_autofree guint32 *ids = _lrg_modelling_position_ids (self->mesh);
		g_autofree guint32 *groups = _lrg_modelling_shading_groups (self->mesh, ids);

		memcpy (self->point, ids, n * sizeof (guint32));
		memcpy (self->group, groups, n * sizeof (guint32));
		memset (self->next, 0xff, n * sizeof (guint32));
		for (i = n; i-- > 0; )
			if (ids[i] != i)
			{
				self->next[i] = self->next[ids[i]];
				self->next[ids[i]] = i;
			}
		/* -0 and 0 are one place, but not the same bits */
		for (i = 0; i < n; i++)
			memcpy (lrg_mesh_data_edit_positions (self->mesh) + (gsize) i * 3,
			        _lrg_sculpt_core_position (self, ids[i]), 12);
	}
	_lrg_modelling_group_normals (self->mesh, self->group, FALSE);
	lrg_mesh_data_set_smooth (self->mesh, TRUE);
	_lrg_mesh_data_drop_faces (self->mesh);
	for (i = n_triangles * 3; i-- > 0; )
	{
		guint32 p = _lrg_sculpt_core_corner_point (self, i);

		self->next_corner[i] = self->first[p];
		self->first[p] = i;
	}

	tris = g_new (guint32, n_triangles);
	for (i = 0; i < n_triangles; i++)
		tris[i] = i;
	n_submeshes = lrg_mesh_data_get_n_submeshes (self->mesh);
	for (s = 0; s < n_submeshes; s++)
	{
		gsize first = 0;
		gsize count = 0;

		lrg_mesh_data_get_submesh (self->mesh, s, NULL, NULL, &first, &count);
		for (i = 0; i < count / 3; i++)
			self->tri_submesh[first / 3 + i] = s;
		if (count > 0)
			build_leaves (self, tris + first / 3, count / 3, s);
	}
	for (i = 0; i < n; i++)
	{
		/* points without a triangle move too: any leaf will do */
		guint32 leaf;

		if (self->point[i] != i)
			continue;
		leaf = self->first[i] != SC_NONE ? self->tri_leaf[self->first[i] / 3] : 0;
		self->point_leaf[i] = leaf;
		self->point_slot[i] = _lrg_sculpt_list_add (&get_leaf (self, leaf)->points, i);
	}
	for (i = 0; i < self->leaves->len; i++)
		get_leaf (self, i)->loose = TRUE;
	{
		g_autofree guint32 *points = g_new (guint32, n);
		NormalJob           job;
		guint               n_points = 0;

		for (i = 0; i < n; i++)
			if (self->point[i] == i && self->first[i] != SC_NONE)
				points[n_points++] = i;
		job.core = self;
		job.points = points;
		_lrg_modelling_parallel (n_points, 4096, _lrg_sculpt_core_get_threads (self, n_points), update_normals,
		                         &job);
	}
	_lrg_sculpt_core_tidy_leaves (self);
	return self;
}

void
_lrg_sculpt_core_free (LrgSculptCore *self)
{
	if (self == NULL)
		return;
	g_clear_pointer (&self->edit, _lrg_sculpt_edit_free);
	lrg_mesh_data_free (self->mesh);
	g_free (self->point);
	g_free (self->next);
	g_free (self->group);
	g_free (self->vertex_flags);
	g_free (self->first);
	g_free (self->normals);
	g_free (self->point_leaf);
	g_free (self->point_slot);
	g_free (self->mark);
	g_free (self->next_corner);
	g_free (self->tri_submesh);
	g_free (self->sets);
	g_free (self->tri_flags);
	g_free (self->tri_leaf);
	g_free (self->tri_slot);
	g_ptr_array_unref (self->leaves);
	g_array_unref (self->dead_vertices);
	g_array_unref (self->dead_triangles);
	g_free (self);
}

/* ==========================================================================
 * Search
 * ========================================================================== */

/* Squared distance of a point to a box, 0 inside. */
static gdouble
box_distance2 (const ScLeaf  *leaf,
               const gdouble *p)
{
	gdouble sum = 0.0;
	gint    k;

	for (k = 0; k < 3; k++)
	{
		gdouble d = MAX (MAX ((gdouble) leaf->min[k] - p[k], p[k] - leaf->max[k]), 0.0);

		sum += d * d;
	}
	return sum;
}

typedef struct
{
	LrgSculptCore *core;
	const gdouble *center;
	gdouble        radius;
	const guint32 *leaves;
	GArray       **found;
} FindJob;

static void
find_in_leaves (gsize    first,
                gsize    last,
                gpointer user_data)
{
	const FindJob *job = (const FindJob *) user_data;
	gdouble        r2 = job->radius * job->radius;
	gsize          i;
	guint          j;

	for (i = first; i < last; i++)
	{
		const ScLeaf *leaf = get_leaf (job->core, job->leaves[i]);

		job->found[i] = g_array_new (FALSE, FALSE, sizeof (ScNear));
		for (j = 0; j < leaf->points.n; j++)
		{
			const gfloat *at = _lrg_sculpt_core_position (job->core, leaf->points.items[j]);
			gdouble       x = at[0] - job->center[0];
			gdouble       y = at[1] - job->center[1];
			gdouble       z = at[2] - job->center[2];
			gdouble       d2 = x * x + y * y + z * z;
			ScNear        near;

			if (d2 >= r2 || job->core->vertex_flags[leaf->points.items[j]] & SC_DEAD)
				continue;
			near.point = leaf->points.items[j];
			near.distance = sqrt (d2);
			g_array_append_val (job->found[i], near);
		}
	}
}

/* Sorts by point, in as many passes as the largest number needs. */
static void
sort_near (GArray  *items,
           guint32  largest)
{
	g_autofree ScNear *other = NULL;
	ScNear            *from = (ScNear *) (gpointer) items->data;
	ScNear            *to;
	guint              shift;

	if (items->len < 2)
		return;
	to = other = g_new (ScNear, items->len);
	for (shift = 0; shift < 32 && largest >> shift != 0; shift += 11)
	{
		guint   counts[2049];
		ScNear *swap;
		guint   i;

		memset (counts, 0, sizeof counts);
		for (i = 0; i < items->len; i++)
			counts[((from[i].point >> shift) & 2047) + 1]++;
		for (i = 0; i < 2048; i++)
			counts[i + 1] += counts[i];
		for (i = 0; i < items->len; i++)
			to[counts[(from[i].point >> shift) & 2047]++] = from[i];
		swap = from;
		from = to;
		to = swap;
	}
	if (from != (ScNear *) (gpointer) items->data)
		memcpy (items->data, from, items->len * sizeof (ScNear));
}

void
_lrg_sculpt_core_find_points (LrgSculptCore *self,
                              const gdouble *center,
                              gdouble        radius,
                              GArray        *out)
{
	g_autofree guint32 *leaves = g_new (guint32, self->leaves->len);
	g_autofree GArray **found = NULL;
	FindJob             job;
	gsize               n_points = 0;
	guint               n = 0;
	guint               i;

	g_array_set_size (out, 0);
	for (i = 0; i < self->leaves->len; i++)
	{
		const ScLeaf *leaf = get_leaf (self, i);

		if (leaf->points.n == 0 || box_distance2 (leaf, center) >= radius * radius)
			continue;
		leaves[n++] = i;
		n_points += leaf->points.n;
	}
	found = g_new0 (GArray *, MAX (n, 1));
	job.core = self;
	job.center = center;
	job.radius = radius;
	job.leaves = leaves;
	job.found = found;
	_lrg_modelling_parallel (n, 2, _lrg_sculpt_core_get_threads (self, n_points / 4), find_in_leaves, &job);
	for (i = 0; i < n; i++)
	{
		g_array_append_vals (out, found[i]->data, found[i]->len);
		g_array_unref (found[i]);
	}
	sort_near (out, self->mesh->n_vertices);
}

/* Squared distance of a point to a triangle. */
static gdouble
triangle_distance2 (const gdouble *p,
                    const gfloat  *fa,
                    const gfloat  *fb,
                    const gfloat  *fc)
{
	gdouble ab[3];
	gdouble ac[3];
	gdouble ap[3];
	gdouble n[3];
	gdouble best = G_MAXDOUBLE;
	gdouble d00;
	gdouble d01;
	gdouble d11;
	gdouble d20;
	gdouble d21;
	gdouble det;
	gint    e;
	gint    k;

	for (k = 0; k < 3; k++)
	{
		ab[k] = (gdouble) fb[k] - fa[k];
		ac[k] = (gdouble) fc[k] - fa[k];
		ap[k] = p[k] - fa[k];
	}
	d00 = _lrg_mv_dot (ab, ab);
	d01 = _lrg_mv_dot (ab, ac);
	d11 = _lrg_mv_dot (ac, ac);
	d20 = _lrg_mv_dot (ap, ab);
	d21 = _lrg_mv_dot (ap, ac);
	det = d00 * d11 - d01 * d01;
	if (det > 0.0)
	{
		gdouble v = (d11 * d20 - d01 * d21) / det;
		gdouble w = (d00 * d21 - d01 * d20) / det;

		if (v >= 0.0 && w >= 0.0 && v + w <= 1.0)
		{
			gdouble height;

			_lrg_mv_cross (ab, ac, n);
			height = _lrg_mv_dot (n, ap);
			return height * height / _lrg_mv_dot (n, n);
		}
	}
	for (e = 0; e < 3; e++)
	{
		const gfloat *from = e == 0 ? fa : e == 1 ? fb : fc;
		const gfloat *to = e == 0 ? fb : e == 1 ? fc : fa;

		best = MIN (best, _lrg_sculpt_segment_distance2 (p, from, to));
	}
	return best;
}

gdouble
_lrg_sculpt_segment_distance2 (const gdouble *p,
                               const gfloat  *a,
                               const gfloat  *b)
{
	gdouble along[3];
	gdouble to[3];
	gdouble length2;
	gdouble t = 0.0;
	gint    k;

	for (k = 0; k < 3; k++)
	{
		along[k] = (gdouble) b[k] - a[k];
		to[k] = p[k] - a[k];
	}
	length2 = _lrg_mv_dot (along, along);
	if (length2 > 0.0)
		t = CLAMP (_lrg_mv_dot (to, along) / length2, 0.0, 1.0);
	for (k = 0; k < 3; k++)
		to[k] -= along[k] * t;
	return _lrg_mv_dot (to, to);
}

static int
compare_u32 (const void *a,
             const void *b)
{
	guint32 x = *(const guint32 *) a;
	guint32 y = *(const guint32 *) b;

	return x < y ? -1 : x > y;
}

void
_lrg_sculpt_core_find_triangles (LrgSculptCore *self,
                                 const gdouble *center,
                                 gdouble        radius,
                                 GArray        *out)
{
	gdouble r2 = radius * radius;
	guint   i;
	guint   j;
	gint    k;

	g_array_set_size (out, 0);
	for (i = 0; i < self->leaves->len; i++)
	{
		const ScLeaf *leaf = get_leaf (self, i);

		if (leaf->tris.n == 0 || box_distance2 (leaf, center) >= r2)
			continue;
		for (j = 0; j < leaf->tris.n; j++)
		{
			const guint32 *v = self->mesh->indices + (gsize) leaf->tris.items[j] * 3;
			const gfloat  *a = _lrg_sculpt_core_position (self, v[0]);
			const gfloat  *b = _lrg_sculpt_core_position (self, v[1]);
			const gfloat  *c = _lrg_sculpt_core_position (self, v[2]);

			for (k = 0; k < 3; k++)
				if (MIN (a[k], MIN (b[k], c[k])) > center[k] + radius ||
				    MAX (a[k], MAX (b[k], c[k])) < center[k] - radius)
					break;
			if (k == 3 && triangle_distance2 (center, a, b, c) < r2)
				g_array_append_val (out, leaf->tris.items[j]);
		}
	}
	if (out->len > 1)
		qsort (out->data, out->len, sizeof (guint32), compare_u32);
}

typedef struct
{
	gdouble at;
	guint32 leaf;
} Entry;

static int
compare_entries (const void *a,
                 const void *b)
{
	const Entry *x = (const Entry *) a;
	const Entry *y = (const Entry *) b;

	if (x->at != y->at)
		return x->at < y->at ? -1 : 1;
	return x->leaf < y->leaf ? -1 : x->leaf > y->leaf;
}

gboolean
_lrg_sculpt_core_ray (LrgSculptCore *self,
                      const gdouble *origin,
                      const gdouble *direction,
                      guint32       *out_triangle,
                      gdouble       *out_u,
                      gdouble       *out_v,
                      gdouble       *out_distance)
{
	g_autofree Entry *entries = g_new (Entry, MAX (self->leaves->len, 1));
	gdouble           nearest = G_MAXDOUBLE;
	guint             n = 0;
	guint             i;
	guint             j;
	gint              k;

	*out_triangle = SC_NONE;
	for (i = 0; i < self->leaves->len; i++)
	{
		const ScLeaf *leaf = get_leaf (self, i);
		gdouble       from = 0.0;
		gdouble       to = G_MAXDOUBLE;

		if (leaf->tris.n == 0)
			continue;
		for (k = 0; k < 3 && from <= to; k++)
		{
			/* a little room for rounding */
			gdouble slack = 1e-6 * ((gdouble) leaf->max[k] - leaf->min[k] + fabs (leaf->min[k]) +
			                        fabs (leaf->max[k]));
			gdouble low = leaf->min[k] - slack - origin[k];
			gdouble high = leaf->max[k] + slack - origin[k];

			if (direction[k] == 0.0)
			{
				if (low > 0.0 || high < 0.0)
					to = -1.0;
				continue;
			}
			low /= direction[k];
			high /= direction[k];
			from = MAX (from, MIN (low, high));
			to = MIN (to, MAX (low, high));
		}
		if (from > to)
			continue;
		entries[n].at = from;
		entries[n++].leaf = i;
	}
	qsort (entries, n, sizeof (Entry), compare_entries);
	for (i = 0; i < n && entries[i].at <= nearest; i++)
	{
		const ScLeaf *leaf = get_leaf (self, entries[i].leaf);

		for (j = 0; j < leaf->tris.n; j++)
		{
			const guint32 *index = self->mesh->indices + (gsize) leaf->tris.items[j] * 3;
			const gfloat  *a = _lrg_sculpt_core_position (self, index[0]);
			const gfloat  *b = _lrg_sculpt_core_position (self, index[1]);
			const gfloat  *c = _lrg_sculpt_core_position (self, index[2]);
			gdouble        e1[3];
			gdouble        e2[3];
			gdouble        s[3];
			gdouble        h[3];
			gdouble        q[3];
			gdouble        det;
			gdouble        u;
			gdouble        v;
			gdouble        at;

			for (k = 0; k < 3; k++)
			{
				e1[k] = (gdouble) b[k] - a[k];
				e2[k] = (gdouble) c[k] - a[k];
				s[k] = origin[k] - a[k];
			}
			_lrg_mv_cross (direction, e2, h);
			det = _lrg_mv_dot (e1, h);
			if (!(det > 0.0))
				continue;      /* the back, or edge on */
			u = _lrg_mv_dot (s, h) / det;
			_lrg_mv_cross (s, e1, q);
			v = _lrg_mv_dot (direction, q) / det;
			at = _lrg_mv_dot (e2, q) / det;
			if (u < 0.0 || v < 0.0 || u + v > 1.0 || at < 0.0 || at > nearest ||
			    (at == nearest && leaf->tris.items[j] > *out_triangle))
				continue;
			nearest = at;
			*out_triangle = leaf->tris.items[j];
			*out_u = u;
			*out_v = v;
		}
	}
	*out_distance = nearest;
	return nearest < G_MAXDOUBLE;
}

void
_lrg_sculpt_core_neighbours (LrgSculptCore *self,
                             guint32        point,
                             gboolean       all,
                             GArray        *out,
                             gboolean      *out_border)
{
	guint32 *items;
	gboolean border = FALSE;
	guint32  c;
	guint    i;
	guint    j;
	guint    n = 0;

	g_array_set_size (out, 0);
	for (c = self->first[point]; c != SC_NONE; c = self->next_corner[c])
	{
		guint32 b = _lrg_sculpt_core_corner_point (self, c / 3 * 3 + (c + 1) % 3);
		guint32 d = _lrg_sculpt_core_corner_point (self, c / 3 * 3 + (c + 2) % 3);

		if (b != point)
			g_array_append_val (out, b);
		if (d != point)
			g_array_append_val (out, d);
	}
	items = (guint32 *) (gpointer) out->data;
	/* a handful of numbers: sorted in place */
	if (out->len > 48)
		qsort (items, out->len, sizeof (guint32), compare_u32);
	else
		for (i = 1; i < out->len; i++)
		{
			guint32 item = items[i];

			for (j = i; j > 0 && items[j - 1] > item; j--)
				items[j] = items[j - 1];
			items[j] = item;
		}
	for (i = 0; i < out->len && !border; )
	{
		for (j = i + 1; j < out->len && items[j] == items[i]; j++)
			;
		border = j - i == 1;
		i = j;
	}
	for (i = 0; i < out->len; )
	{
		for (j = i + 1; j < out->len && items[j] == items[i]; j++)
			;
		if (all || !border || j - i == 1)
			items[n++] = items[i];
		i = j;
	}
	g_array_set_size (out, n);
	if (out_border != NULL)
		*out_border = border;
}

/* ==========================================================================
 * Layers
 * ========================================================================== */

gfloat *
_lrg_sculpt_core_mask (LrgSculptCore *self,
                       gboolean       create)
{
	const LrgMeshLayer *layer = _lrg_mesh_data_find_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER);

	if ((layer == NULL || layer->n_components != 1) && create)
	{
		lrg_mesh_data_remove_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER);
		lrg_mesh_data_add_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER, 1, 0.0f);
		layer = _lrg_mesh_data_find_layer (self->mesh, LRG_MESH_SCULPT_MASK_LAYER);
	}
	return layer != NULL && layer->n_components == 1 ? layer->data : NULL;
}

guint32 *
_lrg_sculpt_core_ensure_sets (LrgSculptCore *self)
{
	if (self->sets == NULL)
		self->sets = g_new0 (guint32, self->cap_triangles);
	return self->sets;
}

/* ==========================================================================
 * Records
 * ========================================================================== */

static const guint8 recorded_bits[SC_N_CHANNELS] = {
	1 << SC_POSITION, 1 << SC_MASK, 1 << SC_COLOR, 1 << SC_SET, 1 << SC_VERTEX, 1 << SC_TRIANGLE
};

static void
channel_add (ScEdit        *edit,
             ScChannelId    id,
             guint32        item,
             gconstpointer  data,
             gsize          size)
{
	ScChannel *channel = &edit->channels[id];

	if (channel->ids == NULL)
	{
		channel->ids = g_array_new (FALSE, FALSE, sizeof (guint32));
		channel->data = g_byte_array_new ();
	}
	g_array_append_val (channel->ids, item);
	if (size > 0)
		g_byte_array_append (channel->data, (const guint8 *) data, (guint) size);
}

static inline guint32
channel_id (const ScChannel *channel,
            guint            i)
{
	return g_array_index (channel->ids, guint32, i);
}

static guint
channel_length (const ScChannel *channel)
{
	return channel->ids != NULL ? channel->ids->len : 0;
}

/* The attributes of a mesh as bits, without normals, which are computed. */
static guint
attribute_bits (const LrgMeshData *mesh)
{
	guint bits = 0;
	gint  i;

	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
		if (mesh->attrs[i] != NULL && i != LRG_MESH_ATTRIBUTE_NORMAL)
			bits |= 1u << i;
	return bits;
}

static gsize
vertex_stride (const LrgMeshData *mesh,
               guint              attributes,
               guint              n_layers)
{
	gsize size = 3 * sizeof (guint32);
	guint i;

	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
		if (attributes & (1u << i))
			size += _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);
	for (i = 0; i < n_layers; i++)
		size += ((const LrgMeshLayer *) g_ptr_array_index (mesh->layers, i))->n_components * sizeof (gfloat);
	return size;
}

/* Copies a vertex to (@save) or from a record. */
static void
copy_vertex (LrgSculptCore *self,
             guint32        v,
             guint8        *data,
             guint          attributes,
             guint          n_layers,
             gboolean       save)
{
	guint32 *links[3];
	guint    i;

	links[0] = &self->point[v];
	links[1] = &self->next[v];
	links[2] = &self->group[v];
	for (i = 0; i < 3; i++, data += sizeof (guint32))
	{
		if (save)
			memcpy (data, links[i], sizeof (guint32));
		else
			memcpy (links[i], data, sizeof (guint32));
	}
	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		gsize   stride = _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);
		guint8 *at;

		if (!(attributes & (1u << i)))
		{
			gint k;

			/* colours are newer than the record: white as they began */
			if (!save && i == LRG_MESH_ATTRIBUTE_COLOR && self->mesh->attrs[i] != NULL)
				for (k = 0; k < 4; k++)
					((gfloat *) self->mesh->attrs[i])[(gsize) v * 4 + (gsize) k] = 1.0f;
			continue;
		}
		at = (guint8 *) self->mesh->attrs[i] + v * stride;
		if (save)
			memcpy (data, at, stride);
		else
			memcpy (at, data, stride);
		data += stride;
	}
	for (i = 0; i < self->mesh->layers->len; i++)
	{
		LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (self->mesh->layers, i);
		gfloat       *at = layer->data + (gsize) v * layer->n_components;
		gsize         stride = layer->n_components * sizeof (gfloat);
		guint         k;

		if (i < n_layers)
		{
			if (save)
				memcpy (data, at, stride);
			else
				memcpy (at, data, stride);
			data += stride;
		}
		else if (!save)
		{
			/* the layer is newer than the record */
			for (k = 0; k < layer->n_components; k++)
				at[k] = layer->default_value;
		}
	}
}

/* The first record of a changed triangle or vertex list: remember the
 * sizes. */
static void
record_topology (LrgSculptCore *self)
{
	ScEdit *edit = self->edit;
	guint   i;

	if (edit->submesh_counts != NULL)
		return;
	edit->attributes = attribute_bits (self->mesh);
	edit->n_layers = self->mesh->layers->len;
	edit->n_vertices = self->mesh->n_vertices;
	edit->n_triangles = (guint) (self->mesh->n_indices / 3);
	edit->n_submeshes = lrg_mesh_data_get_n_submeshes (self->mesh);
	edit->submesh_counts = g_new0 (guint32, MAX (edit->n_submeshes, 1));
	for (i = 0; i < edit->n_submeshes; i++)
	{
		gsize count = 0;

		lrg_mesh_data_get_submesh (self->mesh, i, NULL, NULL, NULL, &count);
		edit->submesh_counts[i] = (guint32) (count / 3);
	}
}

void
_lrg_sculpt_core_record_vertex (LrgSculptCore *self,
                                guint32        v)
{
	gsize               stride;
	g_autofree guint8  *data = NULL;

	record_topology (self);
	if (self->vertex_flags[v] & recorded_bits[SC_VERTEX])
		return;
	self->vertex_flags[v] |= recorded_bits[SC_VERTEX];
	stride = vertex_stride (self->mesh, self->edit->attributes, self->edit->n_layers);
	data = (guint8 *) g_malloc0 (stride);
	if (v < self->mesh->n_vertices)
		copy_vertex (self, v, data, self->edit->attributes, self->edit->n_layers, TRUE);
	channel_add (self->edit, SC_VERTEX, v, data, stride);
}

static void
get_triangle (const LrgSculptCore *self,
              guint32              t,
              ScTriangle          *out)
{
	memset (out, 0, sizeof *out);
	out->leaf = SC_NONE;
	if (t >= self->mesh->n_indices / 3)
		return;
	memcpy (out->v, self->mesh->indices + (gsize) t * 3, sizeof out->v);
	out->set = self->sets != NULL ? self->sets[t] : 0;
	out->leaf = self->tri_leaf[t];
}

void
_lrg_sculpt_core_record_triangle (LrgSculptCore *self,
                                  guint32        t)
{
	ScTriangle data;

	record_topology (self);
	if (self->tri_flags[t] & recorded_bits[SC_TRIANGLE])
		return;
	self->tri_flags[t] |= recorded_bits[SC_TRIANGLE];
	get_triangle (self, t, &data);
	channel_add (self->edit, SC_TRIANGLE, t, &data, sizeof data);
}

void
_lrg_sculpt_core_begin (LrgSculptCore *self)
{
	g_return_if_fail (self->edit == NULL);

	self->edit = g_new0 (ScEdit, 1);
}

ScEdit *
_lrg_sculpt_core_finish (LrgSculptCore *self)
{
	ScEdit *edit = self->edit;
	guint   total = 0;
	gint    c;
	guint   i;

	g_return_val_if_fail (edit != NULL, NULL);

	self->edit = NULL;
	for (c = 0; c < SC_N_CHANNELS; c++)
	{
		guint8 *flags = c == SC_SET || c == SC_TRIANGLE ? self->tri_flags : self->vertex_flags;

		for (i = 0; i < channel_length (&edit->channels[c]); i++)
			flags[channel_id (&edit->channels[c], i)] &= (guint8) ~recorded_bits[c];
		total += channel_length (&edit->channels[c]);
	}
	_lrg_sculpt_core_tidy_leaves (self);
	if (total == 0)
	{
		_lrg_sculpt_edit_free (edit);
		return NULL;
	}
	/* a growing array has up to twice the room it needs, which the undo
	 * limit does not see */
	for (c = 0; c < SC_N_CHANNELS; c++)
		if (edit->channels[c].data != NULL)
		{
			GByteArray *data = edit->channels[c].data;

			edit->channels[c].data = g_byte_array_new_take ((guint8 *) g_memdup2 (data->data, data->len), data->len);
			g_byte_array_unref (data);
		}
	return edit;
}

void
_lrg_sculpt_edit_free (ScEdit *edit)
{
	gint c;

	if (edit == NULL)
		return;
	for (c = 0; c < SC_N_CHANNELS; c++)
	{
		g_clear_pointer (&edit->channels[c].ids, g_array_unref);
		g_clear_pointer (&edit->channels[c].data, g_byte_array_unref);
	}
	g_free (edit->submesh_counts);
	g_free (edit);
}

gsize
_lrg_sculpt_edit_size (const ScEdit *edit)
{
	gsize size = sizeof *edit + edit->n_submeshes * sizeof (guint32);
	gint  c;

	for (c = 0; c < SC_N_CHANNELS; c++)
		if (edit->channels[c].ids != NULL)
			size += edit->channels[c].ids->len * sizeof (guint32) + edit->channels[c].data->len;
	return size;
}

static void
write_position (LrgSculptCore *self,
                guint32        point,
                const gfloat  *position)
{
	gfloat *positions = (gfloat *) self->mesh->attrs[LRG_MESH_ATTRIBUTE_POSITION];
	guint32 v;

	for (v = point; v != SC_NONE; v = self->next[v])
		memcpy (positions + (gsize) v * 3, position, 3 * sizeof (gfloat));
}

void
_lrg_sculpt_core_move_point (LrgSculptCore *self,
                             guint32        point,
                             const gfloat  *position)
{
	if (!(self->vertex_flags[point] & (recorded_bits[SC_POSITION] | recorded_bits[SC_VERTEX])))
	{
		self->vertex_flags[point] |= recorded_bits[SC_POSITION];
		channel_add (self->edit, SC_POSITION, point, _lrg_sculpt_core_position (self, point), 12);
	}
	write_position (self, point, position);
}

static void
write_mask (LrgSculptCore *self,
            guint32        point,
            gfloat         value)
{
	gfloat *mask = _lrg_sculpt_core_mask (self, TRUE);
	guint32 v;

	for (v = point; v != SC_NONE; v = self->next[v])
		mask[v] = value;
}

void
_lrg_sculpt_core_set_mask (LrgSculptCore *self,
                           guint32        point,
                           gfloat         value)
{
	if (!(self->vertex_flags[point] & (recorded_bits[SC_MASK] | recorded_bits[SC_VERTEX])))
	{
		self->vertex_flags[point] |= recorded_bits[SC_MASK];
		channel_add (self->edit, SC_MASK, point, _lrg_sculpt_core_mask (self, TRUE) + point, sizeof (gfloat));
	}
	write_mask (self, point, value);
}

void
_lrg_sculpt_core_set_color (LrgSculptCore *self,
                            guint32        vertex,
                            const gfloat  *rgba)
{
	gfloat *color = (gfloat *) _lrg_mesh_data_ensure_attribute (self->mesh, LRG_MESH_ATTRIBUTE_COLOR) +
	                (gsize) vertex * 4;

	if (!(self->vertex_flags[vertex] & (recorded_bits[SC_COLOR] | recorded_bits[SC_VERTEX])))
	{
		self->vertex_flags[vertex] |= recorded_bits[SC_COLOR];
		channel_add (self->edit, SC_COLOR, vertex, color, 16);
	}
	memcpy (color, rgba, 16);
}

void
_lrg_sculpt_core_set_set (LrgSculptCore *self,
                          guint32        triangle,
                          guint32        set)
{
	guint32 *sets = _lrg_sculpt_core_ensure_sets (self);

	if (!(self->tri_flags[triangle] & (recorded_bits[SC_SET] | recorded_bits[SC_TRIANGLE])))
	{
		self->tri_flags[triangle] |= recorded_bits[SC_SET];
		channel_add (self->edit, SC_SET, triangle, &sets[triangle], sizeof (guint32));
	}
	sets[triangle] = set;
}

/* ==========================================================================
 * Undo
 * ========================================================================== */

void
_lrg_sculpt_core_set_submesh_counts (LrgSculptCore *self,
                                     const guint32 *counts)
{
	gsize first = 0;
	guint i;

	for (i = 0; self->mesh->submeshes != NULL && i < self->mesh->submeshes->len; i++)
	{
		LrgMeshSubmesh *submesh = &g_array_index (self->mesh->submeshes, LrgMeshSubmesh, i);

		submesh->first = first;
		submesh->count = (gsize) counts[i] * 3;
		first += submesh->count;
	}
}

static void
swap_simple (LrgSculptCore *self,
             ScEdit        *edit,
             GArray        *moved,
             GArray        *touched)
{
	ScChannel *channel = &edit->channels[SC_POSITION];
	guint      i;

	for (i = 0; i < channel_length (channel); i++)
	{
		guint32 p = channel_id (channel, i);
		gfloat *other = (gfloat *) (gpointer) (channel->data->data + (gsize) i * 12);
		gfloat  now[3];

		memcpy (now, _lrg_sculpt_core_position (self, p), sizeof now);
		write_position (self, p, other);
		memcpy (other, now, sizeof now);
		g_array_append_val (moved, p);
	}
	channel = &edit->channels[SC_MASK];
	for (i = 0; i < channel_length (channel); i++)
	{
		guint32 p = channel_id (channel, i);
		gfloat *other = (gfloat *) (gpointer) channel->data->data + i;
		gfloat  now = _lrg_sculpt_core_mask (self, TRUE)[p];

		write_mask (self, p, *other);
		*other = now;
		g_array_append_val (touched, p);
	}
	channel = &edit->channels[SC_COLOR];
	for (i = 0; i < channel_length (channel); i++)
	{
		guint32 v = channel_id (channel, i);
		gfloat *color = (gfloat *) self->mesh->attrs[LRG_MESH_ATTRIBUTE_COLOR] + (gsize) v * 4;
		gfloat *other = (gfloat *) (gpointer) channel->data->data + (gsize) i * 4;
		gfloat  now[4];

		memcpy (now, color, sizeof now);
		memcpy (color, other, sizeof now);
		memcpy (other, now, sizeof now);
		g_array_append_val (touched, self->point[v]);
	}
	channel = &edit->channels[SC_SET];
	for (i = 0; i < channel_length (channel); i++)
	{
		guint32  t = channel_id (channel, i);
		guint32 *other = (guint32 *) (gpointer) channel->data->data + i;
		guint32  now = self->sets[t];
		guint32  p = _lrg_sculpt_core_corner_point (self, t * 3);

		self->sets[t] = *other;
		*other = now;
		g_array_append_val (touched, p);
	}
}

static void
swap_topology (LrgSculptCore *self,
               ScEdit        *edit,
               GArray        *moved)
{
	ScChannel          *vertices = &edit->channels[SC_VERTEX];
	ScChannel          *triangles = &edit->channels[SC_TRIANGLE];
	g_autofree guint32 *counts = NULL;
	g_autofree guint8  *old_vertices = NULL;
	guint               n_vertices = self->mesh->n_vertices;
	guint               n_triangles = (guint) (self->mesh->n_indices / 3);
	guint               attributes = attribute_bits (self->mesh);
	guint               n_layers = self->mesh->layers->len;
	gsize               old_stride = vertex_stride (self->mesh, edit->attributes, edit->n_layers);
	gsize               stride = vertex_stride (self->mesh, attributes, n_layers);
	guint               i;
	guint               s;

	/* out of all lists with everything that changes */
	for (i = 0; i < channel_length (triangles); i++)
		if (channel_id (triangles, i) < n_triangles)
		{
			/* the leaf goes into the record */
			ScTriangle now;
			ScTriangle *other = (ScTriangle *) (gpointer) triangles->data->data + i;

			get_triangle (self, channel_id (triangles, i), &now);
			_lrg_sculpt_core_detach_triangle (self, channel_id (triangles, i));
			memcpy (self->mesh->indices + (gsize) channel_id (triangles, i) * 3, other->v, sizeof now.v);
			if (other->set != now.set)
				_lrg_sculpt_core_ensure_sets (self)[channel_id (triangles, i)] = other->set;
			self->tri_slot[channel_id (triangles, i)] = other->leaf;
			*other = now;
		}
	for (i = 0; i < channel_length (vertices); i++)
		if (channel_id (vertices, i) < n_vertices)
			_lrg_sculpt_core_detach_point (self, channel_id (vertices, i));

	_lrg_sculpt_core_reserve (self, edit->n_vertices, edit->n_triangles);
	if (edit->n_vertices > n_vertices)
		_lrg_mesh_data_resize_vertices (self->mesh, edit->n_vertices);
	/* vertices: all are saved before one is written */
	old_vertices = (guint8 *) g_malloc0 (MAX (channel_length (vertices) * stride, 1));
	for (i = 0; i < channel_length (vertices); i++)
		if (channel_id (vertices, i) < n_vertices)
			copy_vertex (self, channel_id (vertices, i), old_vertices + i * stride, attributes, n_layers, TRUE);
	for (i = 0; i < channel_length (vertices); i++)
		if (channel_id (vertices, i) < edit->n_vertices)
			copy_vertex (self, channel_id (vertices, i), vertices->data->data + i * old_stride,
			             edit->attributes, edit->n_layers, FALSE);
	if (channel_length (vertices) > 0)
	{
		g_byte_array_unref (vertices->data);
		vertices->data = g_byte_array_new_take (g_steal_pointer (&old_vertices),
		                                        channel_length (vertices) * stride);
	}
	if (edit->n_vertices < n_vertices)
		_lrg_mesh_data_resize_vertices (self->mesh, edit->n_vertices);

	/* triangles that are only in the other state */
	self->mesh->n_indices = (gsize) edit->n_triangles * 3;
	for (i = 0; i < channel_length (triangles); i++)
	{
		guint32     t = channel_id (triangles, i);
		ScTriangle *other = (ScTriangle *) (gpointer) triangles->data->data + i;

		if (t < n_triangles || t >= edit->n_triangles)
			continue;
		memcpy (self->mesh->indices + (gsize) t * 3, other->v, sizeof other->v);
		if (self->sets != NULL)
			self->sets[t] = other->set;
		self->tri_slot[t] = other->leaf;
		memset (other, 0, sizeof *other);
	}
	counts = g_new0 (guint32, MAX (edit->n_submeshes, 1));
	for (s = 0; s < edit->n_submeshes; s++)
	{
		gsize count = 0;

		lrg_mesh_data_get_submesh (self->mesh, s, NULL, NULL, NULL, &count);
		counts[s] = self->mesh->submeshes != NULL ? (guint32) (count / 3) : n_triangles;
	}
	_lrg_sculpt_core_set_submesh_counts (self, edit->submesh_counts);

	/* back into the lists */
	for (i = 0; i < channel_length (triangles); i++)
	{
		guint32 t = channel_id (triangles, i);
		guint   k;

		if (t >= edit->n_triangles)
			continue;
		self->tri_submesh[t] = lrg_mesh_data_get_triangle_submesh (self->mesh, t);
		_lrg_sculpt_core_attach_triangle (self, t, self->tri_slot[t]);
		for (k = 0; k < 3; k++)
		{
			guint32 p = _lrg_sculpt_core_corner_point (self, t * 3 + k);

			g_array_append_val (moved, p);
		}
	}
	for (i = 0; i < channel_length (vertices); i++)
	{
		guint32 v = channel_id (vertices, i);

		if (v >= edit->n_vertices || self->point[v] != v)
			continue;
		_lrg_sculpt_core_attach_point (self, v, self->first[v] != SC_NONE ? self->tri_leaf[self->first[v] / 3] : 0);
		g_array_append_val (moved, v);
	}
	g_free (edit->submesh_counts);
	edit->submesh_counts = g_steal_pointer (&counts);
	edit->attributes = attributes;
	edit->n_layers = n_layers;
	edit->n_vertices = n_vertices;
	edit->n_triangles = n_triangles;
	self->topology_changed = TRUE;
}

void
_lrg_sculpt_core_swap (LrgSculptCore *self,
                       ScEdit        *edit)
{
	g_autoptr(GArray) moved = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray) touched = g_array_new (FALSE, FALSE, sizeof (guint32));
	gint              step;

	g_return_if_fail (self->edit == NULL);

	self->serial++;
	/* a point can have a record of its place and a later one of everything:
	 * undone in the opposite order */
	for (step = 0; step < 2; step++)
	{
		if ((step == 0) == !!edit->undone)
			swap_simple (self, edit, moved, touched);
		else if (edit->submesh_counts != NULL)
			swap_topology (self, edit, moved);
	}
	edit->undone = !edit->undone;
	if (edit->submesh_counts != NULL)
	{
		/* on the way there points were recorded that are gone now */
		guint i;
		guint n = 0;

		for (i = 0; i < moved->len; i++)
		{
			guint32 p = g_array_index (moved, guint32, i);

			if (p < self->mesh->n_vertices && self->point[p] == p)
				g_array_index (moved, guint32, n++) = p;
		}
		g_array_set_size (moved, n);
		for (i = n = 0; i < touched->len; i++)
		{
			guint32 p = g_array_index (touched, guint32, i);

			if (p < self->mesh->n_vertices && self->point[p] == p)
				g_array_index (touched, guint32, n++) = p;
		}
		g_array_set_size (touched, n);
	}
	_lrg_sculpt_core_moved (self, (const guint32 *) (gpointer) moved->data, moved->len);
	_lrg_sculpt_core_touched (self, (const guint32 *) (gpointer) touched->data, touched->len);
	_lrg_sculpt_core_tidy_leaves (self);
}

/* ==========================================================================
 * Checks
 * ========================================================================== */

#define CHECK(condition, ...) \
	G_STMT_START { \
		if (!(condition)) \
		{ \
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, __VA_ARGS__); \
			return FALSE; \
		} \
	} G_STMT_END

gboolean
_lrg_sculpt_core_check (LrgSculptCore  *self,
                        GError        **error)
{
	const LrgMeshData *mesh = self->mesh;
	guint              n_triangles = (guint) (mesh->n_indices / 3);
	gsize              n_corners = 0;
	gsize              n_in_leaves = 0;
	gsize              n_points = 0;
	gsize              n_points_in_leaves = 0;
	guint32            i;
	guint32            c;
	guint              j;
	gint               k;

	if (!lrg_mesh_data_validate (mesh, error))
		return FALSE;
	for (i = 0; i < mesh->n_vertices; i++)
	{
		guint32 head = self->point[i];
		guint32 v;

		CHECK (head < mesh->n_vertices && self->point[head] == head, "vertex %u: bad head %u", i, head);
		CHECK (self->point[self->group[i]] == head && self->group[self->group[i]] == self->group[i],
		       "vertex %u: bad group", i);
		CHECK (self->vertex_flags[i] == 0 || self->edit != NULL, "vertex %u: flags %x", i, self->vertex_flags[i]);
		CHECK (self->mark[i] == SC_NONE, "vertex %u: marked", i);
		CHECK (memcmp (_lrg_sculpt_core_position (self, i), _lrg_sculpt_core_position (self, head), 12) == 0,
		       "vertex %u is not at its point", i);
		for (v = head; v != SC_NONE && v != i; v = self->next[v])
			;
		CHECK (v == i, "vertex %u is not in its chain", i);
		if (head != i)
		{
			CHECK (self->first[i] == SC_NONE && self->point_leaf[i] == SC_NONE, "vertex %u has lists", i);
			continue;
		}
		n_points++;
		CHECK (self->point_leaf[i] < self->leaves->len &&
		       get_leaf (self, self->point_leaf[i])->points.items[self->point_slot[i]] == i,
		       "point %u is not in its leaf", i);
		for (c = self->first[i]; c != SC_NONE; c = self->next_corner[c])
		{
			CHECK (c / 3 < n_triangles && _lrg_sculpt_core_corner_point (self, c) == i, "point %u: bad corner", i);
			CHECK (self->next_corner[c] > c, "point %u: corners out of order", i);
			n_corners++;
		}
	}
	CHECK (n_corners == mesh->n_indices, "%" G_GSIZE_FORMAT " corners in lists", n_corners);
	for (i = 0; i < self->leaves->len; i++)
	{
		const ScLeaf *leaf = get_leaf (self, i);

		for (j = 0; j < leaf->tris.n; j++)
		{
			guint32 t = leaf->tris.items[j];

			CHECK (t < n_triangles && self->tri_leaf[t] == i && self->tri_slot[t] == j, "leaf %u: bad triangle", i);
			CHECK (self->tri_submesh[t] == leaf->submesh &&
			       self->tri_submesh[t] == lrg_mesh_data_get_triangle_submesh (mesh, t), "triangle %u: bad submesh", t);
			CHECK (self->tri_flags[t] == 0 || self->edit != NULL, "triangle %u: flags", t);
			for (k = 0; k < 9; k++)
			{
				gfloat x = _lrg_sculpt_core_position (self, mesh->indices[(gsize) t * 3 + (gsize) k / 3])[k % 3];

				CHECK (x >= leaf->min[k % 3] && x <= leaf->max[k % 3], "triangle %u outside its box", t);
			}
		}
		for (j = 0; j < leaf->points.n; j++)
			for (k = 0; k < 3; k++)
			{
				gfloat x = _lrg_sculpt_core_position (self, leaf->points.items[j])[k];

				CHECK (x >= leaf->min[k] && x <= leaf->max[k], "a point outside its box");
			}
		n_in_leaves += leaf->tris.n;
		n_points_in_leaves += leaf->points.n;
	}
	CHECK (n_in_leaves == n_triangles, "%" G_GSIZE_FORMAT " triangles in leaves", n_in_leaves);
	CHECK (n_points_in_leaves == n_points, "%" G_GSIZE_FORMAT " points in leaves", n_points_in_leaves);
	return TRUE;
}
