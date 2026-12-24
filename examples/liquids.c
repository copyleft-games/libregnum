/* liquids.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquids in levels: a flat that floods through a broken wall while the
 * furniture floats away.
 *
 *   liquids --flat --film flat.mp4        a film of it
 *   liquids --flat --picture 3 flat.png   one moment
 *   liquids --flat                        in a window
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define WIDTH  (1280)
#define HEIGHT (720)

typedef struct
{
	GrlWindow          *window;
	LrgWorld3DRenderer *renderer;
	GrlRenderTexture   *target;
	FILE               *pipe;
	const gchar        *film;
	const gchar        *picture;
	gdouble             moment;
	gboolean            window_only;
} Stage;

static gboolean
stage_open (Stage       *stage,
            const gchar *title)
{
	SetTraceLogLevel (LOG_WARNING);
	if (!stage->window_only)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (WIDTH, HEIGHT, title);
	if (!IsWindowReady ())
	{
		g_printerr ("liquids: no window\n");
		return FALSE;
	}
	stage->renderer = lrg_world3d_renderer_new ();
	/* the window may have another size than was asked for */
	if (!stage->window_only)
		stage->target = grl_render_texture_new (WIDTH, HEIGHT);
	if (stage->film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (stage->film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - "
		                                             "-c:v libx264 -crf 18 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage->pipe = popen (command, "w");
	}
	return TRUE;
}

/* One frame: to the window, to the film, or to the picture when its moment
 * has come.  FALSE ends the run. */
static gboolean
stage_show (Stage       *stage,
            LrgWorld3D  *world,
            gdouble      time)
{
	gboolean on = TRUE;

	if (stage->picture != NULL && time < stage->moment)
		return TRUE;
	if (stage->window_only && WindowShouldClose ())
		return FALSE;
	BeginDrawing ();
	lrg_world3d_renderer_render (stage->renderer, world, NULL, stage->target, stage->target != NULL ? WIDTH : 0,
	                             stage->target != NULL ? HEIGHT : 0);
	rlDrawRenderBatchActive ();
	if (stage->target != NULL)
	{
		Image shot;

		memset (&shot, 0, sizeof shot);
		grl_render_texture_begin (stage->target);
		shot.data = rlReadScreenPixels (WIDTH, HEIGHT);
		grl_render_texture_end (stage->target);
		shot.width = WIDTH;
		shot.height = HEIGHT;
		shot.mipmaps = 1;
		shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		if (stage->pipe != NULL)
			on = fwrite (shot.data, 4, (gsize) shot.width * (gsize) shot.height, stage->pipe) ==
			     (gsize) shot.width * (gsize) shot.height;
		if (stage->picture != NULL)
		{
			ExportImage (shot, stage->picture);
			on = FALSE;
		}
		UnloadImage (shot);
	}
	EndDrawing ();
	return on;
}

static void
stage_close (Stage *stage)
{
	if (stage->pipe != NULL)
		pclose (stage->pipe);
	lrg_world3d_renderer_release (stage->renderer);
	g_clear_object (&stage->renderer);
	g_clear_object (&stage->target);
	g_clear_object (&stage->window);
}

/* ==========================================================================
 * The flat
 * ========================================================================== */

static int
run_flat (Stage       *stage,
          const gchar *data)
{
	const gfloat              hit[3] = { -0.12f, 0.7f, 3.5f };
	const gfloat              push[3] = { 700.0f, 0.0f, 0.0f };
	g_autofree gchar         *path = g_build_filename (data, "liquid", "flat.rlevel", NULL);
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgLevel)       level = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GPtrArray)      found = NULL;
	LrgLiquidComponent       *liquid;
	LrgDestructibleComponent *wall;
	gdouble                   spent = 0.0;
	gdouble                   worst = 0.0;
	guint                     frame;

	if (!stage_open (stage, "liquids: a flat floods"))
		return 1;
	level = lrg_level_load_world3d (path, world, &error);
	if (level == NULL)
	{
		g_printerr ("liquids: %s\n", error->message);
		return 1;
	}
	lrg_world3d_ensure_physics (world);
	found = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	liquid = g_ptr_array_index (found, 0);
	g_ptr_array_unref (found);
	{
		/* what stood in the tank for a while is not clear any more */
		LrgWaterSurface *surface = lrg_liquid_component_get_surface (liquid);
		const GrlColor   murk = { 52, 62, 46, 255 };
		const GrlColor   foam = { 214, 214, 200, 255 };

		lrg_world3d_step (world, 1.0f / 60.0f);
		lrg_water_surface_set_absorption (surface, 4.5f, 3.6f, 4.2f);
		lrg_water_surface_set_colors (surface, &murk, &murk, &foam);
		lrg_water_surface_set_environment_reflection (surface, 1.0f);
		lrg_water_surface_set_ripples (surface, 0.10f, 1.2f, 0.12f);
	}
	found = lrg_world3d_get_components_of_type (world, LRG_TYPE_DESTRUCTIBLE_COMPONENT);
	wall = g_ptr_array_index (found, 0);
	for (frame = 0; frame < 60 * 22; frame++)
	{
		gint64  start;
		gdouble ms;

		if (frame == 90 && !lrg_destructible_component_fracture (wall, hit, push, &error))
		{
			g_printerr ("liquids: %s\n", error->message);
			return 1;
		}
		start = g_get_monotonic_time ();
		lrg_world3d_step (world, 1.0f / 60.0f);
		ms = (gdouble) (g_get_monotonic_time () - start) / 1000.0;
		spent += frame > 1 ? ms : 0.0;
		worst = MAX (worst, frame > 1 ? ms : 0.0);
		if (!stage_show (stage, world, frame / 60.0))
			break;
	}
	g_print ("the world took %.2f ms a frame on the processor, %.2f at worst; %.2f m3 are in the house and tank\n",
	         spent / MAX (frame, 1u), worst, lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid)));
	stage_close (stage);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *data = NULL;
	static gboolean    flat = FALSE;
	static gdouble     moment = -1.0;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "flat", 0, 0, G_OPTION_ARG_NONE, &flat, "A flat floods through a broken wall", NULL },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to FILE (needs ffmpeg)", "FILE" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture after SECONDS to the file named last", "SECONDS" },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Where the levels are (data)", "DIR" },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &rest, NULL, "[PICTURE]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- liquids in levels");
	g_autoptr(GError)         error = NULL;
	Stage                     stage;

	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("liquids: %s\n", error->message);
		return 2;
	}
	memset (&stage, 0, sizeof stage);
	stage.film = film;
	if (moment >= 0.0)
	{
		if (rest == NULL || rest[0] == NULL)
		{
			g_printerr ("liquids: --picture needs a file\n");
			return 2;
		}
		stage.picture = rest[0];
		stage.moment = moment;
	}
	stage.window_only = film == NULL && moment < 0.0;
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("liquids: %s\n", error->message);
		return 1;
	}
	(void) flat;
	return run_flat (&stage, data != NULL ? data : "data");
}
