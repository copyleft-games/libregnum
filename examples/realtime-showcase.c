/* realtime-showcase.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Photoreal rendering in an ordinary game loop: a small courtyard drawn
 * with LrgWorld3DRenderer and an LrgRenderQuality, seen through a camera
 * with a real lens (LrgPhysicalCamera), and a cutscene that takes over the
 * running game and gives it back.
 *
 * Everything is the public API a game uses; there is no editor, no file and
 * no step before it.  What to look at:
 *
 * - the floor's left half is polished: it reflects the screen;
 * - the red and the green wall colour the pillars beside them (one bounce);
 * - shadows are sharp at the foot of the posts and soft at their ends;
 * - the spheres: chrome, gold, lacquer (clear coat), velvet (sheen),
 *   brushed steel (anisotropy), wax (subsurface scattering);
 * - a crate slides and a rotor turns: motion blur, no ghosts behind them.
 *
 * Keys: 1..6 quality (off, low, medium, high, ultra, photoreal), M motion
 * blur, F depth of field, R half resolution, C cutscene, Esc quit.
 *
 * Run with --help for options.
 */

#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

static const gchar *license_text =
	"realtime-showcase - photoreal rendering in a running game with libregnum\n"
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

typedef struct
{
	LrgWorld3D  *world;
	LrgEntity3D *crate;
	LrgEntity3D *rotor;
	LrgEntity3D *camera;
	gfloat       time;
	gfloat       cutscene;    /* seconds into it, below 0: not running */
	gfloat       orbit;
} Game;

/* ==========================================================================
 * The courtyard
 * ========================================================================== */

static LrgEntity3D *
add_shape (LrgWorld3D       *world,
           const gchar      *name,
           LrgPrimitiveType  shape,
           gfloat            x,
           gfloat            y,
           gfloat            z,
           gfloat            sx,
           gfloat            sy,
           gfloat            sz,
           LrgMaterial      *material)
{
	LrgEntity3D              *entity = lrg_entity3d_new_with_name (name);
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (shape);

	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_entity3d_set_scale_xyz (entity, sx, sy, sz);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (mesh);
	g_object_unref (entity);   /* the world keeps it */
	return entity;
}

/* A finely turned ball: the primitive's corners show from near. */
static LrgMeshData *
turn_ball (void)
{
	g_autoptr(LrgMeshProfile) half = lrg_mesh_profile_new (FALSE);
	guint                     i;

	for (i = 0; i <= 24; i++)
	{
		gfloat a = (gfloat) G_PI * ((gfloat) i / 24.0f - 0.5f);

		lrg_mesh_profile_add_point (half, (i == 0 || i == 24) ? 0.0f : 0.45f * cosf (a), 0.45f * sinf (a), TRUE);
	}
	return lrg_mesh_data_new_lathe (half, 72, 0.0f, 2.0f * (gfloat) G_PI, FALSE, NULL);
}

static LrgMaterial *
paint (gfloat r,
       gfloat g,
       gfloat b,
       gfloat metallic,
       gfloat roughness)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, r, g, b, 1.0f);
	lrg_material_set_metallic (m, metallic);
	lrg_material_set_roughness (m, roughness);
	return m;
}

static void
build (Game *game)
{
	LrgWorld3D            *world = game->world;
	g_autoptr(LrgMaterial) concrete = paint (0.62f, 0.60f, 0.57f, 0.0f, 0.9f);
	g_autoptr(LrgMaterial) polished = paint (0.20f, 0.21f, 0.23f, 0.0f, 0.12f);
	g_autoptr(LrgMaterial) plaster = paint (0.80f, 0.78f, 0.74f, 0.0f, 0.95f);
	g_autoptr(LrgMaterial) red = paint (0.75f, 0.12f, 0.08f, 0.0f, 0.8f);
	g_autoptr(LrgMaterial) green = paint (0.12f, 0.55f, 0.16f, 0.0f, 0.8f);
	g_autoptr(LrgMaterial) steel = paint (0.45f, 0.46f, 0.48f, 1.0f, 0.35f);
	g_autoptr(LrgMaterial) lamp = paint (0.1f, 0.1f, 0.1f, 0.0f, 0.5f);
	LrgMaterial           *balls[6];
	g_autoptr(LrgMeshData) ball = turn_ball ();
	LrgEntity3D           *entity;
	guint                  i;

	add_shape (world, "Floor", LRG_PRIMITIVE_CUBE, 4.0f, -0.1f, 0.0f, 8.0f, 0.2f, 14.0f, concrete);
	add_shape (world, "Polished", LRG_PRIMITIVE_CUBE, -4.0f, -0.1f, 0.0f, 8.0f, 0.2f, 14.0f, polished);
	add_shape (world, "Back", LRG_PRIMITIVE_CUBE, 0.0f, 1.5f, -4.0f, 16.0f, 3.0f, 0.3f, plaster);
	add_shape (world, "Red", LRG_PRIMITIVE_CUBE, -5.5f, 1.25f, -2.4f, 0.3f, 2.5f, 3.0f, red);
	add_shape (world, "Green", LRG_PRIMITIVE_CUBE, 5.5f, 1.25f, -2.4f, 0.3f, 2.5f, 3.0f, green);
	add_shape (world, "Pillar", LRG_PRIMITIVE_CYLINDER, -4.5f, 1.25f, -2.6f, 0.7f, 2.5f, 0.7f, plaster);
	add_shape (world, "Pillar", LRG_PRIMITIVE_CYLINDER, 4.5f, 1.25f, -2.6f, 0.7f, 2.5f, 0.7f, plaster);
	for (i = 0; i < 9; i++)
		add_shape (world, "Post", LRG_PRIMITIVE_CYLINDER, 2.2f + 0.35f * (gfloat) i, 0.6f, 1.6f, 0.05f, 1.2f, 0.05f, steel);
	add_shape (world, "Rail", LRG_PRIMITIVE_CUBE, 3.6f, 1.2f, 1.6f, 3.0f, 0.06f, 0.06f, steel);

	balls[0] = paint (0.95f, 0.95f, 0.96f, 1.0f, 0.03f);
	balls[1] = paint (1.0f, 0.77f, 0.34f, 1.0f, 0.28f);
	balls[2] = paint (0.55f, 0.02f, 0.03f, 0.0f, 0.55f);
	lrg_material_set_clearcoat (balls[2], 1.0f);
	balls[3] = paint (0.10f, 0.05f, 0.30f, 0.0f, 0.95f);
	lrg_material_set_sheen (balls[3], 0.9f);
	lrg_material_set_sheen_color (balls[3], 0.85f, 0.75f, 1.0f);
	lrg_material_set_sheen_roughness (balls[3], 0.35f);
	balls[4] = paint (0.72f, 0.72f, 0.74f, 1.0f, 0.35f);
	lrg_material_set_anisotropy (balls[4], 0.85f);
	balls[5] = paint (0.90f, 0.72f, 0.60f, 0.0f, 0.4f);
	lrg_material_set_subsurface (balls[5], 0.9f);
	lrg_material_set_subsurface_radius (balls[5], 0.18f);
	for (i = 0; i < 6; i++)
	{
		gfloat x = -2.75f + 1.1f * (gfloat) i;

		add_shape (world, "Plinth", LRG_PRIMITIVE_CUBE, x, 0.2f, -1.2f, 0.7f, 0.4f, 0.7f, plaster);
		{
			LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_mesh_data (ball);

			lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (balls[i]));
			g_object_unref (balls[i]);
			entity = lrg_entity3d_new_with_name ("Ball");
			lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
			lrg_entity3d_set_position_xyz (entity, x, 0.85f, -1.2f);
			lrg_world3d_add_entity (world, entity);
			g_object_unref (mesh);
			g_object_unref (entity);
		}
	}

	game->crate = add_shape (world, "Crate", LRG_PRIMITIVE_CUBE, 0.0f, 0.3f, 0.7f, 0.6f, 0.6f, 0.6f, red);
	game->rotor = add_shape (world, "Rotor", LRG_PRIMITIVE_CUBE, 2.6f, 2.1f, -3.5f, 1.7f, 0.18f, 0.06f, steel);

	lrg_material_set_emission_color (lamp, 1.0f, 0.62f, 0.25f);
	lrg_material_set_emission_strength (lamp, 2.6f);
	add_shape (world, "Lamp", LRG_PRIMITIVE_UV_SPHERE, -3.4f, 2.2f, -3.4f, 0.22f, 0.22f, 0.22f, lamp);

	/* the lights: a sun brighter than white, and the lamp */
	{
		const gfloat       turn[3] = { -42.0f * (gfloat) G_PI / 180.0f, 35.0f * (gfloat) G_PI / 180.0f, 0.0f };
		LrgLightComponent *sun = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);

		entity = lrg_entity3d_new_with_name ("Sun");
		g_object_set (sun, "intensity", 1.45f, "color-r", 1.0f, "color-g", 0.95f, "color-b", 0.86f,
		              "cast-shadows", TRUE, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (sun));
		lrg_entity3d_set_rotation_euler (entity, turn);
		lrg_world3d_add_entity (world, entity);
		g_object_unref (sun);
		g_object_unref (entity);
	}
	{
		LrgLightComponent *point = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);

		entity = lrg_entity3d_new_with_name ("Lamp light");
		g_object_set (point, "range", 5.0f, "intensity", 1.2f, "color-r", 1.0f, "color-g", 0.7f, "color-b", 0.4f, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (point));
		lrg_entity3d_set_position_xyz (entity, -3.4f, 2.0f, -3.1f);
		lrg_world3d_add_entity (world, entity);
		g_object_unref (point);
		g_object_unref (entity);
	}

	/* the sky lights everything the sun does not reach */
	{
		g_autoptr(LrgEnvironment) sky = lrg_environment_new ();
		const gfloat              zenith[3] = { 0.24f, 0.42f, 0.78f };
		const gfloat              horizon[3] = { 0.72f, 0.80f, 0.90f };
		const gfloat              ground[3] = { 0.34f, 0.32f, 0.29f };

		lrg_environment_set_sky_source (sky, LRG_ENVIRONMENT_SKY_GRADIENT);
		lrg_environment_set_gradient (sky, zenith, horizon, ground);
		lrg_world3d_set_environment (world, sky);
	}

	/* the game's camera, with a lens in front of it */
	{
		LrgCameraComponent *camera = lrg_camera_component_new ();
		LrgPhysicalCamera  *lens = lrg_physical_camera_new ();

		entity = lrg_entity3d_new_with_name ("Camera");
		lrg_entity3d_add_component (entity, LRG_COMPONENT (camera));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (lens));
		lrg_physical_camera_set_focal_length (lens, 32.0f);
		lrg_physical_camera_set_f_number (lens, 5.6f);
		lrg_physical_camera_set_shutter_angle (lens, 180.0f);
		lrg_world3d_add_entity (world, entity);
		lrg_camera_component_make_current (camera);
		game->camera = entity;
		g_object_unref (camera);
		g_object_unref (lens);
		g_object_unref (entity);
	}
}

/* ==========================================================================
 * The game
 * ========================================================================== */

static void
aim (LrgEntity3D *camera,
     gfloat       x,
     gfloat       y,
     gfloat       z)
{
	gfloat eye[3], turn[3];

	/* a camera looks down its -Z */
	lrg_entity3d_get_world_position (camera, eye);
	turn[0] = atan2f (y - eye[1], hypotf (x - eye[0], z - eye[2]));
	turn[1] = atan2f (eye[0] - x, eye[2] - z);
	turn[2] = 0.0f;
	lrg_entity3d_set_rotation_euler (camera, turn);
}

static void
update (Game   *game,
        gfloat  dt)
{
	gfloat turn[3] = { 0.0f, 0.0f, 0.0f };
	gfloat a;

	game->time += dt;
	turn[2] = game->time * 7.0f;
	lrg_entity3d_set_position_xyz (game->crate, 2.6f * sinf (game->time * 1.3f), 0.3f, 0.7f);
	lrg_entity3d_set_rotation_euler (game->rotor, turn);

	/* a player walking around the yard */
	a = game->orbit + 0.35f * sinf (game->time * 0.35f);
	lrg_entity3d_set_position_xyz (game->camera, 7.2f * sinf (a), 2.1f, 7.2f * cosf (a));
	aim (game->camera, 0.0f, 0.8f, -1.0f);
	lrg_physical_camera_set_focus_distance (lrg_physical_camera_from_entity (game->camera), 8.2f);
	lrg_world3d_step (game->world, dt);
}

/*
 * The cutscene: three shots of what is there, while the game goes on.  A
 * real game takes them from a sequence; the renderer only wants the shot of
 * the moment, and to be told when there was a cut.
 */
static void
direct (Game               *game,
        LrgWorld3DRenderer *renderer,
        gfloat              dt)
{
	static const gfloat   from[3][3] = { { -4.6f, 0.5f, 2.4f }, { 1.0f, 1.0f, 0.9f }, { 5.6f, 2.6f, 3.6f } };
	static const gfloat   to[3][3] = { { -3.2f, 0.5f, 1.2f }, { 1.9f, 0.95f, 0.8f }, { 3.6f, 2.2f, 2.6f } };
	static const gfloat   look[3][3] = { { -2.2f, 0.7f, -1.2f }, { 2.4f, 0.85f, -1.2f }, { 2.6f, 1.9f, -3.5f } };
	static const gfloat   focal[3] = { 35.0f, 85.0f, 50.0f };
	LrgCameraShot         shot;
	guint                 n, k;
	gfloat                f;

	if (game->cutscene < 0.0f)
		return;
	n = (guint) (game->cutscene / 2.0f);
	if (n >= 3)
	{
		game->cutscene = -1.0f;
		lrg_world3d_renderer_set_camera_shot (renderer, NULL);
		lrg_world3d_renderer_reset_history (renderer);
		return;
	}
	f = (game->cutscene - 2.0f * (gfloat) n) / 2.0f;
	f = f * f * (3.0f - 2.0f * f);
	lrg_camera_shot_init (&shot, 16, 9);
	for (k = 0; k < 3; k++)
	{
		shot.view.position[k] = from[n][k] + (to[n][k] - from[n][k]) * f;
		shot.view.target[k] = look[n][k];
	}
	shot.focal_length = focal[n];
	shot.view.fovy = 2.0f * atanf (shot.picture_height / (2.0f * focal[n])) * 180.0f / (gfloat) G_PI;
	shot.f_number = 2.0f;
	shot.shutter_angle = 180.0f;
	shot.focus_distance = sqrtf ((look[n][0] - shot.view.position[0]) * (look[n][0] - shot.view.position[0]) +
	                             (look[n][1] - shot.view.position[1]) * (look[n][1] - shot.view.position[1]) +
	                             (look[n][2] - shot.view.position[2]) * (look[n][2] - shot.view.position[2])) - 0.4f;
	lrg_world3d_renderer_set_camera_shot (renderer, &shot);
	if (game->cutscene == 0.0f || (guint) ((game->cutscene - dt) / 2.0f) != n)
		lrg_world3d_renderer_reset_history (renderer);
	game->cutscene += dt;
}

static void
print_features (LrgWorld3DRenderer *renderer)
{
	GEnumClass *klass = g_type_class_ref (LRG_TYPE_RENDER_FEATURE);
	guint       i;

	for (i = 0; i < klass->n_values; i++)
	{
		const gchar *why = NULL;

		if (lrg_world3d_renderer_get_feature (renderer, (LrgRenderFeature) klass->values[i].value, &why))
			g_print ("  %-22s on\n", klass->values[i].value_nick);
		else
			g_print ("  %-22s off: %s\n", klass->values[i].value_nick, why);
	}
	g_type_class_unref (klass);
}

static void
print_times (LrgWorld3DRenderer *renderer,
             const gdouble      *sums,
             guint               frames)
{
	GEnumClass *klass = g_type_class_ref (LRG_TYPE_WORLD3D_RENDER_PASS);
	gdouble     total = 0.0;
	guint       i;

	for (i = 0; i < klass->n_values; i++)
	{
		gdouble ms = sums[klass->values[i].value] / (gdouble) MAX (frames, 1);

		total += ms;
		if (ms > 0.0)
			g_print ("  %-12s %8.2f ms\n", klass->values[i].value_nick, ms);
	}
	g_print ("  %-12s %8.2f ms\n", "together", total);
	g_type_class_unref (klass);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)     context = NULL;
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgRenderQuality)   quality = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autofree gchar             *level = NULL;
	g_autofree gchar             *out = NULL;
	gint                          frames = 0, every = 1, width = 1280, height = 720;
	gdouble                       start = 0.0, orbit = 0.35;
	gboolean                      cutscene = FALSE, timing = FALSE, plain = FALSE, license = FALSE, features = FALSE;
	gdouble                       sums[LRG_WORLD3D_RENDER_PASS_COUNT];
	Game                          game;
	gint                          frame;
	GOptionEntry                  entries[] = {
		{ "quality", 'q', 0, G_OPTION_ARG_STRING, &level,
		  "off, low, medium, high, ultra, photoreal, or YAML: \"{level: high, motion_blur: false}\"", "QUALITY" },
		{ "size", 's', 0, G_OPTION_ARG_INT, &height, "Lines of the picture (default 720)", "N" },
		{ "frames", 'n', 0, G_OPTION_ARG_INT, &frames, "Stop after N frames (fixed steps of 1/60 s)", "N" },
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &out, "Save frames as DIR/frame-0000.png", "DIR" },
		{ "every", 'e', 0, G_OPTION_ARG_INT, &every, "Save every Nth frame only", "N" },
		{ "time", 't', 0, G_OPTION_ARG_DOUBLE, &start, "Start the clock at S seconds", "S" },
		{ "orbit", 0, 0, G_OPTION_ARG_DOUBLE, &orbit, "Where the camera stands, radians around the yard", "R" },
		{ "cutscene", 'c', 0, G_OPTION_ARG_NONE, &cutscene, "Start with the cutscene", NULL },
		{ "no-lens", 0, 0, G_OPTION_ARG_NONE, &plain, "Ignore the camera's lens and shutter", NULL },
		{ "timing", 0, 0, G_OPTION_ARG_NONE, &timing, "Print the time of every pass", NULL },
		{ "features", 0, 0, G_OPTION_ARG_NONE, &features, "Print what ran and why the rest did not", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- photoreal rendering in a running game");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Keys: 1..6 quality, M motion blur, F depth of field, R half resolution,\n"
		"C cutscene, Esc quit.\n\n"
		"Examples:\n"
		"  realtime-showcase\n"
		"  realtime-showcase -q photoreal --cutscene\n"
		"  realtime-showcase -q high -n 30 -e 30 -o /tmp/frames --features\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("realtime-showcase: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	quality = lrg_render_quality_new_from_data (level != NULL ? level : "high", -1, &error);
	if (quality == NULL)
	{
		g_printerr ("realtime-showcase: %s\n", error->message);
		return 2;
	}
	if (out != NULL && g_mkdir_with_parents (out, 0755) != 0)
	{
		g_printerr ("realtime-showcase: cannot make %s\n", out);
		return 1;
	}
	height = CLAMP (height, 90, 2160);
	width = height * 16 / 9;
	every = MAX (every, 1);

	SetTraceLogLevel (LOG_WARNING);
	window = grl_window_new (width, height, "libregnum - realtime-showcase");
	if (frames == 0)
		grl_window_set_target_fps (window, 60);

	memset (&game, 0, sizeof game);
	game.world = world;
	game.time = (gfloat) start;
	game.orbit = (gfloat) orbit;
	game.cutscene = cutscene ? 0.0f : -1.0f;
	build (&game);

	/* This is all a game does for it */
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_quality (renderer, quality);

	lrg_world3d_renderer_set_physical_camera (renderer, !plain);
	lrg_world3d_renderer_set_timing (renderer, timing);
	memset (sums, 0, sizeof sums);

	for (frame = 0; !grl_window_should_close (window) && (frames == 0 || frame < frames); frame++)
	{
		gfloat dt = frames > 0 ? 1.0f / 60.0f : MIN (GetFrameTime (), 0.1f);
		gint   key;
		guint  i;

		if (frames > 0)
			lrg_world3d_renderer_set_frame_time (renderer, 1000.0f / 60.0f);
		for (key = 0; key < 6; key++)
			if (IsKeyPressed (KEY_ONE + key))
				lrg_render_quality_set_level (quality, (LrgRenderQualityLevel) key);
		if (IsKeyPressed (KEY_C) && game.cutscene < 0.0f)
			game.cutscene = 0.0f;
		if (IsKeyPressed (KEY_M) || IsKeyPressed (KEY_F))
		{
			const gchar *name = IsKeyPressed (KEY_M) ? "motion-blur" : "depth-of-field";
			gboolean     on = FALSE;

			g_object_get (quality, name, &on, NULL);
			g_object_set (quality, name, !on, NULL);
		}
		if (IsKeyPressed (KEY_R))
		{
			gfloat scale = 1.0f;

			g_object_get (quality, "render-scale", &scale, NULL);
			g_object_set (quality, "render-scale", scale < 1.0f ? 1.0f : 0.5f, NULL);
		}

		update (&game, dt);
		direct (&game, renderer, dt);

		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, world, NULL, NULL, 0, 0);
		if (out != NULL && (frame + 1) % every == 0)
		{
			g_autofree gchar *path = g_strdup_printf ("%s/frame-%04d.png", out, frame + 1);
			Image             picture = LoadImageFromScreen ();

			if (!ExportImage (picture, path))
				g_printerr ("realtime-showcase: cannot write %s\n", path);
			UnloadImage (picture);
		}
		grl_window_end_drawing (window);
		/* the first frames compile shaders and bake the sky */
		if (frame >= 2)
			for (i = 0; i < LRG_WORLD3D_RENDER_PASS_COUNT; i++)
				sums[i] += lrg_world3d_renderer_get_pass_time (renderer, (LrgWorld3DRenderPass) i);
	}
	if (features)
	{
		g_print ("features of the last frame:\n");
		print_features (renderer);
		g_print ("  exposure %+.2f stops\n", lrg_world3d_renderer_get_exposure (renderer));
	}
	if (timing)
	{
		g_print ("mean of %d frames, the GPU waited for after each pass:\n", MAX (frame - 2, 0));
		print_times (renderer, sums, (guint) MAX (frame - 2, 0));
	}
	lrg_world3d_renderer_release (renderer);
	return 0;
}
