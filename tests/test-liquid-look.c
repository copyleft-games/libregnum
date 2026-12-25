/* test-liquid-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquid on the screen: LrgLiquidRenderer, its component in a level, and the
 * moving mesh of LrgWaterSurface.  Needs a window (build-aux/xrun.sh).
 */

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define W (320)
#define H (200)

static GrlWindow *window;

static Image
draw (LrgWorld3D         *world,
      LrgWorld3DRenderer *renderer)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (W, H);
	Image                       shot;

	lrg_world3d_renderer_render (renderer, world, NULL, target, W, H);
	rlDrawRenderBatchActive ();
	memset (&shot, 0, sizeof shot);
	grl_render_texture_begin (target);
	shot.data = rlReadScreenPixels (W, H);
	grl_render_texture_end (target);
	shot.width = W;
	shot.height = H;
	shot.mipmaps = 1;
	shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	return shot;
}

static LrgWorld3D *
new_scene (void)
{
	LrgWorld3D                         *world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              eye = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              back = lrg_entity3d_new ();
	g_autoptr(LrgCameraComponent)       camera = lrg_camera_component_new ();
	g_autoptr(LrgMeshRendererComponent) wall = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgMaterial)              red = lrg_material_new ();
	const gfloat                        at[3] = { 0.0f, 0.5f, 2.0f };
	const gfloat                        behind[3] = { 0.0f, 0.5f, -1.0f };

	lrg_material_set_base_color (red, 0.9f, 0.2f, 0.1f, 1.0f);
	g_object_set (wall, "size-x", 8.0f, "size-y", 8.0f, "size-z", 0.1f, NULL);
	lrg_mesh_renderer_component_set_material (wall, G_OBJECT (red));
	lrg_entity3d_add_component (eye, LRG_COMPONENT (camera));
	lrg_entity3d_set_position (eye, at);
	lrg_entity3d_add_component (back, LRG_COMPONENT (wall));
	lrg_entity3d_set_position (back, behind);
	lrg_world3d_add_entity (world, eye);
	lrg_world3d_add_entity (world, back);
	return world;
}

/* A box of milk before a red wall is white, and nothing beside it changes; a
 * box of water lets the red through. */
static void
test_particles (void)
{
	const gchar *const names[] = { "milk", "water" };
	guint              k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgWorld3D)                  world = new_scene ();
		g_autoptr(LrgWorld3DRenderer)          renderer = lrg_world3d_renderer_new ();
		g_autoptr(LrgEntity3D)                 entity = lrg_entity3d_new ();
		g_autoptr(LrgLiquid)                   liquid = lrg_liquid_new_preset (names[k]);
		const gfloat                           min[3] = { -0.5f, 0.0f, -0.5f };
		const gfloat                           size[3] = { 1.0f, 1.0f, 1.0f };
		const gfloat                           lo[3] = { -0.3f, 0.2f, -0.2f };
		const gfloat                           hi[3] = { 0.3f, 0.8f, 0.2f };
		const gfloat                           sun[3] = { 0.0f, -1.0f, 0.0f };
		g_autoptr(LrgLiquidParticles)          p = NULL;
		g_autoptr(LrgLiquidParticlesComponent) component = NULL;
		LrgLiquidRenderer                     *look;
		Image                                  before;
		Image                                  after;
		Color                                  a;
		Color                                  b;
		gint                                   x;

		p = lrg_liquid_particles_new (liquid, min, size, 0.04f, 20000, LRG_AIR_BACKEND_CPU, NULL, NULL);
		component = lrg_liquid_particles_component_new (p);
		g_assert_true (lrg_liquid_particles_component_get_particles (component) == p);
		look = lrg_liquid_particles_component_get_renderer (component);
		lrg_liquid_renderer_set_smoothing (look, 2.0f);
		lrg_liquid_renderer_set_foam (look, 0.0f);
		lrg_liquid_renderer_set_sun (look, sun);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
		lrg_world3d_add_entity (world, entity);
		lrg_world3d_step (world, 1.0f / 60.0f);
		before = draw (world, renderer);
		lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
		after = draw (world, renderer);
		a = GetImageColor (before, W / 2, H / 2);
		b = GetImageColor (after, W / 2, H / 2);
		g_test_message ("%s: %d %d %d -> %d %d %d", names[k], a.r, a.g, a.b, b.r, b.g, b.b);
		if (k == 0)
			g_assert_cmpint (b.g, >, a.g + 40);
		else
		{
			g_assert_cmpint (b.r, >, b.g + 20);
			g_assert_cmpint (abs (a.g - b.g), <, 60);
		}
		for (x = 0; x < W; x += 7)
		{
			a = GetImageColor (before, x, 6);
			b = GetImageColor (after, x, 6);
			g_assert_cmpint (abs (a.r - b.r) + abs (a.g - b.g) + abs (a.b - b.b), <, 4);
		}
		UnloadImage (before);
		UnloadImage (after);
		lrg_liquid_renderer_release_gpu (look);
		lrg_world3d_renderer_release (renderer);
	}
	{
		/* without a world: nothing to draw, nothing drawn */
		g_autoptr(LrgLiquidRenderer)  alone = lrg_liquid_renderer_new ();
		const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat                  size[3] = { 1.0f, 1.0f, 1.0f };
		g_autoptr(LrgLiquidParticles) p = lrg_liquid_particles_new (NULL, min, size, 0.1f, 10, LRG_AIR_BACKEND_CPU, NULL, NULL);

		g_assert_false (lrg_liquid_renderer_draw (alone, p, NULL));
	}
}

/* The edge of a ball of what clings is a circle, and a smear with one particle in
 * every second cell is a skin and not rows of dots. */
static void
test_cling (void)
{
	g_autoptr(LrgWorld3D)                  world = new_scene ();
	g_autoptr(LrgWorld3DRenderer)          renderer = lrg_world3d_renderer_new ();
	g_autoptr(LrgEntity3D)                 entity = lrg_entity3d_new ();
	g_autoptr(LrgLiquid)                   milk = lrg_liquid_new_preset ("milk");
	const gfloat                           min[3] = { -0.5f, 0.0f, -0.9f };
	const gfloat                           size[3] = { 1.0f, 1.0f, 1.8f };
	const gfloat                           at[3] = { 0.0f, 0.5f, 0.4f };
	g_autoptr(LrgLiquidParticles)          p = lrg_liquid_particles_new (milk, min, size, 0.04f, 20000, LRG_AIR_BACKEND_CPU, NULL, NULL);
	g_autoptr(LrgLiquidParticlesComponent) component = lrg_liquid_particles_component_new (p);
	Image                                  before;
	Image                                  after;
	gdouble                                sum[2] = { 0.0, 0.0 };
	gdouble                                uneven;
	guint                                  dots = 0;
	guint                                  i;

	lrg_liquid_renderer_set_foam (lrg_liquid_particles_component_get_renderer (component), 0.0f);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_world3d_add_entity (world, entity);
	lrg_liquid_particles_set_wetting (p, G_MAXUINT, 80.0, 60.0);
	before = draw (world, renderer);
	lrg_liquid_particles_add_ball (p, 0, at, 0.22f, NULL);
	after = draw (world, renderer);
	for (i = 0; i < 120; i++)
	{
		const gdouble a = 2.0 * G_PI * i / 120.0;
		gdouble       r;

		for (r = 5.0; r < 95.0; r += 0.1)
		{
			const gint  x = (gint) floor (W / 2 + r * cos (a));
			const gint  y = (gint) floor (H / 2 + r * sin (a));
			const Color b = GetImageColor (before, x, y);
			const Color c = GetImageColor (after, x, y);

			if (abs (b.g - c.g) < 25)
				break;
		}
		sum[0] += r / 120.0;
		sum[1] += r * r / 120.0;
	}
	uneven = sqrt (MAX (sum[1] - sum[0] * sum[0], 0.0));
	g_test_message ("a circle of %.1f pixels, uneven by %.2f", sum[0], uneven);
	g_assert_cmpfloat (sum[0], >, 15.0);
	/* a circle of whole pixels has 0.35 to 0.45 itself */
	g_assert_cmpfloat (uneven, <, 0.6);
	UnloadImage (after);
	{
		/* on the wall, in every second cell of a square */
		g_autoptr(LrgLiquidParticles)          q = lrg_liquid_particles_new (milk, min, size, 0.04f, 20000, LRG_AIR_BACKEND_CPU, NULL, NULL);
		g_autoptr(LrgLiquidParticlesComponent) smear = lrg_liquid_particles_component_new (q);
		gint                                   x;
		gint                                   y;

		lrg_liquid_renderer_set_foam (lrg_liquid_particles_component_get_renderer (smear), 0.0f);
		lrg_liquid_particles_set_wetting (q, G_MAXUINT, 80.0, 60.0);
		for (x = -8; x < 8; x += 2)
			for (y = -8; y < 8; y += 2)
			{
				const gfloat lo[3] = { (gfloat) x * 0.04f, 0.5f + (gfloat) y * 0.04f, -0.9f };
				const gfloat hi[3] = { lo[0] + 0.04f, lo[1] + 0.04f, -0.88f };

				lrg_liquid_particles_add_box (q, 0, lo, hi, NULL);
			}
		lrg_entity3d_remove_component (entity, LRG_COMPONENT (component));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (smear));
		after = draw (world, renderer);
		for (x = W / 2 - 8; x < W / 2 + 8; x++)
			for (y = H / 2 - 8; y < H / 2 + 8; y++)
				dots += abs (GetImageColor (before, x, y).g - GetImageColor (after, x, y).g) < 8;
		g_test_message ("%u particles, %u of 256 pixels in the smear are bare", lrg_liquid_particles_get_count (q), dots);
		g_assert_cmpuint (dots, ==, 0);
		UnloadImage (after);
		lrg_liquid_renderer_release_gpu (lrg_liquid_particles_component_get_renderer (smear));
	}
	UnloadImage (before);
	lrg_liquid_renderer_release_gpu (lrg_liquid_particles_component_get_renderer (component));
	lrg_world3d_renderer_release (renderer);
}

/* From properties only, as in a level: filled, with a jet, a body in it. */
static void
test_component (void)
{
	g_autoptr(LrgWorld3D)                  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)                 entity = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 tap = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 ball = lrg_entity3d_new ();
	g_autoptr(LrgLiquidParticlesComponent) component = NULL;
	g_autoptr(LrgLiquidSourceComponent)    jet = lrg_liquid_source_component_new (1.0f, 0.05f);
	g_autoptr(LrgRigidBodyComponent)       body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D)      shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_SPHERE, "radius", 0.1f, NULL);
	const gfloat                           at[3] = { 0.3f, 0.3f, 0.0f };
	const gfloat                           drop[3] = { -0.2f, 0.4f, 0.0f };
	LrgLiquidParticles                    *p;
	guint                                  first;
	guint                                  i;

	component = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, "size-x", 1.0f, "size-y", 1.0f, "size-z", 0.5f, "cell", 0.05f,
	                          "fill", 0.2f, "max-particles", 20000, NULL);
	g_object_set (jet, "jet", TRUE, "velocity-y", -1.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_entity3d_add_component (tap, LRG_COMPONENT (jet));
	lrg_entity3d_set_position (tap, at);
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (shape));
	lrg_entity3d_set_position (ball, drop);
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_add_entity (world, tap);
	lrg_world3d_add_entity (world, ball);
	lrg_world3d_ensure_physics (world);
	g_assert_null (lrg_liquid_particles_component_get_particles (component));
	lrg_world3d_step (world, 1.0f / 60.0f);
	p = lrg_liquid_particles_component_get_particles (component);
	g_assert_nonnull (p);
	first = lrg_liquid_particles_get_count (p);
	g_assert_cmpuint (first, >=, 20 * 10 * 4 * 8);
	for (i = 0; i < 60; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	/* a second of pi r2 v */
	g_test_message ("%u particles, then %u", first, lrg_liquid_particles_get_count (p));
	g_assert_cmpfloat_with_epsilon ((lrg_liquid_particles_get_count (p) - first) * lrg_liquid_particles_get_particle_volume (p),
	                                G_PI * 0.0025, 0.0005);
	g_object_set (jet, "rate", 0.0f, NULL);
	first = 0;
	for (i = 0; i < 30; i++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		if (i == 1)
			first = lrg_liquid_particles_get_count (p);
	}
	g_assert_cmpuint (lrg_liquid_particles_get_count (p), ==, first);
	{
		guint id = lrg_liquid_particles_add_collider (p, lrg_dynamics_world_get_shape (lrg_world3d_get_physics (world),
		                                              lrg_rigid_body_component_get_body_id (body)), (const gfloat[16]) { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 });

		g_assert_cmpuint (id, !=, G_MAXUINT);
		lrg_liquid_particles_remove_collider (p, id);
	}
}

/* The moving mesh of the water surface: a square before the wall. */
static void
test_moving_mesh (void)
{
	g_autoptr(LrgWaterSurface) surface = lrg_water_surface_new ();
	const gfloat               positions[12] = { -1, 0, -1, 1, 0, -1, 1, 0, 1, -1, 0, 1 };
	const gfloat               foam[4] = { 1, 1, 1, 1 };
	const guint32              indices[6] = { 0, 3, 2, 0, 2, 1 };
	const gfloat               eye[3] = { 0.0f, 3.0f, 0.01f };
	Camera3D                   camera = { { 0.0f, 3.0f, 0.01f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, 45.0f, CAMERA_PERSPECTIVE };
	guint                      round;

	lrg_water_surface_set_wave_count (surface, 0);
	for (round = 0; round < 3; round++)
	{
		RenderTexture2D target = LoadRenderTexture (64, 64);
		Image           shot;
		Color           c;

		if (round == 1)
			lrg_water_surface_set_moving_mesh (surface, positions, 12, NULL, foam, indices, 6);
		if (round == 2)
			lrg_water_surface_set_moving_mesh (surface, NULL, 0, NULL, NULL, NULL, 0);
		BeginTextureMode (target);
		ClearBackground (BLACK);
		BeginMode3D (camera);
		g_assert_true (lrg_water_surface_draw (surface, eye, 0.0f));
		EndMode3D ();
		EndTextureMode ();
		shot = LoadImageFromTexture (target.texture);
		c = GetImageColor (shot, 32, 32);
		g_test_message ("round %u: %d %d %d", round, c.r, c.g, c.b);
		if (round == 1)
			g_assert_cmpint (c.g, >, 60);
		else
			g_assert_cmpint (c.g, ==, 0);
		UnloadImage (shot);
		UnloadRenderTexture (target);
	}
}

/* Liquid as a body, seen from the side: what is behind 40 cm of it is as dark as 40 cm make it,
 * and not as all from there to the wall; with a hole of 20 cm in it as 20 cm. */
static void
test_body (void)
{
	static const gfloat        c[8][3] = { { -0.5f, 0.0f, -0.2f }, { 0.5f, 0.0f, -0.2f }, { 0.5f, 0.0f, 0.2f }, { -0.5f, 0.0f, 0.2f },
		                                   { -0.5f, 1.0f, -0.2f }, { 0.5f, 1.0f, -0.2f }, { 0.5f, 1.0f, 0.2f }, { -0.5f, 1.0f, 0.2f } };
	static const guint8        faces[4][4] = { { 3, 2, 6, 7 }, { 1, 0, 4, 5 }, { 0, 3, 7, 4 }, { 2, 1, 5, 6 } };
	static const guint8        order[6] = { 0, 1, 2, 0, 2, 3 };
	static const guint32       top[6] = { 0, 3, 2, 0, 2, 1 };
	const gfloat               hole[5] = { 0.0f, 0.0f, 0.1f, -0.1f, 0.9f };
	const gfloat               eye[3] = { 0.0f, 0.5f, 3.0f };
	const Camera3D             camera = { { 0.0f, 0.5f, 3.0f }, { 0.0f, 0.5f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 45.0f, CAMERA_PERSPECTIVE };
	const GrlColor             black = { 0, 0, 0, 255 };
	g_autoptr(LrgWaterSurface) surface = lrg_water_surface_new ();
	gfloat                     body[4 * 6 * 3];
	gdouble                    seen[3];
	guint                      k;
	guint                      i;

	for (i = 0; i < 24; i++)
		memcpy (&body[i * 3], c[faces[i / 6][order[i % 6]]], 3 * sizeof (gfloat));
	lrg_water_surface_set_colors (surface, &black, &black, &black);
	lrg_water_surface_set_absorption (surface, 5.0f, 5.0f, 5.0f);
	lrg_water_surface_set_wave_count (surface, 0);
	for (k = 0; k < 3; k++)
	{
		g_autoptr(GrlRenderTexture) target = grl_render_texture_new (W, H);
		Image                       shot;

		if (k > 0)
		{
			lrg_water_surface_set_moving_mesh (surface, c[4], 12, NULL, NULL, top, 6);
			lrg_water_surface_set_body (surface, body, G_N_ELEMENTS (body));
		}
		lrg_water_surface_set_holes (surface, k == 2 ? hole : NULL, k == 2 ? 1 : 0);
		grl_render_texture_begin (target);
		ClearBackground (WHITE);
		BeginMode3D (camera);
		DrawCube ((Vector3) { 0.0f, 0.5f, -2.0f }, 8.0f, 8.0f, 0.1f, (Color) { 200, 200, 200, 255 });
		rlDrawRenderBatchActive ();
		g_assert_true (lrg_water_surface_capture_scene (surface));
		g_assert_true (lrg_water_surface_draw (surface, eye, 0.0f));
		EndMode3D ();
		memset (&shot, 0, sizeof shot);
		shot.data = rlReadScreenPixels (W, H);
		grl_render_texture_end (target);
		shot.width = W;
		shot.height = H;
		shot.mipmaps = 1;
		shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		seen[k] = GetImageColor (shot, W / 2, H / 2).g;
		/* nothing beside it */
		g_assert_cmpint (GetImageColor (shot, 10, 10).g, ==, 200);
		UnloadImage (shot);
	}
	g_test_message ("behind nothing %.0f, behind 40 cm %.0f, with a hole of 20 cm %.0f", seen[0], seen[1], seen[2]);
	g_assert_cmpfloat (seen[0], ==, 200.0);
	g_assert_cmpfloat (fabs (seen[1] - 200.0 * exp (-5.0 * 0.4 / 2.2)), <, 5.0);
	g_assert_cmpfloat (fabs (seen[2] - 200.0 * exp (-5.0 * 0.2 / 2.2)), <, 5.0);
	lrg_water_surface_release_gpu (surface);
}

/* Bubbles are seen through the water and steam above it; as much steam comes as
 * the heat makes, and it is in the picture only while there is some. */
static void
test_bubbles (void)
{
	g_autoptr(LrgWorld3D)                world = new_scene ();
	g_autoptr(LrgWorld3DRenderer)        renderer = lrg_world3d_renderer_new ();
	g_autoptr(LrgEntity3D)               lake = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)               fire = lrg_entity3d_new ();
	g_autoptr(LrgLiquidParticlesComponent) tank = NULL;
	g_autoptr(LrgLiquidBubblesComponent) pot = NULL;
	const gfloat                         middle[3] = { 0.0f, 0.4f, 0.0f };
	const gfloat                         bottom[3] = { 0.0f, 0.05f, 0.0f };
	Image                                before;
	Image                                after;
	guint                                n;
	guint                                i;
	gint                                 x;
	gint                                 y;
	guint                                under = 0;
	guint                                over = 0;

	tank = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, "size-x", 0.8f, "size-y", 0.8f, "size-z", 0.4f, "cell", 0.05f,
	                     "fill", 0.45f, "max-particles", 20000, NULL);
	lrg_entity3d_set_position (lake, middle);
	lrg_entity3d_add_component (lake, LRG_COMPONENT (tank));
	lrg_world3d_add_entity (world, lake);
	lrg_world3d_ensure_physics (world);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	before = draw (world, renderer);

	pot = g_object_new (LRG_TYPE_LIQUID_BUBBLES_COMPONENT, "power", 6000.0f, "mass", 5.0f, "temperature", 373.1f, "radius", 0.15f, NULL);
	lrg_entity3d_set_position (fire, bottom);
	lrg_entity3d_add_component (fire, LRG_COMPONENT (pot));
	lrg_world3d_add_entity (world, fire);
	for (i = 0; i < 300; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	(void) lrg_liquid_bubbles_get (lrg_liquid_bubbles_component_get_bubbles (pot), &n);
	after = draw (world, renderer);
	if (g_getenv ("LRG_TEST_PICTURES") != NULL)
	{
		g_autofree gchar *path = g_build_filename (g_getenv ("LRG_TEST_PICTURES"), "bubbles.png", NULL);

		ExportImage (after, path);
	}
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
		{
			const Color a = GetImageColor (before, x, y);
			const Color b = GetImageColor (after, x, y);

			if (abs (a.r - b.r) + abs (a.g - b.g) + abs (a.b - b.b) < 24)
				continue;
			if (y < H / 3)
				over++;
			else
				under++;
		}
	/* 6 kW make 2.66 g a second, less the first bubbles on their way */
	g_test_message ("%u bubbles; %u pixels changed above, %u below; %.2f g of steam, true 13.3 less what rises", n / 4, over, under,
	                1000.0 * lrg_liquid_bubbles_component_get_steam (pot));
	g_assert_cmpuint (n, >, 40);
	g_assert_cmpuint (over, >, 40);
	g_assert_cmpuint (under, >, 40);
	g_assert_cmpfloat (lrg_liquid_bubbles_component_get_steam (pot), <=, 5.0 * 6000.0 / 2.257e6);
	g_assert_cmpfloat (lrg_liquid_bubbles_component_get_steam (pot), >, 0.6 * 5.0 * 6000.0 / 2.257e6);

	/* taken away it leaves nothing behind */
	lrg_component_set_enabled (LRG_COMPONENT (pot), FALSE);
	g_assert_null (lrg_liquid_bubbles_component_get_bubbles (pot));
	UnloadImage (after);
	after = draw (world, renderer);
	lrg_component_set_enabled (LRG_COMPONENT (pot), TRUE);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_nonnull (lrg_liquid_bubbles_component_get_bubbles (pot));
	UnloadImage (before);
	UnloadImage (after);
	lrg_liquid_renderer_release_gpu (lrg_liquid_particles_component_get_renderer (tank));
	lrg_world3d_renderer_release (renderer);
}

/* every test here draws: without a window of xrun.sh it skips */
static void
run_drawn (gconstpointer data)
{
	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	((GTestFunc) data) ();
}

int
main (int   argc,
      char *argv[])
{
	int status;

	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (W, H, "liquid look");
		if (!IsWindowReady ())
			g_clear_object (&window);
	}
	g_test_add_data_func ("/liquid/look/particles", (gconstpointer) test_particles, run_drawn);
	g_test_add_data_func ("/liquid/look/cling", (gconstpointer) test_cling, run_drawn);
	g_test_add_data_func ("/liquid/look/component", (gconstpointer) test_component, run_drawn);
	g_test_add_data_func ("/liquid/look/bubbles", (gconstpointer) test_bubbles, run_drawn);
	g_test_add_data_func ("/liquid/look/moving-mesh", (gconstpointer) test_moving_mesh, run_drawn);
	g_test_add_data_func ("/liquid/look/body", (gconstpointer) test_body, run_drawn);
	status = g_test_run ();
	g_clear_object (&window);
	return status;
}
