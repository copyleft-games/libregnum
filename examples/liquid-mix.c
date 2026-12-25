/* liquid-mix.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquids that are what they are: oil on water in a jar that is shaken until
 * they part again, honey, water and oil side by side, cold honey and warm,
 * blood, dye and mud in a tank, lava that sets.
 *
 *   liquid-mix --jar                        in a window
 *   liquid-mix --pour --film pour.mp4       a film; also --honey, --tank, --lava
 *   liquid-mix --tank --picture 4 tank.png  one moment
 *   liquid-mix --honey --still honey.png    traced
 *   liquid-mix --bench                      what thick, several and warm ones cost
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

static const gchar license_text[] =
	"liquid-mix - liquids that are what they are\n"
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
#define WALL   (0.006f)

typedef struct
{
	GrlWindow          *window;
	LrgWorld3DRenderer *renderer;
	GrlRenderTexture   *target;
	FILE               *pipe;
	LrgWorld3D         *world;
	const gchar        *data;
	const gchar        *film;
	const gchar        *picture;
	const gchar        *still;
	gdouble             moment;
	guint               first;       /* frames of a film to leave out, */
	guint               last;        /* and where to stop */
	guint               frame;
	GPtrArray          *liquids;     /* LrgLiquidParticles */
	GPtrArray          *glasses;     /* LrgEntity3D */
} Stage;

static gboolean
stage_open (Stage       *stage,
            const gchar *title)
{
	g_autofree gchar *path = g_build_filename (stage->data, "liquid", "kitchen.rlevel", NULL);
	g_autoptr(GError) error = NULL;
	const gboolean    hidden = stage->film != NULL || stage->picture != NULL || stage->still != NULL;

	SetTraceLogLevel (LOG_WARNING);
	if (hidden)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (WIDTH, HEIGHT, title);
	if (!IsWindowReady ())
	{
		g_printerr ("liquid-mix: no window\n");
		return FALSE;
	}
	stage->renderer = lrg_world3d_renderer_new ();
	if (hidden)
		stage->target = grl_render_texture_new (WIDTH, HEIGHT);
	stage->world = lrg_world3d_new ();
	stage->liquids = g_ptr_array_new_with_free_func (g_object_unref);
	stage->glasses = g_ptr_array_new_with_free_func (g_object_unref);
	{
		g_autoptr(LrgLevel) level = lrg_level_load_world3d (path, stage->world, &error);

		if (level == NULL)
		{
			g_printerr ("liquid-mix: %s\n", error->message);
			return FALSE;
		}
	}
	/* the path tracer finds light enough */
	if (lrg_world3d_get_environment (stage->world) != NULL && stage->still == NULL)
		lrg_environment_set_exposure (lrg_world3d_get_environment (stage->world), 1.0f);
	{
		/* a light card behind, as liquids are photographed */
		g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		g_autoptr(LrgMaterial)              white = lrg_material_new ();
		g_autoptr(LrgEntity3D)              card = lrg_entity3d_new ();
		const gfloat                        at[3] = { 0.0f, 0.24f, -0.24f };

		g_object_set (drawn, "size-x", 0.9f, "size-y", 0.5f, "size-z", 0.004f, NULL);
		lrg_material_set_base_color (white, 0.9f, 0.9f, 0.88f, 1.0f);
		lrg_material_set_roughness (white, 0.95f);
		lrg_material_set_emission_color (white, 0.80f, 0.82f, 0.84f);
		lrg_material_set_emission_strength (white, stage->still != NULL ? 0.8f : 1.4f);
		lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (white));
		lrg_entity3d_add_component (card, LRG_COMPONENT (drawn));
		lrg_entity3d_set_position (card, at);
		lrg_world3d_add_entity (stage->world, card);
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

/* One frame of the world, drawn where it is wanted; FALSE ends the run. */
static gboolean
stage_step (Stage *stage)
{
	const gdouble time = ++stage->frame / 60.0;
	gboolean      on = TRUE;

	lrg_world3d_step (stage->world, 1.0f / 60.0f);
	if (stage->still != NULL)
		return time < stage->moment;
	if (stage->picture != NULL && time < stage->moment)
		return TRUE;
	if (stage->target == NULL && WindowShouldClose ())
		return FALSE;
	if (stage->film != NULL && stage->frame <= stage->first)
		return TRUE;
	BeginDrawing ();
	lrg_world3d_renderer_render (stage->renderer, stage->world, NULL, stage->target, stage->target != NULL ? WIDTH : 0,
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
			on = fwrite (shot.data, 4, WIDTH * HEIGHT, stage->pipe) == WIDTH * HEIGHT;
		if (stage->picture != NULL)
		{
			ExportImage (shot, stage->picture);
			on = FALSE;
		}
		UnloadImage (shot);
	}
	EndDrawing ();
	return on && (stage->last == 0 || stage->frame < stage->last);
}

static void
stage_close (Stage *stage)
{
	if (stage->pipe != NULL)
		pclose (stage->pipe);
	g_clear_pointer (&stage->liquids, g_ptr_array_unref);
	g_clear_pointer (&stage->glasses, g_ptr_array_unref);
	g_clear_object (&stage->world);
	lrg_world3d_renderer_release (stage->renderer);
	g_clear_object (&stage->renderer);
	g_clear_object (&stage->target);
	g_clear_object (&stage->window);
}

/* A box of liquid in the level. */
static LrgLiquidParticles *
stage_add_liquid (Stage       *stage,
                  const gchar *name,
                  const gfloat *min,
                  const gfloat *size,
                  gfloat        cell,
                  guint         max)
{
	g_autoptr(LrgLiquid)                   liquid = lrg_liquid_new_preset (name);
	g_autoptr(LrgLiquidParticlesComponent) component = NULL;
	g_autoptr(LrgEntity3D)                 entity = lrg_entity3d_new ();
	g_autoptr(GError)                      error = NULL;
	LrgLiquidParticles                    *p;

	p = lrg_liquid_particles_new (liquid, min, size, cell, max, LRG_AIR_BACKEND_AUTO, NULL, &error);
	if (p == NULL)
		g_error ("liquid-mix: %s", error->message);
	component = lrg_liquid_particles_component_new (p);
	lrg_liquid_renderer_set_foam (lrg_liquid_particles_component_get_renderer (component), 0.1f);
	lrg_liquid_renderer_set_smoothing (lrg_liquid_particles_component_get_renderer (component), 3.0f);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_world3d_add_entity (stage->world, entity);
	g_ptr_array_add (stage->liquids, p);
	return p;
}

/* A round glass that is seen; with a lid. */
static LrgEntity3D *
stage_add_glass (Stage  *stage,
                 gfloat  radius,
                 gfloat  height,
                 gfloat  x,
                 gfloat  z,
                 gboolean lid)
{
	g_autoptr(LrgMeshProfile)           outline = lrg_mesh_profile_new (TRUE);
	g_autoptr(LrgMeshData)              mesh = NULL;
	g_autoptr(LrgMeshRendererComponent) drawn = NULL;
	g_autoptr(LrgMaterial)              clear = lrg_material_new ();
	LrgEntity3D                        *glass = lrg_entity3d_new ();
	const gfloat                        at[3] = { x, WALL + 0.0005f, z };

	lrg_mesh_profile_add_point (outline, 0.0f, -WALL, FALSE);
	lrg_mesh_profile_add_point (outline, radius + 0.0015f, -WALL, FALSE);
	lrg_mesh_profile_add_point (outline, radius + 0.0015f, height, FALSE);
	lrg_mesh_profile_add_point (outline, radius, height, FALSE);
	lrg_mesh_profile_add_point (outline, radius, 0.0f, FALSE);
	lrg_mesh_profile_add_point (outline, 0.0f, 0.0f, FALSE);
	mesh = lrg_mesh_data_new_lathe (outline, 64, 0.0f, (gfloat) (2.0 * G_PI), FALSE, NULL);
	lrg_material_set_base_color (clear, 0.85f, 0.95f, 0.95f, 0.14f);
	lrg_material_set_blend_mode (clear, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_roughness (clear, 0.05f);
	drawn = lrg_mesh_renderer_component_new_mesh_data (mesh);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (clear));
	lrg_entity3d_add_component (glass, LRG_COMPONENT (drawn));
	if (lid)
	{
		g_autoptr(LrgMeshRendererComponent) cap = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CYLINDER);
		g_autoptr(LrgMaterial)              tin = lrg_material_new ();
		g_autoptr(LrgEntity3D)              top = lrg_entity3d_new ();
		const gfloat                        over[3] = { 0.0f, height + 0.004f, 0.0f };

		g_object_set (cap, "radius", radius + 0.003f, "height", 0.012f, NULL);
		lrg_material_set_base_color (tin, 0.75f, 0.76f, 0.78f, 1.0f);
		lrg_material_set_metallic (tin, 1.0f);
		lrg_material_set_roughness (tin, 0.35f);
		lrg_mesh_renderer_component_set_material (cap, G_OBJECT (tin));
		lrg_entity3d_add_component (top, LRG_COMPONENT (cap));
		lrg_entity3d_set_position (top, over);
		lrg_entity3d_add_child (glass, top);
	}
	lrg_entity3d_set_position (glass, at);
	lrg_world3d_add_entity (stage->world, glass);
	g_ptr_array_add (stage->glasses, glass);
	return glass;
}

static void
identity_at (gfloat *m,
             gfloat  x,
             gfloat  y,
             gfloat  z)
{
	lrg_math3d_identity (m);
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

/* Fills a round space from one height to another. */
static void
fill_round (LrgLiquidParticles *p,
            guint               liquid,
            gfloat              x,
            gfloat              z,
            gfloat              radius,
            gfloat              low,
            gfloat              high)
{
	const gfloat half = 0.5f * lrg_liquid_particles_get_cell_size (p);
	gint         n = (gint) (radius / half) + 1;
	gint         i;
	gint         k;

	for (k = -n; k < n; k++)
		for (i = -n; i < n; i++)
		{
			const gfloat min[3] = { x + (gfloat) i * half, low, z + (gfloat) k * half };
			const gfloat max[3] = { min[0] + half, high, min[2] + half };

			if (hypotf ((gfloat) i + 0.5f, (gfloat) k + 0.5f) * half < radius)
				lrg_liquid_particles_add_box (p, liquid, min, max, NULL);
		}
}

static void
stage_say (Stage *stage)
{
	guint i;

	for (i = 0; i < stage->liquids->len; i++)
	{
		LrgLiquidParticles *p = g_ptr_array_index (stage->liquids, i);
		LrgLiquidTotals     t;

		lrg_liquid_particles_get_totals (p, &t);
		g_print ("%u particles on the %s: %.1f, %.1f, %.1f ml; carried %.3g, %.3g, %.3g g; %.1f K\n", lrg_liquid_particles_get_count (p),
		         lrg_liquid_particles_get_backend (p) == LRG_AIR_BACKEND_GPU ? "graphics card" : "processor", t.volume[0] * 1e6, t.volume[1] * 1e6,
		         t.volume[2] * 1e6, t.matter[0] * 1e3, t.matter[1] * 1e3, t.matter[2] * 1e3, t.temperature);
	}
}

/* ==========================================================================
 * Oil and water in a jar
 * ========================================================================== */

static void
run_jar (Stage *stage)
{
	const gfloat               radius = 0.04f;
	const gfloat               height = 0.13f;
	const gfloat               min[3] = { -0.06f, -0.01f, -0.06f };
	const gfloat               size[3] = { 0.12f, 0.26f, 0.12f };
	const gfloat               mouth[3] = { 0.0f, 0.18f, 0.012f };
	const gfloat               down[3] = { 0.0f, -0.4f, 0.0f };
	const gfloat               from[3] = { 0.0f, 0.16f, 0.36f };
	const gfloat               to[3] = { 0.0f, 0.085f, 0.0f };
	LrgLiquidParticles        *p = stage_add_liquid (stage, "water", min, size, 0.0032f, 180000);
	LrgEntity3D               *glass = stage_add_glass (stage, radius, height, 0.0f, 0.0f, FALSE);
	g_autoptr(LrgLiquid)       oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgPhysicsShape) cup = lrg_physics_shape_new_cup (radius, height, WALL);
	g_autoptr(LrgPhysicsShape) lid = lrg_physics_shape_new_cylinder (radius + WALL, 0.006f);
	gfloat                     m[16];
	guint                      other;
	guint                      jar;
	guint                      top = G_MAXUINT;
	guint                      jet;

	stage_look (stage, from, to);
	other = lrg_liquid_particles_add_liquid (p, oil);
	identity_at (m, 0.0f, WALL + 0.0005f, 0.0f);
	jar = lrg_liquid_particles_add_collider (p, cup, m);
	fill_round (p, 0, 0.0f, 0.0f, radius, WALL, 0.055f);
	jet = lrg_liquid_particles_add_jet (p, other, mouth, down, 0.0065f);
	do
	{
		const gdouble t = stage->frame / 60.0;
		/* shaken from the fifth second to the ninth */
		const gdouble in = CLAMP ((t - 5.0) / 0.3, 0.0, 1.0) * CLAMP ((9.0 - t) / 0.3, 0.0, 1.0);
		const gdouble y = 0.03 * in * (1.0 - cos (2.0 * G_PI * 3.2 * (t - 5.0)));
		const gdouble x = 0.012 * in * sin (2.0 * G_PI * 2.3 * (t - 5.0));

		if (stage->frame == 170)
			lrg_liquid_particles_set_jet (p, jet, mouth, NULL);
		identity_at (m, (gfloat) x, WALL + 0.0005f + (gfloat) y, 0.0f);
		lrg_liquid_particles_move_collider (p, jar, m);
		lrg_entity3d_set_local_matrix (glass, m);
		m[13] += height + 0.004f;
		if (stage->frame == 270)
		{
			g_autoptr(LrgEntity3D)              cap = lrg_entity3d_new ();
			g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CYLINDER);
			g_autoptr(LrgMaterial)              tin = lrg_material_new ();
			const gfloat                        over[3] = { 0.0f, height + 0.004f, 0.0f };

			top = lrg_liquid_particles_add_collider (p, lid, m);
			g_object_set (drawn, "radius", radius + 0.003f, "height", 0.012f, NULL);
			lrg_material_set_base_color (tin, 0.75f, 0.76f, 0.78f, 1.0f);
			lrg_material_set_metallic (tin, 1.0f);
			lrg_material_set_roughness (tin, 0.35f);
			lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (tin));
			lrg_entity3d_add_component (cap, LRG_COMPONENT (drawn));
			lrg_entity3d_set_position (cap, over);
			lrg_entity3d_add_child (glass, cap);
		}
		if (top != G_MAXUINT)
			lrg_liquid_particles_move_collider (p, top, m);
	}
	while (stage_step (stage) && stage->frame < 60 * 18);
}

/* ==========================================================================
 * Honey, water and oil side by side
 * ========================================================================== */

static void
run_pour (Stage *stage)
{
	static const gchar *const names[3] = { "honey", "water", "oil" };
	const gfloat              from[3] = { 0.0f, 0.20f, 0.50f };
	const gfloat              to[3] = { 0.0f, 0.075f, 0.0f };
	guint                     jets[3];
	guint                     i;

	stage_look (stage, from, to);
	for (i = 0; i < 3; i++)
	{
		const gfloat               x = 0.10f * ((gfloat) i - 1.0f);
		const gfloat               min[3] = { x - 0.044f, -0.01f, -0.044f };
		const gfloat               size[3] = { 0.088f, 0.25f, 0.088f };
		const gfloat               mouth[3] = { x + 0.0003f, 0.21f, 0.0f };
		const gfloat               down[3] = { 0.0f, -0.35f, 0.0f };
		LrgLiquidParticles        *p = stage_add_liquid (stage, names[i], min, size, 0.0025f, 150000);
		g_autoptr(LrgPhysicsShape) cup = lrg_physics_shape_new_cup (0.034f, 0.095f, WALL);
		gfloat                     m[16];

		stage_add_glass (stage, 0.034f, 0.095f, x, 0.0f, FALSE);
		identity_at (m, x, WALL + 0.0005f, 0.0f);
		lrg_liquid_particles_add_collider (p, cup, m);
		jets[i] = lrg_liquid_particles_add_jet (p, 0, mouth, down, 0.0055f);
	}
	do
	{
		for (i = 0; i < 3 && stage->frame == 330; i++)
			lrg_liquid_particles_set_jet (g_ptr_array_index (stage->liquids, i), jets[i], NULL, NULL);
	}
	while (stage_step (stage) && stage->frame < 60 * 9);
}

/* ==========================================================================
 * Cold honey and warm
 * ========================================================================== */

static void
run_honey (Stage *stage)
{
	static const gfloat kelvin[2] = { 293.15f, 323.15f };
	const gfloat        from[3] = { 0.0f, 0.155f, 0.32f };
	const gfloat        to[3] = { 0.0f, 0.045f, 0.0f };
	guint               jets[2];
	guint               i;

	stage_look (stage, from, to);
	for (i = 0; i < 2; i++)
	{
		const gfloat        x = i == 0 ? -0.075f : 0.075f;
		const gfloat        min[3] = { x - 0.066f, 0.0f, -0.066f };
		const gfloat        size[3] = { 0.132f, 0.125f, 0.132f };
		const gfloat        mouth[3] = { x + 0.0003f, 0.112f, 0.0f };
		const gfloat        down[3] = { 0.0f, -0.06f, 0.0f };
		LrgLiquidParticles *p = stage_add_liquid (stage, "honey", min, size, 0.002f, 90000);

		lrg_liquid_particles_set_added (p, kelvin[i], NULL);
		/* the table is at 20 degrees, and so is the air */
		lrg_liquid_particles_set_surroundings (p, 293.15f, 8.0f, 293.15f, 100.0f);
		jets[i] = lrg_liquid_particles_add_jet (p, 0, mouth, down, 0.005f);
	}
	do
	{
		for (i = 0; i < 2 && stage->frame == 60 * 9; i++)
			lrg_liquid_particles_set_jet (g_ptr_array_index (stage->liquids, i), jets[i], NULL, NULL);
	}
	while (stage_step (stage) && stage->frame < 60 * 13);
}

/* ==========================================================================
 * A tank
 * ========================================================================== */

static void
run_tank (Stage *stage)
{
	const gfloat               min[3] = { -0.15f, 0.0f, -0.06f };
	const gfloat               size[3] = { 0.30f, 0.17f, 0.12f };
	const gfloat               deep[3] = { 0.15f, 0.13f, 0.06f };
	const gfloat               from[3] = { 0.0f, 0.12f, 0.42f };
	const gfloat               to[3] = { 0.0f, 0.065f, 0.0f };
	const gfloat               wound[3] = { -0.085f, 0.085f, 0.0f };
	const gfloat               drop[3] = { 0.01f, 0.122f, 0.0f };
	LrgLiquidParticles        *p = stage_add_liquid (stage, "water", min, size, 0.005f, 330000);
	g_autoptr(LrgLiquid)       blood = lrg_liquid_new_preset ("blood");
	g_autoptr(LrgLiquidMatter) dye = lrg_liquid_matter_new_preset ("ink");
	g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("sand");
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.012f);
	const gfloat               rich[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               out[3] = { 0.10f, 0.03f, 0.0f };
	gfloat                     m[16];
	guint                      other;
	guint                      jet;
	guint                      thing;
	guint                      i;

	stage_look (stage, from, to);
	other = lrg_liquid_particles_add_liquid (p, blood);
	lrg_liquid_particles_add_matter (p, dye);
	mud->diameter = 90e-6f;
	lrg_liquid_particles_add_matter (p, mud);
	lrg_liquid_particles_set_added (p, 293.15f, rich);
	lrg_liquid_particles_add_box (p, 0, min, deep, NULL);
	/* four panes */
	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		g_autoptr(LrgMaterial)              clear = lrg_material_new ();
		g_autoptr(LrgEntity3D)              pane = lrg_entity3d_new ();
		const gfloat                        at[3] = { i == 0 ? -0.1515f : i == 1 ? 0.1515f : 0.0f, 0.085f, i == 2 ? -0.0615f : i == 3 ? 0.0615f : 0.0f };

		lrg_material_set_base_color (clear, 0.85f, 0.95f, 0.95f, 0.10f);
		lrg_material_set_blend_mode (clear, LRG_MATERIAL_BLEND_ALPHA);
		lrg_material_set_roughness (clear, 0.05f);
		g_object_set (drawn, "size-x", i < 2 ? 0.003f : 0.306f, "size-y", 0.17f, "size-z", i < 2 ? 0.12f : 0.003f, NULL);
		lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (clear));
		lrg_entity3d_add_component (pane, LRG_COMPONENT (drawn));
		lrg_entity3d_set_position (pane, at);
		lrg_world3d_add_entity (stage->world, pane);
	}
	/* a cut: a millilitre a second */
	jet = lrg_liquid_particles_add_jet (p, other, wound, out, 0.0018f);
	/* something is drawn through the sand on the floor */
	identity_at (m, 0.055f, 0.013f, 0.0f);
	thing = lrg_liquid_particles_add_collider (p, ball, m);
	{
		g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_ICO_SPHERE);
		g_autoptr(LrgMaterial)              stone = lrg_material_new ();
		LrgEntity3D                        *entity = lrg_entity3d_new ();

		g_object_set (drawn, "radius", 0.012f, NULL);
		lrg_material_set_base_color (stone, 0.35f, 0.35f, 0.38f, 1.0f);
		lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (stone));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
		lrg_world3d_add_entity (stage->world, entity);
		g_ptr_array_add (stage->glasses, entity);
	}
	do
	{
		const gdouble t = stage->frame / 60.0;
		const gdouble way = 0.5 - 0.5 * cos (2.0 * G_PI * CLAMP (t - 2.0, 0.0, 6.0) / 3.0);

		if (stage->frame == 60 || stage->frame == 75)
			lrg_liquid_particles_give_matter (p, drop, 0.006f, 0, 2e-6);
		if (stage->frame == 100)
			for (i = 0; i < 6; i++)
			{
				const gfloat at[3] = { 0.045f + 0.017f * (gfloat) i, 0.012f, 0.0f };

				lrg_liquid_particles_give_matter (p, at, 0.02f, 1, 1.5e-3);
			}
		if (stage->frame == 60 * 6)
			lrg_liquid_particles_set_jet (p, jet, NULL, NULL);
		identity_at (m, (gfloat) (0.05 + 0.085 * way), 0.016f, 0.0f);
		lrg_liquid_particles_move_collider (p, thing, m);
		lrg_entity3d_set_local_matrix (g_ptr_array_index (stage->glasses, 0), m);
	}
	while (stage_step (stage) && stage->frame < 60 * 14);
}

/* ==========================================================================
 * Lava
 * ========================================================================== */

/* A tenth of its size it sets ten times as fast: a toe of lava on a table. */
static void
run_lava (Stage *stage)
{
	const gfloat        min[3] = { -0.18f, 0.0f, -0.11f };
	const gfloat        size[3] = { 0.36f, 0.14f, 0.22f };
	const gfloat        mouth[3] = { -0.10f, 0.12f, 0.0f };
	const gfloat        out[3] = { 0.05f, -0.10f, 0.0f };
	const gfloat        from[3] = { 0.02f, 0.20f, 0.42f };
	const gfloat        to[3] = { -0.01f, 0.03f, 0.0f };
	LrgLiquidParticles *p = stage_add_liquid (stage, "lava", min, size, 0.004f, 150000);
	guint               jet;

	stage_look (stage, from, to);
	lrg_liquid_particles_set_added (p, 1480.0f, NULL);
	lrg_liquid_particles_set_surroundings (p, 293.15f, 30.0f, 400.0f, 300.0f);
	jet = lrg_liquid_particles_add_jet (p, 0, mouth, out, 0.012f);
	do
	{
		if (stage->frame == 60 * 8)
			lrg_liquid_particles_set_jet (p, jet, NULL, NULL);
	}
	while (stage_step (stage) && stage->frame < 60 * 24);
}

/* ==========================================================================
 * Traced
 * ========================================================================== */

static int
trace (Stage *stage)
{
	g_autoptr(LrgPathTracer) tracer = lrg_path_tracer_new ();
	g_autofree gchar        *dir = g_build_filename (stage->data, "liquid", NULL);
	g_autoptr(GError)        error = NULL;
	g_autoptr(GrlImage)      image = NULL;

	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (tracer), 960, 540);
	g_object_set (lrg_path_tracer_get_settings (tracer), "samples", 64, NULL);
	lrg_path_tracer_set_base_dir (tracer, dir);
	/* the level's liquids come with it */
	lrg_path_tracer_add_world (tracer, stage->world);
	if (!lrg_path_tracer_render (tracer, NULL, &error))
	{
		g_printerr ("liquid-mix: %s\n", error->message);
		return 1;
	}
	image = lrg_path_tracer_to_image (tracer, LRG_TONEMAP_OPERATOR_ACES, 2.2f);
	return grl_image_export (image, stage->still) ? 0 : 1;
}

/* ==========================================================================
 * What it costs
 * ========================================================================== */

/* A column that falls over, as "liquids --bench" has it for water alone. */
static int
bench (LrgAirBackend backend)
{
	static const struct { const gchar *name; const gchar *a; const gchar *b; gfloat cell; gboolean warm; } rows[] = {
		{ "water", "water", NULL, 0.03f, FALSE }, { "oil on water", "water", "oil", 0.03f, FALSE }, { "petrol on mercury", "mercury", "petrol", 0.03f, FALSE },
		{ "warm water and salt", "water", NULL, 0.03f, TRUE }, { "alcohol in water", "water", "ethanol", 0.03f, FALSE },
		{ "honey, cells of 4 mm", "honey", NULL, 0.004f, FALSE }, { "honey that cools, 4 mm", "honey", NULL, 0.004f, TRUE },
		{ "tar, 4 mm", "tar", NULL, 0.004f, FALSE }, { "lava that sets, 4 mm", "lava", NULL, 0.004f, TRUE }
	};
	static const guint       counts[] = { 25000, 50000, 100000 };
	g_autoptr(LrgGpuCompute) compute = NULL;
	g_autoptr(GError)        error = NULL;
	guint                    i;
	guint                    c;

	if (backend == LRG_AIR_BACKEND_GPU)
	{
		compute = lrg_gpu_compute_new_windowless (&error);
		if (compute == NULL)
		{
			g_printerr ("liquid-mix: %s\n", error->message);
			return 1;
		}
		g_print ("%s\n", lrg_gpu_compute_get_renderer (compute));
	}
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_print ("%-26s", rows[i].name);
		for (c = 0; c < G_N_ELEMENTS (counts); c++)
		{
			g_autoptr(LrgLiquid)          a = lrg_liquid_new_preset (rows[i].a);
			g_autoptr(LrgLiquidParticles) p = NULL;
			const gfloat                  cell = rows[i].cell;
			const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
			const gfloat                  width = cbrtf ((gfloat) counts[c] / 8.0f * 3.0f / 2.0f) * cell;
			const gfloat                  size[3] = { 2.0f * width, width, width };
			const gfloat                  top[3] = { 0.667f * width, width, width };
			const gfloat                  half[3] = { 0.667f * width, 0.5f * width, width };
			const gfloat                  middle[3] = { 0.0f, 0.5f * width, 0.0f };
			guint                         steps = 0;
			gint64                        start = 0;
			guint                         k;

			p = lrg_liquid_particles_new (a, min, size, cell, counts[c] + counts[c] / 4, backend, compute, &error);
			g_assert_no_error (error);
			lrg_liquid_particles_set_quality (p, 24, 1);
			if (rows[i].warm)
			{
				g_autoptr(LrgLiquidMatter) salt = lrg_liquid_matter_new_preset ("salt");

				lrg_liquid_particles_add_matter (p, salt);
				lrg_liquid_particles_set_surroundings (p, 293.15f, 10.0f, 293.15f, 100.0f);
			}
			if (rows[i].b != NULL)
			{
				g_autoptr(LrgLiquid) b = lrg_liquid_new_preset (rows[i].b);

				lrg_liquid_particles_add_liquid (p, b);
				lrg_liquid_particles_add_box (p, 0, min, half, NULL);
				lrg_liquid_particles_add_box (p, 1, middle, top, NULL);
			}
			else
				lrg_liquid_particles_add_box (p, 0, min, top, NULL);
			for (k = 0; k < 150; k++)
			{
				guint n;

				if (k == 30)
				{
					if (compute != NULL)
						lrg_gpu_compute_finish (compute);
					start = g_get_monotonic_time ();
				}
				n = lrg_liquid_particles_advance (p, 1.0f / 60.0f);
				steps += k >= 30 ? n : 0;
			}
			if (compute != NULL)
				lrg_gpu_compute_finish (compute);
			g_print ("  %6u: %6.2f ms", lrg_liquid_particles_get_count (p), (g_get_monotonic_time () - start) / 1000.0 / MAX (steps, 1u));
		}
		g_print ("  a step\n");
	}
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *data = NULL;
	static gchar      *still = NULL;
	static gboolean    which[5];
	static gboolean    costs = FALSE;
	static gboolean    slow = FALSE;
	static gboolean    license = FALSE;
	static gdouble     moment = -1.0;
	static gdouble     first = 0.0;
	static gdouble     last = 0.0;
	static gchar     **rest = NULL;
	void               (*const scenes[5]) (Stage *stage) = { run_jar, run_pour, run_honey, run_tank, run_lava };
	const GOptionEntry entries[] = {
		{ "jar", 0, 0, G_OPTION_ARG_NONE, &which[0], "Oil is poured on water, shaken, and parts again", NULL },
		{ "pour", 0, 0, G_OPTION_ARG_NONE, &which[1], "Honey, water and oil side by side", NULL },
		{ "honey", 0, 0, G_OPTION_ARG_NONE, &which[2], "Honey of 20 degrees and of 50", NULL },
		{ "tank", 0, 0, G_OPTION_ARG_NONE, &which[3], "Blood, ink and sand in water", NULL },
		{ "lava", 0, 0, G_OPTION_ARG_NONE, &which[4], "Lava that sets", NULL },
		{ "bench", 0, 0, G_OPTION_ARG_NONE, &costs, "Say what they cost", NULL },
		{ "cpu", 0, 0, G_OPTION_ARG_NONE, &slow, "Measure on the processor", NULL },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to FILE (needs ffmpeg)", "FILE" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &first, "Begin the film after SECONDS", "SECONDS" },
		{ "until", 0, 0, G_OPTION_ARG_DOUBLE, &last, "End it after SECONDS", "SECONDS" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture after SECONDS to the file named last", "SECONDS" },
		{ "still", 0, 0, G_OPTION_ARG_FILENAME, &still, "With --picture: a traced one, to FILE", "FILE" },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Where the levels are (data)", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &rest, NULL, "[PICTURE]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- liquids that are what they are");
	g_autoptr(GError)         error = NULL;
	Stage                     stage;
	guint                     i;
	int                       status = 0;

	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("liquid-mix: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	memset (&stage, 0, sizeof stage);
	stage.film = film;
	stage.still = still;
	stage.data = data != NULL ? data : "data";
	stage.first = (guint) (MAX (first, 0.0) * 60.0);
	stage.last = (guint) (MAX (last, 0.0) * 60.0);
	stage.moment = moment >= 0.0 ? moment : 4.0;
	if (moment >= 0.0 && still == NULL)
	{
		if (rest == NULL || rest[0] == NULL)
		{
			g_printerr ("liquid-mix: --picture needs a file\n");
			return 2;
		}
		stage.picture = rest[0];
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("liquid-mix: %s\n", error->message);
		return 1;
	}
	if (costs)
		return bench (slow ? LRG_AIR_BACKEND_CPU : LRG_AIR_BACKEND_GPU);
	for (i = 0; i < 4 && !which[i]; i++)
		;
	if (!which[i])
		i = 0;
	if (!stage_open (&stage, "liquid-mix"))
		return 1;
	scenes[i] (&stage);
	stage_say (&stage);
	if (still != NULL)
		status = trace (&stage);
	stage_close (&stage);
	return status;
}
