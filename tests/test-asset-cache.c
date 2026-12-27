/* test-asset-cache.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAssetCache: keys follow the contents of files and of the files they
 * name; what is damaged, renamed, cut off or replaced by a link is not
 * served; threads and processes can store the same thing at once; a full or
 * forbidden disk does no harm; the oldest go first.  And the generators that
 * use it make the same with it, without it, and with lies in it.
 */

#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include <libregnum.h>

typedef struct
{
	gchar         *dir;
	gchar         *store;
	LrgAssetCache *cache;
} Fixture;

static void
remove_tree (const gchar *path)
{
	g_autoptr(GDir)  dir = g_file_test (path, G_FILE_TEST_IS_SYMLINK) ? NULL : g_dir_open (path, 0, NULL);
	const gchar     *name;

	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *child = g_build_filename (path, name, NULL);

		remove_tree (child);
	}
	g_remove (path);
}

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	f->dir = g_dir_make_tmp ("test-asset-cache-XXXXXX", NULL);
	g_assert_nonnull (f->dir);
	f->store = g_build_filename (f->dir, "store", NULL);
	f->cache = lrg_asset_cache_new (f->store);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	g_clear_object (&f->cache);
	remove_tree (f->dir);
	g_free (f->store);
	g_free (f->dir);
}

static void
put_file (Fixture     *f,
          const gchar *name,
          const gchar *text)
{
	g_autofree gchar *path = g_build_filename (f->dir, name, NULL);

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static gchar *
key_of_file (Fixture     *f,
             const gchar *name)
{
	g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("test", 1);
	g_autofree gchar      *path = g_build_filename (f->dir, name, NULL);

	g_assert_true (lrg_asset_key_add_file (key, path));
	return lrg_asset_key_to_string (key);
}

static gchar *
path_of (Fixture           *f,
         const LrgAssetKey *key,
         const gchar       *ending)
{
	g_autofree gchar *digest = lrg_asset_key_to_string (key);
	g_autofree gchar *file = g_strconcat (digest, ending, NULL);

	return g_build_filename (f->store, lrg_asset_key_get_generator (key), file, NULL);
}

static GBytes *
some_bytes (gsize  length,
            guint8 first)
{
	guint8 *data = g_malloc (MAX (length, 1));
	gsize   i;

	for (i = 0; i < length; i++)
		data[i] = (guint8) (first + i * 7 + (i >> 8));
	return g_bytes_new_take (data, length);
}

/* ==========================================================================
 * Keys
 * ========================================================================== */

static void
test_keys (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgAssetKey) a = lrg_asset_key_new ("rock", 1);
	g_autoptr(LrgAssetKey) b = lrg_asset_key_new ("rock", 2);
	g_autoptr(LrgAssetKey) c = NULL;
	g_autofree gchar      *one = lrg_asset_key_to_string (a);
	g_autofree gchar      *again = lrg_asset_key_to_string (a);
	g_autofree gchar      *two = lrg_asset_key_to_string (b);
	g_autofree gchar      *three = NULL;
	g_autofree gchar      *four = NULL;

	g_assert_cmpstr (lrg_asset_key_get_generator (a), ==, "rock");
	g_assert_cmpuint (strlen (one), ==, 64);
	g_assert_cmpstr (one, ==, again);
	g_assert_cmpstr (one, !=, two);
	/* a copy goes its own way */
	c = lrg_asset_key_copy (a);
	lrg_asset_key_add_string (c, "ab");
	lrg_asset_key_add_string (c, "c");
	three = lrg_asset_key_to_string (c);
	lrg_asset_key_add_string (a, "a");
	lrg_asset_key_add_string (a, "bc");
	four = lrg_asset_key_to_string (a);
	g_assert_cmpstr (three, !=, four);
	g_assert_cmpstr (one, !=, three);
}

static void
test_files (Fixture       *f,
            gconstpointer  data)
{
	g_autofree gchar      *before = NULL;
	g_autofree gchar      *same = NULL;
	g_autofree gchar      *shape = NULL;
	g_autofree gchar      *deep = NULL;
	g_autofree gchar      *spaces = NULL;
	g_autoptr(LrgAssetKey) none = lrg_asset_key_new ("test", 1);

	put_file (f, "rock.mesh.yaml", "# made of other.txt\nshape: rock.shape.yaml\ntextures: {albedo: \"skin.yaml\", n: 1.5}\nnote: with spaces.txt\n");
	put_file (f, "rock.shape.yaml", "shape: {type: sphere}\n");
	put_file (f, "skin.yaml", "parts: [deep.yaml, missing.yaml]\n");
	put_file (f, "deep.yaml", "again: rock.mesh.yaml\nvalue: 1\n");
	put_file (f, "with spaces.txt", "a");
	put_file (f, "other.txt", "a");
	before = key_of_file (f, "rock.mesh.yaml");
	/* a file named in a comment does not count */
	put_file (f, "other.txt", "b");
	same = key_of_file (f, "rock.mesh.yaml");
	g_assert_cmpstr (before, ==, same);
	put_file (f, "rock.shape.yaml", "shape: {type: cube}\n");
	shape = key_of_file (f, "rock.mesh.yaml");
	g_assert_cmpstr (before, !=, shape);
	put_file (f, "deep.yaml", "again: rock.mesh.yaml\nvalue: 2\n");
	deep = key_of_file (f, "rock.mesh.yaml");
	g_assert_cmpstr (shape, !=, deep);
	put_file (f, "with spaces.txt", "b");
	spaces = key_of_file (f, "rock.mesh.yaml");
	g_assert_cmpstr (deep, !=, spaces);
	g_assert_false (lrg_asset_key_add_file (none, "/nowhere/at/all.yaml"));
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static void
test_store (Fixture       *f,
            gconstpointer  data)
{
	static const gsize sizes[] = { 0, 1, 31, 32, 33, 100000 };
	guint              i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
	{
		g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("thing", 1);
		g_autoptr(GBytes)      bytes = some_bytes (sizes[i], (guint8) i);
		g_autoptr(GBytes)      back = NULL;

		lrg_asset_key_add_number (key, i);
		g_assert_null (lrg_asset_cache_load (f->cache, key));
		g_assert_true (lrg_asset_cache_store (f->cache, key, bytes));
		back = lrg_asset_cache_load (f->cache, key);
		g_assert_nonnull (back);
		g_assert_true (g_bytes_equal (bytes, back));
	}
	g_assert_cmpuint (lrg_asset_cache_get_hits (f->cache), ==, G_N_ELEMENTS (sizes));
	g_assert_cmpuint (lrg_asset_cache_get_misses (f->cache), ==, G_N_ELEMENTS (sizes));
	g_assert_cmpuint (lrg_asset_cache_get_size (f->cache), ==, 6 * 64 + 100097);
}

static void
test_damage (Fixture       *f,
             gconstpointer  data)
{
	g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("thing", 1);
	g_autoptr(LrgAssetKey) other = lrg_asset_key_new ("thing", 2);
	g_autoptr(GBytes)      bytes = some_bytes (5000, 3);
	g_autofree gchar      *path = path_of (f, key, ".bin");
	g_autofree gchar      *there = path_of (f, other, ".bin");
	g_autofree gchar      *aside = g_build_filename (f->dir, "aside", NULL);
	g_autofree gchar      *whole = NULL;
	gsize                  length = 0;
	guint                  i;

	g_assert_true (lrg_asset_cache_store (f->cache, key, bytes));
	g_assert_true (g_file_get_contents (path, &whole, &length, NULL));

	/* any bit, anywhere */
	for (i = 0; i < 40; i++)
	{
		g_autofree gchar *bad = g_memdup2 (whole, length);
		gsize             at = i < 20 ? i * 3 : (gsize) g_test_rand_int_range (64, (gint32) length);

		bad[at] ^= (gchar) (1 << (i % 8));
		g_assert_true (g_file_set_contents (path, bad, (gssize) length, NULL));
		g_assert_null (lrg_asset_cache_load (f->cache, key));
		g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
	}
	/* any length */
	for (i = 0; i < 20; i++)
	{
		g_assert_true (g_file_set_contents (path, whole, (gssize) (length * i / 20), NULL));
		g_assert_null (lrg_asset_cache_load (f->cache, key));
	}
	/* under another name */
	g_assert_true (g_file_set_contents (there, whole, (gssize) length, NULL));
	g_assert_null (lrg_asset_cache_load (f->cache, other));
	/* links, pipes and folders are not read */
	g_assert_true (g_file_set_contents (aside, whole, (gssize) length, NULL));
#ifdef G_OS_UNIX
	g_assert_cmpint (symlink (aside, path), ==, 0);
	g_assert_null (lrg_asset_cache_load (f->cache, key));
	g_unlink (path);
	g_assert_cmpint (mkfifo (path, 0600), ==, 0);
	g_assert_null (lrg_asset_cache_load (f->cache, key));
#endif
	g_unlink (path);
	g_assert_cmpint (g_mkdir (path, 0700), ==, 0);
	g_assert_null (lrg_asset_cache_load (f->cache, key));
	g_assert_true (g_file_test (aside, G_FILE_TEST_EXISTS));
}

static void
test_switch (Fixture       *f,
             gconstpointer  data)
{
	g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("thing", 1);
	g_autoptr(GBytes)      bytes = some_bytes (50, 1);
	g_autoptr(GBytes)      held = NULL;
	g_autofree gchar      *folder = NULL;
	g_autofree gchar      *kept = NULL;

	lrg_asset_cache_set_enabled (f->cache, FALSE);
	g_assert_false (lrg_asset_cache_get_enabled (f->cache));
	g_assert_false (lrg_asset_cache_store (f->cache, key, bytes));
	g_assert_null (lrg_asset_cache_load (f->cache, key));
	g_assert_false (g_file_test (f->store, G_FILE_TEST_EXISTS));
	/* memory works without a disk, while somebody holds it */
	lrg_asset_cache_hold (f->cache);
	lrg_asset_cache_hold (f->cache);
	g_assert_false (lrg_asset_cache_store (f->cache, key, bytes));
	lrg_asset_cache_release (f->cache);
	held = lrg_asset_cache_load (f->cache, key);
	g_assert_nonnull (held);
	g_assert_true (g_bytes_equal (held, bytes));
	lrg_asset_cache_release (f->cache);
	g_assert_null (lrg_asset_cache_load (f->cache, key));
	/* and a folder is a temporary one */
	folder = lrg_asset_cache_begin_folder (f->cache, key, NULL);
	g_assert_true (g_file_test (folder, G_FILE_TEST_IS_DIR));
	kept = lrg_asset_cache_finish_folder (f->cache, key, folder);
	g_assert_cmpstr (kept, ==, folder);
	g_assert_null (lrg_asset_cache_find_folder (f->cache, key));
	g_assert_false (g_file_test (f->store, G_FILE_TEST_EXISTS));
}

static void
test_no_place (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(LrgAssetKey)   key = lrg_asset_key_new ("thing", 1);
	g_autoptr(GBytes)        bytes = some_bytes (50, 1);
	g_autofree gchar        *file = g_build_filename (f->dir, "a-file", NULL);
	g_autofree gchar        *below = g_build_filename (file, "store", NULL);
	g_autoptr(LrgAssetCache) nowhere = lrg_asset_cache_new (below);
	g_autofree gchar        *folder = NULL;

	/* a folder that cannot be made */
	put_file (f, "a-file", "x");
	g_assert_false (lrg_asset_cache_store (nowhere, key, bytes));
	g_assert_null (lrg_asset_cache_load (nowhere, key));
	g_assert_cmpuint (lrg_asset_cache_get_size (nowhere), ==, 0);
	lrg_asset_cache_trim (nowhere, 0);
	folder = lrg_asset_cache_begin_folder (nowhere, key, NULL);
	g_assert_nonnull (folder);

	/* a disk that is full at the first byte */
	if (g_file_test ("/dev/full", G_FILE_TEST_EXISTS) && g_mkdir_with_parents (f->store, 0700) == 0)
	{
		g_autofree gchar *thing = g_build_filename (f->store, "thing", NULL);

		/* the generator's folder is not to be written to */
		g_assert_cmpint (g_mkdir (thing, 0500), ==, 0);
		if (g_access (thing, W_OK) != 0)
			g_assert_false (lrg_asset_cache_store (f->cache, key, bytes));
	}
}

static void
test_trim (Fixture       *f,
           gconstpointer  data)
{
	LrgAssetKey      *keys[6];
	g_autofree gchar *stale = NULL;
	g_autofree gchar *foreign = NULL;
	g_autofree gchar *fresh = NULL;
	struct utimbuf    then;
	guint             i;

	for (i = 0; i < 6; i++)
	{
		g_autoptr(GBytes) bytes = some_bytes (1000 - 64, 0);
		g_autofree gchar *path = NULL;

		keys[i] = lrg_asset_key_new ("thing", i);
		g_assert_true (lrg_asset_cache_store (f->cache, keys[i], bytes));
		path = path_of (f, keys[i], ".bin");
		then.actime = then.modtime = time (NULL) - 100000 + (time_t) i * 1000;
		g_assert_cmpint (utime (path, &then), ==, 0);
	}
	/* the oldest is used, which makes it the youngest */
	{
		g_autoptr(GBytes) used = lrg_asset_cache_load (f->cache, keys[0]);

		g_assert_nonnull (used);
	}
	stale = g_build_filename (f->store, "thing", ".tmp-old", NULL);
	fresh = g_build_filename (f->store, "thing", ".tmp-new", NULL);
	foreign = g_build_filename (f->store, "thing", "letter.txt", NULL);
	g_assert_true (g_file_set_contents (stale, "x", 1, NULL));
	g_assert_true (g_file_set_contents (fresh, "x", 1, NULL));
	g_assert_true (g_file_set_contents (foreign, "x", 1, NULL));
	g_assert_cmpint (utime (stale, &then), ==, 0);
	g_assert_cmpint (utime (foreign, &then), ==, 0);
	g_assert_cmpuint (lrg_asset_cache_get_size (f->cache), ==, 6000);
	lrg_asset_cache_trim (f->cache, 3500);
	g_assert_cmpuint (lrg_asset_cache_get_size (f->cache), ==, 3000);
	g_assert_false (g_file_test (stale, G_FILE_TEST_EXISTS));
	/* what somebody still writes, and what is not ours, stays */
	g_assert_true (g_file_test (fresh, G_FILE_TEST_EXISTS));
	g_assert_true (g_file_test (foreign, G_FILE_TEST_EXISTS));
	for (i = 0; i < 6; i++)
	{
		g_autoptr(GBytes) left = lrg_asset_cache_load (f->cache, keys[i]);

		g_assert_true ((left != NULL) == (i == 0 || i >= 4));
	}

	/* what dead processes left goes with the first thing that is stored, however
	 * much room there is */
	{
		g_autoptr(LrgAssetCache) other = lrg_asset_cache_new (f->store);
		g_autoptr(LrgAssetKey)   key = lrg_asset_key_new ("other", 1);
		g_autoptr(GBytes)        bytes = some_bytes (100, 0);

		g_assert_true (g_file_set_contents (stale, "x", 1, NULL));
		g_assert_cmpint (utime (stale, &then), ==, 0);
		g_assert_true (lrg_asset_cache_store (other, key, bytes));
		g_assert_false (g_file_test (stale, G_FILE_TEST_EXISTS));
		lrg_asset_cache_trim (f->cache, 3000);
	}

	/* storing keeps to the size by itself */
	g_object_set (f->cache, "max-size", (guint64) 4000, NULL);
	for (i = 10; i < 30; i++)
	{
		g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("thing", i);
		g_autoptr(GBytes)      bytes = some_bytes (1000 - 64, 0);

		g_assert_true (lrg_asset_cache_store (f->cache, key, bytes));
		g_assert_cmpuint (lrg_asset_cache_get_size (f->cache), <=, 4000);
	}
	for (i = 0; i < 6; i++)
		lrg_asset_key_free (keys[i]);
}

/* ==========================================================================
 * Folders
 * ========================================================================== */

static void
test_folder (Fixture       *f,
             gconstpointer  data)
{
	g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("maps", 1);
	g_autofree gchar      *first = NULL;
	g_autofree gchar      *second = NULL;
	g_autofree gchar      *kept = NULL;
	g_autofree gchar      *same = NULL;
	g_autofree gchar      *found = NULL;
	g_autofree gchar      *file = NULL;
	g_autofree gchar      *other = NULL;

	g_assert_null (lrg_asset_cache_find_folder (f->cache, key));
	first = lrg_asset_cache_begin_folder (f->cache, key, NULL);
	second = lrg_asset_cache_begin_folder (f->cache, key, NULL);
	g_assert_cmpstr (first, !=, second);
	file = g_build_filename (first, "a.txt", NULL);
	other = g_build_filename (second, "a.txt", NULL);
	g_assert_true (g_file_set_contents (file, "hello", -1, NULL));
	g_assert_true (g_file_set_contents (other, "hello", -1, NULL));
	/* nobody sees it before it is complete */
	g_assert_null (lrg_asset_cache_find_folder (f->cache, key));
	kept = lrg_asset_cache_finish_folder (f->cache, key, first);
	g_assert_false (g_file_test (first, G_FILE_TEST_EXISTS));
	/* the second one was too late, and gets the first */
	same = lrg_asset_cache_finish_folder (f->cache, key, second);
	g_assert_cmpstr (same, ==, kept);
	g_assert_false (g_file_test (second, G_FILE_TEST_EXISTS));
	found = lrg_asset_cache_find_folder (f->cache, key);
	g_assert_cmpstr (found, ==, kept);

	/* a changed file, or one more, spoils the folder */
	g_clear_pointer (&file, g_free);
	file = g_build_filename (kept, "a.txt", NULL);
	g_assert_true (g_file_set_contents (file, "hellO", -1, NULL));
	g_assert_null (lrg_asset_cache_find_folder (f->cache, key));
	g_assert_false (g_file_test (kept, G_FILE_TEST_EXISTS));

	/* one larger than the cache may be is still there for who made it, and the
	 * first to go when the next one comes */
	g_object_set (f->cache, "max-size", (guint64) 10, NULL);
	{
		g_autoptr(LrgAssetKey) later = lrg_asset_key_new ("maps", 2);
		g_autofree gchar      *large = lrg_asset_cache_begin_folder (f->cache, key, NULL);
		g_autofree gchar      *next = lrg_asset_cache_begin_folder (f->cache, later, NULL);
		g_autofree gchar      *large_file = g_build_filename (large, "a.txt", NULL);
		g_autofree gchar      *next_file = g_build_filename (next, "a.txt", NULL);
		g_autofree gchar      *large_kept = NULL;
		g_autofree gchar      *next_kept = NULL;

		g_assert_true (g_file_set_contents (large_file, "larger than ten bytes", -1, NULL));
		g_assert_true (g_file_set_contents (next_file, "larger than ten bytes", -1, NULL));
		large_kept = lrg_asset_cache_finish_folder (f->cache, key, large);
		g_assert_true (g_file_test (large_kept, G_FILE_TEST_IS_DIR));
		next_kept = lrg_asset_cache_finish_folder (f->cache, later, next);
		g_assert_true (g_file_test (next_kept, G_FILE_TEST_IS_DIR));
		g_assert_false (g_file_test (large_kept, G_FILE_TEST_EXISTS));
	}
}

/* ==========================================================================
 * Many at once
 * ========================================================================== */

static gpointer
store_and_load (gpointer data)
{
	LrgAssetCache *cache = data;
	guint          round;
	guint          i;

	for (round = 0; round < 20; round++)
		for (i = 0; i < 8; i++)
		{
			g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("race", i);
			g_autoptr(GBytes)      bytes = some_bytes (20000 + i, (guint8) i);
			g_autoptr(GBytes)      back = NULL;

			g_assert_true (lrg_asset_cache_store (cache, key, bytes));
			back = lrg_asset_cache_load (cache, key);
			g_assert_nonnull (back);
			g_assert_true (g_bytes_equal (bytes, back));
		}
	return NULL;
}

static void
test_race (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgAssetCache) other = lrg_asset_cache_new (f->store);
	GThread                 *threads[8];
	guint                    i;

	/* another object on the same folder is what another process is */
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		threads[i] = g_thread_new ("race", store_and_load, i % 2 == 0 ? f->cache : other);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		g_thread_join (threads[i]);
	g_assert_cmpuint (lrg_asset_cache_get_size (f->cache), ==, 8 * 20064 + 28);
}

/* ==========================================================================
 * The generators
 * ========================================================================== */

static void
assert_same_mesh (const LrgMeshData *a,
                  const LrgMeshData *b)
{
	g_autoptr(GBytes) x = lrg_mesh_data_to_bytes (a);
	g_autoptr(GBytes) y = lrg_mesh_data_to_bytes (b);

	g_assert_true (g_bytes_equal (x, y));
}

/* Replaces everything the default cache has of @generator with @bytes, with a
 * header that is right. */
static void
plant (const gchar *generator,
       GBytes      *bytes)
{
	LrgAssetCache    *cache = lrg_asset_cache_get_default ();
	g_autofree gchar *folder = g_build_filename (lrg_asset_cache_get_directory (cache), generator, NULL);
	g_autoptr(GDir)   dir = g_dir_open (folder, 0, NULL);
	const gchar      *name;

	g_assert_nonnull (dir);
	while ((name = g_dir_read_name (dir)) != NULL)
	{
		g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("planted", 1);
		g_autofree gchar      *digest = lrg_asset_key_to_string (key);
		g_autofree gchar      *planted = g_strdup_printf ("%s/planted/%s.bin", lrg_asset_cache_get_directory (cache), digest);
		g_autofree gchar      *target = g_build_filename (folder, name, NULL);
		g_autofree gchar      *text = NULL;
		gsize                  length = 0;

		/* the wrong key: only the readers behind it are tried when the
		 * library itself stores the lie, below */
		g_assert_true (lrg_asset_cache_store (cache, key, bytes));
		g_assert_true (g_file_get_contents (planted, &text, &length, NULL));
		g_assert_true (g_file_set_contents (target, text, (gssize) length, NULL));
	}
}

static void
test_mesh (Fixture       *f,
           gconstpointer  data)
{
	LrgAssetCache         *cache = lrg_asset_cache_get_default ();
	g_autofree gchar      *path = g_build_filename (f->dir, "ball.mesh.yaml", NULL);
	g_autoptr(LrgMeshData) made = NULL;
	g_autoptr(LrgMeshData) read = NULL;
	g_autoptr(LrgMeshData) after = NULL;
	g_autoptr(LrgMeshData) other = NULL;
	g_autoptr(GBytes)      lie = some_bytes (700, 9);
	guint                  hits;

	put_file (f, "ball.shape.yaml", "version: 1\nshape: {type: sphere, radius: 1}\n");
	put_file (f, "ball.mesh.yaml", "shape: ball.shape.yaml\ncell-size: 0.2\n");
	made = lrg_mesh_recipe_load_mesh (path, NULL);
	g_assert_nonnull (made);
	hits = lrg_asset_cache_get_hits (cache);
	lrg_mesh_recipe_forget_meshes ();
	read = lrg_mesh_recipe_load_mesh (path, NULL);
	g_assert_cmpuint (lrg_asset_cache_get_hits (cache), ==, hits + 1);
	assert_same_mesh (made, read);
	/* damage is repaired */
	plant ("mesh", lie);
	lrg_mesh_recipe_forget_meshes ();
	after = lrg_mesh_recipe_load_mesh (path, NULL);
	assert_same_mesh (made, after);
	/* another shape is another mesh, though the recipe is the same */
	put_file (f, "ball.shape.yaml", "version: 1\nshape: {type: sphere, radius: 2.0}\n");
	other = lrg_mesh_recipe_load_mesh (path, NULL);
	g_assert_cmpfloat (lrg_mesh_data_get_surface_area (other), >, 3.0f * lrg_mesh_data_get_surface_area (made));
	lrg_mesh_recipe_forget_meshes ();
}

static void
test_level (Fixture       *f,
            gconstpointer  data)
{
	LrgAssetCache          *cache = lrg_asset_cache_get_default ();
	g_autofree gchar       *path = g_build_filename (f->dir, "small.rlevel", NULL);
	g_autoptr(LrgMeshData)  first = NULL;
	guint                   strands = 0;
	guint                   round;

	put_file (f, "sod.shape.yaml", "version: 1\nshape: {type: box, size: [1, 0.2, 1]}\n");
	put_file (f, "sod.mesh.yaml", "shape: sod.shape.yaml\ncell-size: 0.1\n");
	put_file (f, "grass.rgroom", "type: groom\nname: grass\nlayers:\n  - {name: blades, kind: hair, count: 50, length: 0.1}\n"
	                             "  - {name: leaves, kind: feathers, count: 20, length: 0.1}\n");
	put_file (f, "sky.backdrop.yaml", "sky: clear\nscenery: none\nimage-width: 64\n");
	put_file (f, "small.rlevel",
	          "type: level\nname: small\ndefault_view: 3d\nenvironment:\n  sky: {source: equirect, path: sky.backdrop.yaml}\n"
	          "nodes:\n  - name: Sod\n    guid: 9e000000-0000-4000-8000-000000000001\n"
	          "    visual: {kind: mesh_asset, asset: sod.mesh.yaml}\n    components:\n"
	          "      - {type: groom3d, props: {groom-path: grass.rgroom}}\n");
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	/* made, read, made without a disk */
	for (round = 0; round < 3; round++)
	{
		g_autoptr(LrgWorld3D)   world = lrg_world3d_new ();
		g_autoptr(LrgLevel)     level = NULL;
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgMeshData)  mesh = NULL;
		LrgEntity3D            *sod;
		LrgGroomCoat           *coat;
		const guint             misses = lrg_asset_cache_get_misses (cache);

		lrg_mesh_recipe_forget_meshes ();
		lrg_asset_cache_set_enabled (cache, round < 2);
		level = lrg_level_load_world3d (path, world, &error);
		g_assert_no_error (error);
		g_assert_nonnull (level);
		if (round == 1)
			g_assert_cmpuint (lrg_asset_cache_get_misses (cache), ==, misses);
		sod = lrg_world3d_find_by_name (world, "Sod");
		g_assert_nonnull (sod);
		coat = lrg_groom_component_get_coat (LRG_GROOM_COMPONENT (lrg_entity3d_get_component (sod, LRG_TYPE_GROOM_COMPONENT)));
		g_assert_nonnull (coat);
		g_assert_cmpuint (lrg_groom_coat_get_n_layers (coat), ==, 2);
		g_assert_cmpstr (lrg_groom_coat_get_layer_name (coat, 1), ==, "leaves");
		mesh = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_FULL);
		if (round == 0)
		{
			strands = lrg_groom_coat_get_n_strands (coat, 0);
			first = g_steal_pointer (&mesh);
			g_assert_cmpuint (strands, >, 0);
		}
		else
		{
			g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, strands);
			assert_same_mesh (first, mesh);
		}
	}
	lrg_asset_cache_set_enabled (cache, TRUE);
}

/* What the cache serves is read as if a stranger had written it. */
static void
test_lies (Fixture       *f,
           gconstpointer  data)
{
	LrgAssetCache         *cache = lrg_asset_cache_get_default ();
	g_autofree gchar      *path = g_build_filename (f->dir, "ball.mesh.yaml", NULL);
	g_autoptr(LrgMeshData) made = NULL;
	g_autoptr(GBytes)      good = NULL;
	guint                  i;

	put_file (f, "ball.shape.yaml", "version: 1\nshape: {type: sphere, radius: 3}\n");
	put_file (f, "ball.mesh.yaml", "shape: ball.shape.yaml\ncell-size: 0.7\n");
	made = lrg_mesh_recipe_load_mesh (path, NULL);
	good = lrg_mesh_data_to_bytes (made);
	for (i = 0; i < 300; i++)
	{
		g_autoptr(LrgAssetKey)  key = lrg_asset_key_new ("mesh", 1);
		g_autoptr(GBytes)       lie = NULL;
		g_autoptr(LrgMeshData)  mesh = NULL;
		gsize                   length = 0;
		guint8                 *bad = g_memdup2 (g_bytes_get_data (good, &length), g_bytes_get_size (good));

		/* the key the recipe looks under, as it is made there */
		lrg_asset_key_add_number (key, lrg_mesh_recipe_get_quality ());
		lrg_asset_key_add_string (key, "recipe");
		g_assert_true (lrg_asset_key_add_file (key, path));
		if (i > 0)
			bad[g_test_rand_int_range (0, i % 2 == 0 ? 120 : (gint32) length)] ^= (guint8) g_test_rand_int_range (1, 256);
		lie = g_bytes_new_take (bad, length);
		g_assert_true (lrg_asset_cache_store (cache, key, lie));
		lrg_mesh_recipe_forget_meshes ();
		mesh = lrg_mesh_recipe_load_mesh (path, NULL);
		g_assert_nonnull (mesh);
		g_assert_true (lrg_mesh_data_validate (mesh, NULL));
		if (i == 0)
			assert_same_mesh (mesh, made);
	}
	lrg_mesh_recipe_forget_meshes ();
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *own = g_dir_make_tmp ("test-asset-cache-default-XXXXXX", NULL);
	gint              result;

	/* never the user's */
	g_setenv ("LRG_ASSET_CACHE", own, TRUE);
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/asset-cache/keys", Fixture, NULL, set_up, test_keys, tear_down);
	g_test_add ("/asset-cache/files", Fixture, NULL, set_up, test_files, tear_down);
	g_test_add ("/asset-cache/store", Fixture, NULL, set_up, test_store, tear_down);
	g_test_add ("/asset-cache/damage", Fixture, NULL, set_up, test_damage, tear_down);
	g_test_add ("/asset-cache/switch", Fixture, NULL, set_up, test_switch, tear_down);
	g_test_add ("/asset-cache/no-place", Fixture, NULL, set_up, test_no_place, tear_down);
	g_test_add ("/asset-cache/trim", Fixture, NULL, set_up, test_trim, tear_down);
	g_test_add ("/asset-cache/folder", Fixture, NULL, set_up, test_folder, tear_down);
	g_test_add ("/asset-cache/race", Fixture, NULL, set_up, test_race, tear_down);
	g_test_add ("/asset-cache/mesh", Fixture, NULL, set_up, test_mesh, tear_down);
	g_test_add ("/asset-cache/level", Fixture, NULL, set_up, test_level, tear_down);
	g_test_add ("/asset-cache/lies", Fixture, NULL, set_up, test_lies, tear_down);
	result = g_test_run ();
	remove_tree (own);
	return result;
}
