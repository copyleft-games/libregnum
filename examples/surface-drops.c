/* surface-drops.c - drops that cling, run, join and fall
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Build: make -C examples run-surface-drops
 *
 *   surface-drops bottle|window|arm|blood [--film FILE] [--picture FILE SECOND] [--from S] [--to S]
 *                 [--fast N] [--bench] [--warm FILE SECONDS]
 *
 * --warm: lets that much time pass without a picture and saves the drops; with a
 * file that is there it goes on from them.
 *
 * bottle: one out of the refrigerator sweats, the beads join and run down.
 * window: rain on a pane, seen from inside.
 * arm: comes out of a bath, is held up, turned, hangs and is shaken.
 * blood: floats without weight, meets a wall and a visor, and clings.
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
	gdouble      from;
	gdouble      to;
	const gchar *text;
} Caption;

typedef struct
{
	GrlWindow          *window;
	LrgWorld3DRenderer *renderer;
	GrlRenderTexture   *target;
	LrgWorld3D         *world;
	FILE               *pipe;
	const gchar        *data;
	const gchar        *film;
	const gchar        *picture;
	gdouble             moment;
	gdouble             from;
	gdouble             to;
	guint               fast;        /* so many steps a picture */
	gboolean            bench;
	const gchar        *warm;
	gdouble             warm_time;
	guint               frame;
	const Caption      *captions;
	guint               n_captions;
} Stage;

static gboolean
stage_open (Stage       *stage,
            const gchar *title,
            const gchar *file)
{
	g_autofree gchar   *path = g_build_filename (stage->data, "surface-drops", file, NULL);
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgLevel) level = NULL;
	const gboolean      hidden = stage->film != NULL || stage->picture != NULL || stage->bench;

	SetTraceLogLevel (LOG_WARNING);
	if (hidden)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (WIDTH, HEIGHT, title);
	if (!IsWindowReady ())
	{
		g_printerr ("surface-drops: no window\n");
		return FALSE;
	}
	stage->renderer = lrg_world3d_renderer_new ();
	if (hidden)
		stage->target = grl_render_texture_new (WIDTH, HEIGHT);
	stage->world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, stage->world, &error);
	if (level == NULL)
	{
		g_printerr ("surface-drops: %s\n", error->message);
		return FALSE;
	}
	if (stage->film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (stage->film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - "
		                                             "-c:v libx264 -crf 18 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage->pipe = popen (command, "w");
	}
	return TRUE;
}

/* The camera of the level, somewhere else. */
static void
stage_look (Stage        *stage,
            const gfloat *from,
            const gfloat *to)
{
	LrgEntity3D *camera = lrg_world3d_find_by_name (stage->world, "Camera");
	gfloat       d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	const gfloat flat = sqrtf (d[0] * d[0] + d[2] * d[2]);
	const gfloat axis_x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat axis_y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat       up[4];
	gfloat       round[4];
	gfloat       q[4];
	gfloat       m[16];

	lrg_math3d_quat_from_axis_angle (axis_x, atan2f (d[1], flat), up);
	lrg_math3d_quat_from_axis_angle (axis_y, atan2f (-d[0], -d[2]), round);
	lrg_math3d_quat_multiply (round, up, q);
	lrg_math3d_compose_quat (from, q, one, m);
	lrg_entity3d_set_local_matrix (camera, m);
}

static gdouble
stage_time (const Stage *stage)
{
	return stage->frame / 60.0;
}

/* The words under the picture, now. */
static void
stage_caption (Stage *stage)
{
	const gdouble time = stage_time (stage);
	guint         i;

	for (i = 0; i < stage->n_captions; i++)
	{
		const Caption *c = &stage->captions[i];

		if (time >= c->from && time < c->to)
		{
			const int size = 20;
			const int w = MeasureText (c->text, size);

			DrawRectangle ((WIDTH - w) / 2 - 14, HEIGHT - 46, w + 28, 32, Fade (BLACK, 0.55f));
			DrawText (c->text, (WIDTH - w) / 2, HEIGHT - 40, size, RAYWHITE);
		}
	}
}

/* One step of the world, drawn where and when it is wanted; FALSE ends the run. */
static gboolean
stage_step (Stage *stage)
{
	gboolean on = TRUE;
	gdouble  time;

	lrg_world3d_step (stage->world, 1.0f / 60.0f);
	stage->frame++;
	time = stage_time (stage);
	if (stage->picture != NULL && time < stage->moment)
		return TRUE;
	if (stage->target == NULL && WindowShouldClose ())
		return FALSE;
	if (stage->film != NULL && (time < stage->from || stage->frame % MAX (stage->fast, 1) != 0))
		return TRUE;
	BeginDrawing ();
	lrg_world3d_renderer_render (stage->renderer, stage->world, NULL, stage->target, stage->target != NULL ? WIDTH : 0,
	                             stage->target != NULL ? HEIGHT : 0);
	rlDrawRenderBatchActive ();
	if (stage->target != NULL)
	{
		Image shot;

		grl_render_texture_begin (stage->target);
		stage_caption (stage);
		rlDrawRenderBatchActive ();
		memset (&shot, 0, sizeof shot);
		shot.data = rlReadScreenPixels (WIDTH, HEIGHT);
		grl_render_texture_end (stage->target);
		shot.width = WIDTH;
		shot.height = HEIGHT;
		shot.mipmaps = 1;
		shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		if (stage->pipe != NULL)
			on = fwrite (shot.data, 4, WIDTH * HEIGHT, stage->pipe) == WIDTH * HEIGHT;
		if (stage->picture != NULL)
		{
			ExportImage (shot, stage->picture);
			on = FALSE;
		}
		UnloadImage (shot);
	}
	else
		stage_caption (stage);
	EndDrawing ();
	return on && time < stage->to;
}

static void
stage_close (Stage *stage)
{
	if (stage->pipe != NULL)
		pclose (stage->pipe);
	g_clear_object (&stage->world);
	if (stage->renderer != NULL)
		lrg_world3d_renderer_release (stage->renderer);
	g_clear_object (&stage->renderer);
	g_clear_object (&stage->target);
	g_clear_object (&stage->window);
}

static void
say (LrgSurfaceDrops *drops)
{
	LrgSurfaceDropsTotals t;
	guint                 n;
	guint                 m;

	lrg_surface_drops_get_totals (drops, &t);
	(void) lrg_surface_drops_get_drops (drops, &n);
	(void) lrg_surface_drops_get_falling (drops, &m);
	g_print ("%u drops, %u fall; of %.2f ml: %.2f in drops, %.2f film, %.3f falling, %.2f dried, %.2f drunk, %.2f left\n", n, m, t.added * 1e6,
	         t.drops * 1e6, t.film * 1e6, t.falling * 1e6, t.dried * 1e6, t.drunk * 1e6, t.left * 1e6);
}

/* Drops as they are after a while: from the file, or worked out and put there. */
static gboolean
warmed (Stage           *stage,
        LrgSurfaceDrops *drops,
        void           (*step) (LrgSurfaceDrops *drops, gdouble time, gpointer data),
        gpointer         data)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgStateBuffer) state = NULL;
	g_autofree gchar         *bytes = NULL;
	gsize                     size;

	if (stage->warm == NULL)
		return TRUE;
	stage->frame = (guint) (stage->warm_time * 60.0);
	stage->from += stage->warm_time;
	stage->to += stage->warm_time;
	stage->moment += stage->warm_time;
	if (g_file_get_contents (stage->warm, &bytes, &size, NULL))
	{
		state = lrg_state_buffer_new_from_data ((const guint8 *) bytes, size);
		if (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (drops), state, &error))
			return TRUE;
		g_printerr ("surface-drops: %s\n", error->message);
		return FALSE;
	}
	{
		const gdouble dt = 1.0 / 60.0;
		gdouble       time;
		const guint8 *data_;

		for (time = 0.0; time < stage->warm_time; time += dt)
		{
			if (step != NULL)
				step (drops, time, data);
			lrg_surface_drops_advance (drops, dt);
		}
		state = lrg_state_buffer_new ();
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (drops), state);
		data_ = lrg_state_buffer_get_data (state, &size);
		if (!g_file_set_contents (stage->warm, (const gchar *) data_, (gssize) size, &error))
			g_printerr ("surface-drops: %s\n", error->message);
		say (drops);
		return FALSE;
	}
}

/* What it costs: what the thread of the game spends on the drops, and what the
 * card does to draw them. */
static void
bench (Stage           *stage,
       LrgSurfaceDrops *drops,
       gdouble          seconds)
{
	gint64  start;
	gdouble with;
	gdouble without;
	guint   n;
	guint   i;

	while (stage_time (stage) < seconds)
	{
		lrg_world3d_step (stage->world, 1.0f / 60.0f);
		stage->frame++;
	}
	start = g_get_monotonic_time ();
	for (i = 0; i < 120; i++)
		lrg_surface_drops_advance (drops, 1.0 / 60.0);
	g_print ("processor: %.2f ms a frame\n", (gdouble) (g_get_monotonic_time () - start) / 120e3);
	for (n = 0; n < 2; n++)
	{
		if (n == 1)
			(void) lrg_surface_drops_wipe (drops, NULL, 0.0f);
		for (i = 0; i < 130; i++)
		{
			if (i == 10)
			{
				UnloadImage (LoadImageFromTexture (*(Texture2D *) grl_texture_get_handle (grl_render_texture_get_texture (stage->target))));
				start = g_get_monotonic_time ();
			}
			lrg_world3d_renderer_render (stage->renderer, stage->world, NULL, stage->target, WIDTH, HEIGHT);
			rlDrawRenderBatchActive ();
		}
		UnloadImage (LoadImageFromTexture (*(Texture2D *) grl_texture_get_handle (grl_render_texture_get_texture (stage->target))));
		if (n == 0)
			with = (gdouble) (g_get_monotonic_time () - start) / 120e3;
		else
			without = (gdouble) (g_get_monotonic_time () - start) / 120e3;
	}
	g_print ("picture: %.2f ms with them, %.2f without: %.2f for them\n", with, without, with - without);
}

/* ==========================================================================
 * A cold bottle
 * ========================================================================== */

static const Caption bottle_captions[] = {
	{ 0.0, 60.0, "A bottle at 4 degrees in air of 26 degrees and 70 %: dew, ten times as fast as life" },
	{ 60.0, 130.0, "Beads grow and join: they cover the same share of the glass all the time" },
	{ 130.0, 1000.0, "Too heavy for their edge they run, take others along and leave clear lanes" }
};

static LrgMeshData *
new_bottle (void)
{
	/* half a litre: from the bottom up */
	static const gfloat outline[][2] = { { 0.0f, 0.004f }, { 0.024f, 0.001f }, { 0.031f, 0.002f }, { 0.0335f, 0.006f }, { 0.034f, 0.012f },
		{ 0.034f, 0.13f }, { 0.0335f, 0.142f }, { 0.031f, 0.155f }, { 0.026f, 0.170f }, { 0.0205f, 0.184f }, { 0.0165f, 0.198f },
		{ 0.0145f, 0.212f }, { 0.0138f, 0.232f }, { 0.0155f, 0.234f }, { 0.0155f, 0.240f }, { 0.0f, 0.240f } };
	g_autoptr(LrgMeshProfile) p = lrg_mesh_profile_new (FALSE);
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (outline); i++)
		lrg_mesh_profile_add_point (p, outline[i][0], outline[i][1], i > 1 && i < 12);
	return lrg_mesh_data_new_lathe (p, 128, 0.0f, (gfloat) (2.0 * G_PI), FALSE, NULL);
}

static int
run_bottle (Stage *stage)
{
	g_autoptr(LrgMeshData)              mesh = new_bottle ();
	g_autoptr(LrgMeshRendererComponent) drawn = NULL;
	g_autoptr(LrgMaterial)              glass = lrg_material_new ();
	g_autoptr(LrgEntity3D)              bottle = lrg_entity3d_new ();
	g_autoptr(LrgSurfaceDrops)          drops = NULL;
	g_autoptr(LrgSurfaceDropsComponent) shown = NULL;
	const gfloat                        from[3] = { 0.05f, 0.135f, 0.27f };
	const gfloat                        to[3] = { 0.0f, 0.112f, 0.0f };

	stage->captions = bottle_captions;
	stage->n_captions = G_N_ELEMENTS (bottle_captions);
	drops = lrg_surface_drops_new (mesh, NULL, 0.0025f, 20000, NULL);
	lrg_surface_drops_set_angles (drops, 65.0, 28.0);
	/* ten times life */
	lrg_surface_drops_set_air (drops, 10.0 * lrg_surface_drops_get_vapour_difference (277.0, 299.0, 0.7), 0.005);
	if (!warmed (stage, drops, NULL, NULL))
		return 0;
	if (!stage_open (stage, "a cold bottle", "kitchen.rlevel"))
		return 1;
	stage_look (stage, from, to);
	/* brown glass full of beer: nearly black from the outside */
	lrg_material_set_base_color (glass, 0.16f, 0.055f, 0.015f, 1.0f);
	lrg_material_set_roughness (glass, 0.06f);
	drawn = lrg_mesh_renderer_component_new_mesh_data (mesh);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (glass));
	lrg_entity3d_add_component (bottle, LRG_COMPONENT (drawn));
	shown = lrg_surface_drops_component_new (drops);
	lrg_entity3d_add_component (bottle, LRG_COMPONENT (shown));
	lrg_world3d_add_entity (stage->world, bottle);
	if (stage->bench)
	{
		bench (stage, drops, stage_time (stage) + 1.0);
		say (drops);
		return 0;
	}
	while (stage_step (stage))
		;
	say (drops);
	return 0;
}

int
main (int    argc,
      char **argv)
{
	Stage        stage;
	const gchar *what = argc > 1 ? argv[1] : "bottle";
	int          result = 1;
	int          i;
	g_autoptr(GError) error = NULL;

	memset (&stage, 0, sizeof stage);
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("surface-drops: %s\n", error->message);
		return 1;
	}
	stage.data = g_getenv ("LRG_EXAMPLE_DATA") != NULL ? g_getenv ("LRG_EXAMPLE_DATA") : "examples/data";
	stage.to = 1e9;
	stage.fast = 1;
	for (i = 2; i < argc; i++)
	{
		if (g_str_equal (argv[i], "--film") && i + 1 < argc)
			stage.film = argv[++i];
		else if (g_str_equal (argv[i], "--picture") && i + 2 < argc)
		{
			stage.picture = argv[++i];
			stage.moment = g_ascii_strtod (argv[++i], NULL);
		}
		else if (g_str_equal (argv[i], "--from") && i + 1 < argc)
			stage.from = g_ascii_strtod (argv[++i], NULL);
		else if (g_str_equal (argv[i], "--to") && i + 1 < argc)
			stage.to = g_ascii_strtod (argv[++i], NULL);
		else if (g_str_equal (argv[i], "--fast") && i + 1 < argc)
			stage.fast = (guint) atoi (argv[++i]);
		else if (g_str_equal (argv[i], "--warm") && i + 2 < argc)
		{
			stage.warm = argv[++i];
			stage.warm_time = g_ascii_strtod (argv[++i], NULL);
		}
		else if (g_str_equal (argv[i], "--bench"))
			stage.bench = TRUE;
	}
	if (g_str_equal (what, "bottle"))
		result = run_bottle (&stage);
	else
		g_printerr ("surface-drops bottle|window|arm|blood [--film FILE] [--picture FILE SECOND]\n");
	stage_close (&stage);
	return result;
}
