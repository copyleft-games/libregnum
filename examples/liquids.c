/* liquids.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquids in levels: a flat that floods through a broken wall while the
 * furniture floats away, a glass that is filled and knocked over, a crate and
 * a stone thrown into a pool.
 *
 *   liquids --flat --film flat.mp4        a film of it; also --glass, --pool
 *   liquids --glass --liquid honey        another liquid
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

/* ==========================================================================
 * The glass
 * ========================================================================== */

#define GLASS_RADIUS (0.034f)
#define GLASS_HEIGHT (0.105f)
#define GLASS_WALL   (0.006f)

static LrgMeshData *
new_glass_mesh (void)
{
	g_autoptr(LrgMeshProfile) outline = lrg_mesh_profile_new (TRUE);
	const gfloat              r = GLASS_RADIUS;
	const gfloat              h = GLASS_HEIGHT;

	/* thinner to look at than to the liquid, which needs a cell of wall */
	lrg_mesh_profile_add_point (outline, 0.0f, -0.006f, FALSE);
	lrg_mesh_profile_add_point (outline, r + 0.0015f, -0.006f, FALSE);
	lrg_mesh_profile_add_point (outline, r + 0.0015f, h, FALSE);
	lrg_mesh_profile_add_point (outline, r, h, FALSE);
	lrg_mesh_profile_add_point (outline, r, 0.0f, FALSE);
	lrg_mesh_profile_add_point (outline, 0.0f, 0.0f, FALSE);
	return lrg_mesh_data_new_lathe (outline, 64, 0.0f, (gfloat) (2.0 * G_PI), FALSE, NULL);
}

/* Where the glass stands, or how far it has fallen: it tips over the edge of
 * its foot and comes to lie. */
static void
place_glass (gdouble time,
             gfloat *matrix)
{
	const gfloat  one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat  axis[3] = { 0.0f, 0.0f, 1.0f };
	const gdouble t = CLAMP ((time - 4.0) / 0.42, 0.0, 1.0);
	const gdouble a = -0.5 * G_PI * t * t;
	const gfloat  r = GLASS_RADIUS + GLASS_WALL;
	gfloat        q[4];
	gfloat        p[3];

	lrg_math3d_quat_from_axis_angle (axis, (gfloat) a, q);
	/* about the point at + r on the table */
	p[0] = (gfloat) (r - r * cos (a) - GLASS_WALL * sin (a)) - 0.06f;
	p[1] = (gfloat) (-r * sin (a) + GLASS_WALL * cos (a)) + 0.0005f;
	p[2] = 0.0f;
	lrg_math3d_compose_quat (p, q, one, matrix);
}

static int
run_glass (Stage       *stage,
           const gchar *data,
           const gchar *what)
{
	const gfloat                             min[3] = { -0.20f, -0.044f, -0.17f };
	const gfloat                             size[3] = { 0.52f, 0.30f, 0.34f };
	const gfloat                             mouth[3] = { -0.056f, 0.235f, 0.004f };
	const gfloat                             down[3] = { 0.0f, -0.55f, 0.0f };
	g_autofree gchar                        *path = g_build_filename (data, "liquid", "kitchen.rlevel", NULL);
	g_autoptr(LrgWorld3D)                    world = lrg_world3d_new ();
	g_autoptr(LrgLevel)                      level = NULL;
	g_autoptr(GError)                        error = NULL;
	g_autoptr(LrgLiquid)                     liquid = lrg_liquid_new_preset (what);
	g_autoptr(LrgLiquidParticles)            particles = NULL;
	g_autoptr(LrgPhysicsShape)               cup = lrg_liquid_cup_shape_new (GLASS_RADIUS, GLASS_HEIGHT, GLASS_WALL);
	g_autoptr(LrgPhysicsShape)               table = lrg_physics_shape_new_box (0.45f, 0.02f, 0.25f);
	g_autoptr(LrgEntity3D)                   water = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                   glass = lrg_entity3d_new ();
	g_autoptr(LrgMeshData)                   mesh = new_glass_mesh ();
	g_autoptr(LrgMeshRendererComponent)      drawn = NULL;
	g_autoptr(LrgLiquidParticlesComponent)   component = NULL;
	g_autoptr(LrgMaterial)                   clear = lrg_material_new ();
	gfloat                                   m[16];
	guint                                    collider;
	guint                                    jet;
	guint                                    frame;

	if (liquid == NULL)
	{
		g_printerr ("liquids: there is no liquid '%s'\n", what);
		return 2;
	}
	if (!stage_open (stage, "liquids: a glass"))
		return 1;
	level = lrg_level_load_world3d (path, world, &error);
	particles = level != NULL ? lrg_liquid_particles_new (liquid, min, size, 0.004f, 200000, LRG_AIR_BACKEND_AUTO, NULL, &error)
	                          : NULL;
	if (particles == NULL)
	{
		g_printerr ("liquids: %s\n", error->message);
		return 1;
	}
	lrg_math3d_identity (m);
	m[13] = -0.02f;
	lrg_liquid_particles_add_collider (particles, table, m);
	place_glass (0.0, m);
	collider = lrg_liquid_particles_add_collider (particles, cup, m);
	jet = lrg_liquid_particles_add_jet (particles, 0, mouth, down, 0.0085f);
	component = lrg_liquid_particles_component_new (particles);
	lrg_liquid_renderer_set_foam (lrg_liquid_particles_component_get_renderer (component), 0.15f);
	lrg_entity3d_add_component (water, LRG_COMPONENT (component));
	lrg_world3d_add_entity (world, water);

	lrg_material_set_base_color (clear, 0.85f, 0.95f, 0.95f, 0.14f);
	lrg_material_set_blend_mode (clear, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_roughness (clear, 0.05f);
	drawn = lrg_mesh_renderer_component_new_mesh_data (mesh);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (clear));
	lrg_entity3d_add_component (glass, LRG_COMPONENT (drawn));
	lrg_world3d_add_entity (world, glass);

	for (frame = 0; frame < 60 * 8; frame++)
	{
		const gdouble time = (frame + 1) / 60.0;

		/* 0.125 l/s for two and a half seconds */
		if (frame == 150)
			lrg_liquid_particles_set_jet (particles, jet, mouth, NULL);
		place_glass (time, m);
		lrg_liquid_particles_move_collider (particles, collider, m);
		lrg_entity3d_set_local_matrix (glass, m);
		lrg_world3d_step (world, 1.0f / 60.0f);
		if (!stage_show (stage, world, time))
			break;
	}
	g_print ("%u particles, %.0f ml, on the %s\n", lrg_liquid_particles_get_count (particles),
	         1e6 * lrg_liquid_particles_get_count (particles) * lrg_liquid_particles_get_particle_volume (particles),
	         lrg_liquid_particles_get_backend (particles) == LRG_AIR_BACKEND_GPU ? "graphics card" : "processor");
	g_clear_object (&world);
	stage_close (stage);
	return 0;
}

/* ==========================================================================
 * The pool
 * ========================================================================== */

static LrgEntity3D *
throw_in (LrgWorld3D   *world,
          const gfloat *at,
          const gfloat *velocity,
          const gfloat *half,
          gfloat        mass,
          const gfloat *color)
{
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D)   shape = NULL;
	g_autoptr(LrgMeshRendererComponent) drawn = NULL;
	g_autoptr(LrgMaterial)              material = lrg_material_new ();
	LrgEntity3D                        *entity = lrg_entity3d_new ();

	if (half[1] > 0.0f)
	{
		shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", half[0],
		                      "half-extent-y", half[1], "half-extent-z", half[2], NULL);
		drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		g_object_set (drawn, "size-x", 2.0f * half[0], "size-y", 2.0f * half[1], "size-z", 2.0f * half[2], NULL);
	}
	else
	{
		shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_SPHERE, "radius", half[0], NULL);
		drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_ICO_SPHERE);
		g_object_set (drawn, "radius", half[0], NULL);
	}
	lrg_material_set_base_color (material, color[0], color[1], color[2], 1.0f);
	lrg_material_set_roughness (material, 0.8f);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (material));
	lrg_rigid_body_component_set_mass (body, mass);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (shape));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	/* bodies are made at the next fixed step, the speed with them */
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_rigid_body_component_set_linear_velocity (body, velocity);
	return entity;
}

static int
run_pool (Stage       *stage,
          const gchar *data)
{
	const gfloat                 low[3] = { -1.5f, 0.0f, -1.0f };
	const gfloat                 high[3] = { 1.5f, 0.6f, 1.0f };
	const gfloat                 crate_at[3] = { -0.55f, 1.9f, -0.1f };
	const gfloat                 crate_speed[3] = { 0.5f, -1.0f, 0.0f };
	const gfloat                 crate_half[3] = { 0.18f, 0.18f, 0.18f };
	const gfloat                 crate_color[3] = { 0.55f, 0.36f, 0.18f };
	const gfloat                 stone_at[3] = { 0.75f, 2.0f, 0.15f };
	const gfloat                 stone_speed[3] = { -0.4f, -2.5f, 0.0f };
	const gfloat                 stone_half[3] = { 0.09f, 0.0f, 0.0f };
	const gfloat                 stone_color[3] = { 0.28f, 0.28f, 0.30f };
	g_autofree gchar            *path = g_build_filename (data, "liquid", "pool.rlevel", NULL);
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	g_autoptr(LrgLevel)          level = NULL;
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgLiquidBasin)    basin = lrg_liquid_basin_new (NULL, low, high);
	g_autoptr(LrgBuoyancy)       buoyancy = NULL;
	g_autoptr(LrgEntity3D)       crate = NULL;
	g_autoptr(LrgEntity3D)       stone = NULL;
	guint                        frame;

	if (!stage_open (stage, "liquids: a pool"))
		return 1;
	level = lrg_level_load_world3d (path, world, &error);
	if (level == NULL)
	{
		g_printerr ("liquids: %s\n", error->message);
		return 1;
	}
	buoyancy = lrg_buoyancy_new (lrg_world3d_ensure_physics (world));
	lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (basin));
	for (frame = 0; frame < 60 * 7; frame++)
	{
		if (frame == 30)
			crate = throw_in (world, crate_at, crate_speed, crate_half, 16.0f, crate_color);
		if (frame == 150)
			stone = throw_in (world, stone_at, stone_speed, stone_half, 8.0f, stone_color);
		lrg_world3d_step (world, 1.0f / 60.0f);
		if (!stage_show (stage, world, frame / 60.0))
			break;
	}
	g_clear_object (&world);
	stage_close (stage);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *data = NULL;
	static gchar      *liquid = NULL;
	static gboolean    flat = FALSE;
	static gboolean    glass = FALSE;
	static gboolean    pool = FALSE;
	static gdouble     moment = -1.0;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "flat", 0, 0, G_OPTION_ARG_NONE, &flat, "A flat floods through a broken wall", NULL },
		{ "glass", 0, 0, G_OPTION_ARG_NONE, &glass, "A glass is filled and knocked over", NULL },
		{ "pool", 0, 0, G_OPTION_ARG_NONE, &pool, "A crate and a stone fall into a pool", NULL },
		{ "liquid", 'l', 0, G_OPTION_ARG_STRING, &liquid, "What is poured into the glass (water)", "NAME" },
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
	if (glass)
		return run_glass (&stage, data != NULL ? data : "data", liquid != NULL ? liquid : "water");
	if (pool)
		return run_pool (&stage, data != NULL ? data : "data");
	return run_flat (&stage, data != NULL ? data : "data");
}
