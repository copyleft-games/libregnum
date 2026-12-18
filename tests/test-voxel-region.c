/* test-voxel-region.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRegionStore: round trips across region borders and negative
 * coordinates, saving only modified chunks, forgetting chunks, empty
 * regions removed, deterministic files, every kind of corruption
 * (garbage, truncation, flipped bytes, wrong coordinate, version),
 * concurrent loads while the main thread saves, and (0.19) block-name
 * tables: a save under one registry read under a reordered one with a
 * block removed and one added, fallback and strict modes, version 1
 * files, damaged tables, and a world's remapped chunks marked modified.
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

/* ==========================================================================
 * Block names (0.19)
 * ========================================================================== */

/* registry_of:
 * A registry holding air and then @names, in order. */
static LrgVoxelBlockRegistry *
registry_of (const gchar * const *names)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_block_registry_new ();
	guint i;

	for (i = 0; names[i] != NULL; i++)
		lrg_voxel_block_registry_add (reg, names[i], NULL);
	return reg;
}

/* named_chunk:
 * A chunk with one voxel of each block of @reg (but air) along x, a
 * lit (state 6) stone at x 20, and a row of stone at z 9. */
static LrgVoxelChunk *
named_chunk (LrgVoxelBlockRegistry *reg)
{
	LrgVoxelChunk *chunk = lrg_voxel_chunk_new ();
	guint i;

	for (i = 1; i < lrg_voxel_block_registry_get_count (reg); i++)
		lrg_voxel_chunk_set (chunk, i, 5, 5, (guint16) i);
	for (i = 0; i < 32; i++)
		lrg_voxel_chunk_set (chunk, i, 0, 9, lrg_voxel_block_registry_lookup (reg, "stone"));
	lrg_voxel_chunk_set_full (chunk, 20, 5, 5, lrg_voxel_block_registry_lookup (reg, "stone"), 6);
	return chunk;
}

/* file_version:
 * The version field of a region file. */
static guint
file_version (const gchar *path)
{
	g_autofree gchar *data = NULL;
	gsize             n = 0;

	g_assert_true (g_file_get_contents (path, &data, &n, NULL));
	g_assert_cmpuint (n, >=, 8);
	return (guint) (guint8) data[4];
}

static void
test_names_remap (Fixture       *f,
                  gconstpointer  data)
{
	static const gchar *const a_names[] = { "stone", "dirt", "grass", "ore", NULL };
	/* reordered, dirt removed, sand added */
	static const gchar *const b_names[] = { "ore", "sand", "grass", "stone", NULL };
	g_autoptr(LrgVoxelBlockRegistry) a = registry_of (a_names);
	g_autoptr(LrgVoxelBlockRegistry) b = registry_of (b_names);
	g_autoptr(LrgVoxelChunk)         chunk = named_chunk (a);
	g_autoptr(LrgVoxelChunk)         back = NULL;
	g_autoptr(LrgVoxelChunk)         again = NULL;
	g_autoptr(GError)                error = NULL;
	g_autofree gchar                *path = NULL;
	gboolean                         remapped = FALSE;

	/* write with registry A: a version 2 file with A's names */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		lrg_voxel_region_store_set_registry (store, a);
		g_assert_true (lrg_voxel_region_store_save_chunk (store, 1, 2, 3, chunk, &error));
		g_assert_true (lrg_voxel_region_store_save_chunk (store, 4, 2, 3, chunk, &error));
		g_assert_true (lrg_voxel_region_store_flush (store, &error));
		g_assert_no_error (error);
		path = lrg_voxel_region_store_region_path (store, 0, 0, 0);
	}
	g_assert_cmpuint (file_version (path), ==, 2);

	/* load with registry B: ids by name, dirt becomes air with a warning,
	 * the state stays with its stone */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		lrg_voxel_region_store_set_registry (store, b);
		g_assert_cmpuint (lrg_voxel_region_store_get_fallback_block (store), ==, LRG_VOXEL_AIR);
		g_assert_false (lrg_voxel_region_store_get_strict_names (store));
		g_test_expect_message ("Libregnum-Voxel", G_LOG_LEVEL_WARNING, "*'dirt'*");
		g_assert_true (lrg_voxel_region_store_load_chunk_full (store, 1, 2, 3, &back, &remapped, &error));
		g_test_assert_expected_messages ();
		g_assert_no_error (error);
		g_assert_nonnull (back);
		g_assert_true (remapped);
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 1, 5, 5), ==, lrg_voxel_block_registry_lookup (b, "stone"));
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 2, 5, 5), ==, LRG_VOXEL_AIR);
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 3, 5, 5), ==, lrg_voxel_block_registry_lookup (b, "grass"));
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 4, 5, 5), ==, lrg_voxel_block_registry_lookup (b, "ore"));
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 7, 0, 9), ==, lrg_voxel_block_registry_lookup (b, "stone"));
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 20, 5, 5), ==, lrg_voxel_block_registry_lookup (b, "stone"));
		g_assert_cmpuint (lrg_voxel_chunk_get_state (back, 20, 5, 5), ==, 6);
		g_assert_cmpuint (lrg_voxel_chunk_count_id (back, lrg_voxel_block_registry_lookup (b, "sand")), ==, 0);

		/* the store rewrites the file with B's table on the next flush,
		 * remapping the record nobody loaded too */
		g_assert_true (lrg_voxel_region_store_flush (store, &error));
		g_assert_no_error (error);
	}

	/* now the file is in B's ids: no remap, the same content */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		lrg_voxel_region_store_set_registry (store, b);
		g_assert_true (lrg_voxel_region_store_load_chunk_full (store, 1, 2, 3, &again, &remapped, &error));
		g_assert_no_error (error);
		g_assert_false (remapped);
		g_assert_true (lrg_voxel_chunk_equal (back, again));
		g_clear_object (&again);
		g_assert_true (lrg_voxel_region_store_load_chunk_full (store, 4, 2, 3, &again, &remapped, &error));
		g_assert_no_error (error);
		g_assert_false (remapped);
		g_assert_true (lrg_voxel_chunk_equal (back, again));
	}
}

static void
test_names_fallback_strict (Fixture       *f,
                            gconstpointer  data)
{
	static const gchar *const a_names[] = { "stone", "dirt", NULL };
	static const gchar *const b_names[] = { "dirt-new", "stone", NULL };
	g_autoptr(LrgVoxelBlockRegistry) a = registry_of (a_names);
	g_autoptr(LrgVoxelBlockRegistry) b = registry_of (b_names);
	g_autoptr(LrgVoxelChunk)         chunk = named_chunk (a);
	g_autoptr(GError)                error = NULL;

	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		lrg_voxel_region_store_set_registry (store, a);
		/* two regions: a world unloaded across them */
		g_assert_true (lrg_voxel_region_store_save_chunk (store, 0, 0, 0, chunk, &error));
		g_assert_true (lrg_voxel_region_store_save_chunk (store, 16, 0, 0, chunk, &error));
		g_assert_true (lrg_voxel_region_store_flush (store, &error));
		g_assert_no_error (error);
	}

	/* strict: the region does not load, nothing is returned */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
		g_autoptr(LrgVoxelChunk)       back = NULL;

		lrg_voxel_region_store_set_registry (store, b);
		lrg_voxel_region_store_set_strict_names (store, TRUE);
		g_assert_true (lrg_voxel_region_store_get_strict_names (store));
		g_assert_false (lrg_voxel_region_store_load_chunk (store, 0, 0, 0, &back, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNKNOWN_BLOCK);
		g_assert_nonnull (strstr (error->message, "dirt"));
		g_assert_null (back);
		g_clear_error (&error);
	}

	/* a fallback: dirt becomes stone */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
		g_autoptr(LrgVoxelChunk)       back = NULL;
		guint16                        stone = lrg_voxel_block_registry_lookup (b, "stone");

		lrg_voxel_region_store_set_registry (store, b);
		lrg_voxel_region_store_set_fallback_block (store, stone);
		g_assert_cmpuint (lrg_voxel_region_store_get_fallback_block (store), ==, stone);
		g_test_expect_message ("Libregnum-Voxel", G_LOG_LEVEL_WARNING, "*'dirt'*");
		g_assert_true (lrg_voxel_region_store_load_chunk (store, 16, 0, 0, &back, &error));
		g_test_assert_expected_messages ();
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 1, 5, 5), ==, stone);
		g_assert_cmpuint (lrg_voxel_chunk_get (back, 2, 5, 5), ==, stone);
	}
}

static void
test_names_version_1 (Fixture       *f,
                      gconstpointer  data)
{
	static const gchar *const a_names[] = { "stone", "dirt", NULL };
	static const gchar *const b_names[] = { "dirt", "stone", NULL };
	g_autoptr(LrgVoxelBlockRegistry) a = registry_of (a_names);
	g_autoptr(LrgVoxelBlockRegistry) b = registry_of (b_names);
	g_autoptr(LrgVoxelChunk)         chunk = named_chunk (a);
	g_autoptr(LrgVoxelChunk)         other = lrg_voxel_chunk_new_uniform (2);
	g_autoptr(GError)                error = NULL;
	g_autofree gchar                *path = NULL;

	/* no registry: version 1, as before 0.19 */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		g_assert_true (lrg_voxel_region_store_save_chunk (store, 0, 0, 0, chunk, &error));
		g_assert_true (lrg_voxel_region_store_flush (store, &error));
		g_assert_no_error (error);
		path = lrg_voxel_region_store_region_path (store, 0, 0, 0);
	}
	g_assert_cmpuint (file_version (path), ==, 1);

	/* a version 1 file loads as it is under any registry: no table, no
	 * remap */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
		g_autoptr(LrgVoxelChunk)       back = NULL;
		gboolean                       remapped = TRUE;

		lrg_voxel_region_store_set_registry (store, b);
		g_assert_true (lrg_voxel_region_store_load_chunk_full (store, 0, 0, 0, &back, &remapped, &error));
		g_assert_no_error (error);
		g_assert_false (remapped);
		g_assert_true (lrg_voxel_chunk_equal (chunk, back));

		/* saving into it under a registry writes version 2 with B's table */
		g_assert_true (lrg_voxel_region_store_save_chunk (store, 1, 0, 0, other, &error));
		g_assert_true (lrg_voxel_region_store_flush (store, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (file_version (path), ==, 2);

	/* the registry only gained a block at the end: same ids, no remap */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
		g_autoptr(LrgVoxelChunk)       back = NULL;
		gboolean                       remapped = TRUE;

		lrg_voxel_block_registry_add (b, "gravel", NULL);
		lrg_voxel_region_store_set_registry (store, b);
		g_assert_true (lrg_voxel_region_store_load_chunk_full (store, 1, 0, 0, &back, &remapped, &error));
		g_assert_no_error (error);
		g_assert_false (remapped);
		g_assert_true (lrg_voxel_chunk_equal (other, back));
	}

	/* a store without a registry keeps the table it read */
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		g_assert_true (lrg_voxel_region_store_save_chunk (store, 2, 0, 0, other, &error));
		g_assert_true (lrg_voxel_region_store_flush (store, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (file_version (path), ==, 2);
}

static void
test_names_corrupt (Fixture       *f,
                    gconstpointer  data)
{
	static const gchar *const names[] = { "aa", "ab", NULL };
	g_autoptr(LrgVoxelBlockRegistry) reg = registry_of (names);
	g_autoptr(LrgVoxelChunk)         chunk = lrg_voxel_chunk_new_uniform (1);
	g_autoptr(GError)                error = NULL;
	g_autofree gchar                *path = NULL;
	g_autofree gchar                *bytes = NULL;
	gsize                            n = 0;
	gchar                           *at;
	gsize                            cut;

	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		lrg_voxel_region_store_set_registry (store, reg);
		g_assert_true (lrg_voxel_region_store_save_chunk (store, 0, 0, 0, chunk, &error));
		g_assert_true (lrg_voxel_region_store_flush (store, &error));
		g_assert_no_error (error);
		path = lrg_voxel_region_store_region_path (store, 0, 0, 0);
	}

	/* "ab" -> "aa": a name twice */
	g_assert_true (g_file_get_contents (path, &bytes, &n, NULL));
	/* the table holds NUL-free names but the header has zeros: search
	 * byte by byte */
	at = NULL;
	for (cut = 0; cut + 1 < n && at == NULL; cut++)
		if (bytes[cut] == 'a' && bytes[cut + 1] == 'b')
			at = bytes + cut;
	g_assert_nonnull (at);
	at[1] = 'a';
	g_assert_true (g_file_set_contents (path, bytes, (gssize) n, NULL));
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
		g_autoptr(LrgVoxelChunk)       back = NULL;

		g_assert_false (lrg_voxel_region_store_load_chunk (store, 0, 0, 0, &back, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}

	/* a name of zero bytes: the length field of "air", just after the
	 * u32 name count at offset 24 */
	at[1] = 'b';
	g_assert_cmpint (bytes[28], ==, 3);
	bytes[28] = 0;
	g_assert_true (g_file_set_contents (path, bytes, (gssize) n, NULL));
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);
		g_autoptr(LrgVoxelChunk)       back = NULL;

		g_assert_false (lrg_voxel_region_store_load_chunk (store, 0, 0, 0, &back, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}

	/* every truncation inside the table fails cleanly */
	bytes[28] = 3;
	for (cut = 24; cut < 44; cut++)
	{
		g_autoptr(LrgVoxelRegionStore) store = NULL;
		g_autoptr(LrgVoxelChunk)       back = NULL;

		g_assert_true (g_file_set_contents (path, bytes, (gssize) cut, NULL));
		store = lrg_voxel_region_store_new (f->dir);
		g_assert_false (lrg_voxel_region_store_load_chunk (store, 0, 0, 0, &back, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
}

/* test_names_world:
 * A world saved through a store with registry A and read back under
 * registry B: B's ids, and the remapped chunk marked modified (as the
 * streamer and LrgVoxelWorldComponent do) so the next save writes it. */
static void
test_names_world (Fixture       *f,
                  gconstpointer  data)
{
	static const gchar *const a_names[] = { "stone", "dirt", NULL };
	static const gchar *const b_names[] = { "dirt", "stone", NULL };
	g_autoptr(LrgVoxelBlockRegistry) a = registry_of (a_names);
	g_autoptr(LrgVoxelBlockRegistry) b = registry_of (b_names);
	g_autoptr(LrgVoxelWorld)         world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelWorld)         loaded = lrg_voxel_world_new ();
	g_autoptr(GError)                error = NULL;
	g_autoptr(LrgVoxelChunk)         chunk = NULL;
	gboolean                         remapped = FALSE;

	lrg_voxel_world_set_registry (world, a);
	lrg_voxel_world_set_voxel (world, 3, 3, 3, lrg_voxel_block_registry_lookup (a, "dirt"));
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		lrg_voxel_region_store_set_registry (store, a);
		g_assert_true (lrg_voxel_region_store_save_world (store, world, &error));
		g_assert_no_error (error);
	}

	lrg_voxel_world_set_registry (loaded, b);
	{
		g_autoptr(LrgVoxelRegionStore) store = lrg_voxel_region_store_new (f->dir);

		lrg_voxel_region_store_set_registry (store, b);
		g_assert_true (lrg_voxel_region_store_load_chunk_full (store, 0, 0, 0, &chunk, &remapped, &error));
		g_assert_no_error (error);
		g_assert_true (remapped);
		lrg_voxel_world_insert_chunk (loaded, 0, 0, 0, chunk);
		lrg_voxel_world_set_chunk_modified (loaded, 0, 0, 0, remapped);
		g_assert_cmpuint (lrg_voxel_world_get_voxel (loaded, 3, 3, 3), ==, lrg_voxel_block_registry_lookup (b, "dirt"));
		g_assert_true (lrg_voxel_world_is_chunk_modified (loaded, 0, 0, 0));
		g_assert_true (lrg_voxel_region_store_save_world (store, loaded, &error));
		g_assert_no_error (error);
		g_assert_false (lrg_voxel_world_is_chunk_modified (loaded, 0, 0, 0));
	}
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
	g_test_add ("/voxel/region/names/remap", Fixture, NULL, fixture_set_up, test_names_remap, fixture_tear_down);
	g_test_add ("/voxel/region/names/fallback-strict", Fixture, NULL, fixture_set_up, test_names_fallback_strict,
	            fixture_tear_down);
	g_test_add ("/voxel/region/names/version-1", Fixture, NULL, fixture_set_up, test_names_version_1, fixture_tear_down);
	g_test_add ("/voxel/region/names/corrupt", Fixture, NULL, fixture_set_up, test_names_corrupt, fixture_tear_down);
	g_test_add ("/voxel/region/names/world", Fixture, NULL, fixture_set_up, test_names_world, fixture_tear_down);

	return g_test_run ();
}
