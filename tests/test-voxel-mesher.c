/* test-voxel-mesher.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelMeshData and LrgVoxelMesher. Geometry is checked through
 * invariants that do not depend on how faces are merged: the signed
 * volume of a closed mesh equals the solid voxel count (winding and
 * closure), the face area equals a brute-force count of exposed faces,
 * regions meshed separately add up to the whole, and smooth surfaces are
 * closed, outward and seamless across regions.
 */

#include <math.h>
#include <glib/gstdio.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Helpers
 * ========================================================================== */

typedef struct
{
	LrgVoxelBlockRegistry *reg;
	guint16 stone;
	guint16 dirt;
	guint16 glass;
	guint16 water;
	guint16 leaves;
	guint16 smooth;
} Blocks;

static void
blocks_init (Blocks *b)
{
	b->reg = lrg_voxel_block_registry_new ();
	b->stone = lrg_voxel_block_registry_add (b->reg, "stone", NULL);
	lrg_voxel_block_registry_set_color (b->reg, b->stone, 200, 200, 200, 255);
	b->dirt = lrg_voxel_block_registry_add (b->reg, "dirt", NULL);
	lrg_voxel_block_registry_set_color (b->reg, b->dirt, 120, 80, 40, 255);
	b->glass = lrg_voxel_block_registry_add (b->reg, "glass", NULL);
	lrg_voxel_block_registry_set_render_mode (b->reg, b->glass, LRG_VOXEL_RENDER_TRANSPARENT);
	b->water = lrg_voxel_block_registry_add (b->reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (b->reg, b->water, LRG_VOXEL_RENDER_LIQUID);
	b->leaves = lrg_voxel_block_registry_add (b->reg, "leaves", NULL);
	lrg_voxel_block_registry_set_render_mode (b->reg, b->leaves, LRG_VOXEL_RENDER_CUTOUT);
	b->smooth = lrg_voxel_block_registry_add (b->reg, "rock", NULL);
	lrg_voxel_block_registry_set_smooth (b->reg, b->smooth, TRUE);
}

static void
blocks_clear (Blocks *b)
{
	g_clear_object (&b->reg);
}

/* signed_volume:
 * Sum of signed tetrahedron volumes from the origin: the enclosed volume
 * of a closed, outward-wound mesh (T-junctions do not change it). */
static gdouble
signed_volume (LrgVoxelMeshData *m)
{
	const gfloat  *p = lrg_voxel_mesh_data_get_positions (m, NULL);
	guint          n;
	const guint32 *idx = lrg_voxel_mesh_data_get_indices (m, &n);
	gdouble        vol = 0.0;
	guint          t;

	for (t = 0; t + 2 < n; t += 3)
	{
		const gfloat *a = p + idx[t] * 3;
		const gfloat *b = p + idx[t + 1] * 3;
		const gfloat *c = p + idx[t + 2] * 3;

		vol += ((gdouble) a[0] * ((gdouble) b[1] * c[2] - (gdouble) b[2] * c[1]) -
		        (gdouble) a[1] * ((gdouble) b[0] * c[2] - (gdouble) b[2] * c[0]) +
		        (gdouble) a[2] * ((gdouble) b[0] * c[1] - (gdouble) b[1] * c[0])) / 6.0;
	}
	return vol;
}

/* area:
 * Total triangle area. */
static gdouble
area (LrgVoxelMeshData *m)
{
	const gfloat  *p = lrg_voxel_mesh_data_get_positions (m, NULL);
	guint          n;
	const guint32 *idx = lrg_voxel_mesh_data_get_indices (m, &n);
	gdouble        total = 0.0;
	guint          t;

	for (t = 0; t + 2 < n; t += 3)
	{
		const gfloat *a = p + idx[t] * 3;
		const gfloat *b = p + idx[t + 1] * 3;
		const gfloat *c = p + idx[t + 2] * 3;
		gdouble u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gdouble v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		gdouble x = u[1] * v[2] - u[2] * v[1];
		gdouble y = u[2] * v[0] - u[0] * v[2];
		gdouble z = u[0] * v[1] - u[1] * v[0];

		total += 0.5 * sqrt (x * x + y * y + z * z);
	}
	return total;
}

/* exposed_faces:
 * Brute-force count of opaque-block faces touching a non-opaque cell. */
static guint
exposed_faces (LrgVoxelVolume *vol)
{
	static const gint dirs[6][3] = {
		{ 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
	};
	guint sx;
	guint sy;
	guint sz;
	gint  x;
	gint  y;
	gint  z;
	guint n = 0;

	lrg_voxel_volume_get_size (vol, &sx, &sy, &sz);
	for (z = 0; z < (gint) sz; z++)
		for (y = 0; y < (gint) sy; y++)
			for (x = 0; x < (gint) sx; x++)
			{
				guint d;

				if (lrg_voxel_volume_get (vol, x, y, z) == 0)
					continue;
				for (d = 0; d < 6; d++)
					if (lrg_voxel_volume_get (vol, x + dirs[d][0], y + dirs[d][1], z + dirs[d][2]) == 0)
						n++;
			}
	return n;
}

/* random_volume:
 * A seeded random fill of opaque blocks. */
static LrgVoxelVolume *
random_volume (guint    size,
               guint32  seed,
               gdouble  fill,
               guint16  a,
               guint16  b)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	LrgVoxelVolume *vol = lrg_voxel_volume_new (size, size, size);
	gsize n;
	guint16 *ids = lrg_voxel_volume_get_data (vol, &n);
	gsize i;

	for (i = 0; i < n; i++)
		if (g_rand_double (rand) < fill)
			ids[i] = g_rand_boolean (rand) ? a : b;
	return vol;
}

/* ==========================================================================
 * Mesh data
 * ========================================================================== */

static void
test_mesh_data (void)
{
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) o = lrg_voxel_mesh_data_new ();
	gfloat lo[3];
	gfloat hi[3];
	guint  a;
	guint  b;
	guint  c;

	g_assert_true (lrg_voxel_mesh_data_is_empty (m));
	g_assert_false (lrg_voxel_mesh_data_get_bounds (m, lo, hi));
	a = lrg_voxel_mesh_data_add_vertex (m, 0, 0, 0, 0, 1, 0, 0, 0, 255, 0, 0, 255);
	b = lrg_voxel_mesh_data_add_vertex (m, 1, 0, 0, 0, 1, 0, 1, 0, 0, 255, 0, 255);
	c = lrg_voxel_mesh_data_add_vertex (m, 0, 0, 2, 0, 1, 0, 0, 1, 0, 0, 255, 255);
	lrg_voxel_mesh_data_add_triangle (m, a, c, b);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 3);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (m), ==, 3);
	g_assert_true (lrg_voxel_mesh_data_get_bounds (m, lo, hi));
	g_assert_cmpfloat (hi[2], ==, 2.0f);

	lrg_voxel_mesh_data_append (o, m, 10, 0, 0);
	lrg_voxel_mesh_data_append (o, m, 20, 0, 0);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (o), ==, 6);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_indices (o, NULL)[3], ==, 3);
	g_assert_cmpfloat (lrg_voxel_mesh_data_get_positions (o, NULL)[9], ==, 20.0f);
	lrg_voxel_mesh_data_transform (o, 0.5f, 1.0f, 0.0f, 0.0f);
	g_assert_cmpfloat (lrg_voxel_mesh_data_get_positions (o, NULL)[9], ==, 11.0f);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_colors (o, NULL)[4], ==, 0);

	lrg_voxel_mesh_data_clear (o);
	g_assert_true (lrg_voxel_mesh_data_is_empty (o));
}

static void
test_mesh_data_split (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = NULL;
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	g_autoptr(GPtrArray)        parts = NULL;
	guint total = 0;
	guint i;

	blocks_init (&b);
	mesher = lrg_voxel_mesher_new (b.reg);
	vol = random_volume (40, 3, 0.5, b.stone, b.dirt);
	g_assert_true (lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL));
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), >, 1000);

	parts = lrg_voxel_mesh_data_split (m, 999);
	g_assert_cmpuint (parts->len, >, 1);
	for (i = 0; i < parts->len; i++)
	{
		LrgVoxelMeshData *part = g_ptr_array_index (parts, i);
		guint n;
		const guint32 *idx = lrg_voxel_mesh_data_get_indices (part, &n);
		guint k;

		g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (part), <=, 999);
		for (k = 0; k < n; k++)
			g_assert_cmpuint (idx[k], <, lrg_voxel_mesh_data_get_vertex_count (part));
		total += n;
	}
	/* same triangles, same volume */
	g_assert_cmpuint (total, ==, lrg_voxel_mesh_data_get_index_count (m));
	{
		gdouble sum = 0.0;

		for (i = 0; i < parts->len; i++)
			sum += signed_volume (g_ptr_array_index (parts, i));
		g_assert_cmpfloat_with_epsilon (sum, signed_volume (m), 1e-3);
	}
	/* a mesh that fits comes back as one part */
	g_clear_pointer (&parts, g_ptr_array_unref);
	parts = lrg_voxel_mesh_data_split (m, LRG_VOXEL_MESH_MAX_PART_VERTICES);
	g_assert_cmpuint (parts->len, ==, (lrg_voxel_mesh_data_get_vertex_count (m) <= 65535) ? 1 : parts->len);
	blocks_clear (&b);
}

/* ==========================================================================
 * Greedy mesher
 * ========================================================================== */

static void
test_single_voxel (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (3, 3, 3);
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

	blocks_init (&b);
	mesher = lrg_voxel_mesher_new (b.reg);
	lrg_voxel_volume_set (vol, 1, 1, 1, b.stone);
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 24);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (m), ==, 36);
	g_assert_cmpfloat_with_epsilon (signed_volume (m), 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (area (m), 6.0, 1e-9);
	/* an isolated voxel has no occlusion: every vertex has the full colour */
	{
		const guint8 *col = lrg_voxel_mesh_data_get_colors (m, NULL);
		guint i;

		for (i = 0; i < 24; i++)
			g_assert_cmpuint (col[i * 4], ==, 200);
	}
	blocks_clear (&b);
}

static void
test_box_merges (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (6, 6, 6);
	g_autoptr(LrgVoxelMeshData) greedy = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) plain = lrg_voxel_mesh_data_new ();

	blocks_init (&b);
	mesher = lrg_voxel_mesher_new (b.reg);
	lrg_voxel_volume_fill_box (vol, 1, 1, 1, 4, 4, 4, b.stone);
	lrg_voxel_mesher_mesh_volume (mesher, vol, greedy, NULL);
	/* a free-standing box has no occlusion: one quad per side */
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (greedy), ==, 24);
	g_assert_cmpfloat_with_epsilon (signed_volume (greedy), 64.0, 1e-6);

	lrg_voxel_mesher_set_greedy (mesher, FALSE);
	g_assert_false (lrg_voxel_mesher_get_greedy (mesher));
	lrg_voxel_mesher_mesh_volume (mesher, vol, plain, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (plain), ==, 6 * 16 * 4);
	g_assert_cmpfloat_with_epsilon (area (plain), area (greedy), 1e-6);
	blocks_clear (&b);
}

static void
test_random_invariants (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher) mesher = NULL;
	guint32 seed;

	blocks_init (&b);
	mesher = lrg_voxel_mesher_new (b.reg);
	for (seed = 1; seed <= 6; seed++)
	{
		g_autoptr(LrgVoxelVolume)   vol = random_volume (18, seed, 0.2 + 0.1 * seed, b.stone, b.dirt);
		g_autoptr(LrgVoxelMeshData) greedy = lrg_voxel_mesh_data_new ();
		g_autoptr(LrgVoxelMeshData) plain = lrg_voxel_mesh_data_new ();
		g_autoptr(LrgVoxelMeshData) again = lrg_voxel_mesh_data_new ();
		gdouble solid = (gdouble) lrg_voxel_volume_count_non_air (vol);

		lrg_voxel_mesher_set_greedy (mesher, TRUE);
		lrg_voxel_mesher_mesh_volume (mesher, vol, greedy, NULL);
		lrg_voxel_mesher_mesh_volume (mesher, vol, again, NULL);
		lrg_voxel_mesher_set_greedy (mesher, FALSE);
		lrg_voxel_mesher_mesh_volume (mesher, vol, plain, NULL);

		/* closed and outward: the enclosed volume is the voxel count */
		g_assert_cmpfloat_with_epsilon (signed_volume (greedy), solid, 1e-3);
		g_assert_cmpfloat_with_epsilon (signed_volume (plain), solid, 1e-3);
		/* every exposed face, exactly once */
		g_assert_cmpfloat_with_epsilon (area (greedy), (gdouble) exposed_faces (vol), 1e-3);
		g_assert_cmpfloat_with_epsilon (area (plain), (gdouble) exposed_faces (vol), 1e-3);
		/* merging only removes vertices */
		g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (greedy), <=,
		                  lrg_voxel_mesh_data_get_vertex_count (plain));
		/* deterministic */
		g_assert_cmpuint (lrg_voxel_mesh_data_checksum (greedy), ==, lrg_voxel_mesh_data_checksum (again));
	}
	blocks_clear (&b);
}

static void
test_region_seams (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher) mesher = NULL;
	g_autoptr(LrgVoxelWorld)  world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMeshData) whole = lrg_voxel_mesh_data_new ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (99);
	gdouble parts_area = 0.0;
	gdouble parts_volume = 0.0;
	gint i;
	gint cx;
	gint cz;

	blocks_init (&b);
	lrg_voxel_world_set_registry (world, b.reg);
	mesher = lrg_voxel_mesher_new (b.reg);
	for (i = 0; i < 9000; i++)
		lrg_voxel_world_set_voxel (world, g_rand_int_range (rand, -32, 32), g_rand_int_range (rand, 0, 16),
		                           g_rand_int_range (rand, -32, 32), b.stone);

	/* four chunks meshed separately add up to the region meshed at once */
	for (cz = -1; cz <= 0; cz++)
		for (cx = -1; cx <= 0; cx++)
		{
			g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

			g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, world, cx, 0, cz, m, NULL));
			parts_area += area (m);
			lrg_voxel_mesh_data_transform (m, 1.0f, (gfloat) (cx * 32), 0.0f, (gfloat) (cz * 32));
			parts_volume += signed_volume (m);
		}
	lrg_voxel_mesher_mesh_region (mesher, LRG_VOXEL_SOURCE (world), -32, 0, -32, 64, 32, 64, whole, NULL);
	g_assert_cmpfloat_with_epsilon (parts_area, area (whole), 1e-3);
	g_assert_cmpfloat_with_epsilon (parts_volume, signed_volume (whole), 1e-2);
	blocks_clear (&b);
}

static void
test_transparency_rules (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher) mesher = NULL;

	blocks_init (&b);
	mesher = lrg_voxel_mesher_new (b.reg);

	/* stone next to glass: the stone face shows, the glass face toward it does not */
	{
		g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (2, 1, 1);
		g_autoptr(LrgVoxelMeshData) op = lrg_voxel_mesh_data_new ();
		g_autoptr(LrgVoxelMeshData) tr = lrg_voxel_mesh_data_new ();

		lrg_voxel_volume_set (vol, 0, 0, 0, b.stone);
		lrg_voxel_volume_set (vol, 1, 0, 0, b.glass);
		lrg_voxel_mesher_mesh_volume (mesher, vol, op, tr);
		g_assert_cmpfloat_with_epsilon (area (op), 6.0, 1e-9);
		g_assert_cmpfloat_with_epsilon (area (tr), 5.0, 1e-9);
	}
	/* glass next to glass merges into one box; glass next to water keeps both faces */
	{
		g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (3, 1, 1);
		g_autoptr(LrgVoxelMeshData) tr = lrg_voxel_mesh_data_new ();

		lrg_voxel_volume_set (vol, 0, 0, 0, b.glass);
		lrg_voxel_volume_set (vol, 1, 0, 0, b.glass);
		lrg_voxel_volume_set (vol, 2, 0, 0, b.water);
		lrg_voxel_mesher_mesh_volume (mesher, vol, NULL, tr);
		g_assert_cmpfloat_with_epsilon (area (tr), 10.0 + 6.0, 1e-9);
	}
	/* cutout leaves show the faces between them */
	{
		g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (2, 1, 1);
		g_autoptr(LrgVoxelMeshData) op = lrg_voxel_mesh_data_new ();

		lrg_voxel_volume_set (vol, 0, 0, 0, b.leaves);
		lrg_voxel_volume_set (vol, 1, 0, 0, b.leaves);
		lrg_voxel_mesher_mesh_volume (mesher, vol, op, NULL);
		g_assert_cmpfloat_with_epsilon (area (op), 12.0, 1e-9);
	}
	/* an unknown id draws as opaque magenta */
	{
		g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (1, 1, 1);
		g_autoptr(LrgVoxelMeshData) op = lrg_voxel_mesh_data_new ();

		lrg_voxel_volume_set (vol, 0, 0, 0, 999);
		lrg_voxel_mesher_mesh_volume (mesher, vol, op, NULL);
		g_assert_cmpuint (lrg_voxel_mesh_data_get_colors (op, NULL)[1], ==, 0);
		g_assert_cmpuint (lrg_voxel_mesh_data_get_colors (op, NULL)[2], ==, 255);
	}
	blocks_clear (&b);
}

/* brightness:
 * Red channel of vertex @i. */
static guint
brightness (LrgVoxelMeshData *m,
            guint             i)
{
	return lrg_voxel_mesh_data_get_colors (m, NULL)[i * 4];
}

static void
test_ambient_occlusion (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (5, 3, 5);
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	const gfloat  *p;
	const gfloat  *nrm;
	const guint32 *idx;
	guint n_idx;
	guint q;
	guint darkest = 255;

	blocks_init (&b);
	mesher = lrg_voxel_mesher_new (b.reg);
	lrg_voxel_mesher_set_greedy (mesher, FALSE);

	/* a floor with a wall along one edge and a pillar in the corner */
	lrg_voxel_volume_fill_box (vol, 0, 0, 0, 4, 0, 4, b.stone);
	lrg_voxel_volume_fill_box (vol, 0, 1, 0, 4, 1, 0, b.stone);
	lrg_voxel_volume_fill_box (vol, 0, 1, 0, 0, 1, 4, b.stone);
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	p = lrg_voxel_mesh_data_get_positions (m, NULL);
	nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	idx = lrg_voxel_mesh_data_get_indices (m, &n_idx);

	/*
	 * Every quad (6 indices) obeys the diagonal rule: the shared edge joins
	 * the brighter pair of corners.
	 */
	for (q = 0; q + 5 < n_idx; q += 6)
	{
		guint32 base = MIN (MIN (MIN (idx[q], idx[q + 1]), MIN (idx[q + 2], idx[q + 3])),
		                    MIN (idx[q + 4], idx[q + 5]));
		guint   corner[4];
		guint   shared_a;
		guint   shared_b;
		guint   k;

		for (k = 0; k < 4; k++)
			corner[k] = brightness (m, base + k);
		/* the two triangles share indices q+0 and q+2 in both orders we emit */
		shared_a = idx[q] - base;
		shared_b = idx[q + 2] - base;
		g_assert_cmpuint (corner[shared_a] + corner[shared_b], >=,
		                  corner[(shared_a + 1) % 4] + corner[(shared_a + 3) % 4]);
	}

	/* the floor's top face in the inside corner is darker than in the open */
	for (q = 0; q < lrg_voxel_mesh_data_get_vertex_count (m); q++)
		if (nrm[q * 3 + 1] > 0.5f && p[q * 3 + 1] == 1.0f && p[q * 3] == 1.0f && p[q * 3 + 2] == 1.0f)
			darkest = MIN (darkest, brightness (m, q));
	g_assert_cmpuint (darkest, <, 200);
	for (q = 0; q < lrg_voxel_mesh_data_get_vertex_count (m); q++)
		if (nrm[q * 3 + 1] > 0.5f && p[q * 3 + 1] == 1.0f && p[q * 3] == 5.0f && p[q * 3 + 2] == 5.0f)
			g_assert_cmpuint (brightness (m, q), ==, 200);

	/* without occlusion every vertex is full brightness */
	lrg_voxel_mesher_set_ambient_occlusion (mesher, FALSE);
	g_assert_false (lrg_voxel_mesher_get_ambient_occlusion (mesher));
	lrg_voxel_mesh_data_clear (m);
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	for (q = 0; q < lrg_voxel_mesh_data_get_vertex_count (m); q++)
		g_assert_cmpuint (brightness (m, q), ==, 200);
	lrg_voxel_mesher_set_ao_strength (mesher, 3.0f);
	g_assert_cmpfloat (lrg_voxel_mesher_get_ao_strength (mesher), ==, 1.0f);
	blocks_clear (&b);
}

static void
test_light_and_shading (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelWorld)    world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMeshData) lit = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) dark = lrg_voxel_mesh_data_new ();
	LrgVoxelChunk *chunk;
	guint8 *light;
	guint i;

	blocks_init (&b);
	lrg_voxel_world_set_registry (world, b.reg);
	mesher = lrg_voxel_mesher_new (b.reg);
	lrg_voxel_world_set_voxel (world, 5, 5, 5, b.stone);

	/* never lit: full sky light, colours untouched */
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, lit, NULL);
	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (lit); i++)
		g_assert_cmpuint (brightness (lit, i), ==, 200);

	/* a lit chunk with no light anywhere: the floor */
	chunk = lrg_voxel_world_get_chunk (world, 0, 0, 0);
	light = lrg_voxel_chunk_get_light_data (chunk);
	memset (light, 0, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, dark, NULL);
	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (dark); i++)
		g_assert_cmpuint (brightness (dark, i), ==, (guint) lrintf (200 * 0.08f));

	/* block light 15 beside one face only, flat lighting: that face is full */
	light[lrg_voxel_chunk_index (6, 5, 5)] = 0x0f;
	lrg_voxel_mesher_set_smooth_lighting (mesher, FALSE);
	g_assert_false (lrg_voxel_mesher_get_smooth_lighting (mesher));
	lrg_voxel_mesh_data_clear (dark);
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, dark, NULL);
	{
		const gfloat *nrm = lrg_voxel_mesh_data_get_normals (dark, NULL);
		guint bright = 0;

		for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (dark); i++)
			if (brightness (dark, i) == 200)
			{
				g_assert_cmpfloat (nrm[i * 3], ==, 1.0f);
				bright++;
			}
		g_assert_cmpuint (bright, ==, 4);
	}

	/* face shading: top brighter than sides brighter than bottom */
	{
		g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (1, 1, 1);
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
		const gfloat *nrm;
		guint top = 0;
		guint bottom = 0;
		guint side = 0;

		lrg_voxel_volume_set (vol, 0, 0, 0, b.stone);
		lrg_voxel_mesher_set_face_shading (mesher, TRUE);
		g_assert_true (lrg_voxel_mesher_get_face_shading (mesher));
		lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
		nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
		for (i = 0; i < 24; i++)
		{
			if (nrm[i * 3 + 1] > 0.5f)
				top = brightness (m, i);
			else if (nrm[i * 3 + 1] < -0.5f)
				bottom = brightness (m, i);
			else
				side = MAX (side, brightness (m, i));
		}
		g_assert_cmpuint (top, >, side);
		g_assert_cmpuint (side, >, bottom);
	}
	lrg_voxel_mesher_set_min_light (mesher, 0.5f);
	g_assert_cmpfloat (lrg_voxel_mesher_get_min_light (mesher), ==, 0.5f);
	blocks_clear (&b);
}

static void
test_atlas (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (3, 1, 1);
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	const gfloat *uv;
	const gfloat *pos;
	const gfloat *nrm;
	guint dirt_tops = 0;
	guint q;

	blocks_init (&b);
	lrg_voxel_block_registry_set_atlas (b.reg, "blocks.png", 4, 2);
	lrg_voxel_block_registry_set_tile (b.reg, b.dirt, LRG_VOXEL_FACE_NONE, 5);
	mesher = lrg_voxel_mesher_new (b.reg);
	lrg_voxel_volume_set (vol, 0, 0, 0, b.dirt);
	lrg_voxel_volume_set (vol, 1, 0, 0, b.dirt);
	lrg_voxel_volume_set (vol, 2, 0, 0, b.stone);
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	uv = lrg_voxel_mesh_data_get_texcoords (m, NULL);
	pos = lrg_voxel_mesh_data_get_positions (m, NULL);
	nrm = lrg_voxel_mesh_data_get_normals (m, NULL);

	/*
	 * Quads are four consecutive vertices. The cell behind a quad is its
	 * centre minus half the normal. Tile 5 of a 4 x 2 atlas (3 rows with
	 * the appended white row) is column 1, row 1: u in (0.25, 0.5), v in
	 * (1/3, 2/3). Stone has no tile: the centre of the white tile, column
	 * 0 of row 2. Textured faces never merge: the dirt tops are 2 quads.
	 */
	for (q = 0; q < lrg_voxel_mesh_data_get_vertex_count (m); q += 4)
	{
		gfloat cx = 0.0f;
		guint  k;

		for (k = 0; k < 4; k++)
			cx += pos[(q + k) * 3] / 4.0f;
		cx -= nrm[q * 3] * 0.5f;
		for (k = 0; k < 4; k++)
		{
			const gfloat *t = uv + (q + k) * 2;

			if (cx < 2.0f)
			{
				g_assert_cmpfloat (t[0], >, 0.25f);
				g_assert_cmpfloat (t[0], <, 0.5f);
				g_assert_cmpfloat (t[1], >, 1.0f / 3.0f);
				g_assert_cmpfloat (t[1], <, 2.0f / 3.0f);
			}
			else
			{
				g_assert_cmpfloat_with_epsilon (t[0], 0.125f, 1e-6);
				g_assert_cmpfloat_with_epsilon (t[1], 2.5f / 3.0f, 1e-6);
			}
		}
		if (cx < 2.0f && nrm[q * 3 + 1] > 0.5f)
			dirt_tops++;
	}
	g_assert_cmpuint (dirt_tops, ==, 2);
	blocks_clear (&b);
}

/* test_texture_array:
 * In texture-array mode textured faces carry tile-unit UVs and their tile
 * as the layer, untextured faces the white layer (tiles-x x tiles-y),
 * and textured faces merge: a 3 x 3 dirt top is one quad whose UVs span
 * 3 tiles. The mesh stays closed (volume = solid count). */
static void
test_texture_array (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (4, 1, 3);
	g_autoptr(LrgVoxelMeshData) atlas = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	const gfloat *uv;
	const gfloat *pos;
	const gfloat *nrm;
	const gfloat *layer;
	guint n_layers;
	guint tops = 0;
	guint q;
	gint  x;
	gint  z;

	blocks_init (&b);
	lrg_voxel_block_registry_set_atlas (b.reg, "blocks.png", 4, 2);
	lrg_voxel_block_registry_set_tile (b.reg, b.dirt, LRG_VOXEL_FACE_NONE, 5);
	mesher = lrg_voxel_mesher_new (b.reg);
	g_assert_false (lrg_voxel_mesher_get_texture_array (mesher));
	for (z = 0; z < 3; z++)
		for (x = 0; x < 4; x++)
			lrg_voxel_volume_set (vol, x, 0, z, x < 3 ? b.dirt : b.stone);

	/* the atlas mesh: no layers, one quad per textured face */
	lrg_voxel_mesher_mesh_volume (mesher, vol, atlas, NULL);
	g_assert_false (lrg_voxel_mesh_data_has_layers (atlas));

	lrg_voxel_mesher_set_texture_array (mesher, TRUE);
	g_assert_true (lrg_voxel_mesher_get_texture_array (mesher));
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	g_assert_true (lrg_voxel_mesh_data_has_layers (m));
	g_assert_cmpfloat_with_epsilon (signed_volume (m), 12.0, 1e-4);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), <,
	                  lrg_voxel_mesh_data_get_vertex_count (atlas));

	uv = lrg_voxel_mesh_data_get_texcoords (m, NULL);
	pos = lrg_voxel_mesh_data_get_positions (m, NULL);
	nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	layer = lrg_voxel_mesh_data_get_layers (m, &n_layers);
	g_assert_cmpuint (n_layers, ==, lrg_voxel_mesh_data_get_vertex_count (m));
	for (q = 0; q < n_layers; q += 4)
	{
		gfloat cx = 0.0f;
		gfloat umin = G_MAXFLOAT;
		gfloat umax = -G_MAXFLOAT;
		gfloat vmin = G_MAXFLOAT;
		gfloat vmax = -G_MAXFLOAT;
		guint  k;

		for (k = 0; k < 4; k++)
		{
			cx += pos[(q + k) * 3] / 4.0f;
			umin = MIN (umin, uv[(q + k) * 2]);
			umax = MAX (umax, uv[(q + k) * 2]);
			vmin = MIN (vmin, uv[(q + k) * 2 + 1]);
			vmax = MAX (vmax, uv[(q + k) * 2 + 1]);
			/* one layer per quad */
			g_assert_cmpfloat (layer[q + k], ==, layer[q]);
		}
		cx -= nrm[q * 3] * 0.5f;
		if (cx < 3.0f)
		{
			/* dirt: tile 5, UVs span the merged quad in tile units */
			g_assert_cmpfloat (layer[q], ==, 5.0f);
			if (nrm[q * 3 + 1] > 0.5f)
			{
				tops++;
				g_assert_cmpfloat_with_epsilon (umax - umin, 3.0f, 1e-6);
				g_assert_cmpfloat_with_epsilon (vmax - vmin, 3.0f, 1e-6);
			}
		}
		else
		{
			/* stone has no tile: the white layer, 4 x 2 = 8 */
			g_assert_cmpfloat (layer[q], ==, 8.0f);
		}
	}
	g_assert_cmpuint (tops, ==, 1);
	blocks_clear (&b);
}

/* count_tris:
 * Triangles of a mesh (0 for NULL). */
static guint
count_tris (LrgVoxelMeshData *m)
{
	return (m != NULL) ? lrg_voxel_mesh_data_get_index_count (m) / 3 : 0;
}

/* assert_cross_quads:
 * Every vertex of @m lies on a diagonal of cell (@x, @y, @z), every
 * normal is horizontal and unit, and every triangle winds
 * counter-clockwise seen from its vertices' normal (front facing). */
static void
assert_cross_quads (LrgVoxelMeshData *m,
                    gint              x,
                    gint              y,
                    gint              z)
{
	const gfloat  *p = lrg_voxel_mesh_data_get_positions (m, NULL);
	const gfloat  *nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	guint          n;
	const guint32 *idx = lrg_voxel_mesh_data_get_indices (m, &n);
	guint          i;

	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (m); i++)
	{
		gfloat fx = p[i * 3] - (gfloat) x;
		gfloat fy = p[i * 3 + 1] - (gfloat) y;
		gfloat fz = p[i * 3 + 2] - (gfloat) z;

		g_assert_true (fx == 0.0f || fx == 1.0f);
		g_assert_true (fy == 0.0f || fy == 1.0f);
		g_assert_true (fz == 0.0f || fz == 1.0f);
		g_assert_cmpfloat (nrm[i * 3 + 1], ==, 0.0f);
		g_assert_cmpfloat_with_epsilon (nrm[i * 3] * nrm[i * 3] + nrm[i * 3 + 2] * nrm[i * 3 + 2], 1.0, 1e-5);
	}
	for (i = 0; i + 2 < n; i += 3)
	{
		const gfloat *a = p + idx[i] * 3;
		const gfloat *b = p + idx[i + 1] * 3;
		const gfloat *c = p + idx[i + 2] * 3;
		const gfloat *nv = nrm + idx[i] * 3;
		gfloat u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gfloat v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		gfloat g[3];

		g[0] = u[1] * v[2] - u[2] * v[1];
		g[1] = u[2] * v[0] - u[0] * v[2];
		g[2] = u[0] * v[1] - u[1] * v[0];
		g_assert_cmpfloat (g[0] * nv[0] + g[1] * nv[1] + g[2] * nv[2], >, 0.0f);
	}
}

/* test_cross_block:
 * A cross block (0.23) is two double-sided diagonal quads (8 triangles)
 * in the opaque mesh, untouched by light, never merged, never hiding or
 * darkening a neighbour (whatever its mode), routed to the transparent
 * mesh when blended and to nothing when invisible, and shows its side
 * tile in atlas and texture-array mode, including tiles of an 8 x 16
 * atlas past 64. */
static void
test_cross_block (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher) mesher = NULL;
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (4, 3, 3);
	guint16 plant;

	blocks_init (&b);
	plant = lrg_voxel_block_registry_add (b.reg, "poppy", NULL);
	lrg_voxel_block_registry_set_render_mode (b.reg, plant, LRG_VOXEL_RENDER_CUTOUT);
	lrg_voxel_block_registry_set_shape (b.reg, plant, LRG_VOXEL_SHAPE_CROSS);
	lrg_voxel_block_registry_set_color (b.reg, plant, 50, 220, 50, 255);
	mesher = lrg_voxel_mesher_new (b.reg);

	/* alone: 2 planes x 2 sides, full colour, front facing both ways */
	lrg_voxel_volume_set (vol, 1, 1, 1, plant);
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
		g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();
		const guint8 *col;
		guint i;

		lrg_voxel_mesher_mesh_volume (mesher, vol, m, t);
		g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 16);
		g_assert_cmpuint (count_tris (m), ==, 8);
		g_assert_true (lrg_voxel_mesh_data_is_empty (t));
		g_assert_cmpfloat_with_epsilon (area (m), 4.0 * G_SQRT2, 1e-5);
		/* both sides of a sheet: the enclosed volume cancels */
		g_assert_cmpfloat_with_epsilon (signed_volume (m), 0.0, 1e-5);
		assert_cross_quads (m, 1, 1, 1);
		col = lrg_voxel_mesh_data_get_colors (m, NULL);
		for (i = 0; i < 16; i++)
			g_assert_cmpuint (col[i * 4 + 1], ==, 220);
	}

	/* next to stone: the stone keeps all six faces and its full colour;
	 * the same with a (misconfigured) opaque-mode plant */
	lrg_voxel_volume_set (vol, 2, 1, 1, b.stone);
	{
		guint pass;

		for (pass = 0; pass < 2; pass++)
		{
			g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
			const guint8 *col;
			const gfloat *p;
			guint i;

			lrg_voxel_block_registry_set_render_mode (b.reg, plant, (pass == 0) ? LRG_VOXEL_RENDER_CUTOUT
			                                                                    : LRG_VOXEL_RENDER_OPAQUE);
			lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
			g_assert_cmpuint (count_tris (m), ==, 12 + 8);
			g_assert_cmpfloat_with_epsilon (area (m), 6.0 + 4.0 * G_SQRT2, 1e-5);
			col = lrg_voxel_mesh_data_get_colors (m, NULL);
			p = lrg_voxel_mesh_data_get_positions (m, NULL);
			for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (m); i++)
				if (col[i * 4 + 1] != 220)
				{
					/* a stone vertex: no occlusion from the plant */
					g_assert_cmpfloat (p[i * 3], >=, 2.0f);
					g_assert_cmpuint (col[i * 4], ==, 200);
				}
		}
		lrg_voxel_block_registry_set_render_mode (b.reg, plant, LRG_VOXEL_RENDER_CUTOUT);
	}

	/* two plants side by side never merge */
	lrg_voxel_volume_set (vol, 2, 1, 1, plant);
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

		lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
		g_assert_cmpuint (count_tris (m), ==, 16);
	}
	lrg_voxel_volume_set (vol, 2, 1, 1, LRG_VOXEL_AIR);

	/* blended plants go to the transparent mesh, invisible ones nowhere */
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
		g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();

		lrg_voxel_block_registry_set_render_mode (b.reg, plant, LRG_VOXEL_RENDER_TRANSPARENT);
		lrg_voxel_mesher_mesh_volume (mesher, vol, m, t);
		g_assert_cmpuint (count_tris (m), ==, 0);
		g_assert_cmpuint (count_tris (t), ==, 8);
		lrg_voxel_mesh_data_clear (t);
		lrg_voxel_block_registry_set_render_mode (b.reg, plant, LRG_VOXEL_RENDER_INVISIBLE);
		lrg_voxel_mesher_mesh_volume (mesher, vol, m, t);
		g_assert_true (lrg_voxel_mesh_data_is_empty (m));
		g_assert_true (lrg_voxel_mesh_data_is_empty (t));
		lrg_voxel_block_registry_set_render_mode (b.reg, plant, LRG_VOXEL_RENDER_CUTOUT);
	}

	/* an 8 x 16 atlas: the side tile (100, past the first 64), not the top */
	lrg_voxel_block_registry_set_atlas (b.reg, "blocks.png", 8, 16);
	lrg_voxel_block_registry_set_tile (b.reg, plant, LRG_VOXEL_FACE_NONE, 100);
	lrg_voxel_block_registry_set_tile (b.reg, plant, LRG_VOXEL_FACE_POS_Y, 3);
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
		const gfloat *uv;
		guint i;

		lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
		g_assert_cmpuint (count_tris (m), ==, 8);
		g_assert_false (lrg_voxel_mesh_data_has_layers (m));
		uv = lrg_voxel_mesh_data_get_texcoords (m, NULL);
		for (i = 0; i < 16; i++)
		{
			/* tile 100: column 4 of 8, row 12 of 16 + the white row */
			g_assert_cmpfloat (uv[i * 2], >, 4.0f / 8.0f);
			g_assert_cmpfloat (uv[i * 2], <, 5.0f / 8.0f);
			g_assert_cmpfloat (uv[i * 2 + 1], >, 12.0f / 17.0f);
			g_assert_cmpfloat (uv[i * 2 + 1], <, 13.0f / 17.0f);
		}
	}
	lrg_voxel_mesher_set_texture_array (mesher, TRUE);
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
		const gfloat *uv;
		const gfloat *layer;
		guint n_layers;
		guint i;

		lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
		g_assert_cmpuint (count_tris (m), ==, 8);
		assert_cross_quads (m, 1, 1, 1);
		layer = lrg_voxel_mesh_data_get_layers (m, &n_layers);
		uv = lrg_voxel_mesh_data_get_texcoords (m, NULL);
		g_assert_cmpuint (n_layers, ==, 16);
		for (i = 0; i < 16; i++)
		{
			g_assert_cmpfloat (layer[i], ==, 100.0f);
			g_assert_true (uv[i * 2] == 0.0f || uv[i * 2] == 1.0f);
			g_assert_true (uv[i * 2 + 1] == 0.0f || uv[i * 2 + 1] == 1.0f);
		}

		/* without a side tile: the colour on the white layer (8 x 16) */
		lrg_voxel_block_registry_set_tile (b.reg, plant, LRG_VOXEL_FACE_NONE, LRG_VOXEL_BLOCK_NO_TILE);
		lrg_voxel_mesh_data_clear (m);
		lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
		layer = lrg_voxel_mesh_data_get_layers (m, &n_layers);
		g_assert_cmpuint (count_tris (m), ==, 8);
		for (i = 0; i < n_layers; i++)
			g_assert_cmpfloat (layer[i], ==, 128.0f);
	}
	blocks_clear (&b);
}

/* test_cross_variants_and_light:
 * In a world, a cross block's state variant picks its looks (a crop's
 * growth stage) while its shape keeps it a cross, and its colour is
 * scaled by its own cell's light. */
static void
test_cross_variants_and_light (void)
{
	g_autoptr(LrgVoxelWorld)    world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (world);
	const guint8 *col;
	guint16 wheat;
	guint16 ripe;
	guint   i;

	wheat = lrg_voxel_block_registry_add (reg, "wheat", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, wheat, LRG_VOXEL_RENDER_CUTOUT);
	lrg_voxel_block_registry_set_shape (reg, wheat, LRG_VOXEL_SHAPE_CROSS);
	lrg_voxel_block_registry_set_color (reg, wheat, 40, 200, 40, 255);
	ripe = lrg_voxel_block_registry_add (reg, "wheat_ripe", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, ripe, LRG_VOXEL_RENDER_CUTOUT);
	lrg_voxel_block_registry_set_shape (reg, ripe, LRG_VOXEL_SHAPE_CROSS);
	lrg_voxel_block_registry_set_color (reg, ripe, 220, 200, 40, 255);
	lrg_voxel_block_registry_set_variant (reg, wheat, 7, ripe);
	mesher = lrg_voxel_mesher_new (reg);

	lrg_voxel_world_set_voxel (world, 5, 5, 5, wheat);
	lrg_voxel_world_set_state (world, 5, 5, 5, 7);
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL);
	g_assert_cmpuint (count_tris (m), ==, 8);
	assert_cross_quads (m, 5, 5, 5);
	col = lrg_voxel_mesh_data_get_colors (m, NULL);
	for (i = 0; i < 16; i++)
		g_assert_cmpuint (col[i * 4], ==, 220);

	/* its own light: a dark cell darkens the whole plant evenly */
	lrg_voxel_chunk_set_light (lrg_voxel_world_get_chunk (world, 0, 0, 0), 5, 5, 5, 0x00);
	lrg_voxel_mesh_data_clear (m);
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL);
	col = lrg_voxel_mesh_data_get_colors (m, NULL);
	for (i = 0; i < 16; i++)
	{
		g_assert_cmpuint (col[i * 4], <, 220 / 4);
		g_assert_cmpuint (col[i * 4], ==, col[0]);
	}
}

/* test_mesh_data_scrolls:
 * Scrolls (0.27) appear with the first scrolled vertex (earlier ones
 * stand still), pad unscrolled parts on append, survive split, and
 * change the checksum. */
static void
test_mesh_data_scrolls (void)
{
	g_autoptr(LrgVoxelMeshData) a = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) b = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) both = lrg_voxel_mesh_data_new ();
	g_autoptr(GPtrArray) parts = NULL;
	const gfloat *sc;
	guint64 before;
	guint n;
	guint i;
	guint total = 0;

	lrg_voxel_mesh_data_add_vertex_layered (a, 0, 0, 0, 0, 1, 0, 0, 0, 3.0f, 255, 255, 255, 255);
	g_assert_false (lrg_voxel_mesh_data_has_scrolls (a));
	g_assert_null (lrg_voxel_mesh_data_get_scrolls (a, &n));
	g_assert_cmpuint (n, ==, 0);
	before = lrg_voxel_mesh_data_checksum (a);
	lrg_voxel_mesh_data_add_vertex_scrolled (a, 1, 0, 0, 0, 1, 0, 1, 0, 3.0f, 1.5f, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_vertex_layered (a, 1, 0, 1, 0, 1, 0, 1, 1, 3.0f, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_triangle (a, 0, 1, 2);
	g_assert_true (lrg_voxel_mesh_data_has_scrolls (a));
	sc = lrg_voxel_mesh_data_get_scrolls (a, &n);
	g_assert_cmpuint (n, ==, 3);
	g_assert_cmpfloat (sc[0], ==, 0.0f);
	g_assert_cmpfloat (sc[1], ==, 1.5f);
	g_assert_cmpfloat (sc[2], ==, 0.0f);
	g_assert_cmpfloat (lrg_voxel_mesh_data_get_layers (a, NULL)[1], ==, 3.0f);

	/* the same geometry unscrolled hashes differently */
	lrg_voxel_mesh_data_add_vertex_layered (b, 0, 0, 0, 0, 1, 0, 0, 0, 3.0f, 255, 255, 255, 255);
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (b), ==, before);
	lrg_voxel_mesh_data_add_vertex_layered (b, 1, 0, 0, 0, 1, 0, 1, 0, 3.0f, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_vertex_layered (b, 1, 0, 1, 0, 1, 0, 1, 1, 3.0f, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_triangle (b, 0, 1, 2);
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (b), !=, lrg_voxel_mesh_data_checksum (a));

	/* append pads the unscrolled part with 0 */
	lrg_voxel_mesh_data_append (both, b, 0, 0, 0);
	g_assert_false (lrg_voxel_mesh_data_has_scrolls (both));
	lrg_voxel_mesh_data_append (both, a, 0, 0, 0);
	lrg_voxel_mesh_data_append (both, b, 0, 0, 0);
	sc = lrg_voxel_mesh_data_get_scrolls (both, &n);
	g_assert_cmpuint (n, ==, 9);
	g_assert_cmpfloat (sc[1], ==, 0.0f);
	g_assert_cmpfloat (sc[4], ==, 1.5f);
	g_assert_cmpfloat (sc[7], ==, 0.0f);

	/* split into parts keeps them */
	parts = lrg_voxel_mesh_data_split (both, 3);
	for (i = 0; i < parts->len; i++)
	{
		LrgVoxelMeshData *p = g_ptr_array_index (parts, i);

		if (lrg_voxel_mesh_data_has_scrolls (p))
		{
			const gfloat *ps = lrg_voxel_mesh_data_get_scrolls (p, &n);
			guint j;

			for (j = 0; j < n; j++)
				if (ps[j] == 1.5f)
					total++;
		}
	}
	g_assert_cmpuint (total, ==, 1);

	/* clear forgets them */
	lrg_voxel_mesh_data_clear (both);
	g_assert_false (lrg_voxel_mesh_data_has_scrolls (both));
}

/* test_fluid_scrolls:
 * Fluid quads (texture-array mode) carry scrolls: a flowing surface its
 * fluid's current, a still one a slow drift, a falling column's sides
 * twice the current downwards (negative); in atlas mode nothing
 * scrolls. Speeds are whole sixteenths. */
static void
test_fluid_scrolls (void)
{
	g_autoptr(LrgVoxelWorld)    w = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher)   m = NULL;
	g_autoptr(LrgVoxelMeshData) o = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-scroll-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (dir, "atlas.png", NULL);
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (w);
	LrgVoxelFluidParams p;
	guint16 water;
	const gfloat *sc;
	const gfloat *pos;
	guint n;
	guint i;
	gboolean flow = FALSE;
	gboolean still = FALSE;
	gboolean pour = FALSE;

	/* the mesher only needs an atlas named (it never loads the image):
	 * the fluid needs a tile to scroll */
	g_assert_true (g_file_set_contents (path, "", 0, NULL));
	water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_fluid_params_init (&p);
	p.current = 1.53;   /* rounds to 1.5 (24/16); twice it, 3.06, to 49/16 */
	lrg_voxel_block_registry_set_fluid (reg, water, &p);
	lrg_voxel_block_registry_set_atlas (reg, path, 1, 1);
	lrg_voxel_block_registry_set_tile (reg, water, LRG_VOXEL_FACE_NONE, 0);
	/* flowing east at x 0, still at x 4, a falling column at x 8 */
	lrg_voxel_world_set_voxel_full (w, 0, 1, 0, water,
	                                lrg_voxel_fluid_state_new (600, LRG_VOXEL_FLUID_FLOW_POS_X, FALSE));
	lrg_voxel_world_set_voxel_full (w, 4, 1, 0, water,
	                                lrg_voxel_fluid_state_new (600, LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
	lrg_voxel_world_set_voxel_full (w, 8, 5, 0, water,
	                                lrg_voxel_fluid_state_new (300, LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
	m = lrg_voxel_mesher_new (reg);
	lrg_voxel_mesher_set_texture_array (m, TRUE);
	g_assert_true (lrg_voxel_mesher_mesh_chunk (m, w, 0, 0, 0, o, t));
	sc = lrg_voxel_mesh_data_get_scrolls (t, &n);
	g_assert_nonnull (sc);
	pos = lrg_voxel_mesh_data_get_positions (t, NULL);
	for (i = 0; i < n; i++)
	{
		gfloat x = pos[i * 3];

		/* every scroll is a whole sixteenth */
		g_assert_cmpfloat (fabsf (sc[i] * 16.0f - roundf (sc[i] * 16.0f)), <, 1e-5f);
		if (x < 1.5f && sc[i] != 0.0f)
		{
			g_assert_cmpfloat (sc[i], ==, 24.0f / 16.0f);
			flow = TRUE;
		}
		else if (x > 3.5f && x < 5.5f && sc[i] != 0.0f)
		{
			g_assert_cmpfloat (sc[i], ==, 1.0f / 16.0f);
			still = TRUE;
		}
		else if (x > 7.5f && sc[i] < 0.0f)
		{
			g_assert_cmpfloat (sc[i], ==, -49.0f / 16.0f);
			pour = TRUE;
		}
	}
	g_assert_true (flow);
	g_assert_true (still);
	g_assert_true (pour);

	/* the atlas path cannot wrap a tile: nothing scrolls */
	lrg_voxel_mesh_data_clear (o);
	lrg_voxel_mesh_data_clear (t);
	lrg_voxel_mesher_set_texture_array (m, FALSE);
	g_assert_true (lrg_voxel_mesher_mesh_chunk (m, w, 0, 0, 0, o, t));
	g_assert_false (lrg_voxel_mesh_data_has_scrolls (t));
	g_remove (path);
	g_rmdir (dir);
}

/* count_emitters:
 * How many emitters of @kind @mesh holds; the last one in *@out. */
static guint
count_emitters (LrgVoxelMeshData          *mesh,
                LrgVoxelFluidEmitterKind   kind,
                LrgVoxelFluidEmitter      *out)
{
	const LrgVoxelFluidEmitter *list;
	guint n = 0;
	guint i;
	guint found = 0;

	list = lrg_voxel_mesh_data_get_fluid_emitters (mesh, &n);
	for (i = 0; i < n; i++)
		if (list[i].kind == kind)
		{
			found++;
			if (out != NULL)
				*out = list[i];
		}
	return found;
}

/* test_fluid_emitters:
 * 0.28: the mesher records where fluid moves. A column falling onto
 * stone ends in one impact at its foot, one falling into a pool in one
 * splash at the pool's surface, one falling into the open in nothing; a
 * surface running +X gives a flow at its mean height with its current;
 * still fluid gives nothing. */
static void
test_fluid_emitters (void)
{
	g_autoptr(LrgVoxelWorld)    w = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher)   m = NULL;
	g_autoptr(LrgVoxelMeshData) o = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (w);
	LrgVoxelFluidParams p;
	LrgVoxelFluidEmitter em;
	guint16 stone;
	guint16 water;
	guint   n = 0;

	stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_fluid_params_init (&p);
	p.current = 1.25;
	lrg_voxel_block_registry_set_fluid (reg, water, &p);

	/* onto stone: two falling cells over (2, 4, 2) */
	lrg_voxel_world_set_voxel (w, 2, 4, 2, stone);
	lrg_voxel_world_set_voxel_full (w, 2, 5, 2, water,
	                                lrg_voxel_fluid_state_new (800, LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
	lrg_voxel_world_set_voxel_full (w, 2, 6, 2, water,
	                                lrg_voxel_fluid_state_new (800, LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
	/* into a full pool cell at (8, 4, 2) */
	lrg_voxel_world_set_voxel_full (w, 8, 4, 2, water,
	                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL, LRG_VOXEL_FLUID_FLOW_NONE,
	                                                           FALSE));
	lrg_voxel_world_set_voxel_full (w, 8, 5, 2, water,
	                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL, LRG_VOXEL_FLUID_FLOW_DOWN,
	                                                           FALSE));
	/* into the open */
	lrg_voxel_world_set_voxel_full (w, 12, 5, 2, water,
	                                lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
	/* running +X, and still */
	lrg_voxel_world_set_voxel_full (w, 16, 1, 2, water,
	                                lrg_voxel_fluid_state_new (600, LRG_VOXEL_FLUID_FLOW_POS_X, FALSE));
	lrg_voxel_world_set_voxel_full (w, 20, 1, 2, water,
	                                lrg_voxel_fluid_state_new (600, LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
	m = lrg_voxel_mesher_new (reg);
	g_assert_true (lrg_voxel_mesher_mesh_chunk (m, w, 0, 0, 0, o, t));

	/* the emitters go with the fluid's mesh (liquid: the transparent one) */
	g_assert_null (lrg_voxel_mesh_data_get_fluid_emitters (o, NULL));
	g_assert_nonnull (lrg_voxel_mesh_data_get_fluid_emitters (t, &n));
	g_assert_cmpuint (n, ==, 3);

	g_assert_cmpuint (count_emitters (t, LRG_VOXEL_FLUID_EMITTER_IMPACT, &em), ==, 1);
	g_assert_cmpfloat (em.x, ==, 2.5);
	g_assert_cmpfloat (em.y, ==, 5.0);
	g_assert_cmpfloat (em.z, ==, 2.5);
	g_assert_cmpuint (em.block, ==, water);
	g_assert_cmpfloat (fabsf (em.strength - 0.8f), <, 1e-6f);

	g_assert_cmpuint (count_emitters (t, LRG_VOXEL_FLUID_EMITTER_SPLASH, &em), ==, 1);
	g_assert_cmpfloat (em.x, ==, 8.5);
	g_assert_cmpfloat (fabs (em.y - 4.92), <, 1e-5);
	g_assert_cmpfloat (em.strength, ==, 1.0f);

	g_assert_cmpuint (count_emitters (t, LRG_VOXEL_FLUID_EMITTER_FLOW, &em), ==, 1);
	g_assert_cmpfloat (em.x, ==, 16.5);
	g_assert_cmpfloat (em.y, >, 1.0);
	g_assert_cmpfloat (em.y, <, 1.7);
	g_assert_cmpfloat (em.strength, ==, 1.25f);
	g_assert_cmpfloat (em.flow_x, ==, 1.0f);
	g_assert_cmpfloat (em.flow_z, ==, 0.0f);
}

/* test_mesh_data_emitters:
 * Emitters are kept in order, move with append and transform, take part
 * in the checksum (meshes without any keep theirs) and go with clear,
 * and never make a mesh non-empty. */
static void
test_mesh_data_emitters (void)
{
	g_autoptr(LrgVoxelMeshData) a = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) b = lrg_voxel_mesh_data_new ();
	LrgVoxelFluidEmitter em;
	const LrgVoxelFluidEmitter *list;
	guint64 plain;
	guint n = 99;

	g_assert_null (lrg_voxel_mesh_data_get_fluid_emitters (a, &n));
	g_assert_cmpuint (n, ==, 0);
	plain = lrg_voxel_mesh_data_checksum (a);
	memset (&em, 0, sizeof (em));
	em.kind = LRG_VOXEL_FLUID_EMITTER_SPLASH;
	em.block = 3;
	em.x = 1.0;
	em.y = 2.0;
	em.z = 3.0;
	em.strength = 0.5f;
	lrg_voxel_mesh_data_add_fluid_emitter (a, &em);
	g_assert_true (lrg_voxel_mesh_data_is_empty (a));
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (a), !=, plain);

	/* append moves them by the offset */
	lrg_voxel_mesh_data_append (b, a, 10.0f, 0.0f, -1.0f);
	list = lrg_voxel_mesh_data_get_fluid_emitters (b, &n);
	g_assert_cmpuint (n, ==, 1);
	g_assert_cmpfloat (list[0].x, ==, 11.0);
	g_assert_cmpfloat (list[0].z, ==, 2.0);
	g_assert_cmpuint (list[0].block, ==, 3);
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (b), !=, lrg_voxel_mesh_data_checksum (a));

	/* transform scales and moves them */
	lrg_voxel_mesh_data_transform (a, 2.0f, 1.0f, 0.0f, 0.0f);
	list = lrg_voxel_mesh_data_get_fluid_emitters (a, &n);
	g_assert_cmpfloat (list[0].x, ==, 3.0);
	g_assert_cmpfloat (list[0].y, ==, 4.0);

	lrg_voxel_mesh_data_clear (a);
	g_assert_null (lrg_voxel_mesh_data_get_fluid_emitters (a, NULL));
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (a), ==, plain);
}

/* test_mesh_data_layers:
 * Layers appear with the first layered vertex (earlier ones read 0),
 * survive append (padding unlayered parts) and split, and change the
 * checksum. */
static void
test_mesh_data_layers (void)
{
	g_autoptr(LrgVoxelMeshData) a = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) plain = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) both = lrg_voxel_mesh_data_new ();
	g_autoptr(GPtrArray) parts = NULL;
	const gfloat *l;
	guint n;
	guint i;
	guint total = 0;

	lrg_voxel_mesh_data_add_vertex (a, 0, 0, 0, 0, 1, 0, 0, 0, 255, 255, 255, 255);
	g_assert_null (lrg_voxel_mesh_data_get_layers (a, &n));
	g_assert_cmpuint (n, ==, 0);
	lrg_voxel_mesh_data_add_vertex_layered (a, 1, 0, 0, 0, 1, 0, 1, 0, 7.0f, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_vertex (a, 1, 0, 1, 0, 1, 0, 1, 1, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_triangle (a, 0, 1, 2);
	l = lrg_voxel_mesh_data_get_layers (a, &n);
	g_assert_cmpuint (n, ==, 3);
	g_assert_cmpfloat (l[0], ==, 0.0f);
	g_assert_cmpfloat (l[1], ==, 7.0f);
	g_assert_cmpfloat (l[2], ==, 0.0f);

	/* same geometry without layers: a different checksum */
	lrg_voxel_mesh_data_add_vertex (plain, 0, 0, 0, 0, 1, 0, 0, 0, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_vertex (plain, 1, 0, 0, 0, 1, 0, 1, 0, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_vertex (plain, 1, 0, 1, 0, 1, 0, 1, 1, 255, 255, 255, 255);
	lrg_voxel_mesh_data_add_triangle (plain, 0, 1, 2);
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (plain), !=, lrg_voxel_mesh_data_checksum (a));

	/* append: unlayered first, then layered: the first part pads with 0 */
	lrg_voxel_mesh_data_append (both, plain, 0, 0, 0);
	g_assert_false (lrg_voxel_mesh_data_has_layers (both));
	lrg_voxel_mesh_data_append (both, a, 0, 0, 0);
	l = lrg_voxel_mesh_data_get_layers (both, &n);
	g_assert_cmpuint (n, ==, 6);
	g_assert_cmpfloat (l[1], ==, 0.0f);
	g_assert_cmpfloat (l[4], ==, 7.0f);
	lrg_voxel_mesh_data_append (both, plain, 0, 0, 0);
	l = lrg_voxel_mesh_data_get_layers (both, &n);
	g_assert_cmpuint (n, ==, 9);
	g_assert_cmpfloat (l[7], ==, 0.0f);

	/* split keeps each vertex's layer */
	parts = lrg_voxel_mesh_data_split (both, 3);
	g_assert_cmpuint (parts->len, ==, 3);
	for (i = 0; i < parts->len; i++)
	{
		LrgVoxelMeshData *p = g_ptr_array_index (parts, i);

		l = lrg_voxel_mesh_data_get_layers (p, &n);
		g_assert_cmpuint (n, ==, 3);
		if (i == 1)
			g_assert_cmpfloat (l[1], ==, 7.0f);
		total += n;
	}
	g_assert_cmpuint (total, ==, 9);

	/* clear drops the layers */
	lrg_voxel_mesh_data_clear (both);
	g_assert_false (lrg_voxel_mesh_data_has_layers (both));
}

/* ==========================================================================
 * Surface nets
 * ========================================================================== */

/* sphere_world:
 * A smooth sphere of @radius around (@cx, @cy, @cz) with graded density. */
static void
sphere_world (LrgVoxelWorld *world,
              guint16        id,
              gdouble        cx,
              gdouble        cy,
              gdouble        cz,
              gdouble        radius)
{
	gint x;
	gint y;
	gint z;
	gint r = (gint) ceil (radius) + 2;

	lrg_voxel_world_begin_batch (world);
	for (z = (gint) cz - r; z <= (gint) cz + r; z++)
		for (y = (gint) cy - r; y <= (gint) cy + r; y++)
			for (x = (gint) cx - r; x <= (gint) cx + r; x++)
			{
				gdouble dx = x + 0.5 - cx;
				gdouble dy = y + 0.5 - cy;
				gdouble dz = z + 0.5 - cz;
				gdouble d = radius - sqrt (dx * dx + dy * dy + dz * dz);
				/* signed distance to density: iso 128 at the surface, 64 per voxel */
				gint dens = CLAMP ((gint) lrint (128.0 + 64.0 * d), 0, 255);

				if (dens >= LRG_VOXEL_DENSITY_ISO)
					lrg_voxel_world_set_voxel (world, x, y, z, id);
				if (dens > 0)
					lrg_voxel_world_set_density (world, x, y, z, (guint8) dens);
			}
	lrg_voxel_world_end_batch (world);
}

/* assert_closed:
 * Every undirected edge between position-welded vertices must be used by
 * an even number of triangles: a hole, a gap at a seam or a doubled
 * face leaves an edge with an odd count. (Surface nets is not always
 * manifold: a cell face whose four sample edges all change sign joins
 * two cells by four quads, so even counts above two are allowed.) */
static void
assert_closed (LrgVoxelMeshData *m)
{
	g_autoptr(GHashTable) weld = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GHashTable) edges = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	const gfloat  *p = lrg_voxel_mesh_data_get_positions (m, NULL);
	guint          n;
	const guint32 *idx = lrg_voxel_mesh_data_get_indices (m, &n);
	g_autofree guint *id = g_new (guint, lrg_voxel_mesh_data_get_vertex_count (m));
	GHashTableIter iter;
	gpointer       value;
	guint          next = 1;
	guint          i;

	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (m); i++)
	{
		gchar *key = g_strdup_printf ("%.4f,%.4f,%.4f", p[i * 3], p[i * 3 + 1], p[i * 3 + 2]);
		gpointer v = g_hash_table_lookup (weld, key);

		if (v == NULL)
		{
			v = GUINT_TO_POINTER (next++);
			g_hash_table_insert (weld, key, v);
		}
		else
			g_free (key);
		id[i] = GPOINTER_TO_UINT (v);
	}
	for (i = 0; i + 2 < n; i += 3)
	{
		guint k;

		for (k = 0; k < 3; k++)
		{
			guint a = id[idx[i + k]];
			guint b = id[idx[i + (k + 1) % 3]];
			gchar *key;

			if (a == b)
				continue;
			key = g_strdup_printf ("%u-%u", MIN (a, b), MAX (a, b));
			g_hash_table_replace (edges, key,
			                      GUINT_TO_POINTER (GPOINTER_TO_UINT (g_hash_table_lookup (edges, key)) + 1));
		}
	}
	g_hash_table_iter_init (&iter, edges);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		g_assert_cmpuint (GPOINTER_TO_UINT (value) % 2, ==, 0);
}

static void
test_smooth_sphere (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelWorld)    world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) tr = lrg_voxel_mesh_data_new ();
	const gfloat *p;
	const gfloat *nrm;
	gdouble c[3] = { 16.0, 16.0, 16.0 };
	gdouble r = 7.0;
	gdouble vol;
	guint i;

	blocks_init (&b);
	lrg_voxel_world_set_registry (world, b.reg);
	mesher = lrg_voxel_mesher_new (b.reg);
	sphere_world (world, b.smooth, c[0], c[1], c[2], r);
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, tr);
	g_assert_true (lrg_voxel_mesh_data_is_empty (tr));
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), >, 100);

	/* every vertex near the sphere, every normal outward */
	p = lrg_voxel_mesh_data_get_positions (m, NULL);
	nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (m); i++)
	{
		gdouble d[3] = { p[i * 3] - c[0], p[i * 3 + 1] - c[1], p[i * 3 + 2] - c[2] };
		gdouble len = sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);

		g_assert_cmpfloat (fabs (len - r), <, 0.5);
		g_assert_cmpfloat (d[0] * nrm[i * 3] + d[1] * nrm[i * 3 + 1] + d[2] * nrm[i * 3 + 2], >, 0.0);
	}
	/* closed, outward wound, about the right volume */
	assert_closed (m);
	vol = signed_volume (m);
	g_assert_cmpfloat (vol, >, 0.9 * 4.0 / 3.0 * G_PI * r * r * r);
	g_assert_cmpfloat (vol, <, 1.1 * 4.0 / 3.0 * G_PI * r * r * r);
	blocks_clear (&b);
}

static void
test_smooth_seams (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelWorld)    world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMeshData) joined = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) whole = lrg_voxel_mesh_data_new ();
	gint cx;
	gint cy;
	gint cz;

	blocks_init (&b);
	lrg_voxel_world_set_registry (world, b.reg);
	mesher = lrg_voxel_mesher_new (b.reg);
	/* a sphere across eight chunks around the origin */
	sphere_world (world, b.smooth, 0.3, -0.2, 0.1, 9.0);
	for (cz = -1; cz <= 0; cz++)
		for (cy = -1; cy <= 0; cy++)
			for (cx = -1; cx <= 0; cx++)
			{
				g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

				lrg_voxel_mesher_mesh_chunk (mesher, world, cx, cy, cz, m, NULL);
				lrg_voxel_mesh_data_append (joined, m, (gfloat) (cx * 32), (gfloat) (cy * 32),
				                            (gfloat) (cz * 32));
			}
	/* the pieces weld into one closed surface with the same volume */
	assert_closed (joined);
	lrg_voxel_mesher_mesh_region (mesher, LRG_VOXEL_SOURCE (world), -32, -32, -32, 64, 64, 64, whole, NULL);
	lrg_voxel_mesh_data_transform (whole, 1.0f, -32.0f, -32.0f, -32.0f);
	g_assert_cmpfloat_with_epsilon (signed_volume (joined), signed_volume (whole), 1e-2);
	g_assert_cmpfloat_with_epsilon (area (joined), area (whole), 1e-2);
	blocks_clear (&b);
}

static void
test_smooth_and_blocky (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (8, 8, 8);
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	const gfloat *nrm;
	guint i;
	guint axis_aligned = 0;

	blocks_init (&b);
	mesher = lrg_voxel_mesher_new (b.reg);
	/* smooth blocks never make blocky faces; a stone block beside them does */
	lrg_voxel_volume_fill_box (vol, 2, 2, 2, 5, 5, 5, b.smooth);
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	g_assert_false (lrg_voxel_mesh_data_is_empty (m));
	assert_closed (m);
	g_assert_cmpfloat (signed_volume (m), >, 0.0);
	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (m); i++)
		if (fabsf (nrm[i * 3]) == 1.0f || fabsf (nrm[i * 3 + 1]) == 1.0f || fabsf (nrm[i * 3 + 2]) == 1.0f)
			axis_aligned++;
	/* the box's faces are flat: normals there are axis aligned, but the
	 * rounded corners are not, so not every vertex is */
	g_assert_cmpuint (axis_aligned, <, lrg_voxel_mesh_data_get_vertex_count (m));
	blocks_clear (&b);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/mesh-data/basics", test_mesh_data);
	g_test_add_func ("/voxel/mesh-data/split", test_mesh_data_split);
	g_test_add_func ("/voxel/mesher/single-voxel", test_single_voxel);
	g_test_add_func ("/voxel/mesher/box-merges", test_box_merges);
	g_test_add_func ("/voxel/mesher/random-invariants", test_random_invariants);
	g_test_add_func ("/voxel/mesher/region-seams", test_region_seams);
	g_test_add_func ("/voxel/mesher/transparency-rules", test_transparency_rules);
	g_test_add_func ("/voxel/mesher/ambient-occlusion", test_ambient_occlusion);
	g_test_add_func ("/voxel/mesher/light-and-shading", test_light_and_shading);
	g_test_add_func ("/voxel/mesher/atlas", test_atlas);
	g_test_add_func ("/voxel/mesher/texture-array", test_texture_array);
	g_test_add_func ("/voxel/mesher/cross-block", test_cross_block);
	g_test_add_func ("/voxel/mesher/cross-variants-and-light", test_cross_variants_and_light);
	g_test_add_func ("/voxel/mesher/mesh-data-layers", test_mesh_data_layers);
	g_test_add_func ("/voxel/mesher/mesh-data-scrolls", test_mesh_data_scrolls);
	g_test_add_func ("/voxel/mesher/fluid-scrolls", test_fluid_scrolls);
	g_test_add_func ("/voxel/mesher/fluid-emitters", test_fluid_emitters);
	g_test_add_func ("/voxel/mesher/mesh-data-emitters", test_mesh_data_emitters);
	g_test_add_func ("/voxel/mesher/smooth-sphere", test_smooth_sphere);
	g_test_add_func ("/voxel/mesher/smooth-seams", test_smooth_seams);
	g_test_add_func ("/voxel/mesher/smooth-and-blocky", test_smooth_and_blocky);

	return g_test_run ();
}
