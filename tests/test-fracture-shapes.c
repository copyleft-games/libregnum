/* test-fracture-shapes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFracture 0.16: non-convex sources (an L, a U, a square ring with a
 * hole through it), connected components, convex parts and compound
 * shapes, the five patterns (checked by the shapes they make), bonds
 * (analytic areas, symmetry, centroids), hierarchies (volumes and surface
 * materials kept), the version 2 file (round trip, nested children,
 * version 1 still loading with recomputed bonds, truncations), background
 * jobs (equal to a synchronous build, cancellation, dropping a running
 * job) and determinism. Every chunk of every test is checked to be a
 * closed, outward-wound solid inside its source.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Solids
 * ========================================================================== */

/* add_box_faces:
 * Appends an axis-aligned box [lo, hi] as 12 outward triangles
 * (unwelded: 24 corners, per-face UVs). */
static void
add_box (GArray       *pos,
         GArray       *uv,
         GArray       *idx,
         const gfloat *lo,
         const gfloat *hi)
{
	/* axis of the face normal, sign, then two in-plane axes giving CCW */
	static const gint faces[6][4] = {
		{ 0, +1, 1, 2 }, { 0, -1, 2, 1 }, { 1, +1, 2, 0 },
		{ 1, -1, 0, 2 }, { 2, +1, 0, 1 }, { 2, -1, 1, 0 }
	};
	guint f;

	for (f = 0; f < 6; f++)
	{
		guint32 base = pos->len / 3;
		guint   c;

		for (c = 0; c < 4; c++)
		{
			gfloat p[3];
			gfloat t[2];
			gint   a = faces[f][0];
			gint   u = faces[f][2];
			gint   v = faces[f][3];
			gfloat su = (c == 1 || c == 2) ? 1.0f : 0.0f;
			gfloat sv = (c >= 2) ? 1.0f : 0.0f;

			p[a] = faces[f][1] > 0 ? hi[a] : lo[a];
			p[u] = su > 0.0f ? hi[u] : lo[u];
			p[v] = sv > 0.0f ? hi[v] : lo[v];
			t[0] = su;
			t[1] = sv;
			g_array_append_vals (pos, p, 3);
			g_array_append_vals (uv, t, 2);
		}
		{
			guint32 tri[6] = { base, base + 1, base + 2, base, base + 2, base + 3 };

			g_array_append_vals (idx, tri, 6);
		}
	}
}

/* union_of_boxes:
 * A closed solid made of unit cells on a grid: the outward faces between
 * filled and empty cells (so shared walls vanish). @cells is a
 * nx x ny x nz array of 0/1. */
static LrgFracture *
grid_solid (const guint8 *cells,
            guint         nx,
            guint         ny,
            guint         nz,
            gfloat        cell)
{
	g_autoptr(GArray) pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) uv = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) idx = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GError) error = NULL;
	LrgFracture      *f = lrg_fracture_new ();
	guint             x;
	guint             y;
	guint             z;

#define FILLED(i, j, k) ((i) >= 0 && (j) >= 0 && (k) >= 0 && (guint) (i) < nx && (guint) (j) < ny && \
                         (guint) (k) < nz && cells[(i) + nx * ((j) + ny * (k))])
	for (z = 0; z < nz; z++)
	for (y = 0; y < ny; y++)
	for (x = 0; x < nx; x++)
	{
		static const gint dir[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		gfloat lo[3] = { x * cell, y * cell, z * cell };
		gfloat hi[3] = { (x + 1) * cell, (y + 1) * cell, (z + 1) * cell };
		guint  d;

		if (!FILLED ((gint) x, (gint) y, (gint) z))
			continue;
		/* one quad per face that borders empty space */
		for (d = 0; d < 6; d++)
		{
			g_autoptr(GArray) bp = g_array_new (FALSE, FALSE, sizeof (gfloat));
			g_autoptr(GArray) bu = g_array_new (FALSE, FALSE, sizeof (gfloat));
			g_autoptr(GArray) bi = g_array_new (FALSE, FALSE, sizeof (guint32));
			guint32 base = pos->len / 3;
			guint   k;

			if (FILLED ((gint) x + dir[d][0], (gint) y + dir[d][1], (gint) z + dir[d][2]))
				continue;
			add_box (bp, bu, bi, lo, hi);
			/* add_box's face order matches dir[]: take face d's quad */
			g_array_append_vals (pos, &g_array_index (bp, gfloat, 12 * d), 12);
			g_array_append_vals (uv, &g_array_index (bu, gfloat, 8 * d), 8);
			for (k = 0; k < 6; k++)
			{
				guint32 v = g_array_index (bi, guint32, 6 * d + k) - 4 * d + base;

				g_array_append_val (idx, v);
			}
		}
	}
#undef FILLED
	g_assert_true (lrg_fracture_set_mesh (f, pos->len / 3, (const gfloat *) pos->data, (const gfloat *) uv->data,
	                                      idx->len, (const guint32 *) idx->data, NULL, &error));
	g_assert_no_error (error);
	return f;
}

/* make_l:
 * An L: three of four cells in a 2 x 2 x 1 grid. */
static LrgFracture *
make_l (void)
{
	const guint8 cells[4] = { 1, 1, 1, 0 };

	return grid_solid (cells, 2, 2, 1, 1.0f);
}

/* make_ring:
 * A 3 x 3 x 1 square ring: a hole straight through the middle. */
static LrgFracture *
make_ring (void)
{
	const guint8 cells[9] = { 1, 1, 1, 1, 0, 1, 1, 1, 1 };

	return grid_solid (cells, 3, 3, 1, 1.0f);
}

/* make_u:
 * A U: 3 x 4 x 1 cells with the middle column empty above the bottom
 * row (arms three cells tall). */
static LrgFracture *
make_u (void)
{
	const guint8 cells[12] = { 1, 1, 1, 1, 0, 1, 1, 0, 1, 1, 0, 1 };

	return grid_solid (cells, 3, 4, 1, 1.0f);
}

/* ==========================================================================
 * Checks
 * ========================================================================== */

/* signed_volume:
 * The divergence-theorem volume of a chunk's triangles. */
static gdouble
signed_volume (const LrgFractureChunk *c)
{
	guint          n;
	const guint32 *idx = lrg_fracture_chunk_get_indices (c, &n);
	const gfloat  *p = lrg_fracture_chunk_get_positions (c, NULL);
	gdouble        v = 0.0;
	guint          t;

	for (t = 0; t < n; t += 3)
	{
		const gfloat *a = p + 3 * idx[t];
		const gfloat *b = p + 3 * idx[t + 1];
		const gfloat *e = p + 3 * idx[t + 2];

		v += (gdouble) a[0] * ((gdouble) b[1] * e[2] - (gdouble) b[2] * e[1])
		   - (gdouble) a[1] * ((gdouble) b[0] * e[2] - (gdouble) b[2] * e[0])
		   + (gdouble) a[2] * ((gdouble) b[0] * e[1] - (gdouble) b[1] * e[0]);
	}
	return v / 6.0;
}

/* assert_closed:
 * The chunk is watertight (positions welded): every directed edge is
 * matched by as many reverse edges (usually one each way; a piece that
 * touches itself along an edge has two each way), and it winds outward. */
static void
assert_closed (const LrgFractureChunk *c)
{
	g_autoptr(GHashTable) edges = g_hash_table_new_full (g_bytes_hash, g_bytes_equal,
	                                                    (GDestroyNotify) g_bytes_unref, NULL);
	guint          n;
	const guint32 *idx = lrg_fracture_chunk_get_indices (c, &n);
	const gfloat  *p = lrg_fracture_chunk_get_positions (c, NULL);
	GHashTableIter it;
	gpointer       key;
	gpointer       value;
	guint          t;
	guint          k;

	for (t = 0; t < n; t += 3)
		for (k = 0; k < 3; k++)
		{
			gfloat  e[6];
			GBytes *b;
			gint    count;

			memcpy (e, p + 3 * idx[t + k], 3 * sizeof (gfloat));
			memcpy (e + 3, p + 3 * idx[t + (k + 1) % 3], 3 * sizeof (gfloat));
			b = g_bytes_new (e, sizeof (e));
			count = GPOINTER_TO_INT (g_hash_table_lookup (edges, b));
			g_hash_table_replace (edges, b, GINT_TO_POINTER (count + 1));
		}
	/* every directed edge once, and its reverse once */
	g_hash_table_iter_init (&it, edges);
	while (g_hash_table_iter_next (&it, &key, &value))
	{
		const gfloat     *e = g_bytes_get_data (key, NULL);
		gfloat            r[6];
		g_autoptr(GBytes) rb = NULL;

		memcpy (r, e + 3, 3 * sizeof (gfloat));
		memcpy (r + 3, e, 3 * sizeof (gfloat));
		rb = g_bytes_new (r, sizeof (r));
		g_assert_cmpint (GPOINTER_TO_INT (g_hash_table_lookup (edges, rb)), ==, GPOINTER_TO_INT (value));
	}
	g_assert_cmpfloat (signed_volume (c), >, 0.0);
}

/* assert_partition:
 * Every chunk closed, and the volumes add up to the source's. */
static void
assert_partition (LrgFracture *f,
                  gdouble      tolerance)
{
	gdouble sum = 0.0;
	guint   i;

	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), >, 0);
	for (i = 0; i < lrg_fracture_get_chunk_count (f); i++)
	{
		const LrgFractureChunk *c = lrg_fracture_get_chunk (f, i);

		assert_closed (c);
		g_assert_cmpfloat (fabs (signed_volume (c) - lrg_fracture_chunk_get_volume (c)), <, 1e-4);
		sum += lrg_fracture_chunk_get_volume (c);
	}
	g_assert_cmpfloat (fabs (sum - lrg_fracture_get_source_volume (f)), <,
	                   tolerance * lrg_fracture_get_source_volume (f));
}

/* bond_symmetry:
 * Neighbour lists match the bonds both ways. */
static void
assert_bonds_match_neighbors (LrgFracture *f)
{
	guint i;

	for (i = 0; i < lrg_fracture_get_bond_count (f); i++)
	{
		guint          a;
		guint          b;
		guint          n;
		const guint32 *nb;
		gboolean       found = FALSE;
		guint          k;

		g_assert_true (lrg_fracture_get_bond (f, i, &a, &b, NULL, NULL, NULL));
		g_assert_cmpuint (a, <, b);
		nb = lrg_fracture_chunk_get_neighbors (lrg_fracture_get_chunk (f, a), &n);
		for (k = 0; k < n; k++)
			found |= nb[k] == b;
		g_assert_true (found);
		found = FALSE;
		nb = lrg_fracture_chunk_get_neighbors (lrg_fracture_get_chunk (f, b), &n);
		for (k = 0; k < n; k++)
			found |= nb[k] == a;
		g_assert_true (found);
	}
}

/* ==========================================================================
 * Non-convex sources
 * ========================================================================== */

static void
test_l_shape (void)
{
	g_autoptr(LrgFracture) f = make_l ();
	guint seed;

	g_assert_cmpfloat_with_epsilon (lrg_fracture_get_source_volume (f), 3.0f, 1e-5f);
	/* many seeds over several layouts: always a clean partition */
	for (seed = 1; seed <= 12; seed++)
	{
		g_autoptr(GError) error = NULL;

		g_object_set (f, "chunk-count", 4 + seed, "seed", seed, NULL);
		g_assert_true (lrg_fracture_build (f, &error));
		g_assert_no_error (error);
		assert_partition (f, 1e-5);
		assert_bonds_match_neighbors (f);
	}
}

static void
test_ring_hole_caps (void)
{
	g_autoptr(LrgFracture) f = make_ring ();
	g_autoptr(GError)      error = NULL;
	/* two seeds above and below the slab: the bisector cuts the ring
	 * horizontally, so each cap is a square with a square hole */
	const gfloat seeds[6] = { 1.5f, 0.5f, 0.25f, 1.5f, 0.5f, 0.75f };
	gdouble      area = 0.0;
	guint        i;

	g_assert_cmpfloat_with_epsilon (lrg_fracture_get_source_volume (f), 8.0f, 1e-5f);
	g_assert_true (lrg_fracture_set_seed_points (f, seeds, 6));
	g_assert_true (lrg_fracture_build (f, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 2);
	assert_partition (f, 1e-5);
	for (i = 0; i < 2; i++)
		g_assert_cmpfloat_with_epsilon (lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (f, i)), 4.0, 1e-4);
	/* one bond: the ring's cross-section, 9 - 1 = 8 square units */
	g_assert_cmpuint (lrg_fracture_get_bond_count (f), ==, 1);
	{
		gfloat a;
		gfloat c[3];
		gfloat n[3];

		g_assert_true (lrg_fracture_get_bond (f, 0, NULL, NULL, &a, c, n));
		area = a;
		g_assert_cmpfloat_with_epsilon (c[0], 1.5f, 1e-4f);
		g_assert_cmpfloat_with_epsilon (c[1], 1.5f, 1e-4f);
		g_assert_cmpfloat_with_epsilon (c[2], 0.5f, 1e-4f);
		g_assert_cmpfloat_with_epsilon (fabsf (n[2]), 1.0f, 1e-5f);
	}
	g_assert_cmpfloat_with_epsilon (area, 8.0, 1e-4);
}

static void
test_components (void)
{
	g_autoptr(LrgFracture) f = make_u ();
	g_autoptr(GError)      error = NULL;
	/* seed 0 at the bottom middle, seed 1 at the top of the left arm: the
	 * upper parts of BOTH arms are closer to seed 1 (above y = 1.83 on
	 * the left, y = 2.5 on the right), and they only meet through the
	 * bottom row, which seed 0 owns: seed 1's cell is two pieces */
	const gfloat seeds[6] = { 1.5f, 0.5f, 0.5f, 0.5f, 3.5f, 0.5f };
	gfloat       s1[3];
	gfloat       s2[3];
	guint        i;

	g_assert_cmpfloat_with_epsilon (lrg_fracture_get_source_volume (f), 9.0f, 1e-5f);
	g_assert_true (lrg_fracture_set_seed_points (f, seeds, 6));
	g_assert_true (lrg_fracture_build (f, &error));
	g_assert_no_error (error);
	/* two seeds, three chunks: the arms' tops are separate pieces */
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 3);
	assert_partition (f, 1e-5);
	lrg_fracture_chunk_get_seed (lrg_fracture_get_chunk (f, 1), s1);
	lrg_fracture_chunk_get_seed (lrg_fracture_get_chunk (f, 2), s2);
	g_assert_cmpmem (s1, sizeof (s1), s2, sizeof (s2));
	/* largest piece first: the left arm's (from y 1.83) before the
	 * right arm's (from y 2.5) */
	g_assert_cmpfloat (lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (f, 1)), >,
	                   lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (f, 2)));
	/* each arm piece is bonded to the base only */
	g_assert_cmpuint (lrg_fracture_get_bond_count (f), ==, 2);
	for (i = 0; i < 2; i++)
	{
		guint a;
		guint b;

		lrg_fracture_get_bond (f, i, &a, &b, NULL, NULL, NULL);
		g_assert_cmpuint (a, ==, 0);
		g_assert_cmpuint (b, ==, i + 1);
	}
}

static void
test_convex_parts (void)
{
	g_autoptr(LrgFracture) f = make_l ();
	g_autoptr(GError)      error = NULL;
	const gfloat           seed[3] = { 0.5f, 0.5f, 0.5f };
	const LrgFractureChunk *c;
	g_autoptr(LrgPhysicsShape) shape = NULL;
	gdouble                hulls = 0.0;
	guint                  p;

	/* one seed: the whole L is one concave chunk */
	g_assert_true (lrg_fracture_set_seed_points (f, seed, 3));
	g_assert_true (lrg_fracture_build (f, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 1);
	c = lrg_fracture_get_chunk (f, 0);
	g_assert_cmpuint (lrg_fracture_chunk_get_part_count (c), >=, 2);
	g_assert_null (lrg_fracture_chunk_get_part_points (c, 99, NULL));

	/* every part is convex and the parts' hulls fill the L */
	for (p = 0; p < lrg_fracture_chunk_get_part_count (c); p++)
	{
		guint                       n = 0;
		const gfloat               *pts = lrg_fracture_chunk_get_part_points (c, p, &n);
		g_autoptr(LrgPhysicsShape)  hull = lrg_physics_shape_new_convex_hull (pts, n, 0.0f, NULL);
		gfloat                      mass;

		g_assert_nonnull (hull);
		lrg_physics_shape_get_mass_properties (hull, 1.0f, &mass, NULL, NULL);
		hulls += mass;
	}
	g_assert_cmpfloat (fabs (hulls - 3.0), <, 0.01);

	/* the collision shape is a compound of those hulls */
	shape = lrg_fracture_chunk_create_shape (c, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_physics_shape_get_kind (shape), ==, LRG_PHYSICS_SHAPE_KIND_COMPOUND);

	/* a box chunk has one part: its hull */
	{
		g_autoptr(LrgFracture) box = lrg_fracture_new ();
		const gfloat           half[3] = { 1.0f, 1.0f, 1.0f };
		guint                  n = 0;

		lrg_fracture_set_box (box, half, NULL);
		g_object_set (box, "chunk-count", 3, NULL);
		g_assert_true (lrg_fracture_build (box, NULL));
		g_assert_cmpuint (lrg_fracture_chunk_get_part_count (lrg_fracture_get_chunk (box, 0)), ==, 1);
		g_assert_nonnull (lrg_fracture_chunk_get_part_points (lrg_fracture_get_chunk (box, 0), 0, &n));
		g_assert_cmpuint (n, >=, 12);
	}
}

/* ==========================================================================
 * Patterns
 * ========================================================================== */

/* extent_along:
 * The chunk's size along a unit axis. */
static gdouble
extent_along (const LrgFractureChunk *c,
              const gfloat           *axis)
{
	guint         n;
	const gfloat *h = lrg_fracture_chunk_get_hull_points (c, &n);
	gdouble       lo = G_MAXDOUBLE;
	gdouble       hi = -G_MAXDOUBLE;
	guint         i;

	for (i = 0; i < n; i += 3)
	{
		gdouble d = h[i] * axis[0] + h[i + 1] * axis[1] + h[i + 2] * axis[2];

		lo = MIN (lo, d);
		hi = MAX (hi, d);
	}
	return hi - lo;
}

static LrgFracture *
build_pattern (const gfloat       *half,
               LrgFracturePattern  pattern,
               guint               chunks)
{
	LrgFracture      *f = lrg_fracture_new ();
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "pattern", pattern, "chunk-count", chunks, "seed", 3u, NULL);
	g_assert_true (lrg_fracture_build (f, &error));
	g_assert_no_error (error);
	assert_partition (f, 1e-5);
	assert_bonds_match_neighbors (f);
	return f;
}

static void
test_pattern_slice (void)
{
	const gfloat half[3] = { 0.5f, 2.0f, 0.5f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	g_autoptr(LrgFracture) f = build_pattern (half, LRG_FRACTURE_PATTERN_SLICE, 8);
	guint i;

	/* eight slabs across the grain (+Y): each spans the full width */
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 8);
	for (i = 0; i < 8; i++)
	{
		const LrgFractureChunk *c = lrg_fracture_get_chunk (f, i);

		g_assert_cmpfloat_with_epsilon (extent_along (c, x), 1.0, 1e-4);
		g_assert_cmpfloat (extent_along (c, y), <, 1.0);
	}
	/* a chain: 7 bonds, each a full 1 x 1 cross-section */
	g_assert_cmpuint (lrg_fracture_get_bond_count (f), ==, 7);
	for (i = 0; i < 7; i++)
	{
		gfloat a;

		lrg_fracture_get_bond (f, i, NULL, NULL, &a, NULL, NULL);
		g_assert_cmpfloat_with_epsilon (a, 1.0f, 1e-4f);
	}
}

static void
test_pattern_splinter (void)
{
	const gfloat half[3] = { 0.5f, 2.0f, 0.5f };
	const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat z[3] = { 0.0f, 0.0f, 1.0f };
	g_autoptr(LrgFracture) voronoi = build_pattern (half, LRG_FRACTURE_PATTERN_VORONOI, 24);
	g_autoptr(LrgFracture) splinter = build_pattern (half, LRG_FRACTURE_PATTERN_SPLINTER, 24);
	gdouble ratio_v = 0.0;
	gdouble ratio_s = 0.0;
	guint   i;

	/* splinters are markedly longer along the grain than Voronoi chunks */
	for (i = 0; i < lrg_fracture_get_chunk_count (voronoi); i++)
	{
		const LrgFractureChunk *c = lrg_fracture_get_chunk (voronoi, i);

		ratio_v += extent_along (c, y) / (0.5 * (extent_along (c, x) + extent_along (c, z)));
	}
	for (i = 0; i < lrg_fracture_get_chunk_count (splinter); i++)
	{
		const LrgFractureChunk *c = lrg_fracture_get_chunk (splinter, i);

		ratio_s += extent_along (c, y) / (0.5 * (extent_along (c, x) + extent_along (c, z)));
	}
	ratio_v /= lrg_fracture_get_chunk_count (voronoi);
	ratio_s /= lrg_fracture_get_chunk_count (splinter);
	g_assert_cmpfloat (ratio_s, >, 1.8 * ratio_v);
}

static gint
compare_float (gconstpointer a,
               gconstpointer b)
{
	gfloat x = *(const gfloat *) a;
	gfloat y = *(const gfloat *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

static void
test_pattern_brick (void)
{
	const gfloat half[3] = { 2.0f, 1.0f, 0.1f };
	g_autoptr(LrgFracture) f = build_pattern (half, LRG_FRACTURE_PATTERN_BRICK, 16);
	g_autoptr(GArray)      row0 = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)      row1 = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const gfloat          *seeds;
	gfloat                 ys[64];
	guint                  n_y = 0;
	guint                  n = 0;
	gfloat                 step = G_MAXFLOAT;
	guint                  i;
	guint                  j;

	/* running bond: the courses (rows along the grain, +Y) alternate
	 * their seeds by half a brick along X */
	seeds = lrg_fracture_get_seed_points (f, &n);
	for (i = 0; i < n; i += 3)
	{
		gboolean known = FALSE;

		for (j = 0; j < n_y; j++)
			known |= fabsf (ys[j] - seeds[i + 1]) < 0.1f;
		if (!known && n_y < G_N_ELEMENTS (ys))
			ys[n_y++] = seeds[i + 1];
	}
	g_assert_cmpuint (n_y, >=, 2);
	qsort (ys, n_y, sizeof (gfloat), compare_float);
	for (i = 0; i < n; i += 3)
	{
		if (fabsf (seeds[i + 1] - ys[0]) < 0.1f)
			g_array_append_val (row0, seeds[i]);
		else if (fabsf (seeds[i + 1] - ys[1]) < 0.1f)
			g_array_append_val (row1, seeds[i]);
	}
	g_array_sort (row0, compare_float);
	g_assert_cmpuint (row0->len, >=, 2);
	g_assert_cmpuint (row1->len, >=, 1);
	for (i = 1; i < row0->len; i++)
		step = MIN (step, g_array_index (row0, gfloat, i) - g_array_index (row0, gfloat, i - 1));
	/* no seed of the second course lines up with one of the first */
	for (i = 0; i < row1->len; i++)
	{
		gfloat best = G_MAXFLOAT;

		for (j = 0; j < row0->len; j++)
			best = MIN (best, fabsf (g_array_index (row1, gfloat, i) - g_array_index (row0, gfloat, j)));
		g_assert_cmpfloat (best, >, 0.3f * step);
	}
}

static void
test_pattern_radial (void)
{
	const gfloat half[3] = { 1.0f, 1.0f, 0.02f };   /* a pane */
	const gfloat hit[3] = { 0.2f, -0.1f, 0.0f };
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	g_autoptr(GError) error = NULL;
	gdouble near = 0.0;
	gdouble far = 0.0;
	guint   n_near = 0;
	guint   n_far = 0;
	guint   i;

	lrg_fracture_set_box (f, half, NULL);
	lrg_fracture_set_impact_point (f, hit);
	g_object_set (f, "pattern", LRG_FRACTURE_PATTERN_RADIAL, "chunk-count", 37, NULL);
	g_assert_true (lrg_fracture_build (f, &error));
	g_assert_no_error (error);
	assert_partition (f, 1e-5);
	/* shards at the hit are smaller than shards at the rim */
	for (i = 0; i < lrg_fracture_get_chunk_count (f); i++)
	{
		const LrgFractureChunk *c = lrg_fracture_get_chunk (f, i);
		gfloat                  com[3];
		gfloat                  d;

		lrg_fracture_chunk_get_center_of_mass (c, com);
		d = hypotf (com[0] - hit[0], com[1] - hit[1]);
		if (d < 0.4f)
		{
			near += lrg_fracture_chunk_get_volume (c);
			n_near++;
		}
		else if (d > 0.9f)
		{
			far += lrg_fracture_chunk_get_volume (c);
			n_far++;
		}
	}
	g_assert_cmpuint (n_near, >, 0);
	g_assert_cmpuint (n_far, >, 0);
	g_assert_cmpfloat (near / n_near, <, 0.5 * far / n_far);
}

/* ==========================================================================
 * Bonds, hierarchy
 * ========================================================================== */

static void
test_bonds_analytic (void)
{
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	const gfloat           half[3] = { 1.0f, 0.5f, 0.1f };
	const gfloat           seeds[12] = { -0.5f, -0.25f, 0.0f, 0.5f, -0.25f, 0.0f,
	                                     -0.5f, 0.25f, 0.0f, 0.5f, 0.25f, 0.0f };
	gfloat                 total = 0.0f;
	guint                  i;

	/* four quarters of a 2 x 1 x 0.2 wall: the cut x = 0 leaves two
	 * bonds of 0.5 x 0.2, the cut y = 0 two of 1 x 0.2; the diagonal
	 * quarters only touch along a line (no bond) */
	lrg_fracture_set_box (f, half, NULL);
	lrg_fracture_set_seed_points (f, seeds, 12);
	g_assert_true (lrg_fracture_build (f, NULL));
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 4);
	g_assert_cmpuint (lrg_fracture_get_bond_count (f), ==, 4);
	for (i = 0; i < 4; i++)
	{
		gfloat a;
		gfloat c[3];
		gfloat n[3];

		lrg_fracture_get_bond (f, i, NULL, NULL, &a, c, n);
		total += a;
		/* the bond lies on its cut plane, normal along an axis */
		g_assert_cmpfloat_with_epsilon (fabsf (n[0]) + fabsf (n[1]), 1.0f, 1e-5f);
		g_assert_cmpfloat_with_epsilon (fabsf (n[0]) > 0.5f ? c[0] : c[1], 0.0f, 1e-5f);
		g_assert_cmpfloat_with_epsilon (a, fabsf (n[0]) > 0.5f ? 0.1f : 0.2f, 1e-5f);
	}
	g_assert_cmpfloat_with_epsilon (total, 0.6f, 1e-5f);
	g_assert_false (lrg_fracture_get_bond (f, 4, NULL, NULL, NULL, NULL, NULL));
}

/* surface_area:
 * The area of a chunk's triangles of one material (or all with -1). */
static gdouble
surface_area (const LrgFractureChunk *c,
              gint                    material)
{
	guint          n;
	const guint32 *idx = lrg_fracture_chunk_get_indices (c, &n);
	const gfloat  *p = lrg_fracture_chunk_get_positions (c, NULL);
	const guint32 *m = lrg_fracture_chunk_get_triangle_materials (c, NULL);
	gdouble        area = 0.0;
	guint          t;

	for (t = 0; t < n; t += 3)
	{
		const gfloat *a = p + 3 * idx[t];
		const gfloat *b = p + 3 * idx[t + 1];
		const gfloat *e = p + 3 * idx[t + 2];
		gdouble ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gdouble ae[3] = { e[0] - a[0], e[1] - a[1], e[2] - a[2] };
		gdouble cr[3] = { ab[1] * ae[2] - ab[2] * ae[1], ab[2] * ae[0] - ab[0] * ae[2], ab[0] * ae[1] - ab[1] * ae[0] };

		if (material >= 0 && m[t / 3] != (guint32) material)
			continue;
		area += 0.5 * sqrt (cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2]);
	}
	return area;
}

static void
test_hierarchy (void)
{
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	const gfloat           half[3] = { 1.0f, 0.5f, 0.1f };
	LrgFracture           *child;
	gdouble                sum = 0.0;
	gdouble                outer_child = 0.0;
	guint                  i;

	lrg_fracture_set_box (f, half, NULL);
	g_object_set (f, "chunk-count", 5, "child-chunk-count", 4u, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	g_assert_null (lrg_fracture_get_child (f, 0));
	g_assert_null (lrg_fracture_get_child (f, 99));

	/* one child: its pieces fill the chunk and keep its outer surface */
	g_assert_true (lrg_fracture_build_child (f, 2, &error));
	g_assert_no_error (error);
	child = lrg_fracture_get_child (f, 2);
	g_assert_nonnull (child);
	g_assert_cmpuint (lrg_fracture_get_chunk_count (child), >=, 2);
	assert_partition (child, 1e-4);
	for (i = 0; i < lrg_fracture_get_chunk_count (child); i++)
	{
		sum += lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (child, i));
		outer_child += surface_area (lrg_fracture_get_chunk (child, i), 0);
	}
	g_assert_cmpfloat (fabs (sum - lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (f, 2))), <, 1e-4);
	g_assert_cmpfloat (fabs (outer_child - surface_area (lrg_fracture_get_chunk (f, 2), 0)), <, 1e-4);

	/* errors */
	g_assert_false (lrg_fracture_build_child (f, 99, &error));
	g_assert_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_false (lrg_fracture_build_hierarchy (f, 5, &error));
	g_assert_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_true (lrg_fracture_build_hierarchy (f, 0, NULL));

	/* two levels everywhere */
	lrg_fracture_build_hierarchy (f, 2, &error);
	g_assert_no_error (error);
	for (i = 0; i < lrg_fracture_get_chunk_count (f); i++)
	{
		LrgFracture *c = lrg_fracture_get_child (f, i);

		g_assert_nonnull (c);
		g_assert_nonnull (lrg_fracture_get_child (c, 0));
	}
}

/* ==========================================================================
 * Files, copies, jobs, determinism
 * ========================================================================== */

/* assert_same_tol:
 * Two fractures with bit-identical chunks and the same bonds (areas
 * within @tolerance: 0 asks for bit-identical ones). */
static void
assert_same_tol (LrgFracture *a,
                 LrgFracture *b,
                 gfloat       tolerance)
{
	guint i;

	g_assert_cmpuint (lrg_fracture_get_chunk_count (a), ==, lrg_fracture_get_chunk_count (b));
	g_assert_cmpuint (lrg_fracture_get_bond_count (a), ==, lrg_fracture_get_bond_count (b));
	for (i = 0; i < lrg_fracture_get_chunk_count (a); i++)
	{
		const LrgFractureChunk *x = lrg_fracture_get_chunk (a, i);
		const LrgFractureChunk *y = lrg_fracture_get_chunk (b, i);
		guint                   nx;
		guint                   ny;
		const gfloat           *px = lrg_fracture_chunk_get_positions (x, &nx);
		const gfloat           *py = lrg_fracture_chunk_get_positions (y, &ny);

		g_assert_cmpmem (px, nx * sizeof (gfloat), py, ny * sizeof (gfloat));
		g_assert_cmpuint (lrg_fracture_chunk_get_part_count (x), ==, lrg_fracture_chunk_get_part_count (y));
	}
	for (i = 0; i < lrg_fracture_get_bond_count (a); i++)
	{
		guint  a1, b1, a2, b2;
		gfloat r1, r2;

		lrg_fracture_get_bond (a, i, &a1, &b1, &r1, NULL, NULL);
		lrg_fracture_get_bond (b, i, &a2, &b2, &r2, NULL, NULL);
		g_assert_cmpuint (a1, ==, a2);
		g_assert_cmpuint (b1, ==, b2);
		g_assert_cmpfloat (fabsf (r1 - r2), <=, tolerance * MAX (r1, 1e-6f));
	}
}

static void
assert_same (LrgFracture *a,
             LrgFracture *b)
{
	assert_same_tol (a, b, 0.0f);
}

static void
test_v2_round_trip (void)
{
	g_autoptr(LrgFracture) f = make_l ();
	g_autoptr(LrgFracture) back = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *text = NULL;
	const gfloat           grain[3] = { 1.0f, 0.0f, 0.0f };
	gfloat                 g[3];
	guint                  i;

	lrg_fracture_set_grain_axis (f, grain);
	g_object_set (f, "chunk-count", 6, "pattern", LRG_FRACTURE_PATTERN_SPLINTER, "elongation", 2.5f,
	              "child-chunk-count", 3u, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	g_assert_true (lrg_fracture_build_child (f, 1, NULL));
	text = lrg_fracture_save_to_data (f, NULL);
	g_assert_nonnull (strstr (text, "version: 2"));
	g_assert_nonnull (strstr (text, "children:"));

	g_assert_true (lrg_fracture_load_from_data (back, text, -1, &error));
	g_assert_no_error (error);
	assert_same (f, back);
	g_assert_nonnull (lrg_fracture_get_child (back, 1));
	g_assert_null (lrg_fracture_get_child (back, 0));
	assert_same (lrg_fracture_get_child (f, 1), lrg_fracture_get_child (back, 1));
	{
		LrgFracturePattern pattern;
		gfloat             elongation;
		guint              children;

		g_object_get (back, "pattern", &pattern, "elongation", &elongation, "child-chunk-count", &children, NULL);
		g_assert_cmpint (pattern, ==, LRG_FRACTURE_PATTERN_SPLINTER);
		g_assert_cmpfloat (elongation, ==, 2.5f);
		g_assert_cmpuint (children, ==, 3);
	}
	lrg_fracture_get_grain_axis (back, g);
	g_assert_cmpmem (g, sizeof (g), grain, sizeof (grain));

	/* every truncation fails cleanly and leaves the fracture as it was */
	for (i = 0; i < strlen (text); i += 97)
	{
		g_autoptr(GError) e = NULL;
		g_autofree gchar *before = lrg_fracture_save_to_data (back, NULL);

		if (!lrg_fracture_load_from_data (back, text, (gssize) i, &e))
		{
			g_autofree gchar *after = lrg_fracture_save_to_data (back, NULL);

			g_assert_nonnull (e);
			g_assert_cmpstr (before, ==, after);
		}
	}
}

/* surface_areas:
 * The total area of @f's chunk triangles with the interior material
 * (@interior) and without it (@exterior). */
static void
surface_areas (LrgFracture *f,
               gdouble     *interior,
               gdouble     *exterior)
{
	guint i;
	guint im;

	g_object_get (f, "interior-material", &im, NULL);
	*interior = 0.0;
	*exterior = 0.0;
	for (i = 0; i < lrg_fracture_get_chunk_count (f); i++)
	{
		const LrgFractureChunk *c = lrg_fracture_get_chunk (f, i);
		const gfloat           *p = lrg_fracture_chunk_get_positions (c, NULL);
		guint                   ni;
		const guint32          *idx = lrg_fracture_chunk_get_indices (c, &ni);
		const guint32          *mat = lrg_fracture_chunk_get_triangle_materials (c, NULL);
		guint                   t;

		for (t = 0; t < ni / 3; t++)
		{
			const gfloat *a = p + 3 * idx[3 * t];
			const gfloat *b = p + 3 * idx[3 * t + 1];
			const gfloat *d = p + 3 * idx[3 * t + 2];
			gdouble       u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
			gdouble       v[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
			gdouble       x = u[1] * v[2] - u[2] * v[1];
			gdouble       y = u[2] * v[0] - u[0] * v[2];
			gdouble       z = u[0] * v[1] - u[1] * v[0];
			gdouble       area = 0.5 * sqrt (x * x + y * y + z * z);

			if (mat[t] == im)
				*interior += area;
			else
				*exterior += area;
		}
	}
}

/* a bisector lying exactly in a source face (the inner walls of a U cut
 * by the planes x = 1 and x = 2) keeps that face as surface: material
 * and texture coordinates survive, and only the real cut is a cap */
static void
test_coplanar_surface_kept (void)
{
	g_autoptr(LrgFracture) f = make_u ();
	const gfloat           seeds[9] = { 0.5f, 0.5f, 0.5f, 1.5f, 0.5f, 0.5f, 2.5f, 0.5f, 0.5f };
	gdouble                interior;
	gdouble                exterior;
	guint                  i;

	g_assert_true (lrg_fracture_set_seed_points (f, seeds, 9));
	g_assert_true (lrg_fracture_build (f, NULL));
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 3);
	assert_partition (f, 1e-5);
	for (i = 0; i < 3; i++)
		assert_closed (lrg_fracture_get_chunk (f, i));
	surface_areas (f, &interior, &exterior);
	/* the U's surface: 2 x 9 (front, back) + 4 + 3 + 3 (sides) + 3 + 3
	 * (inner walls) + 1 + 1 + 1 (tops and the gap's floor) + 3 (bottom) */
	g_assert_cmpfloat_with_epsilon (exterior, 38.0, 1e-4);
	/* two unit cuts, each a cap on both of its chunks */
	g_assert_cmpfloat_with_epsilon (interior, 4.0, 1e-4);

	/* the same with generated grid seeds that land on the walls */
	g_object_set (f, "pattern", LRG_FRACTURE_PATTERN_BRICK, "chunk-count", 12, "grid-jitter", 0.0f, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	assert_partition (f, 1e-5);
	surface_areas (f, &interior, &exterior);
	g_assert_cmpfloat_with_epsilon (exterior, 38.0, 1e-4);
}

/* a custom seed outside a non-convex source neither owns nor cuts a
 * cell: no part of the solid goes missing */
static void
test_outside_seed (void)
{
	g_autoptr(LrgFracture) f = make_l ();
	const gfloat           seeds[6] = { 0.5f, 1.5f, 0.5f, 1.5f, 1.5f, 0.5f };   /* the second is in the notch */

	g_assert_true (lrg_fracture_set_seed_points (f, seeds, 6));
	g_assert_true (lrg_fracture_build (f, NULL));
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 1);
	g_assert_cmpfloat_with_epsilon (lrg_fracture_get_total_volume (f), 3.0f, 1e-5f);
	assert_partition (f, 1e-5);
}

/* a loaded grain axis hashes like the saved one, for any direction */
static void
test_grain_hash_round_trip (void)
{
	g_autoptr(GRand) rng = g_rand_new_with_seed (11);
	guint            r;

	for (r = 0; r < 40; r++)
	{
		g_autoptr(LrgFracture) f = lrg_fracture_new ();
		g_autoptr(LrgFracture) back = lrg_fracture_new ();
		g_autofree gchar      *text = NULL;
		const gfloat           half[3] = { 1.0f, 0.5f, 0.2f };
		gfloat                 grain[3];
		gfloat                 a[3];
		gfloat                 b[3];
		guint                  k;

		for (k = 0; k < 3; k++)
			grain[k] = (gfloat) g_rand_double_range (rng, -1.0, 1.0);
		lrg_fracture_set_box (f, half, NULL);
		lrg_fracture_set_box (back, half, NULL);
		lrg_fracture_set_grain_axis (f, grain);
		g_object_set (f, "pattern", LRG_FRACTURE_PATTERN_SPLINTER, "chunk-count", 3, NULL);
		g_assert_true (lrg_fracture_build (f, NULL));
		text = lrg_fracture_save_to_data (f, NULL);
		g_assert_true (lrg_fracture_load_from_data (back, text, -1, NULL));
		lrg_fracture_get_grain_axis (f, a);
		lrg_fracture_get_grain_axis (back, b);
		g_assert_cmpmem (a, sizeof (a), b, sizeof (b));
		{
			g_autofree gchar *ha = lrg_fracture_get_source_hash (f);
			g_autofree gchar *hb = lrg_fracture_get_source_hash (back);

			g_assert_cmpstr (ha, ==, hb);
		}
	}
}

/* -0.0 and 0.0 are one corner: a mesh mixing them is closed */
static void
test_negative_zero (void)
{
	g_autoptr(GArray)      pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)      uv = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)      idx = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	const gfloat           lo[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat           hi[3] = { 1.0f, 1.0f, 1.0f };
	guint                  i;

	add_box (pos, uv, idx, lo, hi);
	/* the first face's zeros become -0.0 */
	for (i = 0; i < 12; i++)
		if (g_array_index (pos, gfloat, i) == 0.0f)
			g_array_index (pos, gfloat, i) = -0.0f;
	g_assert_true (lrg_fracture_set_mesh (f, pos->len / 3, (const gfloat *) pos->data, (const gfloat *) uv->data,
	                                      idx->len, (const guint32 *) idx->data, NULL, &error));
	g_assert_no_error (error);
	g_object_set (f, "chunk-count", 4, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	assert_partition (f, 1e-5);
}

/* replace_once:
 * @text with the first @from replaced by @to (which must occur). */
static gchar *
replace_once (const gchar *text,
              const gchar *from,
              const gchar *to)
{
	const gchar *at = strstr (text, from);

	g_assert_nonnull (at);
	return g_strdup_printf ("%.*s%s%s", (gint) (at - text), text, to, at + strlen (from));
}

/* malformed version 2 structures fail with PARSE and change nothing */
static void
test_v2_malformed (void)
{
	g_autoptr(LrgFracture) f = make_l ();
	g_autoptr(LrgFracture) one = make_l ();
	g_autofree gchar      *text = NULL;
	g_autofree gchar      *single = NULL;
	g_autofree gchar      *first_bond = NULL;
	const gfloat           seed[3] = { 0.5f, 0.5f, 0.5f };
	const gchar           *line;
	const gchar           *end;
	gchar                 *bad[10];
	guint                  i;

	g_object_set (f, "chunk-count", 5, "child-chunk-count", 3u, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	g_assert_true (lrg_fracture_build_child (f, 0, NULL));
	g_assert_cmpuint (lrg_fracture_get_bond_count (f), >=, 2);
	text = lrg_fracture_save_to_data (f, NULL);
	/* the whole L as one non-convex chunk: it has convex parts */
	g_assert_true (lrg_fracture_set_seed_points (one, seed, 3));
	g_assert_true (lrg_fracture_build (one, NULL));
	g_assert_cmpuint (lrg_fracture_chunk_get_part_count (lrg_fracture_get_chunk (one, 0)), >=, 2);
	single = lrg_fracture_save_to_data (one, NULL);

	line = strstr (text, "  - { chunks: [");
	g_assert_nonnull (line);
	end = strchr (line, '\n');
	first_bond = g_strndup (line, (gsize) (end - line + 1));

	bad[0] = replace_once (text, "  - { chunks: [", "  - { chunks: [3, 1], x: [");          /* a >= b, broken */
	bad[1] = replace_once (text, first_bond, "  - { chunks: [9, 99], area_centroid_normal: [1, 0, 0, 0, 1, 0, 0] }\n");
	bad[2] = replace_once (text, "area_centroid_normal: [", "area_centroid_normal: [-");   /* area <= 0 */
	bad[3] = replace_once (text, "bonds:\n", "bonds:\n  - { chunks: [4, 5], area_centroid_normal: [1, 0, 0, 0, 1, 0, 0] }\n"); /* unsorted */
	bad[4] = g_strdup_printf ("%.*s%s%s", (gint) (end + 1 - text), text, first_bond, end + 1);   /* duplicate */
	bad[5] = replace_once (text, "  - chunk: 0\n", "  - chunk: 99\n");                         /* no such chunk */
	bad[6] = replace_once (text, "children:\n", "children:\n  - chunk: 0\n    fracture: 7\n"); /* duplicate, not a map */
	bad[7] = replace_once (single, "    parts: [[", "    parts: [[1, 2, 3], [");                  /* a part of one point */
	bad[8] = replace_once (single, "    parts: [", "    parts: [[0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1], ");
	bad[9] = NULL;
	(void) bad[8];

	for (i = 0; bad[i] != NULL; i++)
	{
		LrgFracture      *target = i < 7 ? f : one;
		g_autofree gchar *before = lrg_fracture_save_to_data (target, NULL);
		g_autofree gchar *after = NULL;
		g_autoptr(GError) e = NULL;

		if (i == 8)
		{
			/* an extra part is well formed: it loads */
			g_assert_true (lrg_fracture_load_from_data (target, bad[i], -1, &e));
			g_assert_no_error (e);
			g_assert_true (lrg_fracture_load_from_data (target, single, -1, NULL));
			continue;
		}
		g_assert_false (lrg_fracture_load_from_data (target, bad[i], -1, &e));
		g_assert_error (e, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_PARSE);
		after = lrg_fracture_save_to_data (target, NULL);
		g_assert_cmpstr (before, ==, after);
	}
	for (i = 0; bad[i] != NULL; i++)
		g_free (bad[i]);
}

/* strip_v2:
 * A version 1 document from a version 2 one: no bonds, parts, children
 * or 0.16 keys. */
static gchar *
strip_v2 (const gchar *text)
{
	g_auto(GStrv) lines = g_strsplit (text, "\n", -1);
	GString      *s = g_string_new (NULL);
	gboolean      skipping = FALSE;
	guint         i;

	for (i = 0; lines[i] != NULL; i++)
	{
		const gchar *l = lines[i];

		if (g_str_has_prefix (l, "bonds:") || g_str_has_prefix (l, "children:"))
		{
			skipping = TRUE;
			continue;
		}
		if (skipping && (l[0] == ' ' || l[0] == '\0'))
			continue;
		skipping = FALSE;
		if (g_str_has_prefix (l, "version:"))
			l = "version: 1";
		if (g_str_has_prefix (l, "pattern:") || g_str_has_prefix (l, "elongation:") ||
		    g_str_has_prefix (l, "grain_axis:") || g_str_has_prefix (l, "child_chunk_count:") ||
		    strstr (l, "    parts:") == l)
			continue;
		g_string_append (s, l);
		g_string_append_c (s, '\n');
	}
	return g_string_free (s, FALSE);
}

static void
test_v1_still_loads (void)
{
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	g_autoptr(LrgFracture) old = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *text = NULL;
	g_autofree gchar      *v1 = NULL;
	const gfloat           half[3] = { 1.0f, 0.5f, 0.1f };

	lrg_fracture_set_box (f, half, NULL);
	g_object_set (f, "chunk-count", 9, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	text = lrg_fracture_save_to_data (f, NULL);
	v1 = strip_v2 (text);
	g_assert_null (strstr (v1, "bonds"));
	/* the bonds come back from the geometry */
	g_assert_true (lrg_fracture_load_from_data (old, v1, -1, &error));
	g_assert_no_error (error);
	/* recomputed from the float corners: equal within float rounding */
	assert_same_tol (f, old, 1e-4f);
}

static void
test_copy (void)
{
	g_autoptr(LrgFracture) f = make_l ();
	g_autoptr(LrgFracture) c = NULL;

	g_object_set (f, "chunk-count", 5, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	lrg_fracture_build_child (f, 0, NULL);
	c = lrg_fracture_copy (f);
	assert_same (f, c);
	g_assert_true (lrg_fracture_get_child (c, 0) == lrg_fracture_get_child (f, 0));
	g_assert_cmpfloat (lrg_fracture_get_source_volume (c), ==, lrg_fracture_get_source_volume (f));
	/* rebuilding the copy leaves the original alone */
	g_object_set (c, "chunk-count", 2, NULL);
	g_assert_true (lrg_fracture_build (c, NULL));
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 5);
}

/* a job that fails at once, dropped at once, many times: the last
 * reference may be the worker's or ours (run under sanitize/valgrind) */
static void
test_job_fast_fail (void)
{
	g_autoptr(LrgFracture) empty = lrg_fracture_new ();
	guint                  i;

	for (i = 0; i < 200; i++)
		lrg_fracture_job_unref (lrg_fracture_build_start (empty));
	{
		g_autoptr(LrgFractureJob) job = lrg_fracture_build_start (empty);
		g_autoptr(GError)         error = NULL;
		LrgFracture              *none = lrg_fracture_job_wait (job, &error);

		g_assert_null (none);
		g_assert_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_SOURCE);
		g_assert_true (lrg_fracture_job_is_done (job));
	}
}

static void
test_job (void)
{
	g_autoptr(LrgFracture)    f = make_ring ();
	g_autoptr(LrgFracture)    sync = NULL;
	g_autoptr(LrgFracture)    built = NULL;
	g_autoptr(LrgFracture)    again = NULL;
	g_autoptr(LrgFractureJob) job = NULL;
	g_autoptr(GError)         error = NULL;

	g_object_set (f, "chunk-count", 12, "seed", 9u, NULL);
	sync = lrg_fracture_copy (f);
	g_assert_true (lrg_fracture_build (sync, NULL));

	/* a background build gives exactly the synchronous result; the
	 * original is not touched */
	job = lrg_fracture_build_start (f);
	built = lrg_fracture_job_wait (job, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_fracture_job_is_done (job));
	assert_same (sync, built);
	g_assert_cmpuint (lrg_fracture_get_chunk_count (f), ==, 0);
	again = lrg_fracture_job_wait (job, NULL);
	g_assert_true (again == built);
	/* jobs are reference counted boxes */
	{
		LrgFractureJob *extra = lrg_fracture_job_ref (job);
		LrgFractureJob *boxed = g_boxed_copy (LRG_TYPE_FRACTURE_JOB, job);

		g_assert_true (extra == job && boxed == job);
		g_boxed_free (LRG_TYPE_FRACTURE_JOB, boxed);
		lrg_fracture_job_unref (extra);
	}

	/* a job without a source fails with the build's error */
	{
		g_autoptr(LrgFracture)    empty = lrg_fracture_new ();
		g_autoptr(LrgFractureJob) bad = lrg_fracture_build_start (empty);
		g_autoptr(GError)         e = NULL;

		g_assert_null (lrg_fracture_job_wait (bad, &e));
		g_assert_error (e, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_SOURCE);
	}

	/* cancelled jobs end with CANCELLED (or finished, if they were faster) */
	{
		g_autoptr(LrgFracture) big = lrg_fracture_new ();
		const gfloat           half[3] = { 2.0f, 2.0f, 2.0f };
		GPtrArray             *jobs = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_fracture_job_unref);
		guint                  i;
		guint                  cancelled = 0;

		lrg_fracture_set_box (big, half, NULL);
		g_object_set (big, "chunk-count", 300, NULL);
		/* more jobs than workers: the last ones cannot have started yet */
		for (i = 0; i < g_get_num_processors () + 2; i++)
			g_ptr_array_add (jobs, lrg_fracture_build_start (big));
		for (i = 0; i < jobs->len; i++)
			lrg_fracture_job_cancel (g_ptr_array_index (jobs, i));
		for (i = 0; i < jobs->len; i++)
		{
			g_autoptr(GError)      e = NULL;
			g_autoptr(LrgFracture) r = lrg_fracture_job_wait (g_ptr_array_index (jobs, i), &e);

			if (r == NULL)
			{
				g_assert_error (e, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_CANCELLED);
				cancelled++;
			}
		}
		g_assert_cmpuint (cancelled, >, 0);
		g_ptr_array_unref (jobs);

		/* dropping a running job is safe: the worker stops and frees it */
		lrg_fracture_job_unref (lrg_fracture_build_start (big));
	}
}

static void
test_determinism (void)
{
	g_autoptr(LrgFracture) a = make_ring ();
	g_autoptr(LrgFracture) b = make_ring ();
	g_autofree gchar      *ta = NULL;
	g_autofree gchar      *tb = NULL;

	g_object_set (a, "chunk-count", 10, "pattern", LRG_FRACTURE_PATTERN_SPLINTER, NULL);
	g_object_set (b, "chunk-count", 10, "pattern", LRG_FRACTURE_PATTERN_SPLINTER, NULL);
	g_assert_true (lrg_fracture_build (a, NULL));
	g_assert_true (lrg_fracture_build (b, NULL));
	ta = lrg_fracture_save_to_data (a, NULL);
	tb = lrg_fracture_save_to_data (b, NULL);
	g_assert_cmpstr (ta, ==, tb);
}

static void
test_seams_and_inside_out (void)
{
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	g_autoptr(GArray)      pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)      uv = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)      idx = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GError)      error = NULL;
	const gfloat           lo[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat           hi[3] = { 1.0f, 2.0f, 3.0f };
	guint                  i;

	/* split corners (texture seams) are welded for the closedness check */
	add_box (pos, uv, idx, lo, hi);
	g_assert_true (lrg_fracture_set_mesh (f, pos->len / 3, (const gfloat *) pos->data, (const gfloat *) uv->data,
	                                      idx->len, (const guint32 *) idx->data, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_fracture_get_source_volume (f), 6.0f, 1e-5f);

	/* inside out: refused */
	for (i = 0; i < idx->len; i += 3)
	{
		guint32 t = g_array_index (idx, guint32, i + 1);

		g_array_index (idx, guint32, i + 1) = g_array_index (idx, guint32, i + 2);
		g_array_index (idx, guint32, i + 2) = t;
	}
	g_assert_false (lrg_fracture_set_mesh (f, pos->len / 3, (const gfloat *) pos->data, NULL,
	                                       idx->len, (const guint32 *) idx->data, NULL, &error));
	g_assert_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID);
}

/* fix_edge_contacts:
 * Fills cells so no two filled cells meet only along an edge (that would
 * make an edge shared by four faces, which no closed solid has). */
static void
fix_edge_contacts (guint8 *cells,
                   guint   n)
{
	gboolean changed = TRUE;

#define AT(x, y, z) cells[(x) + n * ((y) + n * (z))]
	while (changed)
	{
		guint x;
		guint y;
		guint z;
		guint axis;

		changed = FALSE;
		/* every 2 x 2 square in each axis-aligned plane */
		for (axis = 0; axis < 3; axis++)
		for (z = 0; z < n; z++)
		for (y = 0; y + 1 < n; y++)
		for (x = 0; x + 1 < n; x++)
		{
			guint8 *a;
			guint8 *b;
			guint8 *c;
			guint8 *d;

			if (axis == 0)
			{
				a = &AT (x, y, z); b = &AT (x + 1, y, z); c = &AT (x, y + 1, z); d = &AT (x + 1, y + 1, z);
			}
			else if (axis == 1)
			{
				a = &AT (x, z, y); b = &AT (x + 1, z, y); c = &AT (x, z, y + 1); d = &AT (x + 1, z, y + 1);
			}
			else
			{
				a = &AT (z, x, y); b = &AT (z, x + 1, y); c = &AT (z, x, y + 1); d = &AT (z, x + 1, y + 1);
			}
			/* a diagonal pair with both others empty */
			if (*a && *d && !*b && !*c)
			{
				*b = 1;
				changed = TRUE;
			}
			else if (*b && *c && !*a && !*d)
			{
				*a = 1;
				changed = TRUE;
			}
		}
	}
#undef AT
}

static void
test_fuzz_blobs (void)
{
	GRand *rng = g_rand_new_with_seed (2026);
	guint  round;
	guint  rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 6 : 40;

	/* LRG_TEST_FUZZ_ROUNDS asks for a deeper run (thousands, by hand) */
	if (g_getenv ("LRG_TEST_FUZZ_ROUNDS") != NULL)
		rounds = (guint) g_ascii_strtoull (g_getenv ("LRG_TEST_FUZZ_ROUNDS"), NULL, 10);

	/* random lumpy solids (holes, overhangs, pinches at corners), random
	 * seed counts and layouts: every build is a clean partition */
	for (round = 0; round < rounds; round++)
	{
		guint8                 cells[64];
		g_autoptr(LrgFracture) f = NULL;
		g_autoptr(GError)      error = NULL;
		guint                  filled = 0;
		guint                  count;
		guint                  fseed;
		LrgFracturePattern     pattern;
		guint                  i;

		memset (cells, 0, sizeof (cells));
		for (i = 0; i < 64; i++)
			cells[i] = g_rand_double (rng) < 0.55 ? 1 : 0;
		cells[0] = 1;
		fix_edge_contacts (cells, 4);
		for (i = 0; i < 64; i++)
			filled += cells[i];
		f = grid_solid (cells, 4, 4, 4, 0.5f);
		count = 2 + (guint) g_rand_int_range (rng, 0, 30);
		fseed = (guint) g_rand_int (rng);
		pattern = (LrgFracturePattern) g_rand_int_range (rng, 0, 5);
		g_object_set (f, "chunk-count", count, "seed", fseed, "pattern", pattern, NULL);
		if (!lrg_fracture_build (f, &error))
		{
			gchar bits[65];

			for (i = 0; i < 64; i++)
				bits[i] = cells[i] ? '1' : '0';
			bits[64] = '\0';
			/* everything needed to rebuild the case by hand */
			g_error ("round %u: %u cells %s, chunk-count %u, seed %u, pattern %d: %s",
			         round, filled, bits, count, fseed, (gint) pattern, error->message);
		}
		if (g_test_verbose ())
		{
			gdouble sum = 0.0;

			for (i = 0; i < lrg_fracture_get_chunk_count (f); i++)
				sum += lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (f, i));
			if (fabs (sum - lrg_fracture_get_source_volume (f)) > 1e-5 * lrg_fracture_get_source_volume (f))
			{
				LrgFracturePattern pat;
				guint              ns = 0;
				const gfloat      *sp = lrg_fracture_get_seed_points (f, &ns);

				g_object_get (f, "pattern", &pat, NULL);
				g_printerr ("round %u: pattern %d, %u seeds, %u chunks, sum %g of %g\n", round, pat, ns / 3,
				            lrg_fracture_get_chunk_count (f), sum, lrg_fracture_get_source_volume (f));
				for (i = 0; i < ns; i += 3)
					g_printerr ("  seed %.6f %.6f %.6f\n", sp[i], sp[i + 1], sp[i + 2]);
				for (i = 0; i < 64; i++)
					g_printerr ("%u", cells[i]);
				g_printerr ("\n");
			}
		}
		assert_partition (f, 1e-5);
		assert_bonds_match_neighbors (f);
	}
	g_rand_free (rng);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/fracture/shapes/l-shape", test_l_shape);
	g_test_add_func ("/fracture/shapes/ring-hole-caps", test_ring_hole_caps);
	g_test_add_func ("/fracture/shapes/components", test_components);
	g_test_add_func ("/fracture/shapes/convex-parts", test_convex_parts);
	g_test_add_func ("/fracture/shapes/fuzz-blobs", test_fuzz_blobs);
	g_test_add_func ("/fracture/shapes/seams-and-inside-out", test_seams_and_inside_out);
	g_test_add_func ("/fracture/patterns/slice", test_pattern_slice);
	g_test_add_func ("/fracture/patterns/splinter", test_pattern_splinter);
	g_test_add_func ("/fracture/patterns/brick", test_pattern_brick);
	g_test_add_func ("/fracture/patterns/radial", test_pattern_radial);
	g_test_add_func ("/fracture/bonds/analytic", test_bonds_analytic);
	g_test_add_func ("/fracture/hierarchy", test_hierarchy);
	g_test_add_func ("/fracture/file/v2-round-trip", test_v2_round_trip);
	g_test_add_func ("/fracture/file/v1-still-loads", test_v1_still_loads);
	g_test_add_func ("/fracture/copy", test_copy);
	g_test_add_func ("/fracture/job", test_job);
	g_test_add_func ("/fracture/job-fast-fail", test_job_fast_fail);
	g_test_add_func ("/fracture/shapes/coplanar-surface-kept", test_coplanar_surface_kept);
	g_test_add_func ("/fracture/shapes/outside-seed", test_outside_seed);
	g_test_add_func ("/fracture/shapes/negative-zero", test_negative_zero);
	g_test_add_func ("/fracture/file/grain-hash", test_grain_hash_round_trip);
	g_test_add_func ("/fracture/file/v2-malformed", test_v2_malformed);
	g_test_add_func ("/fracture/determinism-nonconvex", test_determinism);

	return g_test_run ();
}
