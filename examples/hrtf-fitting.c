/* hrtf-fitting.c - which measured head hears most like you
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A listening test for headphones: noise is played, you click where it came from,
 * first around you and then how high.  In the end there is the head to put into the
 * audio settings.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>

#define RATE (48000u)

#define INK    ((Color) { 205, 214, 244, 255 })
#define DULL   ((Color) { 147, 153, 178, 255 })
#define FAINT  ((Color) { 88, 91, 112, 255 })
#define GROUND ((Color) { 30, 30, 46, 255 })
#define PANEL  ((Color) { 24, 24, 37, 255 })
#define MARK   ((Color) { 250, 179, 135, 255 })
#define FINE   ((Color) { 166, 227, 161, 255 })

static const gchar license_text[] =
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify it\n"
	"under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or (at your\n"
	"option) any later version. There is NO WARRANTY, to the extent permitted by\n"
	"law. See <https://www.gnu.org/licenses/>.\n";

/* What was clicked so far, radians. */
typedef struct
{
	gdouble  around;               /* to the right of the front */
	gdouble  up;
	gboolean has_around;
	gboolean has_up;
} Pointed;

/* The two dials of the window. */
static const Rectangle dials[2] = { { 60, 190, 880, 640 }, { 980, 190, 880, 640 } };

#define DIAL_SIZE (230.0f)

static Vector2
dial_middle (guint which)
{
	/* the arc for the height is open to the left: it needs less room there */
	return (Vector2) { dials[which].x + dials[which].width * (which == 0 ? 0.5f : 0.38f),
	                   dials[which].y + dials[which].height * 0.54f };
}

static void
to_direction (const Pointed *p,
              gfloat        *out)
{
	out[0] = (gfloat) (cos (p->up) * sin (p->around));
	out[1] = (gfloat) sin (p->up);
	out[2] = (gfloat) (-cos (p->up) * cos (p->around));
}

/* Takes a click at @at, if it is on a dial. */
static void
click (Pointed *p,
       Vector2  at)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		const Vector2 middle = dial_middle (i);
		const gdouble x = at.x - middle.x;
		const gdouble y = at.y - middle.y;

		if (!CheckCollisionPointRec (at, dials[i]) || hypot (x, y) < 20.0)
			continue;
		if (i == 0)
		{
			p->around = atan2 (x, -y);
			p->has_around = TRUE;
		}
		else
		{
			p->up = atan2 (-y, MAX (x, 0.0));
			p->has_up = TRUE;
		}
	}
}

/* ==========================================================================
 * Checks
 * ========================================================================== */

/* Somebody who hears everything right with one head, and front for back with the
 * others, is given that one. */
static gint
self_test (void)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgHrtfFitting) fitting = lrg_hrtf_fitting_new (NULL, 1, &error);
	Pointed                   p = { 0.0, 0.0, FALSE, FALSE };
	const gchar              *plays;
	gdouble                   certainty;
	gfloat                    to[3];
	gboolean                  fine = TRUE;

	if (fitting == NULL)
	{
		g_printerr ("hrtf-fitting: %s\n", error->message);
		return 1;
	}
	while ((plays = lrg_hrtf_fitting_get_trial (fitting, to)) != NULL)
	{
		g_autoptr(LrgWaveData) sound = lrg_hrtf_fitting_render (fitting, RATE);
		gfloat                 said[3];
		Vector2                at;
		gdouble                around = atan2 (to[0], -to[2]);
		const gdouble          up = asin (CLAMP (to[1], -1.0f, 1.0f));
		guint                  k;

		fine = fine && sound != NULL;
		if (strcmp (plays, "h13") != 0)
			around = G_PI - around;
		/* through the dials, as a player does it */
		at = dial_middle (0);
		at.x += (gfloat) (200.0 * sin (around));
		at.y -= (gfloat) (200.0 * cos (around));
		click (&p, at);
		at = dial_middle (1);
		at.x += (gfloat) (200.0 * cos (up));
		at.y -= (gfloat) (200.0 * sin (up));
		click (&p, at);
		to_direction (&p, said);
		for (k = 0; k < 3; k++)
			if (strcmp (plays, "h13") == 0 && fabsf (said[k] - to[k]) > 0.01f)
				fine = FALSE;
		(void) lrg_hrtf_fitting_answer (fitting, said);
	}
	plays = lrg_hrtf_fitting_get_best (fitting, &certainty);
	g_print ("%s after %u answers, %.0f %% sure\n", plays, lrg_hrtf_fitting_get_n_answers (fitting), 100.0 * certainty);
	fine = fine && strcmp (plays, "h13") == 0 && certainty > 0.95;
	g_print ("%s\n", fine ? "ok" : "FAILED");
	return fine ? 0 : 1;
}

/* ==========================================================================
 * The window
 * ========================================================================== */

static void
draw_ray (Vector2 middle,
          gdouble x,
          gdouble y,
          Color   color)
{
	const Vector2 end = { middle.x + DIAL_SIZE * (gfloat) x, middle.y + DIAL_SIZE * (gfloat) y };

	DrawLineEx (middle, end, 4.0f, Fade (color, 0.6f));
	DrawCircleV (end, 16.0f, color);
}

/* Your head from above, with the nose to the front. */
static void
draw_around (Font           font,
             const Pointed *p,
             const gfloat  *truth)
{
	static const gchar *const names[] = { "front", "right", "back", "left" };
	const Rectangle           box = dials[0];
	const Vector2             middle = dial_middle (0);
	guint                     i;

	DrawRectangleRounded (box, 0.04f, 8, PANEL);
	DrawTextEx (font, "1. around you, from above", (Vector2) { box.x + 28, box.y + 22 }, 30, 1, INK);
	DrawCircleLinesV (middle, DIAL_SIZE, DULL);
	for (i = 0; i < 24; i++)
	{
		const gfloat a = (gfloat) (i * G_PI / 12.0);
		const gfloat in = i % 6 == 0 ? 24.0f : 10.0f;

		DrawLineEx ((Vector2) { middle.x + sinf (a) * (DIAL_SIZE - in), middle.y - cosf (a) * (DIAL_SIZE - in) },
		            (Vector2) { middle.x + sinf (a) * DIAL_SIZE, middle.y - cosf (a) * DIAL_SIZE }, 2.0f, DULL);
	}
	for (i = 0; i < 4; i++)
	{
		const Vector2 size = MeasureTextEx (font, names[i], 26, 1);
		const gfloat  a = (gfloat) (i * G_PI / 2.0);
		const gfloat  far_off = DIAL_SIZE + (i % 2 == 0 ? 30.0f : 60.0f);

		DrawTextEx (font, names[i], (Vector2) { middle.x + sinf (a) * far_off - size.x / 2, middle.y - cosf (a) * far_off - size.y / 2 }, 26, 1, DULL);
	}
	DrawTriangle ((Vector2) { middle.x, middle.y - 62 }, (Vector2) { middle.x - 13, middle.y - 38 }, (Vector2) { middle.x + 13, middle.y - 38 }, INK);
	DrawCircleV ((Vector2) { middle.x - 42, middle.y }, 11, INK);
	DrawCircleV ((Vector2) { middle.x + 42, middle.y }, 11, INK);
	DrawCircleV (middle, 42, INK);
	if (truth != NULL)
	{
		const gdouble size = MAX (hypot (truth[0], truth[2]), 1e-6);

		draw_ray (middle, truth[0] / size, truth[2] / size, FINE);
	}
	if (p->has_around)
		draw_ray (middle, sin (p->around), -cos (p->around), MARK);
}

/* How high, as half a circle: the same for what is in front and behind. */
static void
draw_up (Font           font,
         const Pointed *p,
         const gfloat  *truth)
{
	const Rectangle box = dials[1];
	const Vector2   middle = dial_middle (1);
	gint            i;

	DrawRectangleRounded (box, 0.04f, 8, PANEL);
	DrawTextEx (font, "2. how high", (Vector2) { box.x + 28, box.y + 22 }, 30, 1, INK);
	DrawCircleSectorLines (middle, DIAL_SIZE, -90.0f, 90.0f, 48, DULL);
	for (i = -90; i <= 90; i += 15)
	{
		const gfloat  a = (gfloat) (i * G_PI / 180.0);
		const gfloat  in = i % 45 == 0 ? 24.0f : 10.0f;
		const gchar  *name = i == 90 ? "over you" : i == 45 ? "45 up" : i == 0 ? "level with your ears" : i == -45 ? "45 down" : "under you";

		DrawLineEx ((Vector2) { middle.x + cosf (a) * (DIAL_SIZE - in), middle.y - sinf (a) * (DIAL_SIZE - in) },
		            (Vector2) { middle.x + cosf (a) * DIAL_SIZE, middle.y - sinf (a) * DIAL_SIZE }, 2.0f, DULL);
		if (i % 45 == 0)
			DrawTextEx (font, name, (Vector2) { middle.x + cosf (a) * (DIAL_SIZE + 28), middle.y - sinf (a) * (DIAL_SIZE + 24) - 13 }, 26, 1, DULL);
	}
	DrawEllipse ((gint) middle.x, (gint) middle.y, 38, 48, INK);
	if (truth != NULL)
		draw_ray (middle, hypot (truth[0], truth[2]), -truth[1], FINE);
	if (p->has_up)
		draw_ray (middle, cos (p->up), -sin (p->up), MARK);
}

static gboolean
draw_button (Font         font,
             Rectangle    box,
             const gchar *text,
             gboolean     ready,
             Vector2      mouse)
{
	const gboolean over = ready && CheckCollisionPointRec (mouse, box);
	const Vector2  size = MeasureTextEx (font, text, 28, 1);

	DrawRectangleRounded (box, 0.3f, 8, over ? FAINT : PANEL);
	DrawRectangleRoundedLinesEx (box, 0.3f, 8, 2.0f, ready ? DULL : FAINT);
	DrawTextEx (font, text, (Vector2) { box.x + (box.width - size.x) / 2, box.y + (box.height - size.y) / 2 }, 28, 1, ready ? INK : FAINT);
	return over && IsMouseButtonPressed (MOUSE_BUTTON_LEFT);
}

/* What came out, and how to use it. */
static void
draw_result (Font                font,
             LrgHrtfFitting     *fitting,
             const gchar *const *names)
{
	gdouble       certainty;
	const gchar  *best = lrg_hrtf_fitting_get_best (fitting, &certainty);
	gfloat        y = 440.0f;
	guint         i;

	DrawRectangleRounded ((Rectangle) { 60, 190, 1800, 640 }, 0.04f, 8, PANEL);
	DrawTextEx (font, TextFormat ("%s hears most like you", GetFileName (best)), (Vector2) { 100, 230 }, 50, 2, FINE);
	DrawTextEx (font, TextFormat (certainty > 0.9 ? "%.0f %% sure" : "%.0f %% sure: others are nearly as good for you", 100.0 * certainty),
	            (Vector2) { 100, 300 }, 30, 1, INK);
	DrawTextEx (font, "head", (Vector2) { 100, 380 }, 26, 1, DULL);
	DrawTextEx (font, "answers", (Vector2) { 360, 380 }, 26, 1, DULL);
	DrawTextEx (font, "off by", (Vector2) { 600, 380 }, 26, 1, DULL);
	DrawTextEx (font, "front for back", (Vector2) { 840, 380 }, 26, 1, DULL);
	DrawTextEx (font, "up for down", (Vector2) { 1160, 380 }, 26, 1, DULL);
	for (i = 0; names[i] != NULL && y < 790.0f; i++, y += 46.0f)
	{
		gdouble     angle, front_back, up_down;
		const guint n = lrg_hrtf_fitting_get_score (fitting, names[i], &angle, &front_back, &up_down);
		const Color color = strcmp (names[i], best) == 0 ? FINE : INK;

		if (n == 0)
			continue;
		{
			g_autofree gchar *name = g_path_get_basename (names[i]);

			DrawTextEx (font, name, (Vector2) { 100, y }, 28, 1, color);
		}
		DrawTextEx (font, TextFormat ("%u", n), (Vector2) { 360, y }, 28, 1, color);
		DrawTextEx (font, TextFormat ("%.0f degrees", angle), (Vector2) { 600, y }, 28, 1, color);
		DrawTextEx (font, TextFormat ("%.0f %%", 100.0 * front_back), (Vector2) { 840, y }, 28, 1, color);
		DrawTextEx (font, TextFormat ("%.0f %%", 100.0 * up_down), (Vector2) { 1160, y }, 28, 1, color);
	}
}

/* ==========================================================================
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autoptr(LrgHrtfFitting) fitting = NULL;
	g_autoptr(GrlSound)       sound = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	g_auto(GStrv)             opt_heads = NULL;
	gint                      opt_frames = 5;
	gint                      opt_seed = -1;
	gint                      opt_answers = 0;
	gboolean                  opt_show = FALSE;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	RenderTexture2D           canvas;
	Font                      font;
	Pointed                   p = { 0.0, 0.0, FALSE, FALSE };
	gfloat                    truth[3] = { 0.0f, 0.0f, -1.0f };
	gboolean                  shown = FALSE;
	gboolean                  stopped = FALSE;
	gboolean                  play = TRUE;
	gint                      frame = 0;
	GOptionEntry entries[] = {
		{ "show", 0, 0, G_OPTION_ARG_NONE, &opt_show, "Show after each answer where the sound was; to practise, for the result is less honest", NULL },
		{ "seed", 0, 0, G_OPTION_ARG_INT, &opt_seed, "The order of the sounds (default: another each time)", "N" },
		{ "answers", 0, 0, G_OPTION_ARG_INT, &opt_answers, "Begin with N answers given, some of them wrong; for a screenshot", "N" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot, "Save a PNG after --frames frames and exit", "FILE" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 5)", "N" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Check the test itself, without a window", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &opt_heads, NULL, "[HEAD...]" },
		{ NULL }
	};

	context = g_option_context_new ("- which measured head hears most like you, for headphones");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"HEAD is a name (lrghrtf list) or a .rhrtf file; without any, all there are.\n\n"
		"Examples:\n"
		"  hrtf-fitting\n"
		"  hrtf-fitting --show\n"
		"  hrtf-fitting ku100 my-ears.rhrtf\n"
		"  hrtf-fitting --seed 1 --answers 20 --screenshot fitting.png\n"
		"  hrtf-fitting --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_self_test)
		return self_test ();
	fitting = lrg_hrtf_fitting_new ((const gchar *const *) opt_heads,
	                                opt_seed >= 0 ? (guint64) opt_seed : (guint64) g_get_real_time (), &error);
	if (fitting == NULL)
	{
		g_printerr ("hrtf-fitting: %s\n", error->message);
		return 1;
	}
	if (opt_heads == NULL)
		opt_heads = lrg_hrtf_list_names ();
	while (opt_answers-- > 0 && lrg_hrtf_fitting_get_trial (fitting, truth) != NULL)
	{
		/* right with the first head, and worse with those that begin with an h */
		if (lrg_hrtf_fitting_get_trial (fitting, NULL)[0] == 'h' && opt_answers % 3 != 0)
			truth[2] = -truth[2];
		truth[1] += 0.2f;
		(void) lrg_hrtf_fitting_answer (fitting, truth);
	}

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (1920, 1080, "libregnum - which head hears like you");
	grl_window_set_target_fps (window, 60);
	canvas = LoadRenderTexture (1920, 1080);
	font = GetFontDefault ();
	if (opt_screenshot == NULL)
		(void) grl_audio_device_get_default ();
	else
	{
		p = (Pointed) { 0.7, 0.6, TRUE, TRUE };
		shown = opt_show;
		(void) lrg_hrtf_fitting_get_trial (fitting, truth);
	}

	while (!grl_window_should_close (window))
	{
		const Vector2  raw = GetMousePosition ();
		const Vector2  mouse = { raw.x * 1920.0f / (gfloat) GetScreenWidth (), raw.y * 1080.0f / (gfloat) GetScreenHeight () };
		const gboolean over = stopped || lrg_hrtf_fitting_get_trial (fitting, NULL) == NULL;
		const gboolean ready = p.has_around && p.has_up;
		gboolean       next = IsKeyPressed (KEY_ENTER) && (ready || shown);
		gboolean       lost = IsKeyPressed (KEY_X) && !shown;

		if (!over && !shown && IsMouseButtonDown (MOUSE_BUTTON_LEFT))
			click (&p, mouse);
		if (!over && !shown && IsKeyPressed (KEY_SPACE))
			play = TRUE;
		if (!over && play && opt_screenshot == NULL)
		{
			g_autoptr(LrgWaveData) wave = lrg_hrtf_fitting_render (fitting, RATE);

			g_clear_object (&sound);
			sound = wave != NULL ? lrg_wave_data_to_sound (wave) : NULL;
			if (sound != NULL)
				grl_sound_play (sound);
		}
		play = FALSE;

		grl_window_begin_drawing (window);
		BeginTextureMode (canvas);
		ClearBackground (GROUND);
		DrawTextEx (font, "Which head hears like you?", (Vector2) { 60, 40 }, 50, 2, INK);
		if (over)
		{
			DrawTextEx (font, "Put it into the audio settings as \"head\", with \"listening: headphones\".", (Vector2) { 60, 112 }, 30, 1, MARK);
			draw_result (font, fitting, (const gchar *const *) opt_heads);
		}
		else
		{
			DrawTextEx (font, "With headphones on and your eyes shut: where was the noise? Then click it in both pictures.", (Vector2) { 60, 112 }, 30, 1, MARK);
			draw_around (font, &p, shown ? truth : NULL);
			draw_up (font, &p, shown ? truth : NULL);
			if (draw_button (font, (Rectangle) { 60, 870, 420, 70 }, "Space  hear it again", !shown, mouse))
				play = TRUE;
			if (draw_button (font, (Rectangle) { 520, 870, 420, 70 }, "X  I cannot say", !shown, mouse))
				lost = TRUE;
			if (draw_button (font, (Rectangle) { 980, 870, 420, 70 }, shown ? "Enter  go on" : "Enter  it was there", ready || shown, mouse))
				next = TRUE;
			if (draw_button (font, (Rectangle) { 1440, 870, 420, 70 }, "Q  enough, show me", TRUE, mouse) || IsKeyPressed (KEY_Q))
				stopped = TRUE;
			{
				const guint  done = lrg_hrtf_fitting_get_n_answers (fitting);
				const guint  left = lrg_hrtf_fitting_get_n_left (fitting);
				const gfloat part = (gfloat) done / (gfloat) (done + left);

				DrawRectangleRounded ((Rectangle) { 60, 980, 1800, 16 }, 1.0f, 8, PANEL);
				DrawRectangleRounded ((Rectangle) { 60, 980, 1800 * MAX (part, 0.01f), 16 }, 1.0f, 8, MARK);
				DrawTextEx (font, TextFormat ("%u answers, %u more at most", done, left), (Vector2) { 60, 1012 }, 26, 1, DULL);
			}
		}
		EndTextureMode ();
		DrawTexturePro (canvas.texture, (Rectangle) { 0, 0, 1920, -1080 },
		                (Rectangle) { 0, 0, (gfloat) GetScreenWidth (), (gfloat) GetScreenHeight () }, (Vector2) { 0, 0 }, 0.0f, WHITE);
		grl_window_end_drawing (window);

		if (!over && !stopped && opt_screenshot == NULL && (next || lost))
		{
			if (!shown)
			{
				gfloat said[3];

				(void) lrg_hrtf_fitting_get_trial (fitting, truth);
				to_direction (&p, said);
				(void) lrg_hrtf_fitting_answer (fitting, lost ? NULL : said);
				shown = opt_show;
			}
			else
				shown = FALSE;
			if (!shown)
			{
				memset (&p, 0, sizeof p);
				play = TRUE;
			}
		}
		if (opt_screenshot != NULL && ++frame >= opt_frames)
		{
			Image image = LoadImageFromTexture (canvas.texture);

			ImageFlipVertical (&image);
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("hrtf-fitting: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
	}
	UnloadRenderTexture (canvas);
	if (lrg_hrtf_fitting_get_n_answers (fitting) > 0)
	{
		gdouble certainty;

		g_print ("audio:\n  listening: headphones\n  head: %s\n", lrg_hrtf_fitting_get_best (fitting, &certainty));
		g_printerr ("%.0f %% sure, after %u answers\n", 100.0 * certainty, lrg_hrtf_fitting_get_n_answers (fitting));
	}
	return 0;
}
