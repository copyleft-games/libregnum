/* destruction-fire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Fire and heat spreading through destructible environments with
 * libregnum's LrgFireSystem: a timber cabin (posts, plank walls, top
 * plates and a stepped plank roof: the wooden parts of one
 * LrgDestructibleMesh, carried by one stress graph) stands beside a
 * stone wall. A torch lights one corner; the fire climbs the post, runs
 * along the walls and the roof, its thermal damage eats the wood until
 * the structure loses its support and comes down; the stone wall takes
 * the same heat and stays.
 *
 * Keys: right mouse drag / arrows orbit, wheel zooms, left click holds
 * a torch where the mouse points, middle click throws water there, W
 * toggles a wind from the west, R restores everything, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"destruction-fire - libregnum fire and heat example\n"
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

#define STEP (1.0 / 60.0)

/* the cabin's footprint and height (m) */
#define CW (5.0f)    /* width (x) */
#define CD (4.0f)    /* depth (z) */
#define CH (2.4f)    /* wall height */
#define PT (0.3f)    /* post and plate thickness */
#define WT (0.12f)   /* plank wall thickness */

/* where the torch is held: the foot of the front-left corner post */
static const gdouble torch_at[3] = { 0.15, 0.3, 0.15 };

/* the scene */
typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *destruction;
	LrgFireSystem       *fire;
	LrgDestructibleMesh *cabin;
	LrgDestructibleMesh *wall;
	guint                cabin_chunks;
	guint                frame;
	guint                ignitions;    /* cells that caught fire so far */
} Scene;

/* ==========================================================================
 * Building
 * ========================================================================== */

/* add_box:
 * Adds one box-shaped part to @mesh: the box from (x0, y0, z0) to
 * (x1, y1, z1), fractured into @chunks pieces on a jittered grid. */
static void
add_box (LrgDestructibleMesh    *mesh,
         LrgDestructionMaterial *material,
         gfloat                  x0,
         gfloat                  y0,
         gfloat                  z0,
         gfloat                  x1,
         gfloat                  y1,
         gfloat                  z1,
         guint                   chunks,
         guint                   seed)
{
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	gfloat                 half[3];
	gfloat                 m[16];

	half[0] = (x1 - x0) * 0.5f;
	half[1] = (y1 - y0) * 0.5f;
	half[2] = (z1 - z0) * 0.5f;
	if (!lrg_fracture_set_box (f, half, &error))
		g_error ("box: %s", error->message);
	g_object_set (f, "pattern", LRG_FRACTURE_PATTERN_VORONOI, "chunk-count", chunks, "seed", seed,
	              "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.3f, NULL);
	if (!lrg_fracture_build (f, &error))
		g_error ("fracture: %s", error->message);
	/* the box is centred on its own origin: the matrix moves it in place */
	lrg_math3d_identity (m);
	m[12] = (x0 + x1) * 0.5f;
	m[13] = (y0 + y1) * 0.5f;
	m[14] = (z0 + z1) * 0.5f;
	if (lrg_destructible_mesh_add_part (mesh, f, material, m, &error) == LRG_STRESS_SOLVER_NONE)
		g_error ("part: %s", error->message);
}

/* build_cabin:
 * A timber cabin with its front-left corner at the origin. Every part
 * touches its neighbours face to face, so the parts bond into one
 * stress graph; the posts and walls stand on the ground anchor. */
static LrgDestructibleMesh *
build_cabin (void)
{
	g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);
	LrgDestructibleMesh              *c = lrg_destructible_mesh_new ("cabin");
	const gfloat                      zf = 0.5f * (PT - WT);  /* walls sit in the middle of the posts */
	guint                             seed = 100;
	guint                             i;

	/* six posts: the corners and the middle of the long walls */
	for (i = 0; i < 6; i++)
	{
		gfloat x = (i % 3) * (CW - PT) * 0.5f;
		gfloat z = (i / 3) * (CD - PT);

		add_box (c, wood, x, 0.0f, z, x + PT, CH, z + PT, 5, seed++);
	}

	/* front wall (z = 0): a full panel, then a door between two jambs
	 * under a lintel */
	add_box (c, wood, PT, 0.0f, zf, (CW - PT) * 0.5f, CH, zf + WT, 10, seed++);
	add_box (c, wood, (CW + PT) * 0.5f, 0.0f, zf, 3.2f, CH, zf + WT, 4, seed++);
	add_box (c, wood, 4.1f, 0.0f, zf, CW - PT, CH, zf + WT, 4, seed++);
	add_box (c, wood, 3.2f, 2.0f, zf, 4.1f, CH, zf + WT, 3, seed++);
	/* back wall: two full panels */
	add_box (c, wood, PT, 0.0f, CD - PT + zf, (CW - PT) * 0.5f, CH, CD - PT + zf + WT, 10, seed++);
	add_box (c, wood, (CW + PT) * 0.5f, 0.0f, CD - PT + zf, CW - PT, CH, CD - PT + zf + WT, 10, seed++);
	/* side walls; the left one has a window: sill panel, head panel and
	 * two full-height pieces beside it */
	add_box (c, wood, zf, 0.0f, PT, zf + WT, CH, 1.4f, 6, seed++);
	add_box (c, wood, zf, 0.0f, 1.4f, zf + WT, 0.9f, 2.6f, 4, seed++);
	add_box (c, wood, zf, 1.8f, 1.4f, zf + WT, CH, 2.6f, 3, seed++);
	add_box (c, wood, zf, 0.0f, 2.6f, zf + WT, CH, CD - PT, 6, seed++);
	add_box (c, wood, CW - PT + zf, 0.0f, PT, CW - PT + zf + WT, CH, CD - PT, 14, seed++);

	/* top plates on the posts and walls */
	add_box (c, wood, 0.0f, CH, 0.0f, CW, CH + PT, PT, 8, seed++);
	add_box (c, wood, 0.0f, CH, CD - PT, CW, CH + PT, CD, 8, seed++);
	add_box (c, wood, 0.0f, CH, PT, PT, CH + PT, CD - PT, 6, seed++);
	add_box (c, wood, CW - PT, CH, PT, CW, CH + PT, CD - PT, 6, seed++);

	/* a stepped plank roof: three decks, each smaller than the one below */
	add_box (c, wood, -0.3f, CH + PT, -0.3f, CW, CH + PT + 0.15f, CD + 0.3f, 28, seed++);
	add_box (c, wood, 0.5f, CH + PT + 0.15f, 0.5f, CW - 0.5f, CH + PT + 0.3f, CD - 0.5f, 16, seed++);
	add_box (c, wood, 1.3f, CH + PT + 0.3f, 1.2f, CW - 1.3f, CH + PT + 0.45f, CD - 1.2f, 8, seed++);

	/* timber is far stronger than a game wants: a burnt-through wall
	 * should let go of what it carried */
	g_object_set (c, "strength-scale", 0.01, NULL);
	return c;
}

/* build_wall:
 * The stone wall the cabin is built against: it touches the cabin's
 * east side (its own destructible, not bonded to the timber). */
static LrgDestructibleMesh *
build_wall (void)
{
	g_autoptr(LrgDestructionMaterial) stone = lrg_destruction_material_new_preset ("stone", NULL);
	LrgDestructibleMesh              *w = lrg_destructible_mesh_new ("stone-wall");

	const guint8                      grey[4] = { 150, 150, 156, 255 };
	const guint8                      inside[4] = { 104, 104, 110, 255 };

	add_box (w, stone, CW, 0.0f, -1.5f, CW + 0.6f, 3.4f, CD + 1.5f, 36, 7);
	lrg_destructible_mesh_set_colors (w, 0, grey, inside);
	g_object_set (w, "strength-scale", 0.2, NULL);
	return w;
}

static void
on_ignited (LrgFireSystem *fire,
            gdouble        x,
            gdouble        y,
            gdouble        z,
            const gchar   *id,
            gpointer       user_data)
{
	((Scene *) user_data)->ignitions++;
}

static void
scene_init (Scene *s)
{
	const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat      g[3] = { 0.0f, -9.81f, 0.0f };
	g_autoptr(GError) error = NULL;
	guint             ground;

	memset (s, 0, sizeof *s);
	s->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (s->dynamics, g, NULL);
	lrg_dynamics_world_add_plane (s->dynamics, up, 0.0f, &ground, NULL);
	s->destruction = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (s->destruction, s->dynamics);

	s->cabin = build_cabin ();
	s->wall = build_wall ();
	if (!lrg_destruction_world_add (s->destruction, LRG_DESTRUCTIBLE (s->cabin), &error) ||
	    !lrg_destruction_world_add (s->destruction, LRG_DESTRUCTIBLE (s->wall), &error))
		g_error ("add: %s", error->message);
	s->cabin_chunks = lrg_destructible_mesh_get_chunk_count (s->cabin);

	/* the fire: bound to the destruction world, default wood and stone
	 * profiles. A lower damage share and a higher thermal inertia than
	 * the defaults: the fire front moves slower and the wood lasts
	 * longer, so the corner that was lit first is eaten away while the
	 * rest still stands, and what it carried falls. */
	s->fire = lrg_fire_system_new (s->destruction);
	g_object_set (s->fire, "damage-fraction", 3.0e-4, "solid-inertia", 12.0, NULL);
	g_signal_connect (s->fire, "ignited", G_CALLBACK (on_ignited), s);
}

static void
scene_clear (Scene *s)
{
	if (s->fire != NULL)
		lrg_fire_system_release_gpu (s->fire);
	if (s->cabin != NULL)
		lrg_destructible_mesh_release_gpu (s->cabin);
	if (s->wall != NULL)
		lrg_destructible_mesh_release_gpu (s->wall);
	g_clear_object (&s->fire);
	g_clear_object (&s->destruction);
	g_clear_object (&s->cabin);
	g_clear_object (&s->wall);
	g_clear_object (&s->dynamics);
}

/* scene_restore:
 * Everything whole and cold again. */
static void
scene_restore (Scene *s)
{
	lrg_destruction_world_restore_all (s->destruction);
	lrg_fire_system_clear (s->fire);
	s->frame = 0;
	s->ignitions = 0;
}

/* scene_step:
 * One fixed step: physics, the fire (which queues its thermal damage),
 * then the destruction world (which applies it, solves the stress and
 * moves what fell). With @scripted the torch is held to the corner post
 * for the first second. */
static void
scene_step (Scene    *s,
            gboolean  scripted)
{
	if (scripted && s->frame >= 10 && s->frame < 70)
		lrg_fire_system_ignite (s->fire, torch_at, 0.3, 1300.0);
	lrg_dynamics_world_step (s->dynamics, (gfloat) STEP, NULL, NULL);
	lrg_fire_system_step (s->fire, STEP);
	lrg_destruction_world_step (s->destruction, STEP);
	s->frame++;
}

static guint64
scene_checksum (Scene *s)
{
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s->fire)) ^
	       (lrg_destruction_world_checksum (s->destruction) * G_GUINT64_CONSTANT (31));
}

/* ==========================================================================
 * Views
 * ========================================================================== */

/* view_preset:
 * A camera placement and the frame its picture is taken at. */
typedef struct
{
	const gchar *name;
	gfloat       target[3];
	gfloat       yaw;
	gfloat       pitch;
	gfloat       distance;
	gint         frames;
	const gchar *caption;
} View;

static const View views[] = {
	{ "ignition", { 2.0f, 1.2f, 1.5f }, -0.55f, 0.22f, 10.5f, 540,
	  "A torch at the corner post: the fire climbs the post and takes the walls" },
	{ "involved", { 2.8f, 1.6f, 2.0f }, -0.50f, 0.26f, 13.0f, 2040,
	  "Fully involved: walls, plates and roof burn; the stone wall behind only gets hot" },
	{ "collapse", { 2.2f, 1.2f, 2.0f }, -0.50f, 0.30f, 14.0f, 2580,
	  "The burnt walls no longer carry the roof: the cabin comes down burning" },
	{ "burnt-out", { 1.8f, 0.8f, 2.2f }, -0.50f, 0.34f, 14.5f, 3240,
	  "Burnt down: rubble and a few charred stubs, the fire is running out of fuel; the stone wall stands" },
};

static const View *
find_view (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (views); i++)
		if (g_strcmp0 (views[i].name, name) == 0)
			return &views[i];
	return NULL;
}

/* ==========================================================================
 * Self-test (headless)
 * ========================================================================== */

static gint
self_test (void)
{
	Scene   a;
	Scene   b;
	guint   wall_chunks;
	guint   most_burning = 0;
	guint   most_falling = 0;
	guint   frame;

	scene_init (&a);
	scene_init (&b);
	wall_chunks = lrg_destructible_mesh_get_chunk_count (a.wall);

	/* two runs side by side for the first 35 s (ignition, spread, the
	 * roof coming down): the same checksum, compared three times a
	 * simulated second; then the first run alone for a minute in all */
	for (frame = 0; frame < 3600; frame++)
	{
		guint falling;

		scene_step (&a, TRUE);
		if (frame < 2100)
			scene_step (&b, TRUE);
		if (frame < 2100 && frame % 20 == 19 && scene_checksum (&a) != scene_checksum (&b))
		{
			g_printerr ("self-test: the two runs differ at frame %u\n", frame);
			return 1;
		}
		most_burning = MAX (most_burning, lrg_fire_system_get_burning_count (a.fire));
		falling = lrg_destructible_mesh_count_chunks (a.cabin, LRG_DESTRUCTION_CHUNK_FALLING);
		most_falling = MAX (most_falling, falling);
		if (frame % 600 == 599)
			g_print ("t = %3.0f s: %3u cells burning of %4u, cabin %3u standing %3u falling %3u gone\n",
			         (frame + 1) * STEP, lrg_fire_system_get_burning_count (a.fire),
			         lrg_fire_system_get_cell_count (a.fire),
			         lrg_destructible_mesh_count_chunks (a.cabin, LRG_DESTRUCTION_CHUNK_ATTACHED),
			         lrg_destructible_mesh_count_chunks (a.cabin, LRG_DESTRUCTION_CHUNK_FALLING),
			         lrg_destructible_mesh_count_chunks (a.cabin, LRG_DESTRUCTION_CHUNK_GONE));
	}
	g_print ("cabin: %u chunks, %u still standing; %u cells caught fire, at most %u at once; "
	         "at most %u chunks falling at once\n",
	         a.cabin_chunks, lrg_destructible_mesh_count_chunks (a.cabin, LRG_DESTRUCTION_CHUNK_ATTACHED),
	         a.ignitions, most_burning, most_falling);
	g_print ("stone wall: %u of %u chunks standing\n",
	         lrg_destructible_mesh_count_chunks (a.wall, LRG_DESTRUCTION_CHUNK_ATTACHED), wall_chunks);

	if (most_burning < 40)
	{
		g_printerr ("self-test: the fire did not spread\n");
		return 1;
	}
	if (lrg_destructible_mesh_count_chunks (a.cabin, LRG_DESTRUCTION_CHUNK_ATTACHED) * 2 > a.cabin_chunks)
	{
		g_printerr ("self-test: the cabin did not burn down\n");
		return 1;
	}
	if (most_falling < 20)
	{
		g_printerr ("self-test: nothing collapsed: the wood only wore away\n");
		return 1;
	}
	if (lrg_destructible_mesh_count_chunks (a.wall, LRG_DESTRUCTION_CHUNK_ATTACHED) != wall_chunks)
	{
		g_printerr ("self-test: the stone wall was damaged\n");
		return 1;
	}
	/* a minute in, the fire is past its peak and dying for lack of fuel */
	if (lrg_fire_system_get_burning_count (a.fire) * 4 > most_burning)
	{
		g_printerr ("self-test: the fire is not dying down\n");
		return 1;
	}

	/* a restore gives back the whole cabin and a cold grid */
	scene_restore (&a);
	if (lrg_destructible_mesh_count_chunks (a.cabin, LRG_DESTRUCTION_CHUNK_ATTACHED) != a.cabin_chunks ||
	    lrg_fire_system_get_cell_count (a.fire) != 0)
	{
		g_printerr ("self-test: the restore left damage or heat\n");
		return 1;
	}
	scene_clear (&a);
	scene_clear (&b);
	g_print ("self-test: ok\n");
	return 0;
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
	g_autoptr(LrgCamera3D)    camera = NULL;
	g_autoptr(LrgLightSet)    lights = NULL;
	g_autoptr(LrgSkyDome)     sky = NULL;
	g_autofree gchar         *opt_view = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 0;
	gint                      opt_width = 1920;
	gint                      opt_height = 1080;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	Scene                     scene;
	RenderTexture2D           shot = { 0 };
	const View               *view;
	gfloat                    target[3];
	gfloat                    yaw;
	gfloat                    pitch;
	gfloat                    distance;
	gboolean                  windy = FALSE;
	gboolean                  scripted;
	GOptionEntry entries[] = {
		{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
		  "Camera and moment: ignition, involved, collapse, burnt-out", "NAME" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Run fixed steps, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames,
		  "Fixed steps before --screenshot (default: the view's own moment)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test,
		  "Burn the cabin for a minute headless and check the result", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- fire and heat in destructible environments");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  destruction-fire\n"
		"  destruction-fire --view ignition --screenshot ignition.png\n"
		"  destruction-fire --view involved --screenshot involved.png\n"
		"  destruction-fire --view collapse --screenshot collapse.png\n"
		"  destruction-fire --view burnt-out --frames 3240 --screenshot burnt-out.png\n"
		"  destruction-fire --self-test\n");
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

	view = find_view (opt_view != NULL ? opt_view : "ignition");
	if (view == NULL)
	{
		g_printerr ("destruction-fire: unknown view %s\n", opt_view);
		return 1;
	}
	if (opt_frames <= 0)
		opt_frames = view->frames;
	memcpy (target, view->target, sizeof target);
	yaw = view->yaw;
	pitch = view->pitch;
	distance = view->distance;
	/* the scripted torch runs for screenshots and when a view was asked for */
	scripted = opt_screenshot != NULL || opt_view != NULL;

	scene_init (&scene);

	/* a screenshot is the state after --frames fixed steps: simulate
	 * them without drawing (the same steps every time), then draw */
	if (opt_screenshot != NULL)
	{
		gint i;

		for (i = 0; i + 1 < opt_frames; i++)
			scene_step (&scene, TRUE);
	}

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - fire and heat");
	grl_window_set_target_fps (window, 60);
	if (opt_screenshot != NULL)
		shot = LoadRenderTexture (opt_width, opt_height);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 50.0f);
	lights = lrg_light_set_new ();
	sky = lrg_sky_dome_new ();
	/* dusk: the fire is the brightest thing in the picture */
	lrg_sky_dome_set_time_of_day (sky, 17.6f);
	if (lrg_light_set_get_shader (lights) != NULL)
	{
		lrg_destructible_mesh_set_shader (scene.cabin, lrg_light_set_get_shader (lights));
		lrg_destructible_mesh_set_shader (scene.wall, lrg_light_set_get_shader (lights));
	}
	{
		GrlVector3 sun;
		GrlColor   sun_color;
		GrlColor   amb = { 112, 112, 128, 255 };
		GrlVector3 dir;

		lrg_sky_dome_get_sun_direction (sky, &sun);
		lrg_sky_dome_get_sun_color (sky, &sun_color);
		dir.x = -sun.x;
		dir.y = -sun.y;
		dir.z = -sun.z;
		lrg_light_set_set_ambient (lights, &amb);
		lrg_light_set_set_directional (lights, &dir, &sun_color);
	}

	while (!grl_window_should_close (window))
	{
		gfloat     eye[3];
		GrlVector3 cam;
		GrlColor   horizon;
		gdouble    hot_pos[3 * 6];
		gdouble    hot_temp[6];
		guint      n_hot;
		guint      i;

		eye[0] = target[0] + distance * cosf (pitch) * sinf (yaw);
		eye[1] = target[1] + distance * sinf (pitch);
		eye[2] = target[2] + distance * cosf (pitch) * cosf (yaw);

		/* input (interactive runs only) */
		if (opt_screenshot == NULL)
		{
			if (IsMouseButtonDown (MOUSE_BUTTON_RIGHT))
			{
				Vector2 md = GetMouseDelta ();

				yaw += md.x * 0.005f;
				pitch = CLAMP (pitch + md.y * 0.005f, 0.05f, 1.45f);
			}
			if (IsKeyDown (KEY_LEFT))
				yaw -= 0.02f;
			if (IsKeyDown (KEY_RIGHT))
				yaw += 0.02f;
			distance = CLAMP (distance * (1.0f - 0.1f * GetMouseWheelMove ()), 3.0f, 60.0f);
			if (IsKeyPressed (KEY_R))
				scene_restore (&scene);
			if (IsKeyPressed (KEY_W))
			{
				const gdouble west[3] = { 4.0, 0.0, 0.0 };

				windy = !windy;
				lrg_fire_system_set_wind (scene.fire, windy ? west : NULL);
			}
			if (IsMouseButtonDown (MOUSE_BUTTON_LEFT) || IsMouseButtonPressed (MOUSE_BUTTON_MIDDLE))
			{
				Camera3D  rc = { 0 };
				Ray       ray;
				LrgRayHit hit;
				gfloat    o[3];
				gfloat    d[3];

				rc.position = (Vector3) { eye[0], eye[1], eye[2] };
				rc.target = (Vector3) { target[0], target[1], target[2] };
				rc.up = (Vector3) { 0.0f, 1.0f, 0.0f };
				rc.fovy = 50.0f;
				rc.projection = CAMERA_PERSPECTIVE;
				ray = GetScreenToWorldRay (GetMousePosition (), rc);
				/* the ray's length is the reach: 200 m */
				o[0] = ray.position.x; o[1] = ray.position.y; o[2] = ray.position.z;
				d[0] = ray.direction.x * 200.0f; d[1] = ray.direction.y * 200.0f; d[2] = ray.direction.z * 200.0f;
				if (lrg_dynamics_world_raycast (scene.dynamics, o, d, 1.0f, LRG_PHYSICS_LAYERS_ALL, G_MAXUINT, &hit))
				{
					gdouble p[3] = { hit.point[0], hit.point[1], hit.point[2] };

					if (IsMouseButtonDown (MOUSE_BUTTON_LEFT))
						lrg_fire_system_ignite (scene.fire, p, 0.3, 1300.0);
					else
						lrg_fire_system_extinguish (scene.fire, p, 1.5, 900.0);
				}
			}
		}

		scene_step (&scene, scripted);

		/* the flicker runs on the frame count here so that screenshots
		 * repeat; a game passes its render clock */
		lrg_fire_system_set_time (scene.fire, scene.frame * STEP);

		/* the hottest cells light their surroundings */
		lrg_light_set_clear_point_lights (lights);
		n_hot = lrg_fire_system_get_hottest (scene.fire, 6, hot_pos, hot_temp);
		for (i = 0; i < n_hot; i++)
		{
			GrlColor glow = { 255, 150, 60, 255 };

			lrg_light_set_add_point_light (lights, hot_pos[3 * i], hot_pos[3 * i + 1] + 0.4, hot_pos[3 * i + 2],
			                               &glow, 7.0f);
		}

		lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
		lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
		lrg_sky_dome_get_horizon_color (sky, &horizon);

		grl_window_begin_drawing (window);
		lrg_light_set_apply (lights, eye[0], eye[1], eye[2]);
		/* a screenshot is drawn into its own target: the picture has the
		 * size that was asked for whatever window the display gave us */
		if (opt_screenshot != NULL)
			BeginTextureMode (shot);
		ClearBackground ((Color) { horizon.r, horizon.g, horizon.b, 255 });
		lrg_camera_begin (LRG_CAMERA (camera));
		cam.x = eye[0];
		cam.y = eye[1];
		cam.z = eye[2];
		lrg_sky_dome_draw (sky, &cam);
		DrawPlane ((Vector3) { 2.5f, -0.01f, 2.0f }, (Vector2) { 80.0f, 80.0f }, (Color) { 58, 66, 48, 255 });
		lrg_destructible_mesh_draw (scene.cabin);
		lrg_destructible_mesh_draw (scene.wall);
		/* flames and smoke last: they blend over what is behind them */
		lrg_fire_system_draw (scene.fire, &cam);
		lrg_camera_end (LRG_CAMERA (camera));

		DrawRectangle (12, 12, 1180, 92, (Color) { 0, 0, 0, 140 });
		DrawText (opt_view != NULL || opt_screenshot != NULL ? view->caption :
		          "Fire and heat: wood burns, weakens and falls; stone does not",
		          24, 20, 20, RAYWHITE);
		DrawText (TextFormat ("t = %.1f s   %u cells burning, %u caught fire so far   cabin: %u standing  %u falling  %u gone   stone wall: %u/%u",
		                      scene.frame * STEP, lrg_fire_system_get_burning_count (scene.fire),
		                      scene.ignitions,
		                      lrg_destructible_mesh_count_chunks (scene.cabin, LRG_DESTRUCTION_CHUNK_ATTACHED),
		                      lrg_destructible_mesh_count_chunks (scene.cabin, LRG_DESTRUCTION_CHUNK_FALLING),
		                      lrg_destructible_mesh_count_chunks (scene.cabin, LRG_DESTRUCTION_CHUNK_GONE),
		                      lrg_destructible_mesh_count_chunks (scene.wall, LRG_DESTRUCTION_CHUNK_ATTACHED),
		                      lrg_destructible_mesh_get_chunk_count (scene.wall)),
		          24, 48, 18, RAYWHITE);
		DrawText (opt_screenshot != NULL ? "LrgFireSystem: heat grid over an LrgDestructionWorld, thermal damage through the normal damage path" :
		          "left: torch   middle: water   W: wind   R: restore   right drag: orbit",
		          24, 74, 18, (Color) { 200, 200, 200, 255 });

		if (opt_screenshot != NULL)
		{
			Image image;

			EndTextureMode ();
			/* render textures are stored bottom row first; blended
			 * smoke left alpha below 1 in the target, which a PNG
			 * would show as see-through: keep the colour only */
			image = LoadImageFromTexture (shot.texture);
			ImageFlipVertical (&image);
			ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("destruction-fire: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
	}

	if (shot.id != 0)
		UnloadRenderTexture (shot);
	scene_clear (&scene);
	return 0;
}
