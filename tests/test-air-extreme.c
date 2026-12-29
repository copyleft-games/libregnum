/* test-air-extreme.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What nobody means to give the grid, the waves and the sound of the air, but
 * code, levels and files do: sizes that are zero, huge, infinite or no number,
 * shapes without an area or a light year away, files that are cut short.  Each
 * case runs in a child with a limit for time and memory: one that runs away
 * must not take the machine with it.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#ifdef G_OS_UNIX
#include <sys/resource.h>
#endif
#include <libregnum.h>

#define MOST_BYTES ((rlim_t) 3 * 1024 * 1024 * 1024)
/* for what hangs, not for what is slow beside other programs */
#define MOST_TIME  (900 * G_USEC_PER_SEC)

/* Tools that watch every access make minutes of the largest cases, and take
 * memory of their own. */
static gboolean
is_too_large (void)
{
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		return FALSE;
	g_test_skip ("too large for a memory checker");
	return TRUE;
}

/* The child goes on, limited; for the parent it is over. */
static gboolean
in_child (void)
{
	if (!g_test_subprocess ())
	{
		g_test_trap_subprocess (NULL, MOST_TIME, G_TEST_SUBPROCESS_DEFAULT);
		if (g_test_trap_reached_timeout ())
			g_test_message ("took longer than %d s", (gint) (MOST_TIME / G_USEC_PER_SEC));
		g_test_trap_assert_passed ();
		return FALSE;
	}
#if defined (G_OS_UNIX) && !defined (__SANITIZE_ADDRESS__)
	{
		struct rlimit limit = { MOST_BYTES, MOST_BYTES };

		g_assert_cmpint (setrlimit (RLIMIT_DATA, &limit), ==, 0);
	}
#endif
	/* being told off is an answer */
	g_log_set_always_fatal (G_LOG_LEVEL_ERROR);
	return TRUE;
}

static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };

static void
matrix_at (gfloat *m,
           gfloat  x,
           gfloat  y,
           gfloat  z,
           gfloat  scale)
{
	lrg_math3d_identity (m);
	m[0] = m[5] = m[10] = scale;
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

/* A closed box of 4 x 3 x 4 m and what is in it. */
static LrgAirGrid *
small_room (void)
{
	const gfloat min[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat size[3] = { 6.0f, 5.0f, 6.0f };
	static const gfloat walls[6][6] = {
		{ -0.1f, 1.5f, 2.0f, 0.1f, 1.7f, 2.2f }, { 4.1f, 1.5f, 2.0f, 0.1f, 1.7f, 2.2f }, { 2.0f, -0.1f, 2.0f, 2.2f, 0.1f, 2.2f },
		{ 2.0f, 3.1f, 2.0f, 2.2f, 0.1f, 2.2f }, { 2.0f, 1.5f, -0.1f, 2.2f, 1.7f, 0.1f }, { 2.0f, 1.5f, 4.1f, 2.2f, 1.7f, 0.1f }
	};
	LrgAirGrid *grid = lrg_air_grid_new (min, size, 0.125f);
	guint       i;

	for (i = 0; i < 6; i++)
	{
		gfloat m[16];

		matrix_at (m, walls[i][0], walls[i][1], walls[i][2], 1.0f);
		g_assert_cmpuint (lrg_air_grid_add_box (grid, &walls[i][3], m, 1), !=, LRG_AIR_NO_SHAPE);
	}
	return grid;
}

/* The room is as it was: volume within a few per cent. */
static void
still_a_room (LrgAirGrid *grid)
{
	const gfloat              inside[3] = { 2.0f, 1.5f, 2.0f };
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const LrgAirRoom         *room;

	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	room = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, inside));
	g_assert_nonnull (room);
	g_assert_cmpfloat (fabsf (room->volume - 48.0f), <, 2.0f);
}

/* ==========================================================================
 * The grid
 * ========================================================================== */

/* A level of kilometres with cells for a cottage. */
static void
test_huge_grid (void)
{
	const gfloat              size[3] = { 4096.0f, 1024.0f, 4096.0f };
	const gfloat              ground[3] = { 2000.0f, 5.0f, 2000.0f };
	g_autoptr(LrgAirGrid)     grid = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     n[3];
	gfloat                    m[16];
	guint                     k;

	if (is_too_large () || !in_child ())
		return;
	grid = lrg_air_grid_new (zero, size, 0.02f);
	g_assert_nonnull (grid);
	matrix_at (m, 2000.0f, 5.0f, 2000.0f, 1.0f);
	lrg_air_grid_add_box (grid, ground, m, 1);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	/* all of the place, with larger cells */
	lrg_air_snapshot_get_n_cells (snap, 0, n);
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat (n[k] * lrg_air_snapshot_get_cell_size (snap, 0), >=, 0.99f * size[k]);
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (snap), >=, 1);
}

/* Four kilometres of hills are not read every half metre: that is 67 million
 * points. */
static void
test_huge_land (void)
{
	const gfloat              min[3] = { -2048.0f, -64.0f, -2048.0f };
	const gfloat              size[3] = { 4096.0f, 128.0f, 4096.0f };
	const gfloat              above[3] = { 10.5f, 55.0f, 20.5f };
	const gfloat              down[3] = { 0.0f, -1.0f, 0.0f };
	g_autofree gchar         *dir = NULL;
	g_autofree gchar         *path = NULL;
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(LrgEntity3D)    entity = NULL;
	g_autoptr(LrgComponent)   land = NULL;
	g_autoptr(LrgAirGrid)     grid = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	LrgAirHit                 hit;
	gfloat                    y;

	if (is_too_large () || !in_child ())
		return;
	dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	path = g_build_filename (dir, "huge.landscape.yaml", NULL);
	g_assert_true (g_file_set_contents (path, "type: landscape\nseed: 5\ncells: 256\ncell-size: 16\nhills: 20\nhill-size: 700\nrim: 0\n", -1, NULL));
	world = lrg_world3d_new ();
	entity = lrg_entity3d_new_with_name ("Land");
	lrg_world3d_add_entity (world, entity);
	land = LRG_COMPONENT (lrg_landscape_component_new (path));
	lrg_entity3d_add_component (entity, land);
	grid = lrg_air_grid_new (min, size, 0.25f);
	g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), >, 0);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	g_assert_true (lrg_landscape_component_height_at (LRG_LANDSCAPE_COMPONENT (land), above[0], above[2], &y));
	g_assert_true (lrg_air_snapshot_trace (snap, above, down, 110.0f, &hit));
	g_assert_cmpfloat (fabsf (hit.position[1] - y), <, 0.5f);
	g_unlink (path);
	g_rmdir (dir);
}

static void
test_strange_grids (void)
{
	static const gfloat bad[] = { 0.0f, -1.0f, 1e-30f, 1e30f, INFINITY, -INFINITY, NAN };
	const gfloat        fine[3] = { 4.0f, 4.0f, 4.0f };
	guint               i;
	guint               k;

	if (!in_child ())
		return;
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgAirGrid) by_cell = lrg_air_grid_new (zero, fine, bad[i]);

		if (by_cell != NULL)
			lrg_air_grid_update (by_cell);
		for (k = 0; k < 3; k++)
		{
			gfloat                other[3] = { 4.0f, 4.0f, 4.0f };
			g_autoptr(LrgAirGrid) by_size = NULL;
			g_autoptr(LrgAirGrid) by_min = NULL;

			other[k] = bad[i];
			by_size = lrg_air_grid_new (zero, other, 0.25f);
			if (by_size != NULL)
				lrg_air_grid_update (by_size);
			by_min = lrg_air_grid_new (other, fine, 0.25f);
			if (by_min != NULL)
				lrg_air_grid_update (by_min);
			if (!isfinite (bad[i]))
			{
				g_assert_null (by_size);
				g_assert_null (by_min);
			}
		}
	}
}

/* Shapes that are nowhere, everywhere or nothing leave the room as it is, and
 * take no time. */
static void
test_strange_shapes (void)
{
	static const gfloat   triangles[][9] = {
		{ 0, 0, 0, 1, 1, 1, 2, 2, 2 },                          /* no area */
		{ 1, 1, 1, 1, 1, 1, 1, 1, 1 },
		{ 0, 0, 0, 1e-30f, 0, 0, 0, 1e-30f, 0 },
		{ 1e10f, 0, 0, 1e10f, 1, 0, 1e10f, 0, 1 },              /* far */
		{ -1e30f, -1e30f, 1e30f, 1e30f, -1e30f, 1e30f, 0, 1e30f, 1e30f },
		{ 3e38f, 3e38f, 3e38f, -3e38f, 3e38f, 3e38f, 0, -3e38f, 3e38f }
	};
	static const gfloat   places[][4] = {
		{ 1e10f, 1e10f, 1e10f, 1.0f }, { -1e30f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1e9f, 0.0f, 1e6f }, { 0.0f, 0.0f, 0.0f, 0.0f },
		{ NAN, 0.0f, 0.0f, 1.0f }, { 0.0f, INFINITY, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, NAN }, { 1e38f, 1e38f, 1e38f, 1e38f }
	};
	const gfloat          half[3] = { 0.5f, 0.5f, 0.5f };
	g_autoptr(LrgAirGrid) grid = NULL;
	const guint32         indices[3] = { 0, 1, 2 };
	const guint8          no_material[1] = { 200 };
	guint                 i;

	if (!in_child ())
		return;
	grid = small_room ();
	for (i = 0; i < G_N_ELEMENTS (triangles); i++)
		(void) lrg_air_grid_add_mesh (grid, triangles[i], 9, indices, 3, NULL, 1, NULL);
	(void) lrg_air_grid_add_mesh (grid, triangles[0], 9, indices, 3, NULL, 1, no_material);
	still_a_room (grid);
	for (i = 0; i < G_N_ELEMENTS (places); i++)
	{
		gfloat m[16];
		guint  shape;

		matrix_at (m, places[i][0], places[i][1], places[i][2], places[i][3]);
		shape = lrg_air_grid_add_box (grid, half, m, 1);
		still_a_room (grid);
		if (shape != LRG_AIR_NO_SHAPE)
			lrg_air_grid_remove_shape (grid, shape);
		/* the same for one that was fine and moves there and back */
		matrix_at (m, 1.0f, 1.5f, 1.0f, 0.01f);
		shape = lrg_air_grid_add_box (grid, half, m, 1);
		lrg_air_grid_update (grid);
		matrix_at (m, places[i][0], places[i][1], places[i][2], places[i][3]);
		lrg_air_grid_set_shape_matrix (grid, shape, m);
		still_a_room (grid);
		lrg_air_grid_remove_shape (grid, shape);
	}
	still_a_room (grid);
}

/* A number of a material that is not there means the first. */
static void
test_strange_materials (void)
{
	const gfloat              wall[18] = { 2, 0, 0, 2, 3, 0, 2, 0, 4, 2, 3, 0, 2, 3, 4, 2, 0, 4 };
	const guint8              numbers[2] = { 0, 200 };
	const gfloat              from[3] = { 1.0f, 1.5f, 1.0f };
	const gfloat              ahead[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat              nothing[LRG_AIR_N_BANDS] = { NAN, INFINITY, -INFINITY, -1.0f, 2.0f, NAN, NAN, NAN };
	g_autoptr(LrgAirGrid)     grid = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirMaterial) material = NULL;
	LrgAirHit                 hit;
	guint                     i;

	if (!in_child ())
		return;
	grid = small_room ();
	lrg_air_grid_add_mesh (grid, wall, 18, NULL, 0, NULL, 1, numbers);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	g_assert_true (lrg_air_snapshot_trace (snap, from, ahead, 10.0f, &hit));
	g_assert_cmpfloat (hit.distance, <, 1.1f);
	g_assert_nonnull (lrg_air_snapshot_get_material (snap, hit.material));

	material = lrg_air_material_new ("nothing");
	lrg_air_material_set_absorption (material, nothing);
	lrg_air_material_set_scattering (material, nothing);
	lrg_air_material_set_leakage (material, NAN);
	lrg_air_material_set_wall_mass (material, INFINITY);
	lrg_air_material_set_thermal (material, NAN, -1.0f, INFINITY);
	for (i = 0; i < LRG_AIR_N_BANDS; i++)
	{
		g_assert_true (isfinite (lrg_air_material_get_absorption (material, i)));
		g_assert_true (isfinite (lrg_air_material_get_scattering (material, i)));
		g_assert_true (isfinite (lrg_air_material_get_transmission (material, i)));
	}
}

/* Questions about places that are none. */
static void
test_strange_places (void)
{
	static const gfloat       bad[] = { NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 3e9f };
	g_autoptr(LrgAirGrid)     grid = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirPaths)    paths = NULL;
	guint                     i;
	guint                     k;

	if (!in_child ())
		return;
	grid = small_room ();
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	paths = lrg_air_paths_new (snap);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (k = 0; k < 3; k++)
		{
			gfloat     p[3] = { 2.0f, 1.5f, 2.0f };
			gfloat     q[3] = { 1.0f, 1.0f, 1.0f };
			gfloat     loss[LRG_AIR_N_BANDS];
			gfloat     decay[LRG_AIR_N_BANDS * 16];
			LrgAirHit  hit;
			LrgAirPath path;
			LrgAirEcho echoes[4];
			guint      b;

			p[k] = bad[i];
			g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, p), ==, 0);
			g_assert_false (lrg_air_snapshot_trace (snap, p, q, 10.0f, &hit));
			(void) lrg_air_snapshot_trace (snap, q, p, 10.0f, &hit);
			(void) lrg_air_snapshot_get_wall_loss (snap, p, q, loss);
			(void) lrg_air_snapshot_get_wall_loss (snap, q, p, loss);
			lrg_air_paths_set_listener (paths, q, 50.0f);
			(void) lrg_air_paths_find (paths, p, &path);
			(void) lrg_air_paths_find_echoes (paths, p, echoes, 4);
			lrg_air_paths_get_decay (paths, p, TRUE, 0.02f, 16, decay);
			for (b = 0; b < G_N_ELEMENTS (decay); b++)
				g_assert_true (isfinite (decay[b]));
			lrg_air_paths_set_listener (paths, p, 50.0f);
			(void) lrg_air_paths_find (paths, q, &path);
			lrg_air_paths_get_decay (paths, q, TRUE, 0.02f, 16, decay);
		}
}

/* ==========================================================================
 * Waves
 * ========================================================================== */

/* More cells than there is memory for are refused, whatever their number wraps
 * to in 32 bits. */
static void
test_huge_wave (void)
{
	const gfloat size[3] = { 512.0f, 32.0f, 512.0f };
	guint        level;

	if (!in_child ())
		return;
	for (level = 0; level < 2; level++)
	{
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (zero, size, 0.125f);
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (grid);
		g_autoptr(GError)         error = NULL;
		g_autoptr(LrgAirWave)     wave = lrg_air_wave_new (snap, level, NULL, NULL, 0.0f, LRG_AIR_BACKEND_CPU, NULL, &error);

		g_assert_null (wave);
		g_assert_nonnull (error);
	}
}

static void
test_strange_waves (void)
{
	static const gfloat       bad[] = { NAN, INFINITY, -INFINITY, 1e30f };
	g_autoptr(LrgAirGrid)     grid = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const gfloat              click[3] = { NAN, 1.0f, -1.0f };
	const gfloat              here[3] = { 2.0f, 1.5f, 2.0f };
	guint                     i;

	if (!in_child ())
		return;
	grid = small_room ();
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		const gfloat          p[3] = { bad[i], bad[i], bad[i] };
		const gfloat          low[3] = { -bad[i], -bad[i], -bad[i] };
		g_autoptr(LrgAirWave) wave = lrg_air_wave_new (snap, 1, low, p, bad[i], LRG_AIR_BACKEND_CPU, NULL, NULL);
		const gfloat         *heard;
		guint                 n;
		guint                 k;

		if (wave == NULL)
			wave = lrg_air_wave_new (snap, 1, NULL, NULL, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL);
		g_assert_nonnull (wave);
		g_assert_false (lrg_air_wave_play (wave, p, click, 3));
		g_assert_cmpint (lrg_air_wave_add_listener (wave, p), ==, -1);
		(void) lrg_air_wave_play (wave, here, click, 3);
		(void) lrg_air_wave_add_listener (wave, here);
		lrg_air_wave_run (wave, 20);
		heard = lrg_air_wave_get_recording (wave, 0, TRUE, &n);
		for (k = 0; k < n; k++)
			g_assert_true (isfinite (heard[k]));
	}
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static void
test_broken_files (void)
{
	const gfloat               a[3] = { 1.0f, 1.5f, 1.0f };
	const gfloat               b[3] = { 3.0f, 1.5f, 3.0f };
	const gfloat               none[3] = { NAN, 0.0f, 0.0f };
	g_autoptr(LrgAirGrid)      grid = NULL;
	g_autoptr(LrgAirSnapshot)  snap = NULL;
	g_autoptr(LrgAirPaths)     paths = NULL;
	g_autoptr(LrgAirResponses) made = NULL;
	g_autoptr(LrgAirResponses) again = NULL;
	g_autoptr(GRand)           rand = g_rand_new_with_seed (5);
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *dir = NULL;
	g_autofree gchar          *path = NULL;
	g_autofree gchar          *data = NULL;
	gsize                      length;
	guint                      refused = 0;
	guint                      i;

	if (!in_child ())
		return;
	dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	path = g_build_filename (dir, "broken.rair", NULL);
	grid = small_room ();
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	made = lrg_air_responses_new ();
	lrg_air_responses_add_place (made, a);
	lrg_air_responses_add_place (made, b);
	/* a place that is none does not make the file one that cannot be read */
	(void) lrg_air_responses_add_place (made, none);
	g_assert_true (lrg_air_responses_measure (made, snap, 1, 0, 0.1f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_air_responses_save (made, path, &error));
	g_assert_no_error (error);
	again = lrg_air_responses_load (path, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_air_responses_get_n_pairs (again), ==, lrg_air_responses_get_n_pairs (made));
	g_assert_true (g_file_get_contents (path, &data, &length, NULL));
	paths = lrg_air_paths_new (snap);
	lrg_air_paths_set_listener (paths, b, 30.0f);
	for (i = 0; i < 600; i++)
	{
		g_autofree gchar          *copy = g_memdup2 (data, length);
		g_autoptr(LrgAirResponses) loaded = NULL;
		const gboolean             shorter = i % 2 == 0;
		const gsize                n = shorter ? (gsize) g_rand_int_range (rand, 0, (gint32) length) : length;
		guint                      k;

		for (k = 0; k < 4 && !shorter; k++)
			copy[g_rand_int_range (rand, 0, (gint32) MIN (length, 400u))] = (gchar) g_rand_int_range (rand, 0, 256);
		g_assert_true (g_file_set_contents (path, copy, (gssize) n, NULL));
		loaded = lrg_air_responses_load (path, NULL);
		refused += loaded == NULL ? 1u : 0u;
		if (shorter)
			g_assert_null (loaded);
		if (loaded != NULL)
		{
			/* what gets through has to be harmless */
			guint              m;
			g_autofree gfloat *x = lrg_air_responses_make_response (loaded, paths, a, 48000, 0.1f, &m, NULL);

			for (k = 0; k < m; k++)
				g_assert_true (isfinite (x[k]));
		}
	}
	g_test_message ("%u of %u broken files refused", refused, i);
	g_unlink (path);
	g_rmdir (dir);
}

/* ==========================================================================
 * Sound
 * ========================================================================== */

/* One bad number must not stay in a filter for ever. */
static void
test_strange_sounds (void)
{
	static const gfloat    bad[] = { NAN, INFINITY, -INFINITY, 1e38f };
	const gfloat           here[3] = { 1.0f, 1.5f, 1.0f };
	const gfloat           there[3] = { 3.0f, 1.5f, 3.0f };
	g_autofree gfloat     *x = NULL;
	g_autofree gfloat     *tone = NULL;
	g_autoptr(LrgAirGrid)  grid = NULL;
	g_autoptr(LrgAirSound) sound = NULL;
	gfloat                 peak = 0.0f;
	guint                  good;
	guint                  i;
	guint                  k;

	if (!in_child ())
		return;
	x = g_new0 (gfloat, 9600);
	tone = g_new (gfloat, 4800);
	for (i = 0; i < 4800; i++)
		tone[i] = sinf (0.1f * (gfloat) i);
	grid = small_room ();
	lrg_air_grid_update (grid);
	sound = lrg_air_sound_new (48000, 16);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_live (sound, 0.5f, 0.1f, 12.0f, NULL);
	lrg_air_sound_set_grid (sound, grid);
	lrg_air_sound_set_listener (sound, here, NULL, NULL);
	good = lrg_air_sound_play (sound, tone, 4800, TRUE, there);
	g_assert_cmpuint (good, !=, 0);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		const gfloat p[3] = { bad[i], bad[i], bad[i] };
		const gfloat samples[3] = { 0.5f, bad[i], 0.5f };
		guint        id;

		lrg_air_sound_set_listener (sound, p, p, p);
		lrg_air_sound_move (sound, good, p, p);
		/* a gain that is large but a number is what was asked for */
		if (!isfinite (bad[i]))
			lrg_air_sound_set_gain (sound, good, bad[i] > 0.0f ? NAN : bad[i]);
		(void) lrg_air_sound_play (sound, tone, 4800, FALSE, p);
		id = lrg_air_sound_play (sound, samples, 3, TRUE, there);
		lrg_air_sound_set_full_scale (sound, bad[i]);
		lrg_air_sound_follow (sound, bad[i]);
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, x, 4800, 2);
		lrg_air_sound_set_listener (sound, here, NULL, NULL);
		lrg_air_sound_move (sound, good, there, NULL);
		lrg_air_sound_set_gain (sound, good, 1.0f);
		lrg_air_sound_stop (sound, id);
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, x, 4800, 2);
	}
	for (i = 0; i < 10; i++)
	{
		memset (x, 0, 9600 * sizeof (gfloat));
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, x, 4800, 2);
	}
	for (k = 0; k < 9600; k++)
	{
		g_assert_true (isfinite (x[k]));
		peak = MAX (peak, fabsf (x[k]));
	}
	g_test_message ("afterwards the tone has %.2f Pa", (gdouble) peak);
	g_assert_cmpfloat (peak, >, 0.1f);
	/* a hard room of 48 m3 makes some 15 dB more of it */
	g_assert_cmpfloat (peak, <, 60.0f);
}

/* ==========================================================================
 * Coming and going
 * ========================================================================== */

/* Threads and open files of this process, and the memory it has in use. */
static void
count_things (guint   *out_threads,
              guint   *out_files,
              gdouble *out_megabytes)
{
	static const gchar *const where[2] = { "/proc/self/task", "/proc/self/fd" };
	g_autofree gchar         *text = NULL;
	guint                     n[2] = { 0, 0 };
	guint                     i;

	*out_threads = *out_files = 0;
	*out_megabytes = 0.0;
#ifdef G_OS_WIN32
	/* Wine shows the host's, where "self" is the server that all programs share */
	return;
#endif
	for (i = 0; i < 2; i++)
	{
		g_autoptr(GDir) dir = g_dir_open (where[i], 0, NULL);

		while (dir != NULL && g_dir_read_name (dir) != NULL)
			n[i]++;
	}
	*out_threads = n[0];
	*out_files = n[1];
	if (g_file_get_contents ("/proc/self/statm", &text, NULL, NULL))
	{
		g_auto(GStrv) parts = g_strsplit (text, " ", 3);

		if (g_strv_length (parts) > 1)
			*out_megabytes = g_ascii_strtod (parts[1], NULL) * 4096.0 / 1048576.0;
	}
}

/* A level with sound in it comes and goes 150 times, also in the middle of
 * whatever its threads do, and leaves nothing behind. */
static void
test_come_and_go (void)
{
	const gfloat ear[3] = { 1.0f, 1.5f, 1.0f };
	const gfloat there[3] = { 3.0f, 1.5f, 3.0f };
	const guint  rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 25u : 150u;
	gfloat       tone[480];
	guint        threads[2];
	guint        files[2];
	gdouble      megabytes[2];
	gdouble      longest = 0.0;
	guint        i;

	if (!in_child ())
		return;
	for (i = 0; i < G_N_ELEMENTS (tone); i++)
		tone[i] = sinf (0.1f * (gfloat) i);
	for (i = 0; i < rounds; i++)
	{
		LrgWorld3D           *world = lrg_world3d_new ();
		LrgAudioMixer        *mixer = lrg_audio_mixer_new (i % 2 == 0 ? 48000 : 44100, 2);
		LrgEntity3D          *entity = lrg_entity3d_new_with_name ("Air");
		LrgAirSoundComponent *air = lrg_air_sound_component_new ();
		LrgAirGrid           *grid = small_room ();
		LrgAirSound          *sound;
		gint64                start;
		guint                 k;

		g_object_set (air, "size-x", 6.0f, "size-y", 4.0f, "size-z", 6.0f, "cell", 0.25f, "reach", 4.0f, NULL);
		lrg_air_sound_component_set_mixer (air, mixer);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (air));
		lrg_world3d_add_entity (world, entity);
		lrg_world3d_set_audio_listener (world, entity);
		sound = lrg_air_sound_component_get_sound (air);
		(void) lrg_air_sound_play (sound, tone, 480, TRUE, there);
		for (k = 0; k < i % 5u; k++)
		{
			g_autofree gfloat *out = NULL;
			gsize              n;

			lrg_world3d_step (world, 1.0f / 60.0f);
			out = lrg_audio_mixer_render (mixer, 800, &n);
			g_usleep (500 * (i % 4u));
		}
		/* a second one of these on a grid that is still being made */
		if (i % 3 == 0)
		{
			g_autoptr(LrgAirSound) other = lrg_air_sound_new (48000, 4);

			(void) lrg_air_grid_update_in_background (grid, 0);
			lrg_air_sound_set_grid (other, grid);
			lrg_air_sound_set_listener (other, ear, NULL, NULL);
			(void) lrg_air_sound_play (other, tone, 480, TRUE, there);
			lrg_air_sound_update (other);
		}
		if (i % 7 == 1)
			lrg_component_set_enabled (LRG_COMPONENT (air), FALSE);
		if (i % 7 == 2)
			lrg_entity3d_remove_component (entity, LRG_COMPONENT (air));
		if (i % 7 == 3)
			lrg_world3d_remove_entity (world, entity);
		if (i % 2 == 0)
			g_clear_object (&mixer);
		start = g_get_monotonic_time ();
		g_object_unref (air);
		g_object_unref (entity);
		g_object_unref (world);
		g_clear_object (&mixer);
		g_object_unref (grid);
		longest = MAX (longest, (gdouble) (g_get_monotonic_time () - start) * 1e-3);
		if (i == rounds / 3u)
			count_things (&threads[0], &files[0], &megabytes[0]);
	}
	count_things (&threads[1], &files[1], &megabytes[1]);
	g_test_message ("threads %u to %u, files %u to %u, %.0f to %.0f MiB; %.1f ms at most to go", threads[0], threads[1], files[0], files[1],
	                megabytes[0], megabytes[1], longest);
	g_print ("# threads %u to %u, files %u to %u, %.0f to %.0f MiB; %.1f ms at most to go\n", threads[0], threads[1], files[0], files[1],
	         megabytes[0], megabytes[1], longest);
	g_assert_cmpuint (threads[1], <=, threads[0] + 2u);
	g_assert_cmpuint (files[1], <=, files[0] + 1u);
	g_assert_cmpfloat (megabytes[1], <, 1.25 * megabytes[0] + 30.0);
}

int
main (int   argc,
      char *argv[])
{
	g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-extreme/huge-grid", test_huge_grid);
	g_test_add_func ("/air-extreme/huge-land", test_huge_land);
	g_test_add_func ("/air-extreme/strange-grids", test_strange_grids);
	g_test_add_func ("/air-extreme/strange-shapes", test_strange_shapes);
	g_test_add_func ("/air-extreme/strange-materials", test_strange_materials);
	g_test_add_func ("/air-extreme/strange-places", test_strange_places);
	g_test_add_func ("/air-extreme/huge-wave", test_huge_wave);
	g_test_add_func ("/air-extreme/strange-waves", test_strange_waves);
	g_test_add_func ("/air-extreme/broken-files", test_broken_files);
	g_test_add_func ("/air-extreme/strange-sounds", test_strange_sounds);
	g_test_add_func ("/air-extreme/come-and-go", test_come_and_go);
	return g_test_run ();
}
