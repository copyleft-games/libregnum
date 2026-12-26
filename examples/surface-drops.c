/* surface-drops.c - drops that cling, run, join and fall
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Build: make -C examples run-surface-drops
 *
 *   surface-drops bottle|window|arm|sleeve|jackets|people|blood [--film FILE] [--picture FILE SECOND] [--from S] [--to S]
 *                 [--fast N] [--bench] [--warm FILE SECONDS]
 *
 * --warm: lets that much time pass without a picture and saves the drops; with a
 * file that is there it goes on from them.
 *
 * bottle: one out of the refrigerator sweats, the beads join and run down.
 * window: rain on a pane, seen from inside.
 * arm: comes out of a bath, is held up, turned, hangs and is shaken.
 * sleeve: cotton that gets wet, and clings.
 * jackets: rain on waxed cotton beside wool.
 * people: what twenty of them in the rain cost.
 * blood: floats without weight, meets a wall and a visor, and clings.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

static const gchar *license_text =
	"surface-drops - drops that cling, run, join and fall\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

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

static gint
by_size (gconstpointer a,
         gconstpointer b)
{
	const gdouble x = *(const gdouble *) a;
	const gdouble y = *(const gdouble *) b;

	return (x > y) - (x < y);
}

/* Milliseconds from the start of a picture until the card is through with it. */
static gdouble
picture (Stage *stage)
{
	const gint64 start = g_get_monotonic_time ();

	lrg_world3d_renderer_render (stage->renderer, stage->world, NULL, stage->target, WIDTH, HEIGHT);
	rlDrawRenderBatchActive ();
	UnloadImage (LoadImageFromTexture (*(Texture2D *) grl_texture_get_handle (grl_render_texture_get_texture (stage->target))));
	return (gdouble) (g_get_monotonic_time () - start) / 1e3;
}

/* By how much a picture with them takes longer than one without: the middle of many
 * pairs, as others may be at work on the machine. */
static gdouble
pictures (Stage                     *stage,
          LrgSurfaceDropsComponent **shown,
          guint                      n_shown,
          gdouble                   *out_without)
{
	gdouble more[61];
	gdouble without[61];
	guint   i;
	guint   k;

	for (i = 0; i < G_N_ELEMENTS (more) + 4; i++)
	{
		const guint j = i < 4 ? 0 : i - 4;

		for (k = 0; k < n_shown; k++)
			lrg_component_set_enabled (LRG_COMPONENT (shown[k]), FALSE);
		without[j] = picture (stage);
		for (k = 0; k < n_shown; k++)
			lrg_component_set_enabled (LRG_COMPONENT (shown[k]), TRUE);
		more[j] = picture (stage) - without[j];
	}
	qsort (more, G_N_ELEMENTS (more), sizeof *more, by_size);
	qsort (without, G_N_ELEMENTS (without), sizeof *without, by_size);
	*out_without = without[G_N_ELEMENTS (without) / 2];
	return more[G_N_ELEMENTS (more) / 2];
}

/* What the drops cost, in each quality, near and eight times as far away. */
static void
bench (Stage                    *stage,
       LrgSurfaceDropsComponent *shown,
       const gfloat             *from,
       const gfloat             *to,
       gdouble                   seconds)
{
	static const gchar *names[] = { "low", "high", "full" };
	LrgSurfaceDrops    *drops = lrg_surface_drops_component_get_drops (shown);
	const gfloat        away[3] = { to[0] + 8.0f * (from[0] - to[0]), to[1] + 8.0f * (from[1] - to[1]), to[2] + 8.0f * (from[2] - to[2]) };
	gint64              start;
	guint               far;
	gdouble             least = G_MAXDOUBLE;
	guint               round;
	guint               quality;
	guint               n;
	guint               i;

	while (stage_time (stage) < seconds)
	{
		lrg_world3d_step (stage->world, 1.0f / 60.0f);
		stage->frame++;
		if (drops == NULL)
			drops = lrg_surface_drops_component_get_drops (shown);
	}
	for (round = 0; round < 12; round++)
	{
		start = g_get_monotonic_time ();
		for (i = 0; i < 10; i++)
			lrg_surface_drops_advance (drops, 1.0 / 60.0);
		least = MIN (least, (gdouble) (g_get_monotonic_time () - start) / 10e3);
	}
	(void) lrg_surface_drops_get_drops (drops, &n);
	g_print ("%u drops; processor: %.2f ms a frame, the quickest of 12 rounds\n", n, least);
	for (far = 0; far < 2; far++)
	{
		stage_look (stage, far ? away : from, to);
		for (quality = 0; quality < 3; quality++)
		{
			gdouble without;
			gdouble more;

			g_object_set (shown, "quality", quality, NULL);
			more = pictures (stage, &shown, 1, &without);
			g_print ("%s, %s: %.2f ms of a picture of %.2f\n", far ? "far" : "near", names[quality], more, without);
		}
	}
}

/* ==========================================================================
 * A cold bottle
 * ========================================================================== */

static const Caption bottle_captions[] = {
	{ 0.0, 380.0, "A bottle at 4 degrees in air of 26 degrees and 70 %: dew, a hundred times as fast as life" },
	{ 380.0, 430.0, "Beads grow and join: they cover the same share of the glass all the time" },
	{ 430.0, 2000.0, "Too heavy for their edge they run, take others along and leave clear lanes" }
};

static LrgMeshData *
new_bottle (void)
{
	/* half a litre: from the bottom up */
	static const gfloat outline[][2] = { { 0.0f, 0.004f }, { 0.024f, 0.001f }, { 0.031f, 0.002f }, { 0.0335f, 0.006f }, { 0.034f, 0.012f },
		{ 0.034f, 0.029f }, { 0.034f, 0.046f }, { 0.034f, 0.063f }, { 0.034f, 0.080f }, { 0.034f, 0.097f }, { 0.034f, 0.114f }, { 0.034f, 0.130f }, { 0.0335f, 0.142f }, { 0.031f, 0.155f }, { 0.026f, 0.170f }, { 0.0205f, 0.184f }, { 0.0165f, 0.198f },
		{ 0.0145f, 0.212f }, { 0.0138f, 0.232f }, { 0.0155f, 0.234f }, { 0.0155f, 0.240f }, { 0.0f, 0.240f } };
	g_autoptr(LrgMeshProfile) p = lrg_mesh_profile_new (FALSE);
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (outline); i++)
		lrg_mesh_profile_add_point (p, outline[i][0], outline[i][1], i > 1 && i < 18);
	return lrg_mesh_data_new_lathe (p, 112, 0.0f, (gfloat) (2.0 * G_PI), FALSE, NULL);
}

typedef struct
{
	LrgSurfaceDrops *table;
} Foot;

/* What runs off the bottle stands round its foot. */
static gboolean
on_table (const gfloat *from,
          const gfloat *to,
          gdouble       volume,
          const gfloat *velocity,
          gpointer      data)
{
	Foot        *foot = data;
	const gfloat r = MAX (hypotf (from[0], from[2]), 1e-4f);
	const gfloat at[3] = { from[0] * MAX (0.037f / r, 1.0f), 0.0f, from[2] * MAX (0.037f / r, 1.0f) };

	return to[1] < 0.0008f && lrg_surface_drops_add (foot->table, at, 0.01f, volume, NULL, 0.0f);
}

static int
run_bottle (Stage *stage)
{
	static const gfloat                 top[12] = { -0.20f, 0.0f, -0.20f, -0.20f, 0.0f, 0.20f, 0.20f, 0.0f, 0.20f, 0.20f, 0.0f, -0.20f };
	static const guint32                two[6] = { 0, 1, 2, 0, 2, 3 };
	g_autoptr(LrgMeshData)              mesh = new_bottle ();
	g_autoptr(LrgMeshData)              flat = lrg_mesh_data_new_from_triangles (top, 12, two, 6, NULL);
	g_autoptr(LrgMeshRendererComponent) drawn = NULL;
	g_autoptr(LrgMaterial)              glass = lrg_material_new ();
	g_autoptr(LrgEntity3D)              bottle = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              wet = lrg_entity3d_new ();
	g_autoptr(LrgSurfaceDrops)          drops = NULL;
	g_autoptr(LrgSurfaceDrops)          table = lrg_surface_drops_new (flat, NULL, 0.01f, 2000, NULL);
	g_autoptr(LrgSurfaceDropsComponent) shown = NULL;
	g_autoptr(LrgSurfaceDropsComponent) pool = NULL;
	const gfloat                        from[3] = { 0.066f, 0.128f, 0.220f };
	const gfloat                        to[3] = { 0.003f, 0.056f, 0.0f };
	Foot                                foot = { table };

	stage->captions = bottle_captions;
	stage->n_captions = G_N_ELEMENTS (bottle_captions);
	drops = lrg_surface_drops_new (mesh, NULL, 0.0022f, 30000, NULL);
	lrg_surface_drops_set_angles (drops, 62.0, 22.0);
	lrg_surface_drops_set_patches (drops, 0.03, 0.35);
	/* Dew lets go of real panes when its drops are 1 to 1.8 mm wide at the foot
	 * (arXiv 2509.12736), for each that joins another shakes it loose; without that
	 * they would grow to 3 */
	(void) lrg_surface_drops_set_constant (drops, "grip", 0.35);
	/* ten times life */
	lrg_surface_drops_set_air (drops, 10.0 * lrg_surface_drops_get_vapour_difference (277.0, 299.0, 0.7), 0.005);
	/* varnished wood */
	lrg_surface_drops_set_angles (table, 62.0, 12.0);
	lrg_surface_drops_set_land (drops, on_table, &foot, NULL);
	if (!warmed (stage, drops, NULL, NULL))
		return 0;
	if (!stage_open (stage, "a cold bottle", "kitchen.rlevel"))
		return 1;
	stage_look (stage, from, to);
	/* green glass with beer in it */
	lrg_material_set_base_color (glass, 0.035f, 0.115f, 0.030f, 1.0f);
	lrg_material_set_roughness (glass, 0.05f);
	drawn = lrg_mesh_renderer_component_new_mesh_data (mesh);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (glass));
	lrg_entity3d_add_component (bottle, LRG_COMPONENT (drawn));
	shown = lrg_surface_drops_component_new (drops);
	lrg_entity3d_add_component (bottle, LRG_COMPONENT (shown));
	lrg_world3d_add_entity (stage->world, bottle);
	pool = lrg_surface_drops_component_new (table);
	lrg_entity3d_add_component (wet, LRG_COMPONENT (pool));
	lrg_world3d_add_entity (stage->world, wet);
	if (stage->bench)
		bench (stage, shown, from, to, stage_time (stage) + 1.0);
	else
		while (stage_step (stage))
			;
	say (drops);
	say (table);
	lrg_surface_drops_set_land (drops, NULL, NULL, NULL);
	return 0;
}

/* ==========================================================================
 * Rain on a window
 * ========================================================================== */

static const Caption window_captions[] = {
	{ 0.0, 74.0, "Rain of 12 mm an hour on a window, from inside" },
	{ 74.0, 78.5, "Drops sit until they are too heavy for their edge, then run" },
	{ 78.5, 83.0, "They take others along, and leave a thread that breaks into beads" },
	{ 83.0, 1000.0, "Each one is a lens: the house stands on its head in it" }
};

static void
rain_on (LrgSurfaceDrops *drops,
         gdouble          time,
         gpointer         data)
{
	/* the wind drives it against the pane; it faces -z */
	const gfloat way[3] = { 0.6f, -6.5f, 3.2f };

	(void) lrg_surface_drops_add_rain (drops, way, 12.0 / 3600.0 * 7.3 / 6.5, 1.0 / 60.0);
}

static int
run_window (Stage *stage)
{
	static const gfloat                 corners[12] = { -0.26f, 1.28f, 0.0f, -0.26f, 1.92f, 0.0f, 0.38f, 1.92f, 0.0f, 0.38f, 1.28f, 0.0f };
	static const guint32                indices[6] = { 0, 1, 2, 0, 2, 3 };
	g_autoptr(LrgMeshData)              mesh = lrg_mesh_data_new_from_triangles (corners, 12, indices, 6, NULL);
	g_autoptr(LrgSurfaceDrops)          drops = lrg_surface_drops_new (mesh, NULL, 0.008f, 12000, NULL);
	g_autoptr(LrgSurfaceDropsComponent) shown = NULL;
	g_autoptr(LrgEntity3D)              pane = lrg_entity3d_new ();
	const gfloat                        from[3] = { 0.05f, 1.55f, 0.36f };
	const gfloat                        to[3] = { 0.07f, 1.54f, 0.0f };

	stage->captions = window_captions;
	stage->n_captions = G_N_ELEMENTS (window_captions);
	/* a window that was cleaned some weeks ago */
	lrg_surface_drops_set_angles (drops, 50.0, 16.0);
	lrg_surface_drops_set_unevenness (drops, 0.35);
	if (!warmed (stage, drops, rain_on, NULL))
		return 0;
	if (!stage_open (stage, "rain on a window", "window.rlevel"))
		return 1;
	stage_look (stage, from, to);
	shown = lrg_surface_drops_component_new (drops);
	g_object_set (shown, "sleeps", FALSE, NULL);
	lrg_entity3d_add_component (pane, LRG_COMPONENT (shown));
	lrg_world3d_add_entity (stage->world, pane);
	if (stage->bench)
		bench (stage, shown, from, to, stage_time (stage) + 1.0);
	else
		do
			rain_on (drops, 0.0, NULL);
		while (stage_step (stage));
	say (drops);
	return 0;
}

/* ==========================================================================
 * An arm out of a bath
 * ========================================================================== */

static const Caption arm_captions[] = {
	{ 0.0, 2.2, "An arm in a bath" },
	{ 2.2, 6.5, "Held up: the film runs down to the elbow, tears into beads, and drips from the lowest place" },
	{ 6.5, 11.0, "Turned: what sat on top hangs below, runs together and falls" },
	{ 11.0, 15.0, "Hanging: it gathers at the fingertips" },
	{ 15.0, 17.2, "Shaken: the large drops cannot keep up, the small ones hold on" },
	{ 17.2, 100.0, "What is left sits still: too light for the slope" }
};

/* Where the arm is at a time: shoulder, slope, roll, elbow and wrist. */
typedef struct
{
	gfloat time;
	gfloat shoulder[3];
	gfloat slope;             /* degrees above the level */
	gfloat roll;
	gfloat elbow;
	gfloat wrist;
	gfloat focus;             /* what the camera looks at: 0 shoulder, 1 elbow, 2 wrist, 3 fingertips */
	gfloat eye[3];            /* and from where, against that */
} ArmKey;

static const ArmKey arm_keys[] = {
	{ 0.0f, { -0.62f, 0.38f, 0.0f }, -14.0f, 0.0f, 8.0f, 0.0f, 1.7f, { 0.05f, 0.72f, 0.42f } },
	{ 1.6f, { -0.62f, 0.38f, 0.0f }, -14.0f, 0.0f, 8.0f, 0.0f, 1.7f, { 0.05f, 0.70f, 0.40f } },
	{ 3.0f, { -0.38f, 0.56f, 0.0f }, 20.0f, 0.0f, 52.0f, 6.0f, 1.35f, { 0.14f, 0.05f, 0.42f } },
	{ 6.6f, { -0.38f, 0.57f, 0.0f }, 22.0f, 0.0f, 54.0f, 8.0f, 1.10f, { 0.12f, 0.02f, 0.30f } },
	{ 7.8f, { -0.42f, 0.78f, 0.0f }, 2.0f, 60.0f, 10.0f, 0.0f, 1.45f, { 0.05f, 0.05f, 0.27f } },
	{ 9.6f, { -0.42f, 0.78f, 0.0f }, 0.0f, 200.0f, 8.0f, 0.0f, 1.45f, { 0.05f, 0.03f, 0.24f } },
	{ 10.8f, { -0.42f, 0.78f, 0.0f }, 0.0f, 200.0f, 8.0f, 0.0f, 1.42f, { 0.04f, 0.00f, 0.23f } },
	{ 12.0f, { -0.16f, 1.40f, 0.0f }, -72.0f, 200.0f, 14.0f, 0.0f, 2.70f, { 0.10f, 0.04f, 0.36f } },
	{ 14.6f, { -0.16f, 1.40f, 0.0f }, -72.0f, 200.0f, 14.0f, 0.0f, 2.75f, { 0.08f, 0.03f, 0.31f } },
	{ 15.4f, { -0.16f, 1.40f, 0.0f }, -72.0f, 200.0f, 14.0f, 0.0f, 2.40f, { 0.12f, 0.08f, 0.62f } },
	{ 17.0f, { -0.16f, 1.40f, 0.0f }, -72.0f, 200.0f, 14.0f, 0.0f, 2.40f, { 0.12f, 0.08f, 0.62f } },
	{ 18.6f, { -0.16f, 1.40f, 0.0f }, -72.0f, 200.0f, 14.0f, 0.0f, 1.70f, { 0.07f, 0.04f, 0.24f } },
	{ 100.0f, { -0.16f, 1.40f, 0.0f }, -72.0f, 200.0f, 14.0f, 0.0f, 1.70f, { 0.07f, 0.04f, 0.24f } }
};

typedef struct
{
	LrgSkinnedModelComponent *model;
	LrgEntity3D              *entity;
	LrgSkeleton              *skeleton;
	LrgRig                   *rig;
	gfloat                   *palette;
	guint                     n;
	gfloat                    eye[3];       /* the camera, and where it looks */
	gfloat                    focus[3];
} Arm;

/* Turns a bone and all that hang on it round where it begins. */
static void
bend (Arm          *arm,
      const gchar  *bone,
      const gfloat *axis,
      gfloat        degrees,
      const gchar  *const *bones)
{
	const gint    id = lrg_rig_find_bone (arm->rig, bone);
	const gfloat *inverse = id >= 0 ? lrg_skeleton_get_inverse_bind_matrix (arm->skeleton, (guint) id) : NULL;
	const gfloat  one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat  none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat        q[4];
	gfloat        turn[16];
	gfloat        at[3];
	guint         i;
	guint         k;

	if (inverse == NULL)
		return;
	for (k = 0; k < 3; k++)
		at[k] = -inverse[12 + k];
	lrg_math3d_quat_from_axis_angle (axis, degrees * (gfloat) G_PI / 180.0f, q);
	lrg_math3d_compose_quat (none, q, one, turn);
	for (k = 0; k < 3; k++)
		turn[12 + k] = at[k] - (turn[k] * at[0] + turn[4 + k] * at[1] + turn[8 + k] * at[2]);
	for (i = 0; i < arm->n; i++)
	{
		const gchar *name = lrg_rig_get_bone_name (arm->rig, i);
		gfloat       m[16];

		if (!g_str_has_suffix (name, ".L"))
			continue;
		for (k = 0; bones[k] != NULL; k++)
			if (g_str_has_prefix (name, bones[k]))
			{
				/* in the pose of what it hangs on: the last turn first */
				lrg_math3d_multiply (&arm->palette[i * 16], turn, m);
				memcpy (&arm->palette[i * 16], m, sizeof m);
				break;
			}
	}
}

static void
pose_arm (Stage   *stage,
          Arm     *arm,
          gdouble  time)
{
	static const gchar *const below_elbow[] = { "lower_arm", "hand", "thumb", "index", "middle", "ring", "pinky", NULL };
	static const gchar *const below_wrist[] = { "hand", "thumb", "index", "middle", "ring", "pinky", NULL };
	static const gchar *const fingers[][2] = { { "index1", "index" }, { "middle1", "middle" }, { "ring1", "ring" }, { "pinky1", "pinky" } };
	/* the arm in its rest pose goes this way, and the elbow bends round that */
	const gfloat              along[3] = { 0.0f, -0.8192f, -0.5736f };
	const gfloat              hinge[3] = { 0.0f, -0.5736f, 0.8192f };
	const gfloat              z[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat              one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat              shoulder[3] = { -0.022f, 1.405f, -0.180f };
	ArmKey                    k;
	gfloat                    q[4];
	gfloat                    r[4];
	gfloat                    s[4];
	gfloat                    m[16];
	gfloat                    t;
	gfloat                    shake = 0.0f;
	guint                     i;
	guint                     j;

	for (i = 0; i + 2 < G_N_ELEMENTS (arm_keys) && arm_keys[i + 1].time < time; i++)
		;
	t = CLAMP (((gfloat) time - arm_keys[i].time) / (arm_keys[i + 1].time - arm_keys[i].time), 0.0f, 1.0f);
	t = t * t * t * (t * (6.0f * t - 15.0f) + 10.0f);
#define MIX(what) (arm_keys[i].what + t * (arm_keys[i + 1].what - arm_keys[i].what))
	k.slope = MIX (slope);
	k.roll = MIX (roll);
	k.elbow = MIX (elbow);
	k.wrist = MIX (wrist);
	for (j = 0; j < 3; j++)
	{
		k.shoulder[j] = MIX (shoulder[j]);
		k.eye[j] = MIX (eye[j]);
	}
	k.focus = MIX (focus);
#undef MIX
	{
		/* upper arm, forearm and hand, as long as they are */
		static const gfloat lengths[3] = { 0.276f, 0.233f, 0.190f };
		gfloat              at[3] = { k.shoulder[0], k.shoulder[1], k.shoulder[2] };
		gfloat              eye[3];
		gfloat              up = k.slope;

		for (j = 0; j < 3; j++)
		{
			const gfloat l = lengths[j] * CLAMP (k.focus - (gfloat) j, 0.0f, 1.0f);

			at[0] += l * cosf (up * (gfloat) G_PI / 180.0f);
			at[1] += l * sinf (up * (gfloat) G_PI / 180.0f);
			/* the elbow bends up as long as its inside is up */
			up += (j == 0 ? k.elbow : k.wrist) * cosf (k.roll * (gfloat) G_PI / 180.0f);
		}
		for (j = 0; j < 3; j++)
			eye[j] = at[j] + k.eye[j];
		stage_look (stage, eye, at);
		memcpy (arm->eye, eye, sizeof eye);
		memcpy (arm->focus, at, sizeof at);
	}
	/* four times a second and a half, as one shakes water off a hand */
	if (time > 15.0 && time < 17.0)
		shake = sinf (2.0f * (gfloat) G_PI * 4.5f * (gfloat) (time - 15.0)) * (gfloat) (MIN (time - 15.0, 0.25) * MIN (17.0 - time, 0.25) * 16.0);
	for (i = 0; i < arm->n; i++)
		lrg_math3d_identity (&arm->palette[i * 16]);
	bend (arm, "lower_arm.L", hinge, k.elbow + 10.0f * shake, below_elbow);
	bend (arm, "hand.L", hinge, k.wrist + 28.0f * shake, below_wrist);
	for (i = 0; i < G_N_ELEMENTS (fingers); i++)
	{
		const gfloat       curl[3] = { 1.0f, 0.0f, 0.0f };
		const gchar *const all[] = { fingers[i][1], NULL };
		g_autofree gchar  *first = g_strconcat (fingers[i][0], ".L", NULL);

		bend (arm, first, curl, -10.0f - 4.0f * (gfloat) i, all);
	}
	lrg_skinned_model_component_set_palette (arm->model, arm->palette, arm->n);

	/* first along +x with the inside of the elbow up, then round, then up */
	{
		const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
		const gfloat turn[9] = { 0.0f, 1.0f, 0.0f, along[1], 0.0f, hinge[1], along[2], 0.0f, hinge[2] };      /* columns: where x, y, z go */
		gfloat       to[16];
		gfloat       round[16];

		lrg_math3d_identity (to);
		for (i = 0; i < 9; i++)
			to[i / 3 * 4 + i % 3] = turn[i];
		lrg_math3d_quat_from_axis_angle (x, k.roll * (gfloat) G_PI / 180.0f, q);
		lrg_math3d_quat_from_axis_angle (z, k.slope * (gfloat) G_PI / 180.0f, r);
		lrg_math3d_quat_multiply (r, q, s);
		lrg_math3d_compose_quat (k.shoulder, s, one, round);
		lrg_math3d_multiply (round, to, m);
		for (i = 0; i < 3; i++)
			m[12 + i] -= m[i] * shoulder[0] + m[4 + i] * shoulder[1] + m[8 + i] * shoulder[2];
	}
	lrg_entity3d_set_local_matrix (arm->entity, m);
}

/* The hairs of a forearm lie towards the wrist and over to the side of the little
 * finger; water follows them more easily than it crosses them. */
static void
comb_arm (LrgSurfaceDrops *drops,
          GrlModel        *model)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_model (model, NULL);
	const guint            n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat          *p = lrg_mesh_data_get_positions (mesh, NULL);
	g_autofree gfloat     *guides = g_new0 (gfloat, n * 4);
	guint                  i;

	for (i = 0; i < n; i++)
	{
		/* how far down the arm: 0 the shoulder, 0.28 the elbow, 0.51 the wrist */
		const gfloat down = (1.405f - p[i * 3 + 1]) * 0.8192f + (-0.180f - p[i * 3 + 2]) * 0.5736f;

		guides[i * 4] = -0.35f;
		guides[i * 4 + 1] = -0.77f;
		guides[i * 4 + 2] = -0.54f;
		guides[i * 4 + 3] = down > 0.28f && down < 0.52f ? 0.35f : 0.08f;
	}
	(void) lrg_surface_drops_set_guides (drops, guides, n);
}

static int
run_arm (Stage *stage)
{
	g_autofree gchar                   *path = g_build_filename (stage->data, "surface-drops", "bather.person.yaml", NULL);
	g_autoptr(GError)                   error = NULL;
	g_autoptr(LrgPerson)                person = NULL;
	g_autoptr(GrlModel)                 model = NULL;
	g_autoptr(GPtrArray)                none = g_ptr_array_new ();
	g_autoptr(LrgModelAnimator)         animator = NULL;
	g_autoptr(LrgSkinnedModelComponent) drawn = lrg_skinned_model_component_new ();
	g_autoptr(LrgSurfaceDropsComponent) wet = lrg_surface_drops_component_new (NULL);
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgSkeleton)              skeleton = NULL;
	g_autofree gfloat                  *palette = NULL;
	Arm                                 arm;
	gboolean                            haired = FALSE;

	stage->captions = arm_captions;
	stage->n_captions = G_N_ELEMENTS (arm_captions);
	person = lrg_person_new_from_file (path, &error);
	if (person == NULL || !lrg_person_build (person, &error))
	{
		g_printerr ("surface-drops: %s\n", error->message);
		return 1;
	}
	if (!stage_open (stage, "an arm out of a bath", "bath.rlevel"))
		return 1;
	model = lrg_person_create_model (person, 0, NULL, &error);
	animator = lrg_model_animator_new (model, none);
	skeleton = lrg_rig_create_skeleton (lrg_person_get_rig (person));
	lrg_skeleton_compute_inverse_bind_matrices (skeleton);
	arm.model = drawn;
	arm.entity = entity;
	arm.skeleton = skeleton;
	arm.rig = lrg_person_get_rig (person);
	arm.n = lrg_rig_get_n_bones (arm.rig);
	arm.palette = palette = g_new0 (gfloat, arm.n * 16);
	g_object_set (drawn, "gpu-skinning", TRUE, NULL);
	lrg_skinned_model_component_set_animator (drawn, animator);
	lrg_skinned_model_component_set_submesh_material (drawn, 0, lrg_person_get_part_material (person, 0));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	/* skin out of a bath: water stands at 60 to 80 degrees before it goes on
	 * and lets go at 30 */
	g_object_set (wet, "advancing-angle", 78.0f, "receding-angle", 34.0f, "unevenness", 0.35f, "patches", 0.75f, "patch-size", 0.035f,
	              "spacing", 0.0045f, "max-drops", 6000, "sleeps", FALSE, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (wet));
	pose_arm (stage, &arm, stage_time (stage));
	lrg_world3d_add_entity (stage->world, entity);
	do
	{
		pose_arm (stage, &arm, stage_time (stage) + 1.0 / 60.0);
		if (stage->frame % 60 == 0 && lrg_surface_drops_component_get_drops (wet) != NULL)
			say (lrg_surface_drops_component_get_drops (wet));
		if (!haired && lrg_surface_drops_component_get_drops (wet) != NULL)
		{
			comb_arm (lrg_surface_drops_component_get_drops (wet), model);
			haired = TRUE;
		}
	}
	while (stage_step (stage));
	if (stage->bench)
			bench (stage, wet, arm.eye, arm.focus, 0.0);
	return 0;
}

/* ==========================================================================
 * A sleeve
 * ========================================================================== */

static const Caption sleeve_captions[] = {
	{ 0.0, 1.6, "A cotton sleeve, dry and loose" },
	{ 1.6, 6.5, "Water runs over it: the cloth drinks, darkens, gets heavy and is drawn to the skin" },
	{ 6.5, 100.0, "Full it wets the arm below, and gives off what is too much at its lowest places" }
};

typedef struct
{
	LrgMeshData     *mesh;         /* of the sleeve */
	LrgSurfaceDrops *drops;
	LrgSurfaceDrops *skin;
	guint            n;
	guint32         *of;           /* the corner of the arm below each */
	gfloat          *arm;          /* where that is, and its normal: 6 each */
	gfloat          *fold;
	gfloat          *wet;          /* 0 .. 1, a moment late */
	gfloat          *at;
	gfloat          *sum;          /* 2 each */
	const guint32   *corners;
	guint            n_corners;
} Sleeve;

static gfloat
wave (const gfloat *p,
      gfloat        down)
{
	/* folds go round the arm, and slant */
	const gfloat a = atan2f (p[2], p[0] + 0.02f);

	return 0.5f + 0.25f * sinf (down * 165.0f + 1.7f * sinf (a + down * 9.0f)) + 0.25f * sinf (down * 92.0f - 2.0f * a + 1.3f * sinf (2.0f * a));
}

/* Loose where it is dry; where it is wet, nothing but water is under it, and that
 * holds it at the skin as it holds two panes of glass.  Cloth is stiff: a place
 * goes with what is round it. */
static void
lay_sleeve (Sleeve *s,
            gfloat  dt)
{
	guint i;
	guint k;
	guint turn;

	for (i = 0; i < s->n && dt > 0.0f; i++)
	{
		gdouble soaked = 0.0;

		(void) lrg_surface_drops_get_film_at (s->drops, &lrg_mesh_data_get_positions (s->mesh, NULL)[i * 3], &soaked);
		s->wet[i] += ((gfloat) MIN (soaked / 0.25, 1.0) - s->wet[i]) * MIN (dt * 3.0f, 1.0f);
	}
	for (turn = 0; turn < 2 && dt > 0.0f; turn++)
	{
		memset (s->sum, 0, sizeof (gfloat) * s->n * 2);
		for (i = 0; i + 2 < s->n_corners; i += 3)
		{
			const guint32 *t = &s->corners[i];
			const gfloat   mean = (s->wet[t[0]] + s->wet[t[1]] + s->wet[t[2]]) / 3.0f;

			for (k = 0; k < 3; k++)
			{
				s->sum[t[k] * 2] += mean;
				s->sum[t[k] * 2 + 1] += 1.0f;
			}
		}
		for (i = 0; i < s->n; i++)
			if (s->sum[i * 2 + 1] > 0.0f)
				s->wet[i] = s->sum[i * 2] / s->sum[i * 2 + 1];
	}
	for (i = 0; i < s->n; i++)
	{
		const gfloat *a = &s->arm[i * 6];
		const gfloat  hang = MAX (-a[4], 0.0f);
		const gfloat  dry = 0.0030f + 0.0090f * s->fold[i] + 0.020f * hang;
		const gfloat  clings = 0.0010f + 0.0036f * powf (s->fold[i], 3.0f);
		const gfloat  gap = dry + (clings - dry) * s->wet[i] * s->wet[i] * (3.0f - 2.0f * s->wet[i]);

		for (k = 0; k < 3; k++)
			s->at[i * 3 + k] = a[k] + gap * a[3 + k];
	}
}

/* Water from above, first on the sleeve, then on what is bare. */
static gboolean
on_sleeve (const gfloat *from,
           const gfloat *to,
           gdouble       volume,
           const gfloat *velocity,
           gpointer      data)
{
	Sleeve *s = data;

	/* it has asked the sleeve itself */
	return lrg_surface_drops_add_shot (s->skin, from, to, volume, velocity, 0.0f) || to[1] < 0.1f;
}

static int
run_sleeve (Stage *stage)
{
	g_autofree gchar                   *path = g_build_filename (stage->data, "surface-drops", "bather.person.yaml", NULL);
	g_autoptr(GError)                   error = NULL;
	g_autoptr(LrgPerson)                person = NULL;
	g_autoptr(GrlModel)                 model = NULL;
	g_autoptr(GPtrArray)                none = g_ptr_array_new ();
	g_autoptr(LrgModelAnimator)         animator = NULL;
	g_autoptr(LrgSkinnedModelComponent) drawn = lrg_skinned_model_component_new ();
	g_autoptr(LrgSurfaceDropsComponent) wet = lrg_surface_drops_component_new (NULL);
	g_autoptr(LrgSurfaceDropsComponent) cloth = NULL;
	g_autoptr(LrgMeshRendererComponent) shown = NULL;
	g_autoptr(LrgMaterial)              cotton = lrg_material_new ();
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              shirt = lrg_entity3d_new ();
	g_autoptr(LrgSkeleton)              skeleton = NULL;
	g_autoptr(LrgMeshData)              arm_mesh = NULL;
	g_autofree gfloat                  *palette = NULL;
	g_autoptr(GArray)                   points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)                   corners = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)                   uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autofree gint                    *new_of = NULL;
	const gfloat                        from[3] = { -0.02f, 0.86f, 0.50f };
	const gfloat                        to[3] = { -0.130f, 0.765f, 0.0f };
	const gfloat                       *normals;
	const gfloat                       *positions;
	const guint32                      *indices;
	const guint16                      *joints;
	const gfloat                       *weights;
	gfloat                              m[16];
	Arm                                 arm;
	Sleeve                              s;
	g_autoptr(GRand)                    dice = g_rand_new_with_seed (5);
	gdouble                             poured = 0.0;
	guint                               n;
	guint                               i;
	guint                               k;
	guint                               j;

	memset (&s, 0, sizeof s);
	stage->captions = sleeve_captions;
	stage->n_captions = G_N_ELEMENTS (sleeve_captions);
	person = lrg_person_new_from_file (path, &error);
	if (person == NULL || !lrg_person_build (person, &error))
	{
		g_printerr ("surface-drops: %s\n", error->message);
		return 1;
	}
	if (!stage_open (stage, "a wet sleeve", "bath.rlevel"))
		return 1;
	model = lrg_person_create_model (person, 0, NULL, &error);
	animator = lrg_model_animator_new (model, none);
	skeleton = lrg_rig_create_skeleton (lrg_person_get_rig (person));
	lrg_skeleton_compute_inverse_bind_matrices (skeleton);
	arm.model = drawn;
	arm.entity = entity;
	arm.skeleton = skeleton;
	arm.rig = lrg_person_get_rig (person);
	arm.n = lrg_rig_get_n_bones (arm.rig);
	arm.palette = palette = g_new0 (gfloat, arm.n * 16);
	lrg_skinned_model_component_set_animator (drawn, animator);
	lrg_skinned_model_component_set_submesh_material (drawn, 0, lrg_person_get_part_material (person, 0));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	g_object_set (wet, "advancing-angle", 78.0f, "receding-angle", 34.0f, "patches", 0.75f, "patch-size", 0.035f, "spacing", 0.006f, "sleeps", FALSE, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (wet));
	/* held out over the bath, a little down */
	pose_arm (stage, &arm, 7.75);
	lrg_world3d_add_entity (stage->world, entity);
	stage_look (stage, from, to);

	/* the sleeve: the skin from the shoulder to below the elbow, a little off it */
	arm_mesh = lrg_mesh_data_new_from_model (model, NULL);
	n = lrg_mesh_data_get_n_vertices (arm_mesh);
	positions = lrg_mesh_data_get_positions (arm_mesh, NULL);
	normals = lrg_mesh_data_get_normals (arm_mesh, NULL);
	indices = lrg_mesh_data_get_indices (arm_mesh, NULL);
	joints = lrg_mesh_data_get_joints (arm_mesh, NULL);
	weights = lrg_mesh_data_get_weights (arm_mesh, NULL);
	new_of = g_new (gint, n);
	memcpy (m, lrg_entity3d_peek_world_matrix (entity), sizeof m);
	s.arm = g_new0 (gfloat, n * 6);
	s.fold = g_new0 (gfloat, n);
	s.wet = g_new0 (gfloat, n);
	s.at = g_new0 (gfloat, n * 3);
	s.sum = g_new0 (gfloat, n * 2);
	for (i = 0; i < n; i++)
	{
		const gfloat *p = &positions[i * 3];
		const gfloat  down = (1.405f - p[1]) * 0.8192f + (-0.180f - p[2]) * 0.5736f;
		gfloat        q[3] = { 0.0f, 0.0f, 0.0f };
		gfloat        d[3] = { 0.0f, 0.0f, 0.0f };
		gfloat        far[3] = { 0.0f, 0.0f, 0.0f };      /* the way down the arm there */

		new_of[i] = -1;
		if (down > 0.435f)
			continue;
		for (j = 0; j < 4; j++)
			for (k = 0; k < 3 && joints != NULL && joints[i * 4 + j] < arm.n; k++)
			{
				const gfloat *b = &palette[joints[i * 4 + j] * 16];

				q[k] += weights[i * 4 + j] * (b[k] * p[0] + b[4 + k] * p[1] + b[8 + k] * p[2] + b[12 + k]);
				d[k] += weights[i * 4 + j] * (b[k] * normals[i * 3] + b[4 + k] * normals[i * 3 + 1] + b[8 + k] * normals[i * 3 + 2]);
				far[k] += weights[i * 4 + j] * (b[4 + k] * -0.8192f + b[8 + k] * -0.5736f);
			}
		/* what is beyond the hem comes back to it: an even one */
		for (k = 0; k < 3 && down > 0.40f; k++)
			q[k] -= far[k] * (down - 0.40f);
		for (k = 0; k < 3; k++)
		{
			s.arm[s.n * 6 + k] = m[k] * q[0] + m[4 + k] * q[1] + m[8 + k] * q[2] + m[12 + k];
			s.arm[s.n * 6 + 3 + k] = m[k] * d[0] + m[4 + k] * d[1] + m[8 + k] * d[2];
		}
		/* one of the two sides of a seam of the texture */
		for (k = 0; k < s.n && new_of[i] < 0; k++)
			if (fabsf (s.arm[k * 6] - s.arm[s.n * 6]) + fabsf (s.arm[k * 6 + 1] - s.arm[s.n * 6 + 1]) + fabsf (s.arm[k * 6 + 2] - s.arm[s.n * 6 + 2]) < 1e-5f)
				new_of[i] = (gint) k;
		if (new_of[i] >= 0)
			continue;
		s.fold[s.n] = wave (p, down);
		new_of[i] = (gint) s.n++;
		{
			const gfloat uv[2] = { atan2f (p[2], p[0]) * 0.5f, down * 8.0f };

			g_array_append_vals (uvs, uv, 2);
		}
	}
	for (i = 0; i < lrg_mesh_data_get_n_triangles (arm_mesh); i++)
	{
		const guint32 *t = &indices[i * 3];

		if (new_of[t[0]] >= 0 && new_of[t[1]] >= 0 && new_of[t[2]] >= 0)
			for (k = 0; k < 3; k++)
			{
				const guint32 c = (guint32) new_of[t[k]];

				g_array_append_val (corners, c);
			}
	}
	for (i = 0; i < s.n; i++)
		g_array_append_vals (points, &s.arm[i * 6], 3);
	s.mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) points->data, points->len, (const guint32 *) (gpointer) corners->data, corners->len, &error);
	if (s.mesh == NULL)
	{
		g_printerr ("surface-drops: %s\n", error->message);
		return 1;
	}
	s.corners = (const guint32 *) (gpointer) corners->data;
	s.n_corners = corners->len;
	lay_sleeve (&s, 0.0f);
	s.drops = lrg_surface_drops_new (s.mesh, NULL, 0.006f, 4000, NULL);
	(void) lrg_surface_drops_set_material (s.drops, "cotton", NULL, 0.0004);
	(void) lrg_surface_drops_set_positions (s.drops, s.at, s.n);
	lrg_surface_drops_jump (s.drops);
	lrg_material_set_base_color (cotton, 0.42f, 0.53f, 0.66f, 1.0f);
	lrg_material_set_roughness (cotton, 0.9f);
	shown = lrg_mesh_renderer_component_new_mesh_data (s.mesh);
	lrg_mesh_renderer_component_set_material (shown, G_OBJECT (cotton));
	lrg_entity3d_add_component (shirt, LRG_COMPONENT (shown));
	cloth = lrg_surface_drops_component_new (s.drops);
	lrg_entity3d_add_component (shirt, LRG_COMPONENT (cloth));
	lrg_world3d_add_entity (stage->world, shirt);
	lrg_surface_drops_set_land (s.drops, on_sleeve, &s, NULL);
	do
	{
		const gdouble time = stage_time (stage);

		if (s.skin == NULL && lrg_surface_drops_component_get_drops (wet) != NULL)
		{
			s.skin = lrg_surface_drops_component_get_drops (wet);
			lrg_surface_drops_set_under (s.drops, s.skin, 0.0022);
		}
		if (time > 1.6 && time < 7.5 && s.skin != NULL)
			for (i = 0; i < 3; i++)
			{
				/* a shower from above: over all of it, and a little beside */
				const gfloat at[3] = { -0.16f + 0.26f * (gfloat) g_rand_double_range (dice, -1.0, 1.0), 1.02f + 0.03f * (gfloat) i,
					                   0.06f * (gfloat) g_rand_double_range (dice, -1.0, 1.0) };
				const gfloat down[3] = { 0.0f, -1.5f, 0.0f };

				lrg_surface_drops_add_falling (s.drops, at, down, 80e-9, 0.0f);
				poured += 80e-9;
			}
		if (s.skin != NULL)
		{
			lay_sleeve (&s, 1.0f / 60.0f);
			(void) lrg_surface_drops_set_positions (s.drops, s.at, s.n);
			if (stage->frame % 3 == 0 || stage->frame % MAX (stage->fast, 1) == 0)
			{
				g_autoptr(LrgMeshData) now = lrg_mesh_data_new_from_triangles (s.at, s.n * 3, (const guint32 *) (gpointer) corners->data, corners->len, NULL);

				lrg_mesh_data_compute_normals (now, 180.0f);
				lrg_mesh_renderer_component_set_mesh_data (shown, now);
			}
		}
	}
	while (stage_step (stage));
	g_print ("%.1f ml poured, it touches the skin by %.2f\n", poured * 1e6, lrg_surface_drops_get_touching (s.drops));
	say (s.drops);
	if (s.skin != NULL)
		say (s.skin);
	g_object_unref (s.drops);
	lrg_mesh_data_free (s.mesh);
	g_free (s.arm);
	g_free (s.fold);
	g_free (s.wet);
	g_free (s.at);
	g_free (s.sum);
	return 0;
}

/* ==========================================================================
 * Two jackets in the rain; and twenty people
 * ========================================================================== */

static const Caption jacket_captions[] = {
	{ 0.0, 5.0, "Rain on a jacket of waxed cotton, and on a coat of wool" },
	{ 5.0, 12.0, "Half a minute later: on wax it stands as beads until they are too heavy, and runs off" },
	{ 12.0, 100.0, "Wool holds them off for a while, too, but it drinks: slowly it gets heavy" }
};

/* Somebody of the photoreal game, standing; their drops lie on one part of them. */
static LrgSurfaceDropsComponent *
stand (Stage        *stage,
       const gchar  *name,
       const gchar  *part,
       const gchar  *material,
       gfloat        thickness,
       const gfloat *at,
       gfloat        turn,
       gboolean      simple)
{
	g_autofree gchar                   *path = g_build_filename (stage->data, "photoreal-game", "people", name, NULL);
	g_autoptr(GError)                   error = NULL;
	g_autoptr(LrgPerson)                person = lrg_person_new_from_file (path, &error);
	g_autoptr(GrlModel)                 model = NULL;
	g_autoptr(GPtrArray)                none = g_ptr_array_new ();
	g_autoptr(LrgModelAnimator)         animator = NULL;
	g_autoptr(LrgSkinnedModelComponent) drawn = lrg_skinned_model_component_new ();
	g_autoptr(LrgSurfaceDropsComponent) wet = lrg_surface_drops_component_new (NULL);
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	const gfloat                        up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                        one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat                              q[4];
	gfloat                              m[16];
	guint                               used = 0;
	guint                               i;

	if (person == NULL || !lrg_person_build (person, &error) || (model = lrg_person_create_model (person, simple ? 1 : 0, NULL, &error)) == NULL)
	{
		g_printerr ("surface-drops: %s\n", error->message);
		return NULL;
	}
	animator = lrg_model_animator_new (model, none);
	lrg_skinned_model_component_set_animator (drawn, animator);
	for (i = 0; i < lrg_person_get_n_parts (person); i++)
	{
		/* hair is no mesh of the model */
		if (lrg_person_get_part_mesh (person, i, simple ? 1 : 0) == NULL)
			continue;
		lrg_skinned_model_component_set_submesh_material (drawn, used, lrg_person_get_part_material (person, i));
		if (g_strcmp0 (lrg_person_get_part_name (person, i), part) == 0)
			g_object_set (wet, "submesh", (gint) used, NULL);
		used++;
	}
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	g_object_set (wet, "material", material, "thickness", thickness, "spacing", simple ? 0.03f : 0.008f, "max-drops", simple ? 400 : 8000,
	              "rain", 50.0f, "sleeps", simple, "unevenness", 0.35f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (wet));
	lrg_math3d_quat_from_axis_angle (up, turn * (gfloat) G_PI / 180.0f, q);
	lrg_math3d_compose_quat (at, q, one, m);
	lrg_entity3d_set_local_matrix (entity, m);
	lrg_world3d_add_entity (stage->world, entity);
	return wet;
}

/* Where the street is, a drop is gone. */
static gboolean
on_floor (const gfloat *from,
          const gfloat *to,
          gdouble       volume,
          const gfloat *velocity,
          gpointer      data)
{
	return to[1] < 0.0f;
}

static int
run_jackets (Stage *stage)
{
	const gfloat              left[3] = { -0.215f, 0.0f, 0.0f };
	const gfloat              right[3] = { 0.215f, 0.0f, 0.0f };
	const gfloat              from[3] = { 0.0f, 1.545f, 0.30f };
	const gfloat              to[3] = { 0.0f, 1.375f, 0.02f };
	LrgSurfaceDropsComponent *wax;
	LrgSurfaceDropsComponent *wool;

	stage->captions = jacket_captions;
	stage->n_captions = G_N_ELEMENTS (jacket_captions);
	if (!stage_open (stage, "two jackets", "street.rlevel"))
		return 1;
	wax = stand (stage, "sam.person.yaml", "jacket", "waxed-cotton", 0.0008f, left, -80.0f, FALSE);
	wool = stand (stage, "alex.person.yaml", "coat", "wool", 0.003f, right, -100.0f, FALSE);
	if (wax == NULL || wool == NULL)
		return 1;
	stage_look (stage, from, to);
	while (stage_step (stage))
	{
		if (stage->frame == 5 * 60)
		{
			guint i;

			for (i = 0; i < 25 * 60; i++)
				lrg_world3d_step (stage->world, 1.0f / 60.0f);
		}
		if (stage->frame > 1)
			continue;
		lrg_surface_drops_set_land (lrg_surface_drops_component_get_drops (wax), on_floor, NULL, NULL);
		lrg_surface_drops_set_land (lrg_surface_drops_component_get_drops (wool), on_floor, NULL, NULL);
	}
	say (lrg_surface_drops_component_get_drops (wax));
	say (lrg_surface_drops_component_get_drops (wool));
	return 0;
}

/* What twenty people in the rain cost, and one far away. */
static int
run_people (Stage *stage)
{
	const gfloat              from[3] = { 0.0f, 1.65f, 3.2f };
	const gfloat              to[3] = { 0.0f, 1.2f, -2.0f };
	LrgSurfaceDropsComponent *all[20];
	guint                     quality;
	guint                     round;
	guint                     off;
	guint                     i;

	stage->bench = TRUE;
	if (!stage_open (stage, "twenty people", "street.rlevel"))
		return 1;
	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		const gfloat at[3] = { ((gfloat) (i % 5) - 2.0f) * 0.9f + 0.3f * (gfloat) (i / 5 % 2), 0.0f, 1.0f - 1.6f * (gfloat) (i / 5) };

		all[i] = stand (stage, i % 2 ? "alex.person.yaml" : "sam.person.yaml", i % 2 ? "coat" : "jacket", i % 2 ? "wool" : "waxed-cotton",
		                i % 2 ? 0.003f : 0.0008f, at, -90.0f + 13.0f * (gfloat) (i % 7) - 39.0f, TRUE);
		if (all[i] == NULL)
			return 1;
	}
	stage_look (stage, from, to);
	for (i = 0; i < G_N_ELEMENTS (all); i++)
		g_object_set (all[i], "sleeps", FALSE, NULL);
	for (i = 0; i < 600; i++)
		lrg_world3d_step (stage->world, 1.0f / 60.0f);
	for (off = 0; off < 2; off++)
	{
		gdouble least = G_MAXDOUBLE;

		for (i = 0; i < G_N_ELEMENTS (all); i++)
			lrg_component_set_enabled (LRG_COMPONENT (all[i]), !off);
		for (round = 0; round < 12; round++)
		{
			const gint64 start = g_get_monotonic_time ();

			for (i = 0; i < 10; i++)
				lrg_world3d_step (stage->world, 1.0f / 60.0f);
			least = MIN (least, (gdouble) (g_get_monotonic_time () - start) / 10e3);
		}
		g_print ("%s: a step of the world %.2f ms, the quickest of 12 rounds\n", off ? "without them" : "twenty people in the rain", least);
	}
	for (quality = 0; quality < 3; quality++)
	{
		static const gchar *names[] = { "low", "high", "full" };
		gdouble             without;
		gdouble             more;

		for (i = 0; i < G_N_ELEMENTS (all); i++)
			g_object_set (all[i], "quality", quality, NULL);
		more = pictures (stage, all, G_N_ELEMENTS (all), &without);
		g_print ("%s: %.2f ms of a picture of %.2f\n", names[quality], more, without);
	}
	return 0;
}

/* ==========================================================================
 * Blood without weight
 * ========================================================================== */

static const Caption blood_captions[] = {
	{ 0.0, 2.5, "Blood without weight: balls that drift" },
	{ 2.5, 7.0, "They meet a panel and a visor, spread, swing, and stay: 80 degrees on paint, 55 on glass" },
	{ 7.0, 10.0, "What touches runs together; nothing bursts, nothing lets go" },
	{ 10.0, 100.0, "The engines push, half a hundredth of a g: large ones run, take small ones along and leave a smear" }
};

static int
run_blood (Stage *stage)
{
	/* where, how large, which way */
	static const gfloat balls[][7] = {
		{ -0.17f, 0.090f, 0.010f, 0.026f, -0.060f, 0.004f, 0.0f }, { -0.09f, -0.060f, 0.020f, 0.021f, -0.075f, -0.004f, 0.0f },
		{ -0.21f, -0.015f, -0.020f, 0.012f, -0.050f, 0.002f, 0.0f }, { -0.02f, 0.045f, 0.030f, 0.022f, 0.060f, -0.012f, -0.002f },
		{ 0.020f, -0.055f, 0.060f, 0.013f, 0.055f, 0.006f, -0.004f }, { 0.10f, 0.165f, 0.045f, 0.015f, 0.030f, -0.034f, -0.002f },
		{ -0.05f, 0.140f, 0.000f, 0.009f, -0.066f, 0.006f, 0.0f }, { 0.00f, 0.000f, -0.030f, 0.008f, 0.05f, 0.002f, 0.004f } };
	const gfloat                           min[3] = { -0.31f, -0.18f, -0.090f };
	const gfloat                           size[3] = { 0.576f, 0.384f, 0.204f };
	const gfloat                           none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                           burn[3] = { 0.0f, -0.05f, 0.0f };
	g_autoptr(LrgLiquid)                   blood = lrg_liquid_new_preset ("blood");
	g_autoptr(LrgLiquidParticles)          p = NULL;
	g_autoptr(LrgLiquidParticlesComponent) shown = NULL;
	g_autoptr(LrgEntity3D)                 entity = lrg_entity3d_new ();
	g_autoptr(LrgPhysicsShape)             visor = lrg_physics_shape_new_sphere (0.12f);
	g_autoptr(GError)                      error = NULL;
	const gfloat                           from[3] = { -0.03f, 0.06f, 0.78f };
	const gfloat                           to[3] = { -0.03f, 0.01f, 0.0f };
	gfloat                                 m[16];
	guint                                  number;
	guint                                  i;

	stage->captions = blood_captions;
	stage->n_captions = G_N_ELEMENTS (blood_captions);
	if (!stage_open (stage, "blood without weight", "cabin.rlevel"))
		return 1;
	stage_look (stage, from, to);
	/* cells scatter light: dark, and opaque within a millimetre or two */
	blood->absorption[0] = 900.0f;
	blood->absorption[1] = blood->absorption[2] = 9000.0f;
	blood->color[0] = 0.24f;
	blood->color[1] = 0.006f;
	blood->color[2] = 0.008f;
	/* the panel is the side of the box */
	p = lrg_liquid_particles_new (blood, min, size, 0.0024f, 200000, LRG_AIR_BACKEND_AUTO, NULL, &error);
	if (p == NULL)
	{
		g_printerr ("surface-drops: %s\n", error->message);
		return 1;
	}
	lrg_liquid_particles_set_open_sides (p, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MIN | LRG_AIR_SIDE_Y_MAX | LRG_AIR_SIDE_Z_MIN | LRG_AIR_SIDE_Z_MAX);
	lrg_liquid_particles_set_gravity (p, none);
	lrg_liquid_particles_set_wetting (p, G_MAXUINT, 95.0, 65.0);
	lrg_math3d_identity (m);
	m[12] = 0.22f;
	m[13] = -0.02f;
	number = lrg_liquid_particles_add_collider (p, visor, m);
	lrg_liquid_particles_set_wetting (p, number, 70.0, 40.0);
	for (i = 0; i < G_N_ELEMENTS (balls); i++)
		lrg_liquid_particles_add_ball (p, 0, balls[i], balls[i][3], balls[i] + 4);
	{
		g_autoptr(LrgMeshProfile)           arc = lrg_mesh_profile_new (FALSE);
		g_autoptr(LrgMeshData)              round = NULL;
		g_autoptr(LrgMeshRendererComponent) ball = NULL;
		g_autoptr(LrgMaterial)              gold = lrg_material_new ();
		g_autoptr(LrgEntity3D)              helmet = lrg_entity3d_new ();
		const gfloat                        at[3] = { 0.22f, -0.02f, 0.0f };

		for (i = 0; i <= 64; i++)
			lrg_mesh_profile_add_point (arc, 0.12f * sinf ((gfloat) G_PI * (gfloat) i / 64.0f), -0.12f * cosf ((gfloat) G_PI * (gfloat) i / 64.0f), TRUE);
		round = lrg_mesh_data_new_lathe (arc, 128, 0.0f, (gfloat) (2.0 * G_PI), FALSE, NULL);
		ball = lrg_mesh_renderer_component_new_mesh_data (round);
		lrg_material_set_base_color (gold, 0.85f, 0.62f, 0.20f, 1.0f);
		lrg_material_set_metallic (gold, 0.9f);
		lrg_material_set_roughness (gold, 0.12f);
		lrg_mesh_renderer_component_set_material (ball, G_OBJECT (gold));
		lrg_entity3d_add_component (helmet, LRG_COMPONENT (ball));
		lrg_entity3d_set_position (helmet, at);
		lrg_world3d_add_entity (stage->world, helmet);
	}
	shown = lrg_liquid_particles_component_new (p);
	lrg_liquid_renderer_set_foam (lrg_liquid_particles_component_get_renderer (shown), 0.0f);
	lrg_liquid_renderer_set_smoothing (lrg_liquid_particles_component_get_renderer (shown), 7.0f);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (shown));
	lrg_world3d_add_entity (stage->world, entity);
	do
		if (stage->frame == 60 * 10)
			lrg_liquid_particles_set_gravity (p, burn);
	while (stage_step (stage));
	g_print ("%u particles, %.1f ml, %s\n", lrg_liquid_particles_get_count (p),
	         1e6 * lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p),
	         lrg_liquid_particles_get_backend (p) == LRG_AIR_BACKEND_GPU ? "card" : "processor");
	return 0;
}

/* how it is called, and what else is asked of every program here; TRUE: that was all */
static gboolean
say_usage (const gchar *what)
{
	if (g_str_equal (what, "--license") || g_str_equal (what, "-l"))
		g_print ("%s", license_text);
	else if (g_str_equal (what, "--help") || g_str_equal (what, "-h"))
		g_print ("Usage: surface-drops bottle|window|arm|sleeve|jackets|people|blood [--film FILE] [--picture FILE SECOND]\n"
		         "                     [--from S] [--to S] [--fast N] [--bench] [--warm FILE SECONDS]\n\n"
		         "  -h, --help      Show this\n"
		         "  -l, --license   Show the license\n\n"
		         "Examples:\n"
		         "  surface-drops window                        rain on a pane\n"
		         "  surface-drops bottle --film bottle.mp4      a film of a cold bottle\n"
		         "  surface-drops arm --picture arm.png 4       one moment\n");
	else
		return FALSE;
	return TRUE;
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

	if (say_usage (what))
		return 0;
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
	else if (g_str_equal (what, "window"))
		result = run_window (&stage);
	else if (g_str_equal (what, "blood"))
		result = run_blood (&stage);
	else if (g_str_equal (what, "arm"))
		result = run_arm (&stage);
	else if (g_str_equal (what, "sleeve"))
		result = run_sleeve (&stage);
	else if (g_str_equal (what, "jackets"))
		result = run_jackets (&stage);
	else if (g_str_equal (what, "people"))
		result = run_people (&stage);
	else
		g_printerr ("surface-drops bottle|window|arm|sleeve|jackets|people|blood [--film FILE] [--picture FILE SECOND]\n");
	stage_close (&stage);
	return result;
}
