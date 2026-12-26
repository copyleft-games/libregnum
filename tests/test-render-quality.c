/* test-render-quality.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Photoreal frames of LrgWorld3DRenderer in an ordinary render call:
 * LrgRenderQuality, physical cameras and camera shots, and every pass
 * behind them.
 *
 * Headless: levels, overrides, YAML, a level's environment block, the
 * settings menu, what a frame plans and why it does not.
 *
 * GPU (only under the isolated X display, build-aux/xrun.sh): each feature
 * switched on and off with a check of what it should do to the light, moving
 * things leave no trail, a frame without any of it is the same to the pixel.
 * LRG_TEST_SHOTS=DIR saves the pictures.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <string.h>

#define W (240)
#define H (136)

static gboolean gpu_ready = FALSE;

#define NEED_GPU() \
	do { \
		if (!gpu_ready) \
		{ \
			g_test_skip ("needs the isolated X display (build-aux/xrun.sh)"); \
			return; \
		} \
	} while (0)

/* ==========================================================================
 * Scenes
 * ========================================================================== */

static LrgEntity3D *
add_shape (LrgWorld3D       *world,
           LrgPrimitiveType  shape,
           gfloat            x,
           gfloat            y,
           gfloat            z,
           gfloat            sx,
           gfloat            sy,
           gfloat            sz,
           LrgMaterial      *material)
{
	LrgEntity3D              *entity = lrg_entity3d_new_with_name ("shape");
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (shape);

	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_entity3d_set_scale_xyz (entity, sx, sy, sz);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (mesh);
	g_object_unref (entity);
	return entity;
}

static LrgMaterial *
paint (gfloat r,
       gfloat g,
       gfloat b,
       gfloat metallic,
       gfloat roughness)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, r, g, b, 1.0f);
	lrg_material_set_metallic (m, metallic);
	lrg_material_set_roughness (m, roughness);
	return m;
}

static void
add_sun (LrgWorld3D *world,
         gfloat      x,
         gfloat      y,
         gfloat      z,
         gfloat      intensity)
{
	GObject        *source = g_object_new (G_TYPE_OBJECT, NULL);
	LrgLight3DDesc  sun;

	lrg_light3d_desc_init (&sun);
	sun.kind = LRG_LIGHT3D_DIRECTIONAL;
	sun.direction[0] = x;
	sun.direction[1] = y;
	sun.direction[2] = z;
	sun.intensity = intensity;
	sun.cast_shadows = TRUE;
	lrg_world3d_register_light (world, source, &sun);
	g_object_set_data_full (G_OBJECT (world), "test-sun", source, g_object_unref);
}

static void
add_sky (LrgWorld3D *world,
         gfloat      grey)
{
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	const gfloat              c[3] = { grey, grey, grey };

	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_GRADIENT);
	lrg_environment_set_gradient (env, c, c, c);
	lrg_environment_set_resolution (env, 32);
	lrg_world3d_set_environment (world, env);
}

/* A grey floor, a cube on it, a sun and an even sky. */
static LrgWorld3D *
plain_world (LrgEntity3D **cube)
{
	LrgWorld3D            *world = lrg_world3d_new ();
	g_autoptr(LrgMaterial) floor = paint (0.6f, 0.6f, 0.6f, 0.0f, 0.9f);
	g_autoptr(LrgMaterial) red = paint (0.9f, 0.05f, 0.05f, 0.0f, 0.8f);
	LrgEntity3D           *e;

	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 30.0f, 1.0f, 30.0f, floor);
	e = add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.5f, 0.0f, 1.0f, 1.0f, 1.0f, red);
	add_sun (world, -0.4f, -1.0f, -0.3f, 0.9f);
	add_sky (world, 0.5f);
	if (cube != NULL)
		*cube = e;
	return world;
}

static void
front_view (LrgWorld3DView *view)
{
	lrg_world3d_view_init (view, W, H);
	view->position[0] = 0.0f;
	view->position[1] = 1.6f;
	view->position[2] = 6.0f;
	view->target[0] = 0.0f;
	view->target[1] = 0.6f;
	view->target[2] = 0.0f;
	view->fovy = 45.0f;
	view->near_plane = 0.1f;
	view->far_plane = 100.0f;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

typedef struct
{
	guint8 *px;     /* RGBA, rows from the top */
	gint    w;
	gint    h;
} Pic;

static void
pic_clear (Pic *p)
{
	g_clear_pointer (&p->px, g_free);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (Pic, pic_clear)

static Pic
read_back (GrlRenderTexture *target,
           const gchar      *name)
{
	g_autoptr(GrlTexture) tex = grl_render_texture_get_texture (target);
	g_autoptr(GrlImage)   image = grl_texture_to_image (tex);
	const gchar          *dir = g_getenv ("LRG_TEST_SHOTS");
	const guint8         *data;
	gsize                 size = 0;
	gint                  y;
	Pic                   p;

	p.w = grl_render_texture_get_width (target);
	p.h = grl_render_texture_get_height (target);
	data = grl_image_get_pixels (image, &size);
	g_assert_cmpuint (size, ==, (gsize) p.w * (gsize) p.h * 4);
	p.px = g_malloc (size);
	for (y = 0; y < p.h; y++)
		memcpy (p.px + (gsize) y * (gsize) p.w * 4, data + (gsize) (p.h - 1 - y) * (gsize) p.w * 4, (gsize) p.w * 4);
	if (dir != NULL && name != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/%s.png", dir, name);
		Image             out;

		out.data = p.px;
		out.width = p.w;
		out.height = p.h;
		out.mipmaps = 1;
		out.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		ExportImage (out, path);
	}
	return p;
}

/* Draws @frames frames of @world and reads the last back. */
static Pic
shoot (LrgWorld3DRenderer   *r,
       LrgWorld3D           *world,
       const LrgWorld3DView *view,
       guint                 frames,
       const gchar          *name)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new ((gint) view->width, (gint) view->height);
	guint                       i;

	for (i = 0; i < frames; i++)
	{
		BeginDrawing ();
		grl_render_texture_begin (target);
		g_assert_true (lrg_world3d_renderer_render_view (r, world, view));
		grl_render_texture_end (target);
		EndDrawing ();
	}
	return read_back (target, name);
}

static gfloat
linear (guint8 v)
{
	return powf ((gfloat) v / 255.0f, 2.2f);
}

/* The mean linear colour of a box of pixels. */
static void
mean_in (const Pic *p,
         gint       x,
         gint       y,
         gint       w,
         gint       h,
         gfloat    *out)
{
	gint i, j, k;

	g_assert_true (x >= 0 && y >= 0 && x + w <= p->w && y + h <= p->h);
	out[0] = out[1] = out[2] = 0.0f;
	for (j = y; j < y + h; j++)
		for (i = x; i < x + w; i++)
			for (k = 0; k < 3; k++)
				out[k] += linear (p->px[((gsize) j * (gsize) p->w + (gsize) i) * 4 + (gsize) k]);
	for (k = 0; k < 3; k++)
		out[k] /= (gfloat) (w * h);
}

static gfloat
luma_in (const Pic *p,
         gint       x,
         gint       y,
         gint       w,
         gint       h)
{
	gfloat c[3];

	mean_in (p, x, y, w, h, c);
	return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

/* The mean difference per channel, 0 .. 255, and the largest one. */
static gfloat
difference (const Pic *a,
            const Pic *b,
            gint      *most)
{
	guint64 sum = 0;
	gint    top = 0;
	gsize   i, n = (gsize) a->w * (gsize) a->h * 4;

	g_assert_cmpint (a->w, ==, b->w);
	g_assert_cmpint (a->h, ==, b->h);
	for (i = 0; i < n; i++)
	{
		gint d;

		if (i % 4 == 3)
			continue;
		d = ABS ((gint) a->px[i] - (gint) b->px[i]);
		sum += (guint64) d;
		top = MAX (top, d);
	}
	if (most != NULL)
		*most = top;
	return (gfloat) sum / ((gfloat) a->w * (gfloat) a->h * 3.0f);
}

/* Where a world point lands in the picture of @view. */
static void
project (const LrgWorld3DView *view,
         gfloat                x,
         gfloat                y,
         gfloat                z,
         gint                 *px,
         gint                 *py)
{
	gfloat v[16], p[16], vp[16];
	gfloat cx, cy, cw;

	lrg_world3d_view_get_view_matrix (view, v);
	lrg_world3d_view_get_projection_matrix (view, p);
	lrg_math3d_multiply (p, v, vp);
	cx = vp[0] * x + vp[4] * y + vp[8] * z + vp[12];
	cy = vp[1] * x + vp[5] * y + vp[9] * z + vp[13];
	cw = vp[3] * x + vp[7] * y + vp[11] * z + vp[15];
	*px = (gint) ((cx / cw * 0.5f + 0.5f) * view->width);
	*py = (gint) ((0.5f - cy / cw * 0.5f) * view->height);
}

/* A renderer with a quality that has nothing on but what is named. */
static LrgWorld3DRenderer *
renderer_with (const gchar *yaml)
{
	LrgWorld3DRenderer *r = lrg_world3d_renderer_new ();

	if (yaml != NULL)
	{
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgRenderQuality) q = lrg_render_quality_new_from_data (yaml, -1, &error);

		g_assert_no_error (error);
		lrg_world3d_renderer_set_quality (r, q);
	}
	lrg_world3d_renderer_set_frame_time (r, 1000.0f / 60.0f);
	return r;
}

static gboolean
runs (LrgWorld3DRenderer *r,
      LrgRenderFeature    feature)
{
	return lrg_world3d_renderer_get_feature (r, feature, NULL);
}

/* ==========================================================================
 * Headless
 * ========================================================================== */

static void
count_notify (GObject    *object,
              GParamSpec *pspec,
              gpointer    data)
{
	(void) object;
	(void) pspec;
	(*(guint *) data)++;
}

static void
test_levels (void)
{
	g_autoptr(LrgRenderQuality) q = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_LOW);
	g_autoptr(LrgRenderQuality) copy = NULL;
	g_auto(GStrv)               names = NULL;
	gfloat                      density = 0.0f, distance = 0.0f;
	gboolean                    taa = TRUE, mb = TRUE;
	gfloat                      scale = 0.0f, bounce = 0.0f;
	guint                       notified = 0;

	g_object_get (q, "temporal-antialiasing", &taa, "motion-blur", &mb, NULL);
	g_assert_false (taa);
	g_assert_false (mb);

	/* plants thin out before anything else does, but only on lower levels */
	g_object_get (q, "foliage-density", &density, "foliage-distance", &distance, NULL);
	g_assert_cmpfloat (density, <, 0.5f);
	g_assert_cmpfloat (distance, <, 0.6f);

	/* a new level gives what is not overridden its values */
	g_object_set (q, "render-scale", 0.5f, "motion-blur", FALSE, NULL);
	g_signal_connect (q, "notify::temporal-antialiasing", G_CALLBACK (count_notify), &notified);
	lrg_render_quality_set_level (q, LRG_RENDER_QUALITY_LEVEL_PHOTOREAL);
	g_assert_cmpuint (notified, ==, 1);
	g_object_get (q, "temporal-antialiasing", &taa, "motion-blur", &mb, "render-scale", &scale,
	              "indirect-light", &bounce, "foliage-density", &density, "foliage-distance", &distance, NULL);
	g_assert_cmpfloat (density, >, 0.8f);
	g_assert_cmpfloat (distance, >, 0.75f);
	g_assert_true (taa);
	g_assert_false (mb);
	g_assert_cmpfloat (scale, ==, 0.5f);
	g_assert_cmpfloat (bounce, ==, 1.0f);
	g_assert_true (lrg_render_quality_is_overridden (q, "motion-blur"));
	g_assert_true (lrg_render_quality_is_overridden (q, "render_scale"));
	g_assert_false (lrg_render_quality_is_overridden (q, "bloom"));
	g_assert_false (lrg_render_quality_is_overridden (q, "no-such-thing"));
	names = lrg_render_quality_list_overrides (q);
	g_assert_cmpuint (g_strv_length (names), ==, 2);

	/* a copy stands on its own */
	copy = lrg_render_quality_copy (q);
	g_assert_true (lrg_render_quality_revert (q, "motion-blur"));
	g_assert_false (lrg_render_quality_revert (q, "motion-blur"));
	g_object_get (q, "motion-blur", &mb, NULL);
	g_assert_true (mb);
	g_assert_true (lrg_render_quality_is_overridden (copy, "motion-blur"));
	g_assert_cmpint (lrg_render_quality_get_level (copy), ==, LRG_RENDER_QUALITY_LEVEL_PHOTOREAL);
	g_assert_true (lrg_render_quality_revert (q, NULL));
	g_object_get (q, "render-scale", &scale, NULL);
	g_assert_cmpfloat (scale, ==, 1.0f);
}

/* A file of this test's own in the temporary folder: another run of the
 * tests, or another user's, has its own. */
static gchar *
temp_file (const gchar *tmpl)
{
	g_autoptr(GError) error = NULL;
	gchar            *path = NULL;
	gint              fd = g_file_open_tmp (tmpl, &path, &error);

	g_assert_no_error (error);
	g_close (fd, NULL);
	return path;
}

static void
test_yaml (void)
{
	g_autoptr(GError)           error = NULL;
	g_autoptr(LrgRenderQuality) q = NULL;
	g_autoptr(LrgRenderQuality) back = NULL;
	g_autofree gchar           *plain = NULL;
	g_autofree gchar           *text = NULL;
	g_autofree gchar           *path = NULL;
	gboolean                    mb = TRUE;
	guint                       samples = 0;
	gint                        curve = -1;
	gfloat                      scale = 0.0f;

	q = lrg_render_quality_new_from_data ("photoreal", -1, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_render_quality_get_level (q), ==, LRG_RENDER_QUALITY_LEVEL_PHOTOREAL);
	plain = lrg_render_quality_save_to_data (q);
	g_assert_nonnull (strstr (plain, "photoreal"));
	g_assert_null (strstr (plain, "level"));

	/* only what differs is written, in the file's spelling */
	g_object_set (q, "motion-blur", FALSE, "render-scale", 0.75f, "motion-blur-samples", 40u,
	              "tone-map", LRG_TONEMAP_OPERATOR_REINHARD, NULL);
	text = lrg_render_quality_save_to_data (q);
	g_assert_nonnull (strstr (text, "motion_blur: false"));
	g_assert_nonnull (strstr (text, "tone_map: reinhard"));
	g_assert_null (strstr (text, "bloom"));
	path = temp_file ("lrg-test-quality-XXXXXX.yaml");
	g_assert_true (lrg_render_quality_save_to_file (q, path, &error));
	g_assert_no_error (error);
	back = lrg_render_quality_new_from_file (path, &error);
	g_assert_no_error (error);
	g_object_get (back, "motion-blur", &mb, "render-scale", &scale, "motion-blur-samples", &samples,
	              "tone-map", &curve, NULL);
	g_assert_false (mb);
	g_assert_cmpfloat (scale, ==, 0.75f);
	g_assert_cmpuint (samples, ==, 40);
	g_assert_cmpint (curve, ==, LRG_TONEMAP_OPERATOR_REINHARD);
	g_unlink (path);

	/* mistakes are named */
	{
		static const gchar *const bad[] = {
			"excellent", "level: excellent", "level: high\nshiny: true", "level: high\nbloom: very",
			"tone_map: sepia", "motion_blur: maybe", "- high", "level: [high]"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS (bad); i++)
		{
			g_autoptr(GError) wrong = NULL;

			g_assert_null (lrg_render_quality_new_from_data (bad[i], -1, &wrong));
			g_assert_error (wrong, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_INVALID);
		}
	}
	g_assert_null (lrg_render_quality_new_from_file ("/nonexistent/quality.yaml", &error));
	g_assert_error (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_IO);
}

/* `render_quality:` in a level's environment block, down to the frame. */
static void
test_level (void)
{
	static const gchar text[] =
		"type: level\n"
		"name: yard\n"
		"default_view: 3d\n"
		"environment:\n"
		"  sky:\n"
		"    source: gradient\n"
		"  render_quality:\n"
		"    level: medium\n"
		"    bloom: 0.5\n"
		"nodes: []\n";
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	g_autoptr(LrgRenderQuality)   mine = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_LOW);
	LrgEnvironment               *env;
	LrgRenderQuality             *q;
	LrgWorld3DView                view;
	gfloat                        bloom = 0.0f;

	level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	env = lrg_world3d_get_environment (world);
	g_assert_nonnull (env);
	q = lrg_environment_get_render_quality (env);
	g_assert_nonnull (q);
	g_assert_cmpint (lrg_render_quality_get_level (q), ==, LRG_RENDER_QUALITY_LEVEL_MEDIUM);
	g_object_get (q, "bloom", &bloom, NULL);
	g_assert_cmpfloat (bloom, ==, 0.5f);

	/* the world's is used until the game sets the player's */
	lrg_world3d_renderer_set_headless (r, TRUE);
	front_view (&view);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_true (lrg_world3d_renderer_get_active_quality (r) == q);
	g_assert_true (runs (r, LRG_RENDER_FEATURE_TEMPORAL_ANTIALIASING));
	lrg_world3d_renderer_set_quality (r, mine);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_true (lrg_world3d_renderer_get_active_quality (r) == mine);
	g_assert_false (runs (r, LRG_RENDER_FEATURE_TEMPORAL_ANTIALIASING));

	/* a level saved again keeps it */
	{
		g_autofree gchar *saved = lrg_level_serializer_save_to_data (serializer, level, NULL);

		g_assert_nonnull (strstr (saved, "render_quality"));
		g_assert_nonnull (strstr (saved, "medium"));
	}
}

static void
test_settings (void)
{
	g_autoptr(LrgGraphicsSettings) settings = lrg_graphics_settings_new ();
	g_autoptr(LrgRenderQuality)    q = NULL;
	gboolean                       mb = FALSE;
	gfloat                         bloom = 1.0f;

	lrg_graphics_settings_set_quality_preset (settings, LRG_QUALITY_ULTRA);
	q = lrg_render_quality_new_from_settings (settings);
	g_assert_cmpint (lrg_render_quality_get_level (q), ==, LRG_RENDER_QUALITY_LEVEL_ULTRA);
	g_object_get (q, "motion-blur", &mb, NULL);
	g_assert_cmpint (mb, ==, lrg_graphics_settings_get_motion_blur_enabled (settings));
	g_clear_object (&q);

	/* single switches make it a custom one */
	lrg_graphics_settings_set_bloom_enabled (settings, FALSE);
	g_assert_cmpint (lrg_graphics_settings_get_quality_preset (settings), ==, LRG_QUALITY_CUSTOM);
	q = lrg_render_quality_new_from_settings (settings);
	g_object_get (q, "bloom", &bloom, NULL);
	g_assert_cmpfloat (bloom, ==, 0.0f);
	g_assert_true (lrg_render_quality_is_overridden (q, "bloom"));
	g_assert_cmpint (lrg_render_quality_get_level (q), ==, LRG_RENDER_QUALITY_LEVEL_ULTRA);
	g_clear_object (&q);

	/* a slow machine stays on the low level when one switch is thrown */
	{
		gboolean                shadows = TRUE;
		LrgAmbientOcclusionMode occlusion = LRG_AMBIENT_OCCLUSION_OFF;
		guint                   resolution = 0;

		lrg_graphics_settings_set_quality_preset (settings, LRG_QUALITY_LOW);
		q = lrg_render_quality_new_from_settings (settings);
		g_object_get (q, "shadows", &shadows, NULL);
		g_assert_false (shadows);
		g_clear_object (&q);
		lrg_graphics_settings_set_ambient_occlusion_enabled (settings, TRUE);
		lrg_graphics_settings_set_shadow_quality (settings, 2);
		q = lrg_render_quality_new_from_settings (settings);
		g_assert_cmpint (lrg_render_quality_get_level (q), ==, LRG_RENDER_QUALITY_LEVEL_LOW);
		g_object_get (q, "shadows", &shadows, "ambient-occlusion", &occlusion, "shadow-resolution", &resolution, NULL);
		g_assert_true (shadows);
		g_assert_cmpint (occlusion, ==, LRG_AMBIENT_OCCLUSION_SSAO);
		g_assert_cmpuint (resolution, ==, 2048);
	}
}

/* What runs, and what is said about what does not. */
static void
test_features (void)
{
	g_autoptr(LrgWorld3D)         world = plain_world (NULL);
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	g_autoptr(LrgRenderQuality)   q = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_HIGH);
	g_autoptr(LrgPostProcessor)   post = lrg_world3d_renderer_new_preview_post_processor ();
	LrgWorld3DView                view;
	const gchar                  *why = NULL;
	guint                         i;

	lrg_world3d_renderer_set_headless (r, TRUE);
	front_view (&view);
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_BLOOM, &why));
	g_assert_nonnull (strstr (why, "no frame"));

	lrg_world3d_renderer_render_view (r, world, &view);
	for (i = 0; i < LRG_RENDER_FEATURE_COUNT; i++)
	{
		g_assert_false (lrg_world3d_renderer_get_feature (r, (LrgRenderFeature) i, &why));
		g_assert_cmpstr (why, ==, "not asked for");
	}
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_PREPASS), ==, 0);

	lrg_world3d_renderer_set_quality (r, q);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_true (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_REFLECTIONS, &why));
	g_assert_null (why);
	g_assert_true (runs (r, LRG_RENDER_FEATURE_HDR_LIGHTING));
	g_assert_true (runs (r, LRG_RENDER_FEATURE_INDIRECT_LIGHT));
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_PREPASS), >, 0);
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_VELOCITY), >, 0);
	/* no lens in front of a plain view */
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_DEPTH_OF_FIELD, &why));
	g_assert_cmpstr (why, ==, "not asked for");

	/* a bounce needs the occlusion it is found with */
	g_object_set (q, "ambient-occlusion", LRG_AMBIENT_OCCLUSION_SSAO, NULL);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_INDIRECT_LIGHT, &why));
	g_assert_nonnull (strstr (why, "ground truth"));
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_SSAO), ==, 1);

	/* an orthographic view keeps what needs no perspective */
	view.orthographic = TRUE;
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_REFLECTIONS, &why));
	g_assert_nonnull (strstr (why, "orthographic"));
	g_assert_true (runs (r, LRG_RENDER_FEATURE_TONE_MAP));
	view.orthographic = FALSE;

	/* unlit views are left alone */
	lrg_world3d_renderer_set_render_mode (r, LRG_WORLD3D_RENDER_MODE_UNLIT);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_false (runs (r, LRG_RENDER_FEATURE_TONE_MAP));
	lrg_world3d_renderer_set_render_mode (r, LRG_WORLD3D_RENDER_MODE_LIT);

	/* dynamic resolution without a GPU: the numbers alone */
	{
		gint w = 0, before;

		g_object_set (q, "dynamic-resolution", TRUE, "target-frame-time", 16.0f, "min-render-scale", 0.5f, NULL);
		lrg_world3d_renderer_set_frame_time (r, 15.0f);
		lrg_world3d_renderer_render_view (r, world, &view);
		lrg_world3d_renderer_get_render_size (r, &w, NULL);
		g_assert_cmpint (w, ==, W);
		lrg_world3d_renderer_set_frame_time (r, 24.0f);
		for (i = 0; i < 4; i++)
			lrg_world3d_renderer_render_view (r, world, &view);
		lrg_world3d_renderer_get_render_size (r, &w, NULL);
		g_test_message ("after four frames of 24 ms: %d of %d", w, W);
		g_assert_cmpint (w, <, W * 9 / 10);
		g_assert_cmpint (w, >=, W / 2);
		for (i = 0; i < 60; i++)
			lrg_world3d_renderer_render_view (r, world, &view);
		lrg_world3d_renderer_get_render_size (r, &w, NULL);
		g_assert_cmpint (w, ==, W / 2);
		/* one step up after a while without a slow frame, not at once */
		before = w;
		lrg_world3d_renderer_set_frame_time (r, 15.9f);
		for (i = 0; i < 20; i++)
			lrg_world3d_renderer_render_view (r, world, &view);
		lrg_world3d_renderer_get_render_size (r, &w, NULL);
		g_assert_cmpint (w, ==, before);
		for (i = 0; i < 2400; i++)
			lrg_world3d_renderer_render_view (r, world, &view);
		lrg_world3d_renderer_get_render_size (r, &w, NULL);
		g_assert_cmpint (w, ==, W);
	}
}

/* The camera shot stands in for the camera, and goes again. */
static void
test_shot_api (void)
{
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	g_autoptr(LrgWorld3D)         world = plain_world (NULL);
	LrgWorld3DView                view;
	LrgCameraShot                 shot;
	const gchar                  *why = NULL;

	lrg_world3d_renderer_set_headless (r, TRUE);
	front_view (&view);
	g_assert_null (lrg_world3d_renderer_get_camera_shot (r));
	g_assert_true (lrg_world3d_renderer_get_physical_camera (r));
	lrg_world3d_renderer_reset_history (r);   /* nothing there: harmless */

	lrg_camera_shot_init (&shot, W, H);
	shot.f_number = 2.0f;
	shot.shutter_angle = 180.0f;
	lrg_world3d_renderer_set_camera_shot (r, &shot);
	g_assert_cmpfloat (lrg_world3d_renderer_get_camera_shot (r)->f_number, ==, 2.0f);
	lrg_world3d_renderer_render_view (r, world, &view);
	/* no quality is needed for a lens and a shutter */
	g_assert_true (runs (r, LRG_RENDER_FEATURE_DEPTH_OF_FIELD));
	g_assert_true (runs (r, LRG_RENDER_FEATURE_MOTION_BLUR));
	g_assert_false (runs (r, LRG_RENDER_FEATURE_HDR_LIGHTING));

	{
		g_autoptr(LrgRenderQuality) q = lrg_render_quality_new_from_data ("motion_blur: false", -1, NULL);

		lrg_world3d_renderer_set_quality (r, q);
		lrg_world3d_renderer_render_view (r, world, &view);
		g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_MOTION_BLUR, &why));
		g_assert_nonnull (strstr (why, "quality"));
		g_assert_true (runs (r, LRG_RENDER_FEATURE_DEPTH_OF_FIELD));
	}
	lrg_world3d_renderer_set_camera_shot (r, NULL);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_false (runs (r, LRG_RENDER_FEATURE_DEPTH_OF_FIELD));
}

static void
test_agx (void)
{
	gfloat in[3], out[3], before = -1.0f;
	gint   i;

	/* a rising curve that leaves mid grey about where it is */
	for (i = -10; i <= 5; i++)
	{
		in[0] = in[1] = in[2] = 0.18f * exp2f ((gfloat) i);
		lrg_tonemap_operator_apply_rgb (LRG_TONEMAP_OPERATOR_AGX, 4.0f, in, out);
		g_assert_cmpfloat (out[0], >, before);
		g_assert_cmpfloat (out[0], <=, 1.0f);
		g_assert_cmpfloat_with_epsilon (out[0], out[2], 0.01f);
		before = out[0];
		if (i == 0)
			g_assert_cmpfloat_with_epsilon (out[0], 0.18f, 0.05f);
	}
	/* a very bright red turns white, where ACES keeps it red */
	in[0] = 200.0f;
	in[1] = in[2] = 2.0f;
	lrg_tonemap_operator_apply_rgb (LRG_TONEMAP_OPERATOR_AGX, 4.0f, in, out);
	g_assert_cmpfloat (out[1], >, 0.35f);
}

static void
test_material (void)
{
	g_autoptr(LrgMaterial) m = lrg_material_new ();
	g_autoptr(LrgMaterial) back = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *empty = lrg_material_save_to_data (m, NULL);
	g_autofree gchar      *text = NULL;
	gfloat                 c[3];

	g_assert_null (strstr (empty, "subsurface"));
	g_assert_null (strstr (empty, "anisotropy"));
	lrg_material_set_anisotropy (m, -0.5f);
	lrg_material_set_anisotropy_rotation (m, 30.0f);
	lrg_material_set_subsurface (m, 0.8f);
	lrg_material_set_subsurface_radius (m, 0.2f);
	lrg_material_set_subsurface_color (m, 0.9f, 0.5f, 0.25f);
	text = lrg_material_save_to_data (m, NULL);
	back = lrg_material_new_from_data (text, -1, NULL, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_material_get_anisotropy (back), ==, -0.5f);
	g_assert_cmpfloat (lrg_material_get_anisotropy_rotation (back), ==, 30.0f);
	g_assert_cmpfloat_with_epsilon (lrg_material_get_subsurface (back), 0.8f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (lrg_material_get_subsurface_radius (back), 0.2f, 1e-5f);
	lrg_material_get_subsurface_color (back, c);
	g_assert_cmpfloat_with_epsilon (c[1], 0.5f, 1e-5f);
	g_object_get (back, "subsurface-color-b", &c[0], NULL);
	g_assert_cmpfloat_with_epsilon (c[0], 0.25f, 1e-5f);
}

/* The switches for code that draws with a light set of its own. */
static void
test_parts (void)
{
	g_autoptr(LrgLightSet)        lights = lrg_light_set_new ();
	g_autoptr(LrgShadowRenderer)  shadows = lrg_shadow_renderer_new ();
	g_autoptr(LrgDepthPrepass)    prepass = lrg_depth_prepass_new (8, 8);
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	g_autoptr(LrgRenderQuality)   q = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_LOW);
	g_autoptr(LrgEnvironment)     env = lrg_environment_new ();
	GrlVector3                    down = { 0.0f, -2.0f, 0.0f };
	gfloat                        direction[3];
	gfloat                        rgb[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                        angle = 1.0f, widest = 0.0f;
	guint                         taps = 0;

	/* brighter than white, and never less than nothing */
	lrg_light_set_set_directional_rgb (lights, &down, 1.5f, 0.5f, -1.0f);
	g_assert_true (lrg_light_set_get_directional (lights, direction, rgb));
	g_assert_cmpfloat_with_epsilon (direction[1], -1.0f, 1e-6f);
	g_assert_cmpfloat (rgb[0], ==, 1.5f);
	g_assert_cmpfloat (rgb[2], ==, 0.0f);
	lrg_light_set_set_directional_rgb (lights, NULL, 1.0f, 1.0f, 1.0f);
	g_assert_false (lrg_light_set_get_directional (lights, NULL, NULL));

	g_assert_cmpint (lrg_light_set_get_shading (lights), ==, LRG_LIGHT_SHADING_PLAIN);
	lrg_light_set_set_shading (lights, LRG_LIGHT_SHADING_LAYERS | LRG_LIGHT_SHADING_SPECULAR_AA);
	g_assert_cmpint (lrg_light_set_get_shading (lights), ==, LRG_LIGHT_SHADING_LAYERS | LRG_LIGHT_SHADING_SPECULAR_AA);

	lrg_shadow_renderer_get_sun_softness (shadows, &angle, NULL, NULL);
	g_assert_cmpfloat (angle, ==, 0.0f);
	lrg_shadow_renderer_set_sun_softness (shadows, 2.0f, 0.5f, 1000);
	lrg_shadow_renderer_get_sun_softness (shadows, &angle, &widest, &taps);
	g_assert_cmpfloat (angle, ==, 2.0f);
	g_assert_cmpfloat (widest, ==, 0.5f);
	g_assert_cmpuint (taps, ==, 64);
	lrg_shadow_renderer_set_filter (shadows, 2);
	g_assert_cmpuint (lrg_shadow_renderer_get_filter (shadows), ==, 2);
	lrg_shadow_renderer_set_sun (shadows, 1024, 2, 30.0f, 0.4f);
	g_assert_cmpfloat (lrg_shadow_renderer_get_sun_split (shadows), ==, 0.4f);

	g_assert_false (lrg_depth_prepass_get_high_precision (prepass));
	lrg_depth_prepass_set_high_precision (prepass, TRUE);
	g_assert_true (lrg_depth_prepass_get_high_precision (prepass));

	/* a game's own switch survives the quality coming and going */
	{
		g_autoptr(LrgWorld3D) world = plain_world (NULL);
		LrgLightSet          *own = lrg_world3d_renderer_get_light_set (r);
		LrgWorld3DView        view;

		front_view (&view);
		lrg_world3d_renderer_set_headless (r, TRUE);
		lrg_light_set_set_shading (own, LRG_LIGHT_SHADING_LAYERS);
		lrg_world3d_renderer_set_quality (r, q);
		g_assert_true (lrg_world3d_renderer_get_quality (r) == q);
		lrg_world3d_renderer_render_view (r, world, &view);
		g_assert_cmpint (lrg_light_set_get_shading (own), ==, LRG_LIGHT_SHADING_LAYERS | LRG_LIGHT_SHADING_SPECULAR_AA);
		lrg_world3d_renderer_set_quality (r, NULL);
		lrg_world3d_renderer_render_view (r, world, &view);
		g_assert_cmpint (lrg_light_set_get_shading (own), ==, LRG_LIGHT_SHADING_LAYERS);
	}

	g_assert_null (lrg_environment_get_render_quality (env));
	lrg_environment_set_render_quality (env, q);
	g_assert_true (lrg_environment_get_render_quality (env) == q);
	lrg_environment_set_render_quality (env, NULL);
	g_assert_null (lrg_environment_get_render_quality (env));
	g_assert_nonnull (g_type_name (LRG_TYPE_RENDER_FEATURE));
	g_assert_cmpstr (g_type_name (lrg_render_feature_get_type ()), ==, "LrgRenderFeature");
}

/* ==========================================================================
 * GPU
 * ========================================================================== */

/* Without a quality, with one that is off, and after one was taken away:
 * the same pixels. */
static void
test_gpu_identical (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) never = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgRenderQuality)   q = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	g_auto(Pic)                   on = { NULL, 0, 0 };
	g_auto(Pic)                   c = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gint                          most = 0;
	guint                         cascades = 0;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	never = lrg_world3d_renderer_new ();
	a = shoot (never, world, &view, 3, "identical-never");
	r = lrg_world3d_renderer_new ();
	q = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_OFF);
	lrg_world3d_renderer_set_quality (r, q);
	b = shoot (r, world, &view, 3, NULL);
	difference (&a, &b, &most);
	g_assert_cmpint (most, ==, 0);
	lrg_render_quality_set_level (q, LRG_RENDER_QUALITY_LEVEL_PHOTOREAL);
	on = shoot (r, world, &view, 3, "identical-photoreal");
	g_assert_cmpfloat (difference (&a, &on, NULL), >, 3.0f);
	lrg_shadow_renderer_get_sun (lrg_world3d_renderer_get_shadow_renderer (r), NULL, &cascades, NULL);
	g_assert_cmpuint (cascades, ==, 4);
	lrg_world3d_renderer_set_quality (r, NULL);
	c = shoot (r, world, &view, 3, NULL);
	difference (&a, &c, &most);
	g_assert_cmpint (most, ==, 0);
	/* the shadow renderer has its own settings again */
	lrg_shadow_renderer_get_sun (lrg_world3d_renderer_get_shadow_renderer (r), NULL, &cascades, NULL);
	g_assert_cmpuint (cascades, ==, 3);
}

/* Every feature runs on this driver, but for those @without names. */
static void
check_all_run (const gchar *yaml,
               guint        without)
{
	g_autoptr(LrgWorld3D)         world = plain_world (NULL);
	g_autoptr(LrgWorld3DRenderer) r = renderer_with (yaml);
	LrgCameraShot                 shot;
	LrgWorld3DView                view;
	g_auto(Pic)                   p = { NULL, 0, 0 };
	guint                         i;

	front_view (&view);
	lrg_camera_shot_init (&shot, W, H);
	shot.view = view;
	shot.f_number = 4.0f;
	shot.focus_distance = 6.0f;
	shot.shutter_angle = 180.0f;
	lrg_world3d_renderer_set_camera_shot (r, &shot);
	p = shoot (r, world, &view, 4, "all");
	for (i = 0; i < LRG_RENDER_FEATURE_COUNT; i++)
	{
		const gchar *why = NULL;

		if (!lrg_world3d_renderer_get_feature (r, (LrgRenderFeature) i, &why) && (without & (1u << i)) == 0)
			g_error ("feature %u did not run: %s", i, why);
	}
	/* a picture, not black, not white */
	g_assert_cmpfloat (luma_in (&p, 0, 0, W, H), >, 0.05f);
	g_assert_cmpfloat (luma_in (&p, 0, 0, W, H), <, 0.8f);
	g_assert_cmpuint (rlGetVersion (), >, 0);
}

static void
test_gpu_all (void)
{
	NEED_GPU ();
	check_all_run ("level: photoreal\nrender_scale: 0.5", 0);
}

static void
test_gpu_es (void)
{
	NEED_GPU ();
	/* Mesa compiles "#version 300 es" in a desktop context too.  The post
	 * effects cannot join in: there they are linked with raylib's own
	 * desktop vertex shader */
	lrg_glsl_set_dialect (LRG_GLSL_DIALECT_GLSL_ES_300);
	check_all_run ("{level: photoreal, render_scale: 0.5, depth_of_field: false, bloom: 0, tone_map: none, sharpen: 0}",
	               1u << LRG_RENDER_FEATURE_DEPTH_OF_FIELD | 1u << LRG_RENDER_FEATURE_BLOOM |
	               1u << LRG_RENDER_FEATURE_TONE_MAP);
	lrg_glsl_set_dialect (LRG_GLSL_DIALECT_AUTO);
}

/* A sun of intensity 1.5 on a grey plane: as bright as the path tracer
 * makes it, where the plain renderer cuts it off at 1. */
static void
test_gpu_hdr (void)
{
	static const gfloat           intensities[2] = { 0.8f, 1.5f };
	guint                         i;

	NEED_GPU ();
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(LrgMaterial)        grey = paint (0.5f, 0.45f, 0.4f, 0.0f, 0.9f);
		g_autoptr(LrgWorld3DRenderer) r = renderer_with ("hdr_lighting: true");
		g_autoptr(LrgWorld3DRenderer) cut = lrg_world3d_renderer_new ();
		g_autoptr(LrgPathTracer)      pt = lrg_path_tracer_new ();
		g_autoptr(GError)             error = NULL;
		g_auto(Pic)                   a = { NULL, 0, 0 };
		g_auto(Pic)                   b = { NULL, 0, 0 };
		LrgWorld3DView                view;
		guint                         k;
		gfloat                        real, clipped, traced = 0.0f;
		GrlColor                      black = { 0, 0, 0, 255 };

		add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 60.0f, 1.0f, 60.0f, grey);
		add_sun (world, -0.4f, -1.0f, -0.3f, intensities[i]);
		front_view (&view);
		view.target[1] = -3.0f;
		lrg_world3d_renderer_set_ambient (r, &black);
		lrg_world3d_renderer_set_ambient (cut, &black);
		a = shoot (r, world, &view, 2, NULL);
		g_assert_true (runs (r, LRG_RENDER_FEATURE_HDR_LIGHTING));
		b = shoot (cut, world, &view, 2, NULL);
		real = luma_in (&a, W / 4, H / 2, W / 2, H / 4);
		clipped = luma_in (&b, W / 4, H / 2, W / 2, H / 4);

		lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), 32, 18);
		g_object_set (lrg_path_tracer_get_settings (pt), "samples", 32u, "threads", 4u, NULL);
		lrg_path_tracer_add_world (pt, world);
		lrg_path_tracer_set_sky_color (pt, 0.0f, 0.0f, 0.0f);
		lrg_path_tracer_set_view (pt, &view, NULL);
		g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
		g_assert_no_error (error);
		for (k = 32 * 9; k < 32 * 13; k++)
		{
			gfloat c[4];

			lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), k % 32, k / 32, c);
			traced += 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
		}
		traced /= 32.0f * 4.0f;
		g_test_message ("intensity %.1f: real time %.4f (cut off %.4f), path traced %.4f", (gdouble) intensities[i],
		                (gdouble) real, (gdouble) clipped, (gdouble) traced);
		g_assert_cmpfloat_with_epsilon (real / traced, 1.0f, 0.04f);
		if (intensities[i] > 1.0f)
			g_assert_cmpfloat (clipped, <, real * 0.6f);
	}
}

/* Edges get steps in between, a still picture stands still. */
static void
test_gpu_temporal (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) off = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	g_auto(Pic)                   sharp = { NULL, 0, 0 };
	LrgWorld3DView                view;
	LrgEntity3D                  *cube = NULL;
	gint                          most = 0;

	NEED_GPU ();
	world = plain_world (&cube);
	{
		const gfloat turn[3] = { 0.0f, 0.4f, 0.3f };

		lrg_entity3d_set_rotation_euler (cube, turn);
	}
	front_view (&view);
	r = renderer_with ("temporal_antialiasing: true");
	off = lrg_world3d_renderer_new ();
	sharp = shoot (off, world, &view, 1, "temporal-off");
	a = shoot (r, world, &view, 40, "temporal-on");
	b = shoot (r, world, &view, 1, NULL);
	g_assert_cmpfloat (difference (&a, &b, &most), <, 0.2f);
	g_test_message ("frame to frame: mean %.3f, most %d", (gdouble) difference (&a, &b, NULL), most);
	g_assert_cmpint (most, <, 14);
	/* the same picture but for its edges */
	g_assert_cmpfloat (difference (&a, &sharp, NULL), <, 2.0f);
	{
		guint between = 0, stairs = 0;
		gint  x, y;

		/* pixels that are neither cube nor floor along the silhouette:
		 * red against grey, seen in the green channel */
		for (y = 20; y < H - 20; y++)
			for (x = 60; x < W - 60; x++)
			{
				const guint8 *p = a.px + ((gsize) y * W + (gsize) x) * 4;
				const guint8 *q = sharp.px + ((gsize) y * W + (gsize) x) * 4;

				between += p[0] > p[1] + 25 && p[1] > 70 && p[1] < 130;
				stairs += q[0] > q[1] + 25 && q[1] > 70 && q[1] < 130;
			}
		g_test_message ("pixels in between: %u, without it %u", between, stairs);
		g_assert_cmpuint (between, >, stairs + 40);
	}
}

/* With every noisy feature on, a picture where nothing moves does not
 * crawl: the change from frame to frame over a whole round of the noise. */
static void
test_gpu_flicker (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgMaterial)        gloss = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gfloat                        worst = 0.0f;
	gint                          i, top = 0;
	guint                         many = 0;

	NEED_GPU ();
	world = plain_world (NULL);
	gloss = paint (0.5f, 0.5f, 0.55f, 1.0f, 0.3f);
	add_shape (world, LRG_PRIMITIVE_CUBE, -1.6f, 0.1f, 0.4f, 1.6f, 0.2f, 1.6f, gloss);
	front_view (&view);
	r = renderer_with ("high");
	/* two seconds: while the exposure still settles, a frame now and then is
	 * one of 255 brighter all over, which is no flicker */
	a = shoot (r, world, &view, 120, "flicker");
	for (i = 0; i < 64; i++)
	{
		g_auto(Pic) b = shoot (r, world, &view, 1, NULL);
		gint        most = 0;
		gsize       k;

		worst = MAX (worst, difference (&a, &b, &most));
		top = MAX (top, most);
		for (k = 0; k < (gsize) W * H * 4; k++)
			many += k % 4 != 3 && ABS ((gint) a.px[k] - (gint) b.px[k]) > 10;
		pic_clear (&a);
		a = b;
		b.px = NULL;
	}
	g_test_message ("frame to frame: mean %.3f, most %d, %.2f channels a frame by more than 10", (gdouble) worst, top,
	                (gdouble) many / 64.0);
	g_assert_cmpfloat (worst, <, 0.35f);
	g_assert_cmpfloat ((gfloat) many / 64.0f, <, (gfloat) (W * H * 3) * 0.0005f);
}

/* A cube crosses the picture: where it was, the floor is the floor again. */
static void
test_gpu_ghosts (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) fresh = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	LrgWorld3DView                view;
	LrgEntity3D                  *cube = NULL;
	gint                          i;

	NEED_GPU ();
	world = plain_world (&cube);
	front_view (&view);
	r = renderer_with ("{temporal_antialiasing: true, shadows: false}");
	for (i = 0; i <= 20; i++)
	{
		lrg_entity3d_set_position_xyz (cube, -1.5f + 0.15f * (gfloat) i, 0.5f, 0.0f);
		pic_clear (&a);
		a = shoot (r, world, &view, 1, i == 20 ? "ghosts-moving" : NULL);
	}
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_VELOCITY), ==, 2);
	/* the same moment without a past */
	fresh = renderer_with ("{temporal_antialiasing: true, shadows: false}");
	b = shoot (fresh, world, &view, 1, "ghosts-fresh");
	g_test_message ("difference to a picture without a past: mean %.3f", (gdouble) difference (&a, &b, NULL));
	g_assert_cmpfloat (difference (&a, &b, NULL), <, 1.0f);
	/* the path the cube took, clear of where it is now */
	{
		gint   x0, x1, y0, y1;
		gfloat now[3], should[3];

		project (&view, -2.0f, 0.9f, 0.5f, &x0, &y0);
		project (&view, 0.7f, 0.1f, 0.5f, &x1, &y1);
		mean_in (&a, x0, y0, x1 - x0, y1 - y0, now);
		mean_in (&b, x0, y0, x1 - x0, y1 - y0, should);
		g_test_message ("behind it: %.4f %.4f, should be %.4f %.4f", (gdouble) now[0], (gdouble) now[1],
		                (gdouble) should[0], (gdouble) should[1]);
		g_assert_cmpfloat_with_epsilon (now[0] / should[0], 1.0f, 0.02f);
		g_assert_cmpfloat_with_epsilon (now[1] / should[1], 1.0f, 0.02f);
	}
}

/* After a cut the first frame is a frame of the new place only. */
static void
test_gpu_cut (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) fresh = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	g_auto(Pic)                   c = { NULL, 0, 0 };
	LrgWorld3DView                view, other;
	gint                          most = 0;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	other = view;
	other.position[0] = 1.5f;
	other.position[1] = 2.5f;
	r = renderer_with ("{level: high, auto_exposure: false}");
	pic_clear (&a);
	a = shoot (r, world, &view, 6, NULL);
	lrg_world3d_renderer_reset_history (r);
	b = shoot (r, world, &other, 1, "cut-after");
	fresh = renderer_with ("{level: high, auto_exposure: false}");
	c = shoot (fresh, world, &other, 1, "cut-fresh");
	difference (&b, &c, &most);
	g_test_message ("cut against a new renderer: %d at most", most);
	g_assert_cmpint (most, <=, 1);
}

/* A polished floor shows the cube above it. */
static void
test_gpu_reflections (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        mirror = NULL;
	g_autoptr(LrgMaterial)        rough = NULL;
	g_autoptr(LrgMaterial)        red = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) off = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gfloat                        on[3], none[3];
	gint                          x, y;

	NEED_GPU ();
	mirror = paint (0.9f, 0.9f, 0.9f, 1.0f, 0.05f);
	rough = paint (0.9f, 0.9f, 0.9f, 1.0f, 0.95f);
	red = paint (0.9f, 0.05f, 0.05f, 0.0f, 0.8f);
	add_shape (world, LRG_PRIMITIVE_CUBE, -5.0f, -0.5f, 0.0f, 10.0f, 1.0f, 20.0f, mirror);
	add_shape (world, LRG_PRIMITIVE_CUBE, 5.0f, -0.5f, 0.0f, 10.0f, 1.0f, 20.0f, rough);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 1.3f, -1.0f, 4.0f, 1.0f, 1.0f, red);
	add_sun (world, 0.1f, -0.6f, -1.0f, 1.0f);
	add_sky (world, 0.5f);
	front_view (&view);
	r = renderer_with ("{reflections: 1.0, shadows: false}");
	off = renderer_with ("{hdr_lighting: true, shadows: false}");
	a = shoot (r, world, &view, 3, "reflections-on");
	b = shoot (off, world, &view, 3, "reflections-off");
	g_assert_true (runs (r, LRG_RENDER_FEATURE_REFLECTIONS));
	/* the mirror image lies as far below the floor */
	project (&view, -1.0f, -1.3f, -0.5f, &x, &y);
	mean_in (&a, x - 4, y - 3, 8, 6, on);
	mean_in (&b, x - 4, y - 3, 8, 6, none);
	g_test_message ("mirror: %.3f %.3f %.3f, without %.3f %.3f %.3f", (gdouble) on[0], (gdouble) on[1], (gdouble) on[2],
	                (gdouble) none[0], (gdouble) none[1], (gdouble) none[2]);
	g_assert_cmpfloat (on[0], >, on[1] * 3.0f);
	g_assert_cmpfloat (none[0], <, none[1] * 1.3f);
	/* the rough half is lit by the environment either way */
	project (&view, 1.0f, -1.3f, -0.5f, &x, &y);
	mean_in (&a, x - 4, y - 3, 8, 6, on);
	mean_in (&b, x - 4, y - 3, 8, 6, none);
	g_assert_cmpfloat_with_epsilon (on[0] / none[0], 1.0f, 0.05f);
}

/* Corners darken, and a red wall lit by the sun colours the floor. */
static void
test_gpu_indirect (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = NULL;
	g_autoptr(LrgMaterial)        red = NULL;
	g_autoptr(LrgWorld3DRenderer) off = NULL;
	g_autoptr(LrgWorld3DRenderer) dark = NULL;
	g_autoptr(LrgWorld3DRenderer) bounce = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	g_auto(Pic)                   c = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gfloat                        plain[3], occluded[3], lit[3], far_plain[3], far_occluded[3];
	gint                          x, y, fx, fy;

	NEED_GPU ();
	white = paint (0.6f, 0.6f, 0.6f, 0.0f, 1.0f);
	red = paint (0.95f, 0.05f, 0.05f, 0.0f, 1.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 20.0f, 1.0f, 20.0f, white);
	add_shape (world, LRG_PRIMITIVE_CUBE, -1.5f, 1.0f, 0.0f, 1.0f, 2.0f, 4.0f, red);
	/* onto the wall's right side, along the floor */
	add_sun (world, -1.0f, -0.15f, 0.0f, 1.0f);
	add_sky (world, 0.45f);
	front_view (&view);
	off = renderer_with ("{hdr_lighting: true, shadows: false}");
	dark = renderer_with ("{ambient_occlusion: ground-truth, occlusion_radius: 1.5, shadows: false}");
	bounce = renderer_with ("{ambient_occlusion: ground-truth, indirect_light: 1.0, occlusion_radius: 1.5, shadows: false}");
	a = shoot (off, world, &view, 3, "indirect-off");
	b = shoot (dark, world, &view, 3, "indirect-occlusion");
	c = shoot (bounce, world, &view, 6, "indirect-bounce");
	g_assert_true (runs (bounce, LRG_RENDER_FEATURE_INDIRECT_LIGHT));
	project (&view, -0.75f, 0.0f, 0.5f, &x, &y);
	project (&view, 3.0f, 0.0f, 0.5f, &fx, &fy);
	mean_in (&a, x - 3, y - 2, 6, 4, plain);
	mean_in (&b, x - 3, y - 2, 6, 4, occluded);
	mean_in (&c, x - 3, y - 2, 6, 4, lit);
	mean_in (&a, fx - 3, fy - 2, 6, 4, far_plain);
	mean_in (&b, fx - 3, fy - 2, 6, 4, far_occluded);
	g_test_message ("beside the wall: plain %.3f %.3f, occluded %.3f %.3f, bounced %.3f %.3f; far %.3f %.3f",
	                (gdouble) plain[0], (gdouble) plain[1], (gdouble) occluded[0], (gdouble) occluded[1],
	                (gdouble) lit[0], (gdouble) lit[1], (gdouble) far_plain[1], (gdouble) far_occluded[1]);
	/* near an endless wall a floor sees between half and all of the sky */
	g_assert_cmpfloat (occluded[1], <, plain[1] * 0.93f);
	g_assert_cmpfloat (occluded[1], >, plain[1] * 0.45f);
	g_assert_cmpfloat_with_epsilon (far_occluded[1] / far_plain[1], 1.0f, 0.03f);
	g_assert_cmpfloat (lit[0], >, occluded[0] * 1.15f);
	g_assert_cmpfloat (lit[0] - occluded[0], >, 4.0f * (lit[1] - occluded[1]));
}

/* Whether the pixel at @i along the axis shows a plate: its edges are at even
 * and at odd pixels, and at an odd one a texel of half the resolution has a
 * pixel of the plate and one of the wall behind it. */
static gboolean
is_near (gint i)
{
	return (i >= 20 && i < 41) || (i >= 61 && i < 90);
}

/* Not a power of two: the middle of a texel is no exact number then, and
 * rounds to one side or the other. */
#define EDGE_SIZE (150)

/* the edge between the pixels @i - 1 and @i, 4 away */
static gfloat
edge_at (gint i)
{
	return ((gfloat) i - EDGE_SIZE / 2) * 4.0f / EDGE_SIZE;
}

/* A box from @from to @to along the axis and across it. */
static void
edge_box (LrgWorld3D  *world,
          guint        axis,
          gfloat       from,
          gfloat       to,
          gfloat       across_from,
          gfloat       across_to,
          gfloat       z,
          LrgMaterial *material)
{
	const gfloat c = 0.5f * (from + to), s = to - from;
	const gfloat d = 0.5f * (across_from + across_to), t = across_to - across_from;

	add_shape (world, LRG_PRIMITIVE_CUBE, axis == 0 ? c : d, axis == 0 ? d : c, z - 0.005f,
	           axis == 0 ? s : t, axis == 0 ? t : s, 0.01f, material);
}

/* Occlusion searched at half the resolution keeps to the edges of things: a
 * plate far before a wall with dark grooves is open up to its last pixel.
 * (The last pass took texels of both through the filter of the texture.) */
static void
test_gpu_indirect_edges (void)
{
	static const gchar * const names[] = { "full", "half", "half, over frames" };
	guint                      axis;

	NEED_GPU ();
	for (axis = 0; axis < 2; axis++)
	{
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(LrgMaterial)        white = paint (0.8f, 0.8f, 0.8f, 0.0f, 1.0f);
		g_autoptr(LrgWorld3DRenderer) none = renderer_with ("{hdr_lighting: true, shadows: false}");
		g_auto(Pic)                   plain = { NULL, 0, 0 };
		LrgWorld3DView                view;
		gint                          i, x, y;
		guint                         kind;

		edge_box (world, axis, edge_at (20), edge_at (41), -3.0f, 3.0f, -4.0f, white);
		edge_box (world, axis, edge_at (61), edge_at (90), -3.0f, 3.0f, -4.0f, white);
		edge_box (world, axis, -6.0f, 6.0f, -6.0f, 6.0f, -8.0f, white);
		for (i = -12; i < 12; i++)
			edge_box (world, axis, -6.0f, 6.0f, (gfloat) i * 0.5f, (gfloat) i * 0.5f + 0.25f, -7.7f, white);
		add_sky (world, 0.7f);
		lrg_world3d_view_init (&view, EDGE_SIZE, EDGE_SIZE);
		view.position[0] = view.position[1] = view.position[2] = 0.0f;
		view.target[0] = view.target[1] = 0.0f;
		view.target[2] = -1.0f;
		view.fovy = 53.130102f;
		view.near_plane = 0.1f;
		view.far_plane = 100.0f;
		lrg_world3d_renderer_set_fallback_sun (none, FALSE);
		plain = shoot (none, world, &view, 3, axis == 0 ? "edges-upright-off" : "edges-level-off");

		for (kind = 0; kind < G_N_ELEMENTS (names); kind++)
		{
			g_autoptr(LrgWorld3DRenderer) r = NULL;
			g_autofree gchar             *yaml = NULL;
			g_autofree gchar             *name = NULL;
			g_autofree gchar             *sum = NULL;
			g_auto(Pic)                   p = { NULL, 0, 0 };
			gint                          worst = 0, wall = 0;

			yaml = g_strdup_printf ("{ambient_occlusion: ground-truth, occlusion_radius: 0.5, occlusion_intensity: 2.0, "
			                        "indirect_samples: 8, indirect_half_resolution: %s, temporal_antialiasing: %s, shadows: false}",
			                        kind > 0 ? "true" : "false", kind == 2 ? "true" : "false");
			name = g_strdup_printf ("edges-%s-%u", axis == 0 ? "upright" : "level", kind);
			r = renderer_with (yaml);
			lrg_world3d_renderer_set_fallback_sun (r, FALSE);
			p = shoot (r, world, &view, kind == 2 ? 30 : 3, name);
			for (y = 0; y < p.h; y++)
				for (x = 0; x < p.w; x++)
				{
					const gsize at = ((gsize) y * (gsize) p.w + (gsize) x) * 4;
					const gint  darker = (gint) plain.px[at + 1] - (gint) p.px[at + 1];
					const gint  along = axis == 0 ? x : p.h - 1 - y;

					if (!is_near (along))
						wall = MAX (wall, darker);
					/* over the frames, an edge pixel has some of the wall in it */
					else if (kind < 2 || (is_near (along - 1) && is_near (along + 1)))
						worst = MAX (worst, darker);
				}
			sum = g_compute_checksum_for_data (G_CHECKSUM_MD5, p.px, (gsize) p.w * (gsize) p.h * 4);
			g_test_message ("%s edges, %s: plates darker by up to %d of 255, the wall by up to %d (%s)",
			                axis == 0 ? "upright" : "level", names[kind], worst, wall, sum);
			g_assert_cmpint (wall, >, 25);
			g_assert_cmpint (worst, <, 4);
		}
	}
}

/* Under an even sky, the corner of a red wall and a floor against the path
 * tracer: how much sky each point sees and what the wall gives back. */
static void
test_gpu_indirect_traced (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = NULL;
	g_autoptr(LrgMaterial)        red = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgPathTracer)      pt = lrg_path_tracer_new ();
	g_autoptr(GError)             error = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	LrgWorld3DView                view;
	const gfloat                  sky = powf (0.7f, 2.2f);
	guint                         i;

	NEED_GPU ();
	white = paint (0.8f, 0.8f, 0.8f, 0.0f, 1.0f);
	red = paint (0.95f, 0.3f, 0.3f, 0.0f, 1.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 40.0f, 1.0f, 40.0f, white);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 1.0f, -1.0f, 12.0f, 2.0f, 1.0f, red);
	add_sky (world, 0.7f);
	front_view (&view);
	view.position[1] = 3.0f;
	r = renderer_with ("{ambient_occlusion: ground-truth, indirect_light: 1.0, occlusion_radius: 2.0, "
	                   "indirect_samples: 4, temporal_antialiasing: true}");
	lrg_world3d_renderer_set_fallback_sun (r, FALSE);
	a = shoot (r, world, &view, 30, "indirect-corner");
	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), W, H);
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 48u, "threads", 4u, "denoise", FALSE, NULL);
	lrg_path_tracer_add_world (pt, world);
	lrg_path_tracer_set_sky_color (pt, sky, sky, sky);
	lrg_path_tracer_set_view (pt, &view, NULL);
	g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
	g_assert_no_error (error);
	for (i = 0; i < 3; i++)
	{
		static const gfloat z[3] = { -0.35f, 0.0f, 1.2f };
		gfloat              here[3], there[3] = { 0.0f, 0.0f, 0.0f };
		gint                x, y, k, dx, dy;

		project (&view, 0.0f, 0.0f, z[i], &x, &y);
		mean_in (&a, x - 10, y - 1, 20, 2, here);
		for (dy = -1; dy < 1; dy++)
			for (dx = -10; dx < 10; dx++)
			{
				gfloat c[4];

				lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), x + dx, y + dy, c);
				for (k = 0; k < 3; k++)
					there[k] += c[k] / 40.0f;
			}
		g_test_message ("%.2f from the wall: real time %.3f %.3f, path traced %.3f %.3f", (gdouble) (z[i] + 0.5f),
		                (gdouble) here[0], (gdouble) here[1], (gdouble) there[0], (gdouble) there[1]);
		g_assert_cmpfloat_with_epsilon (here[0] / there[0], 1.0f, 0.15f);
		g_assert_cmpfloat_with_epsilon (here[1] / there[1], 1.0f, 0.2f);
	}
}

/* The penumbra widens with the distance from the caster. */
static void
test_gpu_soft_shadows (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gint                          widths[2];
	gint                          i;

	NEED_GPU ();
	white = paint (0.7f, 0.7f, 0.7f, 0.0f, 1.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 40.0f, 1.0f, 40.0f, white);
	/* a wall whose shadow falls to -X: its long edge is 4 up */
	add_shape (world, LRG_PRIMITIVE_CUBE, 2.0f, 2.0f, -1.5f, 0.2f, 4.0f, 3.0f, white);
	add_sun (world, -1.0f, -1.0f, 0.0f, 1.0f);
	lrg_world3d_view_init (&view, 480, 270);
	view.position[0] = 0.0f;
	view.position[1] = 9.0f;
	view.position[2] = 0.01f;
	view.fovy = 50.0f;
	view.up[1] = 0.0f;
	view.up[2] = -1.0f;
	r = renderer_with ("{sun_angle: 8.0, shadow_samples: 64, shadow_strength: 1.0, temporal_antialiasing: true}");
	a = shoot (r, world, &view, 30, "soft-shadows");
	g_assert_true (runs (r, LRG_RENDER_FEATURE_SOFT_SHADOWS));
	/* across the side edge at z = 0, near the foot and near the top */
	for (i = 0; i < 2; i++)
	{
		gint   x, y, from, to, k;
		gfloat lit, shade;

		project (&view, i == 0 ? 1.6f : -1.2f, 0.0f, -0.6f, &x, &from);
		project (&view, i == 0 ? 1.6f : -1.2f, 0.0f, 0.6f, &x, &to);
		shade = luma_in (&a, x - 1, from, 3, 2);
		lit = luma_in (&a, x - 1, to, 3, 2);
		g_assert_cmpfloat (lit, >, shade * 1.5f);
		widths[i] = 0;
		for (k = from; k <= to; k++)
		{
			gfloat f = (luma_in (&a, x - 1, k, 3, 1) - shade) / (lit - shade);

			widths[i] += f > 0.1f && f < 0.9f;
		}
		(void) y;
	}
	g_test_message ("penumbra: %d pixels at the foot, %d at the top", widths[0], widths[1]);
	g_assert_cmpint (widths[1], >=, widths[0] * 2);
	g_assert_cmpint (widths[1], >=, 6);
}

/* A gap the shadow map's bias leaves is closed. */
static void
test_gpu_contact (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) off = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gint                          x, y;
	gfloat                        with, without;

	NEED_GPU ();
	white = paint (0.7f, 0.7f, 0.7f, 0.0f, 1.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 40.0f, 1.0f, 40.0f, white);
	/* a tile 4 cm high: less than a texel of the shadow map */
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.02f, 0.0f, 0.6f, 0.04f, 0.6f, white);
	add_sun (world, -1.0f, -0.7f, 0.2f, 1.0f);
	front_view (&view);
	view.position[1] = 0.9f;
	view.position[2] = 1.6f;
	view.target[1] = 0.0f;
	r = renderer_with ("{contact_shadows: true, shadow_resolution: 256, contact_length: 0.15}");
	off = renderer_with ("{hdr_lighting: true, shadow_resolution: 256}");
	a = shoot (r, world, &view, 2, "contact-on");
	b = shoot (off, world, &view, 2, "contact-off");
	g_assert_true (runs (r, LRG_RENDER_FEATURE_CONTACT_SHADOWS));
	project (&view, -0.32f, 0.0f, 0.1f, &x, &y);
	with = luma_in (&a, x - 1, y - 1, 2, 3);
	without = luma_in (&b, x - 1, y - 1, 2, 3);
	g_test_message ("at the foot of the tile: %.3f with, %.3f without", (gdouble) with, (gdouble) without);
	g_assert_cmpfloat (with, <, without * 0.7f);
	/* the open floor on the lit side is not touched */
	project (&view, 0.6f, 0.0f, 0.4f, &x, &y);
	g_assert_cmpfloat_with_epsilon (luma_in (&a, x, y, 4, 4) / luma_in (&b, x, y, 4, 4), 1.0f, 0.03f);
}

/* The exposure follows the light, over time, within its limits. */
static void
test_gpu_exposure (void)
{
	g_autoptr(LrgWorld3D)         bright = lrg_world3d_new ();
	g_autoptr(LrgWorld3D)         dark = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_auto(Pic)                   p = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gfloat                        day, dusk, later, settled, cut;

	NEED_GPU ();
	white = paint (0.9f, 0.9f, 0.9f, 0.0f, 1.0f);
	add_shape (bright, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 60.0f, 1.0f, 60.0f, white);
	add_shape (dark, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 60.0f, 1.0f, 60.0f, white);
	add_sun (bright, 0.0f, -1.0f, -0.1f, 1.4f);
	add_sky (bright, 0.9f);
	add_sun (dark, 0.0f, -1.0f, -0.1f, 0.2f);
	add_sky (dark, 0.15f);
	front_view (&view);
	r = renderer_with ("{hdr_lighting: true, auto_exposure: true, max_exposure: 4.0, adaptation_to_dark: 1.0}");
	lrg_world3d_renderer_set_frame_time (r, 100.0f);
	p = shoot (r, bright, &view, 1, "exposure-day");
	day = lrg_world3d_renderer_get_exposure (r);
	/* a frame of a tenth of a second later nothing jumped */
	pic_clear (&p);
	p = shoot (r, dark, &view, 1, NULL);
	dusk = lrg_world3d_renderer_get_exposure (r);
	pic_clear (&p);
	p = shoot (r, dark, &view, 9, NULL);
	later = lrg_world3d_renderer_get_exposure (r);
	pic_clear (&p);
	p = shoot (r, dark, &view, 90, "exposure-night");
	settled = lrg_world3d_renderer_get_exposure (r);
	g_test_message ("day %.2f, a frame later %.2f, a second %.2f, ten more %.2f", (gdouble) day, (gdouble) dusk,
	                (gdouble) later, (gdouble) settled);
	g_assert_cmpfloat (day, <, -0.5f);
	g_assert_cmpfloat (dusk - day, <, 0.6f);
	g_assert_cmpfloat (later, >, day + 1.0f);
	g_assert_cmpfloat (settled, >, later + 0.3f);
	g_assert_cmpfloat (settled, <=, 4.01f);
	/* 1 - 1 / e of the way after a second */
	g_assert_cmpfloat_with_epsilon ((later - day) / (settled - day), 0.632f, 0.05f);

	/* a cut does not wait */
	lrg_world3d_renderer_reset_history (r);
	pic_clear (&p);
	p = shoot (r, bright, &view, 1, NULL);
	cut = lrg_world3d_renderer_get_exposure (r);
	g_assert_cmpfloat_with_epsilon (cut, day, 0.05f);
}

/* A camera entity with a lens, in the call every game makes. */
static void
test_gpu_physical_camera (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = NULL;
	g_autoptr(LrgMaterial)        black = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(GrlRenderTexture)   target = NULL;
	LrgEntity3D                  *entity;
	LrgCameraComponent           *camera;
	LrgPhysicalCamera            *lens;
	Pic                           p[4];
	gfloat                        contrast[3];
	gint                          i;

	NEED_GPU ();
	white = paint (0.9f, 0.9f, 0.9f, 0.0f, 1.0f);
	black = paint (0.02f, 0.02f, 0.02f, 0.0f, 1.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, -20.0f, 40.0f, 40.0f, 0.5f, white);
	for (i = -8; i <= 8; i++)
		add_shape (world, LRG_PRIMITIVE_CUBE, (gfloat) i, 0.0f, -19.5f, 0.5f, 40.0f, 0.2f, black);
	add_sun (world, 0.0f, -0.1f, -1.0f, 0.8f);
	entity = lrg_entity3d_new_with_name ("Camera");
	camera = lrg_camera_component_new ();
	lens = lrg_physical_camera_new ();
	lrg_entity3d_add_component (entity, LRG_COMPONENT (camera));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (lens));
	lrg_world3d_add_entity (world, entity);
	lrg_camera_component_make_current (camera);
	lrg_physical_camera_set_focal_length (lens, 85.0f);
	lrg_physical_camera_set_f_number (lens, 1.4f);
	lrg_physical_camera_set_shutter_angle (lens, 0.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);

	r = lrg_world3d_renderer_new ();
	target = grl_render_texture_new (W, H);
	for (i = 0; i < 4; i++)
	{
		/* in focus, out of focus, the switch, exposed a stop brighter */
		lrg_physical_camera_set_focus_distance (lens, i == 0 || i == 3 ? 19.4f : 1.2f);
		lrg_world3d_renderer_set_physical_camera (r, i != 2);
		g_object_set (lens, "exposure-compensation", i == 3 ? -1.0f : 0.0f, NULL);
		BeginDrawing ();
		g_assert_true (lrg_world3d_renderer_render (r, world, NULL, target, 0, 0));
		EndDrawing ();
		{
			static const gchar *const names[] = { "lens-sharp", "lens-blurred", "lens-off", "lens-darker" };

			p[i] = read_back (target, names[i]);
		}
		g_assert_cmpint (runs (r, LRG_RENDER_FEATURE_DEPTH_OF_FIELD), ==, i != 2);
	}
	for (i = 0; i < 3; i++)
	{
		gfloat low = 1.0f, high = 0.0f;
		gint   x;

		for (x = 80; x < 160; x++)
		{
			gfloat l = luma_in (&p[i], x, H / 2, 1, 1);

			low = MIN (low, l);
			high = MAX (high, l);
		}
		contrast[i] = (high - low) / (high + low);
	}
	g_test_message ("contrast of the stripes: %.3f in focus, %.3f out of focus, %.3f without the lens", (gdouble) contrast[0],
	                (gdouble) contrast[1], (gdouble) contrast[2]);
	g_assert_cmpfloat (contrast[0], >, 0.8f);
	g_assert_cmpfloat (contrast[1], <, contrast[0] * 0.6f);
	g_assert_cmpfloat (contrast[2], >, 0.8f);
	g_assert_cmpfloat_with_epsilon (luma_in (&p[3], 0, 0, W, H) / luma_in (&p[0], 0, 0, W, H), 0.5f, 0.03f);

	/* the lens decides the field of view: 24 mm shows twice as much */
	{
		gfloat fov = 0.0f;

		lrg_physical_camera_set_focal_length (lens, 24.0f);
		fov = lrg_camera_component_get_fov (camera);
		g_assert_cmpfloat_with_epsilon (fov, lrg_physical_camera_get_fov (lens, 0.0f), 0.01f);
	}
	for (i = 0; i < 4; i++)
		pic_clear (&p[i]);
	g_object_unref (camera);
	g_object_unref (lens);
	g_object_unref (entity);
}

/* How many pixels of row @y are neither the thing nor what is behind it. */
static gint
edge_width (const Pic *p,
            gint       y)
{
	const guint8 *row = p->px + (gsize) y * (gsize) p->w * 4;
	gint          x, n = 0, low = 255, high = 0;

	for (x = 0; x < p->w; x++)
	{
		low = MIN (low, row[x * 4 + 1]);
		high = MAX (high, row[x * 4 + 1]);
	}
	g_assert_cmpint (high, >, low + 100);
	for (x = 0; x < p->w; x++)
		n += row[x * 4 + 1] > low + 12 && row[x * 4 + 1] < high - 12;
	return n;
}

/* Motion blur along the way of what moves, by the shutter. */
static void
test_gpu_motion_blur (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        white = NULL;
	g_autoptr(LrgMaterial)        black = NULL;
	LrgEntity3D                  *cube;
	LrgWorld3DView                view;
	LrgCameraShot                 shot;
	gint                          widths[3], k, i;

	NEED_GPU ();
	white = paint (1.0f, 1.0f, 1.0f, 0.0f, 1.0f);
	black = paint (0.0f, 0.0f, 0.0f, 0.0f, 1.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, -4.0f, 60.0f, 60.0f, 0.5f, black);
	cube = add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.6f, 0.0f, 1.6f, 1.6f, 0.2f, white);
	add_sun (world, 0.0f, 0.0f, -1.0f, 1.0f);
	front_view (&view);
	view.position[1] = view.target[1] = 0.6f;
	lrg_camera_shot_init (&shot, W, H);
	shot.view = view;
	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
		g_auto(Pic)                   p = { NULL, 0, 0 };

		shot.shutter_angle = 180.0f * (gfloat) k;
		lrg_world3d_renderer_set_camera_shot (r, &shot);
		for (i = 0; i < 4; i++)
		{
			lrg_entity3d_set_position_xyz (cube, -0.6f + 0.35f * (gfloat) i, 0.6f, 0.0f);
			pic_clear (&p);
			p = shoot (r, world, &view, 1, i == 3 ? (k == 0 ? "shutter-0" : k == 1 ? "shutter-180" : "shutter-360") : NULL);
		}
		widths[k] = edge_width (&p, H / 2);
	}
	/* 0.35 units a frame are about 9.6 pixels */
	g_test_message ("soft pixels on both edges: %d, %d, %d", widths[0], widths[1], widths[2]);
	g_assert_cmpint (widths[0], <=, 2);
	g_assert_cmpint (widths[1], >=, 4);
	g_assert_cmpint (widths[1], <=, 14);
	g_assert_cmpint (widths[2], >, widths[1] + 2);
}

/* A mesh whose bones move, not its entity, blurs too. */
static void
test_gpu_skinned (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)     black = NULL;
	g_autoptr(LrgSkinnedMesh)  mesh = NULL;
	g_autoptr(GError)          error = NULL;
	LrgSkinnedModelComponent  *component;
	LrgEntity3D               *entity;
	LrgWorld3DView             view;
	LrgCameraShot              shot;
	const gfloat               positions[12] = { -0.8f, -0.8f, 0.0f, 0.8f, -0.8f, 0.0f, 0.8f, 0.8f, 0.0f, -0.8f, 0.8f, 0.0f };
	const gfloat               normals[12] = { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 };
	const guint8               bones[16] = { 0 };
	gfloat                     weights[16];
	const guint32              indices[6] = { 0, 1, 2, 0, 2, 3 };
	gint                       widths[2], k, i;

	NEED_GPU ();
	memset (weights, 0, sizeof weights);
	for (i = 0; i < 4; i++)
		weights[i * 4] = 1.0f;
	black = paint (0.0f, 0.0f, 0.0f, 0.0f, 1.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, -4.0f, 60.0f, 60.0f, 0.5f, black);
	add_sun (world, 0.0f, 0.0f, -1.0f, 1.0f);
	mesh = lrg_skinned_mesh_new (1);
	g_assert_true (lrg_skinned_mesh_set_geometry (mesh, 4, positions, normals, NULL, NULL, bones, weights, 6, indices, &error));
	g_assert_no_error (error);
	component = g_object_new (LRG_TYPE_SKINNED_MODEL_COMPONENT, NULL);
	lrg_skinned_model_component_set_skinned_mesh (component, mesh);
	entity = lrg_entity3d_new_with_name ("Skinned");
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_entity3d_set_position_xyz (entity, 0.0f, 0.6f, 0.0f);
	lrg_world3d_add_entity (world, entity);
	front_view (&view);
	view.position[1] = view.target[1] = 0.6f;
	lrg_camera_shot_init (&shot, W, H);
	shot.view = view;
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
		g_auto(Pic)                   p = { NULL, 0, 0 };

		shot.shutter_angle = 360.0f * (gfloat) k;
		lrg_world3d_renderer_set_camera_shot (r, &shot);
		for (i = 0; i < 4; i++)
		{
			gfloat pose[16];

			lrg_math3d_identity (pose);
			pose[12] = -0.6f + 0.35f * (gfloat) i;
			lrg_skinned_model_component_set_palette (component, pose, 1);
			pic_clear (&p);
			p = shoot (r, world, &view, 1, i == 3 ? (k == 0 ? "skinned-still" : "skinned-blurred") : NULL);
		}
		widths[k] = edge_width (&p, H / 2);
	}
	g_test_message ("soft pixels on both edges: %d closed, %d open", widths[0], widths[1]);
	g_assert_cmpint (widths[1], >=, widths[0] + 6);
	g_object_unref (component);
	g_object_unref (entity);
}

/* The coat, the sheen and the rest of a ball, against the path tracer. */
static void
test_gpu_layers (void)
{
	static const gchar *const names[] = { "coat", "sheen", "glass-like", "plain", "brushed", "brushed-across" };
	guint                     i;

	NEED_GPU ();
	for (i = 0; i < 6; i++)
	{
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(LrgMaterial)        m = paint (0.35f, 0.08f, 0.06f, i > 3 ? 1.0f : 0.0f, i > 3 ? 0.6f : 0.7f);
		g_autoptr(LrgWorld3DRenderer) r = renderer_with ("{hdr_lighting: true, layered_materials: true, shadows: false}");
		g_autoptr(LrgWorld3DRenderer) off = renderer_with ("{hdr_lighting: true, shadows: false}");
		g_autoptr(LrgPathTracer)      pt = lrg_path_tracer_new ();
		g_autoptr(GError)             error = NULL;
		g_autofree gchar             *shot = g_strdup_printf ("layers-%s", names[i]);
		g_auto(Pic)                   a = { NULL, 0, 0 };
		g_auto(Pic)                   b = { NULL, 0, 0 };
		GrlColor                      none = { 0, 0, 0, 255 };
		LrgWorld3DView                view;
		gfloat                        real, plain, traced = 0.0f;
		gint                          x, y;

		if (i == 0)
		{
			lrg_material_set_clearcoat (m, 1.0f);
			lrg_material_set_clearcoat_roughness (m, 0.35f);
		}
		else if (i == 1)
		{
			lrg_material_set_sheen (m, 1.0f);
			lrg_material_set_sheen_roughness (m, 0.4f);
		}
		else if (i == 2)
			lrg_material_set_ior (m, 2.4f);
		else if (i > 3)
			lrg_material_set_anisotropy (m, i == 4 ? 0.8f : -0.8f);
		add_shape (world, LRG_PRIMITIVE_UV_SPHERE, 0.0f, 0.6f, 0.0f, 2.4f, 2.4f, 2.4f, m);
		add_sun (world, -0.5f, -0.7f, -0.6f, 0.9f);
		front_view (&view);
		view.position[1] = view.target[1] = 0.6f;
		lrg_world3d_renderer_set_flags (r, LRG_WORLD3D_RENDER_FLAG_CLEAR);
		lrg_world3d_renderer_set_flags (off, LRG_WORLD3D_RENDER_FLAG_CLEAR);
		lrg_world3d_renderer_set_background (r, &none);
		lrg_world3d_renderer_set_background (off, &none);
		lrg_world3d_renderer_set_ambient (r, &none);
		lrg_world3d_renderer_set_ambient (off, &none);
		a = shoot (r, world, &view, 2, shot);
		b = shoot (off, world, &view, 2, NULL);
		real = luma_in (&a, 0, 0, W, H);
		plain = luma_in (&b, 0, 0, W, H);

		lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), W, H);
		g_object_set (lrg_path_tracer_get_settings (pt), "samples", 24u, "threads", 4u, "denoise", FALSE, NULL);
		lrg_path_tracer_add_world (pt, world);
		lrg_path_tracer_set_sky_color (pt, 0.0f, 0.0f, 0.0f);
		lrg_path_tracer_set_view (pt, &view, NULL);
		g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
		g_assert_no_error (error);
		for (y = 0; y < H; y++)
			for (x = 0; x < W; x++)
			{
				gfloat c[4];

				lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), x, y, c);
				traced += MIN (0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2], 1.0f);
			}
		traced /= (gfloat) (W * H);
		g_test_message ("%s: real time %.5f (without layers %.5f), path traced %.5f", names[i], (gdouble) real,
		                (gdouble) plain, (gdouble) traced);
		/* the shader loses the light that the facets of rough metal pass on
		 * to each other: 18 % here without any brushing */
		g_assert_cmpfloat_with_epsilon (real / traced, 1.0f, i > 3 ? 0.26f : 0.12f);
		if (i < 3)
			g_assert_cmpfloat (fabsf (real - plain), >, plain * 0.05f);
		else if (i > 3)
			g_assert_cmpfloat (difference (&a, &b, NULL), >, 1.0f);
		else
			g_assert_cmpfloat_with_epsilon (real / plain, 1.0f, 0.001f);
	}
}

/* Light shines through what is thin, and not through what is thick. */
static void
test_gpu_subsurface (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        wax = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) off = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	GrlColor                      none = { 0, 0, 0, 255 };
	LrgWorld3DView                view;
	gfloat                        thin[3], thick[3], before[3];
	gint                          x, y;

	NEED_GPU ();
	wax = paint (0.9f, 0.8f, 0.7f, 0.0f, 0.6f);
	lrg_material_set_subsurface (wax, 1.0f);
	lrg_material_set_subsurface_radius (wax, 0.2f);
	add_shape (world, LRG_PRIMITIVE_CUBE, -1.2f, 0.6f, 0.0f, 1.2f, 1.6f, 0.1f, wax);
	add_shape (world, LRG_PRIMITIVE_CUBE, 1.2f, 0.6f, -0.9f, 1.2f, 1.6f, 1.9f, wax);
	add_sun (world, 0.05f, -0.1f, 1.0f, 1.0f);   /* toward the eye: from behind */
	front_view (&view);
	view.position[1] = view.target[1] = 0.6f;
	r = renderer_with ("{layered_materials: true, shadow_strength: 1.0, shadow_resolution: 2048}");
	off = renderer_with ("{hdr_lighting: true, shadow_strength: 1.0, shadow_resolution: 2048}");
	lrg_world3d_renderer_set_ambient (r, &none);
	lrg_world3d_renderer_set_ambient (off, &none);
	a = shoot (r, world, &view, 2, "subsurface-on");
	b = shoot (off, world, &view, 2, "subsurface-off");
	project (&view, -1.2f, 0.6f, 0.05f, &x, &y);
	mean_in (&a, x - 6, y - 6, 12, 12, thin);
	mean_in (&b, x - 6, y - 6, 12, 12, before);
	project (&view, 1.2f, 0.6f, 0.05f, &x, &y);
	mean_in (&a, x - 6, y - 6, 12, 12, thick);
	g_test_message ("from behind: thin %.4f %.4f %.4f, thick %.4f, thin without %.4f", (gdouble) thin[0], (gdouble) thin[1],
	                (gdouble) thin[2], (gdouble) thick[0], (gdouble) before[0]);
	g_assert_cmpfloat (before[0], <, 0.002f);
	g_assert_cmpfloat (thin[0], >, 0.08f);
	g_assert_cmpfloat (thin[0], >, thin[2] * 1.5f);   /* red goes furthest */
	g_assert_cmpfloat (thick[0], <, thin[0] * 0.05f);
}

/* Half the pixels, about the same picture. */
static void
test_gpu_upscale (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) full = NULL;
	g_autoptr(LrgWorld3DRenderer) half = NULL;
	g_autoptr(LrgWorld3DRenderer) stretched = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	g_auto(Pic)                   c = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gint                          w = 0, h = 0;
	gfloat                        up, stretch;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	full = renderer_with ("{temporal_antialiasing: true}");
	half = renderer_with ("{temporal_antialiasing: true, render_scale: 0.5}");
	stretched = renderer_with ("{render_scale: 0.5}");
	a = shoot (full, world, &view, 40, "upscale-full");
	b = shoot (half, world, &view, 60, "upscale-half");
	c = shoot (stretched, world, &view, 2, "upscale-stretched");
	lrg_world3d_renderer_get_render_size (half, &w, &h);
	g_assert_cmpint (w, ==, W / 2);
	g_assert_cmpint (h, ==, H / 2);
	g_assert_true (runs (half, LRG_RENDER_FEATURE_UPSCALING));
	up = difference (&a, &b, NULL);
	stretch = difference (&a, &c, NULL);
	g_test_message ("difference to the full size: %.3f over the frames, %.3f stretched", (gdouble) up, (gdouble) stretch);
	g_assert_cmpfloat (up, <, 1.5f);
	g_assert_cmpfloat (up, <, stretch * 0.75f);
}

/* Two pictures a frame, each with its own past; a still in between. */
static void
test_gpu_histories (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) alone = NULL;
	g_autoptr(GrlImage)           still = NULL;
	g_autoptr(GError)             error = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	LrgWorld3DView                left, right;
	gint                          i, most = 0;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&left);
	right = left;
	right.position[0] = 5.0f;
	right.position[1] = 3.0f;
	right.position[2] = -2.0f;
	r = renderer_with ("{level: high, auto_exposure: false}");
	alone = renderer_with ("{level: high, auto_exposure: false}");
	for (i = 0; i < 12; i++)
	{
		g_auto(Pic) other = { NULL, 0, 0 };

		lrg_world3d_renderer_set_history_id (r, 7);
		other = shoot (r, world, &right, 1, NULL);
		lrg_world3d_renderer_set_history_id (r, 0);
		pic_clear (&a);
		a = shoot (r, world, &left, 1, i == 11 ? "history-two" : NULL);
		if (i == 5)
		{
			/* a photo of the scene, twice the size, with its reflections */
			LrgWorld3DView photo = right;

			still = lrg_world3d_renderer_capture_still_view (r, world, &photo, 2, 0, &error);
			g_assert_no_error (error);
			g_assert_cmpint (grl_image_get_width (still), ==, W);
			g_assert_true (runs (r, LRG_RENDER_FEATURE_REFLECTIONS));
			g_assert_false (runs (r, LRG_RENDER_FEATURE_TEMPORAL_ANTIALIASING));
		}
	}
	b = shoot (alone, world, &left, 12, "history-alone");
	difference (&a, &b, &most);
	g_test_message ("beside another picture against alone: %d at most", most);
	g_assert_cmpint (most, <=, 1);
}

/* A film drawn with the game's renderer has the quality too, by any of its
 * lenses, and the game does not notice. */
static void
test_gpu_film (void)
{
	g_autoptr(LrgWorld3D)              world = NULL;
	g_autoptr(LrgWorld3DRenderer)      r = NULL;
	g_autoptr(LrgWorld3DRenderer)      alone = NULL;
	g_autoptr(LrgWorld3DFrameRenderer) film = NULL;
	g_autoptr(LrgHdrImage)             out = NULL;
	g_autoptr(GError)                  error = NULL;
	g_auto(Pic)                        a = { NULL, 0, 0 };
	g_auto(Pic)                        b = { NULL, 0, 0 };
	LrgWorld3DView                     view;
	LrgCameraShot                      shot;
	LrgFrameSample                     sample;
	gint                               dof, most = 0;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	r = renderer_with ("{level: high, auto_exposure: false}");
	alone = renderer_with ("{level: high, auto_exposure: false}");
	a = shoot (r, world, &view, 4, NULL);
	lrg_camera_shot_init (&shot, W, H);
	shot.view = view;
	shot.f_number = 2.8f;
	shot.focus_distance = 6.0f;
	memset (&sample, 0, sizeof sample);
	sample.count = 1;
	film = lrg_world3d_frame_renderer_new (r);
	out = lrg_hdr_image_new (W, H);
	for (dof = LRG_FRAME_DOF_OFF; dof <= LRG_FRAME_DOF_LENS; dof++)
	{
		const gfloat *d;
		gfloat        sum = 0.0f;
		gsize         i;

		lrg_world3d_frame_renderer_set_dof (film, (LrgFrameDof) dof);
		g_assert_true (lrg_frame_renderer_begin (LRG_FRAME_RENDERER (film), W, H, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_frame_renderer_render (LRG_FRAME_RENDERER (film), world, &shot, &sample, out, &error));
		g_assert_no_error (error);
		g_assert_true (runs (r, LRG_RENDER_FEATURE_REFLECTIONS));
		g_assert_true (runs (r, LRG_RENDER_FEATURE_TONE_MAP));
		g_assert_false (runs (r, LRG_RENDER_FEATURE_DEPTH_OF_FIELD));
		lrg_frame_renderer_end (LRG_FRAME_RENDERER (film));
		d = lrg_hdr_image_get_data (out, NULL);
		for (i = 0; i < (gsize) W * H * 3; i++)
			sum += d[i];
		sum /= (gfloat) (W * H * 3);
		g_test_message ("mean of a film frame, lens %d: %.3f", dof, (gdouble) sum);
		g_assert_cmpfloat (sum, >, 0.05f);
		g_assert_cmpfloat (sum, <, 0.8f);
	}
	pic_clear (&a);
	a = shoot (r, world, &view, 4, NULL);
	b = shoot (alone, world, &view, 8, NULL);
	difference (&a, &b, &most);
	g_assert_cmpint (most, <=, 1);
}

/* What was remembered long ago does not count: the quality back after a
 * while, a shutter that opens after a while without one. */
static void
test_gpu_stale (void)
{
	static const gchar *const why[2] = { "quality", "shutter" };
	gint                      kind;

	NEED_GPU ();
	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
		g_autoptr(LrgWorld3DRenderer) fresh = lrg_world3d_renderer_new ();
		g_autoptr(LrgWorld3D)         world = NULL;
		g_autoptr(LrgRenderQuality)   q = lrg_render_quality_new_from_data ("{level: high, auto_exposure: false}", -1, NULL);
		g_auto(Pic)                   a = { NULL, 0, 0 };
		g_auto(Pic)                   b = { NULL, 0, 0 };
		LrgWorld3DView                view;
		LrgCameraShot                 shot;
		LrgEntity3D                  *cube = NULL;
		gint                          most = 0;

		world = plain_world (&cube);
		front_view (&view);
		lrg_camera_shot_init (&shot, W, H);
		shot.view = view;
		shot.f_number = 16.0f;
		shot.focus_distance = 6.0f;
		shot.shutter_angle = 360.0f;
		if (kind == 0)
			lrg_world3d_renderer_set_quality (r, q);
		lrg_world3d_renderer_set_camera_shot (r, &shot);
		a = shoot (r, world, &view, 3, NULL);

		/* a while without it, in which camera and cube go elsewhere */
		lrg_world3d_renderer_set_quality (r, NULL);
		if (kind == 0)
			lrg_world3d_renderer_set_camera_shot (r, NULL);
		else
		{
			shot.shutter_angle = 0.0f;
			lrg_world3d_renderer_set_camera_shot (r, &shot);
		}
		lrg_entity3d_set_position_xyz (cube, 1.0f, 0.5f, 0.0f);
		if (kind == 0)
		{
			shot.view.position[0] = 0.8f;
			view = shot.view;
		}
		pic_clear (&a);
		a = shoot (r, world, &view, 2, NULL);

		if (kind == 0)
		{
			lrg_world3d_renderer_set_quality (r, q);
			lrg_world3d_renderer_set_quality (fresh, q);
		}
		shot.shutter_angle = 360.0f;
		lrg_world3d_renderer_set_camera_shot (r, &shot);
		lrg_world3d_renderer_set_camera_shot (fresh, &shot);
		pic_clear (&a);
		a = shoot (r, world, &view, 1, kind == 0 ? "stale-quality" : "stale-shutter");
		b = shoot (fresh, world, &view, 1, "stale-fresh");
		difference (&a, &b, &most);
		g_test_message ("%s back against a new renderer: %d at most", why[kind], most);
		g_assert_cmpint (most, <=, 1);
	}
}

/* A cutscene that forgets to announce its cuts: into it, a longer lens from
 * the same place, and back to the game.  One that starts where the game's
 * camera stands goes on with its picture. */
static void
test_gpu_shot_cuts (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_auto(Pic)                   settled = { NULL, 0, 0 };
	g_auto(Pic)                   same = { NULL, 0, 0 };
	LrgWorld3DView                view;
	LrgCameraShot                 shot;
	gint                          step;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	r = renderer_with ("{level: high, auto_exposure: false}");
	lrg_camera_shot_init (&shot, W, H);
	shot.view = view;
	shot.shutter_angle = 360.0f;
	settled = shoot (r, world, &view, 16, NULL);
	lrg_world3d_renderer_set_camera_shot (r, &shot);
	same = shoot (r, world, &view, 1, NULL);
	g_assert_cmpfloat (difference (&settled, &same, NULL), <, 0.2f);
	lrg_world3d_renderer_set_camera_shot (r, NULL);
	pic_clear (&same);
	same = shoot (r, world, &view, 16, NULL);

	shot.view.position[0] = 2.0f;
	shot.view.target[0] = 2.0f;
	for (step = 0; step < 3; step++)
	{
		g_autoptr(LrgWorld3DRenderer) fresh = renderer_with ("{level: high, auto_exposure: false}");
		g_auto(Pic)                   a = { NULL, 0, 0 };
		g_auto(Pic)                   b = { NULL, 0, 0 };
		gint                          most = 0;

		if (step == 1)
			shot.view.fovy = 20.0f;
		lrg_world3d_renderer_set_camera_shot (r, step < 2 ? &shot : NULL);
		lrg_world3d_renderer_set_camera_shot (fresh, step < 2 ? &shot : NULL);
		a = shoot (r, world, &view, 1, NULL);
		b = shoot (fresh, world, &view, 1, NULL);
		difference (&a, &b, &most);
		g_test_message ("unannounced cut %d against a new renderer: %d at most", step, most);
		g_assert_cmpint (most, <=, 1);
	}
}

/* Split screen: each half has its camera, and another camera in one half is
 * a cut there and only there. */
static void
test_gpu_split_cameras (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) fresh = NULL;
	LrgCamera3D                  *cameras[3];
	g_autoptr(GrlRenderTexture)   target = NULL;
	g_auto(Pic)                   settled = { NULL, 0, 0 };
	g_auto(Pic)                   same = { NULL, 0, 0 };
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	gint                          i, most = 0;

	NEED_GPU ();
	world = plain_world (NULL);
	for (i = 0; i < 3; i++)
	{
		cameras[i] = lrg_camera3d_new ();
		lrg_camera3d_set_position_xyz (cameras[i], 1.5f * (gfloat) i, 1.6f, 6.0f);
		lrg_camera3d_set_target_xyz (cameras[i], 1.5f * (gfloat) i, 0.6f, 0.0f);
	}
	r = renderer_with ("{level: high, auto_exposure: false}");
	fresh = renderer_with ("{level: high, auto_exposure: false}");
	target = grl_render_texture_new (W, H);
	for (i = 0; i < 18; i++)
	{
		BeginDrawing ();
		lrg_world3d_renderer_set_history_id (r, 0);
		g_assert_true (lrg_world3d_renderer_render (r, world, cameras[0], target, 0, 0));
		if (i == 16)
			settled = read_back (target, NULL);
		if (i == 17)
			same = read_back (target, NULL);
		/* the right half changes its camera in frame 16 */
		lrg_world3d_renderer_set_history_id (r, 1);
		g_assert_true (lrg_world3d_renderer_render (r, world, cameras[i < 16 ? 1 : 2], target, 0, 0));
		if (i == 16)
			a = read_back (target, "split-cut");
		EndDrawing ();
	}
	BeginDrawing ();
	g_assert_true (lrg_world3d_renderer_render (fresh, world, cameras[2], target, 0, 0));
	EndDrawing ();
	b = read_back (target, NULL);
	difference (&a, &b, &most);
	g_test_message ("a new camera in one half against a new renderer: %d at most", most);
	g_assert_cmpint (most, <=, 1);
	g_assert_cmpfloat (difference (&settled, &same, NULL), <, 0.2f);
	for (i = 0; i < 3; i++)
		g_object_unref (cameras[i]);
}

/* The frame debugger notes a frame once, also a first one that is drawn
 * twice, and drawing it again changes nothing for the game. */
static void
test_gpu_replay (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) alone = NULL;
	g_autoptr(LrgFrameCapture)    capture = NULL;
	g_autoptr(GError)             error = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	LrgWorld3DView                view;
	guint                         first;
	gint                          i, most = 0;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	r = renderer_with ("high");
	alone = renderer_with ("high");
	capture = lrg_frame_capture_new ();
	lrg_world3d_renderer_set_frame_capture (r, capture);
	lrg_frame_capture_arm (capture);
	a = shoot (r, world, &view, 1, NULL);
	first = lrg_frame_capture_get_n_calls (capture);
	g_assert_cmpuint (first, >, 0);
	lrg_frame_capture_arm (capture);
	pic_clear (&a);
	a = shoot (r, world, &view, 1, NULL);
	g_assert_cmpuint (lrg_frame_capture_get_n_calls (capture), ==, first);
	for (i = 0; i < 3; i++)
	{
		BeginDrawing ();
		lrg_frame_capture_set_scrub (capture, i);
		g_assert_true (lrg_frame_capture_replay (capture, &error));
		g_assert_no_error (error);
		EndDrawing ();
	}
	lrg_frame_capture_set_scrub (capture, -1);
	pic_clear (&a);
	a = shoot (r, world, &view, 2, "replay-after");
	b = shoot (alone, world, &view, 4, "replay-alone");
	difference (&a, &b, &most);
	g_test_message ("after three replays: %d at most", most);
	g_assert_cmpint (most, <=, 1);
}

/* How many textures the driver holds. */
static guint
count_textures (void)
{
	typedef guchar (*IsTextureFn) (guint texture);
	IsTextureFn is_texture = (IsTextureFn) rlGetProcAddress ("glIsTexture");
	guint       n = 0;
	guint       i;

	g_assert_nonnull (is_texture);
	for (i = 1; i < 8192; i++)
		n += is_texture (i) != 0 ? 1 : 0;
	return n;
}

/* A picture nothing draws any more gives its history back; drawing it
 * again starts it anew. */
static void
test_gpu_forget (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	LrgWorld3DView                view;
	guint                         alone;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	view.width = 32.0f;
	view.height = 18.0f;
	r = renderer_with ("{temporal_antialiasing: true, shadows: false}");
	a = shoot (r, world, &view, 2, NULL);
	alone = count_textures ();
	lrg_world3d_renderer_set_history_id (r, 3);
	pic_clear (&a);
	a = shoot (r, world, &view, 2, NULL);
	g_assert_cmpuint (count_textures (), >, alone);
	lrg_world3d_renderer_set_history_id (r, 0);
	pic_clear (&a);
	a = shoot (r, world, &view, 1400, NULL);
	g_assert_cmpuint (count_textures (), ==, alone);
	lrg_world3d_renderer_set_history_id (r, 3);
	pic_clear (&a);
	a = shoot (r, world, &view, 2, NULL);
	g_assert_true (runs (r, LRG_RENDER_FEATURE_TEMPORAL_ANTIALIASING));
	g_assert_cmpfloat (luma_in (&a, 0, 0, 32, 18), >, 0.05f);
}

/* The game's own post stack comes after, and its tone map wins. */
static void
test_gpu_own_stack (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgPostProcessor)   post = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	LrgWorld3DView                view;
	const gchar                  *why = NULL;

	NEED_GPU ();
	world = plain_world (NULL);
	front_view (&view);
	r = renderer_with ("high");
	post = lrg_world3d_renderer_new_preview_post_processor ();
	lrg_world3d_renderer_set_post_processor (r, post);
	lrg_world3d_renderer_set_flags (r, LRG_WORLD3D_RENDER_FLAGS_DEFAULT | LRG_WORLD3D_RENDER_FLAG_POST);
	a = shoot (r, world, &view, 3, "own-stack");
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_TONE_MAP, &why));
	g_assert_nonnull (strstr (why, "post stack"));
	g_assert_false (runs (r, LRG_RENDER_FEATURE_BLOOM));
	g_assert_true (runs (r, LRG_RENDER_FEATURE_AUTO_EXPOSURE));
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_POST), ==, 5);
	/* the preview's vignette darkens the corners */
	g_assert_cmpfloat (luma_in (&a, 0, 0, 8, 8), <, luma_in (&a, W / 2 - 4, 0, 8, 8) * 0.9f);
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
	InitWindow (64, 64, "test-render-quality");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	int result;

	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/render-quality/levels", test_levels);
	g_test_add_func ("/render-quality/yaml", test_yaml);
	g_test_add_func ("/render-quality/level", test_level);
	g_test_add_func ("/render-quality/settings", test_settings);
	g_test_add_func ("/render-quality/features", test_features);
	g_test_add_func ("/render-quality/shot", test_shot_api);
	g_test_add_func ("/render-quality/agx", test_agx);
	g_test_add_func ("/render-quality/material", test_material);
	g_test_add_func ("/render-quality/parts", test_parts);
	g_test_add_func ("/render-quality/gpu/identical", test_gpu_identical);
	g_test_add_func ("/render-quality/gpu/all", test_gpu_all);
	g_test_add_func ("/render-quality/gpu/es", test_gpu_es);
	g_test_add_func ("/render-quality/gpu/hdr", test_gpu_hdr);
	g_test_add_func ("/render-quality/gpu/temporal", test_gpu_temporal);
	g_test_add_func ("/render-quality/gpu/flicker", test_gpu_flicker);
	g_test_add_func ("/render-quality/gpu/ghosts", test_gpu_ghosts);
	g_test_add_func ("/render-quality/gpu/cut", test_gpu_cut);
	g_test_add_func ("/render-quality/gpu/reflections", test_gpu_reflections);
	g_test_add_func ("/render-quality/gpu/indirect", test_gpu_indirect);
	g_test_add_func ("/render-quality/gpu/indirect-edges", test_gpu_indirect_edges);
	g_test_add_func ("/render-quality/gpu/indirect-traced", test_gpu_indirect_traced);
	g_test_add_func ("/render-quality/gpu/soft-shadows", test_gpu_soft_shadows);
	g_test_add_func ("/render-quality/gpu/contact", test_gpu_contact);
	g_test_add_func ("/render-quality/gpu/exposure", test_gpu_exposure);
	g_test_add_func ("/render-quality/gpu/physical-camera", test_gpu_physical_camera);
	g_test_add_func ("/render-quality/gpu/motion-blur", test_gpu_motion_blur);
	g_test_add_func ("/render-quality/gpu/skinned", test_gpu_skinned);
	g_test_add_func ("/render-quality/gpu/layers", test_gpu_layers);
	g_test_add_func ("/render-quality/gpu/subsurface", test_gpu_subsurface);
	g_test_add_func ("/render-quality/gpu/upscale", test_gpu_upscale);
	g_test_add_func ("/render-quality/gpu/histories", test_gpu_histories);
	g_test_add_func ("/render-quality/gpu/film", test_gpu_film);
	g_test_add_func ("/render-quality/gpu/own-stack", test_gpu_own_stack);
	g_test_add_func ("/render-quality/gpu/stale", test_gpu_stale);
	g_test_add_func ("/render-quality/gpu/shot-cuts", test_gpu_shot_cuts);
	g_test_add_func ("/render-quality/gpu/split-cameras", test_gpu_split_cameras);
	g_test_add_func ("/render-quality/gpu/replay", test_gpu_replay);
	g_test_add_func ("/render-quality/gpu/forget", test_gpu_forget);

	gpu_ready = gpu_init ();
	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
