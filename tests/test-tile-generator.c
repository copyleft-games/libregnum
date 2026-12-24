/* test-tile-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTileGenerator: terrains painted with the generated sets must have
 * unbroken edges across tile borders; tilesets and rule tiles; seamless
 * textures.  No display needed.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define TILE 16
#define MAP  12

static const GrlColor EARTH = { 120, 80, 50, 255 };
static const GrlColor GRASS = { 80, 170, 60, 255 };
static const GrlColor WATER = { 40, 90, 190, 255 };
static const GrlColor LINE  = { 20, 15, 30, 255 };

static LrgTileGenerator *
make_generator (void)
{
	LrgTileGenerator *g = lrg_tile_generator_new (TILE, TILE);
	g_autoptr(GrlImage) fill = grl_image_new_color (TILE, TILE, &EARTH);
	g_autoptr(GrlImage) back = grl_image_new_color (8, 8, &WATER);
	g_autoptr(GrlImage) rim = grl_image_new_color (4, 4, &GRASS);

	g_assert_true (lrg_tile_generator_set_materials (g, fill, back));
	g_assert_true (lrg_tile_generator_set_rim (g, rim, 3, 1, 0, 1));
	lrg_tile_generator_set_outline (g, &LINE, 1);
	lrg_tile_generator_set_shape (g, 3.0f, 3.0f, 1.5f, 42);
	return g;
}

/* a random island map painted with the set's own rule tile */
static GrlImage *
paint_map (LrgTileset *tileset, GrlImage *sheet, guint seed, gboolean *cells)
{
	GRand *rand = g_rand_new_with_seed (seed);
	guint tiles[MAP * MAP];
	LrgRuleTile *rule = lrg_tileset_get_rule_tile (tileset, 0);
	guint8 *out = g_malloc0 (MAP * TILE * MAP * TILE * 4);
	const guint8 *px = grl_image_get_pixels (sheet, NULL);
	gint sheet_w = grl_image_get_width (sheet);
	GrlImage *image;
	gint i;

	g_assert_nonnull (rule);
	for (i = 0; i < MAP * MAP; i++)
	{
		gboolean border = i % MAP == 0 || i / MAP == 0 || i % MAP == MAP - 1 || i / MAP == MAP - 1;

		cells[i] = !border && g_rand_int_range (rand, 0, 100) < 62;
		tiles[i] = cells[i] ? 1 : 0;
	}
	g_rand_free (rand);
	lrg_tileset_apply_rule_tiles (tileset, tiles, MAP * MAP, MAP, LRG_TILE_NEIGHBOR_LAYOUT_SQUARE,
	                              0, 0, G_MAXUINT, G_MAXUINT);
	for (i = 0; i < MAP * MAP; i++)
	{
		gint y;

		for (y = 0; y < TILE; y++)
		{
			guint8 *to = out + ((i / MAP * TILE + y) * MAP * TILE + i % MAP * TILE) * 4;
			guint id = lrg_tile_get_id (tiles[i]);
			gint x;

			if (id == 0)
			{
				for (x = 0; x < TILE; x++)
					memcpy (to + x * 4, &WATER, 4);
				continue;
			}
			id--;
			memcpy (to, px + (((gint) id / (sheet_w / TILE) * TILE + y) * sheet_w
			                  + (gint) id % (sheet_w / TILE) * TILE) * 4, TILE * 4);
		}
	}
	image = grl_image_new_from_pixels (MAP * TILE, MAP * TILE,
	                                   GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, out);
	g_free (out);
	return image;
}

static gboolean
is_color (const guint8 *p, const GrlColor *c)
{
	return memcmp (p, c, 4) == 0;
}

static void
test_blob_edges_match (void)
{
	g_autoptr(LrgTileGenerator) g = make_generator ();
	guint seed;

	for (seed = 1; seed <= 12; seed++)
	{
		g_autoptr(GrlImage) sheet = NULL;
		g_autoptr(LrgTileset) tileset = NULL;
		g_autoptr(GrlImage) map = NULL;
		gboolean cells[MAP * MAP];
		const guint8 *px;
		gint n = MAP * TILE;
		gint x;
		gint y;

		lrg_tile_generator_set_shape (g, 3.0f, (gfloat) (seed % 5), 1.5f, seed);
		tileset = lrg_tile_generator_build_tileset (g, LRG_TILE_SET_LAYOUT_BLOB47, "island", 0, &sheet);
		g_assert_nonnull (tileset);
		map = paint_map (tileset, sheet, seed, cells);
		px = grl_image_get_pixels (map, NULL);
		/* The outline closes the terrain everywhere, tile borders included:
		 * water never touches earth or grass. */
		for (y = 1; y < n - 1; y++)
			for (x = 1; x < n - 1; x++)
			{
				const guint8 *p = px + (y * n + x) * 4;
				static const gint dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				guint k;

				if (!is_color (p, &WATER))
					continue;
				for (k = 0; k < 4; k++)
				{
					const guint8 *q = px + ((y + dirs[k][1]) * n + x + dirs[k][0]) * 4;

					if (is_color (q, &EARTH) || is_color (q, &GRASS))
						g_error ("seed %u: the outline is broken at %d, %d", seed, x, y);
				}
			}
		/* and the middle of every cell is what the map says */
		for (y = 0; y < MAP * MAP; y++)
		{
			const guint8 *p = px + ((y / MAP * TILE + TILE / 2) * n + y % MAP * TILE + TILE / 2) * 4;

			g_assert_cmpint (is_color (p, &WATER), ==, !cells[y]);
		}
	}
}

static void
test_tileset (void)
{
	g_autoptr(LrgTileGenerator) g = make_generator ();
	g_autoptr(GrlImage) sheet = NULL;
	g_autoptr(GrlImage) edges = NULL;
	g_autoptr(GrlImage) full = NULL;
	g_autoptr(LrgTileset) tileset = NULL;
	g_autoptr(LrgTileset) sixteen = NULL;
	const guint8 *px;
	guint grass = 0;
	guint i;

	tileset = lrg_tile_generator_build_tileset (g, LRG_TILE_SET_LAYOUT_BLOB47, "island", 0, &sheet);
	g_assert_cmpint (grl_image_get_width (sheet), ==, 8 * TILE);
	g_assert_cmpint (grl_image_get_height (sheet), ==, 6 * TILE);
	g_assert_cmpuint (lrg_tileset_get_tile_count (tileset), ==, 47);
	g_assert_cmpuint (lrg_tileset_get_columns (tileset), ==, 8);
	g_assert_cmpstr (lrg_tileset_get_name (tileset), ==, "island");
	g_assert_cmpuint (lrg_tileset_get_n_rule_tiles (tileset), ==, 1);
	sixteen = lrg_tile_generator_build_tileset (g, LRG_TILE_SET_LAYOUT_EDGES16, "path", 4, &edges);
	g_assert_cmpuint (lrg_tileset_get_tile_count (sixteen), ==, 16);
	g_assert_cmpint (grl_image_get_width (edges), ==, 4 * TILE);
	/* the surrounded tile is all fill */
	full = lrg_tile_generator_render_tile (g, LRG_TILE_NEIGHBOR_ALL);
	px = grl_image_get_pixels (full, NULL);
	for (i = 0; i < TILE * TILE; i++)
		g_assert_true (is_color (px + i * 4, &EARTH));
	/* grass on an upper edge, none on a lower one */
	g_clear_object (&full);
	full = lrg_tile_generator_render_tile (g, LRG_TILE_NEIGHBOR_ALL & ~LRG_TILE_NEIGHBOR_N);
	px = grl_image_get_pixels (full, NULL);
	for (i = 0; i < TILE * TILE; i++)
		grass += is_color (px + i * 4, &GRASS);
	g_assert_cmpuint (grass, >=, TILE * 2);
	g_clear_object (&full);
	full = lrg_tile_generator_render_tile (g, LRG_TILE_NEIGHBOR_ALL & ~LRG_TILE_NEIGHBOR_S);
	px = grl_image_get_pixels (full, NULL);
	for (i = 0; i < TILE * TILE; i++)
		g_assert_false (is_color (px + i * 4, &GRASS));
}

/* pieces with a one pixel frame, so the result can be worked out */
static GrlImage *
piece (gboolean top, gboolean side, gboolean corners)
{
	g_autofree guint8 *px = g_malloc (8 * 8 * 4);
	gint i;

	for (i = 0; i < 64; i++)
	{
		gint x = i % 8;
		gint y = i / 8;
		gboolean line = (top && (y == 0 || y == 7)) || (side && (x == 0 || x == 7))
		                || (corners && (x == 0 || x == 7) && (y == 0 || y == 7));

		memcpy (px + i * 4, line ? &LINE : &EARTH, 4);
	}
	return grl_image_new_from_pixels (8, 8, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
}

static void
test_pieces (void)
{
	g_autoptr(LrgTileGenerator) g = lrg_tile_generator_new (8, 8);
	g_autoptr(GrlImage) isolated = piece (TRUE, TRUE, FALSE);
	g_autoptr(GrlImage) vertical = piece (FALSE, TRUE, FALSE);
	g_autoptr(GrlImage) horizontal = piece (TRUE, FALSE, FALSE);
	g_autoptr(GrlImage) crossing = piece (FALSE, FALSE, TRUE);
	g_autoptr(GrlImage) full = piece (FALSE, FALSE, FALSE);
	g_autoptr(GrlImage) wrong = grl_image_new_color (7, 8, &EARTH);
	guint rank;

	g_assert_null (lrg_tile_generator_render_sheet (g, LRG_TILE_SET_LAYOUT_BLOB47, 0));
	g_assert_false (lrg_tile_generator_set_pieces (g, isolated, vertical, horizontal, wrong, full));
	g_assert_true (lrg_tile_generator_set_pieces (g, isolated, vertical, horizontal, crossing, full));
	for (rank = 0; rank < 47; rank++)
	{
		guint mask = (guint) lrg_rule_tile_blob47_mask (rank);
		g_autoptr(GrlImage) tile = lrg_tile_generator_render_tile (g, (LrgTileNeighbor) mask);
		const guint8 *px = grl_image_get_pixels (tile, NULL);
		gint i;

		for (i = 0; i < 64; i++)
		{
			gint x = i % 8;
			gint y = i / 8;
			gboolean want = (y == 0 && (mask & LRG_TILE_NEIGHBOR_N) == 0)
			                || (x == 7 && (mask & LRG_TILE_NEIGHBOR_E) == 0)
			                || (y == 7 && (mask & LRG_TILE_NEIGHBOR_S) == 0)
			                || (x == 0 && (mask & LRG_TILE_NEIGHBOR_W) == 0)
			                || (y == 0 && x == 7 && (mask & LRG_TILE_NEIGHBOR_NE) == 0)
			                || (y == 7 && x == 7 && (mask & LRG_TILE_NEIGHBOR_SE) == 0)
			                || (y == 7 && x == 0 && (mask & LRG_TILE_NEIGHBOR_SW) == 0)
			                || (y == 0 && x == 0 && (mask & LRG_TILE_NEIGHBOR_NW) == 0);

			g_assert_cmpint (is_color (px + i * 4, &LINE), ==, want);
		}
	}
}

static void
test_limits (void)
{
	g_autoptr(LrgTileGenerator) g = lrg_tile_generator_new (16, 8);
	g_autoptr(GrlImage) fill = grl_image_new_color (16, 8, &EARTH);
	g_autoptr(GrlImage) odd = grl_image_new_color (5, 8, &EARTH);
	g_autoptr(GrlImage) tile = NULL;
	const guint8 *px;

	g_assert_false (lrg_tile_generator_set_materials (g, odd, NULL));
	g_assert_true (lrg_tile_generator_set_materials (g, fill, NULL));
	g_assert_false (lrg_tile_generator_set_rim (g, odd, 1, 1, 1, 1));
	/* an absurd shape still leaves something in the middle */
	lrg_tile_generator_set_shape (g, 1000.0f, 1000.0f, 1000.0f, 3);
	tile = lrg_tile_generator_render_tile (g, LRG_TILE_NEIGHBOR_NONE);
	px = grl_image_get_pixels (tile, NULL);
	g_assert_cmpuint (px[(4 * 16 + 8) * 4 + 3], ==, 255);
	g_assert_cmpuint (px[3], ==, 0);
}

static void
test_save (void)
{
	g_autoptr(LrgTileGenerator) g = make_generator ();
	g_autoptr(LrgTileGenerator) empty = lrg_tile_generator_new (8, 8);
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-tiles-XXXXXX", &error);
	g_autofree gchar *png = g_build_filename (dir, "island.png", NULL);
	g_autofree gchar *path = g_build_filename (dir, "island.rtileset", NULL);
	g_autoptr(LrgTileset) back = NULL;
	g_autoptr(GrlImage) image = NULL;

	g_assert_true (lrg_tile_generator_save (g, LRG_TILE_SET_LAYOUT_BLOB47, "island", png, path, &error));
	g_assert_no_error (error);
	back = lrg_tileset_new_from_asset_file (path, FALSE, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_tileset_get_image_path (back), ==, "island.png");
	g_assert_cmpuint (lrg_tileset_get_tile_count (back), ==, 47);
	g_assert_nonnull (lrg_tileset_get_rule_tile_by_name (back, "island"));
	image = grl_image_new_from_file (png);
	g_assert_cmpint (grl_image_get_width (image), ==, 128);
	/* the picture in another folder is named as seen from the tileset */
	{
		g_autofree gchar *images = g_build_filename (dir, "images", NULL);
		g_autofree gchar *other = g_build_filename (images, "island.png", NULL);

		g_assert_cmpint (g_mkdir (images, 0755), ==, 0);
		g_assert_true (lrg_tile_generator_save (g, LRG_TILE_SET_LAYOUT_BLOB47, "island", other, path, &error));
		g_assert_no_error (error);
		g_clear_object (&back);
		back = lrg_tileset_new_from_asset_file (path, FALSE, &error);
		g_assert_no_error (error);
		g_assert_cmpstr (lrg_tileset_get_image_path (back), ==, "images/island.png");
		g_unlink (other);
		g_rmdir (images);
	}
	g_assert_false (lrg_tile_generator_save (empty, LRG_TILE_SET_LAYOUT_BLOB47, "x", png, path, &error));
	g_assert_nonnull (error);
	g_unlink (png);
	g_unlink (path);
	g_rmdir (dir);
}

static void
test_seamless (void)
{
	const gint n = 96;
	g_autofree guint8 *px = g_malloc (n * n * 4);
	g_autoptr(GrlImage) texture = NULL;
	g_autoptr(GrlImage) tile = NULL;
	g_autoptr(LrgPalette) before = NULL;
	g_autoptr(LrgPalette) after = NULL;
	gfloat h0;
	gfloat v0;
	gfloat h1;
	gfloat v1;
	guint i;

	/* blotches that do not repeat, with a gradient across: four colours */
	for (i = 0; i < (guint) (n * n); i++)
	{
		gdouble x = i % n;
		gdouble y = i / n;
		gdouble v = sin (x * 0.23) + sin (y * 0.31 + x * 0.11) + sin ((x - y) * 0.17) + x * 0.02 - y * 0.015;
		guint c = v < -0.8 ? 0 : (v < 0.3 ? 1 : (v < 1.4 ? 2 : 3));

		px[i * 4] = (guint8) (40 + c * 50);
		px[i * 4 + 1] = (guint8) (60 + c * 45);
		px[i * 4 + 2] = (guint8) (30 + c * 20);
		px[i * 4 + 3] = 255;
	}
	texture = grl_image_new_from_pixels (n, n, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	lrg_pixel_measure_seams (texture, &h0, &v0);
	tile = lrg_pixel_make_seamless (texture, 24);
	g_assert_cmpint (grl_image_get_width (tile), ==, 72);
	g_assert_cmpint (grl_image_get_height (tile), ==, 72);
	lrg_pixel_measure_seams (tile, &h1, &v1);
	g_test_message ("seams: %.2f, %.2f before, %.2f, %.2f after", h0, v0, h1, v1);
	g_assert_cmpfloat (h0, >, 3.0f);
	g_assert_cmpfloat (h1, <, 1.8f);
	g_assert_cmpfloat (v1, <, 1.8f);
	before = lrg_palette_new_from_image (texture, 256, LRG_PALETTE_EXTRACTION_MEDIAN_CUT);
	after = lrg_palette_new_from_image (tile, 256, LRG_PALETTE_EXTRACTION_MEDIAN_CUT);
	g_assert_cmpuint (lrg_palette_get_n_colors (after), <=, lrg_palette_get_n_colors (before));
	g_assert_null (lrg_pixel_make_seamless (texture, 33));
	g_assert_null (lrg_pixel_make_seamless (texture, 0));
}

/* where a corner turns inwards the outline has no hole either */
static void
test_inner_corners (void)
{
	g_autoptr(GrlImage) fill = grl_image_new_color (1, 1, &EARTH);
	guint seed;

	for (seed = 0; seed < 200; seed++)
	{
		g_autoptr(LrgTileGenerator) g = lrg_tile_generator_new (TILE, TILE);
		guint missing;

		g_assert_true (lrg_tile_generator_set_materials (g, fill, NULL));
		lrg_tile_generator_set_outline (g, &LINE, 1);
		lrg_tile_generator_set_shape (g, 4.0f, 3.0f, 1.0f, seed);
		/* each diagonal neighbour in turn */
		for (missing = 2; missing <= 128; missing <<= 2)
		{
			g_autoptr(GrlImage) tile = lrg_tile_generator_render_tile (g, LRG_TILE_NEIGHBOR_ALL & ~missing);
			const guint8 *px = grl_image_get_pixels (tile, NULL);
			gint x;
			gint y;

			for (y = 0; y < TILE; y++)
				for (x = 0; x < TILE; x++)
				{
					const guint8 *p = px + (y * TILE + x) * 4;

					if (!is_color (p, &EARTH))
						continue;
					if ((x > 0 && p[-4 + 3] == 0) || (x + 1 < TILE && p[4 + 3] == 0)
					    || (y > 0 && p[-TILE * 4 + 3] == 0) || (y + 1 < TILE && p[TILE * 4 + 3] == 0))
						g_error ("seed %u without %u: the outline is broken at %d, %d", seed, missing, x, y);
				}
		}
	}
}

int
main (int argc, char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/tile-generator/blob-edges-match", test_blob_edges_match);
	g_test_add_func ("/tile-generator/tileset", test_tileset);
	g_test_add_func ("/tile-generator/pieces", test_pieces);
	g_test_add_func ("/tile-generator/limits", test_limits);
	g_test_add_func ("/tile-generator/save", test_save);
	g_test_add_func ("/tile-generator/seamless", test_seamless);
	g_test_add_func ("/tile-generator/inner-corners", test_inner_corners);

	return g_test_run ();
}
