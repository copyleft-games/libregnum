/* lrg-fracture-geometry.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polyhedron geometry for LrgFracture (see the private header): plane
 * clipping of closed, possibly non-convex solids with loop-based caps,
 * ear clipping with holes, connected components, convex decomposition,
 * shared-face areas and winding numbers. Everything runs in doubles and
 * in a fixed order, so results are deterministic.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-fracture-geometry-private.h"
#include "../core/lrg-detmath-private.h"

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static inline gdouble
dot3 (const gdouble *a,
      const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void
sub3 (const gdouble *a,
      const gdouble *b,
      gdouble       *out)
{
	out[0] = a[0] - b[0];
	out[1] = a[1] - b[1];
	out[2] = a[2] - b[2];
}

static inline void
cross3 (const gdouble *a,
        const gdouble *b,
        gdouble       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* plane_basis:
 * A unit basis (u, v) of the plane with normal @n, with u x v = n. */
static void
plane_basis (const gdouble *n,
             gdouble       *u,
             gdouble       *v)
{
	gdouble len;

	if (fabs (n[0]) < 0.9)
	{
		u[0] = 0.0; u[1] = n[2]; u[2] = -n[1];
	}
	else
	{
		u[0] = -n[2]; u[1] = 0.0; u[2] = n[0];
	}
	len = sqrt (dot3 (u, u));
	u[0] /= len; u[1] /= len; u[2] /= len;
	cross3 (n, u, v);
}

/* point_less:
 * A total order on points (lexicographic), for canonical edge order. */
static gboolean
point_less (const gdouble *a,
            const gdouble *b)
{
	if (a[0] != b[0])
		return a[0] < b[0];
	if (a[1] != b[1])
		return a[1] < b[1];
	return a[2] < b[2];
}

/* point keys: three doubles compared bit for bit */
typedef struct
{
	gdouble p[3];
} PointKey;

/* mix_words:
 * A hash of @n 64-bit words (the bit patterns of doubles). */
static guint
mix_words (const guint64 *w,
           guint          n)
{
	guint64 h = G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);
	guint   i;

	for (i = 0; i < n; i++)
	{
		h ^= w[i] + G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) + (h << 6) + (h >> 2);
		h *= G_GUINT64_CONSTANT (0xff51afd7ed558ccd);
	}
	h ^= h >> 33;
	return (guint) h;
}

static guint
point_hash (gconstpointer key)
{
	guint64 w[3];

	memcpy (w, key, sizeof (w));
	return mix_words (w, 3);
}

static gboolean
point_equal (gconstpointer a,
             gconstpointer b)
{
	return memcmp (a, b, sizeof (PointKey)) == 0;
}

typedef struct
{
	gdouble a[3];
	gdouble b[3];
} EdgeKey;

static guint
edge_hash (gconstpointer key)
{
	guint64 w[6];

	memcpy (w, key, sizeof (w));
	return mix_words (w, 6);
}

static gboolean
edge_equal (gconstpointer a,
            gconstpointer b)
{
	return memcmp (a, b, sizeof (EdgeKey)) == 0;
}

static gboolean
same_point (const gdouble *a,
            const gdouble *b)
{
	return memcmp (a, b, 3 * sizeof (gdouble)) == 0;
}

/* ==========================================================================
 * Face arrays
 * ========================================================================== */

static void
face_clear (gpointer data)
{
	LrgFxFace *f = data;

	g_clear_pointer (&f->corners, g_array_unref);
}

GArray *
lrg_fx_faces_new (void)
{
	GArray *a = g_array_new (FALSE, TRUE, sizeof (LrgFxFace));

	g_array_set_clear_func (a, face_clear);
	return a;
}

GArray *
lrg_fx_faces_copy (GArray *faces)
{
	GArray *out = lrg_fx_faces_new ();
	guint   i;

	for (i = 0; i < faces->len; i++)
	{
		LrgFxFace f = g_array_index (faces, LrgFxFace, i);

		f.corners = g_array_copy (f.corners);
		g_array_append_val (out, f);
	}
	return out;
}

/* newell_normal:
 * The unit normal of a polygon by Newell's method; FALSE when degenerate. */
static gboolean
newell_normal (const LrgFxCorner *c,
               guint              n,
               gdouble           *out)
{
	gdouble len;
	guint   i;

	out[0] = out[1] = out[2] = 0.0;
	for (i = 0; i < n; i++)
	{
		const gdouble *a = c[i].p;
		const gdouble *b = c[(i + 1) % n].p;

		out[0] += (a[1] - b[1]) * (a[2] + b[2]);
		out[1] += (a[2] - b[2]) * (a[0] + b[0]);
		out[2] += (a[0] - b[0]) * (a[1] + b[1]);
	}
	len = sqrt (dot3 (out, out));
	if (!(len > 0.0))
		return FALSE;
	out[0] /= len;
	out[1] /= len;
	out[2] /= len;
	return TRUE;
}

void
lrg_fx_faces_add (GArray            *faces,
                  const LrgFxCorner *corners,
                  guint              n,
                  guint32            material,
                  gboolean           interior)
{
	LrgFxFace f;

	memset (&f, 0, sizeof (f));
	if (n < 3 || !newell_normal (corners, n, f.normal))
		return;
	f.corners = g_array_sized_new (FALSE, FALSE, sizeof (LrgFxCorner), n);
	g_array_append_vals (f.corners, corners, n);
	f.material = material;
	f.interior = interior;
	g_array_append_val (faces, f);
}

void
lrg_fx_faces_transform (GArray        *faces,
                        const gdouble *m)
{
	guint f;
	guint i;

	for (f = 0; f < faces->len; f++)
	{
		LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);
		gdouble    u[3];
		gdouble    v[3];

		for (i = 0; i < face->corners->len; i++)
		{
			LrgFxCorner *c = &g_array_index (face->corners, LrgFxCorner, i);
			gdouble      p[3];

			memcpy (p, c->p, sizeof (p));
			c->p[0] = m[0] * p[0] + m[1] * p[1] + m[2] * p[2];
			c->p[1] = m[3] * p[0] + m[4] * p[1] + m[5] * p[2];
			c->p[2] = m[6] * p[0] + m[7] * p[1] + m[8] * p[2];
		}
		newell_normal ((const LrgFxCorner *) face->corners->data, face->corners->len, face->normal);
		if (!face->interior)
			continue;
		plane_basis (face->normal, u, v);
		for (i = 0; i < face->corners->len; i++)
		{
			LrgFxCorner *c = &g_array_index (face->corners, LrgFxCorner, i);

			c->uv[0] = dot3 (c->p, u);
			c->uv[1] = dot3 (c->p, v);
		}
	}
}

/* polygon_area:
 * The area of a planar polygon along its normal. */
static gdouble
polygon_area (const LrgFxFace *f)
{
	gdouble s[3] = { 0.0, 0.0, 0.0 };
	guint   n = f->corners->len;
	guint   i;

	for (i = 0; i < n; i++)
	{
		gdouble c[3];

		cross3 (g_array_index (f->corners, LrgFxCorner, i).p,
		        g_array_index (f->corners, LrgFxCorner, (i + 1) % n).p, c);
		s[0] += c[0];
		s[1] += c[1];
		s[2] += c[2];
	}
	return 0.5 * fabs (dot3 (s, f->normal));
}

gdouble
lrg_fx_volume (GArray *faces)
{
	gdouble v = 0.0;
	guint   f;
	guint   i;

	/* divergence theorem: sum of fan tetrahedra against the origin */
	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);
		const gdouble   *a = g_array_index (face->corners, LrgFxCorner, 0).p;

		for (i = 1; i + 1 < face->corners->len; i++)
		{
			const gdouble *b = g_array_index (face->corners, LrgFxCorner, i).p;
			const gdouble *c = g_array_index (face->corners, LrgFxCorner, i + 1).p;
			gdouble        bc[3];

			cross3 (b, c, bc);
			v += dot3 (a, bc);
		}
	}
	return v / 6.0;
}

/* ==========================================================================
 * Ear clipping with holes
 * ========================================================================== */

static inline gdouble
cross2 (const gdouble *o,
        const gdouble *a,
        const gdouble *b)
{
	return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
}

/* in_triangle:
 * Whether @p lies inside or on triangle (a, b, c) (counter-clockwise). */
static gboolean
in_triangle (const gdouble *p,
             const gdouble *a,
             const gdouble *b,
             const gdouble *c,
             gdouble        eps)
{
	return cross2 (a, b, p) >= -eps && cross2 (b, c, p) >= -eps && cross2 (c, a, p) >= -eps;
}

static gboolean
same2 (const gdouble *a,
       const gdouble *b)
{
	return a[0] == b[0] && a[1] == b[1];
}

static void ear_clip (const gdouble *xy,
                      GArray        *poly,
                      gdouble        area_eps,
                      GArray        *tris);

/* segments_cross:
 * Whether segments (a, b) and (c, d) cross at a point inside both. */
static gboolean
segments_cross (const gdouble *a,
                const gdouble *b,
                const gdouble *c,
                const gdouble *d,
                gdouble        eps)
{
	gdouble d1 = cross2 (c, d, a);
	gdouble d2 = cross2 (c, d, b);
	gdouble d3 = cross2 (a, b, c);
	gdouble d4 = cross2 (a, b, d);

	return ((d1 > eps && d2 < -eps) || (d1 < -eps && d2 > eps)) &&
	       ((d3 > eps && d4 < -eps) || (d3 < -eps && d4 > eps));
}

/* valid_diagonal:
 * Whether corners i and j of @poly see each other through the inside:
 * the segment leaves i into the polygon, crosses no edge and passes
 * through no other corner. */
static gboolean
valid_diagonal (const gdouble *xy,
                GArray        *poly,
                guint          i,
                guint          j,
                gdouble        eps)
{
	guint          n = poly->len;
	const gdouble *a = xy + 2 * g_array_index (poly, guint, i);
	const gdouble *b = xy + 2 * g_array_index (poly, guint, j);
	const gdouble *ap = xy + 2 * g_array_index (poly, guint, (i + n - 1) % n);
	const gdouble *an = xy + 2 * g_array_index (poly, guint, (i + 1) % n);
	gdouble        len2 = (b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]);
	guint          k;

	if (same2 (a, b) || !(len2 > 0.0))
		return FALSE;
	/* inside the corner's cone at i */
	if (cross2 (ap, a, an) >= 0.0)
	{
		if (!(cross2 (a, an, b) > eps && cross2 (ap, a, b) > eps))
			return FALSE;
	}
	else if (!(cross2 (a, an, b) > eps || cross2 (ap, a, b) > eps))
	{
		return FALSE;
	}
	for (k = 0; k < n; k++)
	{
		const gdouble *p = xy + 2 * g_array_index (poly, guint, k);
		const gdouble *q = xy + 2 * g_array_index (poly, guint, (k + 1) % n);
		gdouble        t;

		/* no corner on the open segment */
		if (!same2 (p, a) && !same2 (p, b) && fabs (cross2 (a, b, p)) <= eps)
		{
			t = ((p[0] - a[0]) * (b[0] - a[0]) + (p[1] - a[1]) * (b[1] - a[1])) / len2;
			if (t > 0.0 && t < 1.0)
				return FALSE;
		}
		/* no edge crossed */
		if (same2 (p, a) || same2 (p, b) || same2 (q, a) || same2 (q, b))
			continue;
		if (segments_cross (a, b, p, q, eps))
			return FALSE;
	}
	return TRUE;
}

/* split_polygon:
 * Cuts @poly along the first valid diagonal into two polygons and
 * triangulates each. FALSE when there is none. */
static gboolean
split_polygon (const gdouble *xy,
               GArray        *poly,
               gdouble        area_eps,
               GArray        *tris)
{
	guint n = poly->len;
	guint i;
	guint j;

	for (i = 0; i < n; i++)
		for (j = i + 2; j < n; j++)
		{
			g_autoptr(GArray) one = NULL;
			g_autoptr(GArray) two = NULL;
			guint             k;

			if (i == 0 && j == n - 1)
				continue;
			if (!valid_diagonal (xy, poly, i, j, area_eps) || !valid_diagonal (xy, poly, j, i, area_eps))
				continue;
			one = g_array_new (FALSE, FALSE, sizeof (guint));
			two = g_array_new (FALSE, FALSE, sizeof (guint));
			for (k = i; k <= j; k++)
				g_array_append_val (one, g_array_index (poly, guint, k));
			for (k = j; k != i; k = (k + 1) % n)
				g_array_append_val (two, g_array_index (poly, guint, k));
			g_array_append_val (two, g_array_index (poly, guint, i));
			ear_clip (xy, one, area_eps, tris);
			ear_clip (xy, two, area_eps, tris);
			g_array_set_size (poly, 0);
			return TRUE;
		}
	return FALSE;
}

/* ear_clip:
 * Triangulates the simple (possibly pinched) counter-clockwise polygon of
 * indices @poly into @tris. */
static void
ear_clip (const gdouble *xy,
          GArray        *poly,
          gdouble        area_eps,
          GArray        *tris)
{
	gboolean simple = TRUE;
	guint    q;

	/* a convex polygon visiting no corner twice (every face, and the caps
	 * of convex cuts) needs no diagonal checks: any convex corner with no
	 * other corner in its triangle is an ear */
	for (q = 0; q < poly->len && simple; q++)
	{
		guint          n0 = poly->len;
		const gdouble *a = xy + 2 * g_array_index (poly, guint, (q + n0 - 1) % n0);
		const gdouble *b = xy + 2 * g_array_index (poly, guint, q);
		const gdouble *c = xy + 2 * g_array_index (poly, guint, (q + 1) % n0);
		guint          r;

		if (cross2 (a, b, c) < -area_eps)
			simple = FALSE;
		for (r = q + 1; r < n0 && simple; r++)
			if (same2 (b, xy + 2 * g_array_index (poly, guint, r)))
				simple = FALSE;
	}

	while (poly->len > 3)
	{
		guint    n = poly->len;
		gboolean found = FALSE;
		guint    best = 0;
		gdouble  best_cross = -G_MAXDOUBLE;
		guint    best_ear = 0;
		gdouble  ear_quality = -1.0;
		guint    k;

		/* every valid ear is scored; the roundest (area over the sum of
		 * squared sides) is clipped, which avoids long slivers */
		for (k = 0; k < n; k++)
		{
			guint          ia = g_array_index (poly, guint, (k + n - 1) % n);
			guint          ib = g_array_index (poly, guint, k);
			guint          ic = g_array_index (poly, guint, (k + 1) % n);
			const gdouble *a = xy + 2 * ia;
			const gdouble *b = xy + 2 * ib;
			const gdouble *c = xy + 2 * ic;
			gdouble        cr = cross2 (a, b, c);
			gboolean       ear = TRUE;
			guint          j;

			if (cr > best_cross)
			{
				best_cross = cr;
				best = k;
			}
			if (cr <= area_eps)
				continue;
			/* the closing diagonal must be a real diagonal from both ends
			 * (in each end's own corner cone, crossing no edge, through no
			 * corner): this keeps ears at a pinched corner (a corner the
			 * polygon visits twice, as hole bridges make) from sweeping
			 * over another wedge of it */
			if (!simple &&
			    (!valid_diagonal (xy, poly, (k + n - 1) % n, (k + 1) % n, area_eps) ||
			     !valid_diagonal (xy, poly, (k + 1) % n, (k + n - 1) % n, area_eps)))
				continue;
			/* and no other corner strictly inside */
			for (j = 0; j < n && ear; j++)
			{
				const gdouble *p = xy + 2 * g_array_index (poly, guint, j);

				if (same2 (p, a) || same2 (p, b) || same2 (p, c))
					continue;
				/* strictly inside blocks; on the diagonal blocks too on
				 * the fast path (valid_diagonal checks that otherwise) */
				if (in_triangle (p, a, b, c, simple ? area_eps : -area_eps))
					ear = FALSE;
			}
			if (ear)
			{
				gdouble q = cr / ((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) +
				                  (c[0] - b[0]) * (c[0] - b[0]) + (c[1] - b[1]) * (c[1] - b[1]) +
				                  (a[0] - c[0]) * (a[0] - c[0]) + (a[1] - c[1]) * (a[1] - c[1]));

				if (q > ear_quality)
				{
					ear_quality = q;
					best_ear = k;
				}
				found = TRUE;
			}
		}
		if (found)
		{
			guint tri[3] = { g_array_index (poly, guint, (best_ear + n - 1) % n),
			                 g_array_index (poly, guint, best_ear),
			                 g_array_index (poly, guint, (best_ear + 1) % n) };

			g_array_append_vals (tris, tri, 3);
			g_array_remove_index (poly, best_ear);
			continue;
		}
		/* no ear (corners lying on would-be diagonals, typical of the
		 * collinear corners of voxel-like shapes): split along a valid
		 * diagonal and triangulate the halves */
		if (!found && split_polygon (xy, poly, area_eps, tris))
			return;
		if (!found)
		{
			/* degenerate leftovers (collinear corners): clip the most
			 * convex corner anyway, and emit the triangle even when its
			 * area is zero: dropping it would leave a T-junction (the
			 * diagonal it closes is an edge of a triangle already made) */
			guint ia = g_array_index (poly, guint, (best + n - 1) % n);
			guint ib = g_array_index (poly, guint, best);
			guint ic = g_array_index (poly, guint, (best + 1) % n);

			if (best_cross >= -area_eps)
			{
				guint tri[3] = { ia, ib, ic };

				g_array_append_vals (tris, tri, 3);
			}
			g_array_remove_index (poly, best);
		}
	}
	if (poly->len == 3)
	{
		guint ia = g_array_index (poly, guint, 0);
		guint ib = g_array_index (poly, guint, 1);
		guint ic = g_array_index (poly, guint, 2);

		if (cross2 (xy + 2 * ia, xy + 2 * ib, xy + 2 * ic) >= -area_eps)
		{
			guint tri[3] = { ia, ib, ic };

			g_array_append_vals (tris, tri, 3);
		}
	}
}

/* bridge_hole:
 * Splices the hole whose indices are @first .. @first + @size - 1 into
 * @poly through a bridge from its rightmost corner (Eberly's method).
 * FALSE when no visible corner was found. */
static gboolean
bridge_hole (const gdouble *xy,
             GArray        *poly,
             guint          first,
             guint          size,
             gdouble        eps)
{
	const gdouble *m;
	guint          mi = first;
	gdouble        best_x = G_MAXDOUBLE;
	gint           edge = -1;
	guint          pi;
	guint          n = poly->len;
	guint          i;
	g_autoptr(GArray) spliced = NULL;

	/* the hole's rightmost corner (ties: lowest y) */
	for (i = first; i < first + size; i++)
	{
		const gdouble *p = xy + 2 * i;
		const gdouble *q = xy + 2 * mi;

		if (p[0] > q[0] || (p[0] == q[0] && p[1] < q[1]))
			mi = i;
	}
	m = xy + 2 * mi;

	/* the nearest edge the ray +x from m hits */
	for (i = 0; i < n; i++)
	{
		const gdouble *a = xy + 2 * g_array_index (poly, guint, i);
		const gdouble *b = xy + 2 * g_array_index (poly, guint, (i + 1) % n);
		gdouble        x;

		if ((a[1] > m[1]) == (b[1] > m[1]) || fabs (a[1] - m[1]) <= eps || fabs (b[1] - m[1]) <= eps)
			continue;   /* endpoints on the ray are handled as corners above */
		x = a[0] + (m[1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1]);
		if (x >= m[0] - eps && x < best_x)
		{
			best_x = x;
			edge = (gint) i;
		}
	}
	/* a corner exactly on the ray (right of m) that is nearer than every
	 * edge crossing is the bridge's end: it is visible, and an edge-based
	 * choice would run the bridge along the boundary through it */
	{
		gint  on_ray = -1;
		gdouble on_x = G_MAXDOUBLE;

		for (i = 0; i < n; i++)
		{
			const gdouble *a = xy + 2 * g_array_index (poly, guint, i);

			/* projected collinear points differ in their last bits: a
			 * corner within eps of the ray is on it */
			if (fabs (a[1] - m[1]) <= eps && a[0] >= m[0] - eps && a[0] < on_x)
			{
				on_x = a[0];
				on_ray = (gint) i;
			}
		}
		if (on_ray >= 0 && on_x <= best_x)
		{
			pi = (guint) on_ray;
			goto splice;
		}
	}
	if (edge < 0)
		return FALSE;

	/* the edge's endpoint with the larger x, unless the ray hits a corner
	 * exactly (then that corner) or a reflex corner inside (m, hit, p) is
	 * closer in angle to the ray; only corners at or right of m count */
	{
		guint          ea = (guint) edge;
		guint          eb = ((guint) edge + 1) % n;
		const gdouble *a = xy + 2 * g_array_index (poly, guint, ea);
		const gdouble *b = xy + 2 * g_array_index (poly, guint, eb);
		gdouble        hit[2] = { best_x, m[1] };
		const gdouble *p;
		gdouble        best_cos = -2.0;
		gdouble        best_d2 = G_MAXDOUBLE;

		pi = a[0] > b[0] ? ea : eb;
		p = xy + 2 * g_array_index (poly, guint, pi);

		/* p on the ray itself: the triangle is flat, p is visible */
		if (fabs (cross2 (m, hit, p)) <= eps * eps)
			goto splice;
		for (i = 0; i < n; i++)
		{
			const gdouble *r = xy + 2 * g_array_index (poly, guint, i);
			const gdouble *rp = xy + 2 * g_array_index (poly, guint, (i + n - 1) % n);
			const gdouble *rn = xy + 2 * g_array_index (poly, guint, (i + 1) % n);
			gdouble        dx;
			gdouble        dy;
			gdouble        len;
			gdouble        c;
			gboolean       inside;

			if (i == pi || r[0] < m[0] || cross2 (rp, r, rn) > 0.0)
				continue;   /* only reflex corners right of m can block the view */
			/* the triangle (m, hit, p) in either winding */
			inside = cross2 (m, hit, p) >= 0.0 ? in_triangle (r, m, hit, p, eps * eps)
			                                   : in_triangle (r, m, p, hit, eps * eps);
			if (!inside)
				continue;
			dx = r[0] - m[0];
			dy = r[1] - m[1];
			len = sqrt (dx * dx + dy * dy);
			if (!(len > 0.0))
				continue;
			c = dx / len;
			if (c > best_cos || (c == best_cos && len * len < best_d2))
			{
				best_cos = c;
				best_d2 = len * len;
				pi = i;
			}
		}
	}

splice:
	/* poly[..pi], m, hole round from m, m, poly[pi], poly[pi+1..] */
	spliced = g_array_sized_new (FALSE, FALSE, sizeof (guint), n + size + 2);
	for (i = 0; i <= pi; i++)
		g_array_append_val (spliced, g_array_index (poly, guint, i));
	for (i = 0; i <= size; i++)
	{
		guint h = first + (mi - first + i) % size;

		g_array_append_val (spliced, h);
	}
	g_array_append_val (spliced, g_array_index (poly, guint, pi));
	for (i = pi + 1; i < n; i++)
		g_array_append_val (spliced, g_array_index (poly, guint, i));
	g_array_set_size (poly, 0);
	g_array_append_vals (poly, spliced->data, spliced->len);
	return TRUE;
}

typedef struct
{
	guint   first;
	guint   size;
	gdouble max_x;
} HoleRef;

static gint
hole_compare (gconstpointer a,
              gconstpointer b)
{
	const HoleRef *x = a;
	const HoleRef *y = b;

	if (x->max_x != y->max_x)
		return x->max_x > y->max_x ? -1 : 1;
	return x->first < y->first ? -1 : (x->first > y->first ? 1 : 0);
}

gboolean
lrg_fx_triangulate_loops (const gdouble *xy,
                          const guint   *loop_sizes,
                          guint          n_loops,
                          GArray        *tris)
{
	g_autoptr(GArray) poly = NULL;
	g_autoptr(GArray) holes = NULL;
	gdouble           lo[2] = { G_MAXDOUBLE, G_MAXDOUBLE };
	gdouble           hi[2] = { -G_MAXDOUBLE, -G_MAXDOUBLE };
	gdouble           area_eps;
	guint             total = 0;
	guint             first;
	guint             l;
	guint             i;

	if (n_loops == 0 || loop_sizes[0] < 3)
		return FALSE;
	for (l = 0; l < n_loops; l++)
		total += loop_sizes[l];
	for (i = 0; i < total; i++)
	{
		lo[0] = MIN (lo[0], xy[2 * i]);
		lo[1] = MIN (lo[1], xy[2 * i + 1]);
		hi[0] = MAX (hi[0], xy[2 * i]);
		hi[1] = MAX (hi[1], xy[2 * i + 1]);
	}
	/* areas below this are treated as zero (collinear corners) */
	area_eps = 1.0e-14 * ((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]));

	poly = g_array_sized_new (FALSE, FALSE, sizeof (guint), total + 2 * n_loops);
	for (i = 0; i < loop_sizes[0]; i++)
		g_array_append_val (poly, i);

	/* holes, rightmost first */
	holes = g_array_new (FALSE, FALSE, sizeof (HoleRef));
	first = loop_sizes[0];
	for (l = 1; l < n_loops; l++)
	{
		HoleRef h;

		h.first = first;
		h.size = loop_sizes[l];
		h.max_x = -G_MAXDOUBLE;
		for (i = first; i < first + h.size; i++)
			h.max_x = MAX (h.max_x, xy[2 * i]);
		if (h.size >= 3)
			g_array_append_val (holes, h);
		first += loop_sizes[l];
	}
	g_array_sort (holes, hole_compare);
	for (l = 0; l < holes->len; l++)
	{
		const HoleRef *h = &g_array_index (holes, HoleRef, l);

		if (!bridge_hole (xy, poly, h->first, h->size, sqrt (area_eps)))
			return FALSE;
	}

	ear_clip (xy, poly, area_eps, tris);
	return TRUE;
}

GArray *
lrg_fx_triangulate (GArray *faces)
{
	GArray *out = lrg_fx_faces_new ();
	guint   f;

	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace  *face = &g_array_index (faces, LrgFxFace, f);
		guint             n = face->corners->len;
		g_autofree gdouble *xy = NULL;
		g_autoptr(GArray) tris = NULL;
		gdouble           u[3];
		gdouble           v[3];
		guint             i;

		if (n == 3)
		{
			LrgFxFace copy = *face;

			copy.corners = g_array_copy (face->corners);
			g_array_append_val (out, copy);
			continue;
		}
		/* project onto the face plane and ear-clip */
		plane_basis (face->normal, u, v);
		xy = g_new (gdouble, 2 * n);
		for (i = 0; i < n; i++)
		{
			const gdouble *p = g_array_index (face->corners, LrgFxCorner, i).p;

			xy[2 * i] = dot3 (p, u);
			xy[2 * i + 1] = dot3 (p, v);
		}
		tris = g_array_new (FALSE, FALSE, sizeof (guint));
		lrg_fx_triangulate_loops (xy, &n, 1, tris);
		for (i = 0; i + 2 < tris->len; i += 3)
		{
			LrgFxFace t;

			t = *face;
			t.corners = g_array_sized_new (FALSE, FALSE, sizeof (LrgFxCorner), 3);
			g_array_append_val (t.corners, g_array_index (face->corners, LrgFxCorner, g_array_index (tris, guint, i)));
			g_array_append_val (t.corners, g_array_index (face->corners, LrgFxCorner, g_array_index (tris, guint, i + 1)));
			g_array_append_val (t.corners, g_array_index (face->corners, LrgFxCorner, g_array_index (tris, guint, i + 2)));
			g_array_append_val (out, t);
		}
	}
	return out;
}

/* ==========================================================================
 * Clipping
 * ========================================================================== */

/* a directed piece of the cut's boundary (on the plane) */
typedef struct
{
	gdouble a[3];
	gdouble b[3];
} Segment;

/* crossing:
 * Where the plane crosses edge (a, b), computed from the endpoints in a
 * canonical order so both faces of the edge get the same bits. */
static void
crossing (const LrgFxCorner *a,
          const LrgFxCorner *b,
          const gdouble     *n,
          gdouble            d,
          gdouble            eps,
          LrgFxCorner       *out)
{
	const LrgFxCorner *p = a;
	const LrgFxCorner *q = b;
	gdouble            sp;
	gdouble            sq;
	gdouble            t;
	guint              k;

	/* an endpoint on the plane (within eps) is the crossing itself: every
	 * edge reaching that vertex then gives exactly its bits (p + (q - p)
	 * need not round back to q) */
	if (fabs (dot3 (n, a->p) - d) <= eps)
	{
		*out = *a;
		return;
	}
	if (fabs (dot3 (n, b->p) - d) <= eps)
	{
		*out = *b;
		return;
	}
	if (point_less (b->p, a->p))
	{
		p = b;
		q = a;
	}
	sp = dot3 (n, p->p) - d;
	sq = dot3 (n, q->p) - d;
	t = sp / (sp - sq);
	for (k = 0; k < 3; k++)
		out->p[k] = p->p[k] + t * (q->p[k] - p->p[k]);
	for (k = 0; k < 2; k++)
		out->uv[k] = p->uv[k] + t * (q->uv[k] - p->uv[k]);
}

/* chain_loops:
 * Joins the segments into closed loops (point lists). At a corner where
 * several segments start, the leftmost turn is taken (keeps loops that
 * touch at a point apart). FALSE when a loop does not close. */
static gboolean
chain_loops (GArray        *segs,
             const gdouble *n,
             GPtrArray     *loops)
{
	g_autoptr(GHashTable) starts = g_hash_table_new_full (point_hash, point_equal, NULL,
	                                                     (GDestroyNotify) g_array_unref);
	g_autofree gboolean  *used = g_new0 (gboolean, MAX (segs->len, 1u));
	gdouble               u[3];
	gdouble               v[3];
	guint                 i;

	plane_basis (n, u, v);
	for (i = 0; i < segs->len; i++)
	{
		Segment *s = &g_array_index (segs, Segment, i);
		GArray  *list = g_hash_table_lookup (starts, s->a);

		if (list == NULL)
		{
			list = g_array_new (FALSE, FALSE, sizeof (guint));
			g_hash_table_insert (starts, s->a, list);
		}
		g_array_append_val (list, i);
	}

	for (i = 0; i < segs->len; i++)
	{
		GArray *loop;
		guint   cur = i;
		guint   steps = 0;

		if (used[i])
			continue;
		loop = g_array_new (FALSE, FALSE, sizeof (PointKey));
		while (TRUE)
		{
			Segment *s = &g_array_index (segs, Segment, cur);
			GArray  *next;
			guint    best = G_MAXUINT;
			gdouble  best_angle = -G_MAXDOUBLE;
			guint    j;

			used[cur] = TRUE;
			g_array_append_vals (loop, s->a, 1);
			if (same_point (s->b, g_array_index (segs, Segment, i).a))
				break;
			if (++steps > segs->len)
			{
				g_array_unref (loop);
				return FALSE;
			}
			next = g_hash_table_lookup (starts, s->b);
			for (j = 0; next != NULL && j < next->len; j++)
			{
				guint          c = g_array_index (next, guint, j);
				const Segment *t = &g_array_index (segs, Segment, c);
				gdouble        din[3];
				gdouble        dout[3];
				gdouble        x;
				gdouble        y;
				gdouble        ang;

				if (used[c])
					continue;
				sub3 (s->b, s->a, din);
				sub3 (t->b, t->a, dout);
				/* the signed turn from din to dout in the plane */
				x = dot3 (din, u) * dot3 (dout, u) + dot3 (din, v) * dot3 (dout, v);
				y = dot3 (din, u) * dot3 (dout, v) - dot3 (din, v) * dot3 (dout, u);
				ang = lrg_det_atan2 (y, x);
				if (ang > best_angle)
				{
					best_angle = ang;
					best = c;
				}
			}
			if (best == G_MAXUINT)
			{
				g_array_unref (loop);
				return FALSE;
			}
			cur = best;
		}
		g_ptr_array_add (loops, loop);
	}
	return TRUE;
}

/* loop_area_2d:
 * Signed area of a loop projected on (u, v). */
static gdouble
loop_area_2d (const gdouble *xy,
              guint          n)
{
	gdouble a = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		const gdouble *p = xy + 2 * i;
		const gdouble *q = xy + 2 * ((i + 1) % n);

		a += p[0] * q[1] - q[0] * p[1];
	}
	return 0.5 * a;
}

/* point_in_loop:
 * Crossing-number test of @p against a 2D loop. */
static gboolean
point_in_loop (const gdouble *p,
               const gdouble *xy,
               guint          n)
{
	gboolean in = FALSE;
	guint    i;

	for (i = 0; i < n; i++)
	{
		const gdouble *a = xy + 2 * i;
		const gdouble *b = xy + 2 * ((i + 1) % n);

		if ((a[1] > p[1]) != (b[1] > p[1]) &&
		    p[0] < a[0] + (p[1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1]))
			in = !in;
	}
	return in;
}

/* build_caps:
 * Triangulates the loops (outer counter-clockwise, holes clockwise seen
 * from +n) into cap faces appended to @out. Returns the caps' area. */
static gdouble
build_caps (GPtrArray     *loops,
            const gdouble *n,
            guint32        material,
            GArray        *out,
            gboolean      *valid)
{
	g_autofree gdouble **xy = g_new0 (gdouble *, MAX (loops->len, 1u));
	g_autofree gdouble  *area = g_new0 (gdouble, MAX (loops->len, 1u));
	g_autofree gint     *owner = g_new (gint, MAX (loops->len, 1u));
	g_autofree gboolean *sliver = g_new0 (gboolean, MAX (loops->len, 1u));
	guint                first_cap = out->len;
	gdouble              u[3];
	gdouble              v[3];
	gdouble              total = 0.0;
	gdouble              lo[2] = { G_MAXDOUBLE, G_MAXDOUBLE };
	gdouble              hi[2] = { -G_MAXDOUBLE, -G_MAXDOUBLE };
	gdouble              sliver_area;
	guint                i;
	guint                j;

	*valid = TRUE;
	plane_basis (n, u, v);
	for (i = 0; i < loops->len; i++)
	{
		GArray *loop = g_ptr_array_index (loops, i);

		xy[i] = g_new (gdouble, 2 * MAX (loop->len, 1u));
		for (j = 0; j < loop->len; j++)
		{
			const gdouble *p = g_array_index (loop, PointKey, j).p;

			xy[i][2 * j] = dot3 (p, u);
			xy[i][2 * j + 1] = dot3 (p, v);
		}
		area[i] = loop->len >= 3 ? loop_area_2d (xy[i], loop->len) : 0.0;
		owner[i] = -1;
		for (j = 0; j < loop->len; j++)
		{
			lo[0] = MIN (lo[0], xy[i][2 * j]);
			lo[1] = MIN (lo[1], xy[i][2 * j + 1]);
			hi[0] = MAX (hi[0], xy[i][2 * j]);
			hi[1] = MAX (hi[1], xy[i][2 * j + 1]);
		}
	}

	/* loops of (numerically) no area: slivers where the cut grazes
	 * corners. They are closed with a fan, which is topologically right
	 * whatever their shape, and take no part as outer loops or holes */
	sliver_area = 1.0e-12 * ((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]));
	for (i = 0; i < loops->len; i++)
	{
		GArray *loop = g_ptr_array_index (loops, i);
		guint   k;

		if (fabs (area[i]) > sliver_area)
			continue;
		sliver[i] = TRUE;
		for (k = 1; k + 1 < loop->len; k++)
		{
			LrgFxFace face;
			guint     idx[3] = { 0, k, k + 1 };
			guint     m;

			face.corners = g_array_sized_new (FALSE, FALSE, sizeof (LrgFxCorner), 3);
			for (m = 0; m < 3; m++)
			{
				LrgFxCorner c;

				memcpy (c.p, g_array_index (loop, PointKey, idx[m]).p, sizeof (c.p));
				c.uv[0] = xy[i][2 * idx[m]];
				c.uv[1] = xy[i][2 * idx[m] + 1];
				g_array_append_val (face.corners, c);
			}
			memcpy (face.normal, n, sizeof (face.normal));
			face.material = material;
			face.interior = TRUE;
			g_array_append_val (out, face);
		}
	}

	/* every hole belongs to the smallest outer loop around it */
	for (i = 0; i < loops->len; i++)
	{
		gdouble best = G_MAXDOUBLE;

		if (sliver[i] || area[i] >= 0.0)
			continue;
		for (j = 0; j < loops->len; j++)
		{
			GArray *outer = g_ptr_array_index (loops, j);

			if (sliver[j] || area[j] <= 0.0 || area[j] >= best)
				continue;
			if (point_in_loop (xy[i], xy[j], outer->len))
			{
				best = area[j];
				owner[i] = (gint) j;
			}
		}
	}

	/* each outer loop with its holes */
	for (i = 0; i < loops->len; i++)
	{
		g_autoptr(GArray) pts = NULL;
		g_autoptr(GArray) sizes = NULL;
		g_autoptr(GArray) corners = NULL;
		g_autoptr(GArray) tris = NULL;
		guint             k;

		if (sliver[i] || area[i] <= 0.0)
			continue;
		pts = g_array_new (FALSE, FALSE, sizeof (gdouble));
		sizes = g_array_new (FALSE, FALSE, sizeof (guint));
		corners = g_array_new (FALSE, FALSE, sizeof (LrgFxCorner));
		/* outer, then its holes in loop order */
		for (k = 0; k < 2; k++)
		{
			for (j = 0; j < loops->len; j++)
			{
				GArray *loop = g_ptr_array_index (loops, j);
				guint   m;

				if (sliver[j] || (k == 0 ? j != i : owner[j] != (gint) i))
					continue;
				g_array_append_val (sizes, loop->len);
				g_array_append_vals (pts, xy[j], 2 * loop->len);
				for (m = 0; m < loop->len; m++)
				{
					LrgFxCorner c;

					memcpy (c.p, g_array_index (loop, PointKey, m).p, sizeof (c.p));
					/* planar texture projection of the cut, 1 unit per metre */
					c.uv[0] = xy[j][2 * m];
					c.uv[1] = xy[j][2 * m + 1];
					g_array_append_val (corners, c);
				}
			}
		}
		tris = g_array_new (FALSE, FALSE, sizeof (guint));
		if (!lrg_fx_triangulate_loops ((const gdouble *) pts->data, (const guint *) sizes->data,
		                               sizes->len, tris))
		{
			*valid = FALSE;
			continue;
		}
		for (k = 0; k + 2 < tris->len; k += 3)
		{
			LrgFxFace face;

			face.corners = g_array_sized_new (FALSE, FALSE, sizeof (LrgFxCorner), 3);
			for (j = 0; j < 3; j++)
				g_array_append_val (face.corners,
				                    g_array_index (corners, LrgFxCorner, g_array_index (tris, guint, k + j)));
			memcpy (face.normal, n, sizeof (face.normal));
			face.material = material;
			face.interior = TRUE;
			total += polygon_area (&face);
			g_array_append_val (out, face);
		}
	}

	for (i = 0; i < loops->len; i++)
		g_free (xy[i]);

	/* the caps must close the cut exactly: every loop edge once in the
	 * caps' own direction, every other cap edge paired with its reverse
	 * (an unusable triangulation of a degenerate loop fails here, and the
	 * caller retries with a moved plane instead of passing on a leak) */
	if (*valid)
	{
		g_autoptr(GHashTable) count = g_hash_table_new_full (edge_hash, edge_equal, g_free, NULL);
		GHashTableIter        it;
		gpointer              key;
		gpointer              value;
		guint                 f;

		for (f = first_cap; f < out->len; f++)
		{
			const LrgFxFace *face = &g_array_index (out, LrgFxFace, f);

			for (j = 0; j < 3; j++)
			{
				EdgeKey *k = g_new (EdgeKey, 1);
				gint     c;

				memcpy (k->a, g_array_index (face->corners, LrgFxCorner, j).p, sizeof (k->a));
				memcpy (k->b, g_array_index (face->corners, LrgFxCorner, (j + 1) % 3).p, sizeof (k->b));
				c = GPOINTER_TO_INT (g_hash_table_lookup (count, k));
				g_hash_table_replace (count, k, GINT_TO_POINTER (c + 1));
			}
		}
		/* loop edges: the cap walks them in loop order. A two-point loop
		 * (two zero-area faces cut the same way) needs no cap: its two
		 * faces' new edges already pair with each other */
		for (i = 0; i < loops->len && *valid; i++)
		{
			GArray *loop = g_ptr_array_index (loops, i);

			if (loop->len < 3)
				continue;
			for (j = 0; j < loop->len && *valid; j++)
			{
				EdgeKey k;
				gint    c;

				memcpy (k.a, g_array_index (loop, PointKey, j).p, sizeof (k.a));
				memcpy (k.b, g_array_index (loop, PointKey, (j + 1) % loop->len).p, sizeof (k.b));
				c = GPOINTER_TO_INT (g_hash_table_lookup (count, &k));
				if (c < 1)
					*valid = FALSE;
				else
					g_hash_table_replace (count, g_memdup2 (&k, sizeof (k)), GINT_TO_POINTER (c - 1));
			}
		}
		/* what is left must cancel in pairs */
		g_hash_table_iter_init (&it, count);
		while (*valid && g_hash_table_iter_next (&it, &key, &value))
		{
			const EdgeKey *k = key;
			EdgeKey        r;

			if (GPOINTER_TO_INT (value) == 0)
				continue;
			memcpy (r.a, k->b, sizeof (r.a));
			memcpy (r.b, k->a, sizeof (r.b));
			if (GPOINTER_TO_INT (g_hash_table_lookup (count, &r)) != GPOINTER_TO_INT (value))
				*valid = FALSE;
		}
	}
	return total;
}

/* cancel_opposites:
 * Removes pairs of segments that run along the same edge in opposite
 * directions (the edge of a kept on-plane face against the cut). */
static void
cancel_opposites (GArray *segs)
{
	g_autoptr(GHashTable) open = g_hash_table_new_full (edge_hash, edge_equal, NULL,
	                                                     (GDestroyNotify) g_array_unref);
	g_autofree gboolean  *gone = g_new0 (gboolean, MAX (segs->len, 1u));
	guint                 i;
	guint                 w = 0;

	for (i = 0; i < segs->len; i++)
	{
		Segment *sg = &g_array_index (segs, Segment, i);
		EdgeKey  r;
		GArray  *list;

		memcpy (r.a, sg->b, sizeof (r.a));
		memcpy (r.b, sg->a, sizeof (r.b));
		list = g_hash_table_lookup (open, &r);
		if (list != NULL && list->len > 0)
		{
			gone[g_array_index (list, guint, list->len - 1)] = TRUE;
			gone[i] = TRUE;
			g_array_set_size (list, list->len - 1);
			continue;
		}
		list = g_hash_table_lookup (open, sg);
		if (list == NULL)
		{
			list = g_array_new (FALSE, FALSE, sizeof (guint));
			g_hash_table_insert (open, sg, list);
		}
		g_array_append_val (list, i);
	}
	/* the table keys point into @segs: drop it before compacting */
	g_clear_pointer (&open, g_hash_table_unref);
	for (i = 0; i < segs->len; i++)
		if (!gone[i])
			g_array_index (segs, Segment, w++) = g_array_index (segs, Segment, i);
	g_array_set_size (segs, w);
}

gint
lrg_fx_clip (GArray        *faces,
             const gdouble *n,
             gdouble        d,
             gdouble        eps,
             guint32        material,
             gdouble       *cap_area)
{
	g_autoptr(GArray)    result = NULL;
	g_autoptr(GArray)    segs = NULL;
	g_autoptr(GPtrArray) loops = NULL;
	gboolean             any_out = FALSE;
	guint                f;
	guint                i;

	*cap_area = 0.0;

	/* nothing at or beyond the plane: unchanged */
	for (f = 0; f < faces->len && !any_out; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);

		for (i = 0; i < face->corners->len; i++)
		{
			if (dot3 (n, g_array_index (face->corners, LrgFxCorner, i).p) - d >= -eps)
			{
				any_out = TRUE;
				break;
			}
		}
	}
	if (!any_out)
		return 0;

	result = lrg_fx_faces_new ();
	segs = g_array_new (FALSE, FALSE, sizeof (Segment));
	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);
		guint            count = face->corners->len;
		GArray          *out = g_array_new (FALSE, FALSE, sizeof (LrgFxCorner));
		gboolean         have_exit = FALSE;
		gboolean         have_entry = FALSE;
		LrgFxCorner      exit_pt;
		LrgFxCorner      entry_pt;
		gboolean         on_plane = TRUE;

		/* a face lying in the plane and facing out of the kept side is
		 * already the kept solid's boundary: keep it as it is (material,
		 * texture coordinates), and leave its area out of the cap by
		 * adding its edges backwards to the cut (they cancel against the
		 * cut where they coincide, and bound a hole in the cap where they
		 * do not) */
		for (i = 0; i < count && on_plane; i++)
			on_plane = fabs (dot3 (n, g_array_index (face->corners, LrgFxCorner, i).p) - d) <= eps;
		if (on_plane && count >= 3 && dot3 (face->normal, n) > 1.0 - 1.0e-9)
		{
			LrgFxFace nf = *face;

			nf.corners = g_array_copy (face->corners);
			g_array_append_val (result, nf);
			for (i = 0; i < count; i++)
			{
				Segment sg;

				memcpy (sg.a, g_array_index (face->corners, LrgFxCorner, (i + 1) % count).p, sizeof (sg.a));
				memcpy (sg.b, g_array_index (face->corners, LrgFxCorner, i).p, sizeof (sg.b));
				if (!same_point (sg.a, sg.b))
					g_array_append_val (segs, sg);
			}
			g_array_unref (out);
			continue;
		}

		/* Sutherland-Hodgman against the strict half-space */
		for (i = 0; i < count; i++)
		{
			const LrgFxCorner *a = &g_array_index (face->corners, LrgFxCorner, i);
			const LrgFxCorner *b = &g_array_index (face->corners, LrgFxCorner, (i + 1) % count);
			gboolean           ina = dot3 (n, a->p) - d < -eps;
			gboolean           inb = dot3 (n, b->p) - d < -eps;

			if (ina)
				g_array_append_val (out, *a);
			if (ina != inb)
			{
				LrgFxCorner x;

				crossing (a, b, n, d, eps, &x);
				g_array_append_val (out, x);
				if (ina)
				{
					exit_pt = x;
					have_exit = TRUE;
				}
				else
				{
					entry_pt = x;
					have_entry = TRUE;
				}
			}
		}

		/* the face's piece of the cut boundary: the clipped face now has
		 * the edge exit -> entry, so the cap shares it the other way,
		 * entry -> exit. This is topological, so zero-area faces (which
		 * have no meaningful normal) still pair up with their neighbours */
		if (have_exit && have_entry && !same_point (exit_pt.p, entry_pt.p))
		{
			Segment s;

			memcpy (s.a, entry_pt.p, sizeof (s.a));
			memcpy (s.b, exit_pt.p, sizeof (s.b));
			g_array_append_val (segs, s);
		}

		if (out->len >= 3)
		{
			LrgFxFace nf = *face;

			nf.corners = out;
			g_array_append_val (result, nf);
		}
		else
		{
			g_array_unref (out);
		}
	}

	/* close the cut: segments -> loops -> cap triangles */
	loops = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	cancel_opposites (segs);
	if (segs->len > 0)
	{
		gboolean valid;

		if (!chain_loops (segs, n, loops))
			return -1;
		*cap_area = build_caps (loops, n, material, result, &valid);
		if (!valid)
			return -1;
	}


	/* swap the result in */
	g_array_set_size (faces, 0);
	for (f = 0; f < result->len; f++)
	{
		LrgFxFace *face = &g_array_index (result, LrgFxFace, f);

		g_array_append_val (faces, *face);
		face->corners = NULL;
	}
	return 1;
}

gint
lrg_fx_clip_robust (GArray        *faces,
                    const gdouble *n,
                    gdouble        d,
                    gdouble        eps,
                    guint32        material,
                    gdouble       *cap_area)
{
	/* the plane moved by a few odd multiples of eps until the cut closes */
	static const gdouble shift[] = { 0.0, 7.3, -11.9, 23.1, -37.7 };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (shift); i++)
	{
		g_autoptr(GArray) work = lrg_fx_faces_copy (faces);
		gint              r = lrg_fx_clip (work, n, d + shift[i] * eps, eps, material, cap_area);

		if (r < 0)
			continue;
		if (r > 0)
		{
			g_array_set_size (faces, 0);
			g_array_append_vals (faces, work->data, work->len);
			/* the corners moved over to @faces */
			g_array_set_clear_func (work, NULL);
		}
		return r;
	}
	return -1;
}

/* ==========================================================================
 * Components
 * ========================================================================== */

static guint
uf_find (guint *parent,
         guint  x)
{
	while (parent[x] != x)
	{
		parent[x] = parent[parent[x]];
		x = parent[x];
	}
	return x;
}

static void
uf_union (guint *parent,
          guint  a,
          guint  b)
{
	a = uf_find (parent, a);
	b = uf_find (parent, b);
	if (a != b)
		parent[MAX (a, b)] = MIN (a, b);
}

/* faces_winding:
 * The winding number of @p for a closed face set (solid angles of its
 * fan triangles). */
static gdouble
faces_winding (GArray        *faces,
               const gdouble *p)
{
	gdouble total = 0.0;
	guint   f;
	guint   i;

	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);
		gdouble          a[3];

		sub3 (g_array_index (face->corners, LrgFxCorner, 0).p, p, a);
		for (i = 1; i + 1 < face->corners->len; i++)
		{
			gdouble b[3];
			gdouble c[3];
			gdouble bc[3];
			gdouble la;
			gdouble lb;
			gdouble lc;

			sub3 (g_array_index (face->corners, LrgFxCorner, i).p, p, b);
			sub3 (g_array_index (face->corners, LrgFxCorner, i + 1).p, p, c);
			la = sqrt (dot3 (a, a));
			lb = sqrt (dot3 (b, b));
			lc = sqrt (dot3 (c, c));
			cross3 (b, c, bc);
			total += 2.0 * lrg_det_atan2 (dot3 (a, bc),
			                      la * lb * lc + dot3 (a, b) * lc + dot3 (a, c) * lb + dot3 (b, c) * la);
		}
	}
	return total / (4.0 * G_PI);
}

GPtrArray *
lrg_fx_components (GArray *faces)
{
	g_autoptr(GHashTable) edges = g_hash_table_new_full (edge_hash, edge_equal, g_free, NULL);
	g_autofree guint     *parent = g_new (guint, MAX (faces->len, 1u));
	g_autofree gint      *slot = g_new (gint, MAX (faces->len, 1u));
	GPtrArray            *parts = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	guint                 f;
	guint                 i;

	for (f = 0; f < faces->len; f++)
		parent[f] = f;

	/* faces joined through edges they share */
	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);
		guint            n = face->corners->len;

		for (i = 0; i < n; i++)
		{
			const gdouble *a = g_array_index (face->corners, LrgFxCorner, i).p;
			const gdouble *b = g_array_index (face->corners, LrgFxCorner, (i + 1) % n).p;
			EdgeKey       *key = g_new (EdgeKey, 1);
			gpointer       other;

			if (point_less (b, a))
			{
				const gdouble *t = a;

				a = b;
				b = t;
			}
			memcpy (key->a, a, sizeof (key->a));
			memcpy (key->b, b, sizeof (key->b));
			if (g_hash_table_lookup_extended (edges, key, NULL, &other))
			{
				uf_union (parent, f, GPOINTER_TO_UINT (other));
				g_free (key);
			}
			else
			{
				g_hash_table_insert (edges, key, GUINT_TO_POINTER (f));
			}
		}
	}

	/* group in first-face order */
	for (f = 0; f < faces->len; f++)
		slot[f] = -1;
	for (f = 0; f < faces->len; f++)
	{
		guint      root = uf_find (parent, f);
		LrgFxFace  copy = g_array_index (faces, LrgFxFace, f);
		GArray    *part;

		if (slot[root] < 0)
		{
			slot[root] = (gint) parts->len;
			g_ptr_array_add (parts, lrg_fx_faces_new ());
		}
		part = g_ptr_array_index (parts, slot[root]);
		copy.corners = g_array_copy (copy.corners);
		g_array_append_val (part, copy);
	}

	/* a cavity's surface (enclosed empty space) is connected to nothing
	 * and has negative volume: it belongs to the smallest solid piece
	 * around it (by winding number of one of its corners) */
	{
		g_autofree gdouble *vol = g_new (gdouble, MAX (parts->len, 1u));
		guint               c;

		for (c = 0; c < parts->len; c++)
			vol[c] = lrg_fx_volume (g_ptr_array_index (parts, c));
		for (c = 0; c < parts->len; c++)
		{
			GArray        *cavity = g_ptr_array_index (parts, c);
			const gdouble *probe;
			gint           host = -1;
			guint          o;

			if (vol[c] >= 0.0 || cavity->len == 0)
				continue;
			probe = g_array_index (g_array_index (cavity, LrgFxFace, 0).corners, LrgFxCorner, 0).p;
			for (o = 0; o < parts->len; o++)
			{
				if (vol[o] <= 0.0 || (host >= 0 && vol[o] >= vol[host]))
					continue;
				if (faces_winding (g_ptr_array_index (parts, o), probe) > 0.5)
					host = (gint) o;
			}
			if (host < 0)
				continue;
			/* move the cavity's faces into its host */
			{
				GArray *h = g_ptr_array_index (parts, host);

				g_array_append_vals (h, cavity->data, cavity->len);
				g_array_set_clear_func (cavity, NULL);
				g_array_set_size (cavity, 0);
				g_array_set_clear_func (cavity, face_clear);
				vol[host] += vol[c];
				vol[c] = 0.0;
			}
		}
		/* drop the emptied cavity arrays */
		for (c = parts->len; c-- > 0;)
		{
			if (((GArray *) g_ptr_array_index (parts, c))->len == 0)
				g_ptr_array_remove_index (parts, c);
		}
	}

	/* largest volume first; stable for equal ones */
	for (i = 1; i < parts->len; i++)
	{
		guint j = i;

		while (j > 0 && lrg_fx_volume (g_ptr_array_index (parts, j)) >
		                lrg_fx_volume (g_ptr_array_index (parts, j - 1)))
		{
			gpointer t = parts->pdata[j];

			parts->pdata[j] = parts->pdata[j - 1];
			parts->pdata[j - 1] = t;
			j--;
		}
	}
	return parts;
}

/* ==========================================================================
 * Convex decomposition
 * ========================================================================== */

/* distinct_points:
 * The distinct corners of a face set as gdouble triples. */
static GArray *
distinct_points (GArray *faces)
{
	g_autoptr(GHashTable) seen = g_hash_table_new (point_hash, point_equal);
	GArray               *pts = g_array_new (FALSE, FALSE, sizeof (gdouble));
	guint                 f;
	guint                 i;

	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);

		for (i = 0; i < face->corners->len; i++)
		{
			const gdouble *p = g_array_index (face->corners, LrgFxCorner, i).p;

			if (g_hash_table_contains (seen, p))
				continue;
			g_hash_table_add (seen, (gpointer) p);
			g_array_append_vals (pts, p, 3);
		}
	}
	return pts;
}

typedef struct
{
	guint   face;
	gdouble area;
} Violation;

static gint
violation_compare (gconstpointer a,
                   gconstpointer b)
{
	const Violation *x = a;
	const Violation *y = b;

	if (x->area != y->area)
		return x->area > y->area ? -1 : 1;
	return x->face < y->face ? -1 : (x->face > y->face ? 1 : 0);
}

static void
convex_recurse (GArray    *faces,
                gdouble    tolerance,
                gdouble    eps,
                guint      depth,
                guint      max_parts,
                GPtrArray *out)
{
	g_autoptr(GArray) viol = g_array_new (FALSE, FALSE, sizeof (Violation));
	g_autoptr(GArray) pts = distinct_points (faces);
	guint             f;
	guint             i;

	/* faces something sticks out in front of: candidate split planes */
	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);
		gdouble          off = dot3 (face->normal, g_array_index (face->corners, LrgFxCorner, 0).p);
		gdouble          worst = 0.0;

		for (i = 0; i < pts->len; i += 3)
			worst = MAX (worst, dot3 (face->normal, &g_array_index (pts, gdouble, i)) - off);
		if (worst > tolerance)
		{
			Violation v;

			v.face = f;
			v.area = polygon_area (face);
			g_array_append_val (viol, v);
		}
	}

	if (viol->len > 0 && depth < 16 && out->len + 2 <= max_parts)
	{
		g_array_sort (viol, violation_compare);
		for (i = 0; i < viol->len; i++)
		{
			const LrgFxFace  *face = &g_array_index (faces, LrgFxFace, g_array_index (viol, Violation, i).face);
			gdouble           n[3];
			gdouble           off = dot3 (face->normal, g_array_index (face->corners, LrgFxCorner, 0).p);
			g_autoptr(GArray) behind = lrg_fx_faces_copy (faces);
			g_autoptr(GArray) front = lrg_fx_faces_copy (faces);
			gdouble           area;
			guint             s;

			n[0] = -face->normal[0];
			n[1] = -face->normal[1];
			n[2] = -face->normal[2];
			/* both sides must keep something, or the plane does not help */
			if (lrg_fx_clip_robust (behind, face->normal, off, eps, 0, &area) < 0 ||
			    lrg_fx_clip_robust (front, n, -off, eps, 0, &area) < 0 ||
			    behind->len == 0 || front->len == 0)
				continue;
			for (s = 0; s < 2; s++)
			{
				g_autoptr(GPtrArray) comps = lrg_fx_components (s == 0 ? behind : front);
				guint                c;

				for (c = 0; c < comps->len; c++)
				{
					GArray *piece = g_ptr_array_index (comps, c);

					if (lrg_fx_volume (piece) > 0.0)
						convex_recurse (piece, tolerance, eps, depth + 1, max_parts, out);
				}
			}
			return;
		}
	}

	/* convex within the tolerance (or out of budget): one part */
	g_ptr_array_add (out, g_steal_pointer (&pts));
}

GPtrArray *
lrg_fx_convex_parts (GArray  *faces,
                     gdouble  tolerance,
                     guint    max_parts)
{
	GPtrArray *out = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);

	convex_recurse (faces, tolerance, tolerance * 1.0e-3, 0, MAX (max_parts, 1u), out);
	return out;
}

/* ==========================================================================
 * Shared faces
 * ========================================================================== */

/* clip_convex_2d:
 * Clips the counter-clockwise convex polygon @poly (2D points) by the
 * counter-clockwise convex polygon @by. */
static GArray *
clip_convex_2d (GArray *poly,
                GArray *by)
{
	GArray *cur = g_array_copy (poly);
	guint   e;

	for (e = 0; e < by->len / 2 && cur->len >= 6; e++)
	{
		const gdouble *a = &g_array_index (by, gdouble, 2 * e);
		const gdouble *b = &g_array_index (by, gdouble, 2 * ((e + 1) % (by->len / 2)));
		GArray        *next = g_array_new (FALSE, FALSE, sizeof (gdouble));
		guint          count = cur->len / 2;
		guint          i;

		for (i = 0; i < count; i++)
		{
			const gdouble *p = &g_array_index (cur, gdouble, 2 * i);
			const gdouble *q = &g_array_index (cur, gdouble, 2 * ((i + 1) % count));
			gdouble        sp = cross2 (a, b, p);
			gdouble        sq = cross2 (a, b, q);

			if (sp >= 0.0)
				g_array_append_vals (next, p, 2);
			if ((sp >= 0.0) != (sq >= 0.0))
			{
				gdouble t = sp / (sp - sq);
				gdouble x[2] = { p[0] + t * (q[0] - p[0]), p[1] + t * (q[1] - p[1]) };

				g_array_append_vals (next, x, 2);
			}
		}
		g_array_unref (cur);
		cur = next;
	}
	return cur;
}

/* face boxes: the bounds of each face, for cheap rejection */
static gdouble *
face_boxes (GArray *faces)
{
	gdouble *box = g_new (gdouble, 6 * (gsize) MAX (faces->len, 1u));
	guint    f;
	guint    i;
	guint    k;

	for (f = 0; f < faces->len; f++)
	{
		const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);
		gdouble         *bx = box + 6 * f;

		for (k = 0; k < 3; k++)
		{
			bx[k] = G_MAXDOUBLE;
			bx[3 + k] = -G_MAXDOUBLE;
		}
		for (i = 0; i < face->corners->len; i++)
			for (k = 0; k < 3; k++)
			{
				gdouble v = g_array_index (face->corners, LrgFxCorner, i).p[k];

				bx[k] = MIN (bx[k], v);
				bx[3 + k] = MAX (bx[3 + k], v);
			}
	}
	return box;
}

gdouble
lrg_fx_shared_area (GArray        *a,
                    GArray        *b,
                    gdouble        eps,
                    gdouble       *centroid,
                    gdouble       *normal)
{
	g_autofree gdouble *box_a = face_boxes (a);
	g_autofree gdouble *box_b = face_boxes (b);
	gdouble total = 0.0;
	gdouble c[3] = { 0.0, 0.0, 0.0 };
	gdouble nsum[3] = { 0.0, 0.0, 0.0 };
	guint   fa;
	guint   fb;
	guint   i;

	for (fa = 0; fa < a->len; fa++)
	{
		const LrgFxFace *x = &g_array_index (a, LrgFxFace, fa);
		gdouble          dx;
		gdouble          u[3];
		gdouble          v[3];
		g_autoptr(GArray) px = NULL;

		if (!x->interior)
			continue;
		dx = dot3 (x->normal, g_array_index (x->corners, LrgFxCorner, 0).p);
		plane_basis (x->normal, u, v);
		for (fb = 0; fb < b->len; fb++)
		{
			const LrgFxFace  *y = &g_array_index (b, LrgFxFace, fb);
			gdouble           dy;
			g_autoptr(GArray) py = NULL;
			g_autoptr(GArray) inter = NULL;
			gdouble           area = 0.0;
			gdouble           cx = 0.0;
			gdouble           cy = 0.0;
			guint             m;

			/* overlapping boxes, the same plane, facing each other */
			if (!y->interior || dot3 (x->normal, y->normal) > -0.9999)
				continue;
			{
				const gdouble *bx = box_a + 6 * fa;
				const gdouble *by = box_b + 6 * fb;
				guint          k;
				gboolean       apart = FALSE;

				for (k = 0; k < 3 && !apart; k++)
					apart = bx[3 + k] + eps < by[k] || by[3 + k] + eps < bx[k];
				if (apart)
					continue;
			}
			dy = dot3 (y->normal, g_array_index (y->corners, LrgFxCorner, 0).p);
			if (fabs (dx + dy) > eps)
				continue;

			if (px == NULL)
			{
				px = g_array_new (FALSE, FALSE, sizeof (gdouble));
				for (i = 0; i < x->corners->len; i++)
				{
					const gdouble *p = g_array_index (x->corners, LrgFxCorner, i).p;
					gdouble        q[2] = { dot3 (p, u), dot3 (p, v) };

					g_array_append_vals (px, q, 2);
				}
			}
			/* y winds clockwise seen along x's normal: reverse it */
			py = g_array_new (FALSE, FALSE, sizeof (gdouble));
			for (i = y->corners->len; i-- > 0;)
			{
				const gdouble *p = g_array_index (y->corners, LrgFxCorner, i).p;
				gdouble        q[2] = { dot3 (p, u), dot3 (p, v) };

				g_array_append_vals (py, q, 2);
			}
			inter = clip_convex_2d (px, py);
			m = inter->len / 2;
			for (i = 0; m >= 3 && i < m; i++)
			{
				const gdouble *p = &g_array_index (inter, gdouble, 2 * i);
				const gdouble *q = &g_array_index (inter, gdouble, 2 * ((i + 1) % m));
				gdouble        w = p[0] * q[1] - q[0] * p[1];

				area += w;
				cx += (p[0] + q[0]) * w;
				cy += (p[1] + q[1]) * w;
			}
			area *= 0.5;
			if (area <= 0.0)
				continue;
			cx /= 6.0 * area;
			cy /= 6.0 * area;
			/* back to 3D on x's plane */
			for (i = 0; i < 3; i++)
			{
				c[i] += area * (cx * u[i] + cy * v[i] + dx * x->normal[i]);
				nsum[i] += area * x->normal[i];
			}
			total += area;
		}
	}
	if (total > 0.0)
	{
		gdouble len = sqrt (dot3 (nsum, nsum));

		for (i = 0; i < 3; i++)
		{
			centroid[i] = c[i] / total;
			normal[i] = len > 0.0 ? nsum[i] / len : 0.0;
		}
	}
	return total;
}

/* ==========================================================================
 * Winding number
 * ========================================================================== */

gdouble
lrg_fx_winding_number (const gfloat  *positions,
                       const guint32 *indices,
                       guint          n_indices,
                       const gdouble *p)
{
	gdouble total = 0.0;
	guint   t;

	/* solid angles of the triangles (van Oosterom and Strackee) */
	for (t = 0; t + 2 < n_indices; t += 3)
	{
		gdouble a[3];
		gdouble b[3];
		gdouble c[3];
		gdouble bc[3];
		gdouble la;
		gdouble lb;
		gdouble lc;
		gdouble num;
		gdouble den;
		guint   k;

		for (k = 0; k < 3; k++)
		{
			a[k] = (gdouble) positions[3 * indices[t] + k] - p[k];
			b[k] = (gdouble) positions[3 * indices[t + 1] + k] - p[k];
			c[k] = (gdouble) positions[3 * indices[t + 2] + k] - p[k];
		}
		la = sqrt (dot3 (a, a));
		lb = sqrt (dot3 (b, b));
		lc = sqrt (dot3 (c, c));
		cross3 (b, c, bc);
		num = dot3 (a, bc);
		den = la * lb * lc + dot3 (a, b) * lc + dot3 (a, c) * lb + dot3 (b, c) * la;
		total += 2.0 * lrg_det_atan2 (num, den);
	}
	return total / (4.0 * G_PI);
}
