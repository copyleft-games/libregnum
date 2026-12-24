/* test-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests of the real-time look: translucent materials, the extended water
 * surface, depth of field and stills.
 *
 * Headless: properties, the `.rmat` keys, wave sums, the ripple image,
 * the lens arithmetic and argument checks.
 *
 * GPU (only under the isolated X display of build-aux/xrun.sh): pictures
 * of a small world. Every feature is checked twice, once for what it adds
 * and once for the picture staying exactly the same while it is off.
 */

#include <glib.h>
#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define W (200)
#define H (150)

static gboolean gpu_ready = FALSE;

#define SKIP_WITHOUT_GPU() \
	do { \
		if (!gpu_ready) \
		{ \
			g_test_skip ("needs the isolated X display (xrun.sh)"); \
			return; \
		} \
	} while (0)

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static LrgMaterial *
new_material (gfloat r,
              gfloat g,
              gfloat b)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, r, g, b, 1.0f);
	return m;
}

/* A primitive at @x,@y,@z scaled by @sx,@sy,@sz, turned @rx about X. */
static LrgEntity3D *
add_shape (LrgWorld3D       *world,
           LrgPrimitiveType  prim,
           LrgMaterial      *material,
           gfloat            x,
           gfloat            y,
           gfloat            z,
           gfloat            sx,
           gfloat            sy,
           gfloat            sz,
           gfloat            rx)
{
	g_autoptr(LrgEntity3D)              e = lrg_entity3d_new_with_name ("shape");
	g_autoptr(LrgMeshRendererComponent) mr = lrg_mesh_renderer_component_new_primitive (prim);
	gfloat                              euler[3] = { 0.0f, 0.0f, 0.0f };

	euler[0] = rx;
	lrg_entity3d_set_position_xyz (e, x, y, z);
	lrg_entity3d_set_rotation_euler (e, euler);
	lrg_entity3d_set_scale_xyz (e, sx, sy, sz);
	if (material != NULL)
		lrg_mesh_renderer_component_set_material (mr, G_OBJECT (material));
	lrg_entity3d_add_component (e, LRG_COMPONENT (mr));
	lrg_world3d_add_entity (world, e);
	return e;   /* the world holds it */
}

/* Registers a light that lives as long as @owner (a keep-alive list). */
static void
add_light (LrgWorld3D     *world,
           GPtrArray      *owner,
           LrgLight3DKind  kind,
           gfloat          x,
           gfloat          y,
           gfloat          z,
           gfloat          dx,
           gfloat          dy,
           gfloat          dz,
           gfloat          intensity,
           gboolean        shadows)
{
	GObject        *source = g_object_new (G_TYPE_OBJECT, NULL);
	LrgLight3DDesc  desc;
	gfloat          len = sqrtf (dx * dx + dy * dy + dz * dz);

	lrg_light3d_desc_init (&desc);
	desc.kind = kind;
	desc.position[0] = x;
	desc.position[1] = y;
	desc.position[2] = z;
	if (len > 0.0f)
	{
		desc.direction[0] = dx / len;
		desc.direction[1] = dy / len;
		desc.direction[2] = dz / len;
	}
	desc.intensity = intensity;
	desc.cast_shadows = shadows;
	lrg_world3d_register_light (world, source, &desc);
	g_ptr_array_add (owner, source);
}

static LrgCamera3D *
new_camera (gfloat x,
            gfloat y,
            gfloat z,
            gfloat tx,
            gfloat ty,
            gfloat tz)
{
	LrgCamera3D *cam = lrg_camera3d_new ();

	lrg_camera3d_set_position_xyz (cam, x, y, z);
	lrg_camera3d_set_target_xyz (cam, tx, ty, tz);
	lrg_camera3d_set_fovy (cam, 45.0f);
	return cam;
}

/* Renders @world into RGBA8 pixels, row 0 at the top (g_free()). */
static guint8 *
render_pixels (LrgWorld3DRenderer *r,
               LrgWorld3D         *world,
               LrgCamera3D        *cam,
               gint                w,
               gint                h)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (w, h);
	g_autoptr(GrlTexture)       tex = NULL;
	g_autoptr(GrlImage)         image = NULL;
	const guint8               *pixels;
	guint8                     *out;
	gsize                       size = 0;
	gint                        y;

	g_assert_true (lrg_world3d_renderer_render (r, world, cam, target, 0, 0));
	tex = grl_render_texture_get_texture (target);
	image = grl_texture_to_image (tex);
	pixels = grl_image_get_pixels (image, &size);
	g_assert_cmpuint (size, ==, (gsize) w * h * 4);
	out = g_malloc (size);
	for (y = 0; y < h; y++)
		memcpy (out + (gsize) y * w * 4, pixels + (gsize) (h - 1 - y) * w * 4, (gsize) w * 4);
	return out;
}

/* Mean luminance (0 .. 255) of the (2 * r + 1)^2 block around (@x, @y). */
static gfloat
luma (const guint8 *px,
      gint          w,
      gint          x,
      gint          y,
      gint          r)
{
	gfloat sum = 0.0f;
	gint   i, j;

	for (j = y - r; j <= y + r; j++)
		for (i = x - r; i <= x + r; i++)
		{
			const guint8 *p = px + ((gsize) j * w + i) * 4;

			sum += 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
		}
	return sum / (gfloat) ((2 * r + 1) * (2 * r + 1));
}

/* The bytes (of colour) in which two pictures differ by more than @tol. */
static guint
count_diff (const guint8 *a,
            const guint8 *b,
            gsize         n_pixels,
            gint          tol)
{
	guint n = 0;
	gsize i;

	for (i = 0; i < n_pixels * 4; i++)
		if ((i & 3) != 3 && ABS ((gint) a[i] - (gint) b[i]) > tol)
			n++;
	return n;
}

/* ==========================================================================
 * Translucency
 * ========================================================================== */

static void
test_translucency_properties (void)
{
	g_autoptr(LrgMaterial) m = lrg_material_new ();
	g_autoptr(LrgMaterial) child = NULL;
	g_autoptr(LrgMaterial) loaded = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *data = NULL;
	gfloat                 value = -1.0f, rgb[3];

	/* the defaults, by the names other modules read */
	g_object_get (m, "translucency", &value, "translucency-color-r", &rgb[0],
	              "translucency-color-g", &rgb[1], "translucency-color-b", &rgb[2], NULL);
	g_assert_cmpfloat (value, ==, 0.0f);
	g_assert_cmpfloat (rgb[0], ==, 1.0f);
	g_assert_cmpfloat (rgb[1], ==, 1.0f);
	g_assert_cmpfloat (rgb[2], ==, 1.0f);
	g_assert_false (lrg_material_is_overridden (m, "translucency"));

	/* an unset value is not written, so old files stay as they are */
	data = lrg_material_save_to_data (m, NULL);
	g_assert_null (strstr (data, "translucency"));
	g_clear_pointer (&data, g_free);

	g_object_set (m, "translucency", 0.75f, "translucency-color-g", 0.5f,
	              "translucency-color-b", 0.0f, NULL);
	g_assert_cmpfloat (lrg_material_get_translucency (m), ==, 0.75f);
	lrg_material_get_translucency_color (m, rgb);
	g_assert_cmpfloat (rgb[0], ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (rgb[1], 0.5f, 1e-5f);
	g_assert_cmpfloat (rgb[2], ==, 0.0f);
	lrg_material_set_translucency (m, 7.0f);
	g_assert_cmpfloat (lrg_material_get_translucency (m), ==, 1.0f);

	/* instances inherit it and override it */
	child = lrg_material_new_instance (m);
	g_assert_cmpfloat (lrg_material_get_translucency (child), ==, 1.0f);
	lrg_material_get_translucency_color (child, rgb);
	g_assert_cmpfloat (rgb[2], ==, 0.0f);
	g_object_set (child, "translucency-color-b", 1.0f, NULL);
	lrg_material_get_translucency_color (child, rgb);
	g_assert_cmpfloat (rgb[2], ==, 1.0f);

	/* the .rmat keys */
	lrg_material_set_translucency (m, 0.25f);
	data = lrg_material_save_to_data (m, NULL);
	g_assert_nonnull (strstr (data, "translucency_color:"));
	loaded = lrg_material_new_from_data (data, -1, NULL, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_material_get_translucency (loaded), 0.25f, 1e-5f);
	lrg_material_get_translucency_color (loaded, rgb);
	g_assert_cmpfloat_with_epsilon (rgb[1], 0.5f, 1e-5f);
}

/* Two sheets facing the camera with the light behind them, one with its
 * normal toward the camera and one away; a block shades part of the left
 * one, a sphere is a solid body. @kind picks the light. */
static LrgWorld3D *
sheet_world (GPtrArray      *lights,
             LrgMaterial    *sheet,
             LrgMaterial    *solid,
             LrgLight3DKind  kind)
{
	LrgWorld3D *world = lrg_world3d_new ();

	add_shape (world, LRG_PRIMITIVE_PLANE, sheet, -1.5f, 0.0f, 0.0f, 1.4f, 1.0f, 2.6f, (gfloat) G_PI * 0.5f);
	add_shape (world, LRG_PRIMITIVE_PLANE, sheet, 0.0f, 0.0f, 0.0f, 1.4f, 1.0f, 2.6f, (gfloat) G_PI * -0.5f);
	add_shape (world, LRG_PRIMITIVE_UV_SPHERE, solid, 1.6f, 0.0f, 0.0f, 1.4f, 1.4f, 1.4f, 0.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, solid, -1.5f, 0.6f, -0.7f, 0.5f, 0.5f, 0.2f, 0.0f);
	if (kind == LRG_LIGHT3D_DIRECTIONAL)
		add_light (world, lights, kind, 0, 0, 0, 0.0f, 0.0f, 1.0f, 1.0f, TRUE);
	else
		add_light (world, lights, kind, -0.75f, 0.0f, -3.0f, 0.0f, 0.0f, 1.0f, 2.5f, TRUE);
	return world;
}

static void
check_sheet (LrgLight3DKind kind)
{
	g_autoptr(GPtrArray)          lights = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	g_autoptr(LrgMaterial)        sheet = new_material (0.7f, 0.7f, 0.7f);
	g_autoptr(LrgMaterial)        solid = new_material (0.7f, 0.7f, 0.7f);
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgCamera3D)        cam = new_camera (0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f);
	LrgShadowRenderer            *shadows = lrg_world3d_renderer_get_shadow_renderer (r);
	GrlColor                      black = { 0, 0, 0, 255 };
	g_autofree guint8            *opaque = NULL;
	g_autofree guint8            *zero = NULL;
	g_autofree guint8            *thin = NULL;
	const gint                    left = 45, right = 100, ball = 158, low = 95, high = 53, mid = 75;

	lrg_material_set_double_sided (sheet, TRUE);
	world = sheet_world (lights, sheet, solid, kind);
	lrg_world3d_renderer_set_flags (r, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_SHADOWS);
	lrg_world3d_renderer_set_background (r, &black);
	lrg_world3d_renderer_set_ambient (r, &black);
	lrg_world3d_renderer_set_fallback_sun (r, FALSE);
	lrg_shadow_renderer_set_strength (shadows, 1.0f);
	lrg_shadow_renderer_set_points (shadows, 256, 1, 0.0f);
	lrg_shadow_renderer_set_spots (shadows, 512, 1, 0.0f);

	opaque = render_pixels (r, world, cam, W, H);

	/* 0 is exactly the opaque picture, whatever the colour */
	lrg_material_set_translucency (sheet, 0.0f);
	lrg_material_set_translucency_color (sheet, 0.2f, 1.0f, 0.4f);
	lrg_material_set_translucency (solid, 0.0f);
	zero = render_pixels (r, world, cam, W, H);
	g_assert_cmpmem (opaque, W * H * 4, zero, W * H * 4);

	lrg_material_set_translucency (sheet, 0.8f);
	lrg_material_set_translucency (solid, 0.8f);
	lrg_material_set_translucency_color (sheet, 1.0f, 1.0f, 1.0f);
	thin = render_pixels (r, world, cam, W, H);
	g_test_message ("sheets %.1f -> %.1f, %.1f -> %.1f; shaded %.1f; ball %.1f -> %.1f",
	                luma (opaque, W, left, low, 2), luma (thin, W, left, low, 2), luma (opaque, W, right, low, 2),
	                luma (thin, W, right, low, 2), luma (thin, W, left, high, 1), luma (opaque, W, ball, mid, 2),
	                luma (thin, W, ball, mid, 2));

	/* the light comes through, equally whichever way the normals point */
	g_assert_cmpfloat (luma (opaque, W, left, low, 2), <, 5.0f);
	g_assert_cmpfloat (luma (thin, W, left, low, 2), >, 40.0f);
	g_assert_cmpfloat (ABS (luma (thin, W, left, low, 2) - luma (thin, W, right, low, 2)), <, 6.0f);
	/* the block behind the sheet shades it */
	g_assert_cmpfloat (luma (thin, W, left, high, 1), <, 5.0f);
	/* a solid body stays dark on its far side */
	g_assert_cmpfloat (luma (thin, W, ball, mid, 2), <, 5.0f);

	/* the tint: green light only */
	{
		g_autofree guint8 *tinted = NULL;
		const guint8      *p;

		lrg_material_set_translucency_color (sheet, 0.0f, 1.0f, 0.0f);
		tinted = render_pixels (r, world, cam, W, H);
		p = tinted + (low * W + right) * 4;
		g_assert_cmpuint (p[1], >, 40);
		g_assert_cmpuint (p[0], <, 5);
		g_assert_cmpuint (p[2], <, 5);
	}
	lrg_world3d_renderer_release (r);
}

static void
test_translucency_sun (void)
{
	SKIP_WITHOUT_GPU ();
	check_sheet (LRG_LIGHT3D_DIRECTIONAL);
}

static void
test_translucency_point (void)
{
	SKIP_WITHOUT_GPU ();
	check_sheet (LRG_LIGHT3D_POINT);
}

static void
test_translucency_spot (void)
{
	SKIP_WITHOUT_GPU ();
	check_sheet (LRG_LIGHT3D_SPOT);
}

/* A drawn translucent item must not make the next plain one translucent,
 * and light it reflects is light it does not let through. */
static void
test_translucency_state (void)
{
	g_autoptr(GPtrArray)          lights = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgCamera3D)        cam = NULL;
	g_autoptr(LrgMaterial)        thin = NULL;
	GrlColor                      black = { 0, 0, 0, 255 };
	g_autofree guint8            *before = NULL;
	g_autofree guint8            *after = NULL;

	SKIP_WITHOUT_GPU ();

	r = lrg_world3d_renderer_new ();
	world = lrg_world3d_new ();
	cam = new_camera (0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f);
	thin = new_material (1.0f, 1.0f, 1.0f);
	lrg_material_set_double_sided (thin, TRUE);
	/* front to back: the translucent one is drawn first */
	add_shape (world, LRG_PRIMITIVE_PLANE, thin, -1.0f, 0.0f, 0.5f, 1.4f, 1.0f, 2.0f, (gfloat) G_PI * 0.5f);
	add_shape (world, LRG_PRIMITIVE_PLANE, NULL, 1.0f, 0.0f, 0.0f, 1.4f, 1.0f, 2.0f, (gfloat) G_PI * 0.5f);
	add_light (world, lights, LRG_LIGHT3D_DIRECTIONAL, 0, 0, 0, 0.0f, 0.0f, -1.0f, 0.5f, FALSE);
	lrg_world3d_renderer_set_flags (r, LRG_WORLD3D_RENDER_FLAG_CLEAR);
	lrg_world3d_renderer_set_background (r, &black);
	lrg_world3d_renderer_set_ambient (r, &black);

	before = render_pixels (r, world, cam, W, H);
	lrg_material_set_translucency (thin, 1.0f);
	after = render_pixels (r, world, cam, W, H);
	g_test_message ("lit side %.1f -> %.1f, plain %.1f -> %.1f", luma (before, W, 60, 75, 2), luma (after, W, 60, 75, 2),
	                luma (before, W, 135, 75, 2), luma (after, W, 135, 75, 2));
	g_assert_cmpfloat (luma (before, W, 60, 75, 2), >, 60.0f);
	g_assert_cmpfloat (luma (after, W, 60, 75, 2), <, luma (before, W, 60, 75, 2) * 0.7f);
	g_assert_cmpfloat (luma (before, W, 135, 75, 2), >, 60.0f);
	g_assert_cmpfloat (luma (after, W, 135, 75, 2), ==, luma (before, W, 135, 75, 2));
	lrg_world3d_renderer_release (r);
}

/* ==========================================================================
 * Water
 * ========================================================================== */

static void
test_water_options (void)
{
	g_autoptr(LrgWaterSurface)   w = lrg_water_surface_new ();
	g_autoptr(LrgWaterComponent) wc = lrg_water_component_new ();
	g_autoptr(LrgEnvironment)    env = lrg_environment_new ();
	gfloat                       a, b, c;
	gboolean                     marched;

	/* everything is off in a new surface */
	g_assert_cmpuint (lrg_water_surface_get_n_extra_waves (w), ==, 0);
	g_assert_null (lrg_water_surface_get_environment (w));
	g_assert_cmpfloat (lrg_water_surface_get_environment_reflection (w), ==, 0.0f);
	g_assert_cmpfloat (lrg_water_surface_get_roughness (w), ==, 0.0f);
	lrg_water_surface_get_ripples (w, &a, NULL, NULL);
	g_assert_cmpfloat (a, ==, 0.0f);
	lrg_water_surface_get_absorption (w, &a, &b, &c);
	g_assert_cmpfloat (a + b + c, ==, 0.0f);
	g_assert_cmpint (lrg_water_surface_get_reflection (w), ==, LRG_WATER_REFLECTION_SIMPLE);
	g_assert_false (lrg_water_surface_has_scene_depth (w));

	/* values are cleaned */
	lrg_water_surface_set_environment (w, env);
	g_assert_true (lrg_water_surface_get_environment (w) == env);
	lrg_water_surface_set_environment_reflection (w, 3.0f);
	g_assert_cmpfloat (lrg_water_surface_get_environment_reflection (w), ==, 1.0f);
	lrg_water_surface_set_roughness (w, NAN);
	g_assert_cmpfloat (lrg_water_surface_get_roughness (w), ==, 0.0f);
	lrg_water_surface_set_ripples (w, 0.5f, -1.0f, 2.0f);
	lrg_water_surface_get_ripples (w, &a, &b, &c);
	g_assert_cmpfloat (a, ==, 0.5f);
	g_assert_cmpfloat (b, ==, 4.0f);   /* a bad size keeps the old one */
	g_assert_cmpfloat (c, ==, 2.0f);
	lrg_water_surface_set_absorption (w, -1.0f, 0.5f, 0.25f);
	lrg_water_surface_get_absorption (w, &a, &b, &c);
	g_assert_cmpfloat (a, ==, 0.0f);
	g_assert_cmpfloat (b, ==, 0.5f);

	/* nothing draws without a window, and nothing crashes */
	if (!gpu_ready)
	{
		g_assert_true (lrg_water_surface_add_grid (w, 0, 0, 1, 1, 0, 1, 1, NULL, NULL, NULL));
		g_assert_false (lrg_water_surface_draw_depth (w, 0.0f));
	}

	/* the component's properties are the surface's */
	g_object_set (wc, "environment-reflection", 0.75f, "roughness", 0.1f, "ripple-strength", 0.2f, "ripple-size", 6.0f,
	              "ripple-speed", 0.5f, "absorption-g", 0.3f, "marched-reflection", TRUE, NULL);
	g_assert_cmpfloat (lrg_water_surface_get_environment_reflection (lrg_water_component_get_surface (wc)), ==, 0.75f);
	lrg_water_surface_get_ripples (lrg_water_component_get_surface (wc), &a, &b, &c);
	g_assert_cmpfloat (a, ==, 0.2f);
	g_assert_cmpfloat (b, ==, 6.0f);
	g_assert_cmpfloat (c, ==, 0.5f);
	g_object_get (wc, "absorption-g", &a, "absorption-r", &b, "marched-reflection", &marched, NULL);
	g_assert_cmpfloat (a, ==, 0.3f);
	g_assert_cmpfloat (b, ==, 0.0f);
	g_assert_true (marched);
	/* and a rebuild keeps them */
	g_assert_true (lrg_water_component_rebuild (wc));
	g_assert_cmpfloat (lrg_water_surface_get_roughness (lrg_water_component_get_surface (wc)), ==, 0.1f);
}

static void
test_water_extra_waves (void)
{
	g_autoptr(LrgWaterSurface) w = lrg_water_surface_new ();
	g_autoptr(LrgWaterSurface) again = lrg_water_surface_new ();
	g_autoptr(LrgWaterSurface) shifted = lrg_water_surface_new ();
	LrgWaterWave               waves[LRG_WATER_SURFACE_MAX_EXTRA_WAVES + 5];
	LrgWaterWave               got;
	gfloat                     before[3], off[3], n[3], base;
	guint                      i;

	base = lrg_water_surface_get_max_height (w);
	lrg_water_surface_evaluate (w, 2.0f, 3.0f, 1.0f, before, NULL);
	for (i = 0; i < G_N_ELEMENTS (waves); i++)
	{
		waves[i].direction[0] = 0.0f;
		waves[i].direction[1] = 2.0f;
		waves[i].amplitude = 0.01f;
		waves[i].wavelength = 1.0f + (gfloat) i;
		waves[i].speed = 1.0f;
		waves[i].steepness = 0.5f;
	}
	/* as many as fit, cleaned like the others, on top of the first four */
	lrg_water_surface_set_extra_waves (w, waves, G_N_ELEMENTS (waves));
	g_assert_cmpuint (lrg_water_surface_get_n_extra_waves (w), ==, LRG_WATER_SURFACE_MAX_EXTRA_WAVES);
	g_assert_cmpuint (lrg_water_surface_get_wave_count (w), ==, 3);
	g_assert_true (lrg_water_surface_get_extra_wave (w, 1, &got));
	g_assert_cmpfloat (got.direction[1], ==, 1.0f);
	g_assert_false (lrg_water_surface_get_extra_wave (w, LRG_WATER_SURFACE_MAX_EXTRA_WAVES, &got));
	g_assert_cmpfloat_with_epsilon (lrg_water_surface_get_max_height (w), base + 0.28f, 1e-4f);
	lrg_water_surface_evaluate (w, 2.0f, 3.0f, 1.0f, off, NULL);
	g_assert_cmpfloat (fabsf (off[1] - before[1]), >, 1e-4f);

	/* none again is the old surface exactly */
	lrg_water_surface_set_extra_waves (w, NULL, 0);
	lrg_water_surface_evaluate (w, 2.0f, 3.0f, 1.0f, off, NULL);
	g_assert_cmpfloat (off[0], ==, before[0]);
	g_assert_cmpfloat (off[1], ==, before[1]);

	/* a generated sea: its height, its speeds, and the same twice */
	lrg_water_surface_generate_waves (w, 5, 20, 1.0f, 0.0f, 0.5f, 0.5f, 8.0f, 0.4f, 0.7f);
	lrg_water_surface_generate_waves (again, 5, 20, 1.0f, 0.0f, 0.5f, 0.5f, 8.0f, 0.4f, 0.7f);
	lrg_water_surface_generate_waves (shifted, 5, 20, 1.0f, 0.0f, 0.5f, 0.5f, 8.0f, 0.4f, 0.7f);
	lrg_water_surface_set_origin (shifted, 500.0, -300.0);
	g_assert_cmpuint (lrg_water_surface_get_wave_count (w), ==, 4);
	g_assert_cmpuint (lrg_water_surface_get_n_extra_waves (w), ==, 16);
	g_assert_cmpfloat_with_epsilon (lrg_water_surface_get_max_height (w), 0.4f, 1e-4f);
	for (i = 0; i < 16; i++)
	{
		g_assert_true (lrg_water_surface_get_extra_wave (w, i, &got));
		g_assert_cmpfloat (got.wavelength, >=, 0.499f);
		g_assert_cmpfloat (got.wavelength, <=, 8.001f);
		g_assert_cmpfloat_with_epsilon (got.speed, sqrtf (9.81f * got.wavelength / (gfloat) (2.0 * G_PI)), 1e-4f);
		g_assert_cmpfloat (got.direction[0], >, -0.01f);   /* within 90 degrees of the wind */
	}
	for (i = 0; i < 40; i++)
	{
		gfloat x = (gfloat) i * 0.7f, z = (gfloat) i * -0.4f, other[3], on[3];

		lrg_water_surface_evaluate (w, x, z, 2.0f, off, n);
		lrg_water_surface_evaluate (again, x, z, 2.0f, other, on);
		g_assert_cmpfloat (off[1], ==, other[1]);
		g_assert_cmpfloat (fabsf (off[1]), <=, 0.4001f);
		g_assert_cmpfloat (n[1], >, 0.0f);     /* never folds over */
		lrg_water_surface_evaluate (w, x + 500.0f, z - 300.0f, 2.0f, off, NULL);
		lrg_water_surface_evaluate (shifted, x, z, 2.0f, other, NULL);
		g_assert_cmpfloat_with_epsilon (off[1], other[1], 3e-3f);
	}
}

static void
test_water_ripple_image (void)
{
	g_autoptr(GrlImage) image = lrg_water_surface_new_ripple_image (64, 3);
	g_autoptr(GrlImage) same = lrg_water_surface_new_ripple_image (64, 3);
	g_autoptr(GrlImage) other = lrg_water_surface_new_ripple_image (64, 4);
	const guint8       *p, *q;
	gsize               size = 0;
	gint                inner = 0, seam = 0, i, k;
	gdouble             mean[2] = { 0.0, 0.0 };

	g_assert_cmpint (grl_image_get_width (image), ==, 64);
	p = grl_image_get_pixels (image, &size);
	g_assert_cmpuint (size, ==, 64 * 64 * 4);
	g_assert_cmpmem (p, size, grl_image_get_pixels (same, NULL), size);
	q = grl_image_get_pixels (other, NULL);
	g_assert_cmpint (memcmp (p, q, size), !=, 0);

	/* it repeats: the step over the edge is like any other step */
	for (i = 0; i < 64; i++)
		for (k = 0; k < 2; k++)
		{
			inner = MAX (inner, ABS (p[(i * 64 + 31) * 4 + k] - p[(i * 64 + 32) * 4 + k]));
			seam = MAX (seam, ABS (p[(i * 64 + 63) * 4 + k] - p[(i * 64) * 4 + k]));
			inner = MAX (inner, ABS (p[(31 * 64 + i) * 4 + k] - p[(32 * 64 + i) * 4 + k]));
			seam = MAX (seam, ABS (p[(63 * 64 + i) * 4 + k] - p[i * 4 + k]));
		}
	g_test_message ("largest step inside %d, over the edge %d", inner, seam);
	g_assert_cmpint (seam, >, 0);
	g_assert_cmpint (seam, <, inner * 2 + 8);

	/* slopes average to level water, and blue is half their square */
	for (i = 0; i < 64 * 64; i++)
	{
		gfloat sx = (gfloat) p[i * 4] / 127.5f - 1.0f, sz = (gfloat) p[i * 4 + 1] / 127.5f - 1.0f;

		mean[0] += sx;
		mean[1] += sz;
		g_assert_cmpfloat_with_epsilon ((gfloat) p[i * 4 + 2] / 255.0f, 0.5f * (sx * sx + sz * sz), 0.012f);
	}
	g_assert_cmpfloat (fabs (mean[0] / 4096.0), <, 0.02);
	g_assert_cmpfloat (fabs (mean[1] / 4096.0), <, 0.02);
}

/* A pond: a pale bed that slopes away, a red post at the back, water
 * through the component and an evenly coloured environment. */
typedef struct
{
	LrgWorld3DRenderer *r;
	LrgWorld3D         *world;
	LrgCamera3D        *cam;
	LrgEnvironment     *env;
	LrgWaterComponent  *water;
	GPtrArray          *lights;
} Pond;

static void
pond_init (Pond *p)
{
	g_autoptr(LrgMaterial) bed = new_material (0.9f, 0.9f, 0.9f);
	g_autoptr(LrgMaterial) post = new_material (0.9f, 0.05f, 0.05f);
	g_autoptr(LrgEntity3D) e = lrg_entity3d_new_with_name ("water");
	const gfloat           sky[3] = { 0.1f, 0.7f, 0.2f };
	LrgWaterBody          *body;

	/* the post glows: its front is away from the sun */
	lrg_material_set_emission_color (post, 1.0f, 0.0f, 0.0f);
	lrg_material_set_emission_strength (post, 0.9f);

	p->lights = g_ptr_array_new_with_free_func (g_object_unref);
	p->r = lrg_world3d_renderer_new ();
	p->world = lrg_world3d_new ();
	p->cam = new_camera (0.0f, 1.6f, 5.0f, 0.0f, 0.0f, 0.0f);
	add_shape (p->world, LRG_PRIMITIVE_PLANE, bed, 0.0f, -1.5f, -2.0f, 60.0f, 1.0f, 30.0f, 0.25f);
	add_shape (p->world, LRG_PRIMITIVE_CUBE, post, 0.0f, 0.5f, -3.0f, 1.0f, 4.0f, 0.5f, 0.0f);
	add_light (p->world, p->lights, LRG_LIGHT3D_DIRECTIONAL, 0, 0, 0, -0.9f, -0.5f, 0.2f, 1.0f, FALSE);

	p->env = lrg_environment_new ();
	lrg_environment_set_sky_source (p->env, LRG_ENVIRONMENT_SKY_COLOR);
	lrg_environment_set_sky_color (p->env, sky);
	lrg_world3d_renderer_set_environment (p->r, p->env);
	p->water = lrg_water_component_new ();
	body = lrg_water_component_get_body (p->water);
	lrg_water_body_set_size (body, 60.0f, 30.0f);
	lrg_water_body_set_wave_scale (body, 0.0f);
	lrg_entity3d_add_component (e, LRG_COMPONENT (p->water));
	lrg_world3d_add_entity (p->world, e);
}

static void
pond_clear (Pond *p)
{
	lrg_water_surface_release_gpu (lrg_water_component_get_surface (p->water));
	lrg_world3d_renderer_release (p->r);
	g_clear_object (&p->water);
	g_clear_object (&p->env);
	g_clear_object (&p->cam);
	g_clear_object (&p->world);
	g_clear_object (&p->r);
	g_clear_pointer (&p->lights, g_ptr_array_unref);
}

static void
test_water_first_frame (void)
{
	Pond               p;
	g_autofree guint8 *first = NULL;
	g_autofree guint8 *second = NULL;

	SKIP_WITHOUT_GPU ();

	/* the frame that creates the scene copy draws the water too, into the
	 * target and not into the window */
	pond_init (&p);
	first = render_pixels (p.r, p.world, p.cam, W, H);
	second = render_pixels (p.r, p.world, p.cam, W, H);
	g_assert_cmpmem (first, W * H * 4, second, W * H * 4);
	pond_clear (&p);
}

static void
test_water_defaults (void)
{
	Pond               p;
	g_autofree guint8 *plain = NULL;
	g_autofree guint8 *used = NULL;
	g_autofree guint8 *back = NULL;

	SKIP_WITHOUT_GPU ();

	/* every option on and off again leaves the picture as it was */
	pond_init (&p);
	plain = render_pixels (p.r, p.world, p.cam, W, H);
	g_object_set (p.water, "environment-reflection", 1.0f, "roughness", 0.2f, "ripple-strength", 0.2f, "absorption-r",
	              0.5f, "marched-reflection", TRUE, NULL);
	used = render_pixels (p.r, p.world, p.cam, W, H);
	g_assert_cmpuint (count_diff (plain, used, W * H, 8), >, W * H / 4);
	g_assert_true (lrg_water_surface_has_scene_depth (lrg_water_component_get_surface (p.water)));
	g_object_set (p.water, "environment-reflection", 0.0f, "roughness", 0.0f, "ripple-strength", 0.0f, "absorption-r",
	              0.0f, "marched-reflection", FALSE, NULL);
	back = render_pixels (p.r, p.world, p.cam, W, H);
	g_assert_cmpmem (plain, W * H * 4, back, W * H * 4);
	pond_clear (&p);
}

static void
test_water_rough_then_smooth (void)
{
	Pond               p;
	g_autofree guint8 *before = NULL;
	g_autofree guint8 *rough = NULL;
	g_autofree guint8 *after = NULL;

	SKIP_WITHOUT_GPU ();

	/* the blurred copies of a rough frame must not show up in a smooth one
	 * drawn after it, where far ripples still ask for a blurred look */
	pond_init (&p);
	g_object_set (p.water, "marched-reflection", TRUE, "ripple-strength", 0.5f, "ripple-size", 0.4f, NULL);
	before = render_pixels (p.r, p.world, p.cam, W, H);
	g_object_set (p.water, "roughness", 0.6f, NULL);
	rough = render_pixels (p.r, p.world, p.cam, W, H);
	g_assert_cmpuint (count_diff (before, rough, W * H, 4), >, 100);
	g_object_set (p.water, "roughness", 0.0f, NULL);
	after = render_pixels (p.r, p.world, p.cam, W, H);
	g_assert_cmpmem (before, W * H * 4, after, W * H * 4);
	pond_clear (&p);
}

static void
test_water_linear_output (void)
{
	Pond               p;
	g_autofree guint8 *display = NULL;
	g_autofree guint8 *linear = NULL;
	guint              wrong = 0;
	gint               x, y, k;

	SKIP_WITHOUT_GPU ();

	/* a light set that writes linear colour for a tonemap gets linear
	 * water: the same picture through the 2.2 curve */
	pond_init (&p);
	lrg_world3d_renderer_set_flags (p.r, LRG_WORLD3D_RENDER_FLAG_CLEAR);
	g_object_set (p.water, "environment-reflection", 1.0f, "absorption-r", 0.4f, "absorption-g", 0.1f, "marched-reflection",
	              TRUE, "ripple-strength", 0.0001f, NULL);
	display = render_pixels (p.r, p.world, p.cam, W, H);
	lrg_light_set_set_output_linear (lrg_world3d_renderer_get_light_set (p.r), TRUE);
	linear = render_pixels (p.r, p.world, p.cam, W, H);
	for (y = 110; y < 145; y++)
		for (x = 10; x < W - 10; x++)
			for (k = 0; k < 3; k++)
			{
				gint a = display[(y * W + x) * 4 + k], b = linear[(y * W + x) * 4 + k];

				/* the 8-bit copy of a linear frame is coarse in the dark */
				if (ABS (powf ((gfloat) a / 255.0f, 2.2f) * 255.0f - (gfloat) b) > 4.0f)
					wrong++;
			}
	g_test_message ("%u of %d bytes of the linear water are off", wrong, 35 * (W - 20) * 3);
	g_assert_cmpuint (wrong, <, 35 * (W - 20) * 3 / 100);
	pond_clear (&p);
}

static void
test_water_environment (void)
{
	Pond               p;
	g_autofree guint8 *plain = NULL;
	g_autofree guint8 *green = NULL;
	const guint8      *a, *b;

	SKIP_WITHOUT_GPU ();

	/* far water at a grazing angle: the sky colours, then the green
	 * environment */
	pond_init (&p);
	lrg_water_component_set_capture (p.water, FALSE);
	lrg_camera3d_set_position_xyz (p.cam, 0.0f, 0.35f, 5.0f);
	plain = render_pixels (p.r, p.world, p.cam, W, H);
	g_object_set (p.water, "environment-reflection", 1.0f, NULL);
	green = render_pixels (p.r, p.world, p.cam, W, H);
	a = plain + (85 * W + 20) * 4;
	b = green + (85 * W + 20) * 4;
	g_test_message ("far water %u,%u,%u -> %u,%u,%u", a[0], a[1], a[2], b[0], b[1], b[2]);
	g_assert_cmpint (b[1] - b[2], >, a[1] - a[2] + 25);
	pond_clear (&p);
}

static void
test_water_absorption (void)
{
	Pond               p;
	g_autofree guint8 *clear = NULL;
	g_autofree guint8 *deep = NULL;
	GrlColor           black = { 0, 0, 0, 255 };

	SKIP_WITHOUT_GPU ();

	/* looking down into the pond: the bed slopes, so with a black water
	 * colour the picture darkens where it is deeper */
	pond_init (&p);
	lrg_water_body_set_colors (lrg_water_component_get_body (p.water), &black, &black, NULL);
	lrg_water_component_rebuild (p.water);
	lrg_camera3d_set_position_xyz (p.cam, 0.0f, 6.0f, 3.0f);
	lrg_camera3d_set_target_xyz (p.cam, 0.0f, 0.0f, 2.0f);
	g_object_set (p.water, "absorption-r", 0.0001f, "absorption-g", 0.0001f, "absorption-b", 0.0001f, NULL);
	clear = render_pixels (p.r, p.world, p.cam, W, H);
	g_object_set (p.water, "absorption-r", 0.6f, "absorption-g", 0.6f, "absorption-b", 0.6f, NULL);
	deep = render_pixels (p.r, p.world, p.cam, W, H);
	g_test_message ("clear %.1f / %.1f, absorbed %.1f / %.1f", luma (clear, W, 40, 20, 2), luma (clear, W, 40, 130, 2),
	                luma (deep, W, 40, 20, 2), luma (deep, W, 40, 130, 2));
	/* the bed slopes along the view, so its two ends differ only once
	 * light is lost on the way */
	g_assert_cmpfloat (luma (deep, W, 40, 20, 2), <, luma (clear, W, 40, 20, 2) - 10.0f);
	g_assert_cmpfloat (luma (deep, W, 40, 130, 2), <, luma (clear, W, 40, 130, 2) - 10.0f);
	g_assert_cmpfloat (fabsf (luma (deep, W, 40, 20, 2) - luma (deep, W, 40, 130, 2)), >,
	                   fabsf (luma (clear, W, 40, 20, 2) - luma (clear, W, 40, 130, 2)) + 10.0f);
	pond_clear (&p);
}

static void
test_water_reflection (void)
{
	Pond               p;
	g_autofree guint8 *with_post = NULL;
	g_autofree guint8 *plain = NULL;
	g_autofree guint8 *marched = NULL;
	gfloat             band[2] = { 0.0f, 0.0f };
	gint               y, red = 0;

	SKIP_WITHOUT_GPU ();

	/* the marched reflection finds the post standing in the water */
	pond_init (&p);
	lrg_camera3d_set_position_xyz (p.cam, 0.0f, 0.5f, 5.0f);
	g_object_set (p.water, "environment-reflection", 1.0f, "marched-reflection", TRUE, "ripple-strength", 0.0001f, NULL);
	with_post = render_pixels (p.r, p.world, p.cam, W, H);
	for (y = 90; y < 110; y++)
	{
		const guint8 *px = with_post + (y * W + W / 2) * 4;
		const guint8 *side = with_post + (y * W + 20) * 4;

		if ((gint) px[0] - (gint) side[0] > 20)
			red++;
	}
	g_test_message ("%d of 20 rows below the post are redder than the water beside it", red);
	g_assert_cmpint (red, >, 10);

	/* the plain look into the frame fades out over the outer 8 percent,
	 * which shows as a band there; the marched one has none */
	g_object_set (p.water, "environment-reflection", 0.0f, "marched-reflection", FALSE, NULL);
	plain = render_pixels (p.r, p.world, p.cam, W, H);
	g_object_set (p.water, "marched-reflection", TRUE, NULL);
	marched = render_pixels (p.r, p.world, p.cam, W, H);
	for (y = 80; y < 100; y++)
	{
		band[0] = MAX (band[0], fabsf (luma (plain, W, 2, y, 1) - luma (plain, W, 18, y, 1)));
		band[1] = MAX (band[1], fabsf (luma (marched, W, 2, y, 1) - luma (marched, W, 18, y, 1)));
	}
	g_test_message ("across the side of the picture: %.1f plain, %.1f marched", band[0], band[1]);
	g_assert_cmpfloat (band[1], <, 6.0f);
	g_assert_cmpfloat (band[1], <, band[0] * 0.5f);
	pond_clear (&p);
}

/* ==========================================================================
 * Depth of field
 * ========================================================================== */

static void
test_dof_lens (void)
{
	g_autoptr(LrgDepthOfField) dof = lrg_depth_of_field_new ();
	gfloat                     f, expect, near, far;
	guint                      blades;

	g_assert_cmpint (lrg_post_effect_get_priority (LRG_POST_EFFECT (dof)), ==, LRG_DEPTH_OF_FIELD_PRIORITY);
	g_assert_cmpstr (lrg_post_effect_get_name (LRG_POST_EFFECT (dof)), ==, "depth-of-field");
	g_assert_true (lrg_post_effect_wants_depth (LRG_POST_EFFECT (dof)));
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), FALSE);
	g_assert_false (lrg_post_effect_wants_depth (LRG_POST_EFFECT (dof)));

	/* the thin lens by hand: 50 mm at f/2 on a 24 mm sensor, focused at
	 * 2 m, a point at 4 m, 1000 pixels tall */
	lrg_depth_of_field_set_focus_distance (dof, 2.0f);
	lrg_depth_of_field_set_aperture (dof, 2.0f);
	f = 0.05f;
	expect = 0.5f * (f / 2.0f) * (f / (2.0f - f)) * (4.0f - 2.0f) / 4.0f / 0.024f * 1000.0f;
	far = lrg_depth_of_field_get_coc (dof, 4.0f, 2.0f * atanf (0.012f / f) * 180.0f / (gfloat) G_PI, 1000);
	g_assert_cmpfloat_with_epsilon (far, expect, 0.01f);

	/* sharp at the focus, negative in front, limited, scaled by strength */
	g_assert_cmpfloat (lrg_depth_of_field_get_coc (dof, 2.0f, 27.0f, 1000), ==, 0.0f);
	near = lrg_depth_of_field_get_coc (dof, 1.5f, 27.0f, 1000);
	g_assert_cmpfloat (near, <, 0.0f);
	lrg_depth_of_field_set_strength (dof, 0.5f);
	g_assert_cmpfloat_with_epsilon (lrg_depth_of_field_get_coc (dof, 1.5f, 27.0f, 1000), near * 0.5f, 1e-3f);
	lrg_depth_of_field_set_strength (dof, 100.0f);
	lrg_depth_of_field_set_max_blur (dof, 10.8f);
	g_assert_cmpfloat_with_epsilon (lrg_depth_of_field_get_coc (dof, 0.1f, 27.0f, 1000), -10.0f, 1e-3f);

	/* the sharp range moves where the blur starts */
	lrg_depth_of_field_set_strength (dof, 1.0f);
	lrg_depth_of_field_set_focus_range (dof, 0.5f);
	g_assert_cmpfloat (lrg_depth_of_field_get_coc (dof, 2.5f, 27.0f, 1000), ==, 0.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_coc (dof, 1.5f, 27.0f, 1000), ==, 0.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_coc (dof, 3.0f, 27.0f, 1000), >, 0.0f);

	lrg_depth_of_field_set_blades (dof, 2, 0.0f, 0.0f);
	lrg_depth_of_field_get_blades (dof, &blades, NULL, NULL);
	g_assert_cmpuint (blades, ==, 0);
	lrg_depth_of_field_set_blades (dof, 60, 0.0f, 0.0f);
	lrg_depth_of_field_get_blades (dof, &blades, NULL, NULL);
	g_assert_cmpuint (blades, ==, 16);

	/* a post stack knows it by name */
	g_assert_cmpuint (lrg_post_stack_lookup_effect_type ("depth-of-field"), ==, LRG_TYPE_DEPTH_OF_FIELD);
}

/* Three upright slabs across the picture: a near one on the left, one at
 * the focus in the middle and white bars far behind. */
typedef struct
{
	LrgWorld3DRenderer *r;
	LrgWorld3D         *world;
	LrgCamera3D        *cam;
	LrgPostProcessor   *post;
	LrgDepthOfField    *dof;
} Shelf;

static LrgMaterial *
glow (gfloat r,
      gfloat g,
      gfloat b,
      gfloat strength)
{
	LrgMaterial *m = new_material (0.0f, 0.0f, 0.0f);

	lrg_material_set_roughness (m, 1.0f);
	lrg_material_set_emission_color (m, r, g, b);
	lrg_material_set_emission_strength (m, strength);
	return m;
}

static void
shelf_init (Shelf *s)
{
	g_autoptr(LrgMaterial) red = glow (1.0f, 0.0f, 0.0f, 0.8f);
	g_autoptr(LrgMaterial) green = glow (0.0f, 1.0f, 0.0f, 0.8f);
	g_autoptr(LrgMaterial) blue = glow (0.0f, 0.0f, 1.0f, 0.8f);
	GrlColor               black = { 0, 0, 0, 255 };

	s->r = lrg_world3d_renderer_new ();
	s->world = lrg_world3d_new ();
	s->cam = new_camera (0.0f, 0.0f, 4.0f, 0.0f, 0.0f, 0.0f);
	add_shape (s->world, LRG_PRIMITIVE_CUBE, red, -0.7f, 0.0f, 2.0f, 0.5f, 3.0f, 0.02f, 0.0f);
	add_shape (s->world, LRG_PRIMITIVE_CUBE, green, 0.45f, 0.0f, 0.0f, 0.9f, 0.9f, 0.02f, 0.0f);
	add_shape (s->world, LRG_PRIMITIVE_CUBE, blue, 0.0f, 0.0f, -12.0f, 60.0f, 60.0f, 0.02f, 0.0f);
	lrg_world3d_renderer_set_background (s->r, &black);
	lrg_world3d_renderer_set_ambient (s->r, &black);
	lrg_world3d_renderer_set_fallback_sun (s->r, FALSE);
	s->post = lrg_post_processor_new (W, H);
	s->dof = lrg_depth_of_field_new ();
	lrg_post_processor_add_effect (s->post, LRG_POST_EFFECT (s->dof));
	lrg_depth_of_field_set_focus_distance (s->dof, 4.0f);
	lrg_depth_of_field_set_aperture (s->dof, 1.4f);
	lrg_depth_of_field_set_strength (s->dof, 4.0f);
	lrg_depth_of_field_set_max_blur (s->dof, 60.0f);
	lrg_world3d_renderer_set_post_processor (s->r, s->post);
	lrg_world3d_renderer_set_flags (s->r, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_POST);
}

static void
shelf_clear (Shelf *s)
{
	lrg_world3d_renderer_release (s->r);
	lrg_post_processor_release (s->post);
	g_clear_object (&s->dof);
	g_clear_object (&s->post);
	g_clear_object (&s->cam);
	g_clear_object (&s->world);
	g_clear_object (&s->r);
}

static void
test_dof_layers (void)
{
	Shelf              s;
	g_autofree guint8 *sharp = NULL;
	g_autofree guint8 *off = NULL;
	g_autofree guint8 *blurred = NULL;
	gint               x, y = H / 2, edge = 0, spread = 0, halo = 0, soft = 0;

	SKIP_WITHOUT_GPU ();

	shelf_init (&s);
	/* disabled, and enabled at no strength: the chain's plain picture */
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (s.dof), FALSE);
	sharp = render_pixels (s.r, s.world, s.cam, W, H);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (s.dof), TRUE);
	lrg_depth_of_field_set_strength (s.dof, 0.0f);
	off = render_pixels (s.r, s.world, s.cam, W, H);
	g_assert_cmpmem (sharp, W * H * 4, off, W * H * 4);

	lrg_depth_of_field_set_strength (s.dof, 4.0f);
	blurred = render_pixels (s.r, s.world, s.cam, W, H);

	/* what is in focus stays as it is, up to its very edge, and leaves no
	 * glow of its own on the blurred wall behind it */
	for (y = 20; y < H - 20; y++)
		for (x = W / 2; x < W; x++)
		{
			const guint8 *a = sharp + (y * W + x) * 4, *b = blurred + (y * W + x) * 4;

			if (a[1] > 60 && a[2] < 20 && ABS ((gint) a[1] - (gint) b[1]) > 12)
				edge++;
			if (a[1] < 20 && a[2] > 60 && b[1] > 24)
				halo++;
		}
	g_test_message ("%d pixels of the sharp slab changed, %d of the wall took its colour", edge, halo);
	g_assert_cmpint (edge, <, 12);
	g_assert_cmpint (halo, <, 12);

	/* the near slab spreads past its outline and lets the wall show inside */
	y = H / 2;
	for (x = 0; x < W / 2; x++)
	{
		const guint8 *a = sharp + (y * W + x) * 4, *b = blurred + (y * W + x) * 4;

		if (a[0] < 20 && b[0] > 24)
			spread++;
		if (a[0] > 60 && b[2] > 24)
			soft++;
	}
	g_test_message ("near slab: %d pixels outside its outline, %d softened inside", spread, soft);
	g_assert_cmpint (spread, >, 4);
	g_assert_cmpint (soft, >, 2);
	shelf_clear (&s);
}

/* The area, and the extent along two directions, of the one bright spot. */
static void
measure_spot (const guint8 *px,
              gint          w,
              gint          h,
              gint         *area,
              gint         *width,
              gint         *height)
{
	gint x, y, x0 = w, x1 = -1, y0 = h, y1 = -1;

	*area = 0;
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			if (px[((gsize) y * w + x) * 4] > 40)
			{
				(*area)++;
				x0 = MIN (x0, x);
				x1 = MAX (x1, x);
				y0 = MIN (y0, y);
				y1 = MAX (y1, y);
			}
	*width = x1 - x0 + 1;
	*height = y1 - y0 + 1;
}

static void
test_dof_bokeh (void)
{
	g_autoptr(LrgMaterial) lamp = NULL;
	Shelf                  s;
	g_autofree guint8     *point = NULL;
	g_autofree guint8     *round = NULL;
	g_autofree guint8     *square = NULL;
	gint                   area, w, h, area0, area4;

	SKIP_WITHOUT_GPU ();

	shelf_init (&s);
	g_clear_object (&s.world);
	s.world = lrg_world3d_new ();
	lamp = glow (1.0f, 1.0f, 1.0f, 60.0f);
	add_shape (s.world, LRG_PRIMITIVE_UV_SPHERE, lamp, 0.0f, 0.0f, -12.0f, 0.3f, 0.3f, 0.3f, 0.0f);
	lrg_post_processor_set_quality (s.post, LRG_POST_QUALITY_ULTRA);
	lrg_depth_of_field_set_max_blur (s.dof, 128.0f);
	lrg_depth_of_field_set_strength (s.dof, 40.0f);

	lrg_post_effect_set_enabled (LRG_POST_EFFECT (s.dof), FALSE);
	point = render_pixels (s.r, s.world, s.cam, 2 * W, 2 * H);
	measure_spot (point, 2 * W, 2 * H, &area0, &w, &h);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (s.dof), TRUE);

	/* a small lamp out of focus is a disc as wide as it is high */
	round = render_pixels (s.r, s.world, s.cam, 2 * W, 2 * H);
	measure_spot (round, 2 * W, 2 * H, &area, &w, &h);
	g_test_message ("lamp %d px, round %d px in %d x %d", area0, area, w, h);
	g_assert_cmpint (area, >, area0 * 4);
	g_assert_cmpint (ABS (w - h), <=, 3);
	g_assert_cmpfloat ((gfloat) area / (gfloat) (w * h), <, 0.86f);    /* pi / 4 = 0.785 */
	g_assert_cmpfloat ((gfloat) area / (gfloat) (w * h), >, 0.70f);

	/* four blades: the square inside that disc, standing on a corner */
	lrg_depth_of_field_set_blades (s.dof, 4, 0.0f, 0.0f);
	square = render_pixels (s.r, s.world, s.cam, 2 * W, 2 * H);
	measure_spot (square, 2 * W, 2 * H, &area4, &w, &h);
	g_test_message ("four blades %d px in %d x %d", area4, w, h);
	g_assert_cmpint (area4, <, area * 4 / 5);
	g_assert_cmpfloat ((gfloat) area4 / (gfloat) (w * h), <, 0.68f);   /* a diamond fills half its box */
	shelf_clear (&s);
}

/* Focus on the bed of a pond, seen from above: with the water in the
 * depth the picture is as blurred as the surface is, without it sharp. */
static void
test_dof_sees_water (void)
{
	Pond                        p;
	g_autoptr(LrgPostProcessor) post = NULL;
	g_autoptr(LrgDepthOfField)  dof = NULL;
	g_autoptr(LrgMaterial)      stripe = NULL;
	g_autofree guint8          *sharp = NULL;
	g_autofree guint8          *wet = NULL;
	g_autofree guint8          *dry = NULL;
	gint                        k;
	guint                       wet_diff, dry_diff;

	SKIP_WITHOUT_GPU ();

	pond_init (&p);
	stripe = new_material (0.02f, 0.02f, 0.02f);
	for (k = 0; k < 9; k++)
		add_shape (p.world, LRG_PRIMITIVE_CUBE, stripe, -2.0f + 0.5f * (gfloat) k, -2.98f, 1.0f, 0.2f, 0.02f, 8.0f, 0.0f);
	{
		g_autoptr(LrgMaterial) floor = new_material (0.9f, 0.9f, 0.9f);

		add_shape (p.world, LRG_PRIMITIVE_PLANE, floor, 0.0f, -3.0f, 1.0f, 40.0f, 1.0f, 40.0f, 0.0f);
	}
	lrg_camera3d_set_position_xyz (p.cam, 0.0f, 2.0f, 2.01f);
	lrg_camera3d_set_target_xyz (p.cam, 0.0f, 0.0f, 2.0f);
	post = lrg_post_processor_new (W, H);
	dof = lrg_depth_of_field_new ();
	lrg_post_processor_add_effect (post, LRG_POST_EFFECT (dof));
	lrg_depth_of_field_set_focus_distance (dof, 2.0f);
	lrg_depth_of_field_set_focus_range (dof, 0.3f);
	lrg_depth_of_field_set_aperture (dof, 1.0f);
	lrg_depth_of_field_set_strength (dof, 8.0f);
	lrg_world3d_renderer_set_post_processor (p.r, post);
	lrg_world3d_renderer_set_flags (p.r, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_POST);
	/* clear water with the surface in focus: what is seen through it is
	 * part of the surface's picture and stays sharp */
	lrg_water_body_set_optics (lrg_water_component_get_body (p.water), 1.0f, 0.0f, 0.0f, 1.0f);
	lrg_water_component_rebuild (p.water);

	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), FALSE);
	sharp = render_pixels (p.r, p.world, p.cam, W, H);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), TRUE);
	wet = render_pixels (p.r, p.world, p.cam, W, H);
	wet_diff = count_diff (sharp, wet, W * H, 10);

	/* no water: the bed lies far behind the focus */
	lrg_component_set_enabled (LRG_COMPONENT (p.water), FALSE);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), FALSE);
	g_clear_pointer (&sharp, g_free);
	sharp = render_pixels (p.r, p.world, p.cam, W, H);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), TRUE);
	dry = render_pixels (p.r, p.world, p.cam, W, H);
	dry_diff = count_diff (sharp, dry, W * H, 10);
	g_test_message ("changed by the lens: %u with water, %u without", wet_diff, dry_diff);
	g_assert_cmpuint (wet_diff, <, W * H / 50);
	g_assert_cmpuint (dry_diff, >, W * H / 10);

	lrg_world3d_renderer_set_post_processor (p.r, NULL);
	lrg_post_processor_release (post);
	pond_clear (&p);
}

/* The depth pass of the lens draws blended things again: none of them may
 * leave a colour, whatever is drawn before it. */
static void
test_dof_depth_only (void)
{
	Pond                        p;
	g_autoptr(LrgPostProcessor) post = NULL;
	g_autoptr(LrgDepthOfField)  dof = NULL;
	g_autoptr(LrgMaterial)      pane = NULL;
	g_autofree guint8          *off = NULL;
	g_autofree guint8          *on = NULL;

	SKIP_WITHOUT_GPU ();

	/* a mostly solid pane between the camera and the water: drawn after it */
	pond_init (&p);
	pane = new_material (0.9f, 0.8f, 0.1f);
	lrg_material_set_base_color (pane, 0.9f, 0.8f, 0.1f, 0.8f);
	lrg_material_set_blend_mode (pane, LRG_MATERIAL_BLEND_ALPHA);
	add_shape (p.world, LRG_PRIMITIVE_CUBE, pane, -0.8f, 0.6f, 2.5f, 0.7f, 0.7f, 0.05f, 0.0f);
	post = lrg_post_processor_new (W, H);
	dof = lrg_depth_of_field_new ();
	lrg_post_processor_add_effect (post, LRG_POST_EFFECT (dof));
	/* everything in the sharp range: the lens changes nothing */
	lrg_depth_of_field_set_focus_range (dof, 100000.0f);
	lrg_world3d_renderer_set_post_processor (p.r, post);
	lrg_world3d_renderer_set_flags (p.r, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_POST);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), FALSE);
	off = render_pixels (p.r, p.world, p.cam, W, H);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), TRUE);
	on = render_pixels (p.r, p.world, p.cam, W, H);
	g_assert_cmpuint (count_diff (off, on, W * H, 1), ==, 0);
	lrg_world3d_renderer_set_post_processor (p.r, NULL);
	lrg_post_processor_release (post);
	pond_clear (&p);
}

/* A double-sided blended pane is a surface from behind too: with the pane
 * in focus it stays sharp whichever way it faces. */
static void
test_dof_pane_from_behind (void)
{
	Shelf                  s;
	g_autoptr(LrgMaterial) pane = NULL;
	guint                  changed[2] = { 0, 0 };
	gint                   i, x, y;

	SKIP_WITHOUT_GPU ();

	pane = new_material (0.0f, 0.0f, 0.0f);
	lrg_material_set_base_color (pane, 0.0f, 0.0f, 0.0f, 0.8f);
	lrg_material_set_emission_color (pane, 0.0f, 1.0f, 0.0f);
	lrg_material_set_emission_strength (pane, 0.8f);
	lrg_material_set_blend_mode (pane, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_double_sided (pane, TRUE);
	lrg_material_set_depth_write (pane, FALSE);   /* only the depth pass does */
	for (i = 0; i < 2; i++)
	{
		g_autofree guint8 *sharp = NULL;
		g_autofree guint8 *lens = NULL;

		shelf_init (&s);
		g_clear_object (&s.world);
		s.world = lrg_world3d_new ();
		add_shape (s.world, LRG_PRIMITIVE_PLANE, pane, 0.0f, 0.0f, 0.0f, 1.5f, 1.0f, 1.5f,
		           (gfloat) G_PI * (i == 0 ? 0.5f : -0.5f));
		lrg_post_effect_set_enabled (LRG_POST_EFFECT (s.dof), FALSE);
		sharp = render_pixels (s.r, s.world, s.cam, W, H);
		lrg_post_effect_set_enabled (LRG_POST_EFFECT (s.dof), TRUE);
		lens = render_pixels (s.r, s.world, s.cam, W, H);
		g_assert_cmpuint (sharp[((H / 2) * W + W / 2) * 4 + 1], >, 60);
		for (y = 0; y < H; y++)
			for (x = 0; x < W; x++)
				if (sharp[(y * W + x) * 4 + 1] > 60 &&
				    ABS ((gint) sharp[(y * W + x) * 4 + 1] - (gint) lens[(y * W + x) * 4 + 1]) > 12)
					changed[i]++;
		shelf_clear (&s);
	}
	g_test_message ("pixels of the pane blurred: %u from the front, %u from behind", changed[0], changed[1]);
	g_assert_cmpuint (changed[0], <, 12);
	g_assert_cmpuint (changed[1], <, 12);
}

/* A highlight past what a half float holds stays a disc: no NaN around it. */
static void
test_dof_infinite_light (void)
{
	g_autoptr(LrgMaterial) lamp = NULL;
	Shelf                  s;
	g_autofree guint8     *px = NULL;
	guint                  dark = 0;
	gint                   i;

	SKIP_WITHOUT_GPU ();

	shelf_init (&s);
	lamp = glow (1.0f, 1.0f, 1.0f, 1000.0f);
	add_shape (s.world, LRG_PRIMITIVE_UV_SPHERE, lamp, 0.5f, 2.5f, -11.0f, 0.6f, 0.6f, 0.6f, 0.0f);
	lrg_light_set_set_output_linear (lrg_world3d_renderer_get_light_set (s.r), TRUE);
	px = render_pixels (s.r, s.world, s.cam, W, H);
	/* walls, slabs and lamp all have a bright channel; NaN has none */
	for (i = 0; i < W * H; i++)
		if (MAX (px[i * 4], MAX (px[i * 4 + 1], px[i * 4 + 2])) < 40)
			dark++;
	g_test_message ("%u black pixels around an infinite lamp", dark);
	g_assert_cmpuint (dark, ==, 0);
	shelf_clear (&s);
}

/* ==========================================================================
 * Stills
 * ========================================================================== */

/* The colour bytes of @a that differ from @b by more than @tol. */
static guint
image_diff (GrlImage     *a,
            const guint8 *b,
            gint          tol)
{
	gsize         size = 0;
	const guint8 *p = grl_image_get_pixels (a, &size);

	return count_diff (p, b, size / 4, tol);
}

static void
test_still_errors (void)
{
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgCamera3D)        cam = new_camera (0, 0, 5, 0, 0, 0);
	g_autoptr(GError)             error = NULL;

	g_assert_null (lrg_world3d_renderer_capture_still (r, world, cam, 0, 10, 1, 0, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	/* each side is allowed, the picture is more than an image can hold:
	 * said before anything is rendered */
	g_assert_null (lrg_world3d_renderer_capture_still (r, world, cam, 65536, 65536, 1, 0, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_world3d_renderer_capture_still (r, world, cam, 23171, 23171, 1, 0, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	lrg_world3d_renderer_set_headless (r, TRUE);
	g_assert_null (lrg_world3d_renderer_capture_still (r, world, cam, 10, 10, 1, 0, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED);
	if (gpu_ready)
	{
		g_clear_error (&error);
		lrg_world3d_renderer_set_headless (r, FALSE);
		g_assert_null (lrg_world3d_renderer_capture_still (r, world, NULL, 10, 10, 1, 0, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
	}
}

static void
test_still_capture (void)
{
	Pond                        p;
	g_autoptr(LrgPostProcessor) post = NULL;
	g_autoptr(GrlImage)         one = NULL;
	g_autoptr(GrlImage)         many = NULL;
	g_autoptr(GrlImage)         tiles = NULL;
	g_autoptr(GrlImage)         wide = NULL;
	g_autoptr(GError)           error = NULL;
	g_autofree guint8          *plain = NULL;
	g_autofree guint8          *dry = NULL;
	g_autofree guint8          *again = NULL;
	const guint8               *px;
	gint                        x, levels = 0;

	SKIP_WITHOUT_GPU ();

	pond_init (&p);
	lrg_water_surface_generate_waves (lrg_water_component_get_surface (p.water), 3, 8, 1, 0, 0.5f, 1, 6, 0.1f, 0.5f);
	post = lrg_world3d_renderer_new_preview_post_processor ();
	lrg_world3d_renderer_set_post_processor (p.r, post);
	lrg_world3d_renderer_set_flags (p.r, LRG_WORLD3D_RENDER_FLAGS_DEFAULT | LRG_WORLD3D_RENDER_FLAG_POST);
	plain = render_pixels (p.r, p.world, p.cam, W, H);

	/* one sample in one tile is the ordinary render, with a 64 pixel
	 * window and at any size */
	one = lrg_world3d_renderer_capture_still (p.r, p.world, p.cam, W, H, 1, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (one), ==, W);
	g_assert_cmpint (grl_image_get_height (one), ==, H);
	g_assert_cmpuint (image_diff (one, plain, 0), ==, 0);
	g_assert_cmpuint (((const guint8 *) grl_image_get_pixels (one, NULL))[3], ==, 255);

	/* tiles give the same picture up to a few pixels on edges (another
	 * matrix) and the order of the 8-bit rounding.  Not the reflections
	 * of the captured frame, which end where the tile does. */
	lrg_water_component_set_capture (p.water, FALSE);
	dry = render_pixels (p.r, p.world, p.cam, W, H);
	tiles = lrg_world3d_renderer_capture_still (p.r, p.world, p.cam, W, H, 1, 96, &error);
	g_assert_no_error (error);
	g_test_message ("tiles: %u of %d colour bytes differ by more than 3", image_diff (tiles, dry, 3), W * H * 3);
	g_assert_cmpuint (image_diff (tiles, dry, 3), <, W * H * 3 / 100);
	lrg_water_component_set_capture (p.water, TRUE);

	/* samples smooth the outline of the post: the row crossing it only has
	 * two hard steps with one sample and values between them with many */
	lrg_world3d_renderer_set_post_processor (p.r, NULL);
	g_clear_object (&one);
	one = lrg_world3d_renderer_capture_still (p.r, p.world, p.cam, W, H, 1, 0, &error);
	g_assert_no_error (error);
	many = lrg_world3d_renderer_capture_still (p.r, p.world, p.cam, W, H, 32, 0, &error);
	g_assert_no_error (error);
	{
		const guint8 *a = grl_image_get_pixels (one, NULL), *b = grl_image_get_pixels (many, NULL);
		guint         between[2] = { 0, 0 };
		gint          y;

		for (y = 10; y < 40; y++)
			for (x = 1; x < W - 1; x++)
			{
				gint k = (y * W + x) * 4;

				between[0] += ABS (a[k] - a[k - 4]) > 12 && ABS (a[k] - a[k + 4]) > 12;
				between[1] += ABS (b[k] - b[k - 4]) > 12 && ABS (b[k] - b[k + 4]) > 12;
			}
		g_test_message ("pixels between two sides of an edge: %u with 1 sample, %u with 32", between[0], between[1]);
		g_assert_cmpuint (between[1], >, between[0] + 10);
	}

	/* larger than the window by far, and nothing is left behind: the next
	 * frame is what it was */
	wide = lrg_world3d_renderer_capture_still (p.r, p.world, p.cam, 1500, 300, 1, 1024, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (wide), ==, 1500);
	px = grl_image_get_pixels (wide, NULL);
	for (x = 0; x < 1500; x += 100)
		levels += px[(10 * 1500 + x) * 4 + 1] > 60;   /* the sky reaches both sides */
	g_assert_cmpint (levels, >=, 14);
	lrg_world3d_renderer_set_post_processor (p.r, post);
	again = render_pixels (p.r, p.world, p.cam, W, H);
	g_assert_cmpmem (plain, W * H * 4, again, W * H * 4);

	lrg_world3d_renderer_set_post_processor (p.r, NULL);
	lrg_post_processor_release (post);
	pond_clear (&p);
}

/* The effects around the still's split: a lens in the tiles, a vignette
 * on the whole picture, and everything enabled again afterwards. */
static void
test_still_chain (void)
{
	Shelf                  s;
	g_autoptr(LrgVignette) vignette = NULL;
	g_autoptr(GrlImage)    tiles = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree guint8     *plain = NULL;
	guint                  off;

	SKIP_WITHOUT_GPU ();

	shelf_init (&s);
	vignette = lrg_vignette_new ();
	lrg_post_processor_add_effect (s.post, LRG_POST_EFFECT (vignette));
	plain = render_pixels (s.r, s.world, s.cam, 2 * W, 2 * H);
	tiles = lrg_world3d_renderer_capture_still (s.r, s.world, s.cam, 2 * W, 2 * H, 1, 300, &error);
	g_assert_no_error (error);
	off = image_diff (tiles, plain, 10);
	g_test_message ("lens and vignette in tiles: %u of %d colour bytes differ by more than 10", off, W * H * 12);
	g_assert_cmpuint (off, <, W * H * 12 / 100);
	g_assert_true (lrg_post_effect_is_enabled (LRG_POST_EFFECT (vignette)));
	g_assert_true (lrg_post_effect_is_enabled (LRG_POST_EFFECT (s.dof)));
	shelf_clear (&s);
}

/* A blur wider than the usual overlap: the tiles grow theirs, so the
 * light of a lamp just past a seam is not cut off. */
static void
test_still_wide_blur (void)
{
	g_autoptr(LrgMaterial) lamp = NULL;
	Shelf                  s;
	g_autoptr(GrlImage)    whole = NULL;
	g_autoptr(GrlImage)    tiles = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  off;
	gint                   i;

	SKIP_WITHOUT_GPU ();

	shelf_init (&s);
	lamp = glow (1.0f, 0.8f, 0.5f, 20.0f);
	for (i = 0; i < 40; i++)
		add_shape (s.world, LRG_PRIMITIVE_UV_SPHERE, lamp, -7.0f + 2.0f * (gfloat) (i % 8), -5.0f + 2.5f * (gfloat) (i / 8),
		           -11.0f, 0.4f, 0.4f, 0.4f, 0.0f);
	lrg_depth_of_field_set_max_blur (s.dof, 128.0f);
	lrg_depth_of_field_set_strength (s.dof, 60.0f);
	lrg_post_processor_set_quality (s.post, LRG_POST_QUALITY_LOW);
	whole = lrg_world3d_renderer_capture_still (s.r, s.world, s.cam, 2400, 1800, 1, 4096, &error);
	g_assert_no_error (error);
	tiles = lrg_world3d_renderer_capture_still (s.r, s.world, s.cam, 2400, 1800, 1, 1024, &error);
	g_assert_no_error (error);
	off = image_diff (tiles, grl_image_get_pixels (whole, NULL), 10);
	g_test_message ("a 213 pixel blur in tiles: %u of %d colour bytes differ by more than 10", off, 2400 * 1800 * 3);
	g_assert_cmpuint (off, <, 2400 * 1800 * 3 / 1000);
	shelf_clear (&s);
}

/* ==========================================================================
 * Main
 * ========================================================================== */

static gboolean
gpu_init (void)
{
	const gchar *display = g_getenv ("DISPLAY");

	/* Never on a live Wayland session: xrun.sh unsets WAYLAND_DISPLAY */
	if (display == NULL || *display == '\0' || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-look");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();

	g_test_add_func ("/look/translucency/properties", test_translucency_properties);
	g_test_add_func ("/look/translucency/sun", test_translucency_sun);
	g_test_add_func ("/look/translucency/point", test_translucency_point);
	g_test_add_func ("/look/translucency/spot", test_translucency_spot);
	g_test_add_func ("/look/translucency/state", test_translucency_state);
	g_test_add_func ("/look/water/options", test_water_options);
	g_test_add_func ("/look/water/extra-waves", test_water_extra_waves);
	g_test_add_func ("/look/water/ripple-image", test_water_ripple_image);
	g_test_add_func ("/look/water/first-frame", test_water_first_frame);
	g_test_add_func ("/look/water/defaults", test_water_defaults);
	g_test_add_func ("/look/water/rough-then-smooth", test_water_rough_then_smooth);
	g_test_add_func ("/look/water/linear-output", test_water_linear_output);
	g_test_add_func ("/look/water/environment", test_water_environment);
	g_test_add_func ("/look/water/absorption", test_water_absorption);
	g_test_add_func ("/look/water/reflection", test_water_reflection);
	g_test_add_func ("/look/dof/lens", test_dof_lens);
	g_test_add_func ("/look/dof/layers", test_dof_layers);
	g_test_add_func ("/look/dof/bokeh", test_dof_bokeh);
	g_test_add_func ("/look/dof/sees-water", test_dof_sees_water);
	g_test_add_func ("/look/dof/depth-only", test_dof_depth_only);
	g_test_add_func ("/look/dof/pane-from-behind", test_dof_pane_from_behind);
	g_test_add_func ("/look/dof/infinite-light", test_dof_infinite_light);
	g_test_add_func ("/look/still/errors", test_still_errors);
	g_test_add_func ("/look/still/capture", test_still_capture);
	g_test_add_func ("/look/still/chain", test_still_chain);
	g_test_add_func ("/look/still/wide-blur", test_still_wide_blur);

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
