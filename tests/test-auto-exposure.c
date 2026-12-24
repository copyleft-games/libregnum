/* test-auto-exposure.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAutoExposure and the samples of LrgPostProcessor (0.36): what the
 * exposure settles on (in numbers and on the card), that it follows slowly,
 * holds still for a still picture and starts afresh when told, that a look
 * file names it; and that a capture with several samples has smooth edges
 * and is otherwise the same.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

#define SIZE (96)

static gboolean graphics = FALSE;
static Color    shown;

#define SKIP_WITHOUT_GL() \
	do { \
		if (!graphics) \
		{ \
			g_test_skip ("Graphics context not available"); \
			return; \
		} \
	} while (0)

static void
draw_plain (void)
{
	ClearBackground (shown);
}

/* an edge that is neither level nor upright */
static void
draw_edge (void)
{
	ClearBackground (BLACK);
	DrawTriangle ((Vector2) { 0.0f, 10.0f }, (Vector2) { 0.0f, SIZE }, (Vector2) { SIZE, 40.0f }, WHITE);
}

static Image
frame (LrgPostProcessor *post,
       void            (*draw) (void),
       gfloat            dt)
{
	RenderTexture2D target = LoadRenderTexture (SIZE, SIZE);
	Image           img;

	BeginDrawing ();
	BeginTextureMode (target);
	ClearBackground (MAGENTA);
	lrg_post_processor_begin_capture (post);
	draw ();
	lrg_post_processor_end_capture (post);
	lrg_post_processor_render (post, dt);
	EndTextureMode ();
	EndDrawing ();
	img = LoadImageFromTexture (target.texture);
	ImageFormat (&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	UnloadRenderTexture (target);
	return img;
}

static void
test_numbers (void)
{
	g_autoptr(LrgAutoExposure) e = lrg_auto_exposure_new ();
	gfloat key;

	g_object_get (e, "key", &key, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_auto_exposure_stops_for (e, key), 0.0f, 1e-5f);
	/* half as bright: half of the 2.2 stops that are missing, within a stop */
	g_assert_cmpfloat_with_epsilon (lrg_auto_exposure_stops_for (e, key * 0.5f), 1.0f, 1e-5f);
	g_object_set (e, "max-exposure", 3.0f, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_auto_exposure_stops_for (e, key * 0.5f), 1.1f, 1e-4f);
	g_assert_cmpfloat (lrg_auto_exposure_stops_for (e, 0.0f), ==, 3.0f);
	g_assert_cmpfloat (lrg_auto_exposure_stops_for (e, 1.0f), <, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_auto_exposure_stops_for (e, NAN), 0.0f, 1e-5f);
	g_object_set (e, "strength", 0.0f, NULL);
	g_assert_cmpfloat (lrg_auto_exposure_stops_for (e, 0.1f), ==, 0.0f);
	g_assert_cmpstr (lrg_post_effect_get_name (LRG_POST_EFFECT (e)), ==, "auto-exposure");
	g_assert_cmpfloat (lrg_auto_exposure_read (e), ==, 0.0f);
}

static void
test_stack (void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgPostStack) stack = NULL;
	g_autoptr(LrgPostProcessor) post = lrg_post_processor_new (8, 8);
	LrgPostEffect *e;
	gfloat key = 0.0f;

	g_assert_true (lrg_post_stack_lookup_effect_type ("auto-exposure") == LRG_TYPE_AUTO_EXPOSURE);
	stack = lrg_post_stack_new_from_data ("version: 1\neffects:\n  - {type: auto-exposure, params: {key: 0.3, max-exposure: 0.5}}\n",
	                                      -1, NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_post_stack_build (stack, post, &error));
	g_assert_no_error (error);
	e = lrg_post_processor_get_effect (post, "auto-exposure");
	g_assert_true (LRG_IS_AUTO_EXPOSURE (e));
	g_object_get (e, "key", &key, NULL);
	g_assert_cmpfloat (key, ==, 0.3f);
}

static void
test_gpu_follows (void)
{
	g_autoptr(LrgPostProcessor) post = NULL;
	g_autoptr(LrgAutoExposure)  e = NULL;
	Image  img;
	gfloat bright;
	gfloat was;
	gfloat now;
	guint  i;

	SKIP_WITHOUT_GL ();
	post = lrg_post_processor_new (SIZE, SIZE);
	e = lrg_auto_exposure_new ();
	g_object_set (e, "min-exposure", -2.0f, "max-exposure", 2.0f, NULL);
	lrg_post_processor_add_effect (post, LRG_POST_EFFECT (e));

	/* 1. the first frame has its exposure at once, the one of the numbers */
	shown = (Color) { 204, 204, 204, 255 };
	img = frame (post, draw_plain, 1.0f / 60.0f);
	if (!lrg_post_processor_is_hdr_active (post))
	{
		UnloadImage (img);
		g_test_skip ("no float targets here");
		return;
	}
	bright = lrg_auto_exposure_read (e);
	g_assert_cmpfloat_with_epsilon (bright, lrg_auto_exposure_stops_for (e, 0.8f), 0.02f);
	g_assert_cmpint (GetImageColor (img, 48, 48).r, <, 200);
	g_assert_cmpint (ABS ((gint) GetImageColor (img, 48, 48).r - (gint) (204.0f * exp2f (bright / 2.2f))), <=, 2);
	UnloadImage (img);
	/* 2. a still picture: it holds still */
	for (i = 0; i < 30; i++)
	{
		UnloadImage (frame (post, draw_plain, 1.0f / 60.0f));
		g_assert_cmpfloat_with_epsilon (lrg_auto_exposure_read (e), bright, 0.003f);
	}
	/* 3. into the dark: a little each frame, never past the goal */
	shown = (Color) { 26, 26, 26, 255 };
	was = bright;
	for (i = 0; i < 60; i++)
	{
		UnloadImage (frame (post, draw_plain, 1.0f / 60.0f));
		now = lrg_auto_exposure_read (e);
		g_assert_cmpfloat (now, >=, was - 0.001f);
		g_assert_cmpfloat (now - was, <, 0.06f);
		was = now;
	}
	g_assert_cmpfloat (was, >, bright + 0.4f);
	g_assert_cmpfloat (was, <, lrg_auto_exposure_stops_for (e, 26.0f / 255.0f) - 0.4f);
	/* 4. no time, no change */
	UnloadImage (frame (post, draw_plain, 0.0f));
	g_assert_cmpfloat_with_epsilon (lrg_auto_exposure_read (e), was, 0.002f);
	/* 5. told to start afresh, it is there at once */
	lrg_auto_exposure_reset (e);
	UnloadImage (frame (post, draw_plain, 1.0f / 60.0f));
	g_assert_cmpfloat_with_epsilon (lrg_auto_exposure_read (e), lrg_auto_exposure_stops_for (e, 26.0f / 255.0f), 0.02f);
	lrg_post_processor_release (post);
}

/* pixels that are neither black nor white */
static guint
greys (Image img)
{
	guint n = 0;
	gint  x;
	gint  y;

	for (y = 0; y < SIZE; y++)
		for (x = 0; x < SIZE; x++)
		{
			guint8 v = GetImageColor (img, x, y).r;

			n += (v > 8 && v < 247) ? 1 : 0;
		}
	return n;
}

static void
test_gpu_samples (void)
{
	g_autoptr(LrgPostProcessor) post = NULL;
	Image one;
	Image four;

	SKIP_WITHOUT_GL ();
	post = lrg_post_processor_new (SIZE, SIZE);
	g_assert_cmpuint (lrg_post_processor_get_samples (post), ==, 0);
	one = frame (post, draw_edge, 0.0f);
	g_assert_cmpuint (lrg_post_processor_get_active_samples (post), ==, 1);
	g_assert_cmpuint (greys (one), ==, 0);

	lrg_post_processor_set_samples (post, 4);
	four = frame (post, draw_edge, 0.0f);
	g_assert_cmpuint (lrg_post_processor_get_samples (post), ==, 4);
	if (lrg_post_processor_get_active_samples (post) == 1)
		g_test_skip ("no multisampled targets here");
	else
	{
		g_assert_cmpuint (greys (four), >, SIZE / 2);
		/* inside and outside it is the same picture */
		g_assert_cmpuint (GetImageColor (four, 5, 48).r, ==, GetImageColor (one, 5, 48).r);
		g_assert_cmpuint (GetImageColor (four, 90, 90).r, ==, GetImageColor (one, 90, 90).r);
	}
	UnloadImage (four);

	/* another size, then one sample again */
	lrg_post_processor_resize (post, SIZE / 2, SIZE / 2);
	UnloadImage (frame (post, draw_edge, 0.0f));
	lrg_post_processor_resize (post, SIZE, SIZE);
	lrg_post_processor_set_samples (post, 1);
	four = frame (post, draw_edge, 0.0f);
	g_assert_cmpuint (lrg_post_processor_get_active_samples (post), ==, 1);
	g_assert_true (memcmp (one.data, four.data, SIZE * SIZE * 4) == 0);
	UnloadImage (four);
	UnloadImage (one);
	lrg_post_processor_release (post);
}

int
main (int   argc,
      char *argv[])
{
	const gchar *display = g_getenv ("DISPLAY");

	g_test_init (&argc, &argv, NULL);
	SetTraceLogLevel (LOG_WARNING);
	/* never on a live Wayland session: xrun.sh unsets WAYLAND_DISPLAY */
	if (display != NULL && *display != '\0' && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (SIZE, SIZE, "test-auto-exposure");
		graphics = IsWindowReady ();
	}
	g_test_add_func ("/auto-exposure/numbers", test_numbers);
	g_test_add_func ("/auto-exposure/stack", test_stack);
	g_test_add_func ("/auto-exposure/gpu-follows", test_gpu_follows);
	g_test_add_func ("/post-processor/gpu-samples", test_gpu_samples);
	return g_test_run ();
}
