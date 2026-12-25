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

static int
run_bottle (Stage *stage)
{
	g_autoptr(LrgMeshData)              mesh = new_bottle ();
	g_autoptr(LrgMeshRendererComponent) drawn = NULL;
	g_autoptr(LrgMaterial)              glass = lrg_material_new ();
	g_autoptr(LrgEntity3D)              bottle = lrg_entity3d_new ();
	g_autoptr(LrgSurfaceDrops)          drops = NULL;
	g_autoptr(LrgSurfaceDropsComponent) shown = NULL;
	const gfloat                        from[3] = { 0.045f, 0.135f, 0.17f };
	const gfloat                        to[3] = { 0.004f, 0.110f, 0.0f };

	stage->captions = bottle_captions;
	stage->n_captions = G_N_ELEMENTS (bottle_captions);
	drops = lrg_surface_drops_new (mesh, NULL, 0.0028f, 20000, NULL);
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
		bench (stage, drops, stage_time (stage) + 1.0);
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
		bench (stage, lrg_surface_drops_component_get_drops (wet), 5.0);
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
	else if (g_str_equal (what, "window"))
		result = run_window (&stage);
	else if (g_str_equal (what, "blood"))
		result = run_blood (&stage);
	else if (g_str_equal (what, "arm"))
		result = run_arm (&stage);
	else
		g_printerr ("surface-drops bottle|window|arm|blood [--film FILE] [--picture FILE SECOND]\n");
	stage_close (&stage);
	return result;
}
