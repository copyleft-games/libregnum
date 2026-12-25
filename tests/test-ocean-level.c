/* test-ocean-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * ocean3d in levels: files, saving, beaches, and what is drawn above and below.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define W 200
#define H 125

static GrlWindow *window;

static const gchar text[] =
	"type: level\n"
	"name: sea\n"
	"environment:\n"
	"  sky: {source: gradient, zenith: [0.2, 0.35, 0.6], horizon: [0.65, 0.75, 0.8], ground: [0.1, 0.1, 0.1]}\n"
	"  ambient: {color: [0.5, 0.5, 0.5], intensity: 1.0}\n"
	"nodes:\n"
	"  - name: Ocean\n"
	"    guid: d1000000-0000-4000-8000-000000000001\n"
	"    transform: {location: [0, 1.5, 0]}\n"
	"    components:\n"
	"      - {type: ocean3d, props: {wind-speed: 8, depth: 6, tide-range: 1, tide-phase: 0, algae: 0.05}}\n"
	"  - name: Sand\n"
	"    guid: d1000000-0000-4000-8000-000000000002\n"
	"    transform: {location: [0, -5, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, material: {color: [0.8, 0.7, 0.5, 1.0]}, params: {size_x: 300, size_y: 1, size_z: 300}}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 150, half-extent-y: 0.5, half-extent-z: 150}}\n"
	"  - name: Raft\n"
	"    guid: d1000000-0000-4000-8000-000000000003\n"
	"    transform: {location: [0, 2, 0]}\n"
	"    components:\n"
	"      - {type: raft3d, props: {well-length: 2, well-width: 1.5, well-height: 0.2, well-floor: 0.2}}\n"
	"      - {type: raft-part3d, props: {kind: foam, size-x: 3, size-y: 0.4, size-z: 2}}\n"
	"  - name: Swimmer\n"
	"    guid: d1000000-0000-4000-8000-000000000004\n"
	"    transform: {location: [5, 0, 0]}\n"
	"    components:\n"
	"      - {type: swimmer3d, props: {training: 0.8, fins: true}}\n";

static LrgLevel *
load (LrgWorld3D **out_world)
{
	g_autofree gchar *dir = g_dir_make_tmp ("ocean-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (dir, "sea.rlevel", NULL);
	g_autoptr(GError) error = NULL;
	LrgLevel         *level;

	g_assert_true (g_file_set_contents (path, text, -1, &error));
	*out_world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, *out_world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (*out_world);
	g_unlink (path);
	g_rmdir (dir);
	return level;
}

static void
run (LrgWorld3D *world,
     guint       n)
{
	while (n-- > 0)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

static LrgComponent *
component (LrgWorld3D  *world,
           const gchar *name,
           GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return LRG_COMPONENT (lrg_entity3d_get_component (entity, type));
}

/* What the file says is what there is; the ground is the level's. */
static void
test_file (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	g_autoptr(LrgLevel)   level = load (&world);
	LrgOceanComponent    *ocean = lrg_ocean_component_find (world);
	LrgOcean             *sea;
	gfloat                p[3];

	g_assert_nonnull (ocean);
	run (world, 240);
	sea = lrg_ocean_component_get_ocean (ocean);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_level (sea), 2.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_ground (sea, 3.0f, -4.0f), -4.5f, 0.01f);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Raft"), p);
	g_assert_cmpfloat_with_epsilon (p[1], lrg_ocean_get_height (sea, p[0], p[2]), 0.9f);
	{
		LrgSwimmerComponent *who = LRG_SWIMMER_COMPONENT (component (world, "Swimmer", LRG_TYPE_SWIMMER_COMPONENT));
		LrgSwimmerState      s;

		lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (who), &s);
		g_assert_cmpfloat (s.submerged, >, 0.5f);
		g_assert_true (s.conscious);
	}
}

/* A game that is saved and read goes on in the same waves. */
static void
hand_over (LrgWorld3D  *from,
           LrgWorld3D  *to,
           const gchar *name,
           GType        type)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *saved = NULL;
	g_autoptr(GError)         error = NULL;

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (component (from, name, type)), out, &error));
	saved = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (saved, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (component (to, name, type)), in, &error));
	g_assert_no_error (error);
}

static void
test_save (void)
{
	const GType           types[] = { LRG_TYPE_OCEAN_COMPONENT, LRG_TYPE_RAFT_COMPONENT, LRG_TYPE_SWIMMER_COMPONENT };
	const gchar *const    names[] = { "Ocean", "Raft", "Swimmer" };
	g_autoptr(LrgWorld3D) first = NULL;
	g_autoptr(LrgWorld3D) second = NULL;
	g_autoptr(LrgLevel)   a = load (&first);
	g_autoptr(LrgLevel)   b = load (&second);
	guint                 i;
	gfloat                x;

	run (first, 200);
	lrg_deck_water_add (lrg_raft_component_get_water (LRG_RAFT_COMPONENT (component (first, "Raft", LRG_TYPE_RAFT_COMPONENT))), 0.1);
	for (i = 0; i < 3; i++)
		hand_over (first, second, names[i], types[i]);
	/* one step on both sides: loading waits for one */
	run (first, 1);
	run (second, 1);
	for (x = -20.0f; x < 20.0f; x += 3.7f)
		g_assert_cmpfloat_with_epsilon (lrg_sea_get_height (lrg_ocean_get_sea (lrg_ocean_component_get_ocean (lrg_ocean_component_find (first))), x, x),
		                                lrg_sea_get_height (lrg_ocean_get_sea (lrg_ocean_component_get_ocean (lrg_ocean_component_find (second))), x, x), 2e-3f);
	g_assert_cmpfloat_with_epsilon (lrg_deck_water_get_volume (lrg_raft_component_get_water (LRG_RAFT_COMPONENT (component (second, "Raft", LRG_TYPE_RAFT_COMPONENT)))),
	                                0.1, 0.02);
	run (second, 60);
}

/* After a gale, while the wind falls and in the calm, the sea that is read is the
 * one that was saved, and it dies away as that does. */
static void
test_calm (void)
{
	g_autoptr(LrgWorld3D) first = NULL;
	g_autoptr(LrgLevel)   a = load (&first);
	LrgOceanComponent    *ocean = lrg_ocean_component_find (first);
	guint                 round;

	g_object_set (ocean, "wind-speed", 24.0, "near-cells", 0u, "surf-cells", 0u, NULL);
	run (first, 10);
	g_object_set (ocean, "wind-speed", 0.0, NULL);
	for (round = 0; round < 2; round++)
	{
		g_autoptr(LrgWorld3D) second = NULL;
		g_autoptr(LrgLevel)   b = load (&second);
		LrgSea               *sea[2];
		guint                 i;

		g_object_set (lrg_ocean_component_find (second), "wind-speed", 0.0, "near-cells", 0u, "surf-cells", 0u, NULL);
		run (first, round == 0 ? 60 * 20 : 60 * 100);
		hand_over (first, second, "Ocean", LRG_TYPE_OCEAN_COMPONENT);
		sea[0] = lrg_ocean_get_sea (lrg_ocean_component_get_ocean (ocean));
		sea[1] = lrg_ocean_get_sea (lrg_ocean_component_get_ocean (lrg_ocean_component_find (second)));
		for (i = 0; i < 2; i++)
		{
			run (first, i == 0 ? 1 : 300);
			run (second, i == 0 ? 1 : 300);
			g_test_message ("%.3f and %.3f m", lrg_sea_get_significant_height (sea[0]), lrg_sea_get_significant_height (sea[1]));
			g_assert_cmpfloat (lrg_sea_get_significant_height (sea[0]), >, 1.0f);
			g_assert_cmpfloat_with_epsilon (lrg_sea_get_significant_height (sea[0]), lrg_sea_get_significant_height (sea[1]), 0.02f);
			g_assert_cmpfloat_with_epsilon (lrg_sea_get_height (sea[0], 3.0f, 4.0f), lrg_sea_get_height (sea[1], 3.0f, 4.0f), 0.05f);
		}
	}
}

/* What cannot be read is said. */
static void
test_refused (void)
{
	const GType           types[] = { LRG_TYPE_OCEAN_COMPONENT, LRG_TYPE_SWIMMER_COMPONENT };
	const gchar *const    names[] = { "Ocean", "Swimmer" };
	const gchar *const    keys[] = { "waves", "body" };
	const gchar *const    said[] = { "*saved sea cannot be read*", "*saved body cannot be read*" };
	g_autoptr(LrgWorld3D) world = NULL;
	g_autoptr(LrgLevel)   level = load (&world);
	guint                 i;

	run (world, 5);
	for (i = 0; i < G_N_ELEMENTS (types); i++)
	{
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autofree gchar         *saved = NULL;
		LrgSaveable              *it = LRG_SAVEABLE (component (world, names[i], types[i]));

		lrg_save_context_write_string (out, keys[i], "ocean1 0 0 0 0|sea1 1 2 3");
		saved = lrg_save_context_to_string (out, NULL);
		in = lrg_save_context_new_for_load (saved, NULL);
		g_assert_true (lrg_saveable_load (it, in, NULL));
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, said[i]);
		run (world, 1);
		g_test_assert_expected_messages ();
	}
}

/* A swimmer lies in the water, and a diver has the head below the feet: read, the
 * body is where it was, heads where it did and goes on. */
static void
test_diver (void)
{
	const gfloat down[] = { 0.0f, -0.1f, -1.0f, 0.5f };
	guint        i, k;

	for (i = 0; i < G_N_ELEMENTS (down); i++)
	{
		g_autoptr(LrgWorld3D) first = NULL;
		g_autoptr(LrgWorld3D) second = NULL;
		g_autoptr(LrgLevel)   a = load (&first);
		g_autoptr(LrgLevel)   b = load (&second);
		LrgWorld3D           *world[2] = { first, second };
		const gfloat          way[3] = { 0.6f, down[i], 0.8f };
		const gfloat          from[3] = { 5.0f, -1.5f, 0.0f };
		LrgSwimmerComponent  *who[2];
		LrgEntity3D          *entity[2];
		gfloat                at[2][3], speed[2][3], m[2][16], p[3], q[4];

		for (k = 0; k < 2; k++)
		{
			entity[k] = lrg_world3d_find_by_name (world[k], "Swimmer");
			who[k] = LRG_SWIMMER_COMPONENT (component (world[k], "Swimmer", LRG_TYPE_SWIMMER_COMPONENT));
			lrg_entity3d_set_world_position (entity[k], from);
			g_object_set (who[k], "hold-breath", TRUE, NULL);
		}
		lrg_swimmer_component_steer (who[0], way, 1.0f);
		run (world[0], 100);
		lrg_entity3d_get_world_position (entity[0], p);
		lrg_entity3d_get_world_rotation (entity[0], q);
		run (world[1], 1);
		lrg_entity3d_set_world_position (entity[1], p);
		lrg_entity3d_set_world_rotation (entity[1], q);
		hand_over (world[0], world[1], "Ocean", LRG_TYPE_OCEAN_COMPONENT);
		hand_over (world[0], world[1], "Swimmer", LRG_TYPE_SWIMMER_COMPONENT);
		lrg_swimmer_component_steer (who[1], way, 1.0f);
		for (k = 0; k < 2; k++)
		{
			run (world[k], 1);
			g_assert_true (lrg_dynamics_world_get_position (lrg_world3d_get_physics (world[k]), lrg_swimmer_component_get_body_id (who[k]), at[k], NULL));
			g_assert_true (lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (world[k]), lrg_swimmer_component_get_body_id (who[k]), speed[k], NULL));
			lrg_entity3d_get_world_matrix (entity[k], m[k]);
		}
		g_test_message ("down %g: %.2f %.2f %.2f and %.2f %.2f %.2f", down[i], at[0][0], at[0][1], at[0][2], at[1][0], at[1][1], at[1][2]);
		for (k = 0; k < 3; k++)
		{
			g_assert_cmpfloat_with_epsilon (at[0][k], at[1][k], 0.05f);
			g_assert_cmpfloat_with_epsilon (speed[0][k], speed[1][k], 0.1f);
			/* along the body, and across */
			g_assert_cmpfloat_with_epsilon (m[0][4 + k], m[1][4 + k], 0.1f);
			g_assert_cmpfloat_with_epsilon (m[0][8 + k], m[1][8 + k], 0.1f);
		}
	}
}

static Image
shoot (LrgWorld3D   *world,
       const gfloat *eye,
       const gfloat *target)
{
	g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
	g_autoptr(LrgCamera3D)        camera = lrg_camera3d_new ();
	g_autoptr(GrlRenderTexture)   to = grl_render_texture_new (W, H);
	Image                         shot;
	guint                         i;

	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
	lrg_camera3d_set_fovy (camera, 60.0f);
	lrg_world3d_set_active_camera (world, LRG_CAMERA (camera));
	run (world, 3);
	for (i = 0; i < 2; i++)
	{
		BeginDrawing ();
		lrg_world3d_renderer_render (renderer, world, camera, to, W, H);
		EndDrawing ();
	}
	memset (&shot, 0, sizeof shot);
	grl_render_texture_begin (to);
	shot.data = rlReadScreenPixels (W, H);
	grl_render_texture_end (to);
	shot.width = W;
	shot.height = H;
	shot.mipmaps = 1;
	shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	lrg_world3d_set_active_camera (world, NULL);
	return shot;
}

/* Mean colour of some rows. */
static void
mean (const Image *shot,
      guint        from,
      guint        to,
      gdouble     *out)
{
	const guint8 *p = shot->data;
	guint         x, y, k;

	out[0] = out[1] = out[2] = 0.0;
	for (y = from; y < to; y++)
		for (x = 0; x < W; x++)
			for (k = 0; k < 3; k++)
				out[k] += (gdouble) p[(y * W + x) * 4 + k] / ((to - from) * W);
}

/* From above water is darker than the sky; below, sand loses its red with
 * distance, and the window of Snell is bright. */
static void
test_drawn (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	g_autoptr(LrgLevel)   level = NULL;
	const gfloat          above[3] = { 30.0f, 5.0f, 12.0f };
	const gfloat          ahead[3] = { 30.0f, 4.0f, 0.0f };
	const gfloat          below[3] = { 30.0f, -2.0f, 12.0f };
	const gfloat          sand[3] = { 30.0f, -4.4f, 4.0f };
	const gfloat          up[3] = { 30.0f, 4.0f, 10.0f };
	gdouble               sky[3], sea[3], near[3], far[3], window_light[3];
	Image                 shot;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	level = load (&world);
	run (world, 30);
	shot = shoot (world, above, ahead);
	mean (&shot, 0, 25, sky);
	mean (&shot, 88, 125, sea);
	if (g_getenv ("OCEAN_PICTURES") != NULL)
		ExportImage (shot, "above.png");
	UnloadImage (shot);
	g_test_message ("sky %.0f %.0f %.0f, sea %.0f %.0f %.0f", sky[0], sky[1], sky[2], sea[0], sea[1], sea[2]);
	g_assert_cmpfloat (sea[0], <, 0.7 * sky[0]);
	g_assert_cmpfloat (sea[2], >, sea[0]);
	shot = shoot (world, below, sand);
	mean (&shot, 38, 50, far);
	mean (&shot, 106, 125, near);
	if (g_getenv ("OCEAN_PICTURES") != NULL)
		ExportImage (shot, "below.png");
	UnloadImage (shot);
	g_test_message ("sand near %.0f %.0f %.0f, far %.0f %.0f %.0f", near[0], near[1], near[2], far[0], far[1], far[2]);
	g_assert_cmpfloat (near[0] / near[2], >, 1.3 * far[0] / far[2]);
	shot = shoot (world, below, up);
	mean (&shot, 50, 75, window_light);
	if (g_getenv ("OCEAN_PICTURES") != NULL)
		ExportImage (shot, "up.png");
	UnloadImage (shot);
	g_test_message ("window %.0f %.0f %.0f", window_light[0], window_light[1], window_light[2]);
	g_assert_cmpfloat (window_light[2], >, 1.3 * far[2]);
}

static gfloat
bank (gfloat   x,
      gfloat   z,
      gpointer data)
{
	(void) z;
	return *(const gfloat *) data - 0.4f + 0.06f * x;
}

/* A lake in the mountains is drawn as the sea is: heights that count from sea
 * level were half a metre apart up there. */
static void
test_high (void)
{
	guint8 *shots[2];
	gfloat  level[2] = { 0.0f, 640.0f };
	guint   i, k;
	gdouble apart = 0.0;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgOcean)         ocean = lrg_ocean_new (NULL);
		g_autoptr(LrgWaterSurface)  surface = lrg_water_surface_new ();
		g_autoptr(GrlRenderTexture) to = grl_render_texture_new (W, H);
		const gfloat                eye[3] = { -14.0f, level[i] + 4.0f, 0.0f };
		const Camera3D              camera = { { eye[0], eye[1], eye[2] }, { 0.0f, level[i], 0.0f }, { 0.0f, 1.0f, 0.0f }, 60.0f, CAMERA_PERSPECTIVE };

		lrg_ocean_set_level (ocean, level[i]);
		lrg_sea_set_wind (lrg_ocean_get_sea (ocean), 10.0f, 2.0f);
		lrg_sea_settle (lrg_ocean_get_sea (ocean), -1.0f);
		lrg_ocean_set_ground (ocean, bank, &level[i], NULL);
		lrg_ocean_update_surface (ocean, surface, eye, 0.5f);
		BeginDrawing ();
		grl_render_texture_begin (to);
		ClearBackground (BLACK);
		BeginMode3D (camera);
		g_assert_true (lrg_water_surface_draw (surface, eye, 0.0f));
		EndMode3D ();
		shots[i] = rlReadScreenPixels (W, H);
		grl_render_texture_end (to);
		EndDrawing ();
	}
	for (k = 0; k < W * H * 4; k++)
		apart += abs (shots[0][k] - shots[1][k]) / (gdouble) (W * H * 4);
	g_test_message ("%.3f of 255 apart", apart);
	g_assert_cmpfloat (apart, <, 0.6);
	MemFree (shots[0]);
	MemFree (shots[1]);
}

/* In shallows waves are lower than out at sea.  An eye that the waves out there
 * would go over, but not those that are drawn here, is not in the water. */
static void
test_shallows (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	g_autoptr(LrgLevel)   level = NULL;
	LrgOcean             *ocean;
	gfloat                eye[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                target[3];
	gdouble               sky[3];
	Image                 shot;
	guint                 i;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	level = load (&world);
	/* the sand goes up to 30 cm below the water */
	lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (world, "Sand"), 0.0f, 1.2f, 0.0f);
	g_object_set (lrg_ocean_component_find (world), "wind-speed", 18.0, "surf-cells", 0u, "near-cells", 0u, "lens-drops", FALSE, NULL);
	run (world, 30);
	ocean = lrg_ocean_component_get_ocean (lrg_ocean_component_find (world));
	for (i = 0; i < 4000 && !(eye[1] > 0.0f); i++)
	{
		const gfloat x = -60.0f + 0.03f * i;
		const gfloat here = lrg_ocean_get_height (ocean, x, 0.0f);

		if (lrg_sea_get_height (lrg_ocean_get_sea (ocean), x, 0.0f) > here + 1.5f)
		{
			eye[0] = x;
			eye[1] = here + 0.7f;
		}
	}
	g_assert_cmpfloat (eye[1], >, 0.0f);
	target[0] = eye[0] + 10.0f;
	target[1] = eye[1] + 8.0f;
	target[2] = 0.0f;
	shot = shoot (world, eye, target);
	mean (&shot, 0, 25, sky);
	UnloadImage (shot);
	g_test_message ("the sky is %.0f %.0f %.0f", sky[0], sky[1], sky[2]);
	/* the water would take the red */
	g_assert_cmpfloat (sky[0], >, 0.35 * sky[2]);
}

/* What is built on the ground is ground some seconds later, also where the surf
 * keeps what it saw; and it is there where one comes to. */
static void
test_built (void)
{
	g_autoptr(LrgWorld3D)      world = NULL;
	g_autoptr(LrgLevel)        level = load (&world);
	g_autoptr(LrgPhysicsShape) block = lrg_physics_shape_new_box (3.0f, 1.0f, 3.0f);
	LrgOceanComponent         *ocean = lrg_ocean_component_find (world);
	LrgOcean                  *sea;
	const gfloat               here[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat               there[3] = { 60.0f, 1.0f, 0.0f };
	const gfloat               at[2][3] = { { 0.0f, -3.5f, 6.0f }, { 60.0f, -3.5f, 6.0f } };
	guint                      id;
	guint                      i;

	g_object_set (ocean, "surf-cells", 32u, NULL);
	lrg_ocean_component_set_focus (ocean, here);
	run (world, 60);
	sea = lrg_ocean_component_get_ocean (ocean);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_ground (sea, 0.0f, 6.0f), -4.5f, 0.01f);
	for (i = 0; i < 2; i++)
		g_assert_true (lrg_dynamics_world_add_body (lrg_world3d_get_physics (world), block, LRG_DYNAMICS_BODY_STATIC, 0.0f, at[i], NULL, &id, NULL));
	run (world, 1150);
	/* on what lies on the ground one does not stand: the lowest counts, as under
	 * a pier; so take the sand away */
	lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Sand"));
	run (world, 1150);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_ground (sea, 0.0f, 6.0f), -2.5f, 0.01f);
	lrg_ocean_component_set_focus (ocean, there);
	run (world, 5);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_ground (sea, 60.0f, 6.0f), -2.5f, 0.01f);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_ground (sea, 60.0f, 20.0f), -4.0f, 0.01f);
}

static gfloat
count_ground (gfloat   x,
              gfloat   z,
              gpointer data)
{
	(*(guint *) data)++;
	return -20.0f + 0.01f * x + 0.02f * z;
}

/* Each look at the ground is a ray through a level.  A camera that travels asks
 * for a row of them a frame, not for a square kilometre whenever it has gone some
 * way. */
static void
test_travels (void)
{
	g_autoptr(LrgOcean)        ocean = lrg_ocean_new (NULL);
	g_autoptr(LrgWaterSurface) surface = lrg_water_surface_new ();
	gfloat                     eye[3] = { 0.0f, 3.0f, 0.0f };
	guint                      looks = 0;
	guint                      most = 0;
	guint                      i;

	lrg_ocean_set_ground (ocean, count_ground, &looks, NULL);
	lrg_ocean_update_surface (ocean, surface, eye, 0.5f);
	g_assert_cmpuint (looks, >=, 128 * 128);
	for (i = 0; i < 600; i++)
	{
		looks = 0;
		eye[0] += 0.7f;
		eye[2] -= 0.9f;
		lrg_ocean_update_surface (ocean, surface, eye, 0.5f);
		most = MAX (most, looks);
	}
	g_test_message ("%u looks in a frame at most", most);
	g_assert_cmpuint (most, <=, 256);
}

/* The surface goes to the card, away with the window's things, and back. */
static void
test_release (void)
{
	g_autoptr(LrgOcean)        ocean = lrg_ocean_new (NULL);
	g_autoptr(LrgWaterSurface) surface = lrg_water_surface_new ();
	const gfloat               eye[3] = { 0.0f, 2.0f, 0.0f };
	const gfloat               bad[3] = { NAN, 0.0f, INFINITY };

	lrg_ocean_update_surface (ocean, surface, bad, NAN);
	lrg_ocean_update_surface (ocean, surface, eye, 0.5f);
	if (window == NULL)
	{
		g_assert_false (lrg_water_surface_draw (surface, eye, 0.0f));
		return;
	}
	BeginDrawing ();
	g_assert_true (lrg_water_surface_draw (surface, eye, 0.0f));
	lrg_water_surface_release_gpu (surface);
	lrg_ocean_update_surface (ocean, surface, eye, 1.0f);
	g_assert_true (lrg_water_surface_draw (surface, eye, 0.0f));
	g_assert_true (lrg_water_surface_draw_depth (surface, 0.0f));
	EndDrawing ();
}

/* Murk: clear water shows what is far off, a river's mouth does not. */
static void
test_sight (void)
{
	g_autoptr(LrgOcean) ocean = lrg_ocean_new (NULL);
	gfloat              a[3], b[3], fade[3];
	gfloat              clear;

	lrg_ocean_set_murk (ocean, 0.0f, 0.0f);
	clear = lrg_ocean_get_sight (ocean);
	g_assert_cmpfloat (clear, >, 60.0f);
	g_assert_cmpfloat (clear, <, 100.0f);
	lrg_ocean_get_optics (ocean, a, b, fade);
	g_assert_cmpfloat (fade[0], >, fade[1]);
	g_assert_cmpfloat (fade[1], >, fade[2]);
	lrg_ocean_set_murk (ocean, 5.0f, 20.0f);
	g_assert_cmpfloat (lrg_ocean_get_sight (ocean), <, 1.0f);
	lrg_ocean_set_murk (ocean, NAN, INFINITY);
	g_assert_true (isfinite (lrg_ocean_get_sight (ocean)));
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (W, H, "ocean level");
		if (!IsWindowReady ())
			g_clear_object (&window);
	}
	g_test_add_func ("/ocean/level/file", test_file);
	g_test_add_func ("/ocean/level/save", test_save);
	g_test_add_func ("/ocean/level/calm", test_calm);
	g_test_add_func ("/ocean/level/refused", test_refused);
	g_test_add_func ("/ocean/level/diver", test_diver);
	g_test_add_func ("/ocean/level/drawn", test_drawn);
	g_test_add_func ("/ocean/level/high", test_high);
	g_test_add_func ("/ocean/level/shallows", test_shallows);
	g_test_add_func ("/ocean/level/travels", test_travels);
	g_test_add_func ("/ocean/level/built", test_built);
	g_test_add_func ("/ocean/level/release", test_release);
	g_test_add_func ("/ocean/level/sight", test_sight);
	{
		const int status = g_test_run ();

		g_clear_object (&window);
		return status;
	}
}
