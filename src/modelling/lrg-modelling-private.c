/* lrg-modelling-private.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shared helpers of the modelling module.
 */

#include "config.h"

#include <stdlib.h>
#include <string.h>

#include "lrg-modelling-private.h"
#include "../scene/lrg-mesh-data-private.h"

#define MAX_THREADS (64)

/* cosine under which two normals at one place are a hard edge */
#define SAME_NORMAL (0.9995f)

/* ==========================================================================
 * Parallel loops
 * ========================================================================== */

/* A loop is shared by its caller and the helpers it asked the pool for.  A
 * helper that comes late finds nothing left to do and only drops its
 * reference, so a caller never waits for a busy pool. */
typedef struct
{
	gsize                 n;
	gsize                 grain;
	LrgModellingRangeFunc func;
	gpointer              user_data;
	GMutex                lock;
	GCond                 idle;
	gsize                 next;
	guint                 working;
	guint                 refs;
} Loop;

guint
_lrg_modelling_n_threads (guint setting)
{
	if (setting == 0)
		setting = g_get_num_processors ();
	return CLAMP (setting, 1, MAX_THREADS);
}

static void
loop_unref_locked (Loop *loop)
{
	gboolean last = --loop->refs == 0;

	g_mutex_unlock (&loop->lock);
	if (!last)
		return;
	g_mutex_clear (&loop->lock);
	g_cond_clear (&loop->idle);
	g_free (loop);
}

/* Works until nothing is left; called and returns with the lock held. */
static void
loop_work (Loop *loop)
{
	loop->working++;
	while (loop->next < loop->n)
	{
		gsize first = loop->next;
		gsize last = loop->n - first > loop->grain ? first + loop->grain : loop->n;

		loop->next = last;
		g_mutex_unlock (&loop->lock);
		loop->func (first, last, loop->user_data);
		g_mutex_lock (&loop->lock);
	}
	if (--loop->working == 0)
		g_cond_broadcast (&loop->idle);
}

static void
loop_help (gpointer data,
           gpointer user_data)
{
	Loop *loop = (Loop *) data;

	g_mutex_lock (&loop->lock);
	loop_work (loop);
	loop_unref_locked (loop);
}

/* Threads that stay between loops: brushes run several for every dab. */
static GThreadPool *
get_helpers (void)
{
	static gsize helpers = 0;

	if (g_once_init_enter (&helpers))
	{
		GThreadPool *pool = g_thread_pool_new (loop_help, NULL, MAX_THREADS, FALSE, NULL);

		g_once_init_leave (&helpers, (gsize) pool);
	}
	return (GThreadPool *) helpers;
}

void
_lrg_modelling_parallel (gsize                 n,
                         gsize                 grain,
                         guint                 n_threads,
                         LrgModellingRangeFunc func,
                         gpointer              user_data)
{
	Loop  *loop;
	guint  wanted;
	guint  i;

	if (n == 0)
		return;
	grain = MAX (grain, 1);
	wanted = (guint) MIN ((gsize) MIN (n_threads, MAX_THREADS), (n - 1) / grain + 1);
	if (wanted <= 1)
	{
		func (0, n, user_data);
		return;
	}
	loop = g_new0 (Loop, 1);
	loop->n = n;
	loop->grain = grain;
	loop->func = func;
	loop->user_data = user_data;
	loop->refs = wanted;
	g_mutex_init (&loop->lock);
	g_cond_init (&loop->idle);
	/* a helper that cannot start stays queued, which is only slower */
	for (i = 1; i < wanted; i++)
		g_thread_pool_push (get_helpers (), loop, NULL);
	g_mutex_lock (&loop->lock);
	loop_work (loop);
	while (loop->working > 0)
		g_cond_wait (&loop->idle, &loop->lock);
	loop_unref_locked (loop);
}

/* ==========================================================================
 * Topology
 * ========================================================================== */

int
_lrg_modelling_compare_keys (const void *a,
                             const void *b)
{
	guint64 x = *(const guint64 *) a;
	guint64 y = *(const guint64 *) b;

	return x < y ? -1 : x > y;
}

guint32 *
_lrg_modelling_position_ids (const LrgMeshData *mesh)
{
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat       *positions = lrg_mesh_data_get_positions (mesh, NULL);
	guint32            *ids = g_new (guint32, MAX (n, 1));
	gsize               size = 16;
	g_autofree guint32 *table = NULL;
	guint32             i;

	while (size < (gsize) n * 2)
		size *= 2;
	table = g_new (guint32, size);
	memset (table, 0xff, size * sizeof (guint32));
	for (i = 0; i < n; i++)
	{
		const gfloat *p = positions + (gsize) i * 3;
		gfloat        key[3];
		guint32       bits[3];
		guint32       h;
		gsize         slot;

		ids[i] = i;
		if (!isfinite (p[0]) || !isfinite (p[1]) || !isfinite (p[2]))
			continue;
		/* + 0 turns -0 into 0 */
		key[0] = p[0] + 0.0f;
		key[1] = p[1] + 0.0f;
		key[2] = p[2] + 0.0f;
		memcpy (bits, key, sizeof bits);
		h = bits[0] * 0x9e3779b1u;
		h = (h ^ (h >> 15) ^ bits[1]) * 0x85ebca77u;
		h = (h ^ (h >> 13) ^ bits[2]) * 0xc2b2ae3du;
		slot = (h ^ (h >> 16)) & (size - 1);
		while (table[slot] != G_MAXUINT32)
		{
			const gfloat *q = positions + (gsize) table[slot] * 3;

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

guint32 *
_lrg_modelling_shading_groups (const LrgMeshData *mesh,
                               const guint32     *ids)
{
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat       *normals = lrg_mesh_data_get_normals (mesh, NULL);
	guint32            *groups = (guint32 *) g_memdup2 (ids, MAX (n, 1) * sizeof (guint32));
	g_autofree guint32 *next = NULL;   /* chain of the groups at a position */
	guint32             i;

	if (normals == NULL)
		return groups;
	next = g_new (guint32, MAX (n, 1));
	memset (next, 0xff, MAX (n, 1) * sizeof (guint32));
	for (i = 0; i < n; i++)
	{
		const gfloat *a = normals + (gsize) i * 3;
		guint32       g = ids[i];

		if (g == i)
			continue;
		for (;;)
		{
			const gfloat *b = normals + (gsize) g * 3;

			if (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] >= SAME_NORMAL)
			{
				groups[i] = g;
				break;
			}
			if (next[g] == G_MAXUINT32)
			{
				next[g] = i;
				groups[i] = i;
				break;
			}
			g = next[g];
		}
	}
	return groups;
}

void
_lrg_modelling_group_normals (LrgMeshData   *mesh,
                              const guint32 *groups,
                              gboolean       by_area)
{
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	gsize               n_indices;
	const guint32      *indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	const gfloat       *positions = lrg_mesh_data_get_positions (mesh, NULL);
	gfloat             *normals = lrg_mesh_data_edit_normals (mesh);
	g_autofree gdouble *sums = g_new0 (gdouble, MAX (n, 1) * (gsize) 3);
	gsize               t;
	guint32             i;
	gint                k;

	for (t = 0; t + 2 < n_indices; t += 3)
	{
		const gfloat *p[3];
		gdouble       face[3];
		gdouble       weight;
		gint          c;

		for (c = 0; c < 3; c++)
			p[c] = positions + (gsize) indices[t + (gsize) c] * 3;
		_lrg_mv_triangle (p[0], p[1], p[2], face);
		weight = by_area ? sqrt (_lrg_mv_dot (face, face)) : 1.0;
		if (!_lrg_mv_normalize (face))
			continue;
		for (c = 0; c < 3; c++)
		{
			gdouble *sum = sums + (gsize) groups[indices[t + (gsize) c]] * 3;
			gdouble  e1[3];
			gdouble  e2[3];
			gdouble  angle;

			for (k = 0; k < 3; k++)
			{
				e1[k] = (gdouble) p[(c + 1) % 3][k] - p[c][k];
				e2[k] = (gdouble) p[(c + 2) % 3][k] - p[c][k];
			}
			if (!_lrg_mv_normalize (e1) || !_lrg_mv_normalize (e2))
				continue;
			angle = acos (CLAMP (_lrg_mv_dot (e1, e2), -1.0, 1.0));
			for (k = 0; k < 3; k++)
				sum[k] += face[k] * angle * weight;
		}
	}
	for (i = 0; i < n; i++)
	{
		gfloat  *out = normals + (gsize) i * 3;
		gdouble  v[3];

		memcpy (v, sums + (gsize) groups[i] * 3, sizeof v);
		if (_lrg_mv_dot (v, v) > (by_area ? 1e-40 : 1e-16) && _lrg_mv_normalize (v))
		{
			for (k = 0; k < 3; k++)
				out[k] = (gfloat) v[k];
		}
		else if (!(fabsf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2] - 1.0f) < 0.01f))
		{
			/* no triangle says anything: keep a unit vector */
			out[0] = 0.0f;
			out[1] = 1.0f;
			out[2] = 0.0f;
		}
	}
}

gfloat *
_lrg_modelling_sample_points (const LrgMeshData *mesh)
{
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	gsize               n_indices;
	const guint32      *indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	const gfloat       *positions = lrg_mesh_data_get_positions (mesh, NULL);
	gfloat             *points = (gfloat *) g_memdup2 (positions, MAX (n, 1) * (gsize) 3 * sizeof (gfloat));
	g_autofree guint32 *ids = _lrg_modelling_position_ids (mesh);
	g_autofree guint8  *shared = g_new0 (guint8, MAX (n, 1));
	g_autofree gdouble *sums = g_new0 (gdouble, MAX (n, 1) * (gsize) 4);
	gsize               i;
	gint                k;

	for (i = 0; i < n; i++)
		if (ids[i] != i)
			shared[i] = shared[ids[i]] = TRUE;
	for (i = 0; i < n_indices; i++)
	{
		const guint32 *t = indices + i / 3 * 3;
		gdouble       *sum = sums + (gsize) indices[i] * 4;

		if (!shared[indices[i]])
			continue;
		for (k = 0; k < 3; k++)
			sum[k] += ((gdouble) positions[(gsize) t[0] * 3 + (gsize) k] +
			           positions[(gsize) t[1] * 3 + (gsize) k] +
			           positions[(gsize) t[2] * 3 + (gsize) k]) / 3.0;
		sum[3] += 1.0;
	}
	for (i = 0; i < n; i++)
		if (shared[i] && sums[i * 4 + 3] > 0.0)
			for (k = 0; k < 3; k++)
				points[i * 3 + (gsize) k] += (gfloat) (0.3 * (sums[i * 4 + (gsize) k] / sums[i * 4 + 3] -
				                                              positions[i * 3 + (gsize) k]));
	return points;
}

LrgMeshTopology *
_lrg_mesh_topology_new (const LrgMeshData *mesh)
{
	LrgMeshTopology    *self = g_new0 (LrgMeshTopology, 1);
	gsize               n_indices;
	const guint32      *indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	g_autofree guint64 *keys = g_new (guint64, MAX (n_indices, 1));
	g_autofree guint32 *used = NULL;
	gsize               n_keys = 0;
	gsize               i;
	gint                pass;

	self->n = lrg_mesh_data_get_n_vertices (mesh);
	self->ids = _lrg_modelling_position_ids (mesh);
	self->first = g_new0 (guint32, (gsize) self->n + 2);
	self->border = g_new0 (guint8, MAX (self->n, 1));
	for (i = 0; i < n_indices; i++)
	{
		guint32 a = self->ids[indices[i]];
		guint32 b = self->ids[indices[i % 3 == 2 ? i - 2 : i + 1]];

		if (a != b)
			keys[n_keys++] = _lrg_modelling_edge_key (a, b);
	}
	qsort (keys, n_keys, sizeof (guint64), _lrg_modelling_compare_keys);
	/* pass 0 finds the borders, 1 counts, 2 stores */
	for (pass = 0; pass < 3; pass++)
	{
		for (i = 0; i < n_keys; )
		{
			guint32  a = (guint32) (keys[i] >> 32);
			guint32  b = (guint32) keys[i];
			gsize    end = i + 1;
			gboolean open;

			while (end < n_keys && keys[end] == keys[i])
				end++;
			open = end - i == 1;
			if (pass == 0)
			{
				if (open)
					self->border[a] = self->border[b] = TRUE;
			}
			else if (pass == 1)
			{
				if (open || !self->border[a])
					self->first[a + 1]++;
				if (open || !self->border[b])
					self->first[b + 1]++;
			}
			else
			{
				if (open || !self->border[a])
					self->around[self->first[a] + used[a]++] = b;
				if (open || !self->border[b])
					self->around[self->first[b] + used[b]++] = a;
			}
			i = end;
		}
		if (pass == 1)
		{
			for (i = 0; i < self->n; i++)
				self->first[i + 1] += self->first[i];
			self->around = g_new (guint32, MAX (self->first[self->n], 1));
			used = g_new0 (guint32, MAX (self->n, 1));
		}
	}
	return self;
}

void
_lrg_mesh_topology_free (LrgMeshTopology *self)
{
	if (self == NULL)
		return;
	g_free (self->ids);
	g_free (self->first);
	g_free (self->around);
	g_free (self->border);
	g_free (self);
}

gboolean
_lrg_modelling_check_mesh (const LrgMeshData  *mesh,
                           GError            **error)
{
	if (lrg_mesh_data_get_n_triangles (mesh) == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "the mesh has no triangles");
		return FALSE;
	}
	return lrg_mesh_data_validate (mesh, error);
}

gboolean
_lrg_modelling_get_mask (const LrgMeshData  *mesh,
                         const gchar        *name,
                         const gfloat      **out_mask,
                         GError            **error)
{
	guint n_components = 0;

	*out_mask = NULL;
	if (name == NULL)
		return TRUE;
	*out_mask = lrg_mesh_data_get_layer (mesh, name, &n_components, NULL);
	if (*out_mask != NULL && n_components == 1)
		return TRUE;
	*out_mask = NULL;
	g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
	             "the mesh has no layer \"%s\" of one component", name);
	return FALSE;
}

/* ==========================================================================
 * Polygons
 * ========================================================================== */

gdouble
_lrg_modelling_ring_area (const gdouble *points,
                          guint          n)
{
	gdouble area = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		const gdouble *a = points + i * 2;
		const gdouble *b = points + ((i + 1) % n) * 2;

		/* relative to the first point, for precision */
		area += (a[0] - points[0]) * (b[1] - points[1]) - (b[0] - points[0]) * (a[1] - points[1]);
	}
	return area;
}

static gdouble
turn (const gdouble *a,
      const gdouble *b,
      const gdouble *c)
{
	return (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
}

/* p in the closed triangle abc (counter-clockwise). */
static gboolean
in_triangle (const gdouble *a,
             const gdouble *b,
             const gdouble *c,
             const gdouble *p)
{
	return turn (a, b, p) >= 0.0 && turn (b, c, p) >= 0.0 && turn (c, a, p) >= 0.0;
}

static gboolean
same_point (const gdouble *a,
            const gdouble *b)
{
	return a[0] == b[0] && a[1] == b[1];
}

/* a-b and c-d cross, or touch anywhere but at a shared end. */
static gboolean
segments_meet (const gdouble *a,
               const gdouble *b,
               const gdouble *c,
               const gdouble *d)
{
	gdouble s1 = turn (a, b, c);
	gdouble s2 = turn (a, b, d);
	gdouble s3 = turn (c, d, a);
	gdouble s4 = turn (c, d, b);

	if (same_point (a, c) || same_point (a, d) || same_point (b, c) || same_point (b, d))
		return FALSE;
	if (MAX (a[0], b[0]) < MIN (c[0], d[0]) || MAX (c[0], d[0]) < MIN (a[0], b[0]) ||
	    MAX (a[1], b[1]) < MIN (c[1], d[1]) || MAX (c[1], d[1]) < MIN (a[1], b[1]))
		return FALSE;
	return ((s1 >= 0.0 && s2 <= 0.0) || (s1 <= 0.0 && s2 >= 0.0)) &&
	       ((s3 >= 0.0 && s4 <= 0.0) || (s3 <= 0.0 && s4 >= 0.0));
}

/* The direction from corner @at of @ring to @p points into the polygon. */
static gboolean
opens_towards (const gdouble *points,
               GArray        *ring,
               guint          at,
               const gdouble *p)
{
	const gdouble *before = points + g_array_index (ring, guint32, (at + ring->len - 1) % ring->len) * 2;
	const gdouble *here = points + g_array_index (ring, guint32, at) * 2;
	const gdouble *after = points + g_array_index (ring, guint32, (at + 1) % ring->len) * 2;

	if (turn (before, here, after) >= 0.0)
		return turn (here, after, p) >= 0.0 && turn (before, here, p) >= 0.0;
	return turn (here, after, p) >= 0.0 || turn (before, here, p) >= 0.0;
}

/* Joins @hole into @ring with a bridge there and back. */
static gboolean
bridge_hole (const gdouble *points,
             GArray        *ring,
             GArray        *hole,
             GPtrArray     *waiting)
{
	g_autoptr(GArray) joined = NULL;
	gdouble           best = G_MAXDOUBLE;
	guint             best_ring = 0;
	guint             best_hole = 0;
	guint             i;
	guint             j;

	for (i = 0; i < ring->len; i++)
	{
		const gdouble *a = points + g_array_index (ring, guint32, i) * 2;

		for (j = 0; j < hole->len; j++)
		{
			const gdouble *b = points + g_array_index (hole, guint32, j) * 2;
			gdouble        d = (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]);
			gboolean       clear = TRUE;
			guint          r;
			guint          k;

			if (d >= best || !opens_towards (points, ring, i, b))
				continue;
			for (k = 0; k < ring->len && clear; k++)
				clear = !segments_meet (a, b, points + g_array_index (ring, guint32, k) * 2,
				                        points + g_array_index (ring, guint32, (k + 1) % ring->len) * 2);
			for (r = 0; r < waiting->len && clear; r++)
			{
				GArray *other = (GArray *) g_ptr_array_index (waiting, r);

				for (k = 0; k < other->len && clear; k++)
					clear = !segments_meet (a, b, points + g_array_index (other, guint32, k) * 2,
					                        points + g_array_index (other, guint32,
					                                                (k + 1) % other->len) * 2);
			}
			if (!clear)
				continue;
			best = d;
			best_ring = i;
			best_hole = j;
		}
	}
	if (best == G_MAXDOUBLE)
		return FALSE;
	joined = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_array_append_vals (joined, ring->data, best_ring + 1);
	for (j = 0; j <= hole->len; j++)
		g_array_append_val (joined, g_array_index (hole, guint32, (best_hole + j) % hole->len));
	g_array_append_vals (joined, &g_array_index (ring, guint32, best_ring), ring->len - best_ring);
	g_array_set_size (ring, 0);
	g_array_append_vals (ring, joined->data, joined->len);
	return TRUE;
}

gboolean
_lrg_modelling_triangulate (const gdouble *points,
                            const guint   *ring_ends,
                            guint          n_rings,
                            GArray        *out)
{
	g_autoptr(GPtrArray) holes = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	g_autoptr(GArray)    ring = g_array_new (FALSE, FALSE, sizeof (guint32));
	gboolean             clean = TRUE;
	guint                start = 0;
	guint                r;
	guint                i;

	for (r = 0; r < n_rings; r++)
	{
		guint    n = ring_ends[r] - start;
		GArray  *target = r == 0 ? ring : g_array_new (FALSE, FALSE, sizeof (guint32));
		gboolean ccw = _lrg_modelling_ring_area (points + start * 2, n) > 0.0;

		/* the outline runs counter-clockwise, holes clockwise */
		for (i = 0; i < n; i++)
		{
			guint32 v = start + (ccw == (r == 0) ? i : n - 1 - i);

			g_array_append_val (target, v);
		}
		if (r > 0)
			g_ptr_array_add (holes, target);
		start = ring_ends[r];
	}
	while (holes->len > 0)
	{
		/* any hole that can be reached; one behind another waits */
		for (r = 0; r < holes->len; r++)
			if (bridge_hole (points, ring, (GArray *) g_ptr_array_index (holes, r), holes))
				break;
		if (r == holes->len)
		{
			clean = FALSE;
			break;
		}
		g_ptr_array_remove_index (holes, r);
	}

	while (ring->len > 3)
	{
		guint   n = ring->len;
		guint   best = G_MAXUINT;
		gdouble best_quality = -1.0;
		gint    pass;

		/* pass 0 wants a real ear, pass 1 takes a flat corner away */
		for (pass = 0; pass < 2 && best == G_MAXUINT; pass++)
		{
			for (i = 0; i < n; i++)
			{
				guint32        ia = g_array_index (ring, guint32, (i + n - 1) % n);
				guint32        ib = g_array_index (ring, guint32, i);
				guint32        ic = g_array_index (ring, guint32, (i + 1) % n);
				const gdouble *a = points + ia * 2;
				const gdouble *b = points + ib * 2;
				const gdouble *c = points + ic * 2;
				gdouble        area = turn (a, b, c);
				gdouble        longest;
				gdouble        quality;
				guint          k;

				if (pass == 0 ? !(area > 0.0) : area != 0.0)
					continue;
				longest = MAX (MAX ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]),
				                    (b[0] - c[0]) * (b[0] - c[0]) + (b[1] - c[1]) * (b[1] - c[1])),
				               (a[0] - c[0]) * (a[0] - c[0]) + (a[1] - c[1]) * (a[1] - c[1]));
				quality = longest > 0.0 ? area / longest : 0.0;
				if (quality <= best_quality)
					continue;
				for (k = 0; pass == 0 && k < n; k++)
				{
					guint32        ip = g_array_index (ring, guint32, k);
					const gdouble *p = points + ip * 2;

					if (!same_point (p, a) && !same_point (p, b) && !same_point (p, c) &&
					    in_triangle (a, b, c, p))
						break;
				}
				if (pass == 0 && k < n)
					continue;
				best_quality = quality;
				best = i;
			}
		}
		if (best == G_MAXUINT)
		{
			/* the outline crosses itself */
			clean = FALSE;
			break;
		}
		if (best_quality > 0.0)
		{
			g_array_append_val (out, g_array_index (ring, guint32, (best + n - 1) % n));
			g_array_append_val (out, g_array_index (ring, guint32, best));
			g_array_append_val (out, g_array_index (ring, guint32, (best + 1) % n));
		}
		g_array_remove_index (ring, best);
	}
	if (ring->len == 3)
	{
		const gdouble *a = points + g_array_index (ring, guint32, 0) * 2;
		const gdouble *b = points + g_array_index (ring, guint32, 1) * 2;
		const gdouble *c = points + g_array_index (ring, guint32, 2) * 2;

		if (turn (a, b, c) > 0.0)
			g_array_append_vals (out, ring->data, 3);
	}
	return clean;
}
