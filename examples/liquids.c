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
 *   liquids --pool --sound pool.wav       and what is heard
 *   liquids --glass --liquid honey        another liquid
 *   liquids --still glass.png             a traced photograph of the glass
 *   liquids --bench [--cpu]               what it costs
 *   liquids --flat --picture 3 flat.png   one moment
 *   liquids --flat                        in a window
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

static const gchar license_text[] =
	"liquids - liquids in levels\n"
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

/* All sound files have this one scale: a full sample is 2 Pa, 100 dB.  They
 * are heard from 10 m (the flat), 3.5 m (the pool) and 1.5 m (the glass), in
 * the open. */
#define RATE        (48000)
#define FULL_PASCAL (2.0f)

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
	const gchar        *wav;
	GArray             *heard;     /* pascal */
	gfloat              distance;  /* of the ear, m */
	GArray             *scratch;
} Stage;

/* A sixtieth of a second of what @sound gives, added at sample @at. */
static void
stage_hear (Stage          *stage,
            LrgLiquidSound *sound,
            guint           frame)
{
	const guint n = RATE / 60;
	guint       i;

	if (stage->heard == NULL)
	{
		stage->heard = g_array_new (FALSE, TRUE, sizeof (gfloat));
		stage->scratch = g_array_sized_new (FALSE, TRUE, sizeof (gfloat), n);
		g_array_set_size (stage->scratch, n);
	}
	if (stage->heard->len < (frame + 1) * n)
		g_array_set_size (stage->heard, (frame + 1) * n);
	lrg_liquid_sound_render (sound, FALSE, (gfloat *) (gpointer) stage->scratch->data, n);
	for (i = 0; i < n; i++)
		g_array_index (stage->heard, gfloat, frame * n + i) += g_array_index (stage->scratch, gfloat, i) / stage->distance;
}

static void
stage_write_sound (Stage *stage)
{
	g_autofree gint16 *pcm = NULL;
	Wave               wave;
	gfloat             peak = 0.0f;
	gdouble            sum = 0.0;
	guint              i;

	if (stage->heard == NULL)
		return;
	pcm = g_new (gint16, stage->heard->len);
	for (i = 0; i < stage->heard->len; i++)
	{
		const gfloat x = g_array_index (stage->heard, gfloat, i);

		peak = MAX (peak, fabsf (x));
		sum += x * x;
		pcm[i] = (gint16) CLAMP (x / FULL_PASCAL * 32767.0f, -32767.0f, 32767.0f);
	}
	g_print ("sound at %.1f m: peak %.3f Pa (%.1f dB), mean %.1f dB%s\n", (gdouble) stage->distance, (gdouble) peak, 20.0 * log10 (MAX (peak, 1e-9f) / 2e-5),
	         10.0 * log10 (MAX (sum / stage->heard->len, 1e-20) / 4e-10), peak > FULL_PASCAL ? ", clipped" : "");
	if (stage->wav != NULL)
	{
		wave.frameCount = stage->heard->len;
		wave.sampleRate = RATE;
		wave.sampleSize = 16;
		wave.channels = 1;
		wave.data = pcm;
		ExportWave (wave, stage->wav);
	}
	g_array_unref (stage->heard);
	g_array_unref (stage->scratch);
	stage->heard = stage->scratch = NULL;
}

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
	stage_write_sound (stage);
	if (stage->pipe != NULL)
		pclose (stage->pipe);
	lrg_world3d_renderer_release (stage->renderer);
	g_clear_object (&stage->renderer);
	g_clear_object (&stage->target);
	g_clear_object (&stage->window);
}

static void
on_splash (LrgBuoyancy     *buoyancy,
           LrgLiquidSplash *splash,
           LrgLiquidSound  *sound)
{
	(void) buoyancy;
	lrg_liquid_sound_add_splash (sound, splash, 0.0f);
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
	g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 11);
	const gfloat              middle[3] = { 0.0f, 0.5f, 3.5f };
	LrgLiquidComponent       *liquid;
	LrgDestructibleComponent *wall;
	gboolean                  joined = FALSE;
	gdouble                   spent = 0.0;
	gdouble                   worst = 0.0;
	guint                     frame;

	stage->distance = 10.0f;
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
		if (!joined && lrg_liquid_component_get_buoyancy (liquid) != NULL)
		{
			g_signal_connect (lrg_liquid_component_get_buoyancy (liquid), "splash", G_CALLBACK (on_splash), sound);
			joined = TRUE;
		}
		lrg_liquid_sound_listen_to_flow (sound, lrg_liquid_component_get_flow (liquid), middle, 30.0f, NULL);
		stage_hear (stage, sound, frame);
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
	g_autoptr(LrgPhysicsShape)               cup = lrg_physics_shape_new_cup (GLASS_RADIUS, GLASS_HEIGHT, GLASS_WALL);
	g_autoptr(LrgPhysicsShape)               table = lrg_physics_shape_new_box (0.45f, 0.02f, 0.25f);
	g_autoptr(LrgEntity3D)                   water = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                   glass = lrg_entity3d_new ();
	g_autoptr(LrgMeshData)                   mesh = new_glass_mesh ();
	g_autoptr(LrgMeshRendererComponent)      drawn = NULL;
	g_autoptr(LrgLiquidParticlesComponent)   component = NULL;
	g_autoptr(LrgMaterial)                   clear = lrg_material_new ();
	gfloat                                   m[16];
	g_autoptr(LrgLiquidSound)                sound = NULL;
	guint                                    collider;
	guint                                    jet;
	guint                                    frame;

	if (liquid == NULL)
	{
		g_printerr ("liquids: there is no liquid '%s'\n", what);
		return 2;
	}
	stage->distance = 1.5f;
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
	/* what is spilled runs on over the table, not against the end of the box */
	lrg_liquid_particles_set_open_sides (particles, LRG_AIR_SIDE_ALL & ~LRG_AIR_SIDE_Y_MIN);
	lrg_math3d_identity (m);
	m[13] = -0.02f;
	lrg_liquid_particles_add_collider (particles, table, m);
	sound = lrg_liquid_sound_new (liquid, RATE, 11);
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
		{
			/* how high it stands follows from how much is in it */
			const gdouble deep = lrg_liquid_particles_get_count (particles) *
			                     lrg_liquid_particles_get_particle_volume (particles) / (G_PI * GLASS_RADIUS * GLASS_RADIUS);
			const gdouble fall = mouth[1] - MIN (deep, GLASS_HEIGHT);
			const gdouble speed = sqrt (0.55 * 0.55 + 2.0 * 9.81 * fall);

			if (frame < 150 && deep > 0.004)
				lrg_liquid_sound_set_pour (sound, (gfloat) (G_PI * 0.0085 * 0.0085 * 0.55), (gfloat) speed,
				                           (gfloat) (0.017 * sqrt (0.55 / speed)), (gfloat) fall);
			else
				lrg_liquid_sound_set_pour (sound, 0.0f, 0.0f, 0.0f, 0.0f);
			lrg_liquid_sound_set_vessel (sound, GLASS_RADIUS, (gfloat) MAX (GLASS_HEIGHT - deep, 0.0));
			stage_hear (stage, sound, frame);
		}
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
	g_autoptr(GPtrArray)         found = NULL;
	LrgBuoyancy                 *buoyancy = NULL;
	g_autoptr(LrgEntity3D)       crate = NULL;
	g_autoptr(LrgEntity3D)       stone = NULL;
	g_autoptr(LrgLiquidSound)    sound = lrg_liquid_sound_new (NULL, RATE, 11);
	guint                        frame;

	stage->distance = 3.5f;
	if (!stage_open (stage, "liquids: a pool"))
		return 1;
	level = lrg_level_load_world3d (path, world, &error);
	if (level == NULL)
	{
		g_printerr ("liquids: %s\n", error->message);
		return 1;
	}
	lrg_world3d_ensure_physics (world);
	found = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_PARTICLES_COMPONENT);
	for (frame = 0; frame < 60 * 7; frame++)
	{
		if (frame == 30)
			crate = throw_in (world, crate_at, crate_speed, crate_half, 16.0f, crate_color);
		if (frame == 150)
			stone = throw_in (world, stone_at, stone_speed, stone_half, 8.0f, stone_color);
		lrg_world3d_step (world, 1.0f / 60.0f);
		if (buoyancy == NULL)
		{
			/* the particles carry the bodies themselves */
			buoyancy = lrg_liquid_particles_component_get_buoyancy (g_ptr_array_index (found, 0));
			if (buoyancy != NULL)
				g_signal_connect (buoyancy, "splash", G_CALLBACK (on_splash), sound);
		}
		stage_hear (stage, sound, frame);
		if (!stage_show (stage, world, frame / 60.0))
			break;
	}
	g_clear_object (&world);
	stage_close (stage);
	return 0;
}

/* ==========================================================================
 * A photograph
 * ========================================================================== */

/* The glass while it fills, traced: its liquid is a mesh of clear water. */
static int
run_still (const gchar *data,
           const gchar *what,
           const gchar *out)
{
	const gfloat                  min[3] = { -0.12f, -0.012f, -0.08f };
	const gfloat                  size[3] = { 0.14f, 0.26f, 0.16f };
	const gfloat                  mouth[3] = { -0.056f, 0.235f, 0.004f };
	const gfloat                  down[3] = { 0.0f, -0.55f, 0.0f };
	g_autofree gchar             *path = g_build_filename (data, "liquid", "kitchen.rlevel", NULL);
	g_autofree gchar             *dir = g_path_get_dirname (path);
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLiquid)          liquid = lrg_liquid_new_preset (what);
	g_autoptr(LrgLiquidParticles) particles = NULL;
	g_autoptr(LrgPhysicsShape)    cup = lrg_physics_shape_new_cup (GLASS_RADIUS, GLASS_HEIGHT, GLASS_WALL);
	g_autoptr(LrgPathTracer)      tracer = lrg_path_tracer_new ();
	g_autoptr(LrgCamera3D)        camera = lrg_camera3d_new ();
	g_autoptr(LrgMeshData)        glass = new_glass_mesh ();
	g_autoptr(LrgMeshData)        body = NULL;
	g_autoptr(LrgMaterial)        clear = lrg_material_new ();
	g_autoptr(LrgMaterial)        water = lrg_material_new ();
	g_autoptr(GrlImage)           image = NULL;
	gfloat                        m[16];
	guint                         i;

	level = lrg_level_load_world3d (path, world, &error);
	particles = level != NULL && liquid != NULL
	                ? lrg_liquid_particles_new (liquid, min, size, 0.003f, 200000, LRG_AIR_BACKEND_CPU, NULL, &error)
	                : NULL;
	if (particles == NULL)
	{
		g_printerr ("liquids: %s\n", error != NULL ? error->message : "no such liquid");
		return 1;
	}
	lrg_world3d_step (world, 1.0f / 60.0f);
	place_glass (0.0, m);
	lrg_liquid_particles_add_collider (particles, cup, m);
	lrg_liquid_particles_add_jet (particles, 0, mouth, down, 0.0085f);
	for (i = 0; i < 100; i++)
		lrg_liquid_particles_advance (particles, 1.0f / 60.0f);
	body = lrg_liquid_particles_create_mesh (particles, -1);
	lrg_material_set_base_color (clear, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_roughness (clear, 0.0f);
	lrg_material_set_transmission (clear, 1.0f);
	lrg_material_set_ior (clear, 1.5f);
	lrg_material_set_base_color (water, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_roughness (water, 0.0f);
	lrg_material_set_transmission (water, 1.0f);
	lrg_material_set_ior (water, liquid->refraction);
	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (tracer), 960, 720);
	g_object_set (lrg_path_tracer_get_settings (tracer), "samples", 256, NULL);
	lrg_path_tracer_set_base_dir (tracer, dir);
	lrg_path_tracer_add_world (tracer, world);
	lrg_path_tracer_add_instance (tracer, lrg_path_tracer_add_mesh (tracer, glass), G_OBJECT (clear), m, NULL);
	lrg_path_tracer_add_instance (tracer, lrg_path_tracer_add_mesh (tracer, body), G_OBJECT (water), NULL, NULL);
	lrg_camera3d_set_position_xyz (camera, -0.02f, 0.17f, 0.30f);
	lrg_camera3d_set_target_xyz (camera, -0.05f, 0.07f, 0.0f);
	lrg_camera3d_set_fovy (camera, 40.0f);
	lrg_path_tracer_set_camera (tracer, camera, NULL);
	if (!lrg_path_tracer_render (tracer, NULL, &error))
	{
		g_printerr ("liquids: %s\n", error->message);
		return 1;
	}
	image = lrg_path_tracer_to_image (tracer, LRG_TONEMAP_OPERATOR_ACES, 2.6f);
	if (!grl_image_export (image, out))
		return 1;
	g_print ("%u particles, a mesh of %u triangles\n", lrg_liquid_particles_get_count (particles),
	         lrg_mesh_data_get_n_triangles (body));
	return 0;
}

/* ==========================================================================
 * What it costs
 * ========================================================================== */

static guint
add_wall (LrgAirGrid *grid,
          gfloat      x0,
          gfloat      y0,
          gfloat      z0,
          gfloat      x1,
          gfloat      y1,
          gfloat      z1)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = x0 + half[0];
	m[13] = y0 + half[1];
	m[14] = z0 + half[2];
	return lrg_air_grid_add_box (grid, half, m, 1);
}

static void
bench_flow (void)
{
	/* a house of three storeys, 20 x 15 m, with rooms of 5 m, doors, and a
	 * stairwell; a burst main upstairs */
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 24.0f, 10.0f, 16.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	gdouble                   worst = 0.0;
	gint64                    start;
	guint                     storey;
	guint                     door = 0;
	guint                     cells;
	guint                     i;
	guint                     k;

	for (storey = 0; storey < 3; storey++)
	{
		const gfloat y = 3.0f * (gfloat) storey;

		if (storey > 0)
		{
			/* the floor, with a hole for the stairs at 10 to 12, 6 to 9 */
			add_wall (grid, 0.0f, y - 0.25f, 0.0f, 20.0f, y, 6.0f);
			add_wall (grid, 0.0f, y - 0.25f, 9.0f, 20.0f, y, 15.0f);
			add_wall (grid, 0.0f, y - 0.25f, 6.0f, 10.0f, y, 9.0f);
			add_wall (grid, 12.0f, y - 0.25f, 6.0f, 20.0f, y, 9.0f);
		}
		add_wall (grid, 0.0f, y, 0.0f, 0.25f, y + 2.75f, 15.0f);
		add_wall (grid, 0.0f, y, 0.0f, 20.0f, y + 2.75f, 0.25f);
		add_wall (grid, 0.0f, y, 14.75f, 20.0f, y + 2.75f, 15.0f);
		add_wall (grid, 19.75f, y, 0.0f, 20.0f, y + 2.75f, 7.0f);
		add_wall (grid, 19.75f, y, 8.0f, 20.0f, y + 2.75f, 15.0f);
		if (storey == 0)
			door = add_wall (grid, 19.75f, y, 7.0f, 20.0f, y + 2.0f, 8.0f);
		else
			add_wall (grid, 19.75f, y, 7.0f, 20.0f, y + 2.75f, 8.0f);
		for (i = 1; i < 4; i++)
			for (k = 0; k < 3; k++)
			{
				/* walls with doors of a metre */
				const gfloat x = 5.0f * (gfloat) i;
				const gfloat z = 5.0f * (gfloat) k;

				add_wall (grid, x, y, z, x + 0.125f, y + 2.75f, z + 2.0f);
				add_wall (grid, x, y, z + 3.0f, x + 0.125f, y + 2.75f, z + 5.0f);
			}
	}
	add_wall (grid, 0.0f, 8.75f, 0.0f, 20.0f, 9.0f, 15.0f);
	start = g_get_monotonic_time ();
	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	g_print ("house: grid %.0f ms, ", (g_get_monotonic_time () - start) / 1000.0);
	start = g_get_monotonic_time ();
	flow = lrg_liquid_flow_new (NULL, snapshot, 1, NULL, NULL);
	g_print ("floors %.0f ms\n", (g_get_monotonic_time () - start) / 1000.0);
	lrg_liquid_flow_add_source (flow, (const gfloat[3]) { 2.5f, 6.5f, 2.5f }, 0.5f, 0.3f, NULL);
	for (i = 0; i < 6; i++)
	{
		guint wet;

		start = g_get_monotonic_time ();
		worst = 0.0;
		if (i == 5)
		{
			g_autoptr(LrgAirSnapshot) open = NULL;

			lrg_air_grid_set_shape_enabled (grid, door, FALSE);
			lrg_air_grid_update (grid);
			open = lrg_air_grid_ref_snapshot (grid);
			start = g_get_monotonic_time ();
			lrg_liquid_flow_set_snapshot (flow, open);
			g_print ("  the front door breaks: %.2f ms to look again\n", (g_get_monotonic_time () - start) / 1000.0);
			start = g_get_monotonic_time ();
		}
		for (k = 0; k < 1200; k++)
		{
			gint64 one = g_get_monotonic_time ();

			lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
			worst = MAX (worst, (g_get_monotonic_time () - one) / 1000.0);
		}
		wet = lrg_liquid_flow_get_n_wet (flow, &cells);
		g_print ("  after %3u s: %5u of %u floor cells wet, %6.1f m3, %.3f ms a frame, %.2f at worst\n", (i + 1) * 20, wet, cells,
		         lrg_liquid_flow_get_volume (flow), (g_get_monotonic_time () - start) / 1000.0 / 1200.0, worst);
	}
}

/* A column of water that falls over in a box, @n particles. */
static int
bench_particles (LrgAirBackend backend,
                 guint         n,
                 guint         most_steps)
{
	g_autoptr(LrgGpuCompute)      compute = NULL;
	g_autoptr(LrgLiquidParticles) p = NULL;
	g_autoptr(GError)             error = NULL;
	const gfloat                  cell = 0.03f;
	const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
	/* a third of the box is full */
	const gfloat                  width = cbrtf ((gfloat) n / 8.0f * 3.0f / 2.0f) * cell;
	const gfloat                  size[3] = { 2.0f * width, width, width };
	const gfloat                  top[3] = { 0.667f * width, width, width };
	guint                         steps = 0;
	guint                         i;
	gint64                        start = 0;
	gdouble                       wall;

	if (backend == LRG_AIR_BACKEND_GPU)
	{
		compute = lrg_gpu_compute_new_windowless (&error);
		if (compute == NULL)
		{
			g_printerr ("liquids: %s\n", error->message);
			return 1;
		}
	}
	p = lrg_liquid_particles_new (NULL, min, size, cell, n + n / 4, backend, compute, &error);
	if (p == NULL)
	{
		g_printerr ("liquids: %s\n", error->message);
		return 1;
	}
	lrg_liquid_particles_set_quality (p, 24, most_steps);
	lrg_liquid_particles_add_box (p, 0, min, top, NULL);
	for (i = 0; i < 150; i++)
	{
		guint k;

		if (i == 30)
		{
			if (compute != NULL)
				lrg_gpu_compute_finish (compute);
			start = g_get_monotonic_time ();
		}
		k = lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		steps += i >= 30 ? k : 0;
	}
	/* the card is kept busy and waited for once, at the end */
	if (compute != NULL)
		lrg_gpu_compute_finish (compute);
	wall = (g_get_monotonic_time () - start) / 1000.0 / 120.0;
	g_print ("%7u particles of %.0f cm cells on %s: %.2f ms a frame, %.1f steps\n", lrg_liquid_particles_get_count (p), cell * 100.0,
	         compute != NULL ? lrg_gpu_compute_get_renderer (compute) : "the processor", wall, steps / 120.0);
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
	static gboolean    still = FALSE;
	static gboolean    costs = FALSE;
	static gboolean    slow = FALSE;
	static gboolean    license = FALSE;
	static gchar      *wav = NULL;
	static gdouble     moment = -1.0;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "flat", 0, 0, G_OPTION_ARG_NONE, &flat, "A flat floods through a broken wall", NULL },
		{ "glass", 0, 0, G_OPTION_ARG_NONE, &glass, "A glass is filled and knocked over", NULL },
		{ "pool", 0, 0, G_OPTION_ARG_NONE, &pool, "A crate and a stone fall into a pool", NULL },
		{ "still", 0, 0, G_OPTION_ARG_NONE, &still, "The glass as a traced photograph, to the file named last", NULL },
		{ "bench", 0, 0, G_OPTION_ARG_NONE, &costs, "Say what flowing liquid and particles cost", NULL },
		{ "cpu", 0, 0, G_OPTION_ARG_NONE, &slow, "Measure particles on the processor", NULL },
		{ "sound", 's', 0, G_OPTION_ARG_FILENAME, &wav, "Write what is heard some metres away to FILE; 2 Pa are full scale", "FILE" },
		{ "liquid", 'l', 0, G_OPTION_ARG_STRING, &liquid, "What is poured into the glass (water)", "NAME" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to FILE (needs ffmpeg)", "FILE" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture after SECONDS to the file named last", "SECONDS" },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Where the levels are (data)", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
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
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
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
	stage.wav = wav;
	if (costs)
	{
		const guint counts[] = { 25000, 50000, 100000, 200000 };
		guint       i;
		int         status = 0;

		if (slow)
			bench_flow ();
		for (i = 0; i < 2 * G_N_ELEMENTS (counts) && status == 0; i++)
			status = bench_particles (slow ? LRG_AIR_BACKEND_CPU : LRG_AIR_BACKEND_GPU, counts[i % G_N_ELEMENTS (counts)],
			                          i / G_N_ELEMENTS (counts) + 1);
		return status;
	}
	if (still)
		return run_still (data != NULL ? data : "data", liquid != NULL ? liquid : "water",
		                  rest != NULL && rest[0] != NULL ? rest[0] : "glass.png");
	if (glass)
		return run_glass (&stage, data != NULL ? data : "data", liquid != NULL ? liquid : "water");
	if (pool)
		return run_pool (&stage, data != NULL ? data : "data");
	return run_flat (&stage, data != NULL ? data : "data");
}
