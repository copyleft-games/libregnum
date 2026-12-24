/* cutscene-demo.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A cutscene in a running game.
 *
 * You walk about at a kerb.  Traffic passes on the far lane, balls keep
 * falling on a pile of crates, a passer-by strolls.  Press C wherever you
 * are: your character walks to the kerb, the camera leaves you and the taxi
 * arrives, while everything else goes on.  You answer the driver, and have
 * your controls back.
 *
 * There is no cutscene mode in this program: the loop is the one of any
 * game, with one more call (lrg_cutscene_director_update()), and it draws
 * through the world's active camera all the time.
 *
 *   W A S D  walk     arrows  look     C  cutscene
 *   1 2  answer       Space  skip      P  pause it      Esc  quit
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <errno.h>
#include <math.h>

#define WINDOW_W (1920)
#define WINDOW_H (1080)

static const gchar *license_text =
	"cutscene-demo - a cutscene in a running game\n"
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
	LrgWorld3D           *world;
	LrgCutsceneDirector  *director;
	LrgCutscene          *arrival;
	LrgCameraThirdPerson *camera;
	LrgEntity3D          *player;
	LrgEntity3D          *taxi;
	LrgEntity3D          *traffic[2];
	LrgEntity3D          *stroller;
	gfloat                yaw;
	gfloat                pitch;
	gfloat                time;
	gfloat                next_ball;
	guint                 balls;
	gchar                *news;
} Game;

/* ==========================================================================
 * The street
 * ========================================================================== */

/* A piece of something, on @parent or in the world. */
static LrgEntity3D *
add_piece (Game             *game,
           LrgEntity3D      *parent,
           const gchar      *name,
           LrgPrimitiveType  shape,
           gfloat            x,
           gfloat            y,
           gfloat            z,
           gfloat            w,
           gfloat            h,
           gfloat            d,
           guint32           rgb,
           gfloat            metallic,
           gfloat            roughness)
{
	LrgEntity3D                         *e = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent)  mesh = lrg_mesh_renderer_component_new_primitive (shape);
	g_autoptr(LrgMaterial)               material = lrg_material_new ();

	if (shape == LRG_PRIMITIVE_CUBE)
		lrg_mesh_renderer_component_set_size (mesh, w, h, d);
	else
		g_object_set (mesh, "radius", (gdouble) w, "height", (gdouble) h, NULL);
	lrg_material_set_base_color (material, (gfloat) (rgb >> 16) / 255.0f, (gfloat) ((rgb >> 8) & 0xff) / 255.0f,
	                             (gfloat) (rgb & 0xff) / 255.0f, 1.0f);
	lrg_material_set_metallic (material, metallic);
	lrg_material_set_roughness (material, roughness);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	lrg_entity3d_add_component (e, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position_xyz (e, x, y, z);
	if (parent != NULL)
		lrg_entity3d_add_child (parent, e);
	else
		lrg_world3d_add_entity (game->world, e);
	g_object_unref (e);
	return e;
}

/* Gives @e a body with a box or (without @hy) a ball for a shape. */
static LrgRigidBodyComponent *
add_body (LrgEntity3D         *e,
          LrgDynamicsBodyKind  kind,
          gfloat               mass,
          gfloat               hx,
          gfloat               hy,
          gfloat               hz)
{
	LrgRigidBodyComponent  *body = lrg_rigid_body_component_new (kind);
	LrgColliderComponent3D *shape = (hy > 0.0f) ? lrg_collider_component3d_new_box (hx, hy, hz)
	                                            : lrg_collider_component3d_new_sphere (hx);

	lrg_rigid_body_component_set_mass (body, mass);
	lrg_entity3d_add_component (e, LRG_COMPONENT (shape));
	lrg_entity3d_add_component (e, LRG_COMPONENT (body));
	g_object_unref (shape);
	g_object_unref (body);
	return body;
}

static LrgEntity3D *
add_car (Game        *game,
         const gchar *name,
         gfloat       x,
         gfloat       z,
         guint32      rgb)
{
	const gfloat  axis[3] = { 1.0f, 0.0f, 0.0f };
	LrgEntity3D  *car = add_piece (game, NULL, name, LRG_PRIMITIVE_CUBE, x, 0.75f, z, 4.2f, 0.7f, 1.8f, rgb, 0.2f, 0.3f);
	guint         i;

	add_piece (game, car, "cabin", LRG_PRIMITIVE_CUBE, -0.2f, 0.6f, 0.0f, 2.1f, 0.6f, 1.5f, 0x20262c, 0.0f, 0.15f);
	for (i = 0; i < 4; i++)
	{
		LrgEntity3D *wheel = add_piece (game, car, "wheel", LRG_PRIMITIVE_CYLINDER, i < 2 ? 1.3f : -1.3f, -0.37f,
		                                i % 2 == 0 ? 0.85f : -0.85f, 0.36f, 0.25f, 0.0f, 0x15151a, 0.0f, 0.8f);
		gfloat       q[4];

		lrg_math3d_quat_from_axis_angle (axis, (gfloat) G_PI * 0.5f, q);
		lrg_entity3d_set_rotation (wheel, q);
	}
	return car;
}

static LrgEntity3D *
add_person (Game        *game,
            const gchar *name,
            gfloat       x,
            gfloat       z,
            guint32      coat)
{
	LrgEntity3D *e = add_piece (game, NULL, name, LRG_PRIMITIVE_CUBE, x, 0.9f, z, 0.5f, 0.75f, 0.3f, coat, 0.0f, 0.7f);

	add_piece (game, e, "head", LRG_PRIMITIVE_UV_SPHERE, 0.0f, 0.6f, 0.0f, 0.2f, 0.0f, 0.0f, 0xd8a888, 0.0f, 0.6f);
	add_piece (game, e, "nose", LRG_PRIMITIVE_CUBE, 0.0f, 0.6f, 0.21f, 0.06f, 0.06f, 0.1f, 0xd8a888, 0.0f, 0.6f);
	add_piece (game, e, "legs", LRG_PRIMITIVE_CUBE, 0.0f, -0.62f, 0.0f, 0.4f, 0.52f, 0.24f, 0x2c3140, 0.0f, 0.8f);
	return e;
}

static void
build_street (Game *game)
{
	LrgEntity3D *e;
	guint        i;

	e = add_piece (game, NULL, "ground", LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 160.0f, 1.0f, 80.0f, 0x6f7a5c, 0.0f, 0.9f);
	add_body (e, LRG_DYNAMICS_BODY_STATIC, 1.0f, 80.0f, 0.5f, 40.0f);
	add_piece (game, NULL, "road", LRG_PRIMITIVE_CUBE, 0.0f, 0.005f, -2.0f, 160.0f, 0.02f, 8.0f, 0x3b3d42, 0.0f, 0.85f);
	add_piece (game, NULL, "kerb", LRG_PRIMITIVE_CUBE, 0.0f, 0.06f, 2.15f, 160.0f, 0.12f, 0.3f, 0xa9a9a4, 0.0f, 0.8f);
	for (i = 0; i < 14; i++)
		add_piece (game, NULL, "line", LRG_PRIMITIVE_CUBE, -39.0f + 6.0f * (gfloat) i, 0.02f, -2.0f, 2.6f, 0.02f, 0.14f,
		           0xe8e4d0, 0.0f, 0.7f);
	for (i = 0; i < 7; i++)
	{
		static const guint32 colors[] = { 0xa8644a, 0x8f8a7c, 0x6d7f8c, 0xb59a6a };
		gfloat               h = 5.0f + 2.3f * (gfloat) ((i * 5) % 4);

		add_piece (game, NULL, "house", LRG_PRIMITIVE_CUBE, -30.0f + 10.0f * (gfloat) i, h * 0.5f, -13.0f, 8.6f, h, 6.0f,
		           colors[i % 4], 0.0f, 0.85f);
	}
	for (i = 0; i < 9; i++)
	{
		e = add_piece (game, NULL, "crate", LRG_PRIMITIVE_CUBE, -9.0f + 0.95f * (gfloat) (i % 3), 0.42f + 0.82f * (gfloat) (i / 3),
		               5.5f, 0.8f, 0.8f, 0.8f, 0xb07f45, 0.0f, 0.7f);
		add_body (e, LRG_DYNAMICS_BODY_DYNAMIC, 4.0f, 0.4f, 0.4f, 0.4f);
	}

	/* The sun */
	{
		g_autoptr(LrgEntity3D)       sun = lrg_entity3d_new_with_name ("sun");
		g_autoptr(LrgLightComponent) light = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);
		const gfloat                 turn[3] = { -0.85f, 0.65f, 0.0f };

		lrg_entity3d_set_rotation_euler (sun, turn);
		g_object_set (light, "intensity", 1.0f, "cast-shadows", TRUE, NULL);
		lrg_entity3d_add_component (sun, LRG_COMPONENT (light));
		lrg_world3d_add_entity (game->world, sun);
	}

	game->player = add_person (game, "Alex", 5.0f, 9.0f, 0x3f6fb0);
	game->taxi = add_car (game, "cab 7", -34.0f, 0.0f, 0xf2b01e);
	add_body (game->taxi, LRG_DYNAMICS_BODY_DYNAMIC, 900.0f, 2.1f, 0.72f, 0.9f);
	game->traffic[0] = add_car (game, "van", 20.0f, -4.0f, 0x7f9fb5);
	game->traffic[1] = add_car (game, "coupe", -8.0f, -4.0f, 0xa03a34);
	game->stroller = add_person (game, "stroller", 3.4f, 5.2f, 0x9a4f63);
	lrg_entity3d_add_tag (game->stroller, "pedestrian");
}

/* ==========================================================================
 * The game
 * ========================================================================== */

/* What goes on whether you look or not. */
static void
run_street (Game   *game,
            gfloat  delta)
{
	guint i;

	game->time += delta;
	for (i = 0; i < G_N_ELEMENTS (game->traffic); i++)
	{
		gfloat p[3];

		lrg_entity3d_get_position (game->traffic[i], p);
		p[0] -= (7.0f + 2.0f * (gfloat) i) * delta;
		if (p[0] < -45.0f)
			p[0] = 45.0f;
		lrg_entity3d_set_position (game->traffic[i], p);
	}
	if (game->time >= game->next_ball)
	{
		g_autofree gchar *name = g_strdup_printf ("ball-%u", game->balls % 12);
		LrgEntity3D      *old = lrg_world3d_find_by_name (game->world, name);
		LrgEntity3D      *ball;

		if (old != NULL)
			lrg_world3d_remove_entity (game->world, old);
		ball = add_piece (game, NULL, name, LRG_PRIMITIVE_UV_SPHERE, -8.6f + 0.6f * (gfloat) (game->balls % 3), 7.0f, 5.4f,
		                  0.35f, 0.0f, 0.0f, 0xd4d8dc, 1.0f, 0.2f);
		add_body (ball, LRG_DYNAMICS_BODY_DYNAMIC, 6.0f, 0.35f, 0.0f, 0.0f);
		game->balls++;
		game->next_ball += 1.4f;
	}
}

/* The player's controls.  A game with action maps gives its map to
 * lrg_cutscene_director_add_input() instead of asking here. */
static void
control_player (Game   *game,
                gfloat  delta)
{
	gfloat p[3], q[4], dx, dz, c = cosf (game->yaw), s = sinf (game->yaw);
	gfloat along = (gfloat) IsKeyDown (KEY_W) - (gfloat) IsKeyDown (KEY_S);
	gfloat aside = (gfloat) IsKeyDown (KEY_D) - (gfloat) IsKeyDown (KEY_A);

	if (lrg_cutscene_director_is_input_blocked (game->director))
		return;
	game->yaw += ((gfloat) IsKeyDown (KEY_LEFT) - (gfloat) IsKeyDown (KEY_RIGHT)) * 1.8f * delta;
	game->pitch = CLAMP (game->pitch + ((gfloat) IsKeyDown (KEY_DOWN) - (gfloat) IsKeyDown (KEY_UP)) * 1.2f * delta,
	                     0.05f, 1.2f);
	if (along == 0.0f && aside == 0.0f)
		return;
	dx = -s * along + c * aside;
	dz = -c * along - s * aside;
	lrg_entity3d_get_position (game->player, p);
	p[0] += dx * 4.0f * delta;
	p[2] += dz * 4.0f * delta;
	lrg_entity3d_set_position (game->player, p);
	{
		static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

		lrg_math3d_quat_from_axis_angle (up, atan2f (dx, dz), q);
		lrg_entity3d_set_rotation (game->player, q);
	}
}

/* The gameplay camera follows the player all the time, cutscene or not, so
 * that it is where it belongs when the view comes back. */
static void
follow_player (Game *game)
{
	gfloat       p[3];
	const gfloat far_away = 6.5f, flat = far_away * cosf (game->pitch);

	lrg_entity3d_get_position (game->player, p);
	lrg_camera3d_set_target_xyz (LRG_CAMERA3D (game->camera), p[0], p[1] + 0.6f, p[2]);
	lrg_camera3d_set_position_xyz (LRG_CAMERA3D (game->camera), p[0] + sinf (game->yaw) * flat,
	                               p[1] + 0.6f + far_away * sinf (game->pitch), p[2] + cosf (game->yaw) * flat);
}

static void
on_event (LrgCutsceneDirector *director,
          const gchar         *name,
          const gchar         *payload,
          gfloat               time,
          gpointer             user_data)
{
	Game *game = user_data;

	(void) director;
	(void) time;
	g_free (game->news);
	game->news = g_strdup_printf ("%s %s", name, payload != NULL ? payload : "");
}

static void
handle_keys (Game *game)
{
	g_autoptr(GError) error = NULL;

	if (IsKeyPressed (KEY_C))
		lrg_cutscene_director_play (game->director, game->arrival);
	if (IsKeyPressed (KEY_SPACE))
		lrg_cutscene_director_skip (game->director);
	if (IsKeyPressed (KEY_P))
		lrg_cutscene_director_set_paused (game->director, !lrg_cutscene_director_get_paused (game->director));
	if (IsKeyPressed (KEY_ONE))
		lrg_cutscene_director_handle_action (game->director, "1");
	if (IsKeyPressed (KEY_TWO))
		lrg_cutscene_director_handle_action (game->director, "2");
}

/* The unattended run of --shots: starts the cutscene after a second and
 * answers "1", or "2" with --leave. */
static void
play_script (Game     *game,
             guint     frame,
             gboolean  leave)
{
	static guint asked = 0;

	if (frame == 60)
		lrg_cutscene_director_play (game->director, game->arrival);
	if (lrg_cutscene_director_get_choice (game->director, NULL, NULL) != NULL && ++asked == 60)
		lrg_cutscene_director_handle_action (game->director, leave ? "2" : "1");
}

static void
draw_hud (Game *game)
{
	GrlColor white = { 255, 255, 255, 255 };

	if (lrg_cutscene_director_is_hud_hidden (game->director))
		return;
	grl_draw_text ("WASD walk   arrows look   C cutscene   Esc quit", 20, 20, 20, &white);
	if (game->news != NULL)
		grl_draw_text (game->news, 20, 48, 20, &white);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)     context = g_option_context_new ("- a cutscene in a running game");
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autofree gchar             *shots = NULL;
	g_autofree gchar             *data = NULL;
	g_autofree gchar             *path = NULL;
	gboolean                      license = FALSE, leave = FALSE;
	gint                          every = 30, last = 900;
	guint                         frame = 0;
	Game                          game = { 0 };
	const GOptionEntry            entries[] = {
		{ "shots", 's', 0, G_OPTION_ARG_FILENAME, &shots, "Play by itself, save pictures to DIR and exit", "DIR" },
		{ "every", 'e', 0, G_OPTION_ARG_INT, &every, "Save every Nth frame (default 30)", "N" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &last, "Frames of an unattended run (default 900)", "N" },
		{ "leave", 'l', 0, G_OPTION_ARG_NONE, &leave, "Send the taxi away in an unattended run", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Directory of arrival.rcutscene", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Examples:\n"
	                                  "  cutscene-demo\n"
	                                  "  cutscene-demo --shots /tmp/shots --every 60\n"
	                                  "  cutscene-demo --shots /tmp/shots --leave\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("cutscene-demo: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (data == NULL)
		data = g_strdup (g_file_test ("data/cutscene", G_FILE_TEST_IS_DIR) ? "data/cutscene" : "examples/data/cutscene");
	if (shots != NULL && g_mkdir_with_parents (shots, 0755) != 0)
	{
		g_printerr ("cutscene-demo: cannot create %s: %s\n", shots, g_strerror (errno));
		return 1;
	}
	path = g_build_filename (data, "arrival.rcutscene", NULL);
	game.arrival = lrg_cutscene_new_from_file (path, &error);
	if (game.arrival == NULL)
	{
		g_printerr ("cutscene-demo: %s\n", error->message);
		return 1;
	}

	SetConfigFlags (FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
	window = grl_window_new (WINDOW_W, WINDOW_H, "libregnum - cutscene-demo");
	if (shots == NULL)
		grl_window_set_target_fps (window, 60);

	/* --- A game --------------------------------------------------------- */
	game.world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (game.world);
	game.camera = lrg_camera_thirdperson_new ();
	game.yaw = 0.3f;
	game.pitch = 0.32f;
	build_street (&game);
	lrg_world3d_set_active_camera (game.world, LRG_CAMERA (game.camera));
	renderer = lrg_world3d_renderer_new ();

	/* --- And what it needs for cutscenes --------------------------------- */
	game.director = lrg_cutscene_director_new (game.world);
	lrg_cutscene_director_set_role (game.director, "player", game.player);
	lrg_cutscene_director_set_role (game.director, "vehicle", game.taxi);
	g_signal_connect (game.director, "event", G_CALLBACK (on_event), &game);
	lrg_cutscene_director_prepare (game.director, game.arrival);

	while (!grl_window_should_close (window) && (shots == NULL || (gint) frame < last))
	{
		gfloat delta = (shots != NULL) ? 1.0f / 60.0f : GetFrameTime ();
		gint   width = GetScreenWidth (), height = GetScreenHeight ();

		handle_keys (&game);
		if (shots != NULL)
			play_script (&game, frame, leave);
		control_player (&game, delta);
		run_street (&game, delta);
		follow_player (&game);

		lrg_cutscene_director_set_view_size (game.director, width, height);
		lrg_cutscene_director_update (game.director, delta);
		lrg_world3d_step (game.world, delta);

		BeginDrawing ();
		ClearBackground (BLACK);
		lrg_world3d_renderer_render (renderer, game.world, NULL, NULL, width, height);
		draw_hud (&game);
		lrg_cutscene_director_draw (game.director, width, height);
		if (shots != NULL && (gint) frame % MAX (every, 1) == 0)
		{
			g_autofree gchar *file = g_strdup_printf ("%s/cutscene-%04u.png", shots, frame);
			Image             picture;

			rlDrawRenderBatchActive ();
			picture = LoadImageFromScreen ();
			if (!ExportImage (picture, file))
				g_printerr ("cutscene-demo: could not write %s\n", file);
			UnloadImage (picture);
		}
		EndDrawing ();
		frame++;
	}

	lrg_world3d_renderer_release (renderer);
	g_clear_object (&game.director);
	g_clear_object (&game.arrival);
	g_clear_object (&game.world);
	g_clear_object (&game.camera);
	g_free (game.news);
	return 0;
}
