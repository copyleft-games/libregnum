/* test-lamps.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lamps: the beam of a headlight on the CPU and on a wall, the lamp component
 * that rules lights and glowing materials together and comes on in the dark,
 * streaks of bright lights in LrgBloom, and levels laid over other levels.
 *
 * Drawing needs the isolated X display (build-aux/xrun.sh).
 * LRG_TEST_SHOTS=DIR saves the pictures.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define W (240)
#define H (136)

/* flat light and no curve, so that a pixel tells what the light did */
#define PLAIN "auto_exposure: false, exposure_compensation: 0, bloom: 0, tone_map: none, sharpen: 0"

static gboolean gpu_ready = FALSE;

#define NEED_GPU() \
	do { \
		if (!gpu_ready) \
		{ \
			g_test_skip ("needs the isolated X display (build-aux/xrun.sh)"); \
			return; \
		} \
	} while (0)

static LrgMaterial *
matt (gfloat r,
      gfloat g,
      gfloat b)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, r, g, b, 1.0f);
	lrg_material_set_metallic (m, 0.0f);
	lrg_material_set_roughness (m, 0.95f);
	return m;
}

static LrgEntity3D *
add (LrgWorld3D       *world,
     LrgPrimitiveType  shape,
     const gfloat     *at,
     const gfloat     *size,
     LrgMaterial      *material)
{
	LrgEntity3D              *entity = lrg_entity3d_new ();
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (shape);

	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_scale_xyz (entity, size[0], size[1], size[2]);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (mesh);
	g_object_unref (entity);
	return entity;
}

static LrgWorld3DRenderer *
renderer_with (const gchar *text)
{
	LrgWorld3DRenderer *r = lrg_world3d_renderer_new ();

	lrg_world3d_renderer_set_fallback_sun (r, FALSE);
	if (text != NULL)
	{
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgRenderQuality) quality = lrg_render_quality_new_from_data (text, -1, &error);

		g_assert_no_error (error);
		lrg_world3d_renderer_set_quality (r, quality);
	}
	return r;
}

/* The picture from the front, in linear light, rows from the top. */
static gfloat *
shoot (LrgWorld3DRenderer *r,
       LrgWorld3D         *world,
       guint               frames,
       const gchar        *name)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (W, H);
	g_autoptr(GrlTexture)       texture = NULL;
	g_autoptr(GrlImage)         image = NULL;
	const gchar                *dir = g_getenv ("LRG_TEST_SHOTS");
	const guint8               *data;
	LrgWorld3DView              view;
	gfloat                     *out = g_new (gfloat, W * H * 3);
	gsize                       size = 0;
	guint                       i;
	gint                        x, y, k;

	lrg_world3d_view_init (&view, W, H);
	view.position[0] = 0.0f;
	view.position[1] = 0.0f;
	view.position[2] = 6.0f;
	view.target[0] = view.target[1] = view.target[2] = 0.0f;
	view.fovy = 45.0f;
	view.near_plane = 0.1f;
	view.far_plane = 100.0f;
	for (i = 0; i < frames; i++)
	{
		BeginDrawing ();
		grl_render_texture_begin (target);
		g_assert_true (lrg_world3d_renderer_render_view (r, world, &view));
		grl_render_texture_end (target);
		EndDrawing ();
	}
	texture = grl_render_texture_get_texture (target);
	image = grl_texture_to_image (texture);
	if (dir != NULL && name != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/lamp-%s.png", dir, name);

		grl_image_export (image, path);
	}
	data = grl_image_get_pixels (image, &size);
	g_assert_cmpuint (size, ==, W * H * 4);
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
			for (k = 0; k < 3; k++)
				out[(y * W + x) * 3 + k] = powf ((gfloat) data[((H - 1 - y) * W + x) * 4 + k] / 255.0f, 2.2f);
	return out;
}

/* The mean of a square of 8 pixels round (@x, @y) in one channel. */
static gfloat
at (const gfloat *picture,
    gint          x,
    gint          y,
    gint          k)
{
	gfloat sum = 0.0f;
	gint   i, j;

	for (j = y - 4; j < y + 4; j++)
		for (i = x - 4; i < x + 4; i++)
			sum += picture[(j * W + i) * 3 + k];
	return sum / 64.0f;
}

/* A lamp at the camera's place that shines on a wall 9 m away. */
static LrgWorld3D *
lamp_and_wall (LrgLightBeam beam)
{
	LrgWorld3D                   *world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = matt (0.8f, 0.8f, 0.8f);
	g_autoptr(LrgEntity3D)        lamp = lrg_entity3d_new_with_name ("Lamp");
	g_autoptr(LrgLightComponent)  light = lrg_light_component_new_with_kind (LRG_LIGHT3D_SPOT);
	const gfloat                  at_wall[3] = { 0.0f, 0.0f, -3.0f }, size[3] = { 20.0f, 20.0f, 0.2f };

	add (world, LRG_PRIMITIVE_CUBE, at_wall, size, white);
	g_object_set (light, "beam", beam, "intensity", 1.6f, "range", 40.0f, "outer-angle", 50.0f, "inner-angle", 20.0f, NULL);
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (light));
	lrg_entity3d_set_position_xyz (lamp, 0.0f, 0.0f, 6.0f);
	lrg_world3d_add_entity (world, lamp);
	return world;
}

/* The light set samples what the shader draws, up and down, left and right. */
static void
test_beam (void)
{
	const GrlVector3             ahead = { 0.0f, 0.0f, -1.0f };
	const GrlColor               white = { 255, 255, 255, 255 };
	g_autoptr(LrgLightSet)       set = lrg_light_set_new ();
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3D)        world = NULL;
	g_autofree gfloat           *p = NULL;
	gfloat                       up[3], down[3], left[3], right[3], full[3];
	GrlVector3                   q = { 0.0f, 0.0f, -10.0f };
	guint                        id;

	id = lrg_light_set_add_spot_light (set, 0.0, 0.0, 0.0, &ahead, &white, 40.0f, 20.0f, 50.0f);
	g_assert_cmpint (lrg_light_set_get_light_beam (set, id), ==, LRG_LIGHT_BEAM_ROUND);
	lrg_light_set_set_light_beam (set, id, LRG_LIGHT_BEAM_DIPPED);
	g_assert_cmpint (lrg_light_set_get_light_beam (set, id), ==, LRG_LIGHT_BEAM_DIPPED);
	lrg_light_set_select (set, 0.0, 0.0, 0.0);
	q.y = 0.5f;
	q.x = -1.0f;
	lrg_light_set_sample (set, &q, NULL, up);
	q.y = -0.5f;
	lrg_light_set_sample (set, &q, NULL, down);
	/* the edge climbs on the right */
	q.y = 0.3f;
	q.x = -2.5f;
	lrg_light_set_sample (set, &q, NULL, left);
	q.x = 2.5f;
	lrg_light_set_sample (set, &q, NULL, right);
	lrg_light_set_set_light_beam (set, id, LRG_LIGHT_BEAM_FULL);
	q.x = -1.0f;
	q.y = 0.5f;
	lrg_light_set_select (set, 0.0, 0.0, 0.0);
	lrg_light_set_sample (set, &q, NULL, full);
	g_test_message ("above %.3f, below %.3f, left %.3f, right %.3f, high beam above %.3f", (gdouble) up[1], (gdouble) down[1],
	                (gdouble) left[1], (gdouble) right[1], (gdouble) full[1]);
	g_assert_cmpfloat (up[1], <, 64.0f / 255.0f + (down[1] - 64.0f / 255.0f) * 0.3f);
	g_assert_cmpfloat (right[1] - 64.0f / 255.0f, >, (left[1] - 64.0f / 255.0f) * 3.0f);
	g_assert_cmpfloat (full[1] - 64.0f / 255.0f, >, (up[1] - 64.0f / 255.0f) * 3.0f);

	NEED_GPU ();
	world = lamp_and_wall (LRG_LIGHT_BEAM_DIPPED);
	r = renderer_with ("{level: low, fxaa: false, shadows: false, " PLAIN "}");
	p = shoot (r, world, 2, "dipped");
	/* 16.4 pixels a tenth of the distance; half a metre is 9 pixels */
	g_test_message ("wall: above %.3f, below %.3f", (gdouble) at (p, W / 2, H / 2 - 12, 1), (gdouble) at (p, W / 2, H / 2 + 12, 1));
	g_assert_cmpfloat (at (p, W / 2, H / 2 - 12, 1), <, at (p, W / 2, H / 2 + 12, 1) * 0.3f);
	g_assert_cmpfloat (at (p, W / 2 + 40, H / 2 - 6, 1), >, at (p, W / 2 - 40, H / 2 - 6, 1) * 1.5f);
	/* a lamp right at the eye once left holes: rounding took a power of less
	 * than nothing */
	{
		guint i, holes = 0;

		for (i = 0; i < W * H; i++)
			if (p[i * 3 + 1] < 0.001f)
				holes++;
		g_assert_cmpuint (holes, ==, 0);
	}
}

static void
sky (LrgWorld3D *world,
     gfloat      grey)
{
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	const gfloat              c[3] = { grey, grey, grey };

	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_GRADIENT);
	lrg_environment_set_gradient (env, c, c, c);
	lrg_environment_compute_sh (env, 8, NULL);
	lrg_world3d_set_environment (world, env);
}

/* One switch for a bulb and its light; others that share the material stay
 * dark; it fades; it comes on when the sky gets dark. */
static void
test_component (void)
{
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)       bulb = matt (1.0f, 1.0f, 1.0f);
	g_autoptr(LrgEntity3D)       lamp = lrg_entity3d_new_with_name ("Lamp");
	g_autoptr(LrgEntity3D)       below = lrg_entity3d_new_with_name ("Light");
	g_autoptr(LrgLightComponent) light = lrg_light_component_new ();
	g_autoptr(LrgLampComponent)  c = lrg_lamp_component_new ();
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgMaterial                 *own;
	gfloat                       color[3];

	lrg_material_set_emission_color (bulb, 1.0f, 1.0f, 1.0f);
	lrg_material_set_emission_strength (bulb, 4.0f);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (bulb));
	lrg_light_component_set_intensity (light, 2.0f);
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (mesh));
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (c));
	lrg_entity3d_add_component (below, LRG_COMPONENT (light));
	lrg_entity3d_add_child (lamp, below);
	lrg_world3d_add_entity (world, lamp);
	g_object_set (c, "color-g", 0.5f, "brightness", 1.5f, "glow", 2.0f, NULL);

	lrg_world3d_step (world, 0.1f);
	own = LRG_MATERIAL (lrg_mesh_renderer_component_get_material (mesh));
	g_assert_true (own != bulb);
	g_assert_cmpfloat (lrg_lamp_component_get_level (c), ==, 1.0f);
	g_assert_cmpfloat (lrg_light_component_get_intensity (light), ==, 3.0f);
	g_assert_cmpfloat (lrg_material_get_emission_strength (own), ==, 8.0f);
	g_assert_cmpfloat (lrg_material_get_emission_strength (bulb), ==, 4.0f);
	lrg_light_component_get_color (light, color);
	g_assert_cmpfloat (color[1], ==, 0.5f);

	lrg_lamp_component_set_on (c, FALSE);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat (lrg_material_get_emission_strength (own), ==, 0.0f);
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (light)));

	/* half way */
	g_object_set (c, "fade", 1.0f, "on", TRUE, NULL);
	lrg_world3d_step (world, 0.5f);
	g_assert_cmpfloat_with_epsilon (lrg_lamp_component_get_level (c), 0.5f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (lrg_material_get_emission_strength (own), 4.0f, 1e-3f);
	g_assert_true (lrg_component_get_enabled (LRG_COMPONENT (light)));

	/* by day and by night */
	g_object_set (c, "fade", 0.0f, "automatic", TRUE, NULL);
	sky (world, 0.8f);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat (lrg_lamp_component_get_level (c), ==, 0.0f);
	sky (world, 0.15f);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat (lrg_lamp_component_get_level (c), ==, 1.0f);

	/* found again as it was by itself */
	lrg_lamp_component_refresh (c);
	g_assert_cmpfloat (lrg_light_component_get_intensity (light), ==, 3.0f);
}

/* A lamp that looks again makes no longer and longer rows of instances and
 * goes on with its fade; one that is removed leaves nothing behind. */
static void
test_let_go (void)
{
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)       bulb = matt (1.0f, 1.0f, 1.0f);
	g_autoptr(LrgMaterial)       other = matt (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgEntity3D)       lamp = lrg_entity3d_new_with_name ("Lamp");
	g_autoptr(LrgLightComponent) light = lrg_light_component_new ();
	g_autoptr(LrgLampComponent)  c = lrg_lamp_component_new ();
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	gfloat                       color[3];
	guint                        i;

	lrg_material_set_emission_strength (bulb, 4.0f);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (bulb));
	lrg_light_component_set_intensity (light, 2.0f);
	lrg_light_component_set_color (light, 0.25f, 0.5f, 0.75f);
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (mesh));
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (light));
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (c));
	lrg_world3d_add_entity (world, lamp);
	g_object_set (c, "on", FALSE, "color-r", 0.5f, NULL);
	lrg_world3d_step (world, 0.1f);
	g_object_set (c, "fade", 1.0f, "on", TRUE, NULL);
	lrg_world3d_step (world, 0.25f);
	for (i = 0; i < 5; i++)
	{
		LrgMaterial *own;

		lrg_lamp_component_refresh (c);
		own = LRG_MATERIAL (lrg_mesh_renderer_component_get_material (mesh));
		g_assert_true (lrg_material_get_parent (own) == bulb);
		g_assert_cmpfloat_with_epsilon (lrg_lamp_component_get_level (c), 0.25f, 1e-4f);
		g_assert_cmpfloat_with_epsilon (lrg_material_get_emission_strength (own), 1.0f, 1e-3f);
	}

	g_object_set (c, "fade", 0.0f, "on", FALSE, NULL);
	lrg_world3d_step (world, 0.1f);
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (light)));
	lrg_entity3d_remove_component (lamp, LRG_COMPONENT (c));
	g_assert_true (lrg_mesh_renderer_component_get_material (mesh) == G_OBJECT (bulb));
	g_assert_true (lrg_component_get_enabled (LRG_COMPONENT (light)));
	g_assert_cmpfloat (lrg_light_component_get_intensity (light), ==, 2.0f);
	lrg_light_component_get_color (light, color);
	g_assert_cmpfloat (color[0], ==, 0.25f);

	/* what somebody else gave the mesh meanwhile stays */
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (c));
	lrg_world3d_step (world, 0.1f);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (other));
	lrg_entity3d_remove_component (lamp, LRG_COMPONENT (c));
	g_assert_true (lrg_mesh_renderer_component_get_material (mesh) == G_OBJECT (other));
}

/* What a lamp rules stays out of the batch of what never moves, also while it is dark:
 * the batch would be built anew each time it goes on or off. */
static void
test_not_batched (void)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgWorld3DRenderer)       r = lrg_world3d_renderer_new ();
	g_autoptr(LrgEntity3D)              wall = lrg_entity3d_new_with_name ("Wall");
	g_autoptr(LrgEntity3D)              bulb = lrg_entity3d_new_with_name ("Bulb");
	g_autoptr(LrgLampComponent)         lamp = lrg_lamp_component_new ();
	g_autoptr(LrgMeshRendererComponent) a = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgMeshRendererComponent) b = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgCamera3D)              cam = lrg_camera3d_new ();
	guint                               i;

	lrg_mesh_renderer_component_set_emission (b, 1.0f, 1.0f, 1.0f, 2.0f);
	lrg_entity3d_add_component (wall, LRG_COMPONENT (a));
	lrg_entity3d_add_component (bulb, LRG_COMPONENT (b));
	lrg_entity3d_add_component (bulb, LRG_COMPONENT (lamp));
	lrg_entity3d_set_static (wall, TRUE);
	lrg_entity3d_set_static (bulb, TRUE);
	lrg_world3d_add_entity (world, wall);
	lrg_world3d_add_entity (world, bulb);
	lrg_world3d_renderer_set_flags (r, LRG_WORLD3D_RENDER_FLAGS_DEFAULT | LRG_WORLD3D_RENDER_FLAG_BATCH_STATIC);
	for (i = 0; i < 4; i++)
	{
		lrg_lamp_component_set_on (lamp, i % 2 == 0);
		lrg_world3d_step (world, 0.1f);
		lrg_world3d_renderer_render (r, world, cam, NULL, 128, 96);
		g_assert_cmpuint (lrg_world3d_renderer_get_batched_count (r), ==, 1);
	}
	/* without its lamp, and without a glow, it is as any other */
	lrg_entity3d_remove_component (bulb, LRG_COMPONENT (lamp));
	lrg_mesh_renderer_component_set_emission (b, 0.0f, 0.0f, 0.0f, 0.0f);
	lrg_world3d_renderer_render (r, world, cam, NULL, 128, 96);
	g_assert_cmpuint (lrg_world3d_renderer_get_batched_count (r), ==, 2);
}

/* A night without any light is dark, too, once its sky was drawn; an
 * environment nobody has drawn yet says nothing. */
static void
test_black_night (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgEntity3D)        lamp = lrg_entity3d_new_with_name ("Lamp");
	g_autoptr(LrgLampComponent)   c = lrg_lamp_component_new ();
	g_autofree gfloat            *p = NULL;

	NEED_GPU ();
	g_object_set (c, "automatic", TRUE, NULL);
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (c));
	lrg_world3d_add_entity (world, lamp);
	sky (world, 0.0f);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat (lrg_lamp_component_get_level (c), ==, 0.0f);
	r = renderer_with ("{level: high, " PLAIN "}");
	p = shoot (r, world, 1, NULL);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat (lrg_lamp_component_get_level (c), ==, 1.0f);
}

/* A level over another: what it says changes, what it does not stays. */
static void
test_base (void)
{
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *dir = g_dir_make_tmp ("lamps-XXXXXX", &error);
	g_autofree gchar             *day = g_build_filename (dir, "day.rlevel", NULL);
	g_autofree gchar             *night = g_build_filename (dir, "night.rlevel", NULL);
	g_autofree gchar             *loop = g_build_filename (dir, "loop.rlevel", NULL);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL, none = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	LrgEntity3D                  *lamp;
	LrgLightComponent            *light;
	gfloat                        at_lamp[3], fog[4];

	g_assert_no_error (error);
	g_assert_true (g_file_set_contents (day,
		"type: level\nname: day\ndefault_view: 3d\n"
		"environment:\n  fog: {enabled: true, color: [0.5, 0.5, 0.5, 1.0], density: 0.25}\n"
		"nodes:\n"
		"  - name: Lamp\n    transform: {location: [1, 2, 3]}\n"
		"    visual: {kind: light, params: {light_type: point, intensity: 1.0, range: 7.0}}\n"
		"  - {name: Market}\n", -1, NULL));
	g_assert_true (g_file_set_contents (night,
		"type: level\nbase: day.rlevel\nname: night\n"
		"environment:\n  fog: {color: [0.1, 0.1, 0.2, 1.0]}\n"
		"nodes:\n"
		"  - {name: Lamp, visual: {params: {intensity: 3.0}}}\n"
		"  - {name: Market, remove: true}\n"
		"  - {name: Owl}\n", -1, NULL));
	g_assert_true (g_file_set_contents (loop, "type: level\nbase: loop.rlevel\n", -1, NULL));

	level = lrg_level_serializer_load_from_file (serializer, night, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_level_get_name (level), ==, "night");
	lrg_environment_get_fog (lrg_level_get_environment (level), NULL, fog, NULL, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (fog[2], 0.2f, 1e-5f);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
	g_assert_no_error (error);
	g_assert_null (lrg_world3d_find_by_name (world, "Market"));
	g_assert_nonnull (lrg_world3d_find_by_name (world, "Owl"));
	lamp = lrg_world3d_find_by_name (world, "Lamp");
	g_assert_nonnull (lamp);
	lrg_entity3d_get_position (lamp, at_lamp);
	g_assert_cmpfloat (at_lamp[1], ==, 2.0f);
	light = LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (lamp, LRG_TYPE_LIGHT_COMPONENT));
	g_assert_cmpfloat (lrg_light_component_get_intensity (light), ==, 3.0f);
	g_assert_cmpfloat (lrg_light_component_get_range (light), ==, 7.0f);

	none = lrg_level_serializer_load_from_file (serializer, loop, &error);
	g_assert_null (none);
	g_assert_error (error, LRG_LEVEL_ERROR, LRG_LEVEL_ERROR_PARSE);
	g_remove (day);
	g_remove (night);
	g_remove (loop);
	g_rmdir (dir);
}

/* Whatever a file lays over another, loading it says no or gives a level. */
static void
test_base_hostile (void)
{
	static const gchar *const over[] = {
		"type: level\nbase: [day.rlevel]\n",
		"type: level\nbase: {a: day.rlevel}\n",
		"type: level\nbase:\n",
		"type: level\nbase: ''\n",
		"type: level\nbase: nowhere.rlevel\n",
		"type: level\nbase: .\n",
		"type: level\nbase: day.rlevel\nnodes: 3\n",
		"type: level\nbase: day.rlevel\nnodes: {name: Lamp}\n",
		"type: level\nbase: day.rlevel\nnodes: [3, [Lamp], null, {name: [Lamp]}, {guid: {a: b}, name: Lamp}]\n",
		"type: level\nbase: day.rlevel\nnodes: [{name: Lamp, remove: maybe}, {name: Lamp, remove: [true]}]\n",
		"type: level\nbase: day.rlevel\nnodes: [{name: Lamp, children: {a: b}, visual: 7}]\n",
		"- base: day.rlevel\n",
	};
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *dir = g_dir_make_tmp ("lamps-XXXXXX", &error);
	g_autofree gchar             *day = g_build_filename (dir, "day.rlevel", NULL);
	g_autofree gchar             *bad = g_build_filename (dir, "bad.rlevel", NULL);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	guint                         i;

	g_assert_no_error (error);
	g_assert_true (g_file_set_contents (day, "type: level\nname: day\ndefault_view: 3d\n"
	                                         "nodes: [{name: Lamp, children: [{name: Bulb}]}]\n", -1, NULL));
	for (i = 0; i < G_N_ELEMENTS (over); i++)
	{
		g_autoptr(LrgLevel) level = NULL;

		g_assert_true (g_file_set_contents (bad, over[i], -1, NULL));
		level = lrg_level_serializer_load_from_file (serializer, bad, &error);
		g_test_message ("%u: %s", i, level != NULL ? "a level" : error != NULL ? error->message : "(nothing)");
		g_assert_true ((level != NULL) == (error == NULL));
		if (i < 6)
			g_assert_null (level);
		g_clear_error (&error);
	}
	/* text has no place to look for a base from, and says so */
	g_assert_null (lrg_level_serializer_load_from_data (serializer, "type: level\nbase: day.rlevel\n", -1, &error));
	g_assert_error (error, LRG_LEVEL_ERROR, LRG_LEVEL_ERROR_PARSE);
	g_remove (day);
	g_remove (bad);
	g_rmdir (dir);
}

/* A bright spot leaves a line of light beside it, not above it. */
static void
test_streaks (void)
{
	g_autoptr(LrgWorld3DRenderer) plain = NULL, r = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgMaterial)        bulb = matt (1.0f, 1.0f, 1.0f);
	g_autofree gfloat            *a = NULL, *b = NULL;
	const gfloat                  here[3] = { 0.0f, 0.0f, 0.0f }, size[3] = { 0.3f, 0.3f, 0.3f };

	NEED_GPU ();
	lrg_material_set_emission_color (bulb, 1.0f, 1.0f, 1.0f);
	lrg_material_set_emission_strength (bulb, 20.0f);
	world = lrg_world3d_new ();
	sky (world, 0.02f);
	add (world, LRG_PRIMITIVE_CUBE, here, size, bulb);
	plain = renderer_with ("{level: medium, auto_exposure: false, bloom: 0.2, tone_map: none, sharpen: 0}");
	r = renderer_with ("{level: medium, auto_exposure: false, bloom: 0.2, light_streaks: 1.0, tone_map: none, sharpen: 0}");
	a = shoot (plain, world, 3, "no-streaks");
	b = shoot (r, world, 3, "streaks");
	g_test_message ("beside %.4f -> %.4f, above %.4f -> %.4f", (gdouble) at (a, W / 2 + 60, H / 2, 1), (gdouble) at (b, W / 2 + 60, H / 2, 1),
	                (gdouble) at (a, W / 2, H / 2 - 50, 1), (gdouble) at (b, W / 2, H / 2 - 50, 1));
	g_assert_cmpfloat (at (b, W / 2 + 60, H / 2, 1), >, at (a, W / 2 + 60, H / 2, 1) + 0.002f);
	g_assert_cmpfloat_with_epsilon (at (b, W / 2, H / 2 - 50, 1), at (a, W / 2, H / 2 - 50, 1), 0.001f);
}

static gboolean
gpu_init (void)
{
	const gchar *display = g_getenv ("DISPLAY");

	/* never on somebody's desktop */
	if (display == NULL || *display == '\0' || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-lamps");
	return IsWindowReady ();
}

static void
test_streaks_and_switch (void)
{
	g_autoptr(LrgBloom)         bloom = lrg_bloom_new ();
	g_autoptr(LrgLampComponent) lamp = lrg_lamp_component_new ();

	g_assert_cmpfloat (lrg_bloom_get_streaks (bloom), ==, 0.0f);
	lrg_bloom_set_streaks (bloom, 0.4f);
	g_assert_cmpfloat (lrg_bloom_get_streaks (bloom), ==, 0.4f);
	lrg_bloom_set_streaks (bloom, -1.0f);
	g_assert_cmpfloat (lrg_bloom_get_streaks (bloom), ==, 0.0f);
	lrg_lamp_component_set_on (lamp, FALSE);
	g_assert_false (lrg_lamp_component_get_on (lamp));
	lrg_lamp_component_set_on (lamp, TRUE);
	g_assert_true (lrg_lamp_component_get_on (lamp));
}

int
main (int   argc,
      char *argv[])
{
	int result;

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/lamps/beam", test_beam);
	g_test_add_func ("/lamps/component", test_component);
	g_test_add_func ("/lamps/let-go", test_let_go);
	g_test_add_func ("/lamps/not-batched", test_not_batched);
	g_test_add_func ("/lamps/black-night", test_black_night);
	g_test_add_func ("/lamps/base", test_base);
	g_test_add_func ("/lamps/base-hostile", test_base_hostile);
	g_test_add_func ("/lamps/streaks", test_streaks);
	g_test_add_func ("/lamps/streaks-and-switch", test_streaks_and_switch);
	gpu_ready = gpu_init ();
	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
