/* test-glass.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Materials with a transmission in LrgWorld3DRenderer: see-through, tinted,
 * reflecting, bending, frosted, without a shadow, one behind the other; and
 * a solid surface as ever without a quality.  Also the hard edges of mesh
 * recipes, which flat panes need.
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

static LrgMaterial *
glass (gfloat   r,
       gfloat   g,
       gfloat   b,
       gfloat   roughness,
       gboolean thin)
{
	LrgMaterial *m = matt (r, g, b);

	lrg_material_set_roughness (m, roughness);
	lrg_material_set_transmission (m, 1.0f);
	lrg_material_set_thin_walled (m, thin);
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

/* A white wall behind, the left half of it black; an even sky. */
static LrgWorld3D *
wall_world (gfloat grey)
{
	LrgWorld3D               *world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)    white = matt (0.8f, 0.8f, 0.8f), black = matt (0.02f, 0.02f, 0.02f);
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	const gfloat              c[3] = { grey, grey, grey };
	const gfloat              right[3] = { 5.0f, 0.0f, -3.0f }, left[3] = { -5.0f, 0.0f, -3.0f };
	const gfloat              size[3] = { 10.0f, 12.0f, 0.2f };

	add (world, LRG_PRIMITIVE_CUBE, right, size, white);
	add (world, LRG_PRIMITIVE_CUBE, left, size, black);
	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_GRADIENT);
	lrg_environment_set_gradient (env, c, c, c);
	lrg_environment_set_resolution (env, 32);
	lrg_world3d_set_environment (world, env);
	return world;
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
	view.position[0] = view.position[1] = 0.0f;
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
		g_autofree gchar *path = g_strdup_printf ("%s/glass-%s.png", dir, name);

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

static const gfloat pane_at[3] = { 0.0f, 0.0f, 0.0f };
static const gfloat pane_size[3] = { 3.0f, 2.4f, 0.02f };

/* Green glass lets green through, and reflects a little of the sky. */
static void
test_tint (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL, solid = NULL;
	g_autoptr(LrgWorld3D)         bare = NULL, world = NULL;
	g_autoptr(LrgMaterial)        green = glass (0.5f, 0.95f, 0.5f, 0.0f, TRUE);
	g_autofree gfloat            *a = NULL, *b = NULL, *c = NULL;
	const gchar                  *why = NULL;
	gfloat                        reflected;

	NEED_GPU ();
	r = renderer_with ("{level: high, " PLAIN "}");
	bare = wall_world (0.5f);
	world = wall_world (0.5f);
	add (world, LRG_PRIMITIVE_CUBE, pane_at, pane_size, green);
	a = shoot (r, bare, 6, "bare");
	b = shoot (r, world, 6, "tint");
	g_assert_true (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_GLASS, &why));
	/* before the dark half there is little but the reflection: twice 4 % of
	 * the sky, once more from the back */
	reflected = at (b, W / 2 - 25, H / 2, 1) - at (a, W / 2 - 25, H / 2, 1);
	g_test_message ("bare %.3f %.3f, through %.3f %.3f, reflected %.4f", (gdouble) at (a, W / 2 + 25, H / 2, 0),
	                (gdouble) at (a, W / 2 + 25, H / 2, 1), (gdouble) at (b, W / 2 + 25, H / 2, 0),
	                (gdouble) at (b, W / 2 + 25, H / 2, 1), (gdouble) reflected);
	g_assert_cmpfloat_with_epsilon (reflected, 0.077f * powf (0.5f, 2.2f), 0.01f);
	g_assert_cmpfloat_with_epsilon (at (b, W / 2 + 25, H / 2, 0) - reflected,
	                                at (a, W / 2 + 25, H / 2, 0) * 0.923f * powf (0.5f, 2.2f), 0.03f);
	g_assert_cmpfloat_with_epsilon (at (b, W / 2 + 25, H / 2, 1) - reflected,
	                                at (a, W / 2 + 25, H / 2, 1) * 0.923f * powf (0.95f, 2.2f), 0.03f);
	/* what is beside it stays as it is */
	g_assert_cmpfloat_with_epsilon (at (b, W - 10, H / 2, 1), at (a, W - 10, H / 2, 1), 0.02f);

	/* switched off, and without a quality, it is a solid thing */
	solid = renderer_with ("{level: high, glass: false, " PLAIN "}");
	c = shoot (solid, world, 6, "solid");
	g_assert_false (lrg_world3d_renderer_get_feature (solid, LRG_RENDER_FEATURE_GLASS, &why));
	g_assert_cmpstr (why, ==, "not asked for");
	g_assert_cmpfloat (fabsf (at (c, W / 2 + 25, H / 2, 1) - at (c, W / 2 - 25, H / 2, 1)), <, 0.04f);
}

/* Without a quality nothing about a transmission is drawn: the pixels of a
 * material with one and without are the same. */
static void
test_unchanged (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3D)         a = NULL, b = NULL;
	g_autoptr(LrgMaterial)        clear = glass (0.5f, 0.9f, 0.5f, 0.2f, TRUE), plain = glass (0.5f, 0.9f, 0.5f, 0.2f, TRUE);
	g_autofree gfloat            *x = NULL, *y = NULL;

	NEED_GPU ();
	lrg_material_set_transmission (plain, 0.0f);
	r = renderer_with (NULL);
	a = wall_world (0.5f);
	b = wall_world (0.5f);
	add (a, LRG_PRIMITIVE_CUBE, pane_at, pane_size, clear);
	add (b, LRG_PRIMITIVE_CUBE, pane_at, pane_size, plain);
	x = shoot (r, a, 1, NULL);
	y = shoot (r, b, 1, NULL);
	g_assert_cmpmem (x, W * H * 3 * sizeof (gfloat), y, W * H * 3 * sizeof (gfloat));
}

/* Frosted glass blurs the edge between dark and bright; the further away
 * the edge, the more. */
static void
test_frosted (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3D)         clear = NULL, frosted = NULL, close = NULL;
	g_autoptr(LrgMaterial)        g0 = glass (1.0f, 1.0f, 1.0f, 0.0f, TRUE), g1 = glass (1.0f, 1.0f, 1.0f, 0.6f, TRUE);
	g_autofree gfloat            *a = NULL, *b = NULL, *c = NULL;
	const gfloat                  near_wall[3] = { 0.0f, 0.0f, -2.7f };
	gfloat                        sa, sb, sc;

	NEED_GPU ();
	r = renderer_with ("{level: high, " PLAIN "}");
	clear = wall_world (0.6f);
	add (clear, LRG_PRIMITIVE_CUBE, pane_at, pane_size, g0);
	frosted = wall_world (0.6f);
	add (frosted, LRG_PRIMITIVE_CUBE, pane_at, pane_size, g1);
	close = wall_world (0.6f);
	add (close, LRG_PRIMITIVE_CUBE, near_wall, pane_size, g1);
	a = shoot (r, clear, 12, "clear");
	b = shoot (r, frosted, 12, "frosted");
	c = shoot (r, close, 12, "frosted-close");
	/* how much of the step from dark to bright happens within 12 pixels */
	sa = (at (a, W / 2 + 6, H / 2, 1) - at (a, W / 2 - 6, H / 2, 1)) / (at (a, W / 2 + 30, H / 2, 1) - at (a, W / 2 - 30, H / 2, 1));
	sb = (at (b, W / 2 + 6, H / 2, 1) - at (b, W / 2 - 6, H / 2, 1)) / (at (b, W / 2 + 30, H / 2, 1) - at (b, W / 2 - 30, H / 2, 1));
	sc = (at (c, W / 2 + 6, H / 2, 1) - at (c, W / 2 - 6, H / 2, 1)) / (at (c, W / 2 + 30, H / 2, 1) - at (c, W / 2 - 30, H / 2, 1));
	g_test_message ("sharpness: clear %.2f, frosted %.2f, close to the wall %.2f", (gdouble) sa, (gdouble) sb, (gdouble) sc);
	g_assert_cmpfloat (sa, >, 0.9f);
	g_assert_cmpfloat (sb, <, 0.75f);
	g_assert_cmpfloat (sc, >, sb + 0.1f);
}

/* A ball of glass turns the picture behind it round; one of the same
 * stuff as the air does not; a thick body absorbs. */
static void
test_thick (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3D)         bent = NULL, dark = NULL;
	g_autoptr(LrgMaterial)        g0 = glass (1.0f, 1.0f, 1.0f, 0.0f, FALSE), g1 = glass (1.0f, 1.0f, 1.0f, 0.0f, FALSE);
	g_autofree gfloat            *a = NULL, *b = NULL;
	const gfloat                  aside[3] = { 0.35f, 0.0f, 0.0f }, size[3] = { 2.0f, 2.0f, 2.0f };

	NEED_GPU ();
	r = renderer_with ("{level: high, " PLAIN "}");
	bent = wall_world (0.6f);
	add (bent, LRG_PRIMITIVE_UV_SPHERE, aside, size, g0);
	lrg_material_set_attenuation_color (g1, 0.9f, 0.3f, 0.3f);
	lrg_material_set_attenuation_distance (g1, 1.0f);
	dark = wall_world (0.6f);
	add (dark, LRG_PRIMITIVE_CUBE, aside, size, g1);
	a = shoot (r, bent, 8, "ball");
	b = shoot (r, dark, 8, "block");
	/* near its right edge the ball shows what is far to the left */
	g_test_message ("ball: middle %.3f, edge %.3f; block: %.3f %.3f", (gdouble) at (a, W / 2 + 16, H / 2, 1),
	                (gdouble) at (a, W / 2 + 34, H / 2, 1), (gdouble) at (b, W / 2 + 25, H / 2, 0),
	                (gdouble) at (b, W / 2 + 25, H / 2, 1));
	g_assert_cmpfloat (at (a, W / 2 + 34, H / 2, 1), <, at (a, W / 2 + 16, H / 2, 1) * 0.6f);
	g_assert_cmpfloat (at (b, W / 2 + 25, H / 2, 1), <, at (b, W / 2 + 25, H / 2, 0) * 0.4f);
}

/* Glass before glass: both tint, whatever the order they were added in,
 * and only glass-layers of them see the others. */
static void
test_layers (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL, one = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgMaterial)        red = glass (1.0f, 0.4f, 0.4f, 0.0f, TRUE), blue = glass (0.4f, 0.4f, 1.0f, 0.0f, TRUE);
	g_autofree gfloat            *a = NULL, *b = NULL;
	const gfloat                  behind[3] = { 0.0f, 0.0f, -1.0f };

	NEED_GPU ();
	world = wall_world (0.6f);
	add (world, LRG_PRIMITIVE_CUBE, pane_at, pane_size, red);
	add (world, LRG_PRIMITIVE_CUBE, behind, pane_size, blue);
	r = renderer_with ("{level: high, " PLAIN "}");
	one = renderer_with ("{level: high, glass_layers: 1, " PLAIN "}");
	a = shoot (r, world, 6, "layers");
	b = shoot (one, world, 6, "one-layer");
	g_test_message ("two: %.3f %.3f %.3f, one: %.3f %.3f %.3f", (gdouble) at (a, W / 2 + 25, H / 2, 0),
	                (gdouble) at (a, W / 2 + 25, H / 2, 1), (gdouble) at (a, W / 2 + 25, H / 2, 2),
	                (gdouble) at (b, W / 2 + 25, H / 2, 0), (gdouble) at (b, W / 2 + 25, H / 2, 1),
	                (gdouble) at (b, W / 2 + 25, H / 2, 2));
	/* red glass over blue leaves little of either */
	g_assert_cmpfloat (at (a, W / 2 + 25, H / 2, 0), <, 0.45f * at (b, W / 2 + 25, H / 2, 0));
	g_assert_cmpfloat (at (a, W / 2 + 25, H / 2, 1), <, 0.8f * at (b, W / 2 + 25, H / 2, 1));
	g_assert_cmpfloat (at (b, W / 2 + 25, H / 2, 0), >, 0.15f);
}

/* Light goes through: no shadow on the wall behind. */
static void
test_shadow (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL, solid = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgMaterial)        clear = glass (1.0f, 1.0f, 1.0f, 0.0f, TRUE);
	g_autoptr(GObject)            source = g_object_new (G_TYPE_OBJECT, NULL);
	g_autofree gfloat            *a = NULL, *b = NULL;
	const gfloat                  low[3] = { 0.8f, -1.6f, -1.6f }, size[3] = { 2.0f, 1.0f, 0.02f };
	LrgLight3DDesc                sun;

	NEED_GPU ();
	world = wall_world (0.6f);
	/* the sun comes from below and throws the shadow above the pane */
	lrg_light3d_desc_init (&sun);
	sun.kind = LRG_LIGHT3D_DIRECTIONAL;
	sun.direction[0] = 0.0f;
	sun.direction[1] = 1.0f;
	sun.direction[2] = -1.0f;
	sun.intensity = 0.8f;
	sun.cast_shadows = TRUE;
	lrg_world3d_register_light (world, source, &sun);
	add (world, LRG_PRIMITIVE_CUBE, low, size, clear);
	r = renderer_with ("{level: high, " PLAIN "}");
	solid = renderer_with ("{level: high, glass: false, " PLAIN "}");
	a = shoot (r, world, 6, "sun-through");
	b = shoot (solid, world, 6, "sun-stopped");
	g_test_message ("behind glass %.3f, behind a wall %.3f", (gdouble) at (a, W / 2 + 14, H / 2 + 6, 1),
	                (gdouble) at (b, W / 2 + 14, H / 2 + 6, 1));
	g_assert_cmpfloat (at (b, W / 2 + 14, H / 2 + 6, 1), <, at (a, W / 2 + 14, H / 2 + 6, 1) * 0.5f);
	lrg_world3d_unregister_light (world, source);
}

/* The passes know: glass is drawn once, with the blended things. */
static void
test_passes (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgMaterial)        clear = glass (1.0f, 1.0f, 1.0f, 0.0f, TRUE);
	g_autofree gfloat            *a = NULL;

	NEED_GPU ();
	world = wall_world (0.6f);
	add (world, LRG_PRIMITIVE_CUBE, pane_at, pane_size, clear);
	r = renderer_with ("{level: high, " PLAIN "}");
	a = shoot (r, world, 2, NULL);
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_OPAQUE), ==, 2);
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_TRANSPARENT), ==, 1);
}

/* A pane keeps the direction it faces up to its rim. */
static void
test_crease (void)
{
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *dir = g_dir_make_tmp ("glass-XXXXXX", &error);
	g_autofree gchar      *shape = g_build_filename (dir, "pane.shape.yaml", NULL);
	g_autofree gchar      *recipe = g_build_filename (dir, "pane.mesh.yaml", NULL);
	g_autoptr(LrgMeshData) mesh = NULL;
	const gfloat          *normals, *positions;
	const guint32         *indices;
	gfloat                 seen = 0.0f;
	gsize                  i, n = 0;
	guint                  k;

	g_assert_no_error (error);
	g_assert_true (g_file_set_contents (shape, "version: 1\nshape: {type: box, size: [1, 0.6, 0.05]}\n", -1, NULL));
	g_assert_true (g_file_set_contents (recipe, "shape: pane.shape.yaml\ncell-size: 0.02\nsharp: true\n"
	                                    "simplify: 0.0002\ncrease: 30\n", -1, NULL));
	mesh = lrg_mesh_recipe_load_mesh (recipe, &error);
	g_assert_no_error (error);
	normals = lrg_mesh_data_get_normals (mesh, NULL);
	g_assert_nonnull (normals);
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, &n);
	for (i = 0; i < n; i += 3)
	{
		const gfloat *a = positions + indices[i] * 3, *b = positions + indices[i + 1] * 3, *c = positions + indices[i + 2] * 3;
		const gfloat  area = 0.5f * fabsf ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]));

		/* the slivers a cut corner is made of may face anywhere */
		if (area < 0.001f)
			continue;
		seen += area;
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat (fabsf (normals[indices[i + k] * 3 + 2]), >, 0.99f);
	}
	/* both sides */
	g_assert_cmpfloat (seen, >, 2.0f * 0.6f * 0.8f);
	g_remove (shape);
	g_remove (recipe);
	g_rmdir (dir);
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
	InitWindow (64, 64, "test-glass");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	int result;

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/glass/tint", test_tint);
	g_test_add_func ("/glass/unchanged", test_unchanged);
	g_test_add_func ("/glass/frosted", test_frosted);
	g_test_add_func ("/glass/thick", test_thick);
	g_test_add_func ("/glass/layers", test_layers);
	g_test_add_func ("/glass/shadow", test_shadow);
	g_test_add_func ("/glass/passes", test_passes);
	g_test_add_func ("/glass/crease", test_crease);
	gpu_ready = gpu_init ();
	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
