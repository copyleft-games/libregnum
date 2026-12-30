/* test-landscape.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTree and LrgLandscape: files and their mistakes, trees that are the same
 * tree in every detail, ground that follows roads and streams, plants that
 * keep off them, the asset cache behind it, and what the component draws.
 */

#include <fcntl.h>
#include <math.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <raylib.h>
#include <rlgl.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <libregnum.h>

static const gchar small_land[] =
	"type: landscape\n"
	"seed: 5\n"
	"cells: 256\n"
	"cell-size: 4\n"
	"hills: 40\n"
	"hill-size: 200\n"
	"rim: 0\n"
	"calm: 40\n"
	"calm-border: 200\n"
	"clearing: 15\n"
	"field-size: 90\n"
	"woods: 0.25\n"
	"wood-size: 90\n"
	"lines:\n"
	"  - {kind: road, width: 6, shoulder: 0.5, ditch: 0.3, blend: 20, points: \"-500 20, -100 5, 0 0, 100 0, 500 -60\"}\n"
	"  - {kind: stream, width: 3, depth: 2, points: \"200 -500, 210 0, 200 500\"}\n"
	"  - {kind: yard, points: \"-10 8, 10 8, 10 24, -10 24\"}\n"
	"  - {kind: row, plant: thorn, spacing: 5, points: \"-30 -12, 30 -12\"}\n"
	"plants:\n"
	"  - {name: oak, tree: oak.tree.yaml, place: woods, spacing: 9, points: \"20 30\"}\n"
	"  - {name: thorn, tree: thorn.tree.yaml, place: boundary, spacing: 4, follow-slope: true}\n";

typedef struct
{
	gchar *dir;
	gchar *land;
	gchar *level;
} Fixture;

static void
put_file (const gchar *dir,
          const gchar *name,
          const gchar *text)
{
	g_autofree gchar *path = g_build_filename (dir, name, NULL);

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	f->dir = g_dir_make_tmp ("test-landscape-XXXXXX", NULL);
	put_file (f->dir, "small.landscape.yaml", small_land);
	put_file (f->dir, "oak.tree.yaml", "species: oak\nvariants: 1\nheight: 10\n");
	put_file (f->dir, "thorn.tree.yaml", "species: hawthorn\nvariants: 2\n");
	put_file (f->dir, "small.rlevel",
	          "type: level\nname: small\ndefault_view: 3d\nnodes:\n"
	          "  - name: Sun\n    guid: 9e000000-0000-4000-8000-000000000001\n"
	          "    transform: {location: [0, 10, 0], rotation: [-0.9, 0.5, 0]}\n"
	          "    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 1.0}}\n"
	          "  - name: Land\n    guid: 9e000000-0000-4000-8000-000000000002\n"
	          "    transform: {location: [100, 2, 0]}\n"
	          "    components:\n      - {type: landscape3d, props: {landscape-path: small.landscape.yaml}}\n");
	f->land = g_build_filename (f->dir, "small.landscape.yaml", NULL);
	f->level = g_build_filename (f->dir, "small.rlevel", NULL);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(GDir)  dir = g_dir_open (f->dir, 0, NULL);
	const gchar     *name;

	while ((name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *path = g_build_filename (f->dir, name, NULL);

		g_remove (path);
	}
	g_rmdir (f->dir);
	g_free (f->dir);
	g_free (f->land);
	g_free (f->level);
}

/* ==========================================================================
 * Trees
 * ========================================================================== */

static void
test_tree_details (void)
{
	guint kind;

	for (kind = LRG_TREE_SPECIES_OAK; kind <= LRG_TREE_SPECIES_HEDGE; kind++)
	{
		g_autoptr(LrgTree) tree = lrg_tree_new ((LrgTreeSpecies) kind);
		gfloat             tall = 0.0f, area = 0.0f;
		guint              last = G_MAXUINT, d;

		for (d = 0; d < LRG_TREE_N_DETAILS; d++)
		{
			g_autoptr(LrgMeshData) mesh = lrg_tree_build (tree, 0, d);
			g_autoptr(LrgMeshData) again = lrg_tree_build (tree, 0, d);
			g_autoptr(GBytes)      a = lrg_mesh_data_to_bytes (mesh), b = lrg_mesh_data_to_bytes (again);
			g_autoptr(LrgMeshData) leaves = NULL;
			gfloat                 low[3], high[3], size;
			guint                  i;

			g_assert_true (g_bytes_equal (a, b));
			g_assert_true (lrg_mesh_data_validate (mesh, NULL));
			g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 2);
			/* a coarser detail has fewer triangles, but is as large and as leafy */
			g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), <, last);
			last = lrg_mesh_data_get_n_triangles (mesh);
			g_assert_true (lrg_mesh_data_get_bounds (mesh, low, high));
			g_assert_cmpfloat (low[1], >, -1.0f);
			if (d == 0)
				tall = high[1];
			g_assert_cmpfloat (high[1], >, 0.85f * tall);
			g_assert_cmpfloat (high[1], <, 1.25f * tall);
			leaves = lrg_mesh_data_extract_submesh (mesh, 1);
			size = lrg_mesh_data_get_surface_area (leaves);
			if (d == 0)
				area = size;
			else
			{
				g_assert_cmpfloat (size, >, 0.3f * area);
				g_assert_cmpfloat (size, <, 1.5f * area);
			}
			for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
			{
				const gfloat *uv = lrg_mesh_data_get_uvs (mesh, NULL) + (gsize) i * 2;

				g_assert_cmpfloat (uv[0], >=, 0.0f);
				g_assert_cmpfloat (uv[0], <=, 1.0f);
			}
		}
		/* few enough for a wood */
		g_assert_cmpuint (last, <, 900);
	}
}

static void
test_tree_settings (void)
{
	g_autoptr(LrgTree)     tree = NULL;
	g_autoptr(LrgTree)     broken = NULL;
	g_autoptr(LrgMeshData) one = NULL;
	g_autoptr(LrgMeshData) other = NULL;
	g_autoptr(GBytes)      a = NULL;
	g_autoptr(GBytes)      b = NULL;
	g_autoptr(GError)      error = NULL;
	gfloat                 low[3], high[3];

	tree = lrg_tree_new_from_data ("species: birch\nheight: 6\nvariants: 2\nseed: 9\n", -1, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_tree_get_n_variants (tree), ==, 2);
	one = lrg_tree_build (tree, 0, 1);
	other = lrg_tree_build (tree, 1, 1);
	a = lrg_mesh_data_to_bytes (one);
	b = lrg_mesh_data_to_bytes (other);
	g_assert_false (g_bytes_equal (a, b));
	g_assert_true (lrg_mesh_data_get_bounds (one, low, high));
	g_assert_cmpfloat (high[1], >, 4.5f);
	g_assert_cmpfloat (high[1], <, 9.0f);

	broken = lrg_tree_new_from_data ("species: palm\n", -1, &error);
	g_assert_null (broken);
	g_assert_nonnull (error);
	g_clear_error (&error);
	broken = lrg_tree_new_from_data ("species: oak\nleaf-color: green\n", -1, &error);
	g_assert_null (broken);
	g_assert_nonnull (error);
	g_clear_error (&error);
	broken = lrg_tree_new_from_data ("species: oak\nheight: 1e9\n", -1, &error);
	g_assert_null (broken);
	g_assert_nonnull (error);
}

/* The graphics card counts vertices in 16 bits: the most foliage there is
 * thins out instead of breaking. */
static void
test_tree_full (void)
{
	static const gchar *const kinds[] = { "hawthorn", "oak", "spruce" };
	guint i, d;

	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
	{
		g_autofree gchar  *text = g_strdup_printf ("species: %s\nfoliage: 4\n", kinds[i]);
		g_autoptr(LrgTree) tree = lrg_tree_new_from_data (text, -1, NULL);

		for (d = 0; d < LRG_TREE_N_DETAILS; d++)
		{
			g_autoptr(LrgMeshData) mesh = lrg_tree_build (tree, 0, d);

			g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), <=, 65535);
			if (d == 0)
				g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >, 15000);
		}
	}
}

static void
test_tree_picture (void)
{
	g_autoptr(LrgTree)  tree = lrg_tree_new (LRG_TREE_SPECIES_BIRCH);
	g_autoptr(GrlImage) normal = NULL;
	g_autoptr(GrlImage) color = lrg_tree_bake_texture (tree, 256, &normal);
	const guint8       *px = grl_image_get_pixels (color, NULL);
	guint               solid = 0, green = 0, x, y;

	g_assert_cmpint (grl_image_get_width (color), ==, 256);
	g_assert_cmpint (grl_image_get_width (normal), ==, 256);
	for (y = 0; y < 256; y++)
		for (x = 0; x < 256; x++)
		{
			const guint8 *p = px + (y * 256 + x) * 4;

			/* bark is not cut out; it repeats upward */
			if (x < 64)
				g_assert_cmpuint (p[3], ==, 255);
			else if (p[3] > 127)
			{
				solid++;
				green += p[1] > p[2] && p[1] >= p[0];
			}
		}
	g_assert_cmpuint (solid, >, 192 * 256 / 12);
	g_assert_cmpuint (solid, <, 192 * 256 * 3 / 4);
	g_assert_cmpuint (green, >, solid * 3 / 5);
	for (x = 4; x < 60; x += 5)
	{
		const guint8 *top = px + x * 4, *bottom = px + (255 * 256 + x) * 4, *next = px + (254 * 256 + x) * 4;

		g_assert_cmpint (ABS ((gint) top[1] - bottom[1]), <=, 60 + ABS ((gint) next[1] - bottom[1]) * 2);
	}
}

/* ==========================================================================
 * The land
 * ========================================================================== */

static gfloat
at (const gfloat *heights,
    guint         n,
    gfloat        spacing,
    gfloat        x,
    gfloat        z)
{
	const guint ix = (guint) (x / spacing + 0.5f * (gfloat) (n - 1) + 0.5f), iz = (guint) (z / spacing + 0.5f * (gfloat) (n - 1) + 0.5f);

	g_assert_cmpuint (ix, <, n);
	g_assert_cmpuint (iz, <, n);
	return heights[(gsize) iz * n + ix];
}

static void
test_heights (void)
{
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgLandscape) land = lrg_landscape_new_from_data (small_land, -1, &error);
	g_autofree gfloat      *h = NULL;
	g_autofree gfloat      *again = NULL;
	guint                   n = 0, m = 0, i;
	gfloat                  spacing = 0.0f, high = 0.0f;

	g_assert_no_error (error);
	h = lrg_landscape_make_heights (land, &n, &spacing);
	again = lrg_landscape_make_heights (land, &m, &spacing);
	g_assert_cmpuint (n, ==, 256);
	g_assert_cmpfloat (spacing, ==, 4.0f);
	g_assert_true (memcmp (h, again, (gsize) n * n * sizeof (gfloat)) == 0);
	for (i = 0; i < n * n; i++)
	{
		g_assert_true (isfinite (h[i]));
		high = MAX (high, h[i]);
	}
	/* hills, but not around the origin */
	g_assert_cmpfloat (high, >, 15.0f);
	g_assert_cmpfloat (fabsf (at (h, n, spacing, 0.0f, -30.0f)), <, 0.01f);
	/* the brook lies below its banks */
	g_assert_cmpfloat (at (h, n, spacing, 210.0f, 60.0f), <, at (h, n, spacing, 230.0f, 60.0f) - 0.5f);
	g_assert_cmpfloat (at (h, n, spacing, 210.0f, 60.0f), <, at (h, n, spacing, 190.0f, 60.0f) - 0.5f);
}

static void
test_mistakes (void)
{
	static const struct
	{
		const gchar *text;
		const gchar *says;
	} cases[] = {
		{ "type: landscape\nlines:\n  - {kind: road, points: \"1 2\"}\n", "too few" },
		{ "type: landscape\nlines:\n  - {kind: road, points: \"1 2, 3 four\"}\n", "points" },
		{ "type: landscape\nlines:\n  - {kind: row, plant: elm, points: \"1 2, 3 4\"}\n", "no plant has this name" },
		{ "type: landscape\nplants:\n  - {name: nothing}\n", "either a tree or a mesh" },
		{ "type: landscape\ncells: 100000\n", "cells" },
		{ "type: landscape\nmountains: 3\n", "mountains" },
		/* what would take the memory of the machine */
		{ "type: landscape\ncells: 4096\ncell-size: 32\nfield-size: 3\n", "field-size" },
		{ "type: landscape\nlines:\n  - {kind: road, points: \"-900000 0, 900000 0, -900000 9\"}\n", "too far apart" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgLandscape) land = lrg_landscape_new_from_data (cases[i].text, -1, &error);

		g_assert_null (land);
		g_assert_nonnull (error);
		if (strstr (error->message, cases[i].says) == NULL)
			g_error ("'%s' does not say '%s'", error->message, cases[i].says);
	}
}

static void
test_save (Fixture       *f,
           gconstpointer  data)
{
	g_autofree gchar       *copy = g_build_filename (f->dir, "copy.landscape.yaml", NULL);
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgLandscape) land = lrg_landscape_new_from_file (f->land, &error);
	g_autoptr(LrgLandscape) back = NULL;
	g_autofree gfloat      *a = NULL;
	g_autofree gfloat      *b = NULL;
	guint                   n = 0, m = 0;
	gfloat                  spacing;

	g_assert_no_error (error);
	g_assert_true (lrg_landscape_save_to_file (land, copy, &error));
	g_assert_no_error (error);
	back = lrg_landscape_new_from_file (copy, &error);
	g_assert_no_error (error);
	a = lrg_landscape_make_heights (land, &n, &spacing);
	b = lrg_landscape_make_heights (back, &m, &spacing);
	g_assert_cmpuint (n, ==, m);
	g_assert_true (memcmp (a, b, (gsize) n * n * sizeof (gfloat)) == 0);
}

/* ==========================================================================
 * The component
 * ========================================================================== */

static LrgWorld3D *
load (Fixture                *f,
      LrgLandscapeComponent **out_land)
{
	LrgWorld3D        *world = lrg_world3d_new ();
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgLevel) level = NULL;

	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	level = lrg_level_load_world3d (f->level, world, &error);
	g_assert_no_error (error);
	*out_land = LRG_LANDSCAPE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Land"),
	                                                                 LRG_TYPE_LANDSCAPE_COMPONENT));
	g_assert_nonnull (*out_land);
	return world;
}

static void
test_component (Fixture       *f,
                gconstpointer  data)
{
	LrgAssetCache         *cache = lrg_asset_cache_get_default ();
	LrgLandscapeComponent *land = NULL;
	g_autoptr(LrgWorld3D)  world = load (f, &land);
	guint                  n = lrg_landscape_component_get_n_plants (land), misses;
	gfloat                 y = 99.0f;

	/* the entity stands at 100, 2, 0 */
	g_assert_cmpuint (n, >, 200);
	g_assert_true (lrg_landscape_component_height_at (land, 100.0f, 0.0f, &y));
	g_assert_cmpfloat (fabsf (y - 2.0f), <, 0.02f);
	/* the camber of the road, and its ditch */
	g_assert_true (lrg_landscape_component_height_at (land, 100.0f, 2.9f, &y));
	g_assert_cmpfloat (y, <, 1.98f);
	g_assert_true (lrg_landscape_component_height_at (land, 100.0f, -4.8f, &y));
	g_assert_cmpfloat (y, <, 1.85f);
	/* it goes on without steps, whatever it crosses */
	{
		gfloat last = 2.0f, slope = 0.0f;
		guint  i;

		for (i = 0; i < 90; i++)
		{
			g_assert_true (lrg_landscape_component_height_at (land, 100.0f + (gfloat) i, 0.0f, &y));
			g_assert_cmpfloat (fabsf (y - last), <, 0.3f);
			g_assert_cmpfloat (fabsf (y - last - slope), <, 0.06f);
			slope = y - last;
			last = y;
		}
	}
	/* the yard is flat, also over the ditch */
	g_assert_true (lrg_landscape_component_height_at (land, 104.0f, 16.0f, &y));
	g_assert_cmpfloat (fabsf (y - 1.988f), <, 0.01f);
	g_assert_false (lrg_landscape_component_height_at (land, 5000.0f, 0.0f, &y));

	/* the second time it is read */
	{
		LrgLandscapeComponent *other = NULL;
		g_autoptr(LrgWorld3D)  again = NULL;

		misses = lrg_asset_cache_get_misses (cache);
		again = load (f, &other);
		g_assert_cmpuint (lrg_landscape_component_get_n_plants (other), ==, n);
		g_assert_cmpuint (lrg_asset_cache_get_misses (cache), ==, misses);
	}
	/* and a lie in the cache does not matter */
	{
		g_autoptr(LrgAssetKey)  key = lrg_asset_key_new ("landscape", 5);
		g_autoptr(GBytes)       bytes = NULL;
		g_autoptr(GBytes)       lie = NULL;
		g_autoptr(LrgWorld3D)   again = NULL;
		LrgLandscapeComponent  *other = NULL;
		gsize                   length = 0;
		guint8                 *bad;
		guint                   i;

		lrg_asset_key_add_data (key, small_land, strlen (small_land));
		bytes = lrg_asset_cache_load (cache, key);
		g_assert_nonnull (bytes);
		for (i = 0; i < 12; i++)
		{
			g_clear_pointer (&lie, g_bytes_unref);
			bad = g_memdup2 (g_bytes_get_data (bytes, &length), g_bytes_get_size (bytes));
			bad[g_test_rand_int_range (0, i < 6 ? 200 : (gint32) length)] ^= 0x55;
			lie = i == 11 ? g_bytes_new_from_bytes (bytes, 0, length / 2) : g_bytes_new (bad, length);
			g_free (bad);
			g_assert_true (lrg_asset_cache_store (cache, key, lie));
			g_clear_object (&again);
			again = load (f, &other);
			g_assert_cmpuint (lrg_landscape_component_get_n_plants (other), >, 0);
		}
		g_assert_true (lrg_asset_cache_store (cache, key, bytes));
	}
}

/* The finer heights of the middle are those that are drawn. */
static void
test_middle_heights (Fixture       *f,
                     gconstpointer  data)
{
	g_autoptr(GError)                error = NULL;
	g_autoptr(LrgLandscape)          land = lrg_landscape_new_from_file (f->land, &error);
	g_autoptr(LrgLandscapeComponent) component = lrg_landscape_component_new (f->land);
	g_autofree gfloat               *h = NULL;
	guint                            n = 0, ix, iz;
	gfloat                           spacing = 0.0f, half;

	g_assert_no_error (error);
	h = lrg_landscape_make_middle_heights (land, &n, &spacing);
	g_assert_cmpfloat (spacing, ==, 0.25f);
	half = 0.5f * spacing * (gfloat) (n - 1);
	for (iz = 66; iz < n - 66; iz += 7)
		for (ix = 66; ix < n - 66; ix += 7)
		{
			gfloat y = 0.0f;

			g_assert_true (lrg_landscape_component_height_at (component, (gfloat) ix * spacing - half, (gfloat) iz * spacing - half, &y));
			g_assert_cmpfloat_with_epsilon (h[(gsize) iz * n + ix], y, 0.001f);
		}
}

#ifdef G_OS_UNIX       /* a pipe stands in for the file */
typedef struct
{
	gchar       *path;
	const gchar *first;    /* what the first who opens @path reads */
	const gchar *then;     /* what is there afterwards */
} Feed;

static gpointer
feed_thread (gpointer data)
{
	const Feed       *feed = (const Feed *) data;
	g_autofree gchar *other = g_strconcat (feed->path, ".other", NULL);
	const gint        fd = open (feed->path, O_WRONLY | O_CLOEXEC);

	/* the reader has it open and gets nothing before the other is there */
	g_assert_cmpint (fd, >=, 0);
	g_assert_true (g_file_set_contents (other, feed->then, -1, NULL));
	g_assert_cmpint (g_rename (other, feed->path), ==, 0);
	g_assert_cmpint (write (fd, feed->first, strlen (feed->first)), ==, (gssize) strlen (feed->first));
	close (fd);
	return NULL;
}

static gboolean
is_kept (const gchar *kind,
         guint        version,
         const gchar *text)
{
	g_autoptr(LrgAssetKey) key = lrg_asset_key_new (kind, version);
	g_autoptr(GBytes)      bytes = NULL;

	lrg_asset_key_add_data (key, text, strlen (text));
	bytes = lrg_asset_cache_load (lrg_asset_cache_get_default (), key);
	return bytes != NULL;
}

/* A file that is written to while it is read: what is made of the old text is
 * never kept as if it were the new one's. */
static void
test_file_changes (Fixture       *f,
                   gconstpointer  data)
{
	static const gchar    before[] = "species: oak\nvariants: 1\nheight: 9\n", after[] = "species: oak\nvariants: 1\nheight: 14\n";
	g_autofree gchar     *oak = g_build_filename (f->dir, "oak.tree.yaml", NULL);
	g_autofree gchar     *hilly = g_strconcat (small_land, "wetness: 0.2\n", NULL);
	g_autofree gchar     *flat = g_strconcat (small_land, "wetness: 0.3\n", NULL);
	const Feed            tree = { oak, before, after }, land = { f->land, hilly, flat };
	g_autoptr(LrgWorld3D) world = NULL;
	LrgLandscapeComponent *component = NULL;
	GThread              *thread;
	gfloat                y = 0.0f;

	g_unlink (oak);
	g_assert_cmpint (mkfifo (oak, 0600), ==, 0);
	thread = g_thread_new ("feed", feed_thread, (gpointer) &tree);
	world = load (f, &component);
	g_thread_join (thread);
	g_assert_true (is_kept ("tree", 6, before));
	/* with a window the component reads the new file afterwards, and keeps it */
	if (!IsWindowReady ())
		g_assert_false (is_kept ("tree", 6, after));

	g_unlink (f->land);
	g_assert_cmpint (mkfifo (f->land, 0600), ==, 0);
	thread = g_thread_new ("feed", feed_thread, (gpointer) &land);
	{
		g_autoptr(LrgLandscapeComponent) alone = lrg_landscape_component_new (f->land);

		g_assert_true (lrg_landscape_component_height_at (alone, 0.0f, 0.0f, &y));
	}
	g_thread_join (thread);
	g_assert_true (is_kept ("landscape", 5, hilly));
	g_assert_false (is_kept ("landscape", 5, flat));
}
#endif

/* A stone is made again when meshes are to be finer. */
static void
test_quality (Fixture       *f,
              gconstpointer  data)
{
	LrgAssetCache         *cache = lrg_asset_cache_get_default ();
	const gfloat           quality = lrg_mesh_recipe_get_quality ();
	LrgLandscapeComponent *land = NULL;
	guint                  misses, i;

	put_file (f->dir, "stone.shape.yaml", "version: 1\nshape: {type: sphere, radius: 0.5}\n");
	put_file (f->dir, "stone.mesh.yaml", "shape: stone.shape.yaml\ncell-size: 0.1\n");
	put_file (f->dir, "small.landscape.yaml",
	          "type: landscape\nseed: 78\ncells: 256\ncell-size: 2\nwoods: 0\nfield-size: 0\n"
	          "plants:\n  - {name: stone, mesh: stone.mesh.yaml, place: points, points: \"3 4\"}\n");
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D) world = NULL;

		if (i == 2)
			lrg_mesh_recipe_set_quality (0.5f * quality);
		misses = lrg_asset_cache_get_misses (cache);
		world = load (f, &land);
		if (i == 1)
			g_assert_cmpuint (lrg_asset_cache_get_misses (cache), ==, misses);
		else
			g_assert_cmpuint (lrg_asset_cache_get_misses (cache), >, misses);
	}
	lrg_mesh_recipe_set_quality (quality);
}

/* ==========================================================================
 * What is drawn
 * ========================================================================== */

static const gchar plain_land[] =
	"type: landscape\nseed: 3\ncells: 256\ncell-size: 4\nhills: 0\nrim: 0\nwoods: 0\nfield-size: 0\ngrass: 0\n";

static GrlRenderTexture *
draw (LrgWorld3DRenderer *renderer,
      LrgWorld3D         *world,
      const gfloat       *eye,
      const gfloat       *target,
      Image              *out)
{
	GrlRenderTexture       *picture = grl_render_texture_new (320, 180);
	g_autoptr(LrgCamera3D)  camera = lrg_camera3d_new ();
	guint                   i;

	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
	lrg_camera3d_set_fovy (camera, 55.0f);
	for (i = 0; i < 3; i++)
		lrg_world3d_renderer_render (renderer, world, camera, picture, 320, 180);
	grl_render_texture_begin (picture);
	out->data = rlReadScreenPixels (320, 180);
	grl_render_texture_end (picture);
	out->width = 320;
	out->height = 180;
	out->mipmaps = 1;
	out->format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	if (g_getenv ("LRG_TEST_SHOTS") != NULL)
	{
		static guint      number = 0;
		g_autofree gchar *path = g_strdup_printf ("%s/landscape-%u.png", g_getenv ("LRG_TEST_SHOTS"), number++);

		ExportImage (*out, path);
	}
	return picture;
}

static void
mean_of (const Image *image,
         guint        x0,
         guint        y0,
         guint        x1,
         guint        y1,
         gdouble     *out)
{
	const guint8 *p = image->data;
	guint         x, y, c;

	out[0] = out[1] = out[2] = 0.0;
	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			for (c = 0; c < 3; c++)
				out[c] += p[(y * (guint) image->width + x) * 4 + c];
	for (c = 0; c < 3; c++)
		out[c] /= (gdouble) (x1 - x0) * (y1 - y0);
}

static gdouble
difference (const Image *a,
            const Image *b)
{
	const guint8 *p = a->data, *q = b->data;
	const gint    n = a->width * a->height * 4;
	gdouble       sum = 0.0;
	gint          i;

	for (i = 0; i < n; i++)
		sum += ABS ((gint) p[i] - q[i]);
	return sum / n;
}

/* A plant that finds no place is no reason to make the land again. */
static void
test_nowhere (Fixture       *f,
              gconstpointer  data)
{
	LrgAssetCache        *cache = lrg_asset_cache_get_default ();
	LrgLandscapeComponent *land = NULL;
	guint                  misses = 0, i;

	put_file (f->dir, "small.landscape.yaml",
	          "type: landscape\nseed: 77\ncells: 256\ncell-size: 2\nwoods: 0\nfield-size: 0\n"
	          "plants:\n  - {name: oak, tree: oak.tree.yaml, place: woods}\n");
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgWorld3D) world = load (f, &land);

		g_assert_cmpuint (lrg_landscape_component_get_n_plants (land), ==, 0);
		if (i == 0)
			misses = lrg_asset_cache_get_misses (cache);
	}
	g_assert_cmpuint (lrg_asset_cache_get_misses (cache), ==, misses);
}

/* More individuals than there is room for pictures of. */
static void
test_many (Fixture       *f,
           gconstpointer  data)
{
	const gfloat                  eye[3] = { 60.0f, 5.0f, 0.0f }, target[3] = { 110.0f, 2.0f, 0.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL;
	g_autoptr(GString)            text = g_string_new ("type: landscape\nseed: 3\ncells: 256\ncell-size: 2\nwoods: 0\nfield-size: 0\nplants:\n");
	Image                         image;
	GLogLevelFlags                fatal;
	guint                         near_plants = 0, i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	for (i = 0; i < 10; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("many%u.tree.yaml", i);
		g_autofree gchar *tree = g_strdup_printf ("species: birch\nseed: %u\nvariants: 4\nfoliage: 0.1\n", i + 20);

		put_file (f->dir, name, tree);
		g_string_append_printf (text, "  - {tree: %s, points: \"%u -6, %u 6, %u 9, %u -9\"}\n", name, i * 3, i * 3, i * 3, i * 3);
	}
	put_file (f->dir, "small.landscape.yaml", text->str);
	/* it warns about them */
	fatal = g_log_set_always_fatal (G_LOG_FATAL_MASK);
	world = load (f, &land);
	g_log_set_always_fatal (fatal);
	renderer = lrg_world3d_renderer_new ();
	a = draw (renderer, world, eye, target, &image);
	lrg_landscape_component_get_drawn (land, &near_plants, NULL, NULL);
	/* the first eight are drawn, the others left out */
	g_assert_cmpuint (near_plants, >, 20);
	g_assert_cmpuint (near_plants, <=, 32);
	UnloadImage (image);
	lrg_world3d_renderer_release (renderer);
}

/* The first row, from above, with something as dark as a tree in it. */
static gint
top_of (const Image *image)
{
	const guint8 *p = image->data;
	gint          x, y;

	for (y = 0; y < image->height; y++)
		for (x = 0; x < image->width; x++)
			if (p[(y * image->width + x) * 4 + 2] < 90)
				return y;
	return image->height;
}

/* A tree is as tall in every detail and on its way from one to the next. */
static void
test_morph (Fixture       *f,
            gconstpointer  data)
{
	const gfloat                  eye[3] = { 70.0f, 3.0f, 0.0f }, target[3] = { 100.0f, 9.0f, 0.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	gint                          first = 0;
	guint                         i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	put_file (f->dir, "small.landscape.yaml",
	          "type: landscape\nseed: 3\ncells: 256\ncell-size: 2\nhills: 0\nrim: 0\nwoods: 0\nfield-size: 0\ngrass: 0\nplants:\n"
	          "  - {tree: oak.tree.yaml, scale-min: 1, scale-max: 1, points: \"0 0\"}\n");
	world = load (f, &land);
	renderer = lrg_world3d_renderer_new ();
	for (i = 0; i < 12; i++)
	{
		g_autoptr(GrlRenderTexture) picture = NULL;
		Image                       image;
		gint                        top;

		g_object_set (land, "detail-distance", 4.0 * pow (0.8, i), NULL);
		picture = draw (renderer, world, eye, target, &image);
		top = top_of (&image);
		UnloadImage (image);
		if (i == 0)
			first = top;
		g_test_message ("detail distance %.2f: top at row %d", 4.0 * pow (0.8, i), top);
		g_assert_cmpint (first, >, 20);
		g_assert_cmpint (first, <, 90);
		g_assert_cmpint (ABS (top - first), <=, 9);
	}
	lrg_world3d_renderer_release (renderer);
}

/* The occlusion of an eye that looks up a little, and a lamp. */
static void
test_light (Fixture       *f,
            gconstpointer  data)
{
	/* down the road, the horizon low in the picture */
	const gfloat                  eye[3] = { 78.0f, 3.6f, 0.5f }, target[3] = { 110.0f, 9.0f, 0.5f };
	const gfloat                  down[3] = { 110.0f, 2.0f, 0.5f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgRenderQuality)   with = NULL, without = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL, b = NULL, c = NULL, d = NULL;
	g_autoptr(LrgEntity3D)        lamp = lrg_entity3d_new_with_name ("Lamp");
	g_autoptr(LrgLightComponent)  light = lrg_light_component_new ();
	Image                         plain, occluded, dark, lit;
	gdouble                       x[3], y[3];

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	world = load (f, &land);
	g_object_set (land, "grass-density", 0.0, NULL);
	renderer = lrg_world3d_renderer_new ();
	without = lrg_render_quality_new_from_data ("{level: high, auto_exposure: false, tone_map: none, bloom: 0, ambient_occlusion: off}", -1, NULL);
	with = lrg_render_quality_new_from_data ("{level: high, auto_exposure: false, tone_map: none, bloom: 0, ambient_occlusion: ground-truth}", -1, NULL);
	/* by the light of the sky alone, which is what occlusion takes away */
	lrg_component_set_enabled (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Sun"), LRG_TYPE_LIGHT_COMPONENT), FALSE);
	lrg_world3d_renderer_set_fallback_sun (renderer, FALSE);
	lrg_world3d_renderer_set_quality (renderer, without);
	a = draw (renderer, world, eye, target, &plain);
	lrg_world3d_renderer_set_quality (renderer, with);
	b = draw (renderer, world, eye, target, &occluded);
	mean_of (&plain, 130, 165, 190, 179, x);
	mean_of (&occluded, 130, 165, 190, 179, y);
	g_test_message ("open road %.0f, with occlusion %.0f", x[1], y[1]);
	/* nothing stands on it */
	g_assert_cmpfloat (y[1], >, 0.85 * x[1]);

	lrg_component_set_enabled (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Sun"), LRG_TYPE_LIGHT_COMPONENT), TRUE);

	/* squares a lamp reaches are drawn with another program */
	lrg_world3d_renderer_set_quality (renderer, NULL);
	c = draw (renderer, world, eye, down, &dark);
	g_object_set (light, "range", 7.0, "intensity", 8.0, NULL);
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (light));
	lrg_entity3d_set_position_xyz (lamp, 86.0f, 3.5f, 0.5f);
	lrg_world3d_add_entity (world, lamp);
	d = draw (renderer, world, eye, down, &lit);
	mean_of (&dark, 130, 130, 190, 179, x);
	mean_of (&lit, 130, 130, 190, 179, y);
	g_test_message ("road %.0f, with a lamp %.0f", x[1], y[1]);
	g_assert_cmpfloat (y[1], >, x[1] + 8.0);
	/* and the others look as before */
	mean_of (&dark, 0, 93, 320, 97, x);
	mean_of (&lit, 0, 93, 320, 97, y);
	g_assert_cmpfloat (fabs (x[1] - y[1]), <, 1.0);

	/* air that is switched on later is seen */
	{
		g_autoptr(GrlRenderTexture) e = NULL;
		Image                       misty;

		lrg_light_set_set_air (lrg_world3d_renderer_get_light_set (renderer), 0.05f, 0.3f, 1.0f, 8, 60.0f, NULL);
		e = draw (renderer, world, eye, down, &misty);
		mean_of (&misty, 0, 93, 320, 110, x);
		mean_of (&lit, 0, 93, 320, 110, y);
		g_test_message ("land %.0f, in thick air %.0f", y[1], x[1]);
		g_assert_cmpfloat (fabs (x[1] - y[1]), >, 5.0);
		UnloadImage (misty);
	}
	UnloadImage (plain);
	UnloadImage (occluded);
	UnloadImage (dark);
	UnloadImage (lit);
	lrg_world3d_renderer_release (renderer);
}

static void
test_draw (Fixture       *f,
           gconstpointer  data)
{
	const gfloat                  eye[3] = { 78.0f, 4.0f, 6.5f }, target[3] = { 110.0f, 2.5f, -4.0f };
	const gfloat                  up[3] = { 100.0f, 120.0f, 0.5f }, down[3] = { 100.0f, 0.0f, 0.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgRenderQuality)   quality = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL, b = NULL, c = NULL, d = NULL;
	Image                         first, bare, planned, above;
	gdouble                       ground[3];
	guint                         near_plants = 0, far_plants = 0, triangles = 0, fewer = 0;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	world = load (f, &land);
	renderer = lrg_world3d_renderer_new ();
	a = draw (renderer, world, eye, target, &first);
	lrg_landscape_component_get_drawn (land, &near_plants, &far_plants, &triangles);
	g_assert_cmpuint (near_plants, >, 5);
	g_assert_cmpuint (far_plants, >, 20);
	g_assert_cmpuint (triangles, >, 20000);
	g_assert_cmpuint (triangles, <, 3000000);
	/* grass is green */
	mean_of (&first, 200, 125, 310, 175, ground);
	g_test_message ("grass %.0f %.0f %.0f", ground[0], ground[1], ground[2]);
	g_assert_cmpfloat (ground[1], >, ground[2] + 5.0);
	g_assert_cmpfloat (ground[1], >, 20.0);

	/* without grass there are fewer triangles, and another picture */
	g_object_set (land, "grass-density", 0.0, NULL);
	b = draw (renderer, world, eye, target, &bare);
	lrg_landscape_component_get_drawn (land, NULL, NULL, &fewer);
	g_assert_cmpuint (fewer, <, triangles);
	g_assert_cmpfloat (difference (&first, &bare), >, 0.5);
	g_object_set (land, "grass-density", 1.0, NULL);

	/* with a quality: a prepass, occlusion, the lens; it stays the same place */
	quality = lrg_render_quality_new_from_data ("{level: high, auto_exposure: false, tone_map: none, bloom: 0}", -1, NULL);
	lrg_world3d_renderer_set_quality (renderer, quality);
	c = draw (renderer, world, eye, target, &planned);
	g_assert_cmpfloat (difference (&first, &planned), <, 45.0);

	/* from above the road is grey and lies in the green */
	lrg_world3d_renderer_set_quality (renderer, NULL);
	d = draw (renderer, world, up, down, &above);
	{
		gdouble road[3], beside[3];

		mean_of (&above, 155, 88, 165, 92, road);
		mean_of (&above, 155, 20, 165, 60, beside);
		g_test_message ("road %.0f %.0f %.0f, beside %.0f %.0f %.0f", road[0], road[1], road[2], beside[0], beside[1], beside[2]);
		g_assert_cmpfloat (fabs (road[1] - road[2]), <, beside[1] - beside[2]);
	}
	UnloadImage (first);
	UnloadImage (bare);
	UnloadImage (planned);
	UnloadImage (above);
	lrg_world3d_renderer_release (renderer);
}

/* How much greener a strip along the middle of a picture from above is than the
 * ground on both sides of it. */
static gdouble
strip_of (const Image *image)
{
	gdouble middle[3], above[3], below[3];

	mean_of (image, 20, 87, 300, 93, middle);
	mean_of (image, 20, 10, 300, 34, above);
	mean_of (image, 20, 146, 300, 170, below);
	return (middle[1] - middle[2]) - 0.5 * (above[1] - above[2] + below[1] - below[2]);
}

/* Beyond the end of a road, and in the brook's way, there is only ground. */
static void
test_road_end (Fixture       *f,
               gconstpointer  data)
{
	g_autofree gchar          *text = g_strconcat (plain_land, "lines:\n"
	                                               "  - {kind: road, width: 6, shoulder: 0.5, ditch: 0, points: \"-400 0, 40 0\"}\n"
	                                               "  - {kind: stream, width: 5, depth: 0.3, points: \"-400 100, 40 100\"}\n", NULL);
	/* on the road, beyond its end, beyond that of the brook */
	static const gfloat        places[3][2] = { { 120.0f, 0.0f }, { 156.0f, 0.0f }, { 156.0f, 100.0f } };
	LrgLandscapeComponent     *land = NULL;
	g_autoptr(LrgWorld3D)      world = NULL;
	guint                      i;

	put_file (f->dir, "small.landscape.yaml", text);
	world = load (f, &land);
	for (i = 0; i < G_N_ELEMENTS (places); i++)
	{
		g_autoptr(LrgPathTracer) tracer = lrg_path_tracer_new ();
		g_autoptr(GError)        error = NULL;
		LrgPathTracerSettings   *settings = lrg_path_tracer_get_settings (tracer);
		LrgWorld3DView           view;
		LrgHdrCanvas            *canvas;
		const gfloat            *pixels;
		gdouble                  sum[2] = { 0.0, 0.0 };
		gsize                    n = 0, k;

		lrg_world3d_view_init (&view, 32.0f, 32.0f);
		view.position[0] = view.target[0] = places[i][0];
		view.position[1] = 30.0f;
		view.target[1] = 0.0f;
		view.position[2] = view.target[2] = places[i][1];
		view.up[0] = view.up[1] = 0.0f;
		view.up[2] = -1.0f;
		view.orthographic = TRUE;
		view.ortho_height = 16.0f;
		lrg_path_tracer_settings_set_size (settings, 32, 32);
		g_object_set (settings, "samples", 4u, "denoise", FALSE, "threads", 2u, NULL);
		lrg_path_tracer_set_view (tracer, &view, NULL);
		lrg_path_tracer_set_sky_color (tracer, 1.0f, 1.0f, 1.0f);
		(void) lrg_path_tracer_add_world (tracer, world);
		g_assert_true (lrg_path_tracer_render (tracer, NULL, &error));
		g_assert_no_error (error);
		canvas = lrg_path_tracer_get_canvas (tracer, LRG_PATH_TRACER_OUTPUT_COLOR);
		pixels = lrg_hdr_canvas_get_data (canvas, &n);
		g_assert_cmpuint (n, ==, 32 * 32 * 4);
		/* two rows, a unit, in the middle, and as many far from it */
		for (k = 0; k < 32 * 2; k++)
		{
			const gfloat *middle = pixels + (15 * 32 + k) * 4, *beside = pixels + (2 * 32 + k) * 4;

			sum[0] += (gdouble) (middle[1] - middle[2]) / 64.0;
			sum[1] += (gdouble) (beside[1] - beside[2]) / 64.0;
		}
		g_test_message ("traced %.0f %.0f: green %.4f, beside %.4f", places[i][0], places[i][1], sum[0], sum[1]);
		if (i == 0)
			g_assert_cmpfloat (sum[0], <, 0.5 * sum[1]);
		else
			g_assert_cmpfloat (sum[0], >, 0.8 * sum[1]);
	}
	if (IsWindowReady ())
	{
		g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
		gdouble                       strips[3];

		for (i = 0; i < G_N_ELEMENTS (places); i++)
		{
			const gfloat                eye[3] = { places[i][0], 12.0f, places[i][1] + 0.05f };
			const gfloat                down[3] = { places[i][0], 0.0f, places[i][1] };
			g_autoptr(GrlRenderTexture) picture = NULL;
			Image                       image;

			picture = draw (renderer, world, eye, down, &image);
			strips[i] = strip_of (&image);
			UnloadImage (image);
			g_test_message ("drawn %.0f %.0f: strip %.1f", places[i][0], places[i][1], strips[i]);
		}
		g_assert_cmpfloat (strips[0], <, -12.0);
		g_assert_cmpfloat (fabs (strips[1]), <, 4.0);
		g_assert_cmpfloat (fabs (strips[2]), <, 4.0);
		lrg_world3d_renderer_release (renderer);
	}
}

/* A land of eight kilometres is there up to its edge. */
static void
test_large (Fixture       *f,
            gconstpointer  data)
{
	const gfloat                  eye[3] = { 3600.0f, 60.0f, 3400.0f }, down[3] = { 3640.0f, 2.0f, 3400.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL;
	Image                         image;
	gdouble                       ground[3];
	guint                         near_plants = 0;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	put_file (f->dir, "small.landscape.yaml",
	          "type: landscape\nseed: 3\ncells: 256\ncell-size: 32\nhills: 0\nrim: 0\nwoods: 0\nfield-size: 0\ngrass: 0\nplants:\n"
	          "  - {tree: oak.tree.yaml, points: \"3540 3400\"}\n");
	world = load (f, &land);
	renderer = lrg_world3d_renderer_new ();
	a = draw (renderer, world, eye, down, &image);
	mean_of (&image, 0, 0, 320, 180, ground);
	UnloadImage (image);
	lrg_landscape_component_get_drawn (land, &near_plants, NULL, NULL);
	g_test_message ("ground %.0f %.0f %.0f, %u plants", ground[0], ground[1], ground[2], near_plants);
	g_assert_cmpfloat (ground[1], >, ground[2] + 15.0);
	g_assert_cmpuint (near_plants, ==, 1);
	lrg_world3d_renderer_release (renderer);
}

/* The top of a giant is drawn when the ground is far below the picture. */
static void
test_tall (Fixture       *f,
           gconstpointer  data)
{
	const gfloat                  eye[3] = { -26.0f, 45.0f, 0.0f }, up[3] = { 10.0f, 75.0f, 0.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL;
	Image                         image;
	guint                         near_plants = 0;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	put_file (f->dir, "small.landscape.yaml",
	          "type: landscape\nseed: 3\ncells: 256\ncell-size: 2\nhills: 0\nrim: 0\nwoods: 0\nfield-size: 0\ngrass: 0\nplants:\n"
	          "  - {tree: oak.tree.yaml, scale-min: 8, scale-max: 8, points: \"-90 0\"}\n");
	world = load (f, &land);
	g_object_set (land, "detail-distance", 4.0, NULL);
	renderer = lrg_world3d_renderer_new ();
	a = draw (renderer, world, eye, up, &image);
	UnloadImage (image);
	lrg_landscape_component_get_drawn (land, &near_plants, NULL, NULL);
	g_assert_cmpuint (near_plants, ==, 1);
	lrg_world3d_renderer_release (renderer);
}

/* Wind, water and clouds go on where they are when time starts again. */
static void
test_time (Fixture       *f,
           gconstpointer  data)
{
	/* just before an hour, and before the end of the period */
	static const gfloat           whens[2] = { 3599.99f, 11372.555f };
	gfloat                        eye[3] = { 296.0f, 0.0f, 6.0f }, target[3] = { 311.0f, 0.0f, 0.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	gfloat                        now = 0.0f;
	guint                         i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	world = load (f, &land);
	g_assert_true (lrg_landscape_component_height_at (land, eye[0], eye[2], &eye[1]));
	g_assert_true (lrg_landscape_component_height_at (land, target[0], target[2], &target[1]));
	eye[1] += 5.0f;
	g_object_set (land, "wind", "10 0 4", "flutter", 1.0, "cloud-cover", 0.5, "cloud-shadow", 0.9, NULL);
	renderer = lrg_world3d_renderer_new ();
	for (i = 0; i < G_N_ELEMENTS (whens); i++)
	{
		g_autoptr(GrlRenderTexture) a = NULL, b = NULL, c = NULL;
		Image                       before, after, later;
		gdouble                     step, second;

		lrg_component_update (LRG_COMPONENT (land), whens[i] - now);
		a = draw (renderer, world, eye, target, &before);
		lrg_component_update (LRG_COMPONENT (land), 0.02f);
		b = draw (renderer, world, eye, target, &after);
		lrg_component_update (LRG_COMPONENT (land), 1.0f);
		c = draw (renderer, world, eye, target, &later);
		now = whens[i] + 1.02f;
		step = difference (&before, &after);
		second = difference (&before, &later);
		g_test_message ("%.0f s: a step changes %.2f, a second %.2f", whens[i], step, second);
		g_assert_cmpfloat (second, >, 0.5);
		g_assert_cmpfloat (step, <, 0.6 * second);
		UnloadImage (before);
		UnloadImage (after);
		UnloadImage (later);
	}
	lrg_world3d_renderer_release (renderer);
}

/* A tree leans to where the wind blows in the world, "x y z" as for people;
 * its leaves tremble without wind too. */
static void
test_wind (Fixture       *f,
           gconstpointer  data)
{
	static const gchar * const    winds[] = { "0 0 0", "40 0 0", "-40 0 0", "0 40 0", "0 0 40" };
	/* before the land's entity; x is to the right of the picture */
	const gfloat                  eye[3] = { 100.0f, 7.0f, 16.0f }, target[3] = { 100.0f, 7.0f, 0.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         bare = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL, c = NULL;
	g_autofree gchar             *text = g_strconcat (plain_land, "plants:\n  - {tree: oak.tree.yaml, points: \"0 0\"}\n", NULL);
	Image                         nothing, calm, shaken;
	gdouble                       middle[G_N_ELEMENTS (winds)], still;
	gfloat                        flutter;
	guint                         i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	put_file (f->dir, "small.landscape.yaml", plain_land);
	bare = load (f, &land);
	a = draw (renderer, bare, eye, target, &nothing);
	put_file (f->dir, "small.landscape.yaml", text);
	world = load (f, &land);
	g_object_get (land, "flutter", &flutter, NULL);
	g_assert_cmpfloat (flutter, ==, 0.5f);
	g_object_set (land, "flutter", 0.0, "detail-distance", 4.0, NULL);
	calm.data = NULL;
	for (i = 0; i < G_N_ELEMENTS (winds); i++)
	{
		g_autoptr(GrlRenderTexture) b = NULL;
		Image                       image;
		gdouble                     sum = 0.0, at = 0.0;
		gint                        k;

		g_object_set (land, "wind", winds[i], NULL);
		b = draw (renderer, world, eye, target, &image);
		/* the middle of what is not there without the tree */
		for (k = 0; k < 320 * 180; k++)
		{
			const gint d = ABS ((gint) ((guint8 *) image.data)[4 * k + 1] - ((guint8 *) nothing.data)[4 * k + 1]);

			sum += d;
			at += (gdouble) d * (k % 320);
		}
		g_assert_cmpfloat (sum, >, 0.0);
		middle[i] = at / sum;
		if (i == 0)
			calm = image;
		else
			UnloadImage (image);
	}
	g_test_message ("still %.2f, x %.2f %.2f, y %.2f, z %.2f", middle[0], middle[1], middle[2], middle[3], middle[4]);
	still = middle[0];
	g_assert_cmpfloat (middle[1], >, still + 1.0);
	g_assert_cmpfloat (middle[2], <, still - 1.0);
	g_assert_cmpfloat_with_epsilon (middle[3], still, 0.05);
	g_assert_cmpfloat (fabs (middle[4] - still), <, 0.5 * (middle[1] - still));
	g_object_set (land, "wind", "0 0 0", "flutter", 2.0, NULL);
	c = draw (renderer, world, eye, target, &shaken);
	g_test_message ("trembling changes %.2f", difference (&calm, &shaken));
	g_assert_cmpfloat (difference (&calm, &shaken), >, 0.1);
	UnloadImage (nothing);
	UnloadImage (calm);
	UnloadImage (shaken);
	lrg_world3d_renderer_release (renderer);
}

/* Clouds go with the land that they belong to. */
static void
test_clouds_go (Fixture       *f,
                gconstpointer  data)
{
	const gfloat                  eye[3] = { 78.0f, 4.0f, 6.5f }, target[3] = { 110.0f, 2.5f, -4.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	LrgLightSet                  *lights;
	guint                         i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	put_file (f->dir, "small.landscape.yaml", plain_land);
	put_file (f->dir, "other.landscape.yaml", "type: landscape\nseed: 4\ncells: 256\ncell-size: 4\nwoods: 0\nfield-size: 0\n");
	world = load (f, &land);
	g_object_ref (land);
	g_object_set (land, "cloud-cover", 0.5, NULL);
	renderer = lrg_world3d_renderer_new ();
	lights = lrg_world3d_renderer_get_light_set (renderer);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(GrlRenderTexture) picture = NULL;
		Image                       image;

		picture = draw (renderer, world, eye, target, &image);
		UnloadImage (image);
		g_assert_nonnull (lrg_light_set_get_ground_overlay (lights));
		if (i == 0)
			lrg_component_set_enabled (LRG_COMPONENT (land), FALSE);
		else if (i == 1)
		{
			/* those of another seed are others */
			g_autofree gchar *other = g_build_filename (f->dir, "other.landscape.yaml", NULL);

			g_object_set (land, "landscape-path", other, NULL);
		}
		else
			lrg_entity3d_remove_component (lrg_world3d_find_by_name (world, "Land"), LRG_COMPONENT (land));
		g_assert_null (lrg_light_set_get_ground_overlay (lights));
		lrg_component_set_enabled (LRG_COMPONENT (land), TRUE);
	}
	g_object_unref (land);
	lrg_world3d_renderer_release (renderer);
}

/* The shadows of the clouds go on from where they are when the wind changes a
 * little, also after ten minutes; they do not begin from somewhere else. */
static void
test_gust (Fixture       *f,
           gconstpointer  data)
{
	const gfloat                  up[3] = { 100.0f, 300.0f, 0.5f }, down[3] = { 100.0f, 0.0f, 0.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	GrlRenderTexture             *shot[3];
	Image                         image[3];
	gdouble                       gust, later;
	guint                         i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	world = load (f, &land);
	renderer = lrg_world3d_renderer_new ();
	g_object_set (land, "grass-density", 0.0, "cloud-cover", 0.5, "cloud-shadow", 0.9, "wind", "3.5 0 1.5", "flutter", 0.0, NULL);
	/* the clouds are there from the first picture on */
	g_object_unref (draw (renderer, world, up, down, &image[0]));
	UnloadImage (image[0]);
	for (i = 0; i < 600; i++)
		lrg_world3d_update (world, 1.0f);
	shot[0] = draw (renderer, world, up, down, &image[0]);
	g_object_set (land, "wind", "5.5 0 2.5", NULL);
	lrg_world3d_update (world, 0.02f);
	shot[1] = draw (renderer, world, up, down, &image[1]);
	for (i = 0; i < 60; i++)
		lrg_world3d_update (world, 1.0f);
	shot[2] = draw (renderer, world, up, down, &image[2]);
	gust = difference (&image[0], &image[1]);
	later = difference (&image[1], &image[2]);
	g_test_message ("a gust %.2f, a minute %.2f", gust, later);
	g_assert_cmpfloat (later, >, 2.0);
	g_assert_cmpfloat (gust, <, 0.25 * later);
	for (i = 0; i < 3; i++)
	{
		UnloadImage (image[i]);
		g_object_unref (shot[i]);
	}
	lrg_world3d_renderer_release (renderer);
}

/* The picture of a photo: ground, blades and trees are there. */
static void
test_trace (Fixture       *f,
            gconstpointer  data)
{
	LrgLandscapeComponent    *land = NULL;
	g_autoptr(LrgWorld3D)     world = load (f, &land);
	g_autoptr(LrgPathTracer)  tracer = lrg_path_tracer_new ();
	g_autoptr(LrgCamera3D)    camera = lrg_camera3d_new ();
	guint                     added;

	lrg_camera3d_set_position_xyz (camera, 78.0f, 4.0f, 6.5f);
	lrg_camera3d_set_target_xyz (camera, 110.0f, 2.5f, -4.0f);
	lrg_path_tracer_set_camera (tracer, camera, NULL);
	added = lrg_path_tracer_add_world (tracer, world);
	g_assert_cmpuint (added, >, 100);
}

/* A player who walks about and takes photos: the ground and grass made for
 * a place go when the camera has left it, those of the last two stay. */
static void
test_trace_memory (Fixture       *f,
                   gconstpointer  data)
{
#ifdef __GLIBC__
	LrgLandscapeComponent    *land = NULL;
	g_autoptr(LrgWorld3D)     world = load (f, &land);
	g_autoptr(LrgPathTracer)  tracer = lrg_path_tracer_new ();
	g_autoptr(LrgCamera3D)    camera = lrg_camera3d_new ();
	gsize                     used[6];
	guint                     i;

	lrg_path_tracer_set_keep_assets (tracer, TRUE);
	for (i = 0; i < G_N_ELEMENTS (used); i++)
	{
		lrg_camera3d_set_position_xyz (camera, 78.0f - 16.0f * (gfloat)i, 4.0f, 6.5f);
		lrg_camera3d_set_target_xyz (camera, 110.0f, 2.5f, -4.0f);
		lrg_path_tracer_clear (tracer);
		lrg_path_tracer_set_camera (tracer, camera, NULL);
		g_assert_cmpuint (lrg_path_tracer_add_world (tracer, world), >, 100);
		used[i] = mallinfo2 ().uordblks + mallinfo2 ().hblkhd;
		g_test_message ("place %u: %u MiB", i, (guint)(used[i] >> 20));
	}
	/* a third place costs nothing that counts; under a sanitizer all is 0 */
	g_assert_cmpuint (used[5], <=, used[1] + used[1] / 3u);
#else
	g_test_skip ("no mallinfo2()");
#endif
}

/* A mirror shows the land behind the eye as it looks from the other side. */
static void
test_mirror (Fixture       *f,
             gconstpointer  data)
{
	const gfloat                  eye[3] = { 100.0f, 8.0f, 0.0f }, wall[3] = { 90.0f, 8.0f, 0.0f };
	const gfloat                  through[3] = { 79.8f, 8.0f, 0.0f }, away[3] = { 100.0f, 8.0f, 0.0f };
	const gfloat                  size[3] = { 0.2f, 60.0f, 90.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgRenderQuality)   quality = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL, b = NULL, c = NULL;
	g_autoptr(LrgEntity3D)        mirror = lrg_entity3d_new_with_name ("Mirror");
	g_autoptr(LrgMaterial)        chrome = lrg_material_new ();
	g_autoptr(LrgMeshRendererComponent) mesh = NULL;
	Image                         real, seen, off;
	gdouble                       x[3], y[3], z[3];
	guint                         i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	world = load (f, &land);
	g_object_set (land, "grass-density", 0.0, "cloud-cover", 0.0, NULL);
	renderer = lrg_world3d_renderer_new ();
	quality = lrg_render_quality_new_from_data ("{level: photoreal, bloom: 0, auto_exposure: false, exposure_compensation: 0, "
	                                            "tone_map: none, motion_blur: false}", -1, NULL);
	lrg_world3d_renderer_set_quality (renderer, quality);
	a = draw (renderer, world, through, away, &real);
	lrg_material_set_metallic (chrome, 1.0f);
	lrg_material_set_roughness (chrome, 0.02f);
	mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (chrome));
	lrg_entity3d_add_component (mirror, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position (mirror, wall);
	lrg_entity3d_set_scale (mirror, size);
	lrg_world3d_add_entity (world, mirror);
	/* its trees and tiles come from other threads */
	for (i = 0; i < 6; i++)
	{
		b = draw (renderer, world, eye, wall, &seen);
		if (i == 5)
			break;
		g_clear_object (&b);
		UnloadImage (seen);
		g_usleep (100000);
	}
	g_object_set (quality, "ray-tracing", FALSE, NULL);
	c = draw (renderer, world, eye, wall, &off);
	/* the ground in front of the eye */
	mean_of (&real, 60, 130, 260, 175, x);
	mean_of (&seen, 60, 130, 260, 175, y);
	mean_of (&off, 60, 130, 260, 175, z);
	g_test_message ("land %.0f %.0f %.0f, in the mirror %.0f %.0f %.0f, without rays %.0f %.0f %.0f",
	                x[0], x[1], x[2], y[0], y[1], y[2], z[0], z[1], z[2]);
	/* a metal in a world without an environment has some flat light of its own */
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat (fabs (x[i] - y[i]), <, 45.0);
	/* green ground, not the blue of what is around */
	g_assert_cmpfloat (x[1] - x[2], >, 15.0);
	g_assert_cmpfloat (y[1] - y[2], >, z[1] - z[2] + 15.0);
	UnloadImage (real);
	UnloadImage (seen);
	UnloadImage (off);
	lrg_world3d_renderer_release (renderer);
}

/* Among more plants than rays can meet the nearest are in a mirror: trees right
 * behind the eye, and not a field of stones further away. */
static void
test_mirror_nearest (Fixture       *f,
                     gconstpointer  data)
{
	const gfloat                  eye[3] = { 100.0f, 6.0f, 0.0f }, wall[3] = { 90.0f, 6.0f, 0.0f };
	const gfloat                  size[3] = { 0.2f, 60.0f, 90.0f };
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgRenderQuality)   quality = NULL;
	gdouble                       upper[2][3];
	guint                         with, i;

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	put_file (f->dir, "stone.shape.yaml", "version: 1\nshape: {type: sphere, radius: 0.2}\n");
	put_file (f->dir, "stone.mesh.yaml", "shape: stone.shape.yaml\ncell-size: 0.1\n");
	renderer = lrg_world3d_renderer_new ();
	quality = lrg_render_quality_new_from_data ("{level: photoreal, bloom: 0, auto_exposure: false, exposure_compensation: 0, "
	                                            "tone_map: none, motion_blur: false}", -1, NULL);
	lrg_world3d_renderer_set_quality (renderer, quality);
	for (with = 0; with < 2; with++)
	{
		LrgLandscapeComponent              *land = NULL;
		g_autoptr(LrgWorld3D)               world = NULL;
		g_autoptr(GString)                  text = g_string_new (plain_land);
		g_autoptr(LrgEntity3D)              mirror = lrg_entity3d_new_with_name ("Mirror");
		g_autoptr(LrgMaterial)              chrome = lrg_material_new ();
		g_autoptr(LrgMeshRendererComponent) mesh = NULL;
		Image                               image;

		g_string_append (text, "plants:\n  - {mesh: stone.mesh.yaml, points: \"");
		for (i = 0; i < 900; i++)
			g_string_append_printf (text, "%s%g %g", i > 0 ? ", " : "", -26.0 - (i % 30), -25.0 + (i / 30));
		g_string_append (text, "\"}\n");
		if (with)
			g_string_append (text, "  - {tree: oak.tree.yaml, points: \"14 -12, 14 -8, 14 -4, 14 0, 14 4, 14 8, 14 12\"}\n");
		put_file (f->dir, "small.landscape.yaml", text->str);
		world = load (f, &land);
		lrg_material_set_metallic (chrome, 1.0f);
		lrg_material_set_roughness (chrome, 0.02f);
		mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (chrome));
		lrg_entity3d_add_component (mirror, LRG_COMPONENT (mesh));
		lrg_entity3d_set_position (mirror, wall);
		lrg_entity3d_set_scale (mirror, size);
		lrg_world3d_add_entity (world, mirror);
		/* what rays meet comes from other threads */
		for (i = 0; i < 6; i++)
		{
			g_autoptr(GrlRenderTexture) picture = draw (renderer, world, eye, wall, &image);

			if (i == 5)
				mean_of (&image, 60, 50, 260, 85, upper[with]);
			UnloadImage (image);
			g_usleep (100000);
		}
	}
	g_test_message ("above the horizon %.0f %.0f %.0f, with trees %.0f %.0f %.0f", upper[0][0], upper[0][1], upper[0][2],
	                upper[1][0], upper[1][1], upper[1][2]);
	g_assert_cmpfloat (fabs (upper[0][2] - upper[1][2]), >, 10.0);
	lrg_world3d_renderer_release (renderer);
}

/* A land put together by a program, and a tree in its file. */
static void
test_made (Fixture       *f,
           gconstpointer  data)
{
	g_autofree gchar             *path = g_build_filename (f->dir, "made.landscape.yaml", NULL);
	g_autofree gchar             *oak = g_build_filename (f->dir, "oak.tree.yaml", NULL);
	g_autofree gchar             *copy = g_build_filename (f->dir, "copy.tree.yaml", NULL);
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLandscape)       land = lrg_landscape_new (), back = NULL;
	g_autoptr(LrgLandscapeGround) ground = (LrgLandscapeGround *) g_object_new (LRG_TYPE_LANDSCAPE_GROUND, "size", 2.5f, NULL);
	g_autoptr(LrgLandscapeLine)   road = (LrgLandscapeLine *) g_object_new (LRG_TYPE_LANDSCAPE_LINE, "points", "-50 0, 50 0", NULL);
	g_autoptr(LrgLandscapePlant)  plant = (LrgLandscapePlant *) g_object_new (LRG_TYPE_LANDSCAPE_PLANT, "tree", "oak.tree.yaml", NULL);
	g_autoptr(LrgTree)            tree = lrg_tree_new_from_file (oak, &error), again = NULL;
	g_autoptr(LrgLandscapeComponent) component = NULL;
	gfloat                        size = 0.0f;
	g_autofree gchar             *points = NULL, *name = NULL;

	g_assert_no_error (error);
	g_assert_true (lrg_tree_save_to_file (tree, copy, &error));
	again = lrg_tree_new_from_file (copy, &error);
	g_assert_no_error (error);
	{
		g_autoptr(LrgMeshData) a = lrg_tree_build (tree, 0, 2), b = lrg_tree_build (again, 0, 2);

		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (a), ==, lrg_mesh_data_get_n_triangles (b));
	}
	lrg_landscape_add_ground (land, ground);
	lrg_landscape_add_line (land, road);
	lrg_landscape_add_plant (land, plant);
	g_assert_true (lrg_landscape_save_to_file (land, path, &error));
	g_assert_no_error (error);
	back = lrg_landscape_new_from_file (path, &error);
	g_assert_no_error (error);
	{
		g_autoptr(GListModel) grounds = NULL, lines = NULL, plants = NULL;
		g_autoptr(GObject)    one = NULL, two = NULL, three = NULL;

		g_object_get (back, "grounds", &grounds, "lines", &lines, "plants", &plants, NULL);
		g_assert_cmpuint (g_list_model_get_n_items (grounds), ==, 1);
		g_assert_cmpuint (g_list_model_get_n_items (lines), ==, 1);
		g_assert_cmpuint (g_list_model_get_n_items (plants), ==, 1);
		one = (GObject *) g_list_model_get_item (grounds, 0);
		two = (GObject *) g_list_model_get_item (lines, 0);
		three = (GObject *) g_list_model_get_item (plants, 0);
		g_object_get (one, "size", &size, NULL);
		g_object_get (two, "points", &points, NULL);
		g_object_get (three, "tree", &name, NULL);
	}
	g_assert_cmpfloat (size, ==, 2.5f);
	g_assert_cmpstr (points, ==, "-50 0, 50 0");
	g_assert_cmpstr (name, ==, "oak.tree.yaml");
	component = lrg_landscape_component_new (path);
	g_assert_true (LRG_IS_LANDSCAPE_COMPONENT (component));
}

static gboolean
count_progress (gfloat       fraction,
                const gchar *what,
                gpointer     user_data)
{
	gfloat *last = (gfloat *) user_data;

	g_assert_cmpfloat (fraction, >=, *last);
	g_assert_cmpfloat (fraction, <=, 1.0f);
	*last = fraction;
	return TRUE;
}

/* Gives up at the call whose number is in @user_data. */
static gboolean
stop_progress (gfloat       fraction,
               const gchar *what,
               gpointer     user_data)
{
	gint *left = (gint *) user_data;

	g_assert_cmpint (*left, >, 0);
	return --*left > 0;
}

/* It tells how far it is, and that it is done. */
static void
test_progress (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgLevel)   level = NULL;
	gfloat                last = 0.0f;

	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	level = lrg_level_load_world3d_with_progress (f->level, world, count_progress, &last, &error);
	g_assert_no_error (error);
	g_assert_nonnull (level);
	g_assert_cmpfloat (last, ==, 1.0f);
}

/* Giving up leaves the world alone and is not asked about again; the same
 * world then takes the level. */
static void
test_progress_cancel (Fixture       *f,
                      gconstpointer  data)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgLevel)   level = NULL;
	gint                  left = 1;

	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	level = lrg_level_load_world3d_with_progress (f->level, world, stop_progress, &left, &error);
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_assert_null (level);
	g_assert_cmpint (left, ==, 0);
	g_assert_cmpuint (lrg_entity3d_get_n_children (lrg_world3d_get_root (world)), ==, 0);

	g_clear_error (&error);
	level = lrg_level_load_world3d_with_progress (f->level, world, NULL, NULL, &error);
	g_assert_no_error (error);
	g_assert_nonnull (level);
	g_assert_cmpuint (lrg_entity3d_get_n_children (lrg_world3d_get_root (world)), >, 0);
}

/* The steepest piece of a road over hills, 10 units at a time. */
static gdouble
steepest (gdouble most)
{
	g_autofree gchar        *line = g_strdup_printf ("lines:\n  - {kind: road, width: 6, ditch: 0, blend: 40, max-slope: %g, points: \"-450 0, 0 0, 450 0\"}\n", most);
	g_autofree gchar        *text = g_strconcat ("type: landscape\nseed: 5\ncells: 512\ncell-size: 2\nhills: 90\nhill-size: 300\nrim: 0\n"
	                                             "calm: 40\ncalm-border: 60\nfield-size: 0\nwoods: 0\n", line, NULL);
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgLandscape)  land = lrg_landscape_new_from_data (text, -1, &error);
	g_autofree gfloat       *heights = NULL;
	gfloat                   spacing = 0.0f;
	guint                    n = 0, x;
	gdouble                  found = 0.0;

	g_assert_no_error (error);
	heights = lrg_landscape_make_heights (land, &n, &spacing);
	g_assert_cmpfloat (spacing, ==, 2.0f);
	/* the flat middle stays flat */
	g_assert_cmpfloat (fabsf (heights[(gsize) (n / 2) * n + n / 2]), <, 0.03f);
	for (x = n / 2 - 210; x + 5 < n / 2 + 210; x++)
		found = MAX (found, fabs (heights[(gsize) (n / 2) * n + x + 5] - heights[(gsize) (n / 2) * n + x]) / 10.0);
	return found;
}

/* A road with max-slope cuts and fills. */
static void
test_max_slope (void)
{
	const gdouble as_it_is = steepest (0.0), eased = steepest (0.06);

	g_test_message ("%.3f as the ground is, %.3f with 0.06", as_it_is, eased);
	g_assert_cmpfloat (as_it_is, >, 0.1);
	g_assert_cmpfloat (eased, <, 0.063);
	g_assert_cmpfloat (eased, >, 0.05);
}

/* the height that a body would meet there */
static gfloat
hit_down (LrgWorld3D *world,
          gfloat      x,
          gfloat      z)
{
	const gfloat from[3] = { x, 90.0f, z }, down[3] = { 0.0f, -1.0f, 0.0f };
	LrgRayHit    hit;

	if (!lrg_dynamics_world_raycast (lrg_world3d_get_physics (world), from, down, 300.0f, 0xffffffffu, G_MAXUINT, &hit))
		return NAN;
	return hit.point[1];
}

/* Bodies meet what is seen: in the middle and far out, and on the seam between both. */
static void
test_solid (Fixture       *f,
            gconstpointer  data)
{
	LrgLandscapeComponent *land = NULL;
	g_autoptr(LrgWorld3D)  world = load (f, &land);
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (land));
	const gfloat           moved[3] = { 90.0f, 5.0f, 3.0f };
	gfloat                 high;
	gdouble                started;
	guint                  i;

	lrg_world3d_ensure_physics (world);
	lrg_world3d_step (world, 1.0f / 60.0f);
	/* not asked for: only a picture */
	g_assert_true (isnan (hit_down (world, 130.0f, -25.0f)));
	g_object_set (land, "solid", TRUE, NULL);
	started = g_get_monotonic_time () / 1e3;
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_test_message ("its bodies took %.0f ms", g_get_monotonic_time () / 1e3 - started);
	for (i = 0; i < 4000; i++)
	{
		const gfloat x = 100.0f - 480.0f + 0.2401f * i, z = 60.0f * sinf (0.01f * i);

		g_assert_true (lrg_landscape_component_height_at (land, x, z, &high));
		/* out there two flat triangles stand for a cell of 4 m */
		g_assert_cmpfloat_with_epsilon (hit_down (world, x, z), high, fabsf (x - 100.0f) < 126.0f ? 0.03f : 0.5f);
	}
	/* it goes where its entity goes */
	lrg_entity3d_set_position (entity, moved);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_true (lrg_landscape_component_height_at (land, 95.0f, 20.0f, &high));
	g_assert_cmpfloat_with_epsilon (hit_down (world, 95.0f, 20.0f), high, 0.03f);
	/* off, and out of the world */
	lrg_component_set_enabled (LRG_COMPONENT (land), FALSE);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_true (isnan (hit_down (world, 95.0f, 20.0f)));
	lrg_component_set_enabled (LRG_COMPONENT (land), TRUE);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_false (isnan (hit_down (world, 95.0f, 20.0f)));
	g_assert_true (lrg_entity3d_remove_component (entity, LRG_COMPONENT (land)));
	g_assert_true (isnan (hit_down (world, 95.0f, 20.0f)));
}

/* A field of soil in the middle of @world, which holds a solid landscape. */
static LrgGroundComponent *
add_ground (LrgWorld3D *world,
            gfloat      x,
            gfloat      z)
{
	g_autoptr(LrgEntity3D)        place = lrg_entity3d_new_with_name ("Bed");
	g_autoptr(LrgGroundComponent) field = lrg_ground_component_new (16.0f, 8.0f);
	const gfloat                  at[3] = { x, 0.0f, z };

	lrg_entity3d_set_position (place, at);
	g_object_set (field, "terrain", "Land", "soil", LRG_GROUND_SOIL_GRAVEL, "depth", 0.6f, NULL);
	lrg_entity3d_add_component (place, LRG_COMPONENT (field));
	lrg_world3d_add_entity (world, place);
	return field;
}

/* Ground that gives lies in it as in a terrain: no seam, and a hole is a hole. */
static void
test_ground (Fixture       *f,
             gconstpointer  data)
{
	const gfloat places[2][2] = { { 130.0f, -25.0f }, { 420.0f, 90.0f } };   /* in the middle, and far out */
	guint        k, i;

	for (k = 0; k < 2; k++)
	{
		LrgLandscapeComponent *land = NULL;
		g_autoptr(LrgWorld3D)  world = load (f, &land);
		LrgGroundComponent    *field;
		LrgGround             *ground;
		gfloat                 high = 0.0f;

		lrg_world3d_ensure_physics (world);
		g_object_set (land, "solid", TRUE, NULL);
		field = add_ground (world, places[k][0], places[k][1]);
		lrg_world3d_step (world, 1.0f / 60.0f);
		lrg_world3d_step (world, 1.0f / 60.0f);
		ground = lrg_ground_component_get_ground (field);
		g_assert_nonnull (ground);
		/* nothing falls through anywhere */
		for (i = 0; i < 400; i++)
		{
			const gfloat x = places[k][0] - 15.0f + 0.0751f * i, z = places[k][1] + 7.0f * sinf (0.05f * i);

			g_assert_true (lrg_landscape_component_height_at (land, x, z, &high));
			g_assert_cmpfloat_with_epsilon (hit_down (world, x, z), high, k == 0 ? 0.06f : 0.5f);
		}
		high = hit_down (world, places[k][0], places[k][1]);
		(void) lrg_ground_dig (ground, places[k][0], places[k][1], 0.8, high - 0.3, NULL);
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_assert_cmpfloat (hit_down (world, places[k][0], places[k][1]), <, high - 0.25f);
		/* it goes, and the land is whole */
		lrg_component_set_enabled (LRG_COMPONENT (field), FALSE);
		lrg_world3d_step (world, 1.0f / 60.0f);
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_assert_true (lrg_landscape_component_height_at (land, places[k][0], places[k][1], &high));
		g_assert_cmpfloat_with_epsilon (hit_down (world, places[k][0], places[k][1]), high, k == 0 ? 0.02f : 0.5f);
	}
	/* beyond its edge there is nothing to lie in */
	{
		LrgLandscapeComponent *land = NULL;
		g_autoptr(LrgWorld3D)  world = load (f, &land);

		lrg_world3d_ensure_physics (world);
		(void) add_ground (world, 610.0f, 0.0f);
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*does not reach so far*");
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_test_assert_expected_messages ();
	}
}

/* Where that ground is drawn the land is not, nor its grass; without it the picture is as before. */
static void
test_ground_drawn (Fixture       *f,
                   gconstpointer  data)
{
	const gfloat                  above[3] = { 130.0f, 40.0f, -24.5f }, down[3] = { 130.0f, 0.0f, -25.0f };
	LrgLandscapeComponent        *land = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   a = NULL, b = NULL, c = NULL, e = NULL;
	LrgGroundComponent           *field;
	Image                         earlier, before, with, after;
	gdouble                       grass[3], soil[3], beside[3];

	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	world = load (f, &land);
	lrg_world3d_ensure_physics (world);
	renderer = lrg_world3d_renderer_new ();
	e = draw (renderer, world, above, down, &earlier);
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	a = draw (renderer, world, above, down, &before);
	field = add_ground (world, 130.0f, -25.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	b = draw (renderer, world, above, down, &with);
	mean_of (&before, 150, 80, 170, 100, grass);
	mean_of (&with, 150, 80, 170, 100, soil);
	mean_of (&with, 150, 5, 170, 20, beside);
	g_test_message ("grass %.0f %.0f %.0f, soil %.0f %.0f %.0f, beside %.0f %.0f %.0f", grass[0], grass[1], grass[2],
	                soil[0], soil[1], soil[2], beside[0], beside[1], beside[2]);
	g_assert_cmpfloat (grass[1] - soil[1], !=, 0.0);
	/* gravel is grey, grass is not */
	g_assert_cmpfloat (fabs (soil[1] - soil[2]) / soil[1], <, 0.5 * (grass[1] - grass[2]) / grass[1]);
	g_assert_cmpfloat ((beside[1] - beside[2]) / beside[1], >, 0.6 * (grass[1] - grass[2]) / grass[1]);
	g_assert_true (lrg_entity3d_remove_component (lrg_component_get_entity (LRG_COMPONENT (field)), LRG_COMPONENT (field)));
	lrg_world3d_step (world, 1.0f / 60.0f);
	c = draw (renderer, world, above, down, &after);
	/* the grass goes on moving meanwhile, as it does without */
	g_test_message ("%.3f with it, %.3f after it, %.3f by itself", difference (&before, &with), difference (&before, &after), difference (&earlier, &before));
	g_assert_cmpfloat (difference (&before, &after), <, 1.5 * difference (&earlier, &before) + 0.02);
	UnloadImage (earlier);
	UnloadImage (before);
	UnloadImage (with);
	UnloadImage (after);
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *own = g_dir_make_tmp ("test-landscape-cache-XXXXXX", NULL);
	gint              result;

	/* never the user's */
	g_setenv ("LRG_ASSET_CACHE", own, TRUE);
	g_test_init (&argc, &argv, NULL);
	SetTraceLogLevel (LOG_WARNING);
	/* never on a live session: xrun.sh unsets WAYLAND_DISPLAY */
	if (g_getenv ("DISPLAY") != NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (320, 180, "test-landscape");
	}
	g_test_add_func ("/landscape/tree/details", test_tree_details);
	g_test_add_func ("/landscape/tree/settings", test_tree_settings);
	g_test_add_func ("/landscape/tree/full", test_tree_full);
	g_test_add_func ("/landscape/tree/picture", test_tree_picture);
	g_test_add_func ("/landscape/heights", test_heights);
	g_test_add_func ("/landscape/mistakes", test_mistakes);
	g_test_add_func ("/landscape/max-slope", test_max_slope);
	g_test_add ("/landscape/save", Fixture, NULL, set_up, test_save, tear_down);
	g_test_add ("/landscape/component", Fixture, NULL, set_up, test_component, tear_down);
	g_test_add ("/landscape/nowhere", Fixture, NULL, set_up, test_nowhere, tear_down);
	g_test_add ("/landscape/middle-heights", Fixture, NULL, set_up, test_middle_heights, tear_down);
#ifdef G_OS_UNIX
	g_test_add ("/landscape/file-changes", Fixture, NULL, set_up, test_file_changes, tear_down);
#endif
	g_test_add ("/landscape/quality", Fixture, NULL, set_up, test_quality, tear_down);
	g_test_add ("/landscape/road-end", Fixture, NULL, set_up, test_road_end, tear_down);
	g_test_add ("/landscape/gpu/large", Fixture, NULL, set_up, test_large, tear_down);
	g_test_add ("/landscape/gpu/tall", Fixture, NULL, set_up, test_tall, tear_down);
	g_test_add ("/landscape/gpu/time", Fixture, NULL, set_up, test_time, tear_down);
	g_test_add ("/landscape/gpu/wind", Fixture, NULL, set_up, test_wind, tear_down);
	g_test_add ("/landscape/gpu/clouds-go", Fixture, NULL, set_up, test_clouds_go, tear_down);
	g_test_add ("/landscape/gpu/many", Fixture, NULL, set_up, test_many, tear_down);
	g_test_add ("/landscape/gpu/morph", Fixture, NULL, set_up, test_morph, tear_down);
	g_test_add ("/landscape/gpu/light", Fixture, NULL, set_up, test_light, tear_down);
	g_test_add ("/landscape/gpu/mirror", Fixture, NULL, set_up, test_mirror, tear_down);
	g_test_add ("/landscape/gpu/mirror-nearest", Fixture, NULL, set_up, test_mirror_nearest, tear_down);
	g_test_add ("/landscape/gpu/draw", Fixture, NULL, set_up, test_draw, tear_down);
	g_test_add ("/landscape/gpu/gust", Fixture, NULL, set_up, test_gust, tear_down);
	g_test_add ("/landscape/solid", Fixture, NULL, set_up, test_solid, tear_down);
	g_test_add ("/landscape/ground", Fixture, NULL, set_up, test_ground, tear_down);
	g_test_add ("/landscape/gpu/ground", Fixture, NULL, set_up, test_ground_drawn, tear_down);
	g_test_add ("/landscape/trace", Fixture, NULL, set_up, test_trace, tear_down);
	g_test_add ("/landscape/trace-memory", Fixture, NULL, set_up, test_trace_memory, tear_down);
	g_test_add ("/landscape/made", Fixture, NULL, set_up, test_made, tear_down);
	g_test_add ("/landscape/progress", Fixture, NULL, set_up, test_progress, tear_down);
	g_test_add ("/landscape/progress/cancel", Fixture, NULL, set_up, test_progress_cancel, tear_down);
	result = g_test_run ();
	lrg_asset_cache_trim (lrg_asset_cache_get_default (), 0);
	return result;
}
