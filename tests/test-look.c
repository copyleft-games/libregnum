/* test-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests of the real-time look: translucent materials, the extended water
 * surface, depth of field and still capture.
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

/* ==========================================================================
 * Translucency
 * ========================================================================== */

static void
test_translucency_properties (void)
{
	g_autoptr(LrgMaterial) m = lrg_material_new ();
	g_autoptr(LrgMaterial) child = NULL;
	g_autoptr(LrgMaterial) loaded = NULL;
	g_autoptr(GrlColor)    color = NULL;
	g_autoptr(GrlColor)    tint = grl_color_new (255, 128, 0, 255);
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *data = NULL;
	gfloat                 value = -1.0f, rgb[3];

	/* the defaults, by the names other modules read */
	g_object_get (m, "translucency", &value, "translucency-color", &color, NULL);
	g_assert_cmpfloat (value, ==, 0.0f);
	g_assert_nonnull (color);
	g_assert_cmpuint (color->r, ==, 255);
	g_assert_cmpuint (color->g, ==, 255);
	g_assert_cmpuint (color->b, ==, 255);
	g_assert_false (lrg_material_is_overridden (m, "translucency"));

	/* an unset value is not written, so old files stay as they are */
	data = lrg_material_save_to_data (m, NULL);
	g_assert_null (strstr (data, "translucency"));
	g_clear_pointer (&data, g_free);

	g_object_set (m, "translucency", 0.75f, "translucency-color", tint, NULL);
	g_assert_cmpfloat (lrg_material_get_translucency (m), ==, 0.75f);
	lrg_material_get_translucency_color (m, rgb);
	g_assert_cmpfloat (rgb[0], ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (rgb[1], 128.0f / 255.0f, 1e-5f);
	g_assert_cmpfloat (rgb[2], ==, 0.0f);
	lrg_material_set_translucency (m, 7.0f);
	g_assert_cmpfloat (lrg_material_get_translucency (m), ==, 1.0f);

	/* instances inherit it, NULL is white */
	child = lrg_material_new_instance (m);
	g_assert_cmpfloat (lrg_material_get_translucency (child), ==, 1.0f);
	g_object_set (child, "translucency-color", NULL, NULL);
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
	g_assert_cmpfloat_with_epsilon (rgb[1], 128.0f / 255.0f, 1e-5f);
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

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
