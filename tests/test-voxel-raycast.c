/* test-voxel-raycast.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lrg_voxel_raycast(): exact hits (cell, face, previous cell, distance)
 * on every axis and sign, rays starting inside, misses past the maximum
 * distance, registry filters, world-space scaling, precision one
 * million blocks from the origin, and a fuzz against a
 * brute-force reference that intersects the ray with every solid cell.
 */

#include <math.h>
#include <libregnum.h>

static void
test_axis_hits (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (16, 16, 16);
	LrgVoxelRayHit hit;

	lrg_voxel_volume_set (vol, 8, 4, 4, 1);

	/* +X */
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                  0.5, 4.5, 4.5, 1, 0, 0, 100, &hit));
	g_assert_cmpint (hit.x, ==, 8);
	g_assert_cmpint (hit.prev_x, ==, 7);
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_NEG_X);
	g_assert_cmpfloat_with_epsilon (hit.distance, 7.5, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.point[0], 8.0, 1e-9);
	g_assert_cmpuint (hit.id, ==, 1);

	/* -X */
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                  15.5, 4.5, 4.5, -3, 0, 0, 100, &hit));
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_POS_X);
	g_assert_cmpint (hit.prev_x, ==, 9);
	g_assert_cmpfloat_with_epsilon (hit.distance, 6.5, 1e-9);

	/* +Y and -Z */
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                  8.5, 0.25, 4.5, 0, 2, 0, 100, &hit));
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_NEG_Y);
	g_assert_cmpfloat_with_epsilon (hit.distance, 3.75, 1e-9);
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                  8.5, 4.5, 12.0, 0, 0, -1, 100, &hit));
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_POS_Z);
	g_assert_cmpint (hit.prev_z, ==, 5);
	g_assert_cmpfloat_with_epsilon (hit.distance, 7.0, 1e-9);
}

static void
test_inside_and_miss (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (8, 8, 8);
	LrgVoxelRayHit hit;

	lrg_voxel_volume_set (vol, 2, 2, 2, 3);
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                  2.5, 2.5, 2.5, 0, 1, 0, 10, &hit));
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_NONE);
	g_assert_cmpfloat (hit.distance, ==, 0.0);
	g_assert_cmpint (hit.prev_x, ==, 2);

	/* too short, then pointing away, then a zero direction */
	g_assert_false (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                   0.5, 2.5, 2.5, 1, 0, 0, 1.4, &hit));
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                  0.5, 2.5, 2.5, 1, 0, 0, 1.5, &hit));
	g_assert_false (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                   0.5, 2.5, 2.5, -1, 0, 0, 100, &hit));
	g_assert_false (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                   0.5, 2.5, 2.5, 0, 0, 0, 100, &hit));
	g_assert_false (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
	                                   NAN, 2.5, 2.5, 1, 0, 0, 100, &hit));
}

static void
test_negative_world (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	LrgVoxelRayHit hit;

	lrg_voxel_world_set_voxel (world, -40, -3, -100, 2);
	g_assert_true (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_ANY, -39.5, -2.5, -0.5,
	                                        0, 0, -1, 200, &hit));
	g_assert_cmpint (hit.x, ==, -40);
	g_assert_cmpint (hit.z, ==, -100);
	g_assert_cmpint (hit.prev_z, ==, -99);
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_POS_Z);
	g_assert_cmpfloat_with_epsilon (hit.distance, 98.5, 1e-9);

	/* half-size voxels: the same cell sits at half the distance */
	lrg_voxel_world_set_voxel_size (world, 0.5f);
	g_assert_true (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_ANY, -19.75, -1.25, -0.25,
	                                        0, 0, -1, 100, &hit));
	g_assert_cmpint (hit.z, ==, -100);
	g_assert_cmpfloat_with_epsilon (hit.distance, 49.25, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.point[2], -49.5, 1e-9);
}

/* test_far_world:
 * lrg_voxel_world_raycast() takes a double origin and runs in double:
 * one million blocks out a hit's distance and entry point are exact to
 * well under a millimetre (a float origin there is off by up to 3 cm). */
static void
test_far_world (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	LrgVoxelRayHit hit;
	gint           X0 = 1000000;
	gint           Z0 = -1000000;

	lrg_voxel_world_set_voxel (world, X0 + 3, 7, Z0, 2);

	/* along +X from a fraction that a float cannot hold at X0 */
	g_assert_true (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_ANY, (gdouble) X0 + 0.3, 7.5,
	                                        (gdouble) Z0 + 0.5, 1, 0, 0, 10, &hit));
	g_assert_cmpint (hit.x, ==, X0 + 3);
	g_assert_cmpint (hit.z, ==, Z0);
	g_assert_cmpint (hit.prev_x, ==, X0 + 2);
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_NEG_X);
	g_assert_cmpfloat_with_epsilon (hit.distance, 2.7, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.point[0], (gdouble) (X0 + 3), 1e-9);

	/* diagonally down onto the top face, 1 cm off the edge */
	g_assert_true (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_ANY, (gdouble) (X0 + 3) + 0.01,
	                                        10.0, (gdouble) Z0 + 0.5 - 2.0, 0, -1, 1, 10, &hit));
	g_assert_cmpint (hit.y, ==, 7);
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_POS_Y);
	g_assert_cmpfloat_with_epsilon (hit.point[1], 8.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.point[0], (gdouble) (X0 + 3) + 0.01, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.point[2], (gdouble) Z0 + 0.5, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.distance, 2.0 * G_SQRT2, 1e-9);

	/* half-size voxels far out: the same cell at half the coordinates */
	lrg_voxel_world_set_voxel_size (world, 0.5f);
	g_assert_true (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_ANY, (gdouble) X0 * 0.5 + 0.15,
	                                        3.75, (gdouble) Z0 * 0.5 + 0.25, 1, 0, 0, 10, &hit));
	g_assert_cmpint (hit.x, ==, X0 + 3);
	g_assert_cmpfloat_with_epsilon (hit.distance, 1.35, 1e-9);
}

static void
test_filters (void)
{
	g_autoptr(LrgVoxelVolume)        vol = lrg_voxel_volume_new (10, 3, 3);
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	LrgVoxelRayHit hit;
	guint16 water;
	guint16 ghost;
	guint16 stone;

	water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, water, LRG_VOXEL_RENDER_LIQUID);
	ghost = lrg_voxel_block_registry_add (reg, "barrier", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, ghost, LRG_VOXEL_RENDER_INVISIBLE);
	stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	lrg_voxel_volume_set (vol, 2, 1, 1, water);
	lrg_voxel_volume_set (vol, 4, 1, 1, ghost);
	lrg_voxel_volume_set (vol, 6, 1, 1, stone);

	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), reg, LRG_VOXEL_RAY_ANY,
	                                  0.5, 1.5, 1.5, 1, 0, 0, 20, &hit));
	g_assert_cmpint (hit.x, ==, 2);
	/* the barrier is invisible but collidable */
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), reg, LRG_VOXEL_RAY_COLLIDABLE,
	                                  0.5, 1.5, 1.5, 1, 0, 0, 20, &hit));
	g_assert_cmpint (hit.x, ==, 4);
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), reg, LRG_VOXEL_RAY_VISIBLE,
	                                  3.5, 1.5, 1.5, 1, 0, 0, 20, &hit));
	g_assert_cmpint (hit.x, ==, 6);
	/* without a registry every filter means any */
	g_assert_true (lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_COLLIDABLE,
	                                  0.5, 1.5, 1.5, 1, 0, 0, 20, &hit));
	g_assert_cmpint (hit.x, ==, 2);
}

/* slab_entry:
 * Ray-box entry distance (or -1 for a miss); 0 when the origin is
 * inside. */
static gdouble
slab_entry (const gdouble *o,
            const gdouble *d,
            gint           x,
            gint           y,
            gint           z)
{
	gdouble lo[3] = { x, y, z };
	gdouble t0 = -G_MAXDOUBLE;
	gdouble t1 = G_MAXDOUBLE;
	gint    a;

	for (a = 0; a < 3; a++)
	{
		gdouble hi = lo[a] + 1.0;

		if (d[a] == 0.0)
		{
			if (o[a] < lo[a] || o[a] >= hi)
				return -1.0;
			continue;
		}
		{
			gdouble ta = (lo[a] - o[a]) / d[a];
			gdouble tb = (hi - o[a]) / d[a];

			t0 = MAX (t0, MIN (ta, tb));
			t1 = MIN (t1, MAX (ta, tb));
		}
	}
	if (t1 < MAX (t0, 0.0))
		return -1.0;
	return MAX (t0, 0.0);
}

static void
test_fuzz_brute_force (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (12, 12, 12);
	g_autoptr(GRand) rand = g_rand_new_with_seed (2026);
	guint i;
	guint hits = 0;

	for (i = 0; i < 60; i++)
		lrg_voxel_volume_set (vol, g_rand_int_range (rand, 0, 12), g_rand_int_range (rand, 0, 12),
		                      g_rand_int_range (rand, 0, 12), 1);

	for (i = 0; i < 4000; i++)
	{
		gdouble o[3];
		gdouble d[3];
		gdouble len;
		gdouble best = -1.0;
		gdouble max_d = 25.0;
		gint    x;
		gint    y;
		gint    z;
		gint    a;
		LrgVoxelRayHit hit;
		gboolean got;

		for (a = 0; a < 3; a++)
		{
			o[a] = g_rand_double_range (rand, -2.0, 14.0);
			d[a] = g_rand_double_range (rand, -1.0, 1.0);
		}
		/* some axis-aligned rays to exercise zero components */
		if (i % 7 == 0)
			d[i % 3] = 0.0;
		len = sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		if (len < 1e-3)
			continue;
		for (a = 0; a < 3; a++)
			d[a] /= len;

		/* brute force over every solid cell */
		for (z = 0; z < 12; z++)
			for (y = 0; y < 12; y++)
				for (x = 0; x < 12; x++)
				{
					gdouble t;

					if (lrg_voxel_volume_get (vol, x, y, z) == 0)
						continue;
					t = slab_entry (o, d, x, y, z);
					if (t >= 0.0 && t <= max_d && (best < 0.0 || t < best))
						best = t;
				}

		got = lrg_voxel_raycast (LRG_VOXEL_SOURCE (vol), NULL, LRG_VOXEL_RAY_ANY,
		                         o[0], o[1], o[2], d[0], d[1], d[2], max_d, &hit);
		if (best < 0.0)
		{
			/* a grazing hit exactly at max distance may round either way */
			g_assert_false (got && hit.distance < max_d - 1e-9);
			continue;
		}
		g_assert_true (got);
		hits++;
		g_assert_cmpfloat_with_epsilon (hit.distance, best, 1e-9);
		/* the reported cell is entered at that distance */
		g_assert_cmpfloat_with_epsilon (slab_entry (o, d, hit.x, hit.y, hit.z), best, 1e-9);
		/* the previous cell is a face neighbour (or the cell itself) */
		g_assert_cmpint (abs (hit.x - hit.prev_x) + abs (hit.y - hit.prev_y) +
		                 abs (hit.z - hit.prev_z), <=, 1);
	}
	g_assert_cmpuint (hits, >, 500);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/raycast/axis-hits", test_axis_hits);
	g_test_add_func ("/voxel/raycast/inside-and-miss", test_inside_and_miss);
	g_test_add_func ("/voxel/raycast/negative-world", test_negative_world);
	g_test_add_func ("/voxel/raycast/far-world", test_far_world);
	g_test_add_func ("/voxel/raycast/filters", test_filters);
	g_test_add_func ("/voxel/raycast/fuzz-brute-force", test_fuzz_brute_force);

	return g_test_run ();
}
