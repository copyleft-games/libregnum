/* test-voxel-grid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Moving voxel grids (0.34): the pose and its conversions, carrying a
 * point along, a box standing on a turned grid's floor and stopped by its
 * wall, a ray hitting a turned grid's cell, the serial, the model matrix,
 * meshing, the byte form and its refusals.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	LrgVoxelWorld         *keep;   /* holds the registry */
	LrgVoxelBlockRegistry *reg;
	guint16                stone;
	LrgVoxelGrid          *grid;
} Fixture;

/* a 8x4x16 grid with a stone floor and a wall across z = 12 */
static void
fixture_init (Fixture       *f,
              gconstpointer  data)
{
	gint x;
	gint z;
	gint y;

	(void)data;
	f->keep = lrg_voxel_world_new ();
	f->reg = lrg_voxel_world_get_registry (f->keep);
	f->stone = lrg_voxel_block_registry_add (f->reg, "stone", NULL);
	f->grid = lrg_voxel_grid_new (f->reg, 8, 4, 16, 1.0f);
	g_assert_nonnull (f->grid);
	for (z = 0; z < 16; z++)
		for (x = 0; x < 8; x++)
			g_assert_true (lrg_voxel_grid_set_voxel (f->grid, x, 0, z, f->stone, 0));
	for (y = 1; y < 4; y++)
		for (x = 0; x < 8; x++)
			lrg_voxel_grid_set_voxel (f->grid, x, y, 12, f->stone, 0);
}

static void
fixture_clear (Fixture       *f,
               gconstpointer  data)
{
	(void)data;
	g_clear_object (&f->grid);
	g_clear_object (&f->keep);
}

static void
assert_near (const gdouble *a,
             gdouble        x,
             gdouble        y,
             gdouble        z)
{
	g_assert_cmpfloat_with_epsilon (a[0], x, 1e-9);
	g_assert_cmpfloat_with_epsilon (a[1], y, 1e-9);
	g_assert_cmpfloat_with_epsilon (a[2], z, 1e-9);
}

/* the size, the refusals and the serial */
static void
test_cells (Fixture       *f,
            gconstpointer  data)
{
	guint   sx;
	guint   sy;
	guint   sz;
	guint   serial;
	guint16 st = 9;

	(void)data;
	g_assert_null (lrg_voxel_grid_new (f->reg, 0, 4, 4, 1.0f));
	g_assert_null (lrg_voxel_grid_new (f->reg, 4, LRG_VOXEL_GRID_MAX_EDGE + 1, 4, 1.0f));
	lrg_voxel_grid_get_size (f->grid, &sx, &sy, &sz);
	g_assert_cmpuint (sx, ==, 8);
	g_assert_cmpuint (sy, ==, 4);
	g_assert_cmpuint (sz, ==, 16);
	g_assert_false (lrg_voxel_grid_set_voxel (f->grid, 8, 0, 0, f->stone, 0));
	g_assert_false (lrg_voxel_grid_set_voxel (f->grid, -1, 0, 0, f->stone, 0));
	g_assert_cmpuint (lrg_voxel_grid_get_voxel (f->grid, 3, 0, 3, &st), ==, f->stone);
	g_assert_cmpuint (st, ==, 0);
	g_assert_cmpuint (lrg_voxel_grid_get_voxel (f->grid, 30, 0, 3, NULL), ==, LRG_VOXEL_AIR);
	serial = lrg_voxel_grid_get_serial (f->grid);
	lrg_voxel_grid_set_voxel (f->grid, 3, 1, 3, f->stone, 5);
	g_assert_cmpuint (lrg_voxel_grid_get_serial (f->grid), !=, serial);
	g_assert_cmpuint (lrg_voxel_grid_get_voxel (f->grid, 3, 1, 3, &st), ==, f->stone);
	g_assert_cmpuint (st, ==, 5);
}

/* the pivot is where the pose puts it; a quarter turn takes +X to -Z */
static void
test_pose (Fixture       *f,
           gconstpointer  data)
{
	gdouble p[3];
	gdouble w[3];
	gdouble l[3];
	gdouble back[3];

	(void)data;
	lrg_voxel_grid_get_pivot (f->grid, p);
	assert_near (p, 4.0, 0.0, 8.0);
	lrg_voxel_grid_set_pose (f->grid, 100.0, 64.0, -50.0, 0.0);
	lrg_voxel_grid_to_world (f->grid, p, w);
	assert_near (w, 100.0, 64.0, -50.0);
	/* unturned: grid +X is world +X */
	l[0] = 5.0;
	l[1] = 1.0;
	l[2] = 8.0;
	lrg_voxel_grid_to_world (f->grid, l, w);
	assert_near (w, 101.0, 65.0, -50.0);
	/* a quarter turn: grid +X is world -Z */
	lrg_voxel_grid_set_pose (f->grid, 100.0, 64.0, -50.0, G_PI / 2.0);
	lrg_voxel_grid_to_world (f->grid, l, w);
	assert_near (w, 100.0, 65.0, -51.0);
	lrg_voxel_grid_to_local (f->grid, w, back);
	assert_near (back, 5.0, 1.0, 8.0);
	g_assert_true (lrg_voxel_grid_contains_point (f->grid, w, 0.0));
	w[1] = 80.0;
	g_assert_false (lrg_voxel_grid_contains_point (f->grid, w, 0.5));
}

/* a point fixed to the grid follows it as it drives and turns */
static void
test_carry (Fixture       *f,
            gconstpointer  data)
{
	gdouble prev[3] = { 0.0, 64.0, 0.0 };
	gdouble feet[3] = { 1.0, 65.0, 2.0 };
	gdouble l[3];
	gdouble before[3];
	gdouble dyaw = 0.0;

	(void)data;
	lrg_voxel_grid_set_pose (f->grid, prev[0], prev[1], prev[2], 0.0);
	lrg_voxel_grid_to_local (f->grid, feet, before);
	/* forward 10 and a quarter turn */
	lrg_voxel_grid_set_pose (f->grid, 0.0, 64.0, -10.0, G_PI / 2.0);
	lrg_voxel_grid_carry (f->grid, prev, 0.0, feet, &dyaw);
	g_assert_cmpfloat_with_epsilon (dyaw, G_PI / 2.0, 1e-12);
	/* the same place in the grid */
	lrg_voxel_grid_to_local (f->grid, feet, l);
	assert_near (l, before[0], before[1], before[2]);
	/* (1, 2) from the pivot turned a quarter: (2, -1) */
	assert_near (feet, 2.0, 65.0, -11.0);
}

/* a box lands on a turned grid's floor and is stopped by its wall */
static void
test_move (Fixture       *f,
           gconstpointer  data)
{
	gdouble       feet[3];
	gdouble       motion[3];
	gdouble       l[3];
	gdouble       pivot[3];
	LrgVoxelMoveD out;

	(void)data;
	lrg_voxel_grid_set_pose (f->grid, 20.0, 64.0, 30.0, G_PI / 2.0);
	lrg_voxel_grid_get_pivot (f->grid, pivot);
	/* above the floor, falling: lands on top of it (grid y = 1) */
	pivot[1] = 3.0;
	lrg_voxel_grid_to_world (f->grid, pivot, feet);
	motion[0] = 0.0;
	motion[1] = -5.0;
	motion[2] = 0.0;
	lrg_voxel_grid_move_aabb_d (f->grid, feet, 0.3, 1.8, motion, 0.0, &out);
	g_assert_true (out.grounded);
	g_assert_true (out.hit_y);
	g_assert_cmpfloat_with_epsilon (out.position[1], 65.0, 1e-3);
	/* toward the wall along grid +Z (world +X after the turn) */
	memcpy (feet, out.position, sizeof feet);
	motion[0] = 10.0;
	motion[1] = 0.0;
	motion[2] = 0.0;
	lrg_voxel_grid_move_aabb_d (f->grid, feet, 0.3, 1.8, motion, 0.0, &out);
	g_assert_true (out.hit_z);
	lrg_voxel_grid_to_local (f->grid, out.position, l);
	g_assert_cmpfloat_with_epsilon (l[2], 12.0 - 0.3, 1e-3);
	/* standing on the floor is clear; half sunk into it is not */
	g_assert_true (lrg_voxel_grid_box_is_clear_d (f->grid, feet, 0.3, 1.8));
	feet[1] -= 0.5;
	g_assert_false (lrg_voxel_grid_box_is_clear_d (f->grid, feet, 0.3, 1.8));
}

/* a world ray hits a turned grid's wall cell */
static void
test_raycast (Fixture       *f,
              gconstpointer  data)
{
	gdouble        o[3];
	gdouble        l[3] = { 2.5, 2.5, 2.0 };
	gdouble        d[3] = { 1.0, 0.0, 0.0 };
	LrgVoxelRayHit hit;

	(void)data;
	lrg_voxel_grid_set_pose (f->grid, -7.0, 70.0, 3.0, G_PI / 2.0);
	/* from grid z = 2 the wall at z = 12 is 10 ahead along grid +Z = world +X */
	lrg_voxel_grid_to_world (f->grid, l, o);
	g_assert_true (lrg_voxel_grid_raycast (f->grid, LRG_VOXEL_RAY_ANY, o, d, 20.0, &hit));
	g_assert_cmpint (hit.x, ==, 2);
	g_assert_cmpint (hit.y, ==, 2);
	g_assert_cmpint (hit.z, ==, 12);
	g_assert_cmpint (hit.prev_z, ==, 11);
	g_assert_cmpfloat_with_epsilon (hit.distance, 10.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.point[0], o[0] + 10.0, 1e-9);
	/* too short, and away from it */
	g_assert_false (lrg_voxel_grid_raycast (f->grid, LRG_VOXEL_RAY_ANY, o, d, 9.0, &hit));
	d[0] = 0.0;
	d[1] = 1.0;
	g_assert_false (lrg_voxel_grid_raycast (f->grid, LRG_VOXEL_RAY_ANY, o, d, 20.0, &hit));
}

/* the model matrix takes the pivot to the pose's position */
static void
test_matrix (Fixture       *f,
             gconstpointer  data)
{
	gfloat  m[16];
	gdouble origin[3] = { 100.0, 0.0, 0.0 };
	gdouble p[3];
	gdouble x;
	gdouble y;
	gdouble z;

	(void)data;
	lrg_voxel_grid_set_pose (f->grid, 110.0, 64.0, 5.0, 0.7);
	lrg_voxel_grid_get_model_matrix (f->grid, origin, m);
	lrg_voxel_grid_get_pivot (f->grid, p);
	/* column-major: x' = m0 x + m4 y + m8 z + m12 */
	x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
	y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
	z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
	g_assert_cmpfloat_with_epsilon (x, 10.0, 1e-4);
	g_assert_cmpfloat_with_epsilon (y, 64.0, 1e-4);
	g_assert_cmpfloat_with_epsilon (z, 5.0, 1e-4);
	/* and a corner where to_world() puts it */
	{
		gdouble c[3] = { 0.0, 0.0, 0.0 };
		gdouble w[3];

		lrg_voxel_grid_to_world (f->grid, c, w);
		g_assert_cmpfloat_with_epsilon (m[12], w[0] - 100.0, 1e-4);
		g_assert_cmpfloat_with_epsilon (m[13], w[1], 1e-4);
		g_assert_cmpfloat_with_epsilon (m[14], w[2], 1e-4);
	}
}

/* meshing gives faces inside the grid's box only */
static void
test_mesh (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgVoxelMesher)   mesher = lrg_voxel_mesher_new (f->reg);
	g_autoptr(LrgVoxelMeshData) opaque = lrg_voxel_mesh_data_new ();
	gfloat lo[3];
	gfloat hi[3];

	(void)data;
	g_assert_true (lrg_voxel_grid_mesh (f->grid, mesher, opaque, NULL));
	g_assert_false (lrg_voxel_mesh_data_is_empty (opaque));
	lrg_voxel_mesh_data_get_bounds (opaque, lo, hi);
	g_assert_cmpfloat (lo[0], >=, 0.0f);
	g_assert_cmpfloat (lo[2], >=, 0.0f);
	g_assert_cmpfloat (hi[0], <=, 8.0f);
	g_assert_cmpfloat (hi[1], <=, 4.0f);
	g_assert_cmpfloat (hi[2], <=, 16.0f);
}

/* the byte form round-trips and refuses damage */
static void
test_bytes (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(GBytes)       b = NULL;
	g_autoptr(LrgVoxelGrid) copy = NULL;
	g_autoptr(GError)       error = NULL;
	g_autoptr(GBytes)       cut = NULL;
	g_autoptr(GBytes)       junk = NULL;
	guint8                 *bad;
	gsize                   n;
	guint16                 st;
	guint                   sx;
	guint                   sz;

	(void)data;
	lrg_voxel_grid_set_voxel (f->grid, 1, 2, 3, f->stone, 7);
	b = lrg_voxel_grid_to_bytes (f->grid);
	/* runs keep it small: well under 4 bytes a cell */
	g_assert_cmpuint (g_bytes_get_size (b), <, 8u * 4u * 16u);
	copy = lrg_voxel_grid_new_from_bytes (f->reg, b, 1.0f, &error);
	g_assert_no_error (error);
	g_assert_nonnull (copy);
	lrg_voxel_grid_get_size (copy, &sx, NULL, &sz);
	g_assert_cmpuint (sx, ==, 8);
	g_assert_cmpuint (sz, ==, 16);
	g_assert_cmpuint (lrg_voxel_grid_get_voxel (copy, 1, 2, 3, &st), ==, f->stone);
	g_assert_cmpuint (st, ==, 7);
	g_assert_cmpuint (lrg_voxel_grid_get_voxel (copy, 5, 3, 12, NULL), ==, f->stone);
	g_assert_cmpuint (lrg_voxel_grid_get_voxel (copy, 5, 3, 11, NULL), ==, LRG_VOXEL_AIR);
	/* cut short */
	cut = g_bytes_new_from_bytes (b, 0, g_bytes_get_size (b) - 6);
	g_assert_null (lrg_voxel_grid_new_from_bytes (f->reg, cut, 1.0f, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
	g_clear_error (&error);
	/* an unknown block */
	{
		const guint8 *raw = g_bytes_get_data (b, &n);

		bad = g_memdup2 (raw, n);
	}
	bad[10] = 0xff;
	bad[11] = 0x7f;
	junk = g_bytes_new_take (bad, n);
	g_assert_null (lrg_voxel_grid_new_from_bytes (f->reg, junk, 1.0f, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/voxel/grid/cells", Fixture, NULL, fixture_init, test_cells, fixture_clear);
	g_test_add ("/voxel/grid/pose", Fixture, NULL, fixture_init, test_pose, fixture_clear);
	g_test_add ("/voxel/grid/carry", Fixture, NULL, fixture_init, test_carry, fixture_clear);
	g_test_add ("/voxel/grid/move", Fixture, NULL, fixture_init, test_move, fixture_clear);
	g_test_add ("/voxel/grid/raycast", Fixture, NULL, fixture_init, test_raycast, fixture_clear);
	g_test_add ("/voxel/grid/matrix", Fixture, NULL, fixture_init, test_matrix, fixture_clear);
	g_test_add ("/voxel/grid/mesh", Fixture, NULL, fixture_init, test_mesh, fixture_clear);
	g_test_add ("/voxel/grid/bytes", Fixture, NULL, fixture_init, test_bytes, fixture_clear);
	return g_test_run ();
}
