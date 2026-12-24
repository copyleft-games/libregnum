/* test-pixel-painter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPixelPainter, LrgPixelSelection and the pixel art scalers.  Pictures
 * are compared as text, one character per pixel.  No display needed.
 */

#include <libregnum.h>
#include <string.h>

static const GrlColor INK   = { 0, 0, 0, 255 };
static const GrlColor RED   = { 255, 0, 0, 255 };
static const GrlColor GREEN = { 0, 255, 0, 255 };
static const GrlColor WHITE = { 255, 255, 255, 255 };

/* '.' clear, '#' black, r, g, w; '?' anything else */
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
assert_picture (LrgImageDocument *doc, const gchar *want)
{
	g_autofree gchar *got = as_text (lrg_image_document_flatten (doc));

	g_assert_cmpstr (got, ==, want);
}

static void
assert_image (GrlImage *image, const gchar *want)
{
	g_autofree gchar *got = as_text (image);

	g_assert_cmpstr (got, ==, want);
}

static void
test_stroke (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (6, 5);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

	g_assert_true (lrg_pixel_painter_stroke_begin (p, 0, 0));
	g_assert_false (lrg_pixel_painter_stroke_begin (p, 0, 0));
	lrg_pixel_painter_stroke_to (p, 1, 0);
	lrg_pixel_painter_stroke_to (p, 1, 1);
	lrg_pixel_painter_stroke_to (p, 2, 1);
	lrg_pixel_painter_stroke_to (p, 2, 2);
	lrg_pixel_painter_stroke_to (p, 5, 2);
	lrg_pixel_painter_stroke_end (p);
	assert_picture (doc, "##....\n.##...\n..####\n......\n......\n");

	/* one undo step for the stroke */
	g_assert_true (lrg_image_document_undo (doc));
	assert_picture (doc, "......\n......\n......\n......\n......\n");
	g_assert_false (lrg_image_document_can_undo (doc));

	lrg_pixel_painter_set_pixel_perfect (p, TRUE);
	lrg_pixel_painter_stroke_begin (p, 0, 0);
	lrg_pixel_painter_stroke_to (p, 1, 0);
	lrg_pixel_painter_stroke_to (p, 1, 1);
	lrg_pixel_painter_stroke_to (p, 2, 1);
	lrg_pixel_painter_stroke_to (p, 2, 2);
	lrg_pixel_painter_stroke_to (p, 5, 2);
	lrg_pixel_painter_stroke_end (p);
	assert_picture (doc, "#.....\n.#....\n..####\n......\n......\n");
}

static void
test_pixel_perfect_restores (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (3, 3);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

	/* the corner taken back shows what was there before; one the stroke
	 * crossed earlier stays */
	lrg_image_document_fill_active (doc, &RED);
	lrg_pixel_painter_set_pixel_perfect (p, TRUE);
	lrg_pixel_painter_stroke_begin (p, 0, 0);
	lrg_pixel_painter_stroke_to (p, 1, 0);
	lrg_pixel_painter_stroke_to (p, 1, 1);
	lrg_pixel_painter_stroke_end (p);
	assert_picture (doc, "#rr\nr#r\nrrr\n");
}

static void
test_brush (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (7, 7);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

	lrg_pixel_painter_set_brush (p, LRG_PIXEL_BRUSH_CIRCLE, 5);
	lrg_pixel_painter_draw_line (p, 3, 3, 3, 3);
	assert_picture (doc, ".......\n..###..\n.#####.\n.#####.\n.#####.\n..###..\n.......\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_set_brush (p, LRG_PIXEL_BRUSH_CIRCLE, 3);
	lrg_pixel_painter_draw_line (p, 3, 3, 3, 3);
	assert_picture (doc, ".......\n.......\n...#...\n..###..\n...#...\n.......\n.......\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_set_brush (p, LRG_PIXEL_BRUSH_SQUARE, 2);
	lrg_pixel_painter_draw_line (p, 3, 3, 3, 3);
	assert_picture (doc, ".......\n.......\n..##...\n..##...\n.......\n.......\n.......\n");
}

static void
test_shapes (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (8, 6);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

	lrg_pixel_painter_draw_ellipse (p, 0, 0, 8, 6, FALSE);
	assert_picture (doc, "..####..\n.#....#.\n#......#\n#......#\n.#....#.\n..####..\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_draw_ellipse (p, 1, 0, 5, 5, TRUE);
	assert_picture (doc, "..###...\n.#####..\n.#####..\n.#####..\n..###...\n........\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_draw_ellipse (p, 1, 1, 1, 1, FALSE);
	lrg_pixel_painter_draw_rectangle (p, 3, 1, 4, 4, FALSE);
	assert_picture (doc, "........\n.#.####.\n...#..#.\n...#..#.\n...####.\n........\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_draw_rectangle (p, 5, 4, 100, 100, TRUE);
	assert_picture (doc, "........\n.#......\n........\n........\n.....###\n.....###\n");
}

static void
test_ellipse_symmetry (void)
{
	gint w;
	gint h;

	for (h = 1; h <= 17; h++)
		for (w = 1; w <= 17; w++)
		{
			g_autoptr(LrgImageDocument) doc = lrg_image_document_new (w, h);
			g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
			const guint8 *px;
			gboolean left = FALSE;
			gboolean top = FALSE;
			gint i;

			lrg_pixel_painter_draw_ellipse (p, 0, 0, w, h, FALSE);
			px = grl_image_get_pixels (lrg_image_document_flatten (doc), NULL);
			for (i = 0; i < w * h; i++)
			{
				gint x = i % w;
				gint y = i / w;

				g_assert_cmpuint (px[i * 4 + 3], ==, px[(y * w + w - 1 - x) * 4 + 3]);
				g_assert_cmpuint (px[i * 4 + 3], ==, px[((h - 1 - y) * w + x) * 4 + 3]);
				left = left || (x == 0 && px[i * 4 + 3] != 0);
				top = top || (y == 0 && px[i * 4 + 3] != 0);
			}
			g_assert_true (left && top);
			/* closed: a flood from the middle does not get out */
			if (w >= 5 && h >= 5)
			{
				GrlColor c;

				lrg_pixel_painter_set_color (p, &RED);
				lrg_pixel_painter_fill (p, w / 2, h / 2, 0.0f, TRUE);
				g_assert_true (lrg_image_document_get_pixel (doc, 0, 0, &c));
				g_assert_cmpuint (c.r, ==, 0);
			}
		}
}

static void
test_fill (void)
{
	g_autoptr(GrlImage) image = from_text ("..#..\n..#..\n###..\n.....\n");
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new_from_image (image);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

	lrg_pixel_painter_set_color (p, &RED);
	g_assert_true (lrg_pixel_painter_fill (p, 0, 0, 0.0f, TRUE));
	assert_picture (doc, "rr#..\nrr#..\n###..\n.....\n");
	lrg_image_document_undo (doc);
	g_assert_true (lrg_pixel_painter_fill (p, 0, 0, 0.0f, FALSE));
	assert_picture (doc, "rr#rr\nrr#rr\n###rr\nrrrrr\n");
	lrg_image_document_undo (doc);
	/* tiled: the corner reaches the rest around the edges */
	lrg_pixel_painter_set_tiled (p, TRUE, TRUE);
	g_assert_true (lrg_pixel_painter_fill (p, 0, 0, 0.0f, TRUE));
	assert_picture (doc, "rr#rr\nrr#rr\n###rr\nrrrrr\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_set_tiled (p, FALSE, FALSE);
	/* outside: nothing happens, and no undo step is left */
	while (lrg_image_document_undo (doc))
		;
	g_assert_false (lrg_pixel_painter_fill (p, -1, 0, 0.0f, TRUE));
	g_assert_false (lrg_image_document_can_undo (doc));
}

static void
test_mirror_and_tiled (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (6, 6);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

	lrg_pixel_painter_set_mirror (p, LRG_PIXEL_MIRROR_HORIZONTAL | LRG_PIXEL_MIRROR_VERTICAL);
	lrg_pixel_painter_draw_line (p, 1, 0, 2, 0);
	assert_picture (doc, ".####.\n......\n......\n......\n......\n.####.\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_set_mirror (p, LRG_PIXEL_MIRROR_HORIZONTAL | LRG_PIXEL_MIRROR_VERTICAL
	                              | LRG_PIXEL_MIRROR_DIAGONAL);
	lrg_pixel_painter_draw_line (p, 1, 0, 1, 0);
	assert_picture (doc, ".#..#.\n#....#\n......\n......\n#....#\n.#..#.\n");
	lrg_image_document_undo (doc);
	/* an axis through the middle of column 2 */
	lrg_pixel_painter_set_mirror (p, LRG_PIXEL_MIRROR_HORIZONTAL);
	lrg_pixel_painter_set_mirror_center (p, 2.5f, 0.0f);
	lrg_pixel_painter_draw_line (p, 0, 0, 2, 0);
	assert_picture (doc, "#####.\n......\n......\n......\n......\n......\n");
	lrg_image_document_undo (doc);

	lrg_pixel_painter_set_mirror (p, LRG_PIXEL_MIRROR_NONE);
	lrg_pixel_painter_set_tiled (p, TRUE, FALSE);
	lrg_pixel_painter_draw_line (p, 4, 1, 7, 1);
	lrg_pixel_painter_draw_line (p, -8, 6, -8, 6);
	assert_picture (doc, "......\n##..##\n......\n......\n......\n......\n");
}

static void
test_inks (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (5, 1);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	GrlColor dark = { 60, 60, 60, 255 };
	g_autoptr(LrgPalette) ramp = lrg_palette_new_blend (&INK, &WHITE, 5);
	GrlColor half = { 255, 0, 0, 128 };
	GrlColor want;
	GrlColor c;

	/* shading: once per stroke, however often a pixel is passed */
	lrg_palette_get_color (ramp, 1, &dark);
	lrg_image_document_fill_active (doc, &dark);
	lrg_pixel_painter_set_ink (p, LRG_PIXEL_INK_SHADE);
	lrg_pixel_painter_set_shading (p, ramp, 1);
	lrg_pixel_painter_stroke_begin (p, 0, 0);
	lrg_pixel_painter_stroke_to (p, 2, 0);
	lrg_pixel_painter_stroke_to (p, 0, 0);
	lrg_pixel_painter_stroke_end (p);
	lrg_palette_get_color (ramp, 2, &want);
	lrg_image_document_get_pixel (doc, 1, 0, &c);
	g_assert_cmpuint (c.r, ==, want.r);
	lrg_image_document_get_pixel (doc, 3, 0, &c);
	g_assert_cmpuint (c.r, ==, dark.r);

	lrg_pixel_painter_set_ink (p, LRG_PIXEL_INK_ERASE);
	lrg_pixel_painter_draw_line (p, 4, 0, 4, 0);
	lrg_image_document_get_pixel (doc, 4, 0, &c);
	g_assert_cmpuint (c.a, ==, 0);

	lrg_image_document_fill_active (doc, &INK);
	lrg_pixel_painter_draw_line (p, 4, 0, 4, 0);
	lrg_pixel_painter_set_color (p, &half);
	lrg_pixel_painter_set_ink (p, LRG_PIXEL_INK_OVER);
	lrg_pixel_painter_draw_line (p, 0, 0, 0, 0);
	lrg_pixel_painter_draw_line (p, 4, 0, 4, 0);
	lrg_image_document_get_pixel (doc, 0, 0, &c);
	g_assert_cmpuint (c.r, ==, 128);
	g_assert_cmpuint (c.a, ==, 255);
	lrg_image_document_get_pixel (doc, 4, 0, &c);
	g_assert_cmpuint (c.r, ==, 255);
	g_assert_cmpuint (c.a, ==, 128);
	lrg_pixel_painter_set_ink (p, LRG_PIXEL_INK_REPLACE);
	lrg_pixel_painter_draw_line (p, 0, 0, 0, 0);
	lrg_image_document_get_pixel (doc, 0, 0, &c);
	g_assert_cmpuint (c.a, ==, 128);

	lrg_image_document_fill_active (doc, NULL);
	lrg_pixel_painter_set_color (p, &RED);
	lrg_pixel_painter_set_ink (p, LRG_PIXEL_INK_LOCK_ALPHA);
	lrg_pixel_painter_draw_line (p, 0, 0, 4, 0);
	assert_picture (doc, ".....\n");
}

static void
test_gradient (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (64, 16);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	GrlColor two[2];
	g_autoptr(LrgPalette) colors = NULL;
	static const LrgPixelDither methods[] = {
		LRG_PIXEL_DITHER_NONE, LRG_PIXEL_DITHER_BAYER_4, LRG_PIXEL_DITHER_FLOYD_STEINBERG
	};
	guint m;

	two[0] = INK;
	two[1] = WHITE;
	colors = lrg_palette_new_from_colors (NULL, two, 2);
	for (m = 0; m < G_N_ELEMENTS (methods); m++)
	{
		const guint8 *px;
		guint white[4] = { 0, 0, 0, 0 };
		gint i;

		g_assert_true (lrg_pixel_painter_draw_gradient (p, LRG_PIXEL_GRADIENT_LINEAR, colors,
		                                                0, 0, 63, 0, methods[m]));
		px = grl_image_get_pixels (lrg_image_document_flatten (doc), NULL);
		for (i = 0; i < 64 * 16; i++)
		{
			g_assert_true (px[i * 4] == 0 || px[i * 4] == 255);
			white[(i % 64) / 16] += px[i * 4] == 255;
		}
		if (methods[m] == LRG_PIXEL_DITHER_NONE)
		{
			g_assert_cmpuint (white[1], ==, 0);
			g_assert_cmpuint (white[2], ==, 256);
		}
		else
		{
			/* the density follows the gradient: 1/8, 3/8, 5/8, 7/8 */
			g_assert_cmpuint (ABS ((gint) white[0] - 32), <, 12);
			g_assert_cmpuint (ABS ((gint) white[1] - 96), <, 12);
			g_assert_cmpuint (ABS ((gint) white[2] - 160), <, 12);
			g_assert_cmpuint (ABS ((gint) white[3] - 224), <, 12);
		}
	}
	/* only inside the selection */
	lrg_image_document_fill_active (doc, &RED);
	lrg_pixel_selection_select_rectangle (lrg_pixel_painter_get_selection (p), 0, 0, 1, 16,
	                                      LRG_PIXEL_SELECTION_REPLACE);
	lrg_pixel_painter_draw_gradient (p, LRG_PIXEL_GRADIENT_RADIAL, colors, 0, 0, 200, 0,
	                                 LRG_PIXEL_DITHER_NONE);
	{
		GrlColor c;

		lrg_image_document_get_pixel (doc, 0, 3, &c);
		g_assert_cmpuint (c.r, ==, 0);
		lrg_image_document_get_pixel (doc, 1, 3, &c);
		g_assert_cmpuint (c.r, ==, 255);
	}
}

static gchar *
selection_text (const LrgPixelSelection *s)
{
	GString *out = g_string_new (NULL);
	gint x;
	gint y;

	for (y = 0; y < lrg_pixel_selection_get_height (s); y++)
	{
		for (x = 0; x < lrg_pixel_selection_get_width (s); x++)
			g_string_append_c (out, lrg_pixel_selection_contains (s, x, y) ? 'x' : '.');
		g_string_append_c (out, '\n');
	}
	return g_string_free (out, FALSE);
}

static void
assert_selection (const LrgPixelSelection *s, const gchar *want)
{
	g_autofree gchar *got = selection_text (s);

	g_assert_cmpstr (got, ==, want);
}

static void
test_selection (void)
{
	g_autoptr(LrgPixelSelection) s = lrg_pixel_selection_new (6, 5);
	static const gint triangle[] = { 0, 0, 4, 0, 0, 4 };
	static const gint outside[] = { -50, -50, 50, -50, 50, 50, -50, 50 };
	gint x;
	gint y;
	gint w;
	gint h;

	g_assert_false (lrg_pixel_selection_get_bounds (s, &x, &y, &w, &h));
	lrg_pixel_selection_select_rectangle (s, 1, 1, 3, 2, LRG_PIXEL_SELECTION_REPLACE);
	lrg_pixel_selection_select_rectangle (s, 3, 2, 100, 100, LRG_PIXEL_SELECTION_ADD);
	assert_selection (s, "......\n.xxx..\n.xxxxx\n...xxx\n...xxx\n");
	lrg_pixel_selection_select_rectangle (s, 0, 0, 2, 9, LRG_PIXEL_SELECTION_SUBTRACT);
	lrg_pixel_selection_select_rectangle (s, 0, 0, 4, 4, LRG_PIXEL_SELECTION_INTERSECT);
	assert_selection (s, "......\n..xx..\n..xx..\n...x..\n......\n");
	g_assert_true (lrg_pixel_selection_get_bounds (s, &x, &y, &w, &h));
	g_assert_cmpint (x, ==, 2);
	g_assert_cmpint (y, ==, 1);
	g_assert_cmpint (w, ==, 2);
	g_assert_cmpint (h, ==, 3);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 5);
	lrg_pixel_selection_expand (s, 1);
	assert_selection (s, "..xx..\n.xxxx.\n.xxxx.\n..xxx.\n...x..\n");
	lrg_pixel_selection_translate (s, 2, -1);
	assert_selection (s, "...xxx\n...xxx\n....xx\n.....x\n......\n");
	lrg_pixel_selection_select_lasso (s, triangle, G_N_ELEMENTS (triangle),
	                                  LRG_PIXEL_SELECTION_REPLACE);
	assert_selection (s, "xxxxx.\nxxxx..\nxxx...\nxx....\nx.....\n");
	lrg_pixel_selection_expand (s, -1);
	assert_selection (s, "xxxx..\nxxx...\nxx....\nx.....\n......\n");
	lrg_pixel_selection_invert (s);
	g_assert_false (lrg_pixel_selection_contains (s, 0, 0));
	lrg_pixel_selection_select_lasso (s, outside, G_N_ELEMENTS (outside),
	                                  LRG_PIXEL_SELECTION_REPLACE);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 30);
	lrg_pixel_selection_translate (s, G_MAXINT, G_MININT);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 0);
}

static void
test_extremes (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 3);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	g_autoptr(LrgPixelSelection) s = lrg_pixel_selection_new (4, 3);

	/* rectangles whose far side does not fit an integer */
	lrg_pixel_selection_select_rectangle (s, G_MININT, 0, -5, 3, LRG_PIXEL_SELECTION_REPLACE);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 0);
	lrg_pixel_selection_select_rectangle (s, 0, G_MININT, 4, G_MININT, LRG_PIXEL_SELECTION_REPLACE);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 0);
	lrg_pixel_selection_select_rectangle (s, 1, 1, G_MAXINT, G_MAXINT, LRG_PIXEL_SELECTION_REPLACE);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 6);
	lrg_pixel_selection_expand (s, G_MAXINT);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 12);
	lrg_pixel_selection_set_pixel (s, 0, 0, FALSE);
	lrg_pixel_selection_expand (s, G_MININT);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 0);

	/* a wide line from far away only costs what is on the canvas */
	lrg_pixel_painter_set_color (p, &RED);
	lrg_pixel_painter_set_brush (p, LRG_PIXEL_BRUSH_SQUARE, 256);
	g_assert_true (lrg_pixel_painter_draw_line (p, G_MININT, 1, G_MAXINT, 1));
	assert_picture (doc, "rrrr\nrrrr\nrrrr\n");
}

/* leaving out what cannot show must not leave out anything that does: a
 * filled shape is compared with the symmetry and tiling worked out here */
static void
test_reach (void)
{
	GRand *rand = g_rand_new_with_seed (11);
	guint round;

	for (round = 0; round < 400; round++)
	{
		g_autoptr(LrgImageDocument) one = lrg_image_document_new (7, 5);
		g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (one);
		gchar want[] = ".......\n.......\n.......\n.......\n.......\n";
		gint c[2] = { 7, 5 };           /* the axes, times two */
		gint x0 = g_rand_int_range (rand, -20, 20);
		gint y0 = g_rand_int_range (rand, -20, 20);
		gint w = g_rand_int_range (rand, 1, 9);
		gint h = g_rand_int_range (rand, 1, 9);
		gint x;
		gint y;

		lrg_pixel_painter_set_mirror (p, (LrgPixelMirror) (round % 8));
		lrg_pixel_painter_set_tiled (p, (round & 8) != 0, (round & 16) != 0);
		if ((round & 32) != 0)
		{
			c[0] = g_rand_int_range (rand, -20, 20);
			c[1] = g_rand_int_range (rand, -20, 20);
			lrg_pixel_painter_set_mirror_center (p, (gfloat) c[0] * 0.5f, (gfloat) c[1] * 0.5f);
		}
		lrg_pixel_painter_draw_rectangle (p, x0, y0, w, h, TRUE);
		for (y = y0; y < y0 + h; y++)
			for (x = x0; x < x0 + w; x++)
			{
				gint image;

				for (image = 0; image < 8; image++)
				{
					gint at[2] = { x, y };

					if ((image & ~(round % 8)) != 0)
						continue;
					if ((image & 1) != 0)
						at[0] = c[0] - 1 - at[0];
					if ((image & 2) != 0)
						at[1] = c[1] - 1 - at[1];
					if ((image & 4) != 0)
					{
						gint shift = (c[0] - c[1]) / 2;
						gint swap = at[0];

						at[0] = at[1] + shift;
						at[1] = swap - shift;
					}
					if ((round & 8) != 0)
						at[0] = ((at[0] % 7) + 7) % 7;
					if ((round & 16) != 0)
						at[1] = ((at[1] % 5) + 5) % 5;
					if (at[0] >= 0 && at[1] >= 0 && at[0] < 7 && at[1] < 5)
						want[at[1] * 8 + at[0]] = '#';
				}
			}
		assert_picture (one, want);
	}
	g_rand_free (rand);
}

/* huge shapes cost what is visible of them, whatever the symmetry */
static void
test_huge_shapes (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 3);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

	lrg_pixel_painter_set_mirror (p, LRG_PIXEL_MIRROR_HORIZONTAL | LRG_PIXEL_MIRROR_VERTICAL
	                              | LRG_PIXEL_MIRROR_DIAGONAL);
	g_assert_true (lrg_pixel_painter_draw_rectangle (p, -30000, -30000, 65536, 65536, TRUE));
	assert_picture (doc, "####\n####\n####\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_set_brush (p, LRG_PIXEL_BRUSH_SQUARE, 256);
	g_assert_true (lrg_pixel_painter_draw_line (p, G_MININT, 1, G_MAXINT, 1));
	assert_picture (doc, "####\n####\n####\n");
	lrg_image_document_undo (doc);
	lrg_pixel_painter_set_mirror (p, LRG_PIXEL_MIRROR_HORIZONTAL);
	lrg_pixel_painter_set_tiled (p, TRUE, TRUE);
	g_assert_true (lrg_pixel_painter_draw_ellipse (p, -30000, -30000, 65536, 65536, TRUE));
	assert_picture (doc, "####\n####\n####\n");
}

static void
test_set_selection (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 3);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	g_autoptr(LrgPixelSelection) s = lrg_pixel_selection_new (4, 3);

	lrg_pixel_selection_select_rectangle (s, 1, 1, 2, 1, LRG_PIXEL_SELECTION_REPLACE);
	lrg_pixel_painter_set_selection (p, s);
	lrg_pixel_selection_clear (s);
	/* the painter's own is allowed too */
	lrg_pixel_painter_set_selection (p, lrg_pixel_painter_get_selection (p));
	lrg_pixel_painter_set_color (p, &RED);
	lrg_pixel_painter_draw_rectangle (p, 0, 0, 4, 3, TRUE);
	assert_picture (doc, "....\n.rr.\n....\n");
	lrg_pixel_painter_set_selection (p, NULL);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (lrg_pixel_painter_get_selection (p)), ==, 0);
}

static void
test_wand (void)
{
	g_autoptr(GrlImage) image = from_text ("r.rr\nr.rr\n...r\n");
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new_from_image (image);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	LrgPixelSelection *s = lrg_pixel_painter_get_selection (p);

	lrg_pixel_painter_select_wand (p, 2, 0, 0.0f, TRUE, LRG_PIXEL_SELECTION_REPLACE);
	s = lrg_pixel_painter_get_selection (p);
	assert_selection (s, "..xx\n..xx\n...x\n");
	lrg_pixel_painter_select_wand (p, 2, 0, 0.0f, FALSE, LRG_PIXEL_SELECTION_REPLACE);
	s = lrg_pixel_painter_get_selection (p);
	assert_selection (s, "x.xx\nx.xx\n...x\n");
	/* adding keeps what was there; tools stay inside */
	lrg_pixel_painter_select_wand (p, 0, 0, 0.0f, TRUE, LRG_PIXEL_SELECTION_REPLACE);
	lrg_pixel_painter_select_wand (p, 1, 2, 0.0f, TRUE, LRG_PIXEL_SELECTION_ADD);
	lrg_pixel_painter_set_color (p, &GREEN);
	lrg_pixel_painter_draw_rectangle (p, 0, 0, 4, 3, TRUE);
	assert_picture (doc, "ggrr\nggrr\ngggr\n");
}

static void
test_move (void)
{
	g_autoptr(GrlImage) image = from_text ("r#..\ngg..\n....\n....\n");
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new_from_image (image);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	g_autoptr(GrlImage) copy = NULL;

	lrg_pixel_selection_select_rectangle (lrg_pixel_painter_get_selection (p), 0, 0, 2, 2,
	                                      LRG_PIXEL_SELECTION_REPLACE);
	copy = lrg_pixel_painter_copy_selection (p);
	assert_image (copy, "r#\ngg\n");
	g_assert_true (lrg_pixel_painter_flip_selection (p, TRUE));
	assert_picture (doc, "#r..\ngg..\n....\n....\n");
	lrg_pixel_painter_flip_selection (p, FALSE);
	assert_picture (doc, "gg..\n#r..\n....\n....\n");
	lrg_pixel_painter_rotate_selection (p, 90.0);
	assert_picture (doc, "#g..\nrg..\n....\n....\n");
	lrg_pixel_painter_move_selection (p, 1, 2, FALSE);
	assert_picture (doc, "....\n....\n.#g.\n.rg.\n");
	assert_selection (lrg_pixel_painter_get_selection (p), "....\n....\n.xx.\n.xx.\n");
	lrg_pixel_painter_move_selection (p, 1, -2, TRUE);
	assert_picture (doc, "..#g\n..rg\n.#g.\n.rg.\n");
	lrg_pixel_painter_delete_selection (p);
	assert_picture (doc, "....\n....\n.#g.\n.rg.\n");
	lrg_pixel_painter_paste (p, copy, 3, 0);
	assert_picture (doc, "...r\n...g\n.#g.\n.rg.\n");
	assert_selection (lrg_pixel_painter_get_selection (p), "...x\n...x\n....\n....\n");
	/* everything moves with nothing selected, around the edges when tiled */
	lrg_pixel_selection_clear (lrg_pixel_painter_get_selection (p));
	lrg_pixel_painter_set_tiled (p, TRUE, TRUE);
	lrg_pixel_painter_move_selection (p, 1, 1, FALSE);
	assert_picture (doc, "..rg\nr...\ng...\n..#g\n");
}

static void
test_layers (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 2);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	g_autoptr(GrlImage) patch = grl_image_new_color (2, 1, &RED);
	guint index;

	/* document coordinates on a layer with an offset */
	index = lrg_image_document_add_layer_for_image (doc, patch, "Patch");
	lrg_image_layer_set_offset (lrg_image_document_get_layer (doc, index), 1, 1);
	lrg_pixel_painter_draw_line (p, 0, 1, 1, 1);
	assert_picture (doc, "....\n.#r.\n");
	lrg_image_layer_set_locked (lrg_image_document_get_layer (doc, index), TRUE);
	g_assert_false (lrg_pixel_painter_draw_line (p, 0, 1, 3, 1));
	g_assert_false (lrg_pixel_painter_stroke_begin (p, 0, 0));
	lrg_image_document_set_active_index (doc, 0);
	g_assert_true (lrg_pixel_painter_draw_line (p, 0, 0, 3, 0));
	assert_picture (doc, "####\n.#r.\n");
	/* undo in the middle of a stroke ends it instead of drawing into freed
	 * pixels */
	g_assert_true (lrg_pixel_painter_stroke_begin (p, 0, 1));
	lrg_image_document_undo (doc);
	lrg_pixel_painter_stroke_to (p, 3, 1);
	lrg_pixel_painter_stroke_end (p);
	assert_picture (doc, "####\n.#r.\n");
	/* the composite follows a larger canvas */
	lrg_image_document_resize (doc, 40, 20, TRUE);
	g_assert_cmpint (grl_image_get_width (lrg_image_document_flatten (doc)), ==, 40);
}

static void
test_scale (void)
{
	g_autoptr(GrlImage) image = from_text ("....\n.##.\n..##\n....\n");
	g_autoptr(GrlImage) two = lrg_pixel_scale (image, LRG_PIXEL_SCALER_SCALEX, 2);
	g_autoptr(GrlImage) three = lrg_pixel_scale (image, LRG_PIXEL_SCALER_SCALEX, 3);
	g_autoptr(GrlImage) near = lrg_pixel_scale (image, LRG_PIXEL_SCALER_NEAREST, 5);
	g_autoptr(GrlImage) sharp = lrg_pixel_scale (image, LRG_PIXEL_SCALER_XBR_SHARP, 4);
	g_autoptr(GrlImage) soft = lrg_pixel_scale (image, LRG_PIXEL_SCALER_XBR, 2);
	g_autofree gchar *text = NULL;

	/* worked out by hand from the Scale2x rule: B != H and D != F */
	assert_image (two,
	              "........\n........\n..###...\n..#####.\n...#####\n.....###\n........\n........\n");
	g_assert_cmpint (grl_image_get_width (three), ==, 12);
	g_assert_cmpint (grl_image_get_width (near), ==, 20);
	g_assert_cmpint (grl_image_get_width (sharp), ==, 16);
	g_assert_cmpint (grl_image_get_width (soft), ==, 8);
	/* no new colours from the sharp ones */
	text = as_text (sharp);
	g_assert_null (strchr (text, '?'));
	g_assert_null (lrg_pixel_scale (image, LRG_PIXEL_SCALER_SCALEX, 5));
	g_assert_null (lrg_pixel_scale (image, LRG_PIXEL_SCALER_XBR, 3));
	{
		/* 22400 x 22400: each side fits, two gigabytes do not */
		GrlColor clear = { 0, 0, 0, 0 };
		g_autoptr(GrlImage) wide = grl_image_new_color (700, 700, &clear);

		g_assert_null (lrg_pixel_scale (wide, LRG_PIXEL_SCALER_NEAREST, 32));
	}
	g_assert_null (lrg_pixel_scale (image, LRG_PIXEL_SCALER_NEAREST, 0));
	/* a flat image stays flat */
	{
		g_autoptr(GrlImage) flat = grl_image_new_color (3, 3, &RED);
		g_autoptr(GrlImage) big = lrg_pixel_scale (flat, LRG_PIXEL_SCALER_XBR, 2);

		assert_image (big, "rrrrrr\nrrrrrr\nrrrrrr\nrrrrrr\nrrrrrr\nrrrrrr\n");
	}
}

static void
test_rotate (void)
{
	g_autoptr(GrlImage) image = from_text ("r#.\n..g\n");
	g_autoptr(GrlImage) q1 = lrg_pixel_rotate (image, 90.0, TRUE);
	g_autoptr(GrlImage) q2 = lrg_pixel_rotate (image, -180.0, TRUE);
	g_autoptr(GrlImage) q3 = lrg_pixel_rotate (image, 270.0, TRUE);
	g_autoptr(GrlImage) q4 = lrg_pixel_rotate (image, 720.0, TRUE);
	GrlColor ink = INK;
	g_autoptr(GrlImage) block = grl_image_new_color (16, 16, &ink);
	g_autoptr(GrlImage) turned = lrg_pixel_rotate (block, 30.0, TRUE);
	g_autofree gchar *text = NULL;
	guint count = 0;
	const gchar *c;

	assert_image (q1, ".r\n.#\ng.\n");
	assert_image (q2, "g..\n.#r\n");
	assert_image (q3, ".g\n#.\nr.\n");
	assert_image (q4, "r#.\n..g\n");
	/* the area is kept, no colours appear */
	text = as_text (turned);
	for (c = text; *c != '\0'; c++)
	{
		g_assert_cmpint (*c, !=, '?');
		count += *c == '#';
	}
	g_assert_cmpuint (count, >, 245);
	g_assert_cmpuint (count, <, 267);
}

static void
test_selection_shapes (void)
{
	g_autoptr(GrlImage) image = from_text ("r.rr\nr.rr\n...r\n");
	g_autoptr(LrgPixelSelection) s = lrg_pixel_selection_new (4, 3);
	LrgPixelSelection *copy;

	lrg_pixel_selection_select_opaque (s, image, LRG_PIXEL_SELECTION_REPLACE);
	assert_selection (s, "x.xx\nx.xx\n...x\n");
	lrg_pixel_selection_select_wand (s, image, 0, 0, 0.0f, TRUE, LRG_PIXEL_SELECTION_SUBTRACT);
	assert_selection (s, "..xx\n..xx\n...x\n");
	/* a copy is on its own */
	copy = lrg_pixel_selection_copy (s);
	lrg_pixel_selection_select_all (s);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 12);
	assert_selection (copy, "..xx\n..xx\n...x\n");
	lrg_pixel_selection_free (copy);
}

static void
test_settings (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 1);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	GrlColor color;

	g_assert_true (lrg_pixel_painter_get_document (p) == doc);
	lrg_pixel_painter_set_color (p, &GREEN);
	lrg_pixel_painter_get_color (p, &color);
	g_assert_cmpmem (&color, sizeof color, &GREEN, sizeof GREEN);
	lrg_pixel_painter_set_ink (p, LRG_PIXEL_INK_REPLACE);
	g_assert_cmpint (lrg_pixel_painter_get_ink (p), ==, LRG_PIXEL_INK_REPLACE);

	/* without automatic steps the caller makes them */
	lrg_pixel_painter_set_auto_undo (p, FALSE);
	lrg_pixel_painter_draw_line (p, 0, 0, 1, 0);
	assert_picture (doc, "gg..\n");
	g_assert_false (lrg_image_document_can_undo (doc));
	lrg_pixel_painter_set_auto_undo (p, TRUE);
	lrg_pixel_painter_draw_line (p, 2, 0, 3, 0);
	g_assert_true (lrg_image_document_can_undo (doc));
	lrg_image_document_undo (doc);
	assert_picture (doc, "gg..\n");
}

/* a selection that was moved away is not the same as none */
static void
test_selection_gone (void)
{
	const gchar *const picture = "rg..\n#w..\n....\n...r\n";
	g_autoptr(GrlImage) image = from_text (picture);
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new_from_image (image);
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
	g_autoptr(LrgPalette) reds = lrg_palette_new ("reds");
	LrgPixelSelection *s = lrg_pixel_painter_get_selection (p);

	lrg_palette_add_color (reds, &RED, NULL);
	lrg_pixel_selection_select_rectangle (s, 0, 0, 2, 2, LRG_PIXEL_SELECTION_REPLACE);
	g_assert_true (lrg_pixel_painter_move_selection (p, 40, 0, TRUE));
	assert_picture (doc, picture);
	g_assert_cmpuint (lrg_pixel_selection_get_n_pixels (s), ==, 0);
	g_assert_true (lrg_pixel_painter_delete_selection (p));
	assert_picture (doc, picture);
	lrg_pixel_painter_flip_selection (p, TRUE);
	lrg_pixel_painter_rotate_selection (p, 90.0);
	lrg_pixel_painter_move_selection (p, 1, 1, FALSE);
	lrg_pixel_painter_draw_gradient (p, LRG_PIXEL_GRADIENT_LINEAR, reds, 0, 0, 3, 3, LRG_PIXEL_DITHER_NONE);
	assert_picture (doc, picture);
	g_assert_null (lrg_pixel_painter_copy_selection (p));

	/* a copy of it says the same */
	{
		g_autoptr(LrgPixelSelection) copy = lrg_pixel_selection_copy (s);

		lrg_pixel_painter_set_selection (p, copy);
		s = lrg_pixel_painter_get_selection (p);
		lrg_pixel_painter_delete_selection (p);
		assert_picture (doc, picture);
	}

	/* as does one that was moved by itself */
	lrg_pixel_selection_select_all (s);
	lrg_pixel_selection_translate (s, 0, -4);
	lrg_pixel_painter_delete_selection (p);
	assert_picture (doc, picture);

	/* until it is cleared: then it is everything again */
	lrg_pixel_selection_clear (s);
	lrg_pixel_selection_translate (s, 0, -4);
	lrg_pixel_painter_delete_selection (p);
	assert_picture (doc, "....\n....\n....\n....\n");
}

/* Filled shapes leave out what cannot show or would only repeat; compared
 * with drawing them pixel by pixel. */
static void
test_filled_symmetry (void)
{
	GRand *rand = g_rand_new_with_seed (11);
	guint i;

	for (i = 0; i < 600; i++)
	{
		gint cw = g_rand_int_range (rand, 1, 9);
		gint ch = g_rand_int_range (rand, 1, 9);
		LrgPixelMirror mirror = (LrgPixelMirror) g_rand_int_range (rand, 0, 8);
		gboolean tiled_x = g_rand_boolean (rand);
		gboolean tiled_y = g_rand_boolean (rand);
		gint x = g_rand_int_range (rand, -20, 20);
		gint y = g_rand_int_range (rand, -20, 20);
		gint w = g_rand_int_range (rand, 1, 30);
		gint h = g_rand_int_range (rand, 1, 30);
		g_autofree gchar *want = NULL;
		guint pass;

		for (pass = 0; pass < 2; pass++)
		{
			g_autoptr(LrgImageDocument) doc = lrg_image_document_new (cw, ch);
			g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);
			gint k;

			lrg_pixel_painter_set_mirror (p, mirror);
			lrg_pixel_painter_set_tiled (p, tiled_x, tiled_y);
			if (pass == 0)
			{
				for (k = 0; k < h; k++)
					lrg_pixel_painter_draw_line (p, x, y + k, x + w - 1, y + k);
				want = as_text (lrg_image_document_flatten (doc));
				continue;
			}
			lrg_pixel_painter_draw_rectangle (p, x, y, w, h, TRUE);
			g_test_message ("%dx%d, mirror %d, tiled %d %d, %d %d %d %d", cw, ch, (gint) mirror, tiled_x, tiled_y,
			                x, y, w, h);
			assert_picture (doc, want);
		}
	}
	g_rand_free (rand);
	/* and a huge one takes no time: all of it would be 4 billion pixels */
	{
		g_autoptr(LrgImageDocument) doc = lrg_image_document_new (3, 2);
		g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (doc);

		lrg_pixel_painter_set_mirror (p, LRG_PIXEL_MIRROR_DIAGONAL);
		lrg_pixel_painter_set_tiled (p, TRUE, TRUE);
		lrg_pixel_painter_draw_rectangle (p, -30000, -30000, 65536, 65536, TRUE);
		assert_picture (doc, "###\n###\n");
	}
}

int
main (int argc, char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/pixel-painter/stroke", test_stroke);
	g_test_add_func ("/pixel-painter/pixel-perfect-restores", test_pixel_perfect_restores);
	g_test_add_func ("/pixel-painter/brush", test_brush);
	g_test_add_func ("/pixel-painter/shapes", test_shapes);
	g_test_add_func ("/pixel-painter/ellipse-symmetry", test_ellipse_symmetry);
	g_test_add_func ("/pixel-painter/fill", test_fill);
	g_test_add_func ("/pixel-painter/mirror-and-tiled", test_mirror_and_tiled);
	g_test_add_func ("/pixel-painter/inks", test_inks);
	g_test_add_func ("/pixel-painter/gradient", test_gradient);
	g_test_add_func ("/pixel-painter/selection", test_selection);
	g_test_add_func ("/pixel-painter/extremes", test_extremes);
	g_test_add_func ("/pixel-painter/reach", test_reach);
	g_test_add_func ("/pixel-painter/huge-shapes", test_huge_shapes);
	g_test_add_func ("/pixel-painter/set-selection", test_set_selection);
	g_test_add_func ("/pixel-painter/wand", test_wand);
	g_test_add_func ("/pixel-painter/move", test_move);
	g_test_add_func ("/pixel-painter/layers", test_layers);
	g_test_add_func ("/pixel-painter/scale", test_scale);
	g_test_add_func ("/pixel-painter/rotate", test_rotate);
	g_test_add_func ("/pixel-painter/selection-shapes", test_selection_shapes);
	g_test_add_func ("/pixel-painter/settings", test_settings);
	g_test_add_func ("/pixel-painter/selection-gone", test_selection_gone);
	g_test_add_func ("/pixel-painter/filled-symmetry", test_filled_symmetry);

	return g_test_run ();
}
