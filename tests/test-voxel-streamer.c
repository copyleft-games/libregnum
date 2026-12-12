/* test-voxel-streamer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelStreamer, headless: the wanted set around viewers loads and
 * matches the generator, moving away unloads, edits are saved on unload
 * and restored on return, cancelled work leaves nothing behind, meshes
 * reach the renderer and match a direct mesh, edits re-mesh, levels of
 * detail appear with distance, worker counts do not change the result,
 * damaged regions fall back to generation, and a streamer can be
 * dropped with work in flight. Also lrg_voxel_volume_downsample().
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define WAIT_MS (60000)

typedef struct
{
	LrgVoxelWorld          *world;
	LrgVoxelNoiseGenerator *gen;
	guint16                 stone;
	guint16                 grass;
	guint16                 marker;
} Fixture;

static void
fixture_init (Fixture *f)
{
	LrgVoxelBlockRegistry *reg;

	f->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (f->world);
	f->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	lrg_voxel_block_registry_add (reg, "dirt", NULL);
	f->grass = lrg_voxel_block_registry_add (reg, "grass", NULL);
	f->marker = lrg_voxel_block_registry_add (reg, "marker", NULL);
	f->gen = lrg_voxel_noise_generator_new (reg, 99);
	lrg_voxel_noise_generator_set_terrain (f->gen, 20.0f, 8.0f, 0.03f, 3);
}

static void
fixture_clear (Fixture *f)
{
	g_clear_object (&f->gen);
	g_clear_object (&f->world);
}

/* remove_tree:
 * Deletes a scratch directory of region files. */
static void
remove_tree (const gchar *dir)
{
	g_autoptr(GDir) d = g_dir_open (dir, 0, NULL);
	const gchar *name;

	if (d == NULL)
		return;
	while ((name = g_dir_read_name (d)) != NULL)
	{
		g_autofree gchar *path = g_build_filename (dir, name, NULL);

		g_remove (path);
	}
	g_rmdir (dir);
}

static void
test_load_around_viewer (void)
{
	Fixture f;
	g_autoptr(LrgVoxelStreamer) s = NULL;
	LrgVoxelStreamerStats st;
	gint cx;
	gint cz;
	gint min_cy;
	gint max_cy;

	fixture_init (&f);
	s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));
	g_assert_true (lrg_voxel_streamer_get_world (s) == f.world);
	lrg_voxel_streamer_set_load_radius (s, 2);
	lrg_voxel_streamer_set_height_range (s, 1, 0);
	lrg_voxel_streamer_get_height_range (s, &min_cy, &max_cy);
	g_assert_cmpint (min_cy, ==, 0);
	g_assert_cmpint (max_cy, ==, 1);
	lrg_voxel_streamer_set_worker_count (s, 3);
	g_assert_cmpuint (lrg_voxel_streamer_get_worker_count (s), ==, 3);
	lrg_voxel_streamer_add_viewer (s, 16.0, 20.0, 16.0);

	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
	g_assert_true (lrg_voxel_streamer_is_idle (s));
	lrg_voxel_streamer_get_stats (s, &st);
	/* radius 2: 13 columns, 2 rows */
	g_assert_cmpuint (st.wanted, ==, 26);
	g_assert_cmpuint (st.loaded, ==, 26);
	g_assert_cmpuint (st.generated, ==, 26);
	g_assert_cmpuint (st.in_flight, ==, 0);

	/* every chunk is exactly what the generator makes */
	for (cz = -2; cz <= 2; cz++)
		for (cx = -2; cx <= 2; cx++)
		{
			LrgVoxelChunk *have = lrg_voxel_world_get_chunk (f.world, cx, 0, cz);
			g_autoptr(LrgVoxelChunk) want = NULL;

			if (cx * cx + cz * cz > 4)
			{
				g_assert_null (have);
				continue;
			}
			g_assert_nonnull (have);
			want = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (f.gen), cx, 0, cz);
			g_assert_true (lrg_voxel_chunk_equal (have, want));
		}
	g_assert_false (lrg_voxel_world_has_chunk (f.world, 0, 2, 0));
	fixture_clear (&f);
}

static void
test_move_unload_save_restore (void)
{
	Fixture f;
	g_autoptr(LrgVoxelStreamer)    s = NULL;
	g_autoptr(LrgVoxelRegionStore) store = NULL;
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-voxel-stream-XXXXXX", NULL);
	LrgVoxelStreamerStats st;
	guint viewer;

	fixture_init (&f);
	store = lrg_voxel_region_store_new (dir);
	s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));
	lrg_voxel_streamer_set_region_store (s, store);
	g_assert_true (lrg_voxel_streamer_get_region_store (s) == store);
	lrg_voxel_streamer_set_load_radius (s, 1);
	lrg_voxel_streamer_set_unload_margin (s, 1);
	g_assert_cmpuint (lrg_voxel_streamer_get_unload_margin (s), ==, 1);
	lrg_voxel_streamer_set_height_range (s, 0, 0);
	viewer = lrg_voxel_streamer_add_viewer (s, 16.0, 20.0, 16.0);
	g_assert_cmpuint (viewer, !=, 0);
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));

	/* edit the origin chunk, then walk far away: it is saved and unloaded */
	lrg_voxel_world_set_voxel (f.world, 5, 30, 5, f.marker);
	lrg_voxel_streamer_set_viewer (s, viewer, 16.0 + 32 * 20, 20.0, 16.0);
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
	g_assert_false (lrg_voxel_world_has_chunk (f.world, 0, 0, 0));
	g_assert_true (lrg_voxel_world_has_chunk (f.world, 20, 0, 0));
	lrg_voxel_streamer_get_stats (s, &st);
	g_assert_cmpuint (st.unloaded, >=, 5);
	g_assert_cmpuint (st.saved, ==, 1);
	lrg_voxel_region_store_flush (store, NULL);

	/* come back: the edit is restored from the store and stays modified */
	lrg_voxel_streamer_set_viewer (s, viewer, 16.0, 20.0, 16.0);
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f.world, 5, 30, 5), ==, f.marker);
	g_assert_true (lrg_voxel_world_is_chunk_modified (f.world, 0, 0, 0));
	lrg_voxel_streamer_get_stats (s, &st);
	g_assert_cmpuint (st.restored, ==, 1);

	/* save() writes what is modified now */
	g_assert_true (lrg_voxel_streamer_save (s, NULL));
	g_assert_false (lrg_voxel_world_is_chunk_modified (f.world, 0, 0, 0));
	lrg_voxel_streamer_remove_viewer (s, viewer);
	g_clear_object (&s);
	g_clear_object (&store);
	remove_tree (dir);
	fixture_clear (&f);
}

static void
test_cancellation (void)
{
	Fixture f;
	g_autoptr(LrgVoxelStreamer) s = NULL;
	LrgVoxelStreamerStats st;
	g_autoptr(GArray) coords = NULL;
	guint viewer;
	guint i;
	gint  step;

	fixture_init (&f);
	s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));
	lrg_voxel_streamer_set_worker_count (s, 1);
	lrg_voxel_streamer_set_load_radius (s, 4);
	lrg_voxel_streamer_set_unload_margin (s, 0);
	lrg_voxel_streamer_set_height_range (s, 0, 0);
	viewer = lrg_voxel_streamer_add_viewer (s, 0.0, 0.0, 0.0);

	/* jump far away every update: most queued loads become unwanted */
	for (step = 0; step < 20; step++)
	{
		lrg_voxel_streamer_set_viewer (s, viewer, 32.0 * 40 * step, 0.0, 0.0);
		lrg_voxel_streamer_update (s);
	}
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
	lrg_voxel_streamer_get_stats (s, &st);
	g_assert_cmpuint (st.cancelled, >, 0);

	/* nothing outside the final radius stayed */
	coords = lrg_voxel_world_get_chunk_coords (f.world);
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		gint dx = g_array_index (coords, gint, i) - 40 * 19;
		gint dz = g_array_index (coords, gint, i + 2);

		g_assert_cmpint (dx * dx + dz * dz, <=, 16);
	}
	g_assert_cmpuint (st.loaded, ==, 49);
	fixture_clear (&f);
}

static void
test_meshes_reach_renderer (void)
{
	Fixture f;
	g_autoptr(LrgVoxelStreamer) s = NULL;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	LrgVoxelMeshData *op = NULL;
	LrgVoxelStreamerStats st;

	fixture_init (&f);
	r = lrg_voxel_renderer_new (f.world);
	s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));
	lrg_voxel_streamer_set_renderer (s, r);
	g_assert_true (lrg_voxel_streamer_get_renderer (s) == r);
	g_assert_false (lrg_voxel_renderer_get_auto_mesh (r));
	lrg_voxel_streamer_set_load_radius (s, 2);
	lrg_voxel_streamer_set_height_range (s, 0, 0);
	lrg_voxel_streamer_set_integrate_budget (s, 4);
	g_assert_cmpuint (lrg_voxel_streamer_get_integrate_budget (s), ==, 4);
	lrg_voxel_streamer_add_viewer (s, 16.0, 20.0, 16.0);
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
	lrg_voxel_streamer_get_stats (s, &st);
	g_assert_cmpuint (st.meshed, >=, 13);

	/* the interior chunk's mesh equals a direct mesh of the world */
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, &op, NULL));
	g_assert_cmpint (lrg_voxel_streamer_get_chunk_lod (s, 0, 0, 0), ==, 0);
	{
		g_autoptr(LrgVoxelMeshData) direct = lrg_voxel_mesh_data_new ();

		lrg_voxel_mesher_mesh_chunk (lrg_voxel_renderer_get_mesher (r), f.world, 0, 0, 0, direct, NULL);
		g_assert_cmpuint (lrg_voxel_mesh_data_checksum (direct), ==, lrg_voxel_mesh_data_checksum (op));
	}

	/* an edit re-meshes */
	{
		guint64 before = lrg_voxel_mesh_data_checksum (op);

		lrg_voxel_world_set_voxel (f.world, 10, 31, 10, f.marker);
		g_assert_false (lrg_voxel_streamer_is_idle (s));
		g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
		g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, &op, NULL));
		g_assert_cmpuint (lrg_voxel_mesh_data_checksum (op), !=, before);
	}
	fixture_clear (&f);
}

static void
test_lod (void)
{
	Fixture f;
	g_autoptr(LrgVoxelStreamer) s = NULL;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	LrgVoxelStreamerStats st;
	guint levels;
	guint ring;

	fixture_init (&f);
	r = lrg_voxel_renderer_new (f.world);
	s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));
	lrg_voxel_streamer_set_renderer (s, r);
	lrg_voxel_streamer_set_load_radius (s, 5);
	lrg_voxel_streamer_set_height_range (s, 0, 0);
	lrg_voxel_streamer_set_lod (s, 9, 2);
	lrg_voxel_streamer_get_lod (s, &levels, &ring);
	g_assert_cmpuint (levels, ==, LRG_VOXEL_STREAMER_MAX_LOD);
	g_assert_cmpuint (ring, ==, 2);
	lrg_voxel_streamer_add_viewer (s, 16.0, 20.0, 16.0);
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));

	g_assert_cmpint (lrg_voxel_streamer_get_chunk_lod (s, 0, 0, 0), ==, 0);
	g_assert_cmpint (lrg_voxel_streamer_get_chunk_lod (s, 3, 0, 0), ==, 1);
	g_assert_cmpint (lrg_voxel_streamer_get_chunk_lod (s, 5, 0, 0), ==, 2);
	g_assert_cmpint (lrg_voxel_streamer_get_chunk_lod (s, 9, 0, 9), ==, -1);
	lrg_voxel_streamer_get_stats (s, &st);
	g_assert_cmpuint (st.lod_chunks, >, 0);

	/* a level-2 mesh spans the chunk with a quarter of the detail */
	{
		LrgVoxelMeshData *op = NULL;
		gfloat lo[3];
		gfloat hi[3];

		g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 5, 0, 0, &op, NULL));
		g_assert_true (lrg_voxel_mesh_data_get_bounds (op, lo, hi));
		g_assert_cmpfloat (lo[0], ==, 0.0f);
		g_assert_cmpfloat (hi[0], ==, 32.0f);
		g_assert_cmpfloat (fmodf (hi[1], 4.0f), ==, 0.0f);
	}

	/* walking up to a far chunk brings it back to full detail */
	lrg_voxel_streamer_set_viewer (s, 1, 16.0 + 32 * 5, 20.0, 16.0);
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
	g_assert_cmpint (lrg_voxel_streamer_get_chunk_lod (s, 5, 0, 0), ==, 0);
	fixture_clear (&f);
}

static void
test_worker_counts_agree (void)
{
	guint64 sums[2];
	guint   w;

	for (w = 0; w < 2; w++)
	{
		Fixture f;
		g_autoptr(LrgVoxelStreamer) s = NULL;

		fixture_init (&f);
		s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));
		lrg_voxel_streamer_set_worker_count (s, (w == 0) ? 1 : 6);
		lrg_voxel_streamer_set_load_radius (s, 3);
		lrg_voxel_streamer_set_height_range (s, 0, 1);
		lrg_voxel_streamer_add_viewer (s, -40.0, 0.0, 70.0);
		g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
		sums[w] = lrg_voxel_world_checksum (f.world);
		g_clear_object (&s);
		fixture_clear (&f);
	}
	g_assert_cmpuint (sums[0], ==, sums[1]);
}

static void
test_damaged_region (void)
{
	Fixture f;
	g_autoptr(LrgVoxelStreamer)    s = NULL;
	g_autoptr(LrgVoxelRegionStore) store = NULL;
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-voxel-stream-XXXXXX", NULL);
	g_autofree gchar *path = NULL;
	LrgVoxelStreamerStats st;

	fixture_init (&f);
	store = lrg_voxel_region_store_new (dir);
	path = lrg_voxel_region_store_region_path (store, 0, 0, 0);
	g_assert_true (g_file_set_contents (path, "garbage", -1, NULL));
	s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));
	lrg_voxel_streamer_set_region_store (s, store);
	lrg_voxel_streamer_set_load_radius (s, 1);
	lrg_voxel_streamer_set_height_range (s, 0, 0);
	lrg_voxel_streamer_add_viewer (s, 16.0, 0.0, 16.0);
	g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
	lrg_voxel_streamer_get_stats (s, &st);
	/* the damaged region's chunks were generated instead */
	g_assert_cmpuint (st.failed, >, 0);
	g_assert_cmpuint (st.loaded, ==, 5);
	{
		g_autoptr(LrgVoxelChunk) want = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (f.gen), 0, 0, 0);

		g_assert_true (lrg_voxel_chunk_equal (want, lrg_voxel_world_get_chunk (f.world, 0, 0, 0)));
	}
	g_clear_object (&s);
	g_clear_object (&store);
	remove_tree (dir);
	fixture_clear (&f);
}

static void
test_no_generator_and_drop_busy (void)
{
	Fixture f;

	fixture_init (&f);
	/* without a generator, missing chunks load as air */
	{
		g_autoptr(LrgVoxelStreamer) s = lrg_voxel_streamer_new (f.world, NULL);

		lrg_voxel_streamer_set_load_radius (s, 1);
		lrg_voxel_streamer_set_height_range (s, 0, 0);
		lrg_voxel_streamer_add_viewer (s, 0.0, 0.0, 0.0);
		g_assert_true (lrg_voxel_streamer_wait_idle (s, WAIT_MS));
		g_assert_true (lrg_voxel_chunk_is_empty (lrg_voxel_world_get_chunk (f.world, 0, 0, 0)));
	}
	lrg_voxel_world_clear (f.world);
	/* a streamer dropped with work queued shuts its workers down cleanly */
	{
		LrgVoxelStreamer *s = lrg_voxel_streamer_new (f.world, LRG_VOXEL_GENERATOR (f.gen));

		lrg_voxel_streamer_set_load_radius (s, 8);
		lrg_voxel_streamer_add_viewer (s, 0.0, 0.0, 0.0);
		lrg_voxel_streamer_update (s);
		g_object_unref (s);
	}
	fixture_clear (&f);
}

static void
test_downsample (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (8, 8, 8);
	g_autoptr(LrgVoxelVolume) half = NULL;
	guint s[3];

	g_assert_null (lrg_voxel_volume_downsample (vol, 3));
	g_assert_null (lrg_voxel_volume_downsample (vol, 0));

	/* a 2^3 block half full of 5 and one 7 becomes 5; a sparse block air */
	lrg_voxel_volume_fill_box (vol, 0, 0, 0, 1, 1, 0, 5);
	lrg_voxel_volume_set (vol, 0, 0, 1, 7);
	lrg_voxel_volume_set (vol, 2, 0, 0, 9);
	/* a tie: two of 3 and two of 2 gives the lower id */
	lrg_voxel_volume_fill_box (vol, 4, 0, 0, 5, 0, 0, 3);
	lrg_voxel_volume_fill_box (vol, 4, 1, 0, 5, 1, 0, 2);
	half = lrg_voxel_volume_downsample (vol, 2);
	lrg_voxel_volume_get_size (half, &s[0], &s[1], &s[2]);
	g_assert_cmpuint (s[0], ==, 4);
	g_assert_cmpuint (lrg_voxel_volume_get (half, 0, 0, 0), ==, 5);
	g_assert_cmpuint (lrg_voxel_volume_get (half, 1, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_volume_get (half, 2, 0, 0), ==, 2);
	{
		g_autoptr(LrgVoxelVolume) same = lrg_voxel_volume_downsample (vol, 1);

		g_assert_true (lrg_voxel_volume_equal (same, vol));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/streamer/load-around-viewer", test_load_around_viewer);
	g_test_add_func ("/voxel/streamer/move-unload-save-restore", test_move_unload_save_restore);
	g_test_add_func ("/voxel/streamer/cancellation", test_cancellation);
	g_test_add_func ("/voxel/streamer/meshes-reach-renderer", test_meshes_reach_renderer);
	g_test_add_func ("/voxel/streamer/lod", test_lod);
	g_test_add_func ("/voxel/streamer/worker-counts-agree", test_worker_counts_agree);
	g_test_add_func ("/voxel/streamer/damaged-region", test_damaged_region);
	g_test_add_func ("/voxel/streamer/no-generator-and-drop-busy", test_no_generator_and_drop_busy);
	g_test_add_func ("/voxel/streamer/downsample", test_downsample);

	return g_test_run ();
}
