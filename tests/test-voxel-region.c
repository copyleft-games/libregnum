/* test-voxel-region.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRegionStore: round trips across region borders and negative
 * coordinates, saving only modified chunks, forgetting chunks, empty
 * regions removed, deterministic files, every kind of corruption
 * (garbage, truncation, flipped bytes, wrong coordinate, version), and
 * concurrent loads while the main thread saves.
 */

#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

typedef struct
{
	gchar *dir;
} Fixture;

static void
fixture_set_up (Fixture       *f,
                gconstpointer  data)
{
	f->dir = g_dir_make_tmp ("lrg-voxel-region-XXXXXX", NULL);
	g_assert_nonnull (f->dir);
}

/* remove_tree:
 * Deletes the scratch directory's files, then the directory. */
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
fixture_tear_down (Fixture       *f,
                   gconstpointer  data)
{
	remove_tree (f->dir);
	g_free (f->dir);
}

/* patterned_chunk:
 * A chunk whose content depends on @seed. */
static LrgVoxelChunk *
patterned_chunk (guint seed)
{
	LrgVoxelChunk *chunk = lrg_voxel_chunk_new ();
	guint i;

	for (i = 0; i < 2000; i++)
	{
		guint k = (i * 2654435761u + seed * 40503u) % LRG_VOXEL_CHUNK_VOLUME;

		lrg_voxel_chunk_set (chunk, k % 32, (k / 32) % 32, k / 1024, (guint16) (1 + (k + seed) % 9));
	}
	if (seed % 2 == 0)
		lrg_voxel_chunk_set_density (chunk, 1, 2, 3, (guint8) seed);
	return chunk;
}

static void
test_roundtrip (Fixture       *f,
                gconstpointer  data)
{
	static const gint coords[][3] = {
		{ 0, 0, 0 }, { 15, 15, 15 }, { 16, 0, 0 }, { -1, -1, -1 }, { -17, 3, 40 }, { 200, -300, 5 }
	};
	g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
	g_autoptr(LrgVoxelRegionStore) reader = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (coords); i++)
	{
		g_autoptr(LrgVoxelChunk) chunk = patterned_chunk (i);

		g_assert_true (lrg_voxel_region_store_save_chunk (store, coords[i][0], coords[i][1],
		                                                  coords[i][2], chunk, &error));
		g_assert_no_error (error);
	}
	g_assert_true (lrg_voxel_region_store_flush (store, &error));
	g_assert_no_error (error);

	/* a fresh store reads everything back from disk */
	reader = lrg_voxel_region_store_new (f->dir);
	for (i = 0; i < G_N_ELEMENTS (coords); i++)
	{
		g_autoptr(LrgVoxelChunk) want = patterned_chunk (i);
		g_autoptr(LrgVoxelChunk) got = NULL;

		g_assert_true (lrg_voxel_region_store_has_chunk (reader, coords[i][0], coords[i][1], coords[i][2]));
		g_assert_true (lrg_voxel_region_store_load_chunk (reader, coords[i][0], coords[i][1],
		                                                  coords[i][2], &got, &error));
		g_assert_no_error (error);
		g_assert_nonnull (got);
		g_assert_true (lrg_voxel_chunk_equal (want, got));
	}

	/* nothing stored: success with no chunk */
	{
		g_autoptr(LrgVoxelChunk) none = NULL;

		g_assert_true (lrg_voxel_region_store_load_chunk (reader, 1, 2, 3, &none, &error));
		g_assert_no_error (error);
		g_assert_null (none);
		g_assert_false (lrg_voxel_region_store_has_chunk (reader, 1, 2, 3));
	}
	/* six chunks over five regions: (0..15) shares one */
	g_assert_cmpuint (lrg_voxel_region_store_get_stored_count (reader), ==, 6);
}

static void
test_save_world (Fixture       *f,
                 gconstpointer  data)
{
	g_autoptr(LrgVoxelWorld)       world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
	g_autoptr(LrgVoxelChunk)       generated = lrg_voxel_chunk_new_uniform (2);
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) modified = NULL;

	/* an inserted (generated) chunk is not saved, an edited one is */
	lrg_voxel_world_insert_chunk (world, 5, 0, 0, generated);
	lrg_voxel_world_set_voxel (world, 1, 1, 1, 7);
	lrg_voxel_world_set_voxel (world, -100, 1, 1, 7);
	g_assert_true (lrg_voxel_region_store_save_world (store, world, &error));
	g_assert_no_error (error);
	modified = lrg_voxel_world_get_modified_chunks (world);
	g_assert_cmpuint (modified->len, ==, 0);
	g_assert_true (lrg_voxel_region_store_has_chunk (store, 0, 0, 0));
	g_assert_true (lrg_voxel_region_store_has_chunk (store, -4, 0, 0));
	g_assert_false (lrg_voxel_region_store_has_chunk (store, 5, 0, 0));
}

static void
test_forget (Fixture       *f,
             gconstpointer  data)
{
	g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
	g_autoptr(LrgVoxelChunk) chunk = patterned_chunk (3);
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = lrg_voxel_region_store_region_path (store, 0, 0, 0);

	lrg_voxel_region_store_save_chunk (store, 2, 2, 2, chunk, &error);
	lrg_voxel_region_store_flush (store, &error);
	g_assert_no_error (error);
	g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));

	/* forgetting the last chunk removes the region file */
	g_assert_true (lrg_voxel_region_store_forget_chunk (store, 2, 2, 2, &error));
	g_assert_true (lrg_voxel_region_store_forget_chunk (store, 9, 9, 9, &error));
	g_assert_true (lrg_voxel_region_store_flush (store, &error));
	g_assert_no_error (error);
	g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
}

static void
test_deterministic (Fixture       *f,
                    gconstpointer  data)
{
	g_autoptr(LrgVoxelRegionStore) a = lrg_voxel_region_store_new (f->dir);
	g_autofree gchar *path = lrg_voxel_region_store_region_path (a, 0, 0, 0);
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	gsize first_len;
	gsize second_len;
	guint i;

	/* the same chunks saved in opposite orders give the same bytes */
	for (i = 0; i < 5; i++)
	{
		g_autoptr(LrgVoxelChunk) c = patterned_chunk (i);

		lrg_voxel_region_store_save_chunk (a, (gint) i, 0, 0, c, NULL);
	}
	lrg_voxel_region_store_flush (a, NULL);
	g_assert_true (g_file_get_contents (path, &first, &first_len, NULL));
	remove_tree (f->dir);
	{
		g_autoptr(LrgVoxelRegionStore) b = lrg_voxel_region_store_new (f->dir);

		for (i = 5; i > 0; i--)
		{
			g_autoptr(LrgVoxelChunk) c = patterned_chunk (i - 1);

			lrg_voxel_region_store_save_chunk (b, (gint) i - 1, 0, 0, c, NULL);
		}
		lrg_voxel_region_store_flush (b, NULL);
	}
	g_assert_true (g_file_get_contents (path, &second, &second_len, NULL));
	g_assert_cmpmem (first, first_len, second, second_len);
}

/* expect_load_error:
 * Loading chunk (0,0,0) from a fresh store fails with @code. */
static void
expect_load_error (const gchar *dir,
                   gint         code)
{
	g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (dir);
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_false (lrg_voxel_region_store_load_chunk (store, 0, 0, 0, &chunk, &error));
	g_assert_null (chunk);
	g_assert_error (error, LRG_VOXEL_ERROR, code);
}

static void
test_corrupt (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
	g_autoptr(LrgVoxelChunk) chunk = patterned_chunk (4);
	g_autofree gchar *path = lrg_voxel_region_store_region_path (store, 0, 0, 0);
	g_autofree gchar *good = NULL;
	g_autofree gchar *bad = NULL;
	gsize len;
	gsize cut;

	lrg_voxel_region_store_save_chunk (store, 0, 0, 0, chunk, NULL);
	lrg_voxel_region_store_flush (store, NULL);
	g_assert_true (g_file_get_contents (path, &good, &len, NULL));

	/* garbage */
	g_assert_true (g_file_set_contents (path, "not a region file at all", -1, NULL));
	expect_load_error (f->dir, LRG_VOXEL_ERROR_CORRUPT);

	/* every truncation (header, table, blob) */
	for (cut = 0; cut < len; cut += (cut < 64) ? 3 : 101)
	{
		g_assert_true (g_file_set_contents (path, good, (gssize) cut, NULL));
		expect_load_error (f->dir, LRG_VOXEL_ERROR_CORRUPT);
	}

	/* a flipped byte in the compressed blob fails the checksum */
	bad = g_memdup2 (good, len);
	bad[len - 5] ^= 0x40;
	g_assert_true (g_file_set_contents (path, bad, (gssize) len, NULL));
	expect_load_error (f->dir, LRG_VOXEL_ERROR_CORRUPT);

	/* the coordinate does not match the name */
	memcpy (bad, good, len);
	bad[8] = 1;
	g_assert_true (g_file_set_contents (path, bad, (gssize) len, NULL));
	expect_load_error (f->dir, LRG_VOXEL_ERROR_CORRUPT);

	/* unsupported version */
	memcpy (bad, good, len);
	bad[4] = 9;
	g_assert_true (g_file_set_contents (path, bad, (gssize) len, NULL));
	expect_load_error (f->dir, LRG_VOXEL_ERROR_VERSION);

	/* restored: loads again */
	g_assert_true (g_file_set_contents (path, good, (gssize) len, NULL));
	{
		g_autoptr(LrgVoxelRegionStore) ok = lrg_voxel_region_store_new (f->dir);
		g_autoptr(LrgVoxelChunk) back = NULL;

		g_assert_true (lrg_voxel_region_store_load_chunk (ok, 0, 0, 0, &back, NULL));
		g_assert_true (lrg_voxel_chunk_equal (back, chunk));
	}
}

typedef struct
{
	LrgVoxelRegionStore *store;
	gint                 failures;
} LoadJob;

static gpointer
load_thread (gpointer data)
{
	LoadJob *job = data;
	guint    round;

	for (round = 0; round < 50; round++)
	{
		guint i;

		for (i = 0; i < 8; i++)
		{
			g_autoptr(LrgVoxelChunk) chunk = NULL;
			g_autoptr(GError) error = NULL;

			if (!lrg_voxel_region_store_load_chunk (job->store, (gint) i, 0, 0, &chunk, &error))
				g_atomic_int_inc (&job->failures);
		}
	}
	return NULL;
}

static void
test_threads (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
	LoadJob  job = { store, 0 };
	GThread *threads[4];
	guint    i;
	guint    round;

	for (i = 0; i < 8; i++)
	{
		g_autoptr(LrgVoxelChunk) c = patterned_chunk (i);

		lrg_voxel_region_store_save_chunk (store, (gint) i, 0, 0, c, NULL);
	}
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		threads[i] = g_thread_new ("voxel-load", load_thread, &job);
	/* keep saving and flushing while the workers load */
	for (round = 0; round < 20; round++)
	{
		g_autoptr(LrgVoxelChunk) c = patterned_chunk (round + 10);

		lrg_voxel_region_store_save_chunk (store, (gint) (round % 8), 0, 0, c, NULL);
		lrg_voxel_region_store_flush (store, NULL);
	}
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		g_thread_join (threads[i]);
	g_assert_cmpint (job.failures, ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/voxel/region/roundtrip", Fixture, NULL, fixture_set_up, test_roundtrip, fixture_tear_down);
	g_test_add ("/voxel/region/save-world", Fixture, NULL, fixture_set_up, test_save_world, fixture_tear_down);
	g_test_add ("/voxel/region/forget", Fixture, NULL, fixture_set_up, test_forget, fixture_tear_down);
	g_test_add ("/voxel/region/deterministic", Fixture, NULL, fixture_set_up, test_deterministic, fixture_tear_down);
	g_test_add ("/voxel/region/corrupt", Fixture, NULL, fixture_set_up, test_corrupt, fixture_tear_down);
	g_test_add ("/voxel/region/threads", Fixture, NULL, fixture_set_up, test_threads, fixture_tear_down);

	return g_test_run ();
}
