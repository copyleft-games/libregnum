/* test-wet-weather.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWetWeather: its numbers, the block in a level's environment, and what
 * LrgWorld3DRenderer draws of it: wet ground that a roof keeps dry, puddles
 * that fill and ripple, drops on paint, and rain that stops at the roof.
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

/* the camera stands before the box */
static gboolean close_up = FALSE;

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
	view.position[1] = 2.2f;
	view.position[2] = 5.0f;
	view.target[0] = view.target[1] = view.target[2] = 0.0f;
	view.fovy = 45.0f;
	if (close_up)
	{
		view.position[0] = view.target[0] = 1.2f;
		view.position[1] = 1.3f;
		view.position[2] = 2.0f;
		view.target[1] = 0.6f;
		view.target[2] = 0.6f;
		view.fovy = 25.0f;
	}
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
		g_autofree gchar *path = g_strdup_printf ("%s/wet-%s.png", dir, name);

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

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static void
test_values (void)
{
	g_autoptr(LrgWetWeather) w = lrg_wet_weather_new ();
	gfloat                   d[3], size = 0.0f;

	g_assert_cmpfloat (lrg_wet_weather_get_rain (w), ==, 0.0f);
	g_assert_cmpfloat (lrg_wet_weather_get_wetness (w), ==, 0.0f);
	g_assert_cmpfloat (lrg_wet_weather_get_puddles (w), ==, 0.0f);
	lrg_wet_weather_set_rain (w, 3.0f);
	g_assert_cmpfloat (lrg_wet_weather_get_rain (w), ==, 1.0f);
	lrg_wet_weather_set_wetness (w, -1.0f);
	g_assert_cmpfloat (lrg_wet_weather_get_wetness (w), ==, 0.0f);
	lrg_wet_weather_set_rain (w, NAN);
	g_assert_cmpfloat (lrg_wet_weather_get_rain (w), ==, 1.0f);
	lrg_wet_weather_get_direction (w, d);
	g_assert_cmpfloat (d[1], ==, -1.0f);
	g_object_set (w, "wind-x", 9.0f, "drop-speed", 9.0f, "puddle-size", 4.0f, NULL);
	lrg_wet_weather_get_direction (w, d);
	g_assert_cmpfloat_with_epsilon (d[0], sqrtf (0.5f), 1e-5f);
	g_assert_cmpfloat_with_epsilon (d[1], -sqrtf (0.5f), 1e-5f);
	g_object_get (w, "puddle-size", &size, NULL);
	g_assert_cmpfloat (size, ==, 4.0f);
}

/* It gets wet first, then puddles fill; after the rain it all dries, and the
 * ground stays damp as long as there are puddles. */
static void
test_automatic (void)
{
	g_autoptr(LrgWetWeather) w = lrg_wet_weather_new ();
	guint                    i;

	g_object_set (w, "rain", 1.0f, "soak-time", 10.0f, "fill-time", 100.0f, "dry-time", 50.0f, NULL);
	lrg_wet_weather_advance (w, 5.0f);
	g_assert_cmpfloat (lrg_wet_weather_get_time (w), ==, 5.0);
	g_assert_cmpfloat (lrg_wet_weather_get_wetness (w), ==, 0.0f);
	g_object_set (w, "automatic", TRUE, NULL);
	for (i = 0; i < 20; i++)
		lrg_wet_weather_advance (w, 1.0f);
	g_assert_cmpfloat (lrg_wet_weather_get_wetness (w), ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (lrg_wet_weather_get_puddles (w), 0.2f, 0.001f);
	lrg_wet_weather_set_rain (w, 0.0f);
	for (i = 0; i < 5; i++)
		lrg_wet_weather_advance (w, 1.0f);
	g_assert_cmpfloat_with_epsilon (lrg_wet_weather_get_puddles (w), 0.1f, 0.001f);
	g_assert_cmpfloat_with_epsilon (lrg_wet_weather_get_wetness (w), 0.9f, 0.001f);
	for (i = 0; i < 60; i++)
		lrg_wet_weather_advance (w, 1.0f);
	g_assert_cmpfloat (lrg_wet_weather_get_wetness (w), ==, 0.0f);
	/* a drizzle fills them in part */
	lrg_wet_weather_set_rain (w, 0.2f);
	for (i = 0; i < 1000; i++)
		lrg_wet_weather_advance (w, 1.0f);
	g_assert_cmpfloat_with_epsilon (lrg_wet_weather_get_puddles (w), 0.3f, 0.01f);
}

/* The block of a level, there and back; the world lets its time go on. */
static void
test_environment (void)
{
	static const gchar        text[] = "wet_weather: {rain: 0.5, wetness: 0.75, wind-x: 2, automatic: true}\n";
	g_autoptr(LrgEnvironment) env = lrg_environment_new (), again = lrg_environment_new ();
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *out = NULL;
	LrgWetWeather            *w;
	gfloat                    wind = 0.0f;
	gboolean                  automatic = FALSE;

	g_assert_null (lrg_environment_get_wet_weather (env));
	g_assert_true (lrg_environment_load_from_data (env, text, -1, &error));
	g_assert_no_error (error);
	out = lrg_environment_to_data (env);
	g_assert_true (lrg_environment_load_from_data (again, out, -1, &error));
	g_assert_no_error (error);
	w = lrg_environment_get_wet_weather (again);
	g_assert_nonnull (w);
	g_object_get (w, "wind-x", &wind, "automatic", &automatic, NULL);
	g_assert_cmpfloat (lrg_wet_weather_get_rain (w), ==, 0.5f);
	g_assert_cmpfloat (lrg_wet_weather_get_wetness (w), ==, 0.75f);
	g_assert_cmpfloat (wind, ==, 2.0f);
	g_assert_true (automatic);

	lrg_world3d_set_environment (world, again);
	lrg_world3d_step (world, 0.5f);
	g_assert_cmpfloat (lrg_wet_weather_get_time (w), ==, 0.5);

	g_assert_false (lrg_environment_load_from_data (env, "wet_weather: {rains: 0.5}\n", -1, &error));
	g_assert_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_PARSE);
}

/* How a material takes water, in a file. */
static void
test_material (void)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgMaterial) plain = lrg_material_new ();
	g_autoptr(LrgMaterial) m = lrg_material_new_from_data ("version: 1\nporosity: 0.9\npuddles: 1\nrain_drops: 0.5\n", -1,
	                                                       NULL, NULL, &error);
	gfloat                 v = 0.0f;

	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_material_get_porosity (m), ==, 0.9f);
	g_assert_cmpfloat (lrg_material_get_puddles (m), ==, 1.0f);
	g_assert_cmpfloat (lrg_material_get_rain_drops (m), ==, 0.5f);
	g_assert_cmpfloat (lrg_material_get_porosity (plain), ==, LRG_MATERIAL_DEFAULT_POROSITY);
	g_assert_cmpfloat (lrg_material_get_puddles (plain), ==, 0.0f);
	g_object_set (plain, "rain-drops", 0.25f, NULL);
	g_object_get (plain, "rain-drops", &v, NULL);
	g_assert_cmpfloat (v, ==, 0.25f);
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/* Grey ground under an even sky, and a roof 3 m over its left half. */
static LrgWorld3D *
yard (LrgMaterial   *ground,
      LrgMaterial   *slab,
      LrgWetWeather *weather)
{
	LrgWorld3D               *world = lrg_world3d_new ();
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	g_autoptr(LrgMaterial)    dark = matt (0.1f, 0.1f, 0.1f);
	const gfloat              zenith[3] = { 0.7f, 0.7f, 0.7f }, horizon[3] = { 0.35f, 0.35f, 0.35f };
	const gfloat              low[3] = { 0.0f, -0.5f, 0.0f }, wide[3] = { 30.0f, 1.0f, 30.0f };
	const gfloat              over[3] = { -5.0f, 3.0f, 0.0f }, roof[3] = { 10.0f, 0.1f, 14.0f };

	add (world, LRG_PRIMITIVE_CUBE, low, wide, ground);
	add (world, LRG_PRIMITIVE_CUBE, over, roof, dark);
	if (slab != NULL)
	{
		const gfloat here[3] = { 1.2f, 0.4f, 0.6f }, size[3] = { 1.6f, 0.8f, 1.2f };

		add (world, LRG_PRIMITIVE_CUBE, here, size, slab);
	}
	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_GRADIENT);
	lrg_environment_set_gradient (env, zenith, horizon, horizon);
	lrg_environment_set_resolution (env, 32);
	lrg_environment_set_wet_weather (env, weather);
	lrg_world3d_set_environment (world, env);
	return world;
}

/* no reflections of the screen and no occlusion: only the ground itself */
#define BARE "ambient_occlusion: off, indirect_light: 0, reflections: 0, " PLAIN

static LrgWetWeather *
weather_with (gfloat rain,
              gfloat wetness,
              gfloat puddles)
{
	LrgWetWeather *w = lrg_wet_weather_new ();

	g_object_set (w, "rain", rain, "wetness", wetness, "puddles", puddles, NULL);
	return w;
}

/* Wet ground is dark, more so the more it drinks; under the roof it is not
 * wet; paint does not care. */
static void
test_wetness (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWetWeather)      wet = weather_with (0.0f, 1.0f, 0.0f);
	g_autoptr(LrgMaterial)        earth = matt (0.7f, 0.7f, 0.7f), paint = matt (0.7f, 0.7f, 0.7f);
	g_autoptr(LrgWorld3D)         dry_world = NULL, wet_world = NULL, paint_world = NULL;
	g_autofree gfloat            *a = NULL, *b = NULL, *c = NULL;
	const gchar                  *why = NULL;

	NEED_GPU ();
	lrg_material_set_porosity (earth, 1.0f);
	lrg_material_set_porosity (paint, 0.0f);
	dry_world = yard (earth, NULL, NULL);
	wet_world = yard (earth, NULL, wet);
	paint_world = yard (paint, NULL, wet);
	r = renderer_with ("{level: high, " BARE "}");
	a = shoot (r, dry_world, 6, "dry");
	b = shoot (r, wet_world, 6, "wet");
	g_assert_true (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_WET_SURFACES, &why));
	c = shoot (r, paint_world, 6, "paint");
	g_test_message ("open: %.3f -> %.3f, under the roof: %.3f -> %.3f, paint %.3f", (gdouble) at (a, 170, 90, 1),
	                (gdouble) at (b, 170, 90, 1), (gdouble) at (a, 50, 90, 1), (gdouble) at (b, 50, 90, 1),
	                (gdouble) at (c, 170, 90, 1));
	g_assert_cmpfloat (at (b, 170, 90, 1), <, at (a, 170, 90, 1) * 0.65f);
	g_assert_cmpfloat_with_epsilon (at (b, 50, 90, 1), at (a, 50, 90, 1), 0.02f);
	g_assert_cmpfloat_with_epsilon (at (c, 170, 90, 1), at (a, 170, 90, 1), 0.02f);
}

/* The share of the ground on the right that is smooth water: seen flat, away
 * from the camera, it shows the horizon and not the dark ground. */
static gfloat
flooded (const gfloat *dark,
         const gfloat *dry)
{
	guint n = 0, water = 0;
	gint  x, y;

	for (y = 34; y < 74; y++)
		for (x = 150; x < W - 4; x++, n++)
			if (dark[(y * W + x) * 3 + 1] > dry[(y * W + x) * 3 + 1] + 0.02f)
				water++;
	return (gfloat) water / (gfloat) n;
}

/* Puddles need a material that keeps them, cover more the fuller they are,
 * and ripple while it rains. */
static void
test_puddles (void)
{
	static const gfloat           levels[] = { 0.0f, 0.3f, 0.6f, 1.0f };
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWetWeather)      w = weather_with (0.0f, 0.0f, 0.0f);
	g_autoptr(LrgMaterial)        tar = matt (0.05f, 0.05f, 0.05f);
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autofree gfloat            *dry = NULL, *none = NULL;
	gfloat                        last = -1.0f;
	guint                         i;

	NEED_GPU ();
	lrg_material_set_puddles (tar, 1.0f);
	world = yard (tar, NULL, w);
	r = renderer_with ("{level: high, temporal_antialiasing: false, " BARE "}");
	dry = shoot (r, world, 2, NULL);
	for (i = 0; i < G_N_ELEMENTS (levels); i++)
	{
		g_autofree gchar  *name = g_strdup_printf ("puddles-%u", i);
		g_autofree gfloat *p = NULL;
		gfloat             share;

		lrg_wet_weather_set_puddles (w, levels[i]);
		p = shoot (r, world, 2, name);
		share = flooded (p, dry);
		g_test_message ("puddles %.1f cover %.2f", (gdouble) levels[i], (gdouble) share);
		g_assert_cmpfloat (share, >, last + (i > 0 ? 0.05f : 0.0f));
		last = share;
	}
	g_assert_cmpfloat (last, >, 0.7f);
	lrg_material_set_puddles (tar, 0.0f);
	none = shoot (r, world, 2, NULL);
	g_assert_cmpfloat (flooded (none, dry), <, 0.01f);
}

/* How much two pictures differ on the right half of the ground. */
static gfloat
change (const gfloat *a,
        const gfloat *b,
        gint          x0,
        gint          x1)
{
	gfloat sum = 0.0f;
	gint   x, y;

	for (y = 80; y < H - 4; y++)
		for (x = x0; x < x1; x++)
			sum += fabsf (a[(y * W + x) * 3 + 1] - b[(y * W + x) * 3 + 1]);
	return sum / (gfloat) ((H - 84) * (x1 - x0));
}

static void
test_ripples (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL, still = NULL;
	g_autoptr(LrgWetWeather)      w = weather_with (0.8f, 1.0f, 1.0f);
	g_autoptr(LrgMaterial)        tar = matt (0.05f, 0.05f, 0.05f);
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autofree gfloat            *a = NULL, *b = NULL, *c = NULL, *d = NULL;

	NEED_GPU ();
	lrg_material_set_puddles (tar, 1.0f);
	world = yard (tar, NULL, w);
	r = renderer_with ("{level: high, temporal_antialiasing: false, rain_amount: 0, " BARE "}");
	still = renderer_with ("{level: high, temporal_antialiasing: false, rain_amount: 0, rain_ripples: false, " BARE "}");
	a = shoot (r, world, 2, "ripples");
	c = shoot (still, world, 2, "no-ripples");
	lrg_world3d_step (world, 0.13f);
	b = shoot (r, world, 2, NULL);
	d = shoot (still, world, 2, NULL);
	g_test_message ("rings change %.5f in the open, %.5f under the roof, %.4f switched off", (gdouble) change (a, b, 150, W - 4),
	                (gdouble) change (a, b, 4, 70), (gdouble) change (c, d, 150, W - 4));
	/* an even sky shows little of them: what counts is where it moves */
	g_assert_cmpfloat (change (a, b, 150, W - 4), >, 0.0003f);
	g_assert_cmpfloat (change (a, b, 4, 70), <, change (a, b, 150, W - 4) * 0.1f);
	g_assert_cmpfloat (change (c, d, 150, W - 4), <, change (a, b, 150, W - 4) * 0.1f);
}

/* Drops sit on what takes them, and ride along with it. */
static void
test_beads (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWetWeather)      w = weather_with (0.0f, 1.0f, 0.0f);
	g_autoptr(LrgMaterial)        ground = matt (0.3f, 0.3f, 0.3f), red = matt (0.5f, 0.05f, 0.05f);
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autofree gfloat            *a = NULL, *b = NULL;
	gfloat                        with = 0.0f, without = 0.0f;
	gint                          x, y;

	NEED_GPU ();
	lrg_material_set_roughness (red, 0.1f);
	lrg_material_set_porosity (red, 0.0f);
	lrg_material_set_rain_drops (red, 1.0f);
	world = yard (ground, red, w);
	/* near enough to see them */
	r = renderer_with ("{level: high, temporal_antialiasing: false, " BARE "}");
	close_up = TRUE;
	a = shoot (r, world, 2, "beads");
	lrg_material_set_rain_drops (red, 0.0f);
	b = shoot (r, world, 2, "no-beads");
	close_up = FALSE;
	/* what differs from one pixel to the next */
	for (y = 30; y < H - 30; y++)
		for (x = 60; x < W - 60; x++)
		{
			with += fabsf (a[(y * W + x) * 3 + 1] - a[(y * W + x + 1) * 3 + 1]);
			without += fabsf (b[(y * W + x) * 3 + 1] - b[(y * W + x + 1) * 3 + 1]);
		}
	g_test_message ("grain with drops %.3f, without %.3f", (gdouble) with, (gdouble) without);
	g_assert_cmpfloat (with, >, without * 3.0f + 1.0f);
}

/* The box of the close-up, @size times @scale large and turned by @turn round Z. */
static LrgWorld3D *
yard_with_box (LrgMaterial   *ground,
               LrgMaterial   *red,
               LrgWetWeather *w,
               gfloat         size,
               gfloat         scale,
               gfloat         turn)
{
	LrgWorld3D  *world = yard (ground, NULL, w);
	const gfloat here[3] = { 1.2f, 0.4f, 0.6f }, by[3] = { scale, scale, scale }, turned[3] = { 0.0f, 0.0f, turn };
	LrgEntity3D *box = add (world, LRG_PRIMITIVE_CUBE, here, by, red);

	g_object_set (lrg_entity3d_get_component (box, LRG_TYPE_MESH_RENDERER_COMPONENT), "size-x", size, "size-y", size,
	              "size-z", size, NULL);
	lrg_entity3d_set_rotation_euler (box, turned);
	return world;
}

/* How much the front of the box in @a differs from the mirror image of that
 * in @b. */
static gfloat
mirrored (const gfloat *a,
          const gfloat *b)
{
	gfloat sum = 0.0f;
	gint   x, y;

	for (y = 75; y < H - 6; y++)
		for (x = 40; x < W - 40; x++)
			sum += fabsf (a[(y * W + x) * 3 + 1] - b[(y * W + W - 1 - x) * 3 + 1]);
	return sum / (gfloat) ((H - 81) * (W - 80));
}

/* Drops are as large on a small model that was scaled up, and sit the same way
 * on a thing that lies on its side. */
static void
test_beads_frame (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWetWeather)      w = weather_with (0.0f, 1.0f, 0.0f);
	g_autoptr(LrgMaterial)        ground = matt (0.3f, 0.3f, 0.3f), red = matt (0.5f, 0.05f, 0.05f);
	g_autoptr(LrgWorld3D)         one = NULL, scaled = NULL, lying = NULL;
	g_autofree gfloat            *a = NULL, *b = NULL, *c = NULL;

	NEED_GPU ();
	lrg_material_set_roughness (red, 0.1f);
	lrg_material_set_porosity (red, 0.0f);
	lrg_material_set_rain_drops (red, 1.0f);
	one = yard_with_box (ground, red, w, 0.8f, 1.0f, 0.0f);
	scaled = yard_with_box (ground, red, w, 0.1f, 8.0f, 0.0f);
	lying = yard_with_box (ground, red, w, 0.8f, 1.0f, (gfloat) G_PI_2);
	r = renderer_with ("{level: high, temporal_antialiasing: false, " BARE "}");
	close_up = TRUE;
	a = shoot (r, one, 2, "beads-one");
	b = shoot (r, scaled, 2, "beads-scaled");
	c = shoot (r, lying, 2, "beads-lying");
	close_up = FALSE;
	/* its X axis points up now and its Y axis to the left: the same pattern,
	 * seen in a mirror */
	g_test_message ("scaled differs by %.5f, lying by %.5f, standing from its own mirror image by %.5f",
	                (gdouble) change (a, b, 4, W - 4), (gdouble) mirrored (a, c), (gdouble) mirrored (a, a));
	g_assert_cmpfloat (change (a, b, 4, W - 4), <, 0.00005f);
	g_assert_cmpfloat (mirrored (a, a), >, 0.0001f);
	/* not to the bit: a graphics card takes slopes from pairs of pixels, and
	 * the mirror image has other pairs */
	g_assert_cmpfloat (mirrored (a, c), <, mirrored (a, a) * 0.5f);
}

/* It rains in the open, not under the roof; also without any quality. */
static void
test_rain (void)
{
	static const gchar *const qualities[] = { "{level: high, wet_surfaces: false, " BARE "}", NULL };
	g_autoptr(LrgMaterial)    ground = matt (0.02f, 0.02f, 0.02f);
	guint                     i;

	NEED_GPU ();
	for (i = 0; i < G_N_ELEMENTS (qualities); i++)
	{
		g_autoptr(LrgWorld3DRenderer) r = renderer_with (qualities[i]);
		g_autoptr(LrgWetWeather)      w = weather_with (0.0f, 0.0f, 0.0f);
		g_autoptr(LrgWorld3D)         world = yard (ground, NULL, w);
		g_autofree gchar             *name = g_strdup_printf ("rain-%u", i);
		g_autofree gfloat            *dry = shoot (r, world, 3, NULL), *wet = NULL;

		g_object_set (w, "rain", 1.0f, NULL);
		wet = shoot (r, world, 3, name);
		g_test_message ("rain %u changes %.5f in the open, %.5f under the roof", i, (gdouble) change (dry, wet, 150, W - 4),
		                (gdouble) change (dry, wet, 4, 50));
		g_assert_cmpfloat (change (dry, wet, 150, W - 4), >, 0.0001f);
		g_assert_cmpfloat (change (dry, wet, 4, 50), <, change (dry, wet, 150, W - 4) * 0.1f);
	}
}

/* Without a cover map it rains under roofs, also when there was one before. */
static void
test_no_cover (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgRenderQuality)   none = NULL;
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgWetWeather)      w = weather_with (1.0f, 0.0f, 0.0f);
	g_autoptr(LrgMaterial)        ground = matt (0.02f, 0.02f, 0.02f);
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autofree gfloat            *dry = NULL, *with = NULL, *without = NULL;

	NEED_GPU ();
	world = yard (ground, NULL, w);
	r = renderer_with ("{level: high, wet_surfaces: false, " BARE "}");
	with = shoot (r, world, 3, NULL);
	none = lrg_render_quality_new_from_data ("{level: high, wet_surfaces: false, rain_cover_resolution: 0, " BARE "}", -1, &error);
	g_assert_no_error (error);
	lrg_world3d_renderer_set_quality (r, none);
	without = shoot (r, world, 3, NULL);
	lrg_wet_weather_set_rain (w, 0.0f);
	dry = shoot (r, world, 3, NULL);
	g_test_message ("under the roof: %.6f with a map, %.6f without", (gdouble) change (dry, with, 4, 50),
	                (gdouble) change (dry, without, 4, 50));
	g_assert_cmpfloat (change (dry, without, 4, 50), >, change (dry, with, 4, 50) * 4.0f + 0.00002f);
}

/* Dry weather draws nothing at all. */
static void
test_dry (void)
{
	g_autoptr(LrgWorld3DRenderer) r = NULL, s = NULL;
	g_autoptr(LrgWetWeather)      w = lrg_wet_weather_new ();
	g_autoptr(LrgMaterial)        ground = matt (0.4f, 0.4f, 0.4f);
	g_autoptr(LrgWorld3D)         with = NULL, without = NULL;
	g_autofree gfloat            *a = NULL, *b = NULL;

	NEED_GPU ();
	lrg_material_set_puddles (ground, 1.0f);
	with = yard (ground, NULL, w);
	without = yard (ground, NULL, NULL);
	r = renderer_with ("{level: high, " BARE "}");
	s = renderer_with ("{level: high, " BARE "}");
	a = shoot (r, with, 3, NULL);
	b = shoot (s, without, 3, NULL);
	g_assert_cmpmem (a, W * H * 3 * sizeof (gfloat), b, W * H * 3 * sizeof (gfloat));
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
	InitWindow (64, 64, "test-wet-weather");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	int result;

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/wet-weather/values", test_values);
	g_test_add_func ("/wet-weather/automatic", test_automatic);
	g_test_add_func ("/wet-weather/environment", test_environment);
	g_test_add_func ("/wet-weather/material", test_material);
	g_test_add_func ("/wet-weather/wetness", test_wetness);
	g_test_add_func ("/wet-weather/puddles", test_puddles);
	g_test_add_func ("/wet-weather/ripples", test_ripples);
	g_test_add_func ("/wet-weather/beads", test_beads);
	g_test_add_func ("/wet-weather/beads-frame", test_beads_frame);
	g_test_add_func ("/wet-weather/rain", test_rain);
	g_test_add_func ("/wet-weather/no-cover", test_no_cover);
	g_test_add_func ("/wet-weather/dry", test_dry);
	gpu_ready = gpu_init ();
	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
