/* test-pixel-cleanup.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Grid detection and snapping on enlarged, blurred, noisy and uneven pixel
 * art, and the pixel level repairs.  No display needed.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

static const GrlColor INK   = { 0, 0, 0, 255 };
static const GrlColor RED   = { 255, 0, 0, 255 };
static const GrlColor GREEN = { 0, 255, 0, 255 };
static const GrlColor WHITE = { 255, 255, 255, 255 };

static gchar *
as_text (GrlImage *image)
{
	GString *s = g_string_new (NULL);
	const guint8 *px = grl_image_get_pixels (image, NULL);
	gint w = grl_image_get_width (image);
	gint h = grl_image_get_height (image);
	gint i;

	for (i = 0; i < w * h; i++)
	{
		const guint8 *p = px + i * 4;
		gchar c = '?';

		if (p[3] == 0)
			c = '.';
		else if (memcmp (p, &INK, 4) == 0)
			c = '#';
		else if (memcmp (p, &RED, 4) == 0)
			c = 'r';
		else if (memcmp (p, &GREEN, 4) == 0)
			c = 'g';
		else if (memcmp (p, &WHITE, 4) == 0)
			c = 'w';
		g_string_append_c (s, c);
		if (i % w == w - 1)
			g_string_append_c (s, '\n');
	}
	return g_string_free (s, FALSE);
}

static GrlImage *
from_text (const gchar *text)
{
	g_auto(GStrv) rows = g_strsplit (text, "\n", -1);
	gint w = (gint) strlen (rows[0]);
	gint h = (gint) g_strv_length (rows) - 1;
	g_autofree guint8 *px = g_malloc0 ((gsize) w * h * 4);
	gint i;

	for (i = 0; i < w * h; i++)
	{
		gchar c = rows[i / w][i % w];
		const GrlColor *color = c == '#' ? &INK : (c == 'r' ? &RED : (c == 'g' ? &GREEN : &WHITE));

		if (c != '.')
			memcpy (px + i * 4, color, 4);
	}
	return grl_image_new_from_pixels (w, h, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
}

static void
assert_image (GrlImage *image, const gchar *want)
{
	g_autofree gchar *got = as_text (image);

	g_assert_cmpstr (got, ==, want);
}

/* a round creature with eyes, an outline and shading, in 8 colours on grey */
static GrlImage *
make_sprite (gint size)
{
	static const guint8 colors[8][3] = {
		{ 200, 200, 205 }, { 30, 20, 40 }, { 200, 70, 60 }, { 230, 120, 80 },
		{ 150, 40, 60 }, { 255, 255, 255 }, { 60, 110, 200 }, { 90, 160, 80 }
	};
	g_autofree guint8 *px = g_malloc ((gsize) size * size * 4);
	gint x;
	gint y;

	for (y = 0; y < size; y++)
		for (x = 0; x < size; x++)
		{
			gdouble dx = (x + 0.5) / size - 0.5;
			gdouble dy = (y + 0.5) / size - 0.5;
			gdouble r = sqrt (dx * dx * 1.2 + dy * dy);
			guint c = 0;

			if (r < 0.42)
				c = 1;
			if (r < 0.38)
				c = dx + dy < -0.12 ? 3 : (dx + dy > 0.2 ? 4 : 2);
			if (fabs (fabs (dx) - 0.14) < 0.05 && fabs (dy + 0.08) < 0.07)
				c = 5;
			if (fabs (fabs (dx) - 0.15) < 0.025 && fabs (dy + 0.06) < 0.04)
				c = 6;
			if (dy > 0.4 && ((x * 7 + y * 3) % 5) < 2)
				c = 7;
			memcpy (px + (y * size + x) * 4, colors[c], 3);
			px[(y * size + x) * 4 + 3] = 255;
		}
	return grl_image_new_from_pixels (size, size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
}

/* enlarges by any factor, with an offset, blur, noise and cells whose
 * borders wander */
static GrlImage *
fake (GrlImage *sprite, gdouble scale, gdouble offset, gint blur, gint noise, gdouble wander)
{
	GRand *rand = g_rand_new_with_seed (7);
	const guint8 *from = grl_image_get_pixels (sprite, NULL);
	gint n = grl_image_get_width (sprite);
	gint size = (gint) (n * scale + 0.5);
	g_autofree guint8 *px = g_malloc ((gsize) size * size * 4);
	g_autofree gdouble *lines_x = g_new (gdouble, n + 2);
	g_autofree gdouble *lines_y = g_new (gdouble, n + 2);
	g_autofree gint *cell_x = g_new (gint, size);
	g_autofree gint *cell_y = g_new (gint, size);
	GrlImage *out;
	gint i;
	gint x;
	gint y;
	gint pass;

	for (i = 0; i < n + 2; i++)
	{
		lines_x[i] = i * scale + offset + g_rand_double_range (rand, -1.0, 1.0) * wander;
		lines_y[i] = i * scale + offset + g_rand_double_range (rand, -1.0, 1.0) * wander;
	}
	for (i = 0; i < size; i++)
	{
		for (x = 0; x < n - 1 && i + 0.5 >= lines_x[x + 1]; x++)
			;
		for (y = 0; y < n - 1 && i + 0.5 >= lines_y[y + 1]; y++)
			;
		cell_x[i] = x;
		cell_y[i] = y;
	}
	for (y = 0; y < size; y++)
		for (x = 0; x < size; x++)
			memcpy (px + (y * size + x) * 4, from + (cell_y[y] * n + cell_x[x]) * 4, 4);
	for (pass = 0; pass < blur; pass++)
	{
		g_autofree guint8 *old = g_memdup2 (px, (gsize) size * size * 4);

		for (y = 1; y < size - 1; y++)
			for (x = 1; x < size - 1; x++)
				for (i = 0; i < 3; i++)
				{
					const guint8 *p = old + (y * size + x) * 4 + i;

					px[(y * size + x) * 4 + i] = (guint8)
						((p[0] * 4 + p[4] + p[-4] + p[size * 4] + p[-size * 4] + 4) / 8);
				}
	}
	for (i = 0; i < size * size * 4 && noise > 0; i++)
		if (i % 4 != 3)
		{
			gint v = (gint) px[i] + g_rand_int_range (rand, -noise, noise + 1);

			px[i] = (guint8) CLAMP (v, 0, 255);
		}
	g_rand_free (rand);
	out = grl_image_new_from_pixels (size, size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	return out;
}

/* the share of pixels that came back in (nearly) their colour */
static gdouble
recovered (GrlImage *sprite, GrlImage *result, gint tolerance)
{
	const guint8 *a = grl_image_get_pixels (sprite, NULL);
	const guint8 *b = grl_image_get_pixels (result, NULL);
	gint n = grl_image_get_width (sprite) * grl_image_get_height (sprite);
	gint good = 0;
	gint i;

	g_assert_cmpint (grl_image_get_width (result), ==, grl_image_get_width (sprite));
	g_assert_cmpint (grl_image_get_height (result), ==, grl_image_get_height (sprite));
	for (i = 0; i < n; i++)
		good += ABS (a[i * 4] - b[i * 4]) <= tolerance && ABS (a[i * 4 + 1] - b[i * 4 + 1]) <= tolerance
		        && ABS (a[i * 4 + 2] - b[i * 4 + 2]) <= tolerance;
	return (gdouble) good / n;
}

static void
test_exact_grid (void)
{
	g_autoptr(GrlImage) sprite = make_sprite (32);
	gint factor;

	for (factor = 2; factor <= 13; factor++)
	{
		g_autoptr(GrlImage) big = grl_image_scaled_nearest (sprite, 32 * factor, 32 * factor);
		g_autoptr(LrgPixelGrid) grid = lrg_pixel_detect_grid (big, 64);
		g_autoptr(GrlImage) small = NULL;

		g_assert_nonnull (grid);
		g_assert_cmpfloat (grid->size, ==, factor);
		g_assert_cmpfloat (grid->offset_x, ==, 0.0);
		g_assert_cmpint (grid->columns, ==, 32);
		small = lrg_pixel_snap_to_grid (big, grid, LRG_PIXEL_VOTE_MAJORITY, FALSE);
		g_assert_cmpfloat (recovered (sprite, small, 0), ==, 1.0);
	}
	/* cut off on the left and at the top */
	{
		g_autoptr(GrlImage) big = grl_image_scaled_nearest (sprite, 256, 256);
		g_autoptr(GrlRectangle) rect = grl_rectangle_new (3.0f, 5.0f, 240.0f, 240.0f);
		g_autoptr(GrlImage) part = grl_image_from_region (big, rect);
		g_autoptr(LrgPixelGrid) grid = lrg_pixel_detect_grid (part, 64);

		g_assert_nonnull (grid);
		g_assert_cmpfloat (grid->size, ==, 8.0);
		g_assert_cmpfloat (grid->offset_x, ==, 5.0);
		g_assert_cmpfloat (grid->offset_y, ==, 3.0);
	}
}

static void
test_fake_grid (void)
{
	static const struct
	{
		gdouble      scale;
		gdouble      offset;
		gint         blur;
		gint         noise;
		gdouble      wander;
		LrgPixelVote vote;
		gdouble      least;
	} cases[] = {
		{ 7.37, 0.0, 0, 0, 0.0, LRG_PIXEL_VOTE_MAJORITY, 1.0 },
		{ 10.67, 0.0, 1, 0, 0.0, LRG_PIXEL_VOTE_MAJORITY, 1.0 },
		{ 8.0, 0.0, 2, 6, 0.0, LRG_PIXEL_VOTE_MEDIAN, 0.99 },
		{ 16.0, 0.0, 2, 8, 0.0, LRG_PIXEL_VOTE_MAJORITY, 0.99 },
		{ 11.3, 0.0, 1, 5, 1.4, LRG_PIXEL_VOTE_MAJORITY, 0.99 },
		{ 5.5, 0.0, 1, 3, 0.0, LRG_PIXEL_VOTE_MAJORITY, 0.97 }
	};
	g_autoptr(GrlImage) sprite = make_sprite (48);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GrlImage) big = fake (sprite, cases[i].scale, cases[i].offset, cases[i].blur,
		                                cases[i].noise, cases[i].wander);
		g_autoptr(LrgPixelGrid) grid = lrg_pixel_detect_grid (big, 64);
		g_autoptr(GrlImage) small = NULL;
		gdouble share;

		g_assert_nonnull (grid);
		g_test_message ("scale %.2f: found %.3f at %.2f, %.2f, %d x %d, confidence %.2f",
		                cases[i].scale, grid->size, grid->offset_x, grid->offset_y,
		                grid->columns, grid->rows, grid->confidence);
		g_assert_cmpfloat_with_epsilon (grid->size, cases[i].scale, 0.05);
		g_assert_cmpint (grid->columns, ==, 48);
		g_assert_cmpint (grid->rows, ==, 48);
		small = lrg_pixel_snap_to_grid (big, grid, cases[i].vote, TRUE);
		share = recovered (sprite, small, 12);
		g_test_message ("  %.4f of the pixels recovered", share);
		g_assert_cmpfloat (share, >=, cases[i].least);
	}
}

/* a small sprite has few edges, and a blur spreads each over several pixels */
static void
test_blurred_grid (void)
{
	static const gdouble scales[] = { 4.0, 5.5, 7.7, 9.3, 12.4 };
	g_autoptr(GrlImage) sprite = make_sprite (32);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (scales); i++)
	{
		gint blur;

		for (blur = 1; blur <= 6; blur++)
		{
			g_autoptr(GrlImage) big = fake (sprite, scales[i], 0.0, blur, 9, 0.0);
			g_autoptr(LrgPixelGrid) grid = lrg_pixel_detect_grid (big, 64);
			g_autoptr(GrlImage) small = NULL;

			g_test_message ("scale %.2f, blur %d", scales[i], blur);
			g_assert_nonnull (grid);
			g_assert_cmpfloat_with_epsilon (grid->size, scales[i], 0.08);
			small = lrg_pixel_snap_to_grid (big, grid, LRG_PIXEL_VOTE_MAJORITY, TRUE);
			g_assert_cmpfloat (recovered (sprite, small, 24), >=, scales[i] < 7.0 ? 0.85 : 0.99);
		}
	}
}

/* smooth scaling leaves no flat part in a cell at all */
static void
test_bilinear_grid (void)
{
	g_autoptr(GrlImage) sprite = make_sprite (32);
	const guint8 *from = grl_image_get_pixels (sprite, NULL);
	gint scale;

	for (scale = 4; scale <= 13; scale += 3)
	{
		gint n = 32 * scale;
		g_autofree guint8 *px = g_malloc ((gsize) n * n * 4);
		g_autoptr(GrlImage) big = NULL;
		g_autoptr(LrgPixelGrid) grid = NULL;
		gint i;

		for (i = 0; i < n * n * 4; i++)
		{
			gdouble x = (i / 4 % n + 0.5) / scale - 0.5;
			gdouble y = (i / 4 / n + 0.5) / scale - 0.5;
			gint x0 = (gint) floor (x);
			gint y0 = (gint) floor (y);
			gdouble v = 0.0;
			gint k;

			for (k = 0; k < 4; k++)
				v += from[(CLAMP (y0 + k / 2, 0, 31) * 32 + CLAMP (x0 + k % 2, 0, 31)) * 4 + i % 4]
				     * (k % 2 != 0 ? x - x0 : 1.0 - x + x0) * (k / 2 != 0 ? y - y0 : 1.0 - y + y0);
			px[i] = (guint8) (v + 0.5);
		}
		big = grl_image_new_from_pixels (n, n, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
		grid = lrg_pixel_detect_grid (big, 64);
		g_test_message ("bilinear x%d", scale);
		g_assert_nonnull (grid);
		g_assert_cmpfloat_with_epsilon (grid->size, scale, 0.08);
		g_assert_cmpint (grid->columns, ==, 32);
	}
}

static void
test_large_grid (void)
{
	/* the size must hold over a whole 1536 pixel image */
	g_autoptr(GrlImage) sprite = make_sprite (144);
	g_autoptr(GrlImage) big = fake (sprite, 10.667, 0.0, 1, 4, 0.0);
	g_autoptr(LrgPixelGrid) grid = lrg_pixel_detect_grid (big, 64);
	g_autoptr(GrlImage) small = NULL;

	g_assert_nonnull (grid);
	g_assert_cmpint (grid->columns, ==, 144);
	small = lrg_pixel_snap_to_grid (big, grid, LRG_PIXEL_VOTE_MAJORITY, FALSE);
	g_assert_cmpfloat (recovered (sprite, small, 12), >, 0.995);
}

static void
test_no_grid (void)
{
	g_autoptr(GrlImage) sprite = make_sprite (48);
	g_autofree guint8 *px = g_malloc (128 * 128 * 4);
	g_autoptr(GrlImage) smooth = NULL;
	g_autoptr(GrlImage) flat = grl_image_new_color (64, 64, &RED);
	g_autoptr(GrlImage) tiny = grl_image_new_color (1, 1, &RED);
	g_autoptr(GrlImage) noise = NULL;
	GRand *rand = g_rand_new_with_seed (3);
	gint i;

	/* art at its real size, gradients, noise and flat colour have none */
	g_assert_null (lrg_pixel_detect_grid (sprite, 64));
	for (i = 0; i < 128 * 128; i++)
	{
		px[i * 4] = (guint8) (128 + 120 * sin ((i % 128) * 0.05));
		px[i * 4 + 1] = (guint8) (128 + 120 * cos ((i / 128) * 0.07));
		px[i * 4 + 2] = (guint8) (i / 128);
		px[i * 4 + 3] = 255;
	}
	smooth = grl_image_new_from_pixels (128, 128, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	g_assert_null (lrg_pixel_detect_grid (smooth, 64));
	for (i = 0; i < 128 * 128 * 4; i++)
		px[i] = i % 4 == 3 ? 255 : (guint8) g_rand_int (rand);
	noise = grl_image_new_from_pixels (128, 128, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	g_assert_null (lrg_pixel_detect_grid (noise, 64));
	g_assert_null (lrg_pixel_detect_grid (flat, 64));
	g_assert_null (lrg_pixel_detect_grid (tiny, 64));
	g_rand_free (rand);
}

/* tile maps in their real size have lines on a grid, and must stay whole */
static void
test_native_tiles (void)
{
	gint edge;

	for (edge = 8; edge <= 32; edge *= 2)
	{
		guint kind;

		for (kind = 0; kind < 2; kind++)
		{
			static const guint8 base[3][3] = { { 128, 96, 64 }, { 64, 128, 64 }, { 96, 96, 128 } };
			g_autofree guint8 *px = g_malloc (256 * 192 * 4);
			g_autoptr(GrlImage) map = NULL;
			g_autoptr(GrlImage) clean = NULL;
			GRand *rand = g_rand_new_with_seed (5);
			gint x;
			gint y;
			gint c;

			for (y = 0; y < 192; y++)
				for (x = 0; x < 256; x++)
				{
					guint8 *p = px + (y * 256 + x) * 4;
					gint tile = (x / edge * 7 + y / edge * 13) % 3;
					gboolean light = kind == 0 ? g_rand_int_range (rand, 0, 100) < 12
					                           : (x % edge * 3 + y % edge * 5 + tile) % 7 == 0;

					for (c = 0; c < 3; c++)
						p[c] = (guint8) (base[tile][c] + (light ? 32 : 0));
					if (kind == 0 && (x % edge == 0 || y % edge == 0))
						memset (p, 32, 3);
					p[3] = 255;
				}
			g_rand_free (rand);
			map = grl_image_new_from_pixels (256, 192, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
			g_assert_null (lrg_pixel_detect_grid (map, 64));
			clean = lrg_pixel_cleanup (map, 0, LRG_PIXEL_CLEANUP_NONE);
			g_assert_cmpint (grl_image_get_width (clean), ==, 256);
		}
	}
}

static void
test_large_cells (void)
{
	/* 16 x 16 art at 2048 x 2048 */
	g_autoptr(GrlImage) sprite = make_sprite (16);
	g_autoptr(GrlImage) big = lrg_pixel_scale (sprite, LRG_PIXEL_SCALER_NEAREST, 32);
	g_autoptr(GrlImage) huge = lrg_pixel_scale (big, LRG_PIXEL_SCALER_NEAREST, 4);
	g_autoptr(GrlImage) small = lrg_pixel_cleanup (huge, 0, LRG_PIXEL_CLEANUP_NONE);

	g_assert_cmpfloat (recovered (sprite, small, 0), ==, 1.0);
}

static void
test_bad_grid (void)
{
	g_autoptr(GrlImage) sprite = make_sprite (16);
	g_autoptr(LrgPixelGrid) grid = lrg_pixel_grid_new (1e12, 0.0, 0.0, 16, 16);
	g_autoptr(GrlImage) one = lrg_pixel_snap_to_grid (sprite, grid, LRG_PIXEL_VOTE_MAJORITY, TRUE);

	g_assert_cmpint (grl_image_get_width (one), ==, 1);
	/* a grid that belongs to another image */
	grid->columns = 60000;
	grid->rows = 60000;
	g_assert_null (lrg_pixel_snap_to_grid (sprite, grid, LRG_PIXEL_VOTE_MAJORITY, TRUE));
	grid->columns = grid->rows = 16;
	g_clear_object (&one);
	one = lrg_pixel_snap_to_grid (sprite, grid, LRG_PIXEL_VOTE_MEDIAN, TRUE);
	g_assert_nonnull (one);
}

static void
test_orphans (void)
{
	g_autoptr(GrlImage) image = from_text ("rrrrr\nr#rrr\nrrrr#\nrrg#r\nrrrrr\n");
	g_autoptr(GrlImage) near = NULL;
	guint8 *px;

	/* the two black pixels at a corner belong together */
	g_assert_cmpuint (lrg_pixel_remove_orphans (image, 1, 2.0f), ==, 2);
	assert_image (image, "rrrrr\nrrrrr\nrrrr#\nrrr#r\nrrrrr\n");
	g_assert_cmpuint (lrg_pixel_remove_orphans (image, 2, 2.0f), ==, 2);
	assert_image (image, "rrrrr\nrrrrr\nrrrrr\nrrrrr\nrrrrr\n");

	/* a glint stays, noise goes */
	near = from_text ("rrrrr\nrrrrr\nrrwrr\nrrrrr\nrrrrr\n");
	px = grl_image_get_pixels (near, NULL);
	px[(1 * 5 + 3) * 4 + 1] = 40;
	g_assert_cmpuint (lrg_pixel_remove_orphans (near, 1, 0.15f), ==, 1);
	assert_image (near, "rrrrr\nrrrrr\nrrwrr\nrrrrr\nrrrrr\n");
}

static void
test_jaggies (void)
{
	g_autoptr(GrlImage) stairs = from_text ("##......\n.##.....\n..##....\n...###..\n.....##.\n......##\n");
	g_autoptr(GrlImage) box = from_text (".......\n.#####.\n.#rrr#.\n.#rrr#.\n.#####.\n.......\n");
	g_autoptr(GrlImage) filled = from_text ("......\n.rrrr.\n.rrrr.\n.rrrr.\n......\n");
	g_autoptr(GrlImage) bump = from_text ("......r\n...r...\nrrrrrrr\nrrr.rrr\nrrrrrrr\n");
	g_autoptr(GrlImage) notch = from_text (".......\nrrr.rrr\nrrrrrrr\nrrrrrrr\n");

	g_assert_cmpuint (lrg_pixel_fix_jaggies (stairs, FALSE), >, 0);
	/* one pixel per step, both ends kept, connected across corners */
	assert_image (stairs, "#.......\n.#......\n..#.....\n...##...\n.....#..\n......##\n");
	g_assert_cmpuint (lrg_pixel_fix_jaggies (stairs, FALSE), ==, 0);
	/* real corners and areas stay */
	g_assert_cmpuint (lrg_pixel_fix_jaggies (box, TRUE), ==, 0);
	g_assert_cmpuint (lrg_pixel_fix_jaggies (filled, TRUE), ==, 0);
	g_assert_cmpuint (lrg_pixel_fix_jaggies (bump, FALSE), ==, 0);
	g_assert_cmpuint (lrg_pixel_fix_jaggies (bump, TRUE), ==, 1);
	assert_image (bump, "......r\n.......\nrrrrrrr\nrrr.rrr\nrrrrrrr\n");
	g_assert_cmpuint (lrg_pixel_fix_jaggies (notch, TRUE), ==, 1);
	assert_image (notch, ".......\nrrrrrrr\nrrrrrrr\nrrrrrrr\n");
}

static void
test_thin (void)
{
	g_autoptr(GrlImage) image = from_text (
		"............\n"
		".##########.\n"
		".##########.\n"
		".##rrrrrr##.\n"
		".##rrrrrr##.\n"
		".##rr####r##\n"
		".##rr####r##\n"
		".##rr####r##\n"
		".##rr####r##\n"
		".##rrrrrr##.\n"
		".##########.\n"
		".##########.\n");
	g_autofree gchar *text = NULL;
	guint black = 0;
	const gchar *c;

	g_assert_cmpuint (lrg_pixel_thin_lines (image, &INK, 0.0f, 2), >, 20);
	text = as_text (image);
	/* the solid 4x4 block is an area, not a line */
	g_assert_nonnull (strstr (text, "rr####r"));
	for (c = text; *c != '\0'; c++)
		black += *c == '#';
	g_test_message ("\n%s", text);
	/* a frame of about 9 x 10 with one pixel sides, plus the block */
	g_assert_cmpuint (black, <, 16 + 40);
	g_assert_cmpuint (black, >, 16 + 28);
	/* still closed: the outside does not run in */
	{
		g_autoptr(LrgImageDocument) doc = lrg_image_document_new_from_image (image);
		g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
		GrlColor inside;

		lrg_pixel_painter_set_color (p, &GREEN);
		lrg_pixel_painter_fill (p, 0, 0, 0.0f, TRUE);
		lrg_image_document_get_pixel (doc, 4, 4, &inside);
		g_assert_cmpuint (inside.r, ==, 255);
	}
}

/* lines keep their length, and a dot does not vanish */
static void
test_thin_ends (void)
{
	g_autoptr(GrlImage) image = from_text (
		"............\n"
		".......##...\n"
		"..##...##...\n"
		"..##...##...\n"
		".......##...\n"
		".#.....##...\n"
		".#.....##...\n"
		".#..........\n"
		"............\n"
		".########...\n"
		".########...\n"
		"............\n");

	lrg_pixel_thin_lines (image, &INK, 0.0f, 2);
	assert_image (image,
		"............\n"
		".......#....\n"
		"..##...#....\n"
		".......#....\n"
		".......#....\n"
		".#.....#....\n"
		".#.....#....\n"
		".#..........\n"
		"............\n"
		".########...\n"
		"............\n"
		"............\n");
}

static void
test_background (void)
{
	g_autoptr(GrlImage) image = from_text ("wwwww\nw###w\nw#w#w\nw###w\nwwwww\n");
	g_autoptr(GrlImage) global = grl_image_copy (image);
	g_autoptr(GrlImage) clear = from_text ("....\n.ww.\n....\n");
	guint8 *px = grl_image_get_pixels (image, NULL);

	/* slightly different white is still background */
	px[0] = 250;
	g_assert_cmpuint (lrg_pixel_remove_background (image, NULL, 0.05f, TRUE), ==, 16);
	assert_image (image, ".....\n.###.\n.#w#.\n.###.\n.....\n");
	g_assert_cmpuint (lrg_pixel_remove_background (global, NULL, 0.05f, FALSE), ==, 17);
	assert_image (global, ".....\n.###.\n.#.#.\n.###.\n.....\n");
	g_assert_cmpuint (lrg_pixel_remove_background (clear, NULL, 0.05f, TRUE), ==, 0);
	g_assert_cmpuint (lrg_pixel_remove_background (clear, &WHITE, 0.0f, TRUE), ==, 2);
}

static void
test_outline (void)
{
	g_autoptr(GrlImage) small = from_text ("rr\nrg\n");
	g_autoptr(GrlImage) outer = lrg_pixel_pad (small, 1);
	g_autoptr(GrlImage) corners = lrg_pixel_pad (small, 1);
	g_autoptr(GrlImage) inner = from_text ("rrrr\nrrrr\nrrrr\n.rrr\n");
	g_autoptr(GrlImage) selective = lrg_pixel_pad (small, 1);
	const guint8 *px;
	GrlColor c;

	g_assert_cmpuint (lrg_pixel_add_outline (outer, LRG_PIXEL_OUTLINE_OUTER, NULL, FALSE), ==, 8);
	assert_image (outer, ".##.\n#rr#\n#rg#\n.##.\n");
	lrg_pixel_add_outline (corners, LRG_PIXEL_OUTLINE_OUTER, &WHITE, TRUE);
	assert_image (corners, "wwww\nwrrw\nwrgw\nwwww\n");
	{
		g_autoptr(GrlImage) wide = grl_image_copy (inner);

		/* only across a corner, (1, 2) touches transparency */
		lrg_pixel_add_outline (inner, LRG_PIXEL_OUTLINE_INNER, NULL, FALSE);
		assert_image (inner, "####\n#rr#\n#rr#\n.###\n");
		lrg_pixel_add_outline (wide, LRG_PIXEL_OUTLINE_INNER, NULL, TRUE);
		assert_image (wide, "####\n#rr#\n##r#\n.###\n");
	}
	/* each pixel a darker shade of its neighbour */
	lrg_pixel_add_outline (selective, LRG_PIXEL_OUTLINE_SELECTIVE_OUTER, NULL, FALSE);
	px = grl_image_get_pixels (selective, NULL) + 1 * 4;
	g_assert_cmpuint (px[3], ==, 255);
	g_assert_cmpuint (px[0], >, 60);
	g_assert_cmpuint (px[0], <, 180);
	g_assert_cmpuint (px[1], <, 60);
	px = grl_image_get_pixels (selective, NULL) + (3 * 4 + 2) * 4;
	g_assert_cmpuint (px[1], >, px[0]);
	g_assert_true (lrg_pixel_find_outline_color (outer, &c));
	g_assert_cmpuint (c.r, ==, 0);
	g_assert_false (lrg_pixel_find_outline_color (small, &c));
}

static void
test_alpha (void)
{
	guint8 px[16] = { 1, 1, 1, 10, 1, 1, 1, 128, 1, 1, 1, 255, 9, 9, 9, 0 };
	g_autoptr(GrlImage) image = grl_image_new_from_pixels (4, 1,
		GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	const guint8 *out;

	g_assert_cmpuint (lrg_pixel_threshold_alpha (image, 128), ==, 2);
	out = grl_image_get_pixels (image, NULL);
	g_assert_cmpuint (out[3], ==, 0);
	g_assert_cmpuint (out[7], ==, 255);
}

static void
test_pipeline (void)
{
	g_autoptr(GrlImage) sprite = make_sprite (48);
	g_autoptr(GrlImage) big = fake (sprite, 13.4, 0.0, 2, 6, 1.0);
	g_autoptr(GrlImage) clean = lrg_pixel_cleanup (big, 8, LRG_PIXEL_CLEANUP_BACKGROUND
	                                               | LRG_PIXEL_CLEANUP_ALPHA);
	g_autoptr(LrgPalette) palette = NULL;
	const guint8 *a = grl_image_get_pixels (sprite, NULL);
	const guint8 *b = grl_image_get_pixels (clean, NULL);
	gint wrong = 0;
	gint i;

	g_assert_cmpint (grl_image_get_width (clean), ==, 48);
	palette = lrg_palette_new_from_image (clean, 256, LRG_PALETTE_EXTRACTION_MEDIAN_CUT);
	g_assert_cmpuint (lrg_palette_get_n_colors (palette), <=, 8);
	g_assert_cmpuint (b[3], ==, 0);
	/* the shape is exactly the original's; the grass below row 43 encloses
	 * bits of background, which are not connected to the border */
	for (i = 0; i < 48 * 43; i++)
		wrong += (a[i * 4] == 200 && a[i * 4 + 1] == 200) != (b[i * 4 + 3] == 0);
	g_assert_cmpint (wrong, ==, 0);

	/* entries to spare are not spent on the noise: the sprite has eight
	 * colours, one of them the background */
	g_clear_object (&clean);
	g_clear_object (&palette);
	clean = lrg_pixel_cleanup (big, 24, LRG_PIXEL_CLEANUP_NONE);
	palette = lrg_palette_new_from_image (clean, 256, LRG_PALETTE_EXTRACTION_MEDIAN_CUT);
	g_assert_cmpuint (lrg_palette_get_n_colors (palette), >=, 8);
	g_assert_cmpuint (lrg_palette_get_n_colors (palette), <=, 10);
}

static void
test_grid_copy (void)
{
	LrgPixelGrid *grid = lrg_pixel_grid_new (4.0, 1.0, 2.0, 33, 34);
	LrgPixelGrid *copy = lrg_pixel_grid_copy (grid);

	grid->size = 9.0;
	g_assert_cmpfloat (copy->size, ==, 4.0);
	g_assert_cmpfloat (copy->offset_y, ==, 2.0);
	g_assert_cmpint (copy->rows, ==, grid->rows);
	lrg_pixel_grid_free (grid);
	lrg_pixel_grid_free (copy);
	lrg_pixel_grid_free (NULL);
}

/* an exact grid gives the picture back, one odd pixel included */
static void
test_odd_pixel (void)
{
	static const gint at[] = { 0, 1, 200, 201, 383, 511 };
	const GrlColor ground = { 0, 0, 0, 255 };
	const GrlColor blue = { 40, 80, 200, 255 };
	gint contrast;
	guint i;

	for (contrast = 0; contrast <= 170; contrast += 34)
		for (i = 0; i < G_N_ELEMENTS (at); i++)
		{
			const GrlColor dot = { (guint8) (40 + contrast / 2), (guint8) (80 + contrast), (guint8) (200 - contrast), 255 };
			g_autoptr(GrlImage) image = grl_image_new_color (512, 512, &ground);
			g_autoptr(GrlRectangle) square = grl_rectangle_new (128.0f, 128.0f, 256.0f, 256.0f);
			g_autoptr(GrlImage) clean = NULL;
			gsize size = 0;
			gsize other = 0;
			const guint8 *want;
			const guint8 *got;

			grl_image_draw_rectangle (image, square, &blue);
			if (contrast > 0)
				grl_image_draw_pixel (image, at[i], at[i], &dot);
			clean = lrg_pixel_cleanup (image, 0, (LrgPixelCleanupFlags) 0);
			g_test_message ("contrast %d at %d: %d x %d", contrast, at[i], grl_image_get_width (clean),
			                grl_image_get_height (clean));
			if (contrast > 0)
				g_assert_cmpint (grl_image_get_width (clean), ==, 512);
			else if (i > 0)
				break;
			/* 3 cells of 256, the outer ones cut in half, or all of it */
			want = grl_image_get_pixels (image, &size);
			if (contrast == 0)
			{
				g_assert_cmpint (grl_image_get_width (clean), ==, 3);
				got = grl_image_get_pixels (clean, NULL);
				g_assert_cmpmem (got, 4, &ground, 4);
				g_assert_cmpmem (got + 4 * 4, 4, &blue, 4);
				continue;
			}
			got = grl_image_get_pixels (clean, &other);
			g_assert_cmpmem (got, other, want, size);
		}
}

/* a cell of one colour stays as it is, faint ones too */
static void
test_faint_cells (void)
{
	const GrlColor faint = { 200, 40, 40, 60 };
	g_autoptr(GrlImage) small = make_sprite (16);
	g_autoptr(GrlImage) big = NULL;
	g_autoptr(GrlImage) back = NULL;
	g_autoptr(LrgPixelGrid) grid = NULL;
	guint8 *px = grl_image_get_pixels (small, NULL);

	memcpy (px + (3 * 16 + 5) * 4, &faint, 4);
	big = grl_image_scaled_nearest (small, 64, 64);
	grid = lrg_pixel_detect_grid (big, 64);
	g_assert_nonnull (grid);
	g_assert_cmpfloat (grid->size, ==, 4.0);
	back = lrg_pixel_snap_to_grid (big, grid, LRG_PIXEL_VOTE_MAJORITY, FALSE);
	g_assert_cmpmem (grl_image_get_pixels (back, NULL), 16 * 16 * 4, px, 16 * 16 * 4);
}

/* the same result as looking at every square for itself, and a large area
 * takes no longer than a thin line */
static void
test_thin_lines_areas (void)
{
	GRand *rand = g_rand_new_with_seed (9);
	guint round;

	for (round = 0; round < 40; round++)
	{
		gint width = 1 + (gint) (round % 4);
		g_autoptr(GrlImage) image = grl_image_new_color (24, 24, &WHITE);
		g_autofree guint8 *area = g_malloc0 (24 * 24);
		const guint8 *px;
		gint i;
		gint x;
		gint y;

		for (i = 0; i < 9; i++)
		{
			g_autoptr(GrlRectangle) r = grl_rectangle_new ((gfloat) g_rand_int_range (rand, 0, 20),
			                                               (gfloat) g_rand_int_range (rand, 0, 20),
			                                               (gfloat) g_rand_int_range (rand, 1, 9),
			                                               (gfloat) g_rand_int_range (rand, 1, 9));

			grl_image_draw_rectangle (image, r, &INK);
		}
		px = grl_image_get_pixels (image, NULL);
		for (y = 0; y + width < 24; y++)
			for (x = 0; x + width < 24; x++)
			{
				gboolean full = TRUE;

				for (i = 0; i < (width + 1) * (width + 1); i++)
					full = full && px[((y + i / (width + 1)) * 24 + x + i % (width + 1)) * 4] == INK.r;
				for (i = 0; full && i < (width + 1) * (width + 1); i++)
					area[(y + i / (width + 1)) * 24 + x + i % (width + 1)] = 1;
			}
		lrg_pixel_thin_lines (image, &INK, 0.01f, width);
		px = grl_image_get_pixels (image, NULL);
		/* no pixel of an area is a line */
		for (i = 0; i < 24 * 24; i++)
			if (area[i])
				g_assert_cmpmem (px + i * 4, 4, &INK, 4);
	}
	g_rand_free (rand);
}

int
main (int argc, char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/pixel-cleanup/exact-grid", test_exact_grid);
	g_test_add_func ("/pixel-cleanup/grid-copy", test_grid_copy);
	g_test_add_func ("/pixel-cleanup/fake-grid", test_fake_grid);
	g_test_add_func ("/pixel-cleanup/blurred-grid", test_blurred_grid);
	g_test_add_func ("/pixel-cleanup/bilinear-grid", test_bilinear_grid);
	g_test_add_func ("/pixel-cleanup/large-grid", test_large_grid);
	g_test_add_func ("/pixel-cleanup/no-grid", test_no_grid);
	g_test_add_func ("/pixel-cleanup/native-tiles", test_native_tiles);
	g_test_add_func ("/pixel-cleanup/large-cells", test_large_cells);
	g_test_add_func ("/pixel-cleanup/bad-grid", test_bad_grid);
	g_test_add_func ("/pixel-cleanup/thin-ends", test_thin_ends);
	g_test_add_func ("/pixel-cleanup/orphans", test_orphans);
	g_test_add_func ("/pixel-cleanup/jaggies", test_jaggies);
	g_test_add_func ("/pixel-cleanup/thin", test_thin);
	g_test_add_func ("/pixel-cleanup/background", test_background);
	g_test_add_func ("/pixel-cleanup/outline", test_outline);
	g_test_add_func ("/pixel-cleanup/alpha", test_alpha);
	g_test_add_func ("/pixel-cleanup/pipeline", test_pipeline);
	g_test_add_func ("/pixel-cleanup/odd-pixel", test_odd_pixel);
	g_test_add_func ("/pixel-cleanup/faint-cells", test_faint_cells);
	g_test_add_func ("/pixel-cleanup/thin-lines-areas", test_thin_lines_areas);

	return g_test_run ();
}
