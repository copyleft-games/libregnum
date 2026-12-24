/* test-palette.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPalette: files (round trips and malformed input), built-in palettes,
 * search, ramps, extraction and dithered remapping.  No display needed.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

static GrlColor
rgba (guint r, guint g, guint b, guint a)
{
	GrlColor c;

	c.r = (guint8) r;
	c.g = (guint8) g;
	c.b = (guint8) b;
	c.a = (guint8) a;
	return c;
}

static void
assert_color (LrgPalette *p, guint i, guint r, guint g, guint b, guint a)
{
	GrlColor c;

	g_assert_true (lrg_palette_get_color (p, i, &c));
	g_assert_cmpuint (c.r, ==, r);
	g_assert_cmpuint (c.g, ==, g);
	g_assert_cmpuint (c.b, ==, b);
	g_assert_cmpuint (c.a, ==, a);
}

static LrgPalette *
parse (const gchar *text, LrgPaletteFormat format, GError **error)
{
	g_autoptr(GBytes) bytes = g_bytes_new (text, strlen (text));

	return lrg_palette_new_from_bytes (bytes, format, error);
}

static void
test_colors (void)
{
	g_autoptr(LrgPalette) p = lrg_palette_new ("Test");
	g_autoptr(LrgPalette) copy = NULL;
	GrlColor red = rgba (255, 0, 0, 255);
	GrlColor clear = rgba (0, 0, 0, 0);
	GrlColor blue = rgba (0, 0, 255, 255);
	GrlColor pink = rgba (250, 40, 40, 255);

	g_assert_cmpint (lrg_palette_find_nearest (p, &red), ==, -1);
	g_assert_cmpint (lrg_palette_add_color (p, &clear, NULL), ==, 0);
	g_assert_cmpint (lrg_palette_add_color (p, &red, "Red"), ==, 1);
	g_assert_cmpint (lrg_palette_add_color (p, &blue, NULL), ==, 2);
	lrg_palette_set_transparent_index (p, 0);
	g_assert_cmpint (lrg_palette_find_color (p, &blue), ==, 2);
	g_assert_cmpint (lrg_palette_find_color (p, &pink), ==, -1);
	g_assert_cmpint (lrg_palette_find_nearest (p, &pink), ==, 1);
	g_assert_cmpint (lrg_palette_find_nearest (p, &clear), ==, 0);
	/* black is nearest to the transparent entry's colour, which is not used */
	clear.a = 255;
	g_assert_cmpint (lrg_palette_find_nearest (p, &clear), !=, 0);

	copy = lrg_palette_copy (p);
	g_assert_true (lrg_palette_remove_color (p, 0));
	g_assert_cmpint (lrg_palette_get_transparent_index (p), ==, -1);
	g_assert_cmpstr (lrg_palette_get_color_name (p, 0), ==, "Red");
	g_assert_cmpuint (lrg_palette_get_n_colors (copy), ==, 3);
	g_assert_cmpint (lrg_palette_get_transparent_index (copy), ==, 0);
	/* the cached search follows changes */
	g_assert_true (lrg_palette_set_color (p, 0, &blue));
	g_assert_true (lrg_palette_set_color (p, 1, &red));
	g_assert_cmpint (lrg_palette_find_nearest (p, &pink), ==, 1);
	g_assert_false (lrg_palette_set_color (p, 9, &red));
	g_assert_false (lrg_palette_remove_color (p, 9));
}

static void
test_builtin (void)
{
	const gchar * const *names = lrg_palette_list_builtin ();
	g_autoptr(GError) error = NULL;
	guint i;

	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgPalette) p = lrg_palette_new_builtin (names[i], &error);
		guint k;

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_palette_get_n_colors (p), >=, 2);
		/* no colour twice */
		for (k = 0; k < lrg_palette_get_n_colors (p); k++)
		{
			GrlColor c;

			lrg_palette_get_color (p, k, &c);
			g_assert_cmpint (lrg_palette_find_color (p, &c), ==, (gint) k);
			g_assert_cmpuint (c.a, ==, 255);
		}
	}
	g_assert_cmpuint (i, ==, 12);
	{
		g_autoptr(LrgPalette) p = lrg_palette_new_builtin ("studio32", NULL);
		g_autoptr(LrgPalette) ega = lrg_palette_new_builtin ("ega", NULL);

		g_assert_cmpuint (lrg_palette_get_n_colors (p), ==, 32);
		assert_color (p, 0, 0x0f, 0x0e, 0x18, 255);
		assert_color (p, 31, 0x2a, 0xd7, 0xd7, 255);
		g_assert_cmpuint (lrg_palette_get_n_colors (ega), ==, 64);
		assert_color (ega, 20, 0xaa, 0x55, 0x00, 255);     /* brown */
	}
	g_assert_null (lrg_palette_new_builtin ("nope", &error));
	g_assert_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_UNKNOWN);
}

static void
test_round_trips (void)
{
	static const LrgPaletteFormat formats[] = {
		LRG_PALETTE_FORMAT_GPL, LRG_PALETTE_FORMAT_JASC, LRG_PALETTE_FORMAT_RIFF,
		LRG_PALETTE_FORMAT_HEX, LRG_PALETTE_FORMAT_ACT
	};
	g_autoptr(LrgPalette) p = lrg_palette_new_builtin ("studio32", NULL);
	guint i;

	lrg_palette_set_color_name (p, 3, "Slate\nblue");
	for (i = 0; i < G_N_ELEMENTS (formats); i++)
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) bytes = lrg_palette_to_bytes (p, formats[i], &error);
		g_autoptr(LrgPalette) back = NULL;
		guint k;

		g_assert_no_error (error);
		back = lrg_palette_new_from_bytes (bytes, LRG_PALETTE_FORMAT_AUTO, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_palette_get_n_colors (back), ==, 32);
		for (k = 0; k < 32; k++)
		{
			GrlColor c;

			lrg_palette_get_color (p, k, &c);
			assert_color (back, k, c.r, c.g, c.b, 255);
		}
		if (formats[i] == LRG_PALETTE_FORMAT_GPL)
		{
			g_assert_cmpstr (lrg_palette_get_name (back), ==, "studio32");
			g_assert_cmpuint (lrg_palette_get_columns (back), ==, 8);
			g_assert_cmpstr (lrg_palette_get_color_name (back, 3), ==, "Slate blue");
			g_assert_null (lrg_palette_get_color_name (back, 4));
		}
	}
	/* alpha and the transparent index */
	{
		GrlColor half = rgba (1, 2, 3, 128);
		g_autoptr(GBytes) hex = NULL;
		g_autoptr(GBytes) gpl = NULL;
		g_autoptr(GBytes) act = NULL;
		g_autoptr(LrgPalette) back = NULL;
		g_autoptr(LrgPalette) back_gpl = NULL;
		g_autoptr(LrgPalette) back_act = NULL;

		lrg_palette_set_color (p, 5, &half);
		lrg_palette_set_transparent_index (p, 7);
		hex = lrg_palette_to_bytes (p, LRG_PALETTE_FORMAT_HEX, NULL);
		back = lrg_palette_new_from_bytes (hex, LRG_PALETTE_FORMAT_HEX, NULL);
		assert_color (back, 5, 1, 2, 3, 128);
		assert_color (back, 0, 0x0f, 0x0e, 0x18, 255);
		gpl = lrg_palette_to_bytes (p, LRG_PALETTE_FORMAT_GPL, NULL);
		back_gpl = lrg_palette_new_from_bytes (gpl, LRG_PALETTE_FORMAT_AUTO, NULL);
		assert_color (back_gpl, 5, 1, 2, 3, 128);
		act = lrg_palette_to_bytes (p, LRG_PALETTE_FORMAT_ACT, NULL);
		back_act = lrg_palette_new_from_bytes (act, LRG_PALETTE_FORMAT_AUTO, NULL);
		g_assert_cmpint (lrg_palette_get_transparent_index (back_act), ==, 7);
	}
}

static void
test_files (void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-palette-XXXXXX", &error);
	static const gchar *names[] = { "a.gpl", "a.pal", "a.HEX", "a.act" };
	g_autoptr(LrgPalette) p = lrg_palette_new_builtin ("cga", NULL);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autofree gchar *path = g_build_filename (dir, names[i], NULL);
		g_autoptr(LrgPalette) back = NULL;

		g_assert_true (lrg_palette_save_to_file (p, path, LRG_PALETTE_FORMAT_AUTO, &error));
		g_assert_no_error (error);
		back = lrg_palette_new_from_file (path, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_palette_get_n_colors (back), ==, 16);
		if (i > 0)
			g_assert_cmpstr (lrg_palette_get_name (back), ==, "a");
		g_unlink (path);
	}
	g_assert_false (lrg_palette_save_to_file (p, "x.txt", LRG_PALETTE_FORMAT_AUTO, &error));
	g_assert_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_UNKNOWN);
	g_clear_error (&error);
	g_assert_null (lrg_palette_new_from_file ("/nonexistent/x.gpl", &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	g_rmdir (dir);
}

static void
test_text_details (void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgPalette) gpl = parse ("GIMP Palette\r\nName: Two words\r\nColumns: 3\r\n# note\r\n"
	                                   "\r\n  1   2   3\tDeep black\r\n255 255 255\r\n0 0 0 8bit\r\n",
	                                   LRG_PALETTE_FORMAT_AUTO, &error);
	g_autoptr(LrgPalette) hex = NULL;

	g_assert_no_error (error);
	g_assert_cmpstr (lrg_palette_get_name (gpl), ==, "Two words");
	g_assert_cmpuint (lrg_palette_get_n_colors (gpl), ==, 3);
	g_assert_cmpstr (lrg_palette_get_color_name (gpl, 0), ==, "Deep black");
	g_assert_cmpstr (lrg_palette_get_color_name (gpl, 2), ==, "8bit");
	hex = parse ("; made by hand\n#FF0080\n00ff00\n0x0000ff80\n", LRG_PALETTE_FORMAT_AUTO, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_palette_get_n_colors (hex), ==, 3);
	assert_color (hex, 0, 255, 0, 128, 255);
	assert_color (hex, 2, 0, 0, 255, 128);
}

static void
test_malformed (void)
{
	static const gchar *bad[] = {
		"", "GIMP Palette\n1 2\n", "GIMP Palette\n1 2 256\n", "GIMP Palette\nred\n",
		"GIMP Palette\n99999999999999999999 1 1\n",
		"JASC-PAL\n", "JASC-PAL\n0100\n", "JASC-PAL\n0200\n1\n0 0 0\n", "JASC-PAL\n0100\n2\n0 0 0\n",
		"JASC-PAL\n0100\n1\n0 0 0\n1 1 1\n", "JASC-PAL\n0100\n-1\n", "JASC-PAL\n0100\n999999999\n",
		"JASC-PAL\n0100\n1\n0 0 0 0 0\n",
		"12345\n", "12345g\n", "#1234567\n", "hello world\n"
	};
	g_autoptr(LrgPalette) p = lrg_palette_new_builtin ("ega", NULL);
	static const LrgPaletteFormat binary[] = { LRG_PALETTE_FORMAT_RIFF, LRG_PALETTE_FORMAT_ACT };
	guint i;
	guint f;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (parse (bad[i], LRG_PALETTE_FORMAT_AUTO, &error));
		g_assert_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_FORMAT);
	}
	/* every truncation of the binary formats fails cleanly */
	for (f = 0; f < G_N_ELEMENTS (binary); f++)
	{
		g_autoptr(GBytes) whole = lrg_palette_to_bytes (p, binary[f], NULL);
		gsize size = g_bytes_get_size (whole);
		gsize n;

		for (n = 0; n < size; n++)
		{
			g_autoptr(GBytes) part = g_bytes_new_from_bytes (whole, 0, n);
			g_autoptr(GError) error = NULL;
			g_autoptr(LrgPalette) q = lrg_palette_new_from_bytes (part, binary[f], &error);

			/* an .act without its four byte trailer is complete */
			if (binary[f] == LRG_PALETTE_FORMAT_ACT && n == 768)
				g_assert_nonnull (q);
			else
			{
				g_assert_null (q);
				g_assert_nonnull (error);
			}
		}
	}
	/* a colour too many for .act */
	{
		g_autoptr(LrgPalette) big = lrg_palette_new_builtin ("rgb332", NULL);
		g_autoptr(GError) error = NULL;
		GrlColor c = rgba (1, 1, 1, 255);

		lrg_palette_add_color (big, &c, NULL);
		g_assert_null (lrg_palette_to_bytes (big, LRG_PALETTE_FORMAT_ACT, &error));
		g_assert_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_LIMIT);
	}
}

static void
test_ramps (void)
{
	GrlColor base = rgba (180, 60, 50, 255);
	GrlColor black = rgba (0, 0, 0, 255);
	GrlColor white = rgba (255, 255, 255, 255);
	g_autoptr(LrgPalette) ramp = lrg_palette_new_ramp (&base, 5, 0.6f, 40.0f);
	g_autoptr(LrgPalette) blend = lrg_palette_new_blend (&black, &white, 5);
	g_autoptr(LrgPalette) both = lrg_palette_new (NULL);
	g_autoptr(LrgPalette) blue = NULL;
	g_autoptr(GPtrArray) found = NULL;
	GrlColor c;
	GrlColor out;
	guint last = 0;
	guint i;

	g_assert_cmpuint (lrg_palette_get_n_colors (ramp), ==, 5);
	for (i = 0; i < 5; i++)
	{
		guint luma;

		lrg_palette_get_color (ramp, i, &c);
		luma = c.r * 3u + c.g * 6u + c.b;
		if (i > 0)
			g_assert_cmpuint (luma, >, last);
		last = luma;
		lrg_palette_add_color (both, &c, NULL);
	}
	assert_color (blend, 0, 0, 0, 0, 255);
	assert_color (blend, 4, 255, 255, 255, 255);
	lrg_palette_get_color (blend, 2, &c);
	g_assert_cmpuint (c.r, ==, c.g);
	g_assert_cmpuint (c.g, ==, c.b);

	/* shading steps */
	lrg_palette_get_color (ramp, 2, &c);
	c.a = 77;
	g_assert_true (lrg_palette_step_color (ramp, &c, 1, &out));
	g_assert_cmpuint (out.a, ==, 77);
	out.a = 255;
	g_assert_cmpint (lrg_palette_find_color (ramp, &out), ==, 3);
	g_assert_true (lrg_palette_step_color (ramp, &c, 100, &out));
	out.a = 255;
	g_assert_cmpint (lrg_palette_find_color (ramp, &out), ==, 4);
	g_assert_true (lrg_palette_step_color (ramp, &c, G_MININT, &out));
	out.a = 255;
	g_assert_cmpint (lrg_palette_find_color (ramp, &out), ==, 0);
	c = rgba (1, 200, 1, 255);
	g_assert_false (lrg_palette_step_color (ramp, &c, 1, &out));
	g_assert_cmpuint (out.g, ==, 200);

	/* two mixed ramps are told apart */
	base = rgba (40, 90, 200, 255);
	blue = lrg_palette_new_ramp (&base, 5, 0.6f, 0.0f);
	for (i = 0; i < 5; i++)
	{
		lrg_palette_get_color (blue, i, &c);
		lrg_palette_add_color (both, &c, NULL);
	}
	lrg_palette_sort (both, LRG_PALETTE_SORT_LIGHTNESS);
	found = lrg_palette_find_ramps (both, 4);
	g_assert_cmpuint (found->len, ==, 2);
	for (i = 0; i < 2; i++)
	{
		LrgPalette *r = g_ptr_array_index (found, i);
		LrgPalette *of;
		guint k;

		g_assert_cmpuint (lrg_palette_get_n_colors (r), ==, 5);
		lrg_palette_get_color (r, 2, &c);
		of = lrg_palette_find_color (blue, &c) >= 0 ? blue : ramp;
		for (k = 0; k < 5; k++)
		{
			lrg_palette_get_color (r, k, &c);
			g_assert_cmpint (lrg_palette_find_color (of, &c), ==, (gint) k);
		}
	}
}

static void
test_sort (void)
{
	g_autoptr(LrgPalette) p = lrg_palette_new_builtin ("teletext", NULL);
	GrlColor blue = rgba (0, 0, 255, 255);

	lrg_palette_set_transparent_index (p, lrg_palette_find_color (p, &blue));
	lrg_palette_set_color_name (p, (guint) lrg_palette_find_color (p, &blue), "Blue");
	lrg_palette_sort (p, LRG_PALETTE_SORT_LIGHTNESS);
	assert_color (p, 0, 0, 0, 0, 255);
	assert_color (p, 1, 0, 0, 255, 255);
	assert_color (p, 7, 255, 255, 255, 255);
	g_assert_cmpint (lrg_palette_get_transparent_index (p), ==, 1);
	g_assert_cmpstr (lrg_palette_get_color_name (p, 1), ==, "Blue");
	lrg_palette_sort (p, LRG_PALETTE_SORT_HUE);
	assert_color (p, 0, 0, 0, 0, 255);
	assert_color (p, 1, 255, 255, 255, 255);
}

/* a smooth picture with thousands of colours */
static GrlImage *
photo (gint w, gint h)
{
	g_autofree guint8 *px = g_malloc ((gsize) w * h * 4);
	gint x;
	gint y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			guint8 *p = px + (y * w + x) * 4;

			p[0] = (guint8) (x * 255 / (w - 1));
			p[1] = (guint8) (y * 255 / (h - 1));
			p[2] = (guint8) (128 + 100 * sinf ((gfloat) (x + y) * 0.05f));
			p[3] = 255;
		}
	return grl_image_new_from_pixels (w, h, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
}

static gdouble
image_error (GrlImage *a, GrlImage *b)
{
	gsize size;
	const guint8 *pa = grl_image_get_pixels (a, &size);
	const guint8 *pb = grl_image_get_pixels (b, NULL);
	gdouble sum = 0.0;
	gsize i;

	for (i = 0; i < size; i++)
		sum += (pa[i] - pb[i]) * (pa[i] - pb[i]);
	return sum / (gdouble) size;
}

static void
test_extract (void)
{
	g_autoptr(GrlImage) image = photo (96, 96);
	g_autoptr(GrlImage) cut_image = grl_image_copy (image);
	g_autoptr(GrlImage) means_image = grl_image_copy (image);
	g_autoptr(LrgPalette) cut = NULL;
	g_autoptr(LrgPalette) again = NULL;
	g_autoptr(LrgPalette) means = NULL;
	gdouble cut_error;
	gdouble means_error;
	guint i;

	cut = lrg_palette_new_from_image (image, 16, LRG_PALETTE_EXTRACTION_MEDIAN_CUT);
	means = lrg_palette_new_from_image (image, 16, LRG_PALETTE_EXTRACTION_KMEANS);
	again = lrg_palette_new_from_image (image, 16, LRG_PALETTE_EXTRACTION_KMEANS);
	g_assert_cmpuint (lrg_palette_get_n_colors (cut), ==, 16);
	g_assert_cmpuint (lrg_palette_get_n_colors (means), ==, 16);
	for (i = 0; i < 16; i++)
	{
		GrlColor c;

		lrg_palette_get_color (means, i, &c);
		assert_color (again, i, c.r, c.g, c.b, c.a);
	}
	g_assert_true (lrg_palette_remap_image (cut, cut_image, LRG_PIXEL_DITHER_NONE, 0.0f));
	g_assert_true (lrg_palette_remap_image (means, means_image, LRG_PIXEL_DITHER_NONE, 0.0f));
	cut_error = image_error (image, cut_image);
	means_error = image_error (image, means_image);
	g_test_message ("mean squared error: median cut %.1f, k-means %.1f", cut_error, means_error);
	g_assert_cmpfloat (cut_error, <, 1200.0);
	g_assert_cmpfloat (means_error, <, cut_error);

	/* few colours come back exactly, transparent pixels are ignored */
	{
		guint8 px[16] = { 10, 20, 30, 255, 200, 100, 50, 128, 99, 99, 99, 0, 10, 20, 30, 255 };
		g_autoptr(GrlImage) small = grl_image_new_from_pixels (4, 1,
			GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
		g_autoptr(LrgPalette) p = lrg_palette_new_from_image (small, 8, LRG_PALETTE_EXTRACTION_KMEANS);

		g_assert_cmpuint (lrg_palette_get_n_colors (p), ==, 2);
		assert_color (p, 0, 10, 20, 30, 255);
		assert_color (p, 1, 200, 100, 50, 255);
	}
}

static void
test_dither (void)
{
	static const LrgPixelDither methods[] = {
		LRG_PIXEL_DITHER_BAYER_2, LRG_PIXEL_DITHER_BAYER_4, LRG_PIXEL_DITHER_BAYER_8,
		LRG_PIXEL_DITHER_FLOYD_STEINBERG, LRG_PIXEL_DITHER_SIERRA_LITE
	};
	g_autoptr(LrgPalette) bw = lrg_palette_new_builtin ("1bit", NULL);
	GrlColor grey = rgba (128, 128, 128, 200);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (methods); i++)
	{
		g_autoptr(GrlImage) image = grl_image_new_color (64, 64, &grey);
		gsize size;
		const guint8 *px;
		guint white = 0;
		gsize k;

		g_assert_true (lrg_palette_remap_image (bw, image, methods[i], 1.0f));
		px = grl_image_get_pixels (image, &size);
		for (k = 0; k < size; k += 4)
		{
			g_assert_true (px[k] == 0 || px[k] == 255);
			g_assert_cmpuint (px[k + 3], ==, 200);
			white += px[k] == 255;
		}
		/* half grey: half of the pixels */
		g_test_message ("dither %u: %.3f white", methods[i], white / 4096.0);
		g_assert_cmpuint (white, >, 1900);
		g_assert_cmpuint (white, <, 2200);
	}
	/* the 2x2 matrix makes a checkerboard */
	{
		g_autoptr(GrlImage) image = grl_image_new_color (8, 8, &grey);
		const guint8 *px;
		gint x;
		gint y;

		lrg_palette_remap_image (bw, image, LRG_PIXEL_DITHER_BAYER_2, 1.0f);
		px = grl_image_get_pixels (image, NULL);
		for (y = 0; y < 7; y++)
			for (x = 0; x < 7; x++)
				g_assert_cmpuint (px[(y * 8 + x) * 4], !=, px[(y * 8 + x + 1) * 4]);
	}
	/* no strength: flat */
	{
		g_autoptr(GrlImage) image = grl_image_new_color (8, 8, &grey);
		const guint8 *px;
		guint k;

		lrg_palette_remap_image (bw, image, LRG_PIXEL_DITHER_FLOYD_STEINBERG, 0.0f);
		px = grl_image_get_pixels (image, NULL);
		for (k = 0; k < 64; k++)
			g_assert_cmpuint (px[k * 4], ==, px[0]);
	}
	{
		g_autoptr(LrgPalette) empty = lrg_palette_new (NULL);
		g_autoptr(GrlImage) image = grl_image_new_color (2, 2, &grey);

		g_assert_false (lrg_palette_remap_image (empty, image, LRG_PIXEL_DITHER_NONE, 1.0f));
		g_assert_null (lrg_palette_index_image (empty, image));
		g_assert_null (lrg_palette_render_swatch (empty, 4, 0));
	}
}

static gpointer
remap_thread (gpointer data)
{
	LrgPalette *palette = data;
	GrlColor color = { 120, 90, 200, 255 };
	g_autoptr(GrlImage) image = grl_image_new_color (8, 8, &color);

	lrg_palette_remap_image (palette, image, LRG_PIXEL_DITHER_NONE, 0.0f);
	return GUINT_TO_POINTER (grl_image_get_pixels (image, NULL)[2] + 1u);
}

/* one palette may serve several threads, the first use included */
static void
test_threads (void)
{
	guint round;

	for (round = 0; round < 50; round++)
	{
		g_autoptr(LrgPalette) palette = lrg_palette_new_builtin ("rgb332", NULL);
		GThread *threads[4];
		gpointer first = NULL;
		guint i;

		for (i = 0; i < G_N_ELEMENTS (threads); i++)
			threads[i] = g_thread_new ("remap", remap_thread, palette);
		for (i = 0; i < G_N_ELEMENTS (threads); i++)
		{
			gpointer got = g_thread_join (threads[i]);

			if (i == 0)
				first = got;
			g_assert_true (got == first);
		}
	}
}

static void
test_index (void)
{
	guint8 px[16] = { 0, 0, 0, 255, 250, 250, 250, 255, 0, 0, 0, 0, 255, 0, 0, 255 };
	g_autoptr(GrlImage) image = grl_image_new_from_pixels (4, 1,
		GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	g_autoptr(LrgPalette) p = lrg_palette_new_builtin ("teletext", NULL);
	g_autoptr(GBytes) indices = NULL;
	g_autoptr(GrlImage) swatch = NULL;
	const guint8 *d;
	gsize size;

	lrg_palette_set_transparent_index (p, 5);
	indices = lrg_palette_index_image (p, image);
	d = g_bytes_get_data (indices, &size);
	g_assert_cmpuint (size, ==, 4);
	g_assert_cmpuint (d[0], ==, 0);
	g_assert_cmpuint (d[1], ==, 7);
	g_assert_cmpuint (d[2], ==, 5);
	g_assert_cmpuint (d[3], ==, 1);
	/* an index the palette does not have counts as none */
	g_clear_pointer (&indices, g_bytes_unref);
	lrg_palette_set_transparent_index (p, 300);
	indices = lrg_palette_index_image (p, image);
	d = g_bytes_get_data (indices, &size);
	g_assert_cmpuint (d[2], ==, 0);
	swatch = lrg_palette_render_swatch (p, 4, 3);
	g_assert_cmpint (grl_image_get_width (swatch), ==, 12);
	g_assert_cmpint (grl_image_get_height (swatch), ==, 12);
}

static void
test_several_images (void)
{
	guint8 red[4] = { 200, 10, 10, 255 };
	guint8 blue[4] = { 10, 10, 200, 255 };
	g_autoptr(GrlImage) a = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, red);
	g_autoptr(GrlImage) b = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, blue);
	GrlImage *images[2] = { a, b };
	g_autoptr(LrgPalette) p = lrg_palette_new_from_images (images, 2, 8, LRG_PALETTE_EXTRACTION_KMEANS);
	GrlColor c = { 10, 10, 200, 255 };

	g_assert_cmpuint (lrg_palette_get_n_colors (p), ==, 2);
	g_assert_cmpint (lrg_palette_find_color (p, &c), >=, 0);
	lrg_palette_set_name (p, "both");
	g_assert_cmpstr (lrg_palette_get_name (p), ==, "both");
	lrg_palette_set_columns (p, 4);
	g_assert_cmpuint (lrg_palette_get_columns (p), ==, 4);
}

/* the count 0 of an .act file means 256, so an empty one cannot be told */
static void
test_empty_act (void)
{
	g_autoptr(LrgPalette) p = lrg_palette_new ("empty");
	g_autoptr(GError) error = NULL;

	g_assert_null (lrg_palette_to_bytes (p, LRG_PALETTE_FORMAT_ACT, &error));
	g_assert_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_LIMIT);
}

int
main (int argc, char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/palette/colors", test_colors);
	g_test_add_func ("/palette/builtin", test_builtin);
	g_test_add_func ("/palette/round-trips", test_round_trips);
	g_test_add_func ("/palette/files", test_files);
	g_test_add_func ("/palette/text-details", test_text_details);
	g_test_add_func ("/palette/malformed", test_malformed);
	g_test_add_func ("/palette/ramps", test_ramps);
	g_test_add_func ("/palette/sort", test_sort);
	g_test_add_func ("/palette/extract", test_extract);
	g_test_add_func ("/palette/several-images", test_several_images);
	g_test_add_func ("/palette/dither", test_dither);
	g_test_add_func ("/palette/threads", test_threads);
	g_test_add_func ("/palette/index", test_index);
	g_test_add_func ("/palette/empty-act", test_empty_act);

	return g_test_run ();
}
