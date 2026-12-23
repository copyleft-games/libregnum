/* test-photoreal.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The photoreal parts working on each other in one game loop: a sculpt in
 * path traced pictures, shadows and motion blur, a cutscene on the renderer,
 * and path traced photos that look like the frame they were taken from.
 *
 * /photoreal/gpu/... needs a display (build-aux/xrun.sh);
 * LRG_TEST_PHOTOREAL_OUT=DIR keeps its pictures.
 */

#include <math.h>
#include <string.h>
#include <graylib.h>
#include <raylib.h>
#include <libregnum.h>

#define W  (320)
#define H  (180)
#define DT (1.0f / 60.0f)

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
add_thing (LrgWorld3D       *world,
           const gchar      *name,
           LrgPrimitiveType  shape,
           gfloat            x,
           gfloat            y,
           gfloat            z,
           gfloat            size,
           gfloat            r,
           gfloat            g,
           gfloat            b)
{
	LrgEntity3D                         *entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent)  mesh = lrg_mesh_renderer_component_new_primitive (shape);
	g_autoptr(LrgMaterial)               material = lrg_material_new ();

	lrg_material_set_base_color (material, r, g, b, 1.0f);
	lrg_material_set_roughness (material, 0.8f);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_entity3d_set_scale_xyz (entity, size, size, size);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	return entity;
}

static LrgSculptComponent *
make_clay (LrgEntity3D *entity)
{
	LrgSculptComponent *clay = lrg_sculpt_component_new ();

	lrg_entity3d_add_component (entity, LRG_COMPONENT (clay));
	g_object_unref (clay);
	return clay;
}

static void
add_sun (LrgWorld3D *world,
         gfloat      intensity)
{
	LrgEntity3D       *e = lrg_entity3d_new_with_name ("sun");
	LrgLightComponent *sun = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);
	const gfloat       turn[3] = { -0.9f, 0.6f, 0.0f };

	g_object_set (sun, "intensity", (gdouble) intensity, "cast-shadows", TRUE, NULL);
	lrg_entity3d_add_component (e, LRG_COMPONENT (sun));
	lrg_entity3d_set_rotation_euler (e, turn);
	lrg_world3d_add_entity (world, e);
	g_object_unref (sun);
	g_object_unref (e);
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

/* A camera component on an entity, looking down its -Z. */
static LrgEntity3D *
add_camera (LrgWorld3D  *world,
            const gchar *name,
            gfloat       x,
            gfloat       y,
            gfloat       z)
{
	LrgEntity3D        *e = lrg_entity3d_new_with_name (name);
	LrgCameraComponent *camera = lrg_camera_component_new ();

	lrg_entity3d_add_component (e, LRG_COMPONENT (camera));
	lrg_entity3d_set_position_xyz (e, x, y, z);
	lrg_world3d_add_entity (world, e);
	g_object_unref (camera);
	g_object_unref (e);
	return e;
}

static LrgWorld3DRenderer *
renderer_with (const gchar *yaml)
{
	LrgWorld3DRenderer          *r = lrg_world3d_renderer_new ();
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgRenderQuality)  q = lrg_render_quality_new_from_data (yaml, -1, &error);

	g_assert_no_error (error);
	lrg_world3d_renderer_set_quality (r, q);
	lrg_world3d_renderer_set_frame_time (r, 1000.0f * DT);
	return r;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/* RGBA rows from the top. */
static guint8 *
draw (LrgWorld3DRenderer *r,
      LrgWorld3D         *world,
      const gchar        *name)
{
	static RenderTexture2D  target = { 0 };
	const gchar            *dir = g_getenv ("LRG_TEST_PHOTOREAL_OUT");
	Image                   image;
	guint8                 *out;

	if (target.id == 0)
		target = LoadRenderTexture (W, H);
	BeginDrawing ();
	BeginTextureMode (target);
	g_assert_true (lrg_world3d_renderer_render (r, world, NULL, NULL, W, H));
	EndTextureMode ();
	EndDrawing ();
	image = LoadImageFromTexture (target.texture);
	ImageFlipVertical (&image);
	if (dir != NULL && name != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/%s.png", dir, name);

		g_assert_true (ExportImage (image, path));
	}
	out = g_memdup2 (image.data, W * H * 4);
	UnloadImage (image);
	return out;
}

/* Pixels that differ by more than a rounding. */
static guint
differences (const guint8 *a,
             const guint8 *b)
{
	guint n = 0;
	guint i;

	for (i = 0; i < W * H; i++)
		if (ABS (a[4 * i] - b[4 * i]) + ABS (a[4 * i + 1] - b[4 * i + 1]) + ABS (a[4 * i + 2] - b[4 * i + 2]) > 12)
			n++;
	return n;
}

/* The mean of all channels, 0 .. 1. */
static gfloat
brightness (const guint8 *p,
            gsize         n_pixels)
{
	gdouble sum = 0.0;
	gsize   i;

	for (i = 0; i < n_pixels; i++)
		sum += p[4 * i] + p[4 * i + 1] + p[4 * i + 2];
	return (gfloat) (sum / (gdouble) n_pixels / 765.0);
}

/* ==========================================================================
 * Without a window
 * ========================================================================== */

/* How far away the middle of the picture is. */
static gfloat
traced_distance (LrgPathTracer *pt,
                 LrgWorld3D    *world)
{
	g_autoptr(GError) error = NULL;
	gfloat            c[4];

	lrg_path_tracer_clear (pt);
	g_assert_true (lrg_path_tracer_add_world (pt, world));
	g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
	g_assert_no_error (error);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_DEPTH), 4, 4, c);
	return c[0];
}

/* Every picture shows the shape the clay has then, also when meshes are kept
 * from one to the next, undone, or replaced by another untouched sculpt. */
static void
test_sculpt_traced (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = lrg_path_tracer_new ();
	g_autoptr(LrgMeshData)   small = NULL;
	g_autoptr(LrgMeshSculpt) other = NULL;
	g_autoptr(LrgMeshSculpt) third = NULL;
	g_autoptr(GError)        error = NULL;
	LrgSculptComponent      *clay = make_clay (add_thing (world, "clay", LRG_PRIMITIVE_CUBE, 0, 0, 0, 1, 1, 1, 1));
	const gfloat             front[3] = { 0.0f, 0.0f, 0.5f };
	const gfloat             in[3] = { 0.0f, 0.0f, -1.0f };
	LrgWorld3DView           view;
	gfloat                   before, dented, again, undone;
	guint64                  untouched;
	gfloat                   half[16];

	lrg_world3d_view_init (&view, 9.0f, 9.0f);
	memset (view.position, 0, sizeof view.position);
	memset (view.target, 0, sizeof view.target);
	view.position[2] = 5.0f;
	view.fovy = 5.0f;
	lrg_path_tracer_set_view (pt, &view, NULL);
	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), 9, 9);
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 1u, "denoise", FALSE, "threads", 2u, NULL);
	lrg_path_tracer_set_keep_assets (pt, TRUE);

	g_assert_true (lrg_sculpt_component_start (clay, &error));
	g_assert_no_error (error);
	before = traced_distance (pt, world);
	g_assert_cmpfloat_with_epsilon (before, 4.5f, 0.01f);
	g_assert_true (lrg_sculpt_component_dent (clay, front, in, 0.3f, 0.2f));
	dented = traced_distance (pt, world);
	g_assert_cmpfloat (dented, >, before + 0.1f);
	g_assert_true (lrg_sculpt_component_dent (clay, front, in, 0.3f, 0.2f));
	again = traced_distance (pt, world);
	g_assert_cmpfloat (again, >, dented + 0.02f);
	g_assert_true (lrg_sculpt_component_undo (clay));
	g_assert_true (lrg_sculpt_component_undo (clay));
	undone = traced_distance (pt, world);
	g_assert_cmpfloat_with_epsilon (undone, before, 0.001f);

	/* two sculpts nobody has touched have the same revision */
	untouched = lrg_mesh_sculpt_get_revision (lrg_sculpt_component_get_sculpt (clay));
	small = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (clay)));
	lrg_math3d_identity (half);
	half[0] = half[5] = half[10] = 0.5f;
	lrg_mesh_data_transform (small, half);
	other = lrg_mesh_sculpt_new (small, &error);
	g_assert_no_error (error);
	lrg_sculpt_component_set_sculpt (clay, NULL);
	(void) traced_distance (pt, world);
	lrg_mesh_data_transform (small, half);
	third = lrg_mesh_sculpt_new (small, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_sculpt_get_revision (other), ==, lrg_mesh_sculpt_get_revision (third));
	g_assert_cmpuint (untouched, !=, lrg_mesh_sculpt_get_revision (other));
	lrg_sculpt_component_set_sculpt (clay, other);
	g_assert_cmpfloat_with_epsilon (traced_distance (pt, world), 4.75f, 0.01f);
	lrg_sculpt_component_set_sculpt (clay, third);
	g_assert_cmpfloat_with_epsilon (traced_distance (pt, world), 4.875f, 0.01f);
}

/* Hair is kept from one picture to the next, until it is another coat or
 * the wind bends it. */
static void
test_coat_kept (void)
{
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)     pt = lrg_path_tracer_new ();
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new ();
	g_autoptr(LrgGroom)          groom = lrg_groom_new ("fur");
	g_autoptr(LrgGroomLayer)     fur = lrg_groom_layer_new ("fur", LRG_GROOM_KIND_FUR);
	g_autoptr(LrgSdfShape)       ball = lrg_sdf_shape_new (LRG_SDF_SHAPE_SPHERE);
	g_autoptr(LrgMeshData)       skin = lrg_sdf_shape_to_mesh (ball, 24, NULL);
	g_autoptr(LrgGroomCoat)      thin = NULL;
	g_autoptr(LrgGroomCoat)      thick = NULL;
	g_autoptr(LrgGroomComponent) component = NULL;
	g_autoptr(GError)            error = NULL;
	guint                        n[4];

	g_object_set (fur, "count", 300u, NULL);
	lrg_groom_add_layer (groom, fur);
	thin = lrg_groom_grow (groom, skin, &error);
	g_assert_no_error (error);
	g_object_set (fur, "count", 900u, NULL);
	thick = lrg_groom_grow (groom, skin, &error);
	g_assert_no_error (error);
	component = lrg_groom_component_new (thin);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_world3d_add_entity (world, entity);
	lrg_path_tracer_set_keep_assets (pt, TRUE);

	g_assert_true (lrg_path_tracer_add_world (pt, world));
	n[0] = lrg_path_tracer_get_n_triangles (pt);
	g_assert_cmpuint (n[0], >, 1000);
	lrg_path_tracer_clear (pt);
	g_assert_true (lrg_path_tracer_add_world (pt, world));
	n[1] = lrg_path_tracer_get_n_triangles (pt);
	g_assert_cmpuint (n[1], ==, n[0]);
	lrg_groom_component_set_coat (component, thick);
	lrg_path_tracer_clear (pt);
	g_assert_true (lrg_path_tracer_add_world (pt, world));
	n[2] = lrg_path_tracer_get_n_triangles (pt);
	g_assert_cmpuint (n[2], >, 2 * n[0]);
	lrg_groom_component_set_coat (component, thin);
	lrg_path_tracer_clear (pt);
	g_assert_true (lrg_path_tracer_add_world (pt, world));
	n[3] = lrg_path_tracer_get_n_triangles (pt);
	g_assert_cmpuint (n[3], ==, n[0]);
}

/* A tracer keeps to itself what a renderer that never drew cannot say. */
static void
test_follow_nothing (void)
{
	g_autoptr(LrgPathTracer)      pt = lrg_path_tracer_new ();
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	gboolean                      hdr = TRUE;

	g_assert_null (lrg_path_tracer_get_followed_renderer (pt));
	g_assert_null (lrg_path_tracer_develop (pt));
	lrg_path_tracer_follow_renderer (pt, r);
	g_assert_true (lrg_path_tracer_get_followed_renderer (pt) == r);
	g_object_get (lrg_path_tracer_get_settings (pt), "hdr-lighting", &hdr, NULL);
	g_assert_false (hdr);
	g_clear_object (&r);
	g_assert_null (lrg_path_tracer_get_followed_renderer (pt));
}

/* ==========================================================================
 * A cutscene on the renderer
 * ========================================================================== */

/* Two seconds: a shot of the left, then one of the right camera entity. */
static LrgCutscene *
two_shots (void)
{
	g_autoptr(LrgSequence)      seq = lrg_sequence_new ();
	g_autoptr(LrgSequenceTrack) cuts = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_CAMERA_CUT, "cuts");
	const gchar                *names[2] = { "left", "right" };
	guint                       i;

	lrg_sequence_set_length (seq, 2.0f);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSequenceSection) s = lrg_sequence_section_new ((gfloat) i, names[i]);

		lrg_sequence_track_add_section (cuts, s);
	}
	lrg_sequence_add_track (seq, cuts);
	return lrg_cutscene_new (seq);
}

static LrgWorld3D *
new_stage (LrgEntity3D **game_camera)
{
	LrgWorld3D        *world = lrg_world3d_new ();
	LrgEntity3D       *left, *e;
	LrgPhysicalCamera *lens = lrg_physical_camera_new ();

	add_thing (world, "floor", LRG_PRIMITIVE_CUBE, 0.0f, -20.0f, 0.0f, 40.0f, 0.5f, 0.5f, 0.45f);
	add_thing (world, "near", LRG_PRIMITIVE_CUBE, -0.6f, 0.5f, 1.0f, 1.0f, 0.8f, 0.1f, 0.1f);
	add_thing (world, "far", LRG_PRIMITIVE_CUBE, 1.0f, 0.5f, -8.0f, 1.0f, 0.1f, 0.3f, 0.8f);
	add_sun (world, 1.0f);
	add_sky (world, 0.5f);
	e = add_camera (world, "game", 0.0f, 1.0f, 7.0f);
	lrg_camera_component_make_current (LRG_CAMERA_COMPONENT (lrg_entity3d_get_component (e, LRG_TYPE_CAMERA_COMPONENT)));
	left = add_camera (world, "left", -0.4f, 0.8f, 4.0f);
	lrg_physical_camera_set_focal_length (lens, 50.0f);
	lrg_physical_camera_set_f_number (lens, 1.4f);
	lrg_physical_camera_set_focus_distance (lens, 2.5f);
	lrg_entity3d_add_component (left, LRG_COMPONENT (lens));
	add_camera (world, "right", 2.0f, 0.8f, -4.0f);
	g_object_unref (lens);
	if (game_camera != NULL)
		*game_camera = e;
	return world;
}

/* Which renderer has whose shot, without drawing. */
static void
test_director_feeds (void)
{
	g_autoptr(LrgWorld3D)          world = new_stage (NULL);
	g_autoptr(LrgCutsceneDirector) director = lrg_cutscene_director_new (world);
	g_autoptr(LrgCutscene)         c = two_shots ();
	g_autoptr(LrgWorld3DRenderer)  r = lrg_world3d_renderer_new ();
	g_autoptr(LrgWorld3DRenderer)  second = lrg_world3d_renderer_new ();
	const LrgCameraShot           *shot;
	guint                          i;

	g_assert_null (lrg_cutscene_director_get_renderer (director));
	lrg_cutscene_director_set_renderer (director, r);
	g_assert_true (lrg_cutscene_director_get_renderer (director) == r);

	/* a shot of the game's own stays when no cutscene plays */
	{
		LrgCameraShot own;

		lrg_camera_shot_init (&own, W, H);
		lrg_world3d_renderer_set_camera_shot (r, &own);
		lrg_cutscene_director_update (director, DT);
		lrg_world3d_step (world, DT);
		g_assert_nonnull (lrg_world3d_renderer_get_camera_shot (r));
		lrg_world3d_renderer_set_camera_shot (r, NULL);
	}

	lrg_cutscene_director_play (director, c);
	lrg_cutscene_director_update (director, DT);
	lrg_world3d_step (world, DT);
	shot = lrg_world3d_renderer_get_camera_shot (r);
	g_assert_nonnull (shot);
	g_assert_cmpfloat_with_epsilon (shot->view.position[0], -0.4f, 0.001f);
	g_assert_cmpfloat_with_epsilon (shot->f_number, 1.4f, 0.001f);
	g_assert_cmpfloat_with_epsilon (shot->focus_distance, 2.5f, 0.001f);

	/* another renderer in the middle: the first gets its camera back */
	lrg_cutscene_director_set_renderer (director, second);
	g_assert_null (lrg_world3d_renderer_get_camera_shot (r));
	for (i = 0; i < 62; i++)
	{
		lrg_cutscene_director_update (director, DT);
		lrg_world3d_step (world, DT);
	}
	shot = lrg_world3d_renderer_get_camera_shot (second);
	g_assert_nonnull (shot);
	g_assert_cmpfloat_with_epsilon (shot->view.position[0], 2.0f, 0.001f);

	/* at once, without another step */
	lrg_cutscene_director_stop (director);
	g_assert_null (lrg_world3d_renderer_get_camera_shot (second));

	/* neither outlives the other badly */
	lrg_cutscene_director_play (director, c);
	lrg_world3d_step (world, DT);
	g_assert_nonnull (lrg_world3d_renderer_get_camera_shot (second));
	g_clear_object (&second);
	g_assert_null (lrg_cutscene_director_get_renderer (director));
	lrg_world3d_step (world, DT);
	lrg_cutscene_director_set_renderer (director, r);
	lrg_world3d_step (world, DT);
	g_assert_nonnull (lrg_world3d_renderer_get_camera_shot (r));
	lrg_cutscene_director_set_world (director, NULL);
	g_assert_null (lrg_world3d_renderer_get_camera_shot (r));
}

/* ==========================================================================
 * With a window
 * ========================================================================== */

/* The lens is in the picture of the cutscene, a cut leaves nothing of the
 * shot before, and the game's picture comes back. */
static void
test_gpu_cutscene (void)
{
	g_autoptr(LrgWorld3D)          world = NULL;
	g_autoptr(LrgCutsceneDirector) director = NULL;
	g_autoptr(LrgCutscene)         c = NULL;
	g_autoptr(LrgWorld3DRenderer)  r = NULL;
	g_autoptr(LrgWorld3DRenderer)  lensless = NULL;
	g_autoptr(LrgWorld3DRenderer)  fresh = NULL;
	g_autofree guint8             *before = NULL;
	g_autofree guint8             *lens = NULL;
	g_autofree guint8             *plain = NULL;
	g_autofree guint8             *after_cut = NULL;
	g_autofree guint8             *of_fresh = NULL;
	g_autofree guint8             *after = NULL;
	const gchar                   *quality = "{level: high, auto_exposure: false}";
	guint                          i;

	NEED_GPU ();
	world = new_stage (NULL);
	director = lrg_cutscene_director_new (world);
	c = two_shots ();
	r = renderer_with (quality);
	lensless = renderer_with (quality);
	lrg_cutscene_director_set_renderer (director, r);
	lrg_cutscene_director_set_view_size (director, W, H);
	for (i = 0; i < 20; i++)
	{
		g_free (before);
		lrg_cutscene_director_update (director, DT);
		lrg_world3d_step (world, DT);
		before = draw (r, world, "cutscene-1-before");
	}
	lrg_cutscene_director_play (director, c);
	for (i = 0; i < 20; i++)
	{
		g_free (lens);
		g_free (plain);
		lrg_cutscene_director_update (director, DT);
		lrg_world3d_step (world, DT);
		lens = draw (r, world, "cutscene-2-lens");
		plain = draw (lensless, world, "cutscene-2-without");
	}
	g_assert_true (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_DEPTH_OF_FIELD, NULL));
	g_assert_false (lrg_world3d_renderer_get_feature (lensless, LRG_RENDER_FEATURE_DEPTH_OF_FIELD, NULL));
	g_assert_cmpuint (differences (lens, plain), >, 300);

	/* up to the frame of the cut */
	while (!lrg_cutscene_director_get_cut (director) || lrg_cutscene_director_get_time (director) < 0.5)
	{
		g_free (after_cut);
		lrg_cutscene_director_update (director, DT);
		lrg_world3d_step (world, DT);
		after_cut = draw (r, world, "cutscene-3-cut");
		g_assert_cmpfloat (lrg_cutscene_director_get_time (director), <, 1.5);
	}
	fresh = renderer_with (quality);
	lrg_cutscene_director_set_renderer (director, NULL);
	of_fresh = draw (fresh, world, "cutscene-3-fresh");
	g_test_message ("a cut against a new renderer: %u pixels", differences (after_cut, of_fresh));
	g_assert_cmpuint (differences (after_cut, of_fresh), <, 20);
	lrg_cutscene_director_set_renderer (director, r);

	while (lrg_cutscene_director_is_playing (director))
	{
		lrg_cutscene_director_update (director, DT);
		lrg_world3d_step (world, DT);
		g_free (draw (r, world, NULL));
	}
	for (i = 0; i < 20; i++)
	{
		g_free (after);
		lrg_cutscene_director_update (director, DT);
		lrg_world3d_step (world, DT);
		after = draw (r, world, "cutscene-4-after");
	}
	g_assert_null (lrg_world3d_renderer_get_camera_shot (r));
	g_test_message ("the game before and after: %u pixels", differences (before, after));
	g_assert_cmpuint (differences (before, after), <, 100);
}

/* Clay that is worked on changes in the picture and in its shadow, and is
 * blurred when it moves. */
static void
test_gpu_sculpt (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autofree guint8            *round = NULL;
	g_autofree guint8            *spiky = NULL;
	guint8                       *moving[2] = { NULL, NULL };
	LrgEntity3D                  *entity, *camera;
	LrgSculptComponent           *clay;
	LrgPhysicalCamera            *lens;
	const gfloat                  eye[3] = { 0.0f, 1.0f, 7.0f };
	const gfloat                  way[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat                  up[3] = { 0.0f, 0.35f, -1.0f };
	guint                         shadow = 0;
	guint                         i, k, x, y;

	NEED_GPU ();
	world = lrg_world3d_new ();
	add_thing (world, "floor", LRG_PRIMITIVE_CUBE, 0.0f, -20.0f, 0.0f, 40.0f, 0.6f, 0.6f, 0.6f);
	entity = add_thing (world, "clay", LRG_PRIMITIVE_UV_SPHERE, 0.0f, 1.0f, 0.0f, 1.2f, 0.7f, 0.4f, 0.3f);
	clay = make_clay (entity);
	add_sun (world, 1.0f);
	add_sky (world, 0.5f);
	camera = add_camera (world, "camera", 0.0f, 1.6f, 7.0f);
	lens = lrg_physical_camera_new ();
	lrg_physical_camera_set_f_number (lens, 22.0f);
	lrg_physical_camera_set_shutter_angle (lens, 0.0f);
	lrg_physical_camera_set_focal_length (lens, 35.0f);
	lrg_entity3d_add_component (camera, LRG_COMPONENT (lens));
	lrg_camera_component_make_current (LRG_CAMERA_COMPONENT (lrg_entity3d_get_component (camera, LRG_TYPE_CAMERA_COMPONENT)));
	g_assert_true (lrg_sculpt_component_start (clay, NULL));

	r = renderer_with ("{level: high, auto_exposure: false, temporal_antialiasing: false, depth_of_field: false}");
	lrg_world3d_step (world, DT);
	g_free (draw (r, world, NULL));
	round = draw (r, world, "sculpt-1-round");
	g_object_set (lrg_sculpt_component_get_settings (clay), "brush", LRG_SCULPT_BRUSH_GRAB, "radius", 0.3f,
	              "strength", 1.0f, NULL);
	g_assert_true (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
	g_assert_true (lrg_sculpt_component_continue_stroke (clay, eye, up, 1.0f));
	lrg_sculpt_component_end_stroke (clay);
	lrg_world3d_step (world, DT);
	g_free (draw (r, world, NULL));
	spiky = draw (r, world, "sculpt-2-pulled");
	g_assert_cmpuint (differences (round, spiky), >, 150);
	/* the floor beside the body: only its shadow can change there */
	for (y = H * 3 / 4; y < H; y++)
		for (x = 0; x < W; x++)
		{
			const guint8 *p = round + 4 * (y * W + x);
			const guint8 *q = spiky + 4 * (y * W + x);

			if (ABS (p[1] - q[1]) > 20)
				shadow++;
		}
	g_test_message ("%u pixels of shadow changed", shadow);
	g_assert_cmpuint (shadow, >, 20);

	/* a shutter that is open sees the way it goes */
	for (k = 0; k < 2; k++)
	{
		lrg_physical_camera_set_shutter_angle (lens, k == 0 ? 0.0f : 360.0f);
		for (i = 0; i < 4; i++)
		{
			g_free (moving[k]);
			lrg_entity3d_set_position_xyz (entity, -0.6f + 0.3f * (gfloat) i, 1.0f, 0.0f);
			lrg_world3d_step (world, DT);
			moving[k] = draw (r, world, k == 0 ? "sculpt-3-still" : "sculpt-4-blurred");
		}
	}
	g_test_message ("%u pixels blurred", differences (moving[0], moving[1]));
	g_assert_cmpuint (differences (moving[0], moving[1]), >, 400);
	g_free (moving[0]);
	g_free (moving[1]);
	g_object_unref (lens);
}

static void
on_captured (GObject      *source,
             GAsyncResult *result,
             gpointer      done)
{
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_path_tracer_capture_finish (LRG_PATH_TRACER (source), result, &error));
	g_assert_no_error (error);
	*(gboolean *) done = TRUE;
}

/* A path traced photo has the brightness of the frame, for a dim and a
 * glaring sun, with automatic exposure and the film curve of the quality. */
static void
test_gpu_photo (void)
{
	static const gchar *const qualities[] = { "photoreal", "high", "low", "{level: off}" };
	guint                     i;

	NEED_GPU ();
	for (i = 0; i < 8; i++)
	{
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(LrgWorld3DRenderer) r = renderer_with (qualities[i / 2]);
		g_autoptr(LrgPathTracer)      pt = lrg_path_tracer_new ();
		g_autoptr(GrlImage)           photo = NULL;
		g_autofree guint8            *frame = NULL;
		const gchar                  *dir = g_getenv ("LRG_TEST_PHOTOREAL_OUT");
		g_autofree gchar             *name = g_strdup_printf ("photo-%u-frame", i);
		gboolean                      done = FALSE;
		LrgEntity3D                  *camera;
		const gfloat                  down[3] = { -0.5f, 0.0f, 0.0f };
		gsize                         size = 0;
		gfloat                        real, traced;
		guint                         k;

		add_thing (world, "floor", LRG_PRIMITIVE_CUBE, 0.0f, -20.0f, 0.0f, 40.0f, 0.55f, 0.5f, 0.45f);
		add_thing (world, "box", LRG_PRIMITIVE_CUBE, 0.0f, 0.5f, 0.0f, 1.0f, 0.7f, 0.2f, 0.1f);
		add_sun (world, (i & 1) ? 1.6f : 0.6f);
		add_sky (world, 0.4f);
		camera = add_camera (world, "camera", 0.0f, 3.5f, 5.0f);
		lrg_entity3d_set_rotation_euler (camera, down);
		lrg_camera_component_make_current (LRG_CAMERA_COMPONENT (lrg_entity3d_get_component (camera, LRG_TYPE_CAMERA_COMPONENT)));
		lrg_world3d_step (world, DT);
		for (k = 0; k < 90; k++)
		{
			g_free (frame);
			frame = draw (r, world, name);
		}
		lrg_path_tracer_follow_renderer (pt, r);
		lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), W, H);
		g_object_set (lrg_path_tracer_get_settings (pt), "samples", 32u, NULL);
		lrg_path_tracer_capture_async (pt, world, NULL, NULL, on_captured, &done);
		while (!done)
			g_main_context_iteration (NULL, TRUE);
		photo = lrg_path_tracer_develop (pt);
		if (dir != NULL)
		{
			g_autofree gchar *path = g_strdup_printf ("%s/photo-%u-traced.png", dir, i);

			g_assert_true (grl_image_export (photo, path));
		}
		real = brightness (frame, W * H);
		traced = brightness (grl_image_get_pixels (photo, &size), W * H);
		g_assert_cmpuint (size, ==, W * H * 4);
		g_test_message ("%s, sun %s: frame %.3f, photo %.3f", qualities[i / 2], (i & 1) ? "1.6" : "0.6", (gdouble) real,
		                (gdouble) traced);
		g_assert_cmpfloat_with_epsilon (real, traced, 0.05f);
	}
}

int
main (int   argc,
      char *argv[])
{
	gint status;

	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (W, H, "test-photoreal");
		gpu_ready = IsWindowReady ();
	}

	g_test_add_func ("/photoreal/sculpt-traced", test_sculpt_traced);
	g_test_add_func ("/photoreal/coat-kept", test_coat_kept);
	g_test_add_func ("/photoreal/follow-nothing", test_follow_nothing);
	g_test_add_func ("/photoreal/director-feeds", test_director_feeds);
	g_test_add_func ("/photoreal/gpu/cutscene", test_gpu_cutscene);
	g_test_add_func ("/photoreal/gpu/sculpt", test_gpu_sculpt);
	g_test_add_func ("/photoreal/gpu/photo", test_gpu_photo);
	status = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return status;
}
