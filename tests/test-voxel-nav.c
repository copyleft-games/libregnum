/* test-voxel-nav.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel navigation: grid A* (straight and around walls, step and drop
 * limits, headroom, settling, diagonal corner rules, edits, limits,
 * determinism) and nav poly mesh baking from voxel chunks.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	LrgVoxelWorld      *world;
	LrgVoxelPathfinder *pf;
	guint16             stone;
} Fixture;

static void
fixture_init (Fixture *f)
{
	gint x;
	gint z;

	f->world = lrg_voxel_world_new ();
	f->stone = lrg_voxel_block_registry_add (lrg_voxel_world_get_registry (f->world), "stone", NULL);
	/* a 24 x 24 floor, top face at y = 1 */
	lrg_voxel_world_begin_batch (f->world);
	for (z = 0; z < 24; z++)
		for (x = 0; x < 24; x++)
			lrg_voxel_world_set_voxel (f->world, x, 0, z, f->stone);
	lrg_voxel_world_end_batch (f->world);
	f->pf = lrg_voxel_pathfinder_new (f->world);
}

static void
fixture_clear (Fixture *f)
{
	g_clear_object (&f->pf);
	g_clear_object (&f->world);
}

/* assert_connected:
 * Every step of a path moves to a neighbouring column and lands on a
 * standable cell. */
static void
assert_connected (Fixture *f,
                  GArray  *path)
{
	guint i;

	for (i = 0; i < path->len / 3; i++)
	{
		gint *c = &g_array_index (path, gint, i * 3);

		g_assert_true (lrg_voxel_pathfinder_is_standable (f->pf, c[0], c[1], c[2]));
		if (i > 0)
		{
			gint *p = c - 3;

			g_assert_cmpint (ABS (c[0] - p[0]), <=, 1);
			g_assert_cmpint (ABS (c[2] - p[2]), <=, 1);
			g_assert_true (c[0] != p[0] || c[2] != p[2]);
		}
	}
}

static void
test_nav_open_floor (void)
{
	Fixture f;
	g_autoptr(GArray) path = NULL;
	g_autoptr(GArray) again = NULL;
	gint s[3] = { 1, 1, 1 };
	gint g[3] = { 15, 1, 9 };

	fixture_init (&f);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, g, NULL);
	g_assert_nonnull (path);
	assert_connected (&f, path);
	/* octile: 8 diagonal + 6 straight moves, 15 cells */
	g_assert_cmpuint (path->len / 3, ==, 15);
	g_assert_cmpint (g_array_index (path, gint, 0), ==, 1);
	g_assert_cmpint (g_array_index (path, gint, path->len - 3), ==, 15);
	g_assert_cmpuint (lrg_voxel_pathfinder_get_last_expanded (f.pf), >, 0);

	/* the same path every time */
	again = lrg_voxel_pathfinder_find_path (f.pf, s, g, NULL);
	g_assert_cmpmem (path->data, path->len * sizeof (gint), again->data, again->len * sizeof (gint));
	fixture_clear (&f);
}

static void
test_nav_wall_gap_and_edit (void)
{
	Fixture f;
	g_autoptr(GArray) path = NULL;
	g_autoptr(GError) error = NULL;
	gint s[3] = { 2, 1, 2 };
	gint g[3] = { 20, 1, 2 };
	gint z;
	gint y;
	gboolean through_gap = FALSE;
	guint i;

	fixture_init (&f);
	/* a wall at x = 10, three high, with a gap at z = 20 */
	for (z = 0; z < 24; z++)
		for (y = 1; y <= 3; y++)
			if (z != 20)
				lrg_voxel_world_set_voxel (f.world, 10, y, z, f.stone);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, g, NULL);
	g_assert_nonnull (path);
	assert_connected (&f, path);
	for (i = 0; i < path->len / 3; i++)
		if (g_array_index (path, gint, i * 3) == 10)
			through_gap = (g_array_index (path, gint, i * 3 + 2) == 20);
	g_assert_true (through_gap);

	/* closing the gap leaves no path */
	g_clear_pointer (&path, g_array_unref);
	lrg_voxel_world_set_voxel (f.world, 10, 1, 20, f.stone);
	lrg_voxel_world_set_voxel (f.world, 10, 2, 20, f.stone);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, g, &error);
	g_assert_null (path);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED);
	fixture_clear (&f);
}

static void
test_nav_step_and_drop (void)
{
	Fixture f;
	g_autoptr(GArray) path = NULL;
	g_autoptr(GError) error = NULL;
	gint s[3] = { 2, 1, 5 };
	gint top[3] = { 12, 3, 5 };
	gint x;
	gint z;

	fixture_init (&f);
	/* stairs: x 6..7 height 1, x 8..9 height 2, then a plateau at 2 */
	for (z = 0; z < 24; z++)
		for (x = 6; x < 24; x++)
		{
			lrg_voxel_world_set_voxel (f.world, x, 1, z, f.stone);
			if (x >= 8)
				lrg_voxel_world_set_voxel (f.world, x, 2, z, f.stone);
		}
	path = lrg_voxel_pathfinder_find_path (f.pf, s, top, NULL);
	g_assert_nonnull (path);
	assert_connected (&f, path);
	g_assert_cmpint (g_array_index (path, gint, path->len - 2), ==, 3);

	/* no climbing at all: unreachable */
	g_clear_pointer (&path, g_array_unref);
	lrg_voxel_pathfinder_set_agent (f.pf, 2, 0, 3);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, top, &error);
	g_assert_null (path);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED);
	g_clear_error (&error);

	/* down the other way only needs drops */
	path = lrg_voxel_pathfinder_find_path (f.pf, top, s, NULL);
	g_assert_nonnull (path);
	g_clear_pointer (&path, g_array_unref);

	/* a two-cell drop with a one-cell limit fails */
	lrg_voxel_pathfinder_set_agent (f.pf, 2, 0, 1);
	/* clear x 6..8 so the plateau (top 3) ends in a cliff to the floor (1) */
	for (z = 0; z < 24; z++)
		for (x = 6; x <= 8; x++)
		{
			lrg_voxel_world_set_voxel (f.world, x, 1, z, LRG_VOXEL_AIR);
			lrg_voxel_world_set_voxel (f.world, x, 2, z, LRG_VOXEL_AIR);
		}
	path = lrg_voxel_pathfinder_find_path (f.pf, top, s, &error);
	g_assert_null (path);
	fixture_clear (&f);
}

static void
test_nav_headroom_and_settle (void)
{
	Fixture f;
	g_autoptr(GArray) path = NULL;
	g_autoptr(GError) error = NULL;
	gint s[3] = { 2, 3, 2 };       /* in the air: settles down to y = 1 */
	gint g[3] = { 2, 1, 20 };
	gint x;

	fixture_init (&f);
	/* a low ceiling at y = 2 across z = 10: only 1 cell of headroom */
	for (x = 0; x < 24; x++)
		lrg_voxel_world_set_voxel (f.world, x, 2, 10, f.stone);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, g, &error);
	g_assert_null (path);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED);
	g_clear_error (&error);

	/* a one-cell agent fits */
	lrg_voxel_pathfinder_set_agent (f.pf, 1, 1, 3);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, g, NULL);
	g_assert_nonnull (path);
	g_assert_cmpint (g_array_index (path, gint, 1), ==, 1);

	/* no standable goal */
	{
		gint sky[3] = { 2, 40, 2 };
		g_autoptr(GArray) none = lrg_voxel_pathfinder_find_path (f.pf, s, sky, &error);

		g_assert_null (none);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	}
	fixture_clear (&f);
}

static void
test_nav_diagonal_corners (void)
{
	Fixture f;
	g_autoptr(GArray) path = NULL;
	gint s[3] = { 5, 1, 5 };
	gint g[3] = { 6, 1, 6 };

	fixture_init (&f);
	/* blocks at (6, 5) and (5, 6): the diagonal squeezes between two
	 * corners and must go around */
	lrg_voxel_world_set_voxel (f.world, 6, 1, 5, f.stone);
	lrg_voxel_world_set_voxel (f.world, 6, 2, 5, f.stone);
	lrg_voxel_world_set_voxel (f.world, 5, 1, 6, f.stone);
	lrg_voxel_world_set_voxel (f.world, 5, 2, 6, f.stone);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, g, NULL);
	g_assert_nonnull (path);
	assert_connected (&f, path);
	g_assert_cmpuint (path->len / 3, >, 2);
	fixture_clear (&f);
}

static void
test_nav_limit (void)
{
	Fixture f;
	g_autoptr(GArray) path = NULL;
	g_autoptr(GError) error = NULL;
	gint s[3] = { 0, 1, 0 };
	gint g[3] = { 23, 1, 23 };
	gint z;
	gint y;

	fixture_init (&f);
	/* an unreachable goal behind a full wall: the search stops at the bound */
	for (z = 0; z < 24; z++)
		for (y = 1; y <= 3; y++)
			lrg_voxel_world_set_voxel (f.world, 20, y, z, f.stone);
	lrg_voxel_pathfinder_set_max_nodes (f.pf, 50);
	path = lrg_voxel_pathfinder_find_path (f.pf, s, g, &error);
	g_assert_null (path);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED);
	g_assert_cmpuint (lrg_voxel_pathfinder_get_last_expanded (f.pf), <=, 50);
	fixture_clear (&f);
}

static void
test_nav_poly_mesh (void)
{
	Fixture f;
	g_autoptr(LrgNavPolyMesh) mesh = lrg_nav_poly_mesh_new ();
	g_autoptr(GError)         error = NULL;
	g_autofree gfloat        *pts = NULL;
	gfloat start[3] = { 2.5f, 1.0f, 2.5f };
	gfloat goal[3] = { 20.5f, 1.0f, 20.5f };
	gfloat ext[3] = { 1.0f, 2.0f, 1.0f };
	guint  n = 0;
	gint   z;
	gint   y;

	fixture_init (&f);
	/* a wall with a gap: the baked mesh routes through it */
	for (z = 0; z < 24; z++)
		for (y = 1; y <= 3; y++)
			if (z < 18 || z > 20)
				lrg_voxel_world_set_voxel (f.world, 11, y, z, f.stone);
	g_assert_cmpuint (lrg_voxel_world_add_to_nav_poly_mesh (f.world, mesh, 0, 0, 0, 0, 0, 0), >, 0);
	g_assert_true (lrg_nav_poly_mesh_bake (mesh, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_nav_poly_mesh_get_polygon_count (mesh), >, 0);
	pts = lrg_nav_poly_mesh_find_path (mesh, start, goal, ext, 10000, NULL, NULL, NULL, &n, &error);
	g_assert_no_error (error);
	g_assert_nonnull (pts);
	g_assert_cmpuint (n, >=, 6);
	fixture_clear (&f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/nav/open-floor", test_nav_open_floor);
	g_test_add_func ("/voxel/nav/wall-gap-edit", test_nav_wall_gap_and_edit);
	g_test_add_func ("/voxel/nav/step-drop", test_nav_step_and_drop);
	g_test_add_func ("/voxel/nav/headroom-settle", test_nav_headroom_and_settle);
	g_test_add_func ("/voxel/nav/diagonal-corners", test_nav_diagonal_corners);
	g_test_add_func ("/voxel/nav/limit", test_nav_limit);
	g_test_add_func ("/voxel/nav/poly-mesh", test_nav_poly_mesh);

	return g_test_run ();
}
