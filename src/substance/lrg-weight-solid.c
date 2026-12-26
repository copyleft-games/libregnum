/* lrg-weight-solid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What lies between two depths under the surface of a shape.
 *
 * Boxes, balls, cylinders and capsules shrink to such a shape again when a layer is
 * taken off all round, so a layer is the outer one less the inner one, exactly.
 *
 * Of triangles every corner moves inwards so that all faces that meet there sink by
 * the depth, by least squares where more than three do.  That is exact for boxes,
 * prisms and all else with three faces at a corner, until some face has shrunk to
 * nothing; the volume is a cubic of the depth, and when it is gone or would grow
 * again the thing is used up.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-weight-private.h"
#include "../core/lrg-detmath-private.h"

typedef enum
{
	SOLID_BOX,
	SOLID_BALL,
	SOLID_CYLINDER,
	SOLID_CAPSULE,
	SOLID_MESH,
	SOLID_COMPOUND
} SolidKind;

typedef struct
{
	WeightSolid *solid;
	gdouble      position[3];
	gdouble      rotation[4];
} Child;

struct _WeightSolid
{
	SolidKind   kind;
	gdouble     half[3];       /* box; radius in [0] and half height in [1] of the round ones */
	/* triangles */
	LrgMassMesh mesh;
	gdouble    *corners;       /* nine by triangle, looking outwards */
	guint       n_triangles;
	guint       n_real;        /* the rest closes holes */
	gdouble    *ways;          /* the same: where a corner goes by metre of depth */
	Moments     whole;
	gdouble     area;
	gdouble     deepest;       /* m: here all of it is used up */
	/* of parts */
	GArray     *children;
};

static const guint pair_a[6] = { 0, 1, 2, 0, 0, 1 };
static const guint pair_b[6] = { 0, 1, 2, 1, 2, 2 };

/* the tetrahedron of the origin @o and a triangle, of density 1, with its sign */
static void
add_tetrahedron (Moments       *out,
                 const gdouble *o,
                 const gdouble *a,
                 const gdouble *b,
                 const gdouble *c)
{
	gdouble u[3];
	gdouble v[3];
	gdouble w[3];
	gdouble sum[3];
	gdouble volume;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		u[k] = a[k] - o[k];
		v[k] = b[k] - o[k];
		w[k] = c[k] - o[k];
		sum[k] = o[k] + a[k] + b[k] + c[k];
	}
	volume = (u[0] * (v[1] * w[2] - v[2] * w[1]) + u[1] * (v[2] * w[0] - v[0] * w[2]) + u[2] * (v[0] * w[1] - v[1] * w[0])) / 6.0;
	out->m += volume;
	out->volume += volume;
	for (k = 0; k < 3; k++)
		out->x[k] += 0.25 * volume * sum[k];
	for (k = 0; k < 6; k++)
	{
		const guint i = pair_a[k];
		const guint j = pair_b[k];

		out->s[k] += volume / 20.0 * (o[i] * o[j] + a[i] * a[j] + b[i] * b[j] + c[i] * c[j] + sum[i] * sum[j]);
	}
}

/* ==========================================================================
 * Shapes with a formula
 * ========================================================================== */

/* what is left of one below @depth */
static void
inside_formula (const WeightSolid *self,
                gdouble            depth,
                Moments           *out)
{
	memset (out, 0, sizeof *out);
	if (self->kind == SOLID_BOX)
	{
		const gdouble a = self->half[0] - depth;
		const gdouble b = self->half[1] - depth;
		const gdouble c = self->half[2] - depth;

		if (!(a > 0.0) || !(b > 0.0) || !(c > 0.0))
			return;
		out->m = 8.0 * a * b * c;
		out->s[0] = out->m * a * a / 3.0;
		out->s[1] = out->m * b * b / 3.0;
		out->s[2] = out->m * c * c / 3.0;
	}
	else
	{
		const gdouble r = self->half[0] - depth;
		const gdouble h = self->kind == SOLID_CYLINDER ? self->half[1] - depth : self->half[1];

		if (!(r > 0.0) || (self->kind == SOLID_CYLINDER && !(h > 0.0)))
			return;
		if (self->kind != SOLID_BALL)
		{
			const gdouble m = 2.0 * G_PI * r * r * h;

			out->m = m;
			out->s[0] = out->s[2] = m * r * r / 4.0;
			out->s[1] = m * h * h / 3.0;
		}
		if (self->kind != SOLID_CYLINDER)
		{
			/* a ball, or its halves h away; they balance 3 r / 8 further out */
			const gdouble m = 4.0 / 3.0 * G_PI * r * r * r;
			const gdouble up = self->kind == SOLID_CAPSULE ? h : 0.0;

			out->m += m;
			out->s[0] += 0.2 * m * r * r;
			out->s[2] += 0.2 * m * r * r;
			out->s[1] += m * (0.2 * r * r + up * up + 0.75 * up * r);
		}
	}
	out->volume = out->m;
}

/* ==========================================================================
 * Triangles
 * ========================================================================== */

typedef struct
{
	guint a;            /* corners, the smaller first */
	guint b;
	guint triangle;
	gint  way;          /* 1: the triangle goes from a to b */
} Edge;

static gint
compare_edges (gconstpointer x,
               gconstpointer y)
{
	const Edge *p = x;
	const Edge *q = y;

	if (p->a != q->a)
		return p->a < q->a ? -1 : 1;
	if (p->b != q->b)
		return p->b < q->b ? -1 : 1;
	if (p->triangle != q->triangle)
		return p->triangle < q->triangle ? -1 : 1;
	return p->way - q->way;
}

static GArray *
make_edges (const guint *triangles,
            guint        n)
{
	GArray *edges = g_array_sized_new (FALSE, FALSE, sizeof (Edge), 3u * n);
	guint   i;
	guint   k;

	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
		{
			const guint a = triangles[3 * i + k];
			const guint b = triangles[3 * i + (k + 1) % 3];
			const Edge  edge = { MIN (a, b), MAX (a, b), i, a < b ? 1 : -1 };

			g_array_append_val (edges, edge);
		}
	g_array_sort (edges, compare_edges);
	return edges;
}

typedef struct
{
	gint64 x;
	gint64 y;
	gint64 z;
} Cell;

static guint
hash_cell (gconstpointer key)
{
	const Cell *c = key;
	guint64     h = (guint64) c->x * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);

	h = (h ^ (h >> 29) ^ (guint64) c->y) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	h = (h ^ (h >> 32) ^ (guint64) c->z) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	return (guint) (h ^ (h >> 31));
}

static gboolean
equal_cells (gconstpointer x,
             gconstpointer y)
{
	return memcmp (x, y, sizeof (Cell)) == 0;
}

/* numbers the places of the corners: those at the same place get the same */
static guint
weld (const gdouble *points,
      guint          n,
      gdouble        size,
      guint         *out)
{
	g_autoptr(GHashTable) seen = g_hash_table_new_full (hash_cell, equal_cells, g_free, NULL);
	const gdouble         fine = 1.0 / MAX (size * 1e-6, 1e-12);
	guint                 count = 0;
	guint                 i;

	for (i = 0; i < n; i++)
	{
		const Cell cell = { (gint64) floor (points[3 * i] * fine + 0.5), (gint64) floor (points[3 * i + 1] * fine + 0.5),
			            (gint64) floor (points[3 * i + 2] * fine + 0.5) };
		gpointer   found;

		if (g_hash_table_lookup_extended (seen, &cell, NULL, &found))
			out[i] = GPOINTER_TO_UINT (found);
		else
		{
			out[i] = count++;
			g_hash_table_insert (seen, g_memdup2 (&cell, sizeof cell), GUINT_TO_POINTER (out[i]));
		}
	}
	return count;
}

static void
flip (guint *triangle)
{
	const guint t = triangle[1];

	triangle[1] = triangle[2];
	triangle[2] = t;
}

/* Turns triangles so that neighbours look the same way.  Those that did are left
 * alone, whichever way that is: a shell inside another may look inwards. */
static void
agree (guint         *triangles,
       guint          n,
       const gdouble *places)
{
	g_autoptr(GArray)  edges = make_edges (triangles, n);
	g_autofree guint  *next = g_new (guint, 3u * n);     /* the other triangle at the edge, by triangle and slot */
	g_autofree gint8  *turned = g_new0 (gint8, n);       /* 0 new, 1 as it was, -1 turned */
	g_autofree guint8 *n_next = g_new0 (guint8, n);
	g_autofree gint8  *same = g_new0 (gint8, 3u * n);
	g_autoptr(GArray)  queue = g_array_new (FALSE, FALSE, sizeof (guint));
	guint              i;
	guint              k;

	for (i = 0; i + 1u < edges->len; i++)
	{
		const Edge *p = &g_array_index (edges, Edge, i);
		const Edge *q = p + 1;
		const Edge *before = i > 0 ? p - 1 : NULL;
		const Edge *after = i + 2u < edges->len ? q + 1 : NULL;

		if (p->a != q->a || p->b != q->b || p->triangle == q->triangle ||
		    (before != NULL && before->a == p->a && before->b == p->b) || (after != NULL && after->a == p->a && after->b == p->b))
			continue;
		if (n_next[p->triangle] < 3 && n_next[q->triangle] < 3)
		{
			same[3u * p->triangle + n_next[p->triangle]] = same[3u * q->triangle + n_next[q->triangle]] = p->way != q->way;
			next[3u * p->triangle + n_next[p->triangle]++] = q->triangle;
			next[3u * q->triangle + n_next[q->triangle]++] = p->triangle;
		}
	}
	for (i = 0; i < n; i++)
	{
		gboolean any = FALSE;
		gdouble  volume = 0.0;
		guint    head;

		if (turned[i] != 0)
			continue;
		g_array_set_size (queue, 0);
		g_array_append_val (queue, i);
		turned[i] = 1;
		for (head = 0; head < queue->len; head++)
		{
			const guint t = g_array_index (queue, guint, head);

			for (k = 0; k < n_next[t]; k++)
			{
				const guint u = next[3u * t + k];

				if (turned[u] != 0)
					continue;
				turned[u] = (gint8) (same[3u * t + k] ? turned[t] : -turned[t]);
				any = any || turned[u] < 0;
				g_array_append_val (queue, u);
			}
		}
		if (!any)
			continue;
		for (head = 0; head < queue->len; head++)
		{
			const guint t = g_array_index (queue, guint, head);
			Moments     m;
			gdouble     o[3] = { 0.0, 0.0, 0.0 };

			if (turned[t] < 0)
				flip (triangles + 3u * t);
			memset (&m, 0, sizeof m);
			add_tetrahedron (&m, o, places + 3u * triangles[3u * t], places + 3u * triangles[3u * t + 1u], places + 3u * triangles[3u * t + 2u]);
			volume += m.volume;
		}
		for (head = 0; head < queue->len && volume < 0.0; head++)
			flip (triangles + 3u * g_array_index (queue, guint, head));
	}
}

static guint
root_of (guint *up,
         guint  i)
{
	while (up[i] != i)
		i = up[i] = up[up[i]];
	return i;
}

/* Closes every hole with a fan about the middle of its rim; adds to @triangles and
 * @places.  Returns whether there were any. */
static gboolean
cap (GArray *triangles,
     GArray *places)
{
	const guint        n = triangles->len / 3u;
	const guint        n_places = places->len / 3u;
	g_autoptr(GArray)  edges = make_edges ((const guint *) (gpointer) triangles->data, n);
	g_autoptr(GArray)  rim = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autofree guint  *up = g_new (guint, n_places);
	g_autofree guint  *middle = g_new (guint, n_places);
	g_autofree guint  *count = g_new0 (guint, n_places);
	g_autofree gdouble *sum = g_new0 (gdouble, 3u * n_places);
	guint              i;
	guint              k;

	for (i = 0; i < edges->len;)
	{
		const Edge *first = &g_array_index (edges, Edge, i);
		gint        way = 0;
		guint       j;

		for (j = i; j < edges->len && g_array_index (edges, Edge, j).a == first->a && g_array_index (edges, Edge, j).b == first->b; j++)
			way += g_array_index (edges, Edge, j).way;
		for (; way > 0; way--)
		{
			/* the lid goes the other way */
			g_array_append_val (rim, first->b);
			g_array_append_val (rim, first->a);
		}
		for (; way < 0; way++)
		{
			g_array_append_val (rim, first->a);
			g_array_append_val (rim, first->b);
		}
		i = j;
	}
	if (rim->len == 0)
		return FALSE;
	for (i = 0; i < n_places; i++)
	{
		up[i] = i;
		middle[i] = G_MAXUINT;
	}
	for (i = 0; i < rim->len; i += 2u)
		up[root_of (up, g_array_index (rim, guint, i))] = root_of (up, g_array_index (rim, guint, i + 1u));
	for (i = 0; i < rim->len; i++)
	{
		const guint v = g_array_index (rim, guint, i);
		const guint r = root_of (up, v);

		count[r]++;
		for (k = 0; k < 3; k++)
			sum[3u * r + k] += g_array_index (places, gdouble, 3u * v + k);
	}
	for (i = 0; i < rim->len; i += 2u)
	{
		const guint r = root_of (up, g_array_index (rim, guint, i));

		if (middle[r] == G_MAXUINT)
		{
			gdouble p[3];

			for (k = 0; k < 3; k++)
				p[k] = sum[3u * r + k] / count[r];
			middle[r] = places->len / 3u;
			g_array_append_vals (places, p, 3);
		}
		g_array_append_val (triangles, g_array_index (rim, guint, i));
		g_array_append_val (triangles, g_array_index (rim, guint, i + 1u));
		g_array_append_val (triangles, middle[r]);
	}
	return TRUE;
}

static void
normal_of (const gdouble *t,
           gdouble       *normal,
           gdouble       *area)
{
	const gdouble u[3] = { t[3] - t[0], t[4] - t[1], t[5] - t[2] };
	const gdouble v[3] = { t[6] - t[0], t[7] - t[1], t[8] - t[2] };
	gdouble       length;

	normal[0] = u[1] * v[2] - u[2] * v[1];
	normal[1] = u[2] * v[0] - u[0] * v[2];
	normal[2] = u[0] * v[1] - u[1] * v[0];
	length = sqrt (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
	*area = 0.5 * length;
	if (length > 0.0)
	{
		normal[0] /= length;
		normal[1] /= length;
		normal[2] /= length;
	}
}

/* the shortest @x with a x = b, for a symmetric @a (xx yy zz xy xz yz), leaving out
 * what @a hardly says anything about: Jacobi's way to its axes */
static void
solve_least (const gdouble *a,
             const gdouble *b,
             gdouble       *x)
{
	gdouble m[3][3] = { { a[0], a[3], a[4] }, { a[3], a[1], a[5] }, { a[4], a[5], a[2] } };
	gdouble v[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	gdouble largest;
	guint   round;
	guint   i;
	guint   k;

	for (round = 0; round < 12; round++)
	{
		for (k = 0; k < 3; k++)
		{
			const guint p = k == 2 ? 1u : 0u;
			const guint q = k == 0 ? 1u : 2u;
			gdouble     t, c, s;

			if (fabs (m[p][q]) < 1e-300)
				continue;
			t = (m[q][q] - m[p][p]) / (2.0 * m[p][q]);
			t = (t < 0.0 ? -1.0 : 1.0) / (fabs (t) + sqrt (t * t + 1.0));
			c = 1.0 / sqrt (t * t + 1.0);
			s = t * c;
			for (i = 0; i < 3; i++)
			{
				const gdouble u = m[i][p], w = m[i][q];

				m[i][p] = c * u - s * w;
				m[i][q] = s * u + c * w;
			}
			for (i = 0; i < 3; i++)
			{
				const gdouble u = m[p][i], w = m[q][i];

				m[p][i] = c * u - s * w;
				m[q][i] = s * u + c * w;
			}
			for (i = 0; i < 3; i++)
			{
				const gdouble u = v[i][p], w = v[i][q];

				v[i][p] = c * u - s * w;
				v[i][q] = s * u + c * w;
			}
		}
	}
	largest = MAX (MAX (m[0][0], m[1][1]), m[2][2]);
	memset (x, 0, 3 * sizeof *x);
	for (k = 0; k < 3; k++)
	{
		const gdouble along = v[0][k] * b[0] + v[1][k] * b[1] + v[2][k] * b[2];

		if (m[k][k] > 1e-2 * largest)
			for (i = 0; i < 3; i++)
				x[i] += along / m[k][k] * v[i][k];
	}
}

/* what is left of a mesh below @depth, by its corners */
static void
inside_mesh (const WeightSolid *self,
             gdouble            depth,
             Moments           *out)
{
	const gdouble *o = self->corners;      /* any point will do; one that is near loses least */
	guint          i;
	guint          k;

	memset (out, 0, sizeof *out);
	for (i = 0; i < self->n_triangles; i++)
	{
		gdouble p[9];

		for (k = 0; k < 9; k++)
			p[k] = self->corners[9u * i + k] + depth * self->ways[9u * i + k];
		add_tetrahedron (out, o, p, p + 3, p + 6);
	}
}

/* where corners go, and how far they can */
static void
find_ways (WeightSolid *self,
           const guint *triangles,
           guint        n_places,
           gdouble      size)
{
	g_autofree gdouble *a = g_new0 (gdouble, 6u * n_places);
	g_autofree gdouble *b = g_new0 (gdouble, 3u * n_places);
	gdouble             v[4];
	gdouble             c[3];
	gdouble             h = 0.01 * size;
	Moments             m;
	guint               i;
	guint               k;

	self->ways = g_new0 (gdouble, 9u * self->n_triangles);
	for (i = 0; i < self->n_triangles; i++)
	{
		const gdouble *t = self->corners + 9u * i;
		gdouble        n[3];
		gdouble        area;
		guint          j;

		normal_of (t, n, &area);
		for (j = 0; j < 3 && area > 0.0; j++)
		{
			const gdouble *o = t + 3u * j, *p = t + 3u * ((j + 1u) % 3u), *q = t + 3u * ((j + 2u) % 3u);
			const guint    at = triangles[3u * i + j];
			gdouble        pp = 0.0, qq = 0.0, pq = 0.0;
			gdouble        angle;

			for (k = 0; k < 3; k++)
			{
				pp += (p[k] - o[k]) * (p[k] - o[k]);
				qq += (q[k] - o[k]) * (q[k] - o[k]);
				pq += (p[k] - o[k]) * (q[k] - o[k]);
			}
			/* by the angle it has there, so that how a face is cut does not count */
			angle = lrg_det_acos (CLAMP (pq / sqrt (pp * qq), -1.0, 1.0));
			for (k = 0; k < 6; k++)
				a[6u * at + k] += angle * n[pair_a[k]] * n[pair_b[k]];
			for (k = 0; k < 3; k++)
				b[3u * at + k] -= angle * n[k];
		}
	}
	for (i = 0; i < 3u * self->n_triangles; i++)
		solve_least (a + 6u * triangles[i], b + 3u * triangles[i], self->ways + 3u * i);

	/* the volume is a cubic of the depth: from four of its values in steps of h */
	for (i = 0; i < 4; i++)
	{
		inside_mesh (self, h * i, &m);
		v[i] = m.m;
	}
	c[2] = (v[3] - 3.0 * v[2] + 3.0 * v[1] - v[0]) / (6.0 * h * h * h);
	c[1] = (v[2] - 2.0 * v[1] + v[0]) / (2.0 * h * h) - 3.0 * c[2] * h;
	c[0] = (v[1] - v[0]) / h - c[1] * h - c[2] * h * h;
#define GONE(d) (v[0] + (d) * (c[0] + (d) * (c[1] + (d) * c[2])) <= 1e-9 * v[0] || c[0] + (d) * (2.0 * c[1] + (d) * 3.0 * c[2]) >= 0.0)
	self->deepest = 0.0;
	for (i = 1; i <= 2000; i++)
	{
		gdouble high = size * i / 2000.0;

		if (GONE (high))
		{
			for (k = 0; k < 40; k++)
			{
				const gdouble at = 0.5 * (self->deepest + high);

				if (GONE (at))
					high = at;
				else
					self->deepest = at;
			}
			self->deepest = high;
			return;
		}
		self->deepest = high;
	}
#undef GONE
}

WeightSolid *
_lrg_weight_solid_new_mesh (const gfloat *positions,
                            guint         n_corners,
                            const guint  *indices,
                            guint         n_indices)
{
	g_autoptr(GArray)  triangles = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)  places = g_array_new (FALSE, TRUE, sizeof (gdouble));
	g_autofree guint  *spot = NULL;
	g_autofree gdouble *points = NULL;
	WeightSolid       *self;
	gdouble            low[3] = { INFINITY, INFINITY, INFINITY };
	gdouble            high[3] = { -INFINITY, -INFINITY, -INFINITY };
	gdouble            middle[3];
	gdouble            size;
	gdouble            open;
	gboolean           holes;
	guint              n;
	guint              i;
	guint              k;

	if (positions == NULL || n_corners < 3)
		return NULL;
	if (indices == NULL)
		n_indices = n_corners;
	points = g_new (gdouble, 3u * n_corners);
	for (i = 0; i < 3u * n_corners; i++)
	{
		points[i] = positions[i];
		if (!isfinite (points[i]))
			return NULL;
		low[i % 3u] = MIN (low[i % 3u], points[i]);
		high[i % 3u] = MAX (high[i % 3u], points[i]);
	}
	size = MAX (MAX (high[0] - low[0], high[1] - low[1]), high[2] - low[2]);
	if (!(size > 0.0))
		return NULL;
	/* near the origin nothing is lost to cancellation */
	for (k = 0; k < 3; k++)
		middle[k] = 0.5 * (low[k] + high[k]);
	for (i = 0; i < 3u * n_corners; i++)
		points[i] -= middle[i % 3u];
	spot = g_new (guint, n_corners);
	n = weld (points, n_corners, size, spot);
	g_array_set_size (places, 3u * n);
	for (i = 0; i < n_corners; i++)
		memcpy (&g_array_index (places, gdouble, 3u * spot[i]), points + 3u * i, 3u * sizeof (gdouble));
	for (i = 0; i + 2u < n_indices; i += 3u)
	{
		guint t[3];

		for (k = 0; k < 3; k++)
		{
			const guint at = indices != NULL ? indices[i + k] : i + k;

			if (at >= n_corners)
				return NULL;
			t[k] = spot[at];
		}
		if (t[0] != t[1] && t[1] != t[2] && t[0] != t[2])
			g_array_append_vals (triangles, t, 3);
	}
	if (triangles->len == 0)
		return NULL;

	self = g_new0 (WeightSolid, 1);
	self->kind = SOLID_MESH;
	self->n_real = triangles->len / 3u;
	agree ((guint *) (gpointer) triangles->data, self->n_real, (const gdouble *) (gpointer) places->data);
	holes = cap (triangles, places);
	self->n_triangles = triangles->len / 3u;
	self->corners = g_new (gdouble, 9u * self->n_triangles);
	for (i = 0; i < triangles->len; i++)
		memcpy (self->corners + 3u * i, &g_array_index (places, gdouble, 3u * g_array_index (triangles, guint, i)), 3u * sizeof (gdouble));
	{
		const gdouble o[3] = { 0.0, 0.0, 0.0 };

		for (i = 0; i < self->n_triangles; i++)
			add_tetrahedron (&self->whole, o, self->corners + 9u * i, self->corners + 9u * i + 3u, self->corners + 9u * i + 6u);
	}
	self->mesh = holes ? LRG_MASS_MESH_CAPPED : LRG_MASS_MESH_CLOSED;
	if (self->whole.m < 0.0)
	{
		if (!holes)
			self->mesh = LRG_MASS_MESH_INSIDE_OUT;
		for (i = 0; i < self->n_triangles; i++)
		{
			gdouble t[3];

			memcpy (t, self->corners + 9u * i + 3u, sizeof t);
			memcpy (self->corners + 9u * i + 3u, self->corners + 9u * i + 6u, sizeof t);
			memcpy (self->corners + 9u * i + 6u, t, sizeof t);
			flip (&g_array_index (triangles, guint, 3u * i));
		}
		{
			Moments m;

			memset (&m, 0, sizeof m);
			_lrg_moments_add (&m, &self->whole, -1.0);
			self->whole = m;
		}
	}
	for (i = 0; i < self->n_real; i++)
	{
		gdouble normal[3];
		gdouble area;

		normal_of (self->corners + 9u * i, normal, &area);
		self->area += area;
	}
	if (!(self->area > 0.0))
	{
		_lrg_weight_solid_free (self);
		return NULL;
	}
	/* a sheet that is a little curved has some room under a lid, but nobody would
	 * call that its inside */
	open = self->whole.m / (self->area * sqrt (self->area));
	if (!(self->whole.m > 0.0) || (holes ? open < 0.02 : open < 1e-9))
		self->mesh = LRG_MASS_MESH_FLAT;
	if (self->mesh != LRG_MASS_MESH_FLAT)
		find_ways (self, (const guint *) (gpointer) triangles->data, places->len / 3u, size);
	/* back to where it was */
	for (i = 0; i < 3u * self->n_triangles; i++)
		for (k = 0; k < 3; k++)
			self->corners[3u * i + k] += middle[k];
	{
		LrgMass whole;

		_lrg_moments_to_mass (&self->whole, &whole);
		lrg_mass_transform (&whole, middle, NULL);
		_lrg_moments_from_mass (&self->whole, &whole);
	}
	return self;
}

/* the layer of a sheet or a cup between two depths: a plate under each triangle */
static void
plates_between (const WeightSolid *self,
                gdouble            from,
                gdouble            to,
                Moments           *out)
{
	const gdouble thick = to - from;
	const gdouble deep = self->mesh == LRG_MASS_MESH_FLAT ? 0.0 : 0.5 * (from + to);
	guint         i;

	memset (out, 0, sizeof *out);
	for (i = 0; i < self->n_real; i++)
	{
		const gdouble *t = self->corners + 9u * i;
		gdouble        n[3];
		gdouble        p[3][3];
		gdouble        sum[3];
		gdouble        area;
		gdouble        m;
		guint          j;
		guint          k;

		normal_of (t, n, &area);
		m = area * thick;
		for (k = 0; k < 3; k++)
		{
			for (j = 0; j < 3; j++)
				p[j][k] = t[3u * j + k] - n[k] * deep;
			sum[k] = p[0][k] + p[1][k] + p[2][k];
		}
		out->m += m;
		for (k = 0; k < 3; k++)
			out->x[k] += m * sum[k] / 3.0;
		for (k = 0; k < 6; k++)
		{
			const guint a = pair_a[k];
			const guint b = pair_b[k];

			out->s[k] += m / 12.0 * (p[0][a] * p[0][b] + p[1][a] * p[1][b] + p[2][a] * p[2][b] + sum[a] * sum[b] + thick * thick * n[a] * n[b]);
		}
	}
	out->volume = out->m;
}

static void
mesh_between (const WeightSolid *self,
              gdouble            from,
              gdouble            to,
              Moments           *out)
{
	Moments inner;

	memset (out, 0, sizeof *out);
	if (self->mesh == LRG_MASS_MESH_FLAT || (self->mesh == LRG_MASS_MESH_CAPPED && isfinite (to)))
	{
		/* a cup: its wall, and no lid */
		if (isfinite (to))
			plates_between (self, from, to, out);
		return;
	}
	if (from >= self->deepest)
		return;
	if (from > 0.0)
		inside_mesh (self, from, out);
	else
		*out = self->whole;
	if (to < self->deepest)
	{
		inside_mesh (self, to, &inner);
		_lrg_moments_add (out, &inner, -1.0);
	}
}

/* ==========================================================================
 * Any of them
 * ========================================================================== */

static WeightSolid *
new_hull (LrgPhysicsShape *shape)
{
	g_autoptr(GArray) corners = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const gfloat     *v;
	guint             n_floats = 0;
	guint             i;

	if (lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH)
	{
		const guint n = lrg_physics_shape_get_triangle_count (shape);

		for (i = 0; i < n; i++)
		{
			gfloat t[9];

			if (lrg_physics_shape_get_triangle (shape, i, t, NULL, NULL, NULL))
				g_array_append_vals (corners, t, 9);
		}
		return _lrg_weight_solid_new_mesh ((const gfloat *) (gpointer) corners->data, corners->len / 3u, NULL, 0);
	}
	v = lrg_physics_shape_get_hull_vertices (shape, &n_floats);
	for (i = 0; v != NULL && i < lrg_physics_shape_get_hull_face_count (shape); i++)
	{
		guint        n = 0;
		const guint *face = lrg_physics_shape_get_hull_face (shape, i, &n, NULL);
		guint        k;

		for (k = 2; face != NULL && k < n; k++)
		{
			g_array_append_vals (corners, v + 3u * face[0], 3);
			g_array_append_vals (corners, v + 3u * face[k - 1u], 3);
			g_array_append_vals (corners, v + 3u * face[k], 3);
		}
	}
	return _lrg_weight_solid_new_mesh ((const gfloat *) (gpointer) corners->data, corners->len / 3u, NULL, 0);
}

WeightSolid *
_lrg_weight_solid_new_shape (LrgPhysicsShape *shape)
{
	WeightSolid *self;
	gfloat       half[3];
	guint        i;
	guint        k;

	switch (lrg_physics_shape_get_kind (shape))
	{
	case LRG_PHYSICS_SHAPE_KIND_BOX:
		self = g_new0 (WeightSolid, 1);
		self->kind = SOLID_BOX;
		lrg_physics_shape_get_half_extents (shape, half);
		for (k = 0; k < 3; k++)
			self->half[k] = half[k];
		return self;
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		self = g_new0 (WeightSolid, 1);
		self->kind = lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_SPHERE    ? SOLID_BALL
		             : lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE ? SOLID_CAPSULE
		                                                                                    : SOLID_CYLINDER;
		self->half[0] = lrg_physics_shape_get_radius (shape);
		self->half[1] = self->kind == SOLID_BALL ? 0.0 : lrg_physics_shape_get_half_height (shape);
		return self;
	case LRG_PHYSICS_SHAPE_KIND_CONVEX_HULL:
	case LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH:
		return new_hull (shape);
	case LRG_PHYSICS_SHAPE_KIND_COMPOUND:
		self = g_new0 (WeightSolid, 1);
		self->kind = SOLID_COMPOUND;
		self->children = g_array_new (FALSE, FALSE, sizeof (Child));
		for (i = 0; i < lrg_physics_shape_get_child_count (shape); i++)
		{
			Child            child;
			gfloat           p[3];
			gfloat           q[4];
			LrgPhysicsShape *inner = lrg_physics_shape_get_child (shape, i, p, q);

			child.solid = inner != NULL ? _lrg_weight_solid_new_shape (inner) : NULL;
			if (child.solid == NULL)
				continue;
			for (k = 0; k < 4; k++)
			{
				if (k < 3)
					child.position[k] = p[k];
				child.rotation[k] = q[k];
			}
			g_array_append_val (self->children, child);
		}
		if (self->children->len > 0)
			return self;
		_lrg_weight_solid_free (self);
		return NULL;
	case LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD:
	case LRG_PHYSICS_SHAPE_KIND_PLANE:
	default:
		return NULL;
	}
}

void
_lrg_weight_solid_free (WeightSolid *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; self->children != NULL && i < self->children->len; i++)
		_lrg_weight_solid_free (g_array_index (self->children, Child, i).solid);
	g_clear_pointer (&self->children, g_array_unref);
	g_free (self->corners);
	g_free (self->ways);
	g_free (self);
}

LrgMassMesh
_lrg_weight_solid_get_mesh (const WeightSolid *self)
{
	guint i;

	if (self->kind == SOLID_MESH)
		return self->mesh;
	/* the worst of its parts */
	for (i = 0; self->kind == SOLID_COMPOUND && i < self->children->len; i++)
	{
		const LrgMassMesh mesh = _lrg_weight_solid_get_mesh (g_array_index (self->children, Child, i).solid);

		if (mesh != LRG_MASS_MESH_CLOSED)
			return mesh;
	}
	return LRG_MASS_MESH_CLOSED;
}

gdouble
_lrg_weight_solid_get_area (const WeightSolid *self)
{
	const gdouble *h = self->half;
	gdouble        area = 0.0;
	guint          i;

	switch (self->kind)
	{
	case SOLID_BOX:
		return 8.0 * (h[0] * h[1] + h[1] * h[2] + h[0] * h[2]);
	case SOLID_BALL:
		return 4.0 * G_PI * h[0] * h[0];
	case SOLID_CYLINDER:
		return 2.0 * G_PI * h[0] * (h[0] + 2.0 * h[1]);
	case SOLID_CAPSULE:
		return 4.0 * G_PI * h[0] * (h[0] + h[1]);
	case SOLID_MESH:
		return self->area;
	case SOLID_COMPOUND:
	default:
		for (i = 0; i < self->children->len; i++)
			area += _lrg_weight_solid_get_area (g_array_index (self->children, Child, i).solid);
		return area;
	}
}

gdouble
_lrg_weight_solid_get_depth (const WeightSolid *self)
{
	gdouble depth = 0.0;
	guint   i;

	switch (self->kind)
	{
	case SOLID_BOX:
		return MIN (MIN (self->half[0], self->half[1]), self->half[2]);
	case SOLID_CYLINDER:
		return MIN (self->half[0], self->half[1]);
	case SOLID_BALL:
	case SOLID_CAPSULE:
		return self->half[0];
	case SOLID_MESH:
		return self->mesh == LRG_MASS_MESH_FLAT ? 0.0 : self->deepest;
	case SOLID_COMPOUND:
	default:
		for (i = 0; i < self->children->len; i++)
			depth = MAX (depth, _lrg_weight_solid_get_depth (g_array_index (self->children, Child, i).solid));
		return depth;
	}
}

static void
turn (const gdouble *q,
      const gdouble *v,
      gdouble       *out)
{
	const gdouble t[3] = { 2.0 * (q[1] * v[2] - q[2] * v[1]), 2.0 * (q[2] * v[0] - q[0] * v[2]), 2.0 * (q[0] * v[1] - q[1] * v[0]) };

	out[0] = v[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1];
	out[1] = v[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2];
	out[2] = v[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0];
}

void
_lrg_weight_solid_get_box (const WeightSolid *self,
                           gdouble           *low,
                           gdouble           *high)
{
	guint i;
	guint k;

	for (k = 0; k < 3; k++)
	{
		low[k] = INFINITY;
		high[k] = -INFINITY;
	}
	if (self->kind == SOLID_MESH)
	{
		for (i = 0; i < 3u * self->n_triangles; i++)
			for (k = 0; k < 3; k++)
			{
				low[k] = MIN (low[k], self->corners[3u * i + k]);
				high[k] = MAX (high[k], self->corners[3u * i + k]);
			}
	}
	else if (self->kind == SOLID_COMPOUND)
	{
		for (i = 0; i < self->children->len; i++)
		{
			const Child *child = &g_array_index (self->children, Child, i);
			gdouble      a[3];
			gdouble      b[3];
			guint        c;

			_lrg_weight_solid_get_box (child->solid, a, b);
			for (c = 0; c < 8; c++)
			{
				const gdouble p[3] = { c & 1u ? a[0] : b[0], c & 2u ? a[1] : b[1], c & 4u ? a[2] : b[2] };
				gdouble       q[3];

				turn (child->rotation, p, q);
				for (k = 0; k < 3; k++)
				{
					low[k] = MIN (low[k], q[k] + child->position[k]);
					high[k] = MAX (high[k], q[k] + child->position[k]);
				}
			}
		}
	}
	else
	{
		const gdouble r = self->half[0];
		const gdouble up = self->kind == SOLID_CAPSULE ? self->half[1] + r : self->kind == SOLID_BALL ? r : self->half[1];

		high[0] = r;
		high[1] = up;
		high[2] = self->kind == SOLID_BOX ? self->half[2] : r;
		for (k = 0; k < 3; k++)
			low[k] = -high[k];
	}
}

void
_lrg_weight_solid_between (const WeightSolid *self,
                           gdouble            from,
                           gdouble            to,
                           Moments           *out)
{
	Moments inner;
	guint   i;

	memset (out, 0, sizeof *out);
	if (!(to > from))
		return;
	switch (self->kind)
	{
	case SOLID_MESH:
		mesh_between (self, from, to, out);
		return;
	case SOLID_COMPOUND:
		for (i = 0; i < self->children->len; i++)
		{
			const Child *child = &g_array_index (self->children, Child, i);
			LrgMass      mass;

			_lrg_weight_solid_between (child->solid, from, to, &inner);
			_lrg_moments_to_mass (&inner, &mass);
			lrg_mass_transform (&mass, child->position, child->rotation);
			_lrg_moments_from_mass (&inner, &mass);
			_lrg_moments_add (out, &inner, 1.0);
		}
		return;
	case SOLID_BOX:
	case SOLID_BALL:
	case SOLID_CYLINDER:
	case SOLID_CAPSULE:
	default:
		inside_formula (self, from, out);
		if (isfinite (to))
		{
			inside_formula (self, to, &inner);
			_lrg_moments_add (out, &inner, -1.0);
		}
	}
}

/* ==========================================================================
 * Room inside
 * ========================================================================== */

static void
add_corner (GArray        *out,
            const gdouble *middle,
            const gdouble *scale,
            gdouble        x,
            gdouble        y,
            gdouble        z)
{
	const gdouble p[3] = { middle[0] + scale[0] * x, middle[1] + scale[1] * y, middle[2] + scale[2] * z };

	g_array_append_vals (out, p, 3);
}

#define ROUND (24u)
#define RINGS (12u)

gboolean
_lrg_weight_solid_cavity (const WeightSolid *self,
                          gdouble            depth,
                          GArray            *out_corners)
{
	const guint   first = out_corners->len;
	const gdouble zero[3] = { 0.0, 0.0, 0.0 };
	Moments       inside;
	Moments       made;
	gdouble       factor;
	guint         i;
	guint         k;

	if (self->kind == SOLID_COMPOUND)
	{
		for (i = 0; i < self->children->len; i++)
		{
			const Child *child = &g_array_index (self->children, Child, i);
			const guint  from = out_corners->len;
			guint        j;

			_lrg_weight_solid_cavity (child->solid, depth, out_corners);
			for (j = from; j + 2u < out_corners->len; j += 3u)
			{
				gdouble *p = &g_array_index (out_corners, gdouble, j);
				gdouble  q[3];

				turn (child->rotation, p, q);
				for (k = 0; k < 3; k++)
					p[k] = q[k] + child->position[k];
			}
		}
		return out_corners->len > first;
	}
	if (self->kind == SOLID_MESH && self->mesh == LRG_MASS_MESH_FLAT)
		return FALSE;
	_lrg_weight_solid_between (self, depth, INFINITY, &inside);
	if (!(inside.m > 0.0))
		return FALSE;

	if (self->kind == SOLID_MESH)
	{
		for (i = 0; i < 9u * self->n_triangles; i++)
		{
			const gdouble p = self->corners[i] + depth * self->ways[i];

			g_array_append_val (out_corners, p);
		}
		return TRUE;
	}
	else if (self->kind == SOLID_BOX)
	{
		static const gint8 faces[36][3] = {
			{ 1, -1, -1 }, { 1, 1, -1 }, { 1, 1, 1 }, { 1, -1, -1 }, { 1, 1, 1 }, { 1, -1, 1 },
			{ -1, -1, -1 }, { -1, 1, 1 }, { -1, 1, -1 }, { -1, -1, -1 }, { -1, -1, 1 }, { -1, 1, 1 },
			{ -1, 1, -1 }, { 1, 1, 1 }, { 1, 1, -1 }, { -1, 1, -1 }, { -1, 1, 1 }, { 1, 1, 1 },
			{ -1, -1, -1 }, { 1, -1, -1 }, { 1, -1, 1 }, { -1, -1, -1 }, { 1, -1, 1 }, { -1, -1, 1 },
			{ -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 },
			{ -1, -1, -1 }, { 1, 1, -1 }, { 1, -1, -1 }, { -1, -1, -1 }, { -1, 1, -1 }, { 1, 1, -1 }
		};
		const gdouble h[3] = { self->half[0] - depth, self->half[1] - depth, self->half[2] - depth };

		for (i = 0; i < 36; i++)
			add_corner (out_corners, zero, h, faces[i][0], faces[i][1], faces[i][2]);
		return TRUE;
	}
	else
	{
		const gdouble r = self->half[0] - depth;
		const gdouble h = self->kind == SOLID_CYLINDER ? self->half[1] - depth : self->kind == SOLID_CAPSULE ? self->half[1] : 0.0;
		const guint   rings = self->kind == SOLID_CYLINDER ? 4u : RINGS + 1u + (self->kind == SOLID_CAPSULE ? 1u : 0u);
		const gdouble one[3] = { 1.0, 1.0, 1.0 };

		/* rings from the lower end to the upper one: radius and height */
#define RING(j, at, up) \
	G_STMT_START { \
		if (self->kind == SOLID_CYLINDER) \
		{ \
			at = (j) == 0u || (j) == 3u ? 0.0 : r; \
			up = (j) < 2u ? -h : h; \
		} \
		else \
		{ \
			const guint   half_ = (j) > RINGS / 2u && self->kind == SOLID_CAPSULE ? (j) - 1u : (j); \
			const gdouble a_ = G_PI * (gdouble) half_ / RINGS; \
\
			at = half_ == 0u || half_ == RINGS ? 0.0 : r * lrg_det_sin (a_); \
			up = -r * lrg_det_cos (a_) + (self->kind != SOLID_CAPSULE ? 0.0 : (j) <= RINGS / 2u ? -h : h); \
		} \
	} G_STMT_END

		for (i = 0; i + 1u < rings; i++)
			for (k = 0; k < ROUND; k++)
			{
				const gdouble c0 = lrg_det_cos (2.0 * G_PI * k / ROUND), s0 = lrg_det_sin (2.0 * G_PI * k / ROUND);
				const gdouble c1 = lrg_det_cos (2.0 * G_PI * ((k + 1u) % ROUND) / ROUND), s1 = lrg_det_sin (2.0 * G_PI * ((k + 1u) % ROUND) / ROUND);
				gdouble       r0, y0, r1, y1;

				RING (i, r0, y0);
				RING (i + 1u, r1, y1);
				if (r0 > 0.0)
				{
					add_corner (out_corners, zero, one, r0 * c0, y0, r0 * s0);
					add_corner (out_corners, zero, one, r1 * c0, y1, r1 * s0);
					add_corner (out_corners, zero, one, r0 * c1, y0, r0 * s1);
				}
				if (r1 > 0.0)
				{
					add_corner (out_corners, zero, one, r1 * c0, y1, r1 * s0);
					add_corner (out_corners, zero, one, r1 * c1, y1, r1 * s1);
					add_corner (out_corners, zero, one, r0 * c1, y0, r0 * s1);
				}
			}
#undef RING
	}
	/* as large as the round thing it stands for, across */
	memset (&made, 0, sizeof made);
	for (i = first; i + 8u < out_corners->len; i += 9u)
		add_tetrahedron (&made, zero, &g_array_index (out_corners, gdouble, i), &g_array_index (out_corners, gdouble, i + 3u),
		                 &g_array_index (out_corners, gdouble, i + 6u));
	if (!(made.m > 0.0))
		return FALSE;
	factor = sqrt (inside.m / made.m);
	for (i = first; i + 2u < out_corners->len; i += 3u)
		for (k = 0; k < 3; k++)
		{
			if (k != 1)
				g_array_index (out_corners, gdouble, i + k) *= factor;
		}
	return TRUE;
}

/* ==========================================================================
 * Filled up to a level
 * ========================================================================== */

void
_lrg_weight_cut (const gdouble *corners,
                 guint          n_triangles,
                 const gdouble *down,
                 gdouble        height,
                 WeightCut     *out)
{
	gdouble       apex[3];
	const guint   small = fabs (down[0]) < fabs (down[1]) ? (fabs (down[0]) < fabs (down[2]) ? 0u : 2u) : (fabs (down[1]) < fabs (down[2]) ? 1u : 2u);
	gdouble      *u = out->axes[0];
	gdouble      *v = out->axes[1];
	gdouble       length;
	gdouble       flat[3] = { 0.0, 0.0, 0.0 };       /* area, first moments of the cut */
	gdouble       second[3] = { 0.0, 0.0, 0.0 };
	guint         i;
	guint         k;

	/* all of it: a plane that just touches it */
	if (isinf (height))
		for (height = INFINITY, i = 0; i < 3u * n_triangles; i++)
			height = MIN (height, down[0] * corners[3u * i] + down[1] * corners[3u * i + 1u] + down[2] * corners[3u * i + 2u]);
	for (k = 0; k < 3; k++)
		apex[k] = down[k] * height;
	memset (&out->inside, 0, sizeof out->inside);
	memset (u, 0, 3 * sizeof *u);
	u[small] = 1.0;
	for (k = 0; k < 3; k++)
		u[k] -= down[small] * down[k];
	length = sqrt (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
	for (k = 0; k < 3; k++)
		u[k] /= length;
	v[0] = down[1] * u[2] - down[2] * u[1];
	v[1] = down[2] * u[0] - down[0] * u[2];
	v[2] = down[0] * u[1] - down[1] * u[0];

	for (i = 0; i < n_triangles; i++)
	{
		const gdouble *t = corners + 9u * i;
		gdouble        d[3];
		gdouble        poly[4][3];
		gdouble        ends[2][2] = { { 0.0, 0.0 }, { 0.0, 0.0 } };
		guint          n = 0;
		guint          n_in = 0;

		for (k = 0; k < 3; k++)
		{
			d[k] = down[0] * t[3u * k] + down[1] * t[3u * k + 1u] + down[2] * t[3u * k + 2u] - height;
			n_in += d[k] >= 0.0;
		}
		if (n_in == 0)
			continue;
		if (n_in == 3)
		{
			add_tetrahedron (&out->inside, apex, t, t + 3, t + 6);
			continue;
		}
		for (k = 0; k < 3; k++)
		{
			const guint next = (k + 1u) % 3u;

			if (d[k] >= 0.0)
				memcpy (poly[n++], t + 3u * k, 3 * sizeof (gdouble));
			if ((d[k] >= 0.0) != (d[next] >= 0.0))
			{
				const gdouble s = d[k] / (d[k] - d[next]);
				gdouble      *p = poly[n++];
				gdouble      *end = ends[d[k] >= 0.0 ? 0 : 1];
				guint         j;

				for (j = 0; j < 3; j++)
					p[j] = t[3u * k + j] + s * (t[3u * next + j] - t[3u * k + j]);
				end[0] = u[0] * p[0] + u[1] * p[1] + u[2] * p[2];
				end[1] = v[0] * p[0] + v[1] * p[1] + v[2] * p[2];
			}
		}
		add_tetrahedron (&out->inside, apex, poly[0], poly[1], poly[2]);
		if (n == 4)
			add_tetrahedron (&out->inside, apex, poly[0], poly[2], poly[3]);
		{
			const gdouble *a = ends[0];
			const gdouble *b = ends[1];
			const gdouble  c = a[0] * b[1] - b[0] * a[1];

			flat[0] += c / 2.0;
			flat[1] += c * (a[0] + b[0]) / 6.0;
			flat[2] += c * (a[1] + b[1]) / 6.0;
			second[0] += c * (a[0] * a[0] + a[0] * b[0] + b[0] * b[0]) / 12.0;
			second[1] += c * (a[1] * a[1] + a[1] * b[1] + b[1] * b[1]) / 12.0;
			second[2] += c * (a[0] * b[1] + 2.0 * a[0] * a[1] + 2.0 * b[0] * b[1] + b[0] * a[1]) / 24.0;
		}
	}
	if (flat[0] < 0.0)
		for (k = 0; k < 3; k++)
		{
			flat[k] = -flat[k];
			second[k] = -second[k];
		}
	out->area = flat[0];
	memset (out->middle, 0, sizeof out->middle);
	memset (out->second, 0, sizeof out->second);
	if (flat[0] > 0.0)
	{
		const gdouble x = flat[1] / flat[0];
		const gdouble y = flat[2] / flat[0];

		out->second[0] = MAX (second[0] - flat[0] * x * x, 0.0);
		out->second[1] = MAX (second[1] - flat[0] * y * y, 0.0);
		out->second[2] = second[2] - flat[0] * x * y;
		for (k = 0; k < 3; k++)
			out->middle[k] = u[k] * x + v[k] * y + down[k] * height;
	}
}

gdouble
_lrg_weight_fill (const gdouble *corners,
                  guint          n_triangles,
                  const gdouble *down,
                  gdouble        volume,
                  gdouble        first,
                  WeightCut     *out)
{
	gdouble low = INFINITY;
	gdouble high = -INFINITY;
	gdouble at;
	gdouble span;
	guint   i;

	for (i = 0; i < 3u * n_triangles; i++)
	{
		const gdouble d = down[0] * corners[3u * i] + down[1] * corners[3u * i + 1u] + down[2] * corners[3u * i + 2u];

		low = MIN (low, d);
		high = MAX (high, d);
	}
	span = high - low;
	at = isfinite (first) && first > low && first < high ? first : 0.5 * (low + high);
	for (i = 0; i < 60; i++)
	{
		gdouble miss;
		gdouble next;

		_lrg_weight_cut (corners, n_triangles, down, at, out);
		miss = out->inside.m - volume;
		if (fabs (miss) <= 1e-9 * volume || high - low <= 1e-12 * span)
			break;
		if (miss > 0.0)
			low = at;
		else
			high = at;
		next = out->area > 0.0 ? at + miss / out->area : 0.5 * (low + high);
		at = next > low && next < high ? next : 0.5 * (low + high);
	}
	return at;
}
