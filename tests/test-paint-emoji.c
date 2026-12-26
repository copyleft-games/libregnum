/* test-paint-emoji.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Colour emoji in paint text (lrg-paint-emoji.c).
 *
 * The first half needs no window: cluster segmentation, which needs
 * nothing installed, then shaping, metrics and rasterising, which need
 * cairo, HarfBuzz and a colour emoji face (Noto Color Emoji) and skip
 * without them. The second half opens a hidden window when a display is
 * available and checks that drawn text shows the emoji in colour, for
 * both the SDF and the bitmap text paths.
 */

#include <glib.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define TARGET_W (256)
#define TARGET_H (96)

/* UTF-8 test strings */
#define THUMBS      "\360\237\221\215"                          /* U+1F44D */
#define THUMBS_TONE "\360\237\221\215\360\237\217\275"          /* + U+1F3FD */
#define MAN         "\360\237\221\250"                          /* U+1F468 */
#define FAMILY \
	"\360\237\221\250\342\200\215\360\237\221\251\342\200\215" \
	"\360\237\221\247\342\200\215\360\237\221\246"
#define FLAG_US     "\360\237\207\272\360\237\207\270"
#define FLAG_ENG \
	"\360\237\217\264\363\240\201\247\363\240\201\242\363\240\201\245" \
	"\363\240\201\256\363\240\201\247\363\240\201\277"
#define KEYCAP_1    "1\357\270\217\342\203\243"
#define STAR        "\342\230\205"                              /* U+2605, text style */
#define SUN_EMOJI   "\342\230\200\357\270\217"                  /* U+2600 U+FE0F */
#define SUN_TEXT    "\342\230\200\357\270\216"                  /* U+2600 U+FE0E */

static gboolean   graphics_available = FALSE;
static GrlWindow *test_window = NULL;

#define SKIP_WITHOUT_EMOJI() \
	do { \
		if (!lrg_paint_emoji_is_available ()) \
		{ \
			g_test_skip ("no colour emoji face (or cairo/HarfBuzz) installed"); \
			return; \
		} \
	} while (0)

/* ==========================================================================
 * Segmentation (needs nothing installed)
 * ========================================================================== */

static guint
cluster_of (const gchar *utf8)
{
	g_autofree gunichar *cps = NULL;
	glong                n = 0;

	cps = g_utf8_to_ucs4_fast (utf8, -1, &n);
	return lrg_paint_emoji_cluster_length (cps, (gsize) n);
}

static void
test_cluster_length (void)
{
	g_assert_cmpuint (cluster_of (THUMBS), ==, 1);
	g_assert_cmpuint (cluster_of (THUMBS_TONE), ==, 2);
	g_assert_cmpuint (cluster_of (FAMILY), ==, 7);
	g_assert_cmpuint (cluster_of (FLAG_US), ==, 2);
	g_assert_cmpuint (cluster_of (FLAG_ENG), ==, 7);
	g_assert_cmpuint (cluster_of (KEYCAP_1), ==, 3);
	g_assert_cmpuint (cluster_of (SUN_EMOJI), ==, 2);

	/* Only the first emoji of a run */
	g_assert_cmpuint (cluster_of (THUMBS THUMBS), ==, 1);
	g_assert_cmpuint (cluster_of (FAMILY "x"), ==, 7);

	/* Text: not emoji */
	g_assert_cmpuint (cluster_of ("a"), ==, 0);
	g_assert_cmpuint (cluster_of ("1"), ==, 0);
	g_assert_cmpuint (cluster_of (STAR), ==, 0);        /* text presentation */
	g_assert_cmpuint (cluster_of (SUN_TEXT), ==, 0);    /* VS15 asks for text */
	g_assert_cmpuint (cluster_of ("\360\237\207\272"), ==, 0);  /* lone RI */
	g_assert_cmpuint (lrg_paint_emoji_cluster_length (NULL, 0), ==, 0);
}

static void
test_cluster_bytes (void)
{
	g_assert_cmpuint (lrg_paint_emoji_cluster_bytes (THUMBS "ok", G_MAXSIZE), ==, 4);
	g_assert_cmpuint (lrg_paint_emoji_cluster_bytes (FAMILY, G_MAXSIZE), ==, strlen (FAMILY));
	g_assert_cmpuint (lrg_paint_emoji_cluster_bytes ("ok" THUMBS, G_MAXSIZE), ==, 0);
	/* A length that cuts the tone off leaves the base alone */
	g_assert_cmpuint (lrg_paint_emoji_cluster_bytes (THUMBS_TONE, 4), ==, 4);
	g_assert_cmpuint (lrg_paint_emoji_cluster_bytes (NULL, 4), ==, 0);
}

/* ==========================================================================
 * Shaping, metrics, rasterising (need a colour face)
 * ========================================================================== */

/* has_colour: some opaque pixel is not grey */
static gboolean
has_colour (const guint8 *rgba,
            guint         w,
            guint         h)
{
	gsize i;

	for (i = 0; i < (gsize) w * h; i++)
	{
		const guint8 *p = &rgba[i * 4];

		if (p[3] > 128 && (abs ((gint) p[0] - (gint) p[1]) > 40 ||
		                   abs ((gint) p[1] - (gint) p[2]) > 40))
			return TRUE;
	}
	return FALSE;
}

static void
test_rasterize_colour (void)
{
	g_autofree guint8 *rgba = NULL;
	guint              w = 0;
	guint              h = 0;

	SKIP_WITHOUT_EMOJI ();
	g_assert_nonnull (lrg_paint_emoji_get_font_path ());

	rgba = lrg_paint_emoji_rasterize (THUMBS, -1, 64, &w, &h);
	g_assert_nonnull (rgba);
	g_assert_cmpuint (w, >=, 48);
	g_assert_cmpuint (h, >=, 48);
	g_assert_true (has_colour (rgba, w, h));
}

/* A ZWJ family is one ligature, not four faces: its advance is about one
 * emoji's, and so are a flag's and a skin-toned one's */
static void
test_shaping_ligatures (void)
{
	gfloat one = 0.0f;
	gfloat family = 0.0f;
	gfloat flag = 0.0f;
	gfloat tone = 0.0f;
	gfloat asc = 0.0f;

	SKIP_WITHOUT_EMOJI ();

	g_assert_true (lrg_paint_emoji_measure (MAN, -1, 20.0f, &one, &asc));
	g_assert_cmpfloat (one, >, 10.0f);
	g_assert_cmpfloat (asc, >, 10.0f);
	g_assert_true (lrg_paint_emoji_measure (FAMILY, -1, 20.0f, &family, NULL));
	g_assert_true (lrg_paint_emoji_measure (FLAG_US, -1, 20.0f, &flag, NULL));
	g_assert_true (lrg_paint_emoji_measure (THUMBS_TONE, -1, 20.0f, &tone, NULL));
	g_assert_cmpfloat (family, <, one * 1.5f);
	g_assert_cmpfloat (flag, <, one * 1.5f);
	g_assert_cmpfloat (tone, <, one * 1.5f);

	/* Linear in size */
	{
		gfloat big = 0.0f;

		g_assert_true (lrg_paint_emoji_measure (MAN, -1, 40.0f, &big, NULL));
		g_assert_cmpfloat (fabsf (big - 2.0f * one), <, 0.01f);
	}

	/* Not an emoji at all: the face has no such glyph */
	g_assert_false (lrg_paint_emoji_measure ("a", -1, 20.0f, &one, NULL));
}

/* Measuring text with an emoji in it: the SDF path counts the emoji's
 * advance, not a tofu box */
static void
test_measure_in_text (void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LrgPaintFont) font = NULL;
	gfloat            plain = 0.0f;
	gfloat            with = 0.0f;
	gfloat            adv = 0.0f;

	SKIP_WITHOUT_EMOJI ();

	path = lrg_paint_font_find_file ("DejaVu Sans", NULL);
	if (path == NULL)
	{
		g_test_skip ("DejaVu Sans not installed");
		return;
	}
	font = lrg_paint_font_new_from_file (path, NULL);
	g_assert_nonnull (font);

	lrg_paint_font_measure_text (font, "ab", -1, 20.0f, 0.0f,
	                             LRG_TEXT_DIRECTION_AUTO, &plain, NULL);
	lrg_paint_font_measure_text (font, "a" FAMILY "b", -1, 20.0f, 0.0f,
	                             LRG_TEXT_DIRECTION_AUTO, &with, NULL);
	g_assert_true (lrg_paint_emoji_measure (FAMILY, -1, 20.0f, &adv, NULL));
	g_assert_cmpfloat (fabsf ((with - plain) - adv), <, 0.5f);
}

/* Switched off, emoji are text again, and back on */
static void
test_enable_switch (void)
{
	gfloat adv = 0.0f;

	SKIP_WITHOUT_EMOJI ();

	g_assert_true (lrg_paint_emoji_get_enabled ());
	lrg_paint_emoji_set_enabled (FALSE);
	g_assert_false (lrg_paint_emoji_is_available ());
	g_assert_false (lrg_paint_emoji_measure (THUMBS, -1, 20.0f, &adv, NULL));
	lrg_paint_emoji_set_enabled (TRUE);
	g_assert_true (lrg_paint_emoji_is_available ());
	g_assert_true (lrg_paint_emoji_measure (THUMBS, -1, 20.0f, &adv, NULL));
}

/* ==========================================================================
 * GPU (hidden window)
 * ========================================================================== */

static gboolean
init_graphics_context (void)
{
	const gchar *display = g_getenv ("DISPLAY");
	const gchar *wayland = g_getenv ("WAYLAND_DISPLAY");

	if ((display == NULL || display[0] == '\0') &&
	    (wayland == NULL || wayland[0] == '\0'))
		return FALSE;

	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	test_window = grl_window_new (8, 8, "lrg-paint-emoji-test");
	if (test_window == NULL || !grl_window_is_ready (test_window))
	{
		g_clear_object (&test_window);
		return FALSE;
	}
	return TRUE;
}

static Image
render (LrgPaintList *list)
{
	RenderTexture2D target = LoadRenderTexture (TARGET_W, TARGET_H);
	Image           image;

	BeginTextureMode (target);
	ClearBackground ((Color){ 0, 0, 0, 255 });
	g_assert_true (lrg_paint_renderer_render (lrg_paint_renderer_get_default (), list));
	EndTextureMode ();

	image = LoadImageFromTexture (target.texture);
	ImageFlipVertical (&image);
	UnloadRenderTexture (target);
	return image;
}

/* colourful_pixels: pixels that are clearly not grey */
static guint
colourful_pixels (Image *img)
{
	guint n = 0;
	gint  x;
	gint  y;

	for (y = 0; y < img->height; y++)
		for (x = 0; x < img->width; x++)
		{
			Color c = GetImageColor (*img, x, y);

			if (abs ((gint) c.r - (gint) c.g) > 40 || abs ((gint) c.g - (gint) c.b) > 40)
				n++;
		}
	return n;
}

static void
draw_and_check (GrlFont *font)
{
	static const GrlColor white = { 255, 255, 255, 255 };
	g_autoptr(LrgPaintList) list = lrg_paint_list_new ();
	Image                   img;
	guint                   coloured;

	lrg_paint_list_text (list, font, "ok " THUMBS " " FAMILY, 4.0f, 8.0f, 40.0f, 0.0f, &white);
	img = render (list);
	coloured = colourful_pixels (&img);
	UnloadImage (img);
	g_assert_cmpuint (coloured, >, 100);

	/* Off: white text only (a monochrome glyph or a box) */
	lrg_paint_emoji_set_enabled (FALSE);
	lrg_paint_list_clear (list);
	lrg_paint_list_text (list, font, "ok " THUMBS " " FAMILY, 4.0f, 8.0f, 40.0f, 0.0f, &white);
	img = render (list);
	coloured = colourful_pixels (&img);
	UnloadImage (img);
	lrg_paint_emoji_set_enabled (TRUE);
	g_assert_cmpuint (coloured, <, 20);
}

/* The bitmap (raylib) font path: NULL is raylib's default font */
static void
test_gpu_bitmap_path (void)
{
	if (!graphics_available)
	{
		g_test_skip ("Graphics context not available");
		return;
	}
	SKIP_WITHOUT_EMOJI ();

	lrg_paint_font_set_default (NULL);
	draw_and_check (NULL);
}

/* The SDF path: an SDF font bound as the default */
static void
test_gpu_sdf_path (void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LrgPaintFont) font = NULL;

	if (!graphics_available)
	{
		g_test_skip ("Graphics context not available");
		return;
	}
	SKIP_WITHOUT_EMOJI ();

	path = lrg_paint_font_find_file ("DejaVu Sans", NULL);
	if (path == NULL)
	{
		g_test_skip ("DejaVu Sans not installed");
		return;
	}
	font = lrg_paint_font_new_from_file (path, NULL);
	lrg_paint_font_set_default (font);
	draw_and_check (NULL);
	lrg_paint_font_set_default (NULL);
}

/* same_picture: whether the 24x24 pixels at the left top are the same */
static gboolean
same_picture (Image *a,
              Image *b)
{
	gint x;
	gint y;

	for (y = 0; y < 24; y++)
		for (x = 0; x < 24; x++)
		{
			Color c = GetImageColor (*a, x, y);
			Color d = GetImageColor (*b, x, y);

			if (memcmp (&c, &d, sizeof (c)) != 0)
				return FALSE;
		}
	return TRUE;
}

/* More emoji than the cache holds in one frame: what the list has already
 * recorded stays the picture it was */
static void
test_gpu_cache_full (void)
{
	static const GrlColor   white = { 255, 255, 255, 255 };
	static const gfloat     sizes[] = { 10.0f, 14.0f, 20.0f };
	g_autoptr(LrgPaintList) alone = NULL;
	g_autoptr(LrgPaintList) list = NULL;
	Image                   want;
	Image                   got;
	guint                   drawn = 0;
	guint                   i;
	gunichar                c;

	if (!graphics_available)
	{
		g_test_skip ("Graphics context not available");
		return;
	}
	SKIP_WITHOUT_EMOJI ();

	alone = lrg_paint_list_new ();
	lrg_paint_list_text (alone, NULL, THUMBS, 0.0f, 0.0f, 20.0f, 0.0f, &white);
	want = render (alone);
	g_assert_cmpuint (colourful_pixels (&want), >, 20);

	/* below the picture that is compared */
	list = lrg_paint_list_new ();
	lrg_paint_list_text (list, NULL, THUMBS, 0.0f, 0.0f, 20.0f, 0.0f, &white);
	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
		for (c = 0x1F300; c < 0x1FAFF; c++)
		{
			gchar utf8[7] = { 0 };

			g_unichar_to_utf8 (c, utf8);
			if (lrg_paint_emoji_cluster_bytes (utf8, G_MAXSIZE) == 0 ||
			    !lrg_paint_emoji_measure (utf8, -1, sizes[i], NULL, NULL))
				continue;
			lrg_paint_list_text (list, NULL, utf8, 0.0f, 40.0f, sizes[i], 0.0f, &white);
			drawn++;
		}
	g_test_message ("%u emoji and sizes", drawn);
	g_assert_cmpuint (drawn, >, 2048);
	got = render (list);
	g_assert_true (same_picture (&want, &got));
	UnloadImage (got);

	/* and again with the cache that came after it */
	lrg_paint_list_clear (list);
	lrg_paint_list_text (list, NULL, THUMBS, 0.0f, 0.0f, 20.0f, 0.0f, &white);
	got = render (list);
	g_assert_true (same_picture (&want, &got));
	UnloadImage (got);
	UnloadImage (want);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/paint/emoji/cluster-length", test_cluster_length);
	g_test_add_func ("/paint/emoji/cluster-bytes", test_cluster_bytes);
	g_test_add_func ("/paint/emoji/rasterize-colour", test_rasterize_colour);
	g_test_add_func ("/paint/emoji/shaping-ligatures", test_shaping_ligatures);
	g_test_add_func ("/paint/emoji/measure-in-text", test_measure_in_text);
	g_test_add_func ("/paint/emoji/enable-switch", test_enable_switch);

	if (!g_test_subprocess ())
		graphics_available = init_graphics_context ();

	g_test_add_func ("/paint/emoji/gpu/bitmap-path", test_gpu_bitmap_path);
	g_test_add_func ("/paint/emoji/gpu/sdf-path", test_gpu_sdf_path);
	g_test_add_func ("/paint/emoji/gpu/cache-full", test_gpu_cache_full);

	result = g_test_run ();

	g_clear_object (&test_window);
	return result;
}
