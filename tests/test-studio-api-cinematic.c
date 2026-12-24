/* test-studio-api-cinematic.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The small public functions around the picture (see test-studio-api.c for
 * the other modules): cinematic types and errors, camera shots, depth of
 * field, water, the depth pass, and voxel grids and meshes on the GPU.
 *
 * The tests that need a window draw into a hidden one on the isolated X
 * display (build-aux/xrun.sh) and skip without it.
 */

#include <glib.h>
#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define W   (96)
#define H   (72)
#define DT  (1.0f / 60.0f)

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
 * Types
 * ========================================================================== */

/* @nicks is NULL-terminated, in the order of the values from 0 */
static void
check_enum (GType               type,
            const gchar        *name,
            const gchar *const *nicks)
{
	g_autoptr(GEnumClass) klass = NULL;
	guint                 i;

	g_assert_true (G_TYPE_IS_ENUM (type));
	g_assert_cmpstr (g_type_name (type), ==, name);
	klass = g_type_class_ref (type);
	for (i = 0; nicks[i] != NULL; i++)
	{
		GEnumValue *value = g_enum_get_value_by_nick (klass, nicks[i]);

		g_assert_nonnull (value);
		g_assert_cmpint (value->value, ==, (gint) i);
	}
	g_assert_cmpuint (klass->n_values, ==, i);
}

static void
test_enums (void)
{
	const gchar *const stages[] = { "body", "aim", "lens", "noise", NULL };
	const gchar *const handbacks[] = { "leave", "restore", NULL };
	const gchar *const marks[] = { "warp", "blend", "walk", "hidden", NULL };
	const gchar *const states[] = { "idle", "gathering", "playing", "returning", NULL };
	const gchar *const ends[] = { "finished", "skipped", "stopped", "interrupted", "lost", NULL };
	const gchar *const fits[] = { "fill", "horizontal", "vertical", "overscan", NULL };
	const gchar *const dofs[] = { "off", "post", "lens", NULL };

	check_enum (lrg_camera_rig_stage_get_type (), "LrgCameraRigStage", stages);
	check_enum (lrg_cutscene_handback_get_type (), "LrgCutsceneHandback", handbacks);
	check_enum (lrg_cutscene_mark_get_type (), "LrgCutsceneMark", marks);
	check_enum (lrg_cutscene_state_get_type (), "LrgCutsceneState", states);
	check_enum (lrg_cutscene_end_get_type (), "LrgCutsceneEnd", ends);
	check_enum (lrg_sensor_fit_get_type (), "LrgSensorFit", fits);
	check_enum (lrg_frame_dof_get_type (), "LrgFrameDof", dofs);
}

static guint
flag_of (GType        type,
         const gchar *nick)
{
	g_autoptr(GFlagsClass)  klass = g_type_class_ref (type);
	GFlagsValue            *value = g_flags_get_value_by_nick (klass, nick);

	g_assert_nonnull (value);
	return value->value;
}

static void
test_flags (void)
{
	GType hold = lrg_cutscene_hold_get_type ();
	GType control = lrg_cutscene_control_get_type ();

	g_assert_true (G_TYPE_IS_FLAGS (hold));
	g_assert_true (G_TYPE_IS_FLAGS (control));
	g_assert_cmpuint (flag_of (hold, "none"), ==, LRG_CUTSCENE_HOLD_NONE);
	/* everything is each of them, and nothing else */
	g_assert_cmpuint (flag_of (hold, "ai") | flag_of (hold, "navigation") | flag_of (hold, "physics") |
	                  flag_of (hold, "animation"), ==, LRG_CUTSCENE_HOLD_ALL);
	g_assert_cmpuint (flag_of (hold, "all"), ==, LRG_CUTSCENE_HOLD_ALL);
	g_assert_cmpuint (flag_of (control, "none"), ==, LRG_CUTSCENE_CONTROL_NONE);
	g_assert_cmpuint (flag_of (control, "camera"), ==, LRG_CUTSCENE_CONTROL_CAMERA);
	g_assert_cmpuint (flag_of (control, "move"), ==, LRG_CUTSCENE_CONTROL_MOVE);
	g_assert_cmpuint (flag_of (control, "camera") & flag_of (control, "move"), ==, 0);
}

/* The rigs run at the stage their kind says. */
static void
test_rig_stages (void)
{
	g_autoptr(LrgOrbitRig)    orbit = lrg_orbit_rig_new ();
	g_autoptr(LrgFramingRig)  framing = lrg_framing_rig_new ();
	g_autoptr(LrgFocusRig)    focus = lrg_focus_rig_new ();
	g_autoptr(LrgHandheldRig) handheld = lrg_handheld_rig_new (3);

	g_assert_cmpint (LRG_CAMERA_RIG_GET_CLASS (orbit)->stage, ==, LRG_CAMERA_RIG_STAGE_BODY);
	g_assert_cmpint (LRG_CAMERA_RIG_GET_CLASS (framing)->stage, ==, LRG_CAMERA_RIG_STAGE_AIM);
	g_assert_cmpint (LRG_CAMERA_RIG_GET_CLASS (focus)->stage, ==, LRG_CAMERA_RIG_STAGE_LENS);
	g_assert_cmpint (LRG_CAMERA_RIG_GET_CLASS (handheld)->stage, ==, LRG_CAMERA_RIG_STAGE_NOISE);
}

/* ==========================================================================
 * Cutscenes
 * ========================================================================== */

/* A file says what is held and how it is given back with the nicks. */
static void
test_cutscene_file (void)
{
	g_autoptr(LrgSequence) sequence = lrg_sequence_new ();
	g_autoptr(LrgCutscene) cutscene = lrg_cutscene_new (sequence);
	g_autoptr(LrgCutscene) reread = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *data = NULL;
	g_autofree gchar      *again = NULL;

	g_object_set (cutscene, "sequence-path", "gate.rseq", NULL);
	lrg_cutscene_bind (cutscene, "hero", "role:player");
	lrg_cutscene_set_role_hold (cutscene, "hero", LRG_CUTSCENE_HOLD_AI | LRG_CUTSCENE_HOLD_PHYSICS);
	lrg_cutscene_set_role_handback (cutscene, "hero", LRG_CUTSCENE_HANDBACK_RESTORE);
	lrg_cutscene_set_role_mark (cutscene, "hero", LRG_CUTSCENE_MARK_WALK);
	data = lrg_cutscene_to_data (cutscene, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (data, "ai,physics"));
	g_assert_nonnull (strstr (data, "handback: restore"));
	g_assert_nonnull (strstr (data, "mark: walk"));

	/* and it is read back as it was written */
	reread = lrg_cutscene_new_from_data (data, -1, NULL, &error);
	g_assert_no_error (error);
	again = lrg_cutscene_to_data (reread, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (again, ==, data);
}

typedef struct
{
	guint          count;
	guint          id;
	LrgCutsceneEnd reason;
} EndLog;

static void
on_cutscene_finished (LrgCutsceneDirector *director,
                      LrgCutscene         *cutscene,
                      guint                id,
                      LrgCutsceneEnd       reason,
                      gpointer             user_data)
{
	EndLog *log = user_data;

	log->count++;
	log->id = id;
	log->reason = reason;
}

/* A director goes from idle to playing and back, and says how it ended. */
static void
test_cutscene_director (void)
{
	g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
	g_autoptr(LrgCutsceneDirector) director = lrg_cutscene_director_new (world);
	g_autoptr(LrgSequence)         sequence = lrg_sequence_new ();
	g_autoptr(LrgCutscene)         cutscene = NULL;
	EndLog                         log = { 0, 0, LRG_CUTSCENE_END_LOST };
	guint                          id;
	guint                          i;

	lrg_sequence_set_length (sequence, 0.5f);
	cutscene = lrg_cutscene_new (sequence);
	g_signal_connect (director, "finished", G_CALLBACK (on_cutscene_finished), &log);
	g_assert_cmpint (lrg_cutscene_director_get_state (director), ==, LRG_CUTSCENE_STATE_IDLE);

	id = lrg_cutscene_director_play (director, cutscene);
	g_assert_cmpuint (id, !=, 0);
	g_assert_cmpint (lrg_cutscene_director_get_state (director), ==, LRG_CUTSCENE_STATE_PLAYING);
	g_assert_cmpuint (lrg_cutscene_director_get_control (director), ==, LRG_CUTSCENE_CONTROL_NONE);
	lrg_cutscene_director_set_control (director, LRG_CUTSCENE_CONTROL_CAMERA | LRG_CUTSCENE_CONTROL_MOVE, 0.0f);
	g_assert_cmpuint (lrg_cutscene_director_get_control (director), ==,
	                  LRG_CUTSCENE_CONTROL_CAMERA | LRG_CUTSCENE_CONTROL_MOVE);
	lrg_cutscene_director_set_control (director, LRG_CUTSCENE_CONTROL_NONE, 0.0f);
	for (i = 0; i < 300 && log.count == 0; i++)
		lrg_cutscene_director_update (director, DT);
	g_assert_cmpuint (log.count, ==, 1);
	g_assert_cmpuint (log.id, ==, id);
	g_assert_cmpint (log.reason, ==, LRG_CUTSCENE_END_FINISHED);

	id = lrg_cutscene_director_play (director, cutscene);
	lrg_cutscene_director_stop (director);
	for (i = 0; i < 300 && log.count == 1; i++)
		lrg_cutscene_director_update (director, DT);
	g_assert_cmpuint (log.id, ==, id);
	g_assert_cmpint (log.reason, ==, LRG_CUTSCENE_END_STOPPED);
	g_assert_cmpint (lrg_cutscene_director_get_state (director), ==, LRG_CUTSCENE_STATE_IDLE);
}

/* ==========================================================================
 * Shots, cameras and errors
 * ========================================================================== */

static void
test_camera_shot (void)
{
	LrgCameraShot  shot;
	LrgCameraShot *copy;
	LrgCameraShot *boxed;

	lrg_camera_shot_init (&shot, 1920, 1080);
	shot.f_number = 1.4f;
	shot.focus_distance = 3.5f;
	shot.view.position[0] = 12.0f;
	copy = lrg_camera_shot_copy (&shot);
	shot.f_number = 8.0f;
	shot.view.position[0] = 0.0f;
	g_assert_true (copy != &shot);
	g_assert_cmpfloat (copy->f_number, ==, 1.4f);
	g_assert_cmpfloat (copy->focus_distance, ==, 3.5f);
	g_assert_cmpfloat (copy->view.position[0], ==, 12.0f);
	g_assert_cmpfloat (copy->view.width, ==, 1920.0f);
	g_assert_cmpfloat (copy->focal_length, ==, shot.focal_length);

	g_assert_true (G_TYPE_IS_BOXED (lrg_camera_shot_get_type ()));
	g_assert_cmpstr (g_type_name (lrg_camera_shot_get_type ()), ==, "LrgCameraShot");
	boxed = g_boxed_copy (LRG_TYPE_CAMERA_SHOT, copy);
	lrg_camera_shot_free (copy);
	g_assert_cmpfloat (boxed->f_number, ==, 1.4f);
	g_boxed_free (LRG_TYPE_CAMERA_SHOT, boxed);
	lrg_camera_shot_free (NULL);
}

static void
test_physical_camera (void)
{
	g_autoptr(LrgPhysicalCamera) camera = lrg_physical_camera_new ();
	gfloat                       value = 0.0f;

	g_assert_cmpfloat (lrg_physical_camera_get_f_number (camera), ==, 2.8f);
	g_object_set (camera, "f-number", 5.6f, NULL);
	g_assert_cmpfloat (lrg_physical_camera_get_f_number (camera), ==, 5.6f);
	lrg_physical_camera_set_f_number (camera, 0.0f);
	g_assert_cmpfloat (lrg_physical_camera_get_f_number (camera), ==, 0.5f);
	lrg_physical_camera_set_f_number (camera, 1000.0f);
	g_object_get (camera, "f-number", &value, NULL);
	g_assert_cmpfloat (value, ==, 128.0f);

	/* the part of a 36 x 24 sensor a picture twice as wide as high uses */
	lrg_physical_camera_set_sensor_size (camera, 36.0f, 24.0f);
	g_object_set (camera, "sensor-fit", LRG_SENSOR_FIT_HORIZONTAL, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (camera, 2.0f), 18.0f, 1e-4f);
	g_object_set (camera, "sensor-fit", LRG_SENSOR_FIT_VERTICAL, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (camera, 2.0f), 24.0f, 1e-4f);
	g_object_set (camera, "sensor-fit", LRG_SENSOR_FIT_FILL, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (camera, 2.0f), 18.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (camera, 1.0f), 24.0f, 1e-4f);
	g_object_set (camera, "sensor-fit", LRG_SENSOR_FIT_OVERSCAN, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (camera, 2.0f), 24.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (camera, 1.0f), 36.0f, 1e-4f);
}

static void
test_cinematic_errors (void)
{
	g_autoptr(LrgWorld3D)              world = lrg_world3d_new ();
	g_autoptr(LrgSequence)             sequence = lrg_sequence_new ();
	g_autoptr(LrgWorld3DFrameRenderer) frames = lrg_world3d_frame_renderer_new (NULL);
	g_autoptr(LrgCinematicRenderer)    film = NULL;
	g_autoptr(GrlImage)                still = NULL;
	g_autoptr(GError)                  error = NULL;

	lrg_sequence_set_length (sequence, 1.0f);
	film = lrg_cinematic_renderer_new (world, sequence, LRG_FRAME_RENDERER (frames));
	g_assert_false (lrg_cinematic_renderer_render_file (film, "film.txt", NULL, &error));
	g_assert_nonnull (error);
	g_assert_true (error->domain == lrg_cinematic_error_quark ());
	g_assert_cmpint (error->code, ==, LRG_CINEMATIC_ERROR_FORMAT);
	g_clear_error (&error);
	still = lrg_cinematic_renderer_render_still (film, 100000, &error);
	g_assert_null (still);
	g_assert_nonnull (error);
	g_assert_true (error->domain == lrg_cinematic_error_quark ());
	g_assert_cmpint (error->code, ==, LRG_CINEMATIC_ERROR_RANGE);
}

/* ==========================================================================
 * Depth of field and the depth of the scene
 * ========================================================================== */

static void
count_notify (GObject    *object,
              GParamSpec *pspec,
              gpointer    user_data)
{
	(*(guint *) user_data)++;
}

static void
test_dof_settings (void)
{
	g_autoptr(LrgDepthOfField) dof = lrg_depth_of_field_new ();
	gfloat                     blur;
	guint                      notified = 0;

	g_assert_cmpfloat (lrg_depth_of_field_get_focus_distance (dof), ==, 10.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_focus_range (dof), ==, 0.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_aperture (dof), ==, 2.8f);
	g_assert_cmpfloat (lrg_depth_of_field_get_sensor_height (dof), ==, 24.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_meters_per_unit (dof), ==, 1.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_strength (dof), ==, 1.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_max_blur (dof), ==, 32.0f);

	/* a property is the same value, and values out of range are clamped */
	g_object_set (dof, "focus-distance", 5.0f, "focus-range", 0.5f, "aperture", 1.4f, "strength", 2.0f, "max-blur", 20.0f,
	              NULL);
	g_assert_cmpfloat (lrg_depth_of_field_get_focus_distance (dof), ==, 5.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_focus_range (dof), ==, 0.5f);
	g_assert_cmpfloat (lrg_depth_of_field_get_aperture (dof), ==, 1.4f);
	g_assert_cmpfloat (lrg_depth_of_field_get_strength (dof), ==, 2.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_max_blur (dof), ==, 20.0f);
	lrg_depth_of_field_set_max_blur (dof, 1000.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_max_blur (dof), ==, 128.0f);
	lrg_depth_of_field_set_aperture (dof, 0.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_aperture (dof), ==, 0.5f);

	/* a sharp slab as deep as the range */
	lrg_depth_of_field_set_aperture (dof, 1.4f);
	g_assert_cmpfloat (lrg_depth_of_field_get_coc (dof, 5.0f, 45.0f, 1080), ==, 0.0f);

	/* a smaller sensor needs a shorter lens for the same view: less blur */
	lrg_depth_of_field_set_focus_range (dof, 0.0f);
	blur = fabsf (lrg_depth_of_field_get_coc (dof, 50.0f, 45.0f, 1080));
	g_assert_cmpfloat (blur, >, 0.0f);
	g_signal_connect (dof, "notify::sensor-height", G_CALLBACK (count_notify), &notified);
	lrg_depth_of_field_set_sensor_height (dof, 8.0f);
	lrg_depth_of_field_set_sensor_height (dof, 8.0f);
	g_assert_cmpuint (notified, ==, 1);
	g_assert_cmpfloat (lrg_depth_of_field_get_sensor_height (dof), ==, 8.0f);
	g_assert_cmpfloat (fabsf (lrg_depth_of_field_get_coc (dof, 50.0f, 45.0f, 1080)), <, blur);
	lrg_depth_of_field_set_sensor_height (dof, NAN);
	g_assert_cmpfloat (lrg_depth_of_field_get_sensor_height (dof), ==, 8.0f);
	lrg_depth_of_field_set_sensor_height (dof, 5000.0f);
	g_assert_cmpfloat (lrg_depth_of_field_get_sensor_height (dof), ==, 200.0f);
	lrg_depth_of_field_set_sensor_height (dof, 24.0f);

	/* a world of centimetres is close to the lens: more blur */
	lrg_depth_of_field_set_meters_per_unit (dof, 0.1f);
	g_assert_cmpfloat (lrg_depth_of_field_get_meters_per_unit (dof), ==, 0.1f);
	g_assert_cmpfloat (fabsf (lrg_depth_of_field_get_coc (dof, 50.0f, 45.0f, 1080)), >, blur);
	lrg_depth_of_field_set_meters_per_unit (dof, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_depth_of_field_get_meters_per_unit (dof), 0.0001f, 1e-9f);
}

/* An effect that writes down the depth it is given. */
#define TEST_TYPE_DEPTH_EFFECT (test_depth_effect_get_type ())
G_DECLARE_FINAL_TYPE (TestDepthEffect, test_depth_effect, TEST, DEPTH_EFFECT, LrgPostEffect)

struct _TestDepthEffect
{
	LrgPostEffect parent_instance;

	guint  calls;
	guint  texture;
	guint  frame_height;
	gfloat projection[16];
};

G_DEFINE_FINAL_TYPE (TestDepthEffect, test_depth_effect, LRG_TYPE_POST_EFFECT)

static void
test_depth_effect_set_scene_depth (LrgPostEffect *effect,
                                   guint          depth_texture_id,
                                   const gfloat  *projection,
                                   guint          frame_height)
{
	TestDepthEffect *self = TEST_DEPTH_EFFECT (effect);

	self->calls++;
	self->texture = depth_texture_id;
	self->frame_height = frame_height;
	memcpy (self->projection, projection, sizeof self->projection);
}

static void
test_depth_effect_class_init (TestDepthEffectClass *klass)
{
	LRG_POST_EFFECT_CLASS (klass)->set_scene_depth = test_depth_effect_set_scene_depth;
}

static void
test_depth_effect_init (TestDepthEffect *self)
{
}

static void
test_scene_depth (void)
{
	g_autoptr(LrgPostProcessor)  processor = lrg_post_processor_new (W, H);
	g_autoptr(LrgVignette)       plain = lrg_vignette_new ();
	g_autoptr(TestDepthEffect)   effect = g_object_new (TEST_TYPE_DEPTH_EFFECT, NULL);
	gfloat                       projection[16];
	guint                        i;

	for (i = 0; i < 16; i++)
		projection[i] = (gfloat) i;

	/* only an enabled effect that reads the depth asks for it */
	g_assert_false (lrg_post_processor_wants_depth (processor));
	lrg_post_processor_add_effect (processor, LRG_POST_EFFECT (plain));
	g_assert_false (lrg_post_processor_wants_depth (processor));
	lrg_post_processor_add_effect (processor, LRG_POST_EFFECT (effect));
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (effect), FALSE);
	g_assert_false (lrg_post_processor_wants_depth (processor));
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (effect), TRUE);
	g_assert_true (lrg_post_processor_wants_depth (processor));

	lrg_post_processor_set_scene_depth (processor, 7, projection, 480);
	g_assert_cmpuint (effect->calls, ==, 1);
	g_assert_cmpuint (effect->texture, ==, 7);
	g_assert_cmpuint (effect->frame_height, ==, 480);
	g_assert_cmpmem (effect->projection, sizeof effect->projection, projection, sizeof projection);

	lrg_post_effect_set_scene_depth (LRG_POST_EFFECT (effect), 9, projection, 240);
	g_assert_cmpuint (effect->calls, ==, 2);
	g_assert_cmpuint (effect->texture, ==, 9);
	/* one that does not read it is not troubled */
	lrg_post_effect_set_scene_depth (LRG_POST_EFFECT (plain), 9, projection, 240);
}

static void
test_water_reflection (void)
{
	g_autoptr(LrgWaterSurface) water = lrg_water_surface_new ();

	lrg_water_surface_set_reflection (water, LRG_WATER_REFLECTION_MARCHED);
	g_assert_cmpint (lrg_water_surface_get_reflection (water), ==, LRG_WATER_REFLECTION_MARCHED);
	lrg_water_surface_set_reflection (water, (LrgWaterReflection) 40);
	g_assert_cmpint (lrg_water_surface_get_reflection (water), ==, LRG_WATER_REFLECTION_SIMPLE);
}

/* ==========================================================================
 * The depth pass
 * ========================================================================== */

/* A see-through cube that asks to be in the depth pass, and counts. */
#define TEST_TYPE_PANE (test_pane_get_type ())
G_DECLARE_FINAL_TYPE (TestPane, test_pane, TEST, PANE, LrgComponent)

struct _TestPane
{
	LrgComponent parent_instance;

	guint color_draws;
	guint depth_draws;
};

G_DEFINE_FINAL_TYPE (TestPane, test_pane, LRG_TYPE_COMPONENT)

static void
pane_draw (const LrgRenderItem *item,
           LrgRenderCategory    category,
           gpointer             pass_data)
{
	TestPane *self = item->user_data;

	if (lrg_world3d_renderer_is_depth_pass (LRG_WORLD3D_RENDERER (pass_data)))
		self->depth_draws++;
	else
		self->color_draws++;
	DrawCube ((Vector3) { 0.0f, 0.0f, 0.0f }, 1.0f, 1.0f, 1.0f, (Color) { 90, 160, 220, 120 });
}

static void
test_pane_collect_render (LrgComponent  *component,
                          LrgRenderList *list)
{
	const LrgBoundingBox3D bounds = { { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } };
	LrgRenderItem          item;

	lrg_render_item_init_for_entity (&item, lrg_component_get_entity (component), component);
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags |= LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH;
	item.draw_func = pane_draw;
	item.user_data = component;
	lrg_render_item_set_local_bounds (&item, &bounds);
	lrg_render_list_add (list, &item);
}

static void
test_pane_class_init (TestPaneClass *klass)
{
	LRG_COMPONENT_CLASS (klass)->collect_render = test_pane_collect_render;
}

static void
test_pane_init (TestPane *self)
{
}

static void
test_depth_pass (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgPostProcessor)   processor = NULL;
	g_autoptr(LrgDepthOfField)    dof = NULL;
	g_autoptr(LrgEntity3D)        entity = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	g_autoptr(GrlRenderTexture)   target = NULL;
	TestPane                     *pane;

	SKIP_WITHOUT_GPU ();
	world = lrg_world3d_new ();
	renderer = lrg_world3d_renderer_new ();
	processor = lrg_post_processor_new (W, H);
	dof = lrg_depth_of_field_new ();
	entity = lrg_entity3d_new_with_name ("pane");
	camera = lrg_camera3d_new ();
	target = grl_render_texture_new (W, H);
	pane = g_object_new (TEST_TYPE_PANE, NULL);
	g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (pane)));
	g_object_unref (pane);
	lrg_world3d_add_entity (world, entity);
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 4.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);

	lrg_post_processor_add_effect (processor, LRG_POST_EFFECT (dof));
	lrg_world3d_renderer_set_post_processor (renderer, processor);
	lrg_world3d_renderer_set_flags (renderer, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_POST);

	/* nobody reads the depth: colour only */
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), FALSE);
	g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, target, 0, 0));
	g_assert_cmpuint (pane->color_draws, ==, 1);
	g_assert_cmpuint (pane->depth_draws, ==, 0);

	/* the lens does: once more, for the depth alone */
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), TRUE);
	g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, target, 0, 0));
	g_assert_cmpuint (pane->color_draws, ==, 2);
	g_assert_cmpuint (pane->depth_draws, ==, 1);
	g_assert_false (lrg_world3d_renderer_is_depth_pass (renderer));
	lrg_world3d_renderer_release (renderer);
	lrg_post_processor_release (processor);
}

/* ==========================================================================
 * Voxel grids and meshes on the GPU
 * ========================================================================== */

/* Draws @grid seen from (0, 0, 10): how many pixels are mostly red, how
 * many mostly blue, and the mean x of all of them. */
static void
draw_grid (LrgVoxelRenderer *renderer,
           LrgVoxelGrid     *grid,
           gboolean          transparent,
           guint            *red,
           guint            *blue,
           gfloat           *mean_x)
{
	RenderTexture2D target = LoadRenderTexture (W, H);
	Camera3D        camera;
	Image           image;
	gdouble         sum = 0.0;
	gint            x;
	gint            y;

	memset (&camera, 0, sizeof camera);
	camera.position = (Vector3) { 0.0f, 0.0f, 10.0f };
	camera.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	camera.fovy = 45.0f;
	camera.projection = CAMERA_PERSPECTIVE;
	BeginTextureMode (target);
	ClearBackground ((Color) { 0, 0, 0, 255 });
	BeginMode3D (camera);
	lrg_voxel_renderer_draw_grid (renderer, grid, transparent);
	EndMode3D ();
	EndTextureMode ();

	image = LoadImageFromTexture (target.texture);
	*red = 0;
	*blue = 0;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
		{
			Color c = GetImageColor (image, x, y);

			if (MAX (c.r, c.b) < 30)
				continue;
			sum += x;
			if (c.r > c.b)
				(*red)++;
			else
				(*blue)++;
		}
	*mean_x = *red + *blue > 0 ? (gfloat) (sum / (gdouble) (*red + *blue)) : 0.0f;
	UnloadImage (image);
	UnloadRenderTexture (target);
}

static void
test_draw_grid (void)
{
	g_autoptr(LrgVoxelWorld)    world = NULL;
	g_autoptr(LrgVoxelRenderer) renderer = NULL;
	g_autoptr(LrgVoxelGrid)     grid = NULL;
	LrgVoxelBlockRegistry      *registry;
	guint16                     brick;
	guint16                     glass;
	guint                       red;
	guint                       blue;
	guint                       first;
	gfloat                      mean_x;

	SKIP_WITHOUT_GPU ();
	world = lrg_voxel_world_new ();
	registry = lrg_voxel_world_get_registry (world);
	brick = lrg_voxel_block_registry_add (registry, "brick", NULL);
	lrg_voxel_block_registry_set_color (registry, brick, 230, 20, 20, 255);
	glass = lrg_voxel_block_registry_add (registry, "glass", NULL);
	lrg_voxel_block_registry_set_render_mode (registry, glass, LRG_VOXEL_RENDER_TRANSPARENT);
	lrg_voxel_block_registry_set_color (registry, glass, 20, 20, 230, 160);
	renderer = lrg_voxel_renderer_new (world);

	/* a brick on the left of a pane, seen from the front */
	grid = lrg_voxel_grid_new (registry, 2, 1, 1, 1.0f);
	lrg_voxel_grid_set_voxel (grid, 0, 0, 0, brick, 0);
	lrg_voxel_grid_set_voxel (grid, 1, 0, 0, glass, 0);

	/* each half draws its own faces only */
	draw_grid (renderer, grid, FALSE, &red, &blue, &mean_x);
	g_assert_cmpuint (red, >, 20);
	g_assert_cmpuint (blue, ==, 0);
	g_assert_cmpfloat (mean_x, <, W / 2);
	first = red;
	draw_grid (renderer, grid, TRUE, &red, &blue, &mean_x);
	g_assert_cmpuint (red, ==, 0);
	g_assert_cmpuint (blue, >, 20);
	g_assert_cmpfloat (mean_x, >, W / 2);

	/* it is drawn at its pose, and a change is seen in the next picture */
	lrg_voxel_grid_set_pose (grid, 2.0, 0.0, 0.0, 0.0);
	draw_grid (renderer, grid, FALSE, &red, &blue, &mean_x);
	g_assert_cmpuint (red, >, 0);
	g_assert_cmpfloat (mean_x, >, W / 2);
	lrg_voxel_grid_set_pose (grid, 0.0, 0.0, 0.0, 0.0);
	lrg_voxel_grid_set_voxel (grid, 1, 0, 0, brick, 0);
	draw_grid (renderer, grid, FALSE, &red, &blue, &mean_x);
	g_assert_cmpuint (red, >, first * 3 / 2);
	draw_grid (renderer, grid, TRUE, &red, &blue, &mean_x);
	g_assert_cmpuint (red + blue, ==, 0);
	lrg_voxel_renderer_release_gpu (renderer);
}

static void
test_mesh_from_gpu_mesh (void)
{
	const gfloat              positions[12] = { 0, 0, 0, 2, 0, 0, 2, 3, 0, 0, 3, 0 };
	const gfloat              normals[12] = { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 };
	const guint16             indices[6] = { 0, 1, 2, 0, 2, 3 };
	g_autoptr(GrlMesh)        source = NULL;
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autoptr(GError)         error = NULL;
	const guint32            *stored;
	gsize                     n = 0;
	guint                     i;

	SKIP_WITHOUT_GPU ();
	source = grl_mesh_new_custom (positions, 4, normals, indices, 6);
	mesh = lrg_mesh_data_new_from_mesh (source, &error);
	g_assert_no_error (error);
	/* the data is the mesh's own from here on */
	g_clear_object (&source);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 4);
	g_assert_cmpmem (lrg_mesh_data_get_positions (mesh, NULL), sizeof positions, positions, sizeof positions);
	g_assert_cmpmem (lrg_mesh_data_get_normals (mesh, NULL), sizeof normals, normals, sizeof normals);
	stored = lrg_mesh_data_get_indices (mesh, &n);
	g_assert_cmpuint (n, ==, 6);
	for (i = 0; i < 6; i++)
		g_assert_cmpuint (stored[i], ==, indices[i]);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (mesh), 6.0, 1e-6);
}

static gboolean
gpu_init (void)
{
	const gchar *display = g_getenv ("DISPLAY");

	/* never on a live Wayland session: xrun.sh unsets WAYLAND_DISPLAY */
	if (display == NULL || *display == '\0' || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-studio-api-cinematic");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();

	g_test_add_func ("/studio-api-cinematic/types/enums", test_enums);
	g_test_add_func ("/studio-api-cinematic/types/flags", test_flags);
	g_test_add_func ("/studio-api-cinematic/rig-stages", test_rig_stages);
	g_test_add_func ("/studio-api-cinematic/cutscene/file", test_cutscene_file);
	g_test_add_func ("/studio-api-cinematic/cutscene/director", test_cutscene_director);
	g_test_add_func ("/studio-api-cinematic/camera/shot", test_camera_shot);
	g_test_add_func ("/studio-api-cinematic/camera/physical", test_physical_camera);
	g_test_add_func ("/studio-api-cinematic/errors", test_cinematic_errors);
	g_test_add_func ("/studio-api-cinematic/dof/settings", test_dof_settings);
	g_test_add_func ("/studio-api-cinematic/dof/scene-depth", test_scene_depth);
	g_test_add_func ("/studio-api-cinematic/dof/depth-pass", test_depth_pass);
	g_test_add_func ("/studio-api-cinematic/water-reflection", test_water_reflection);
	g_test_add_func ("/studio-api-cinematic/gpu/voxel-grid", test_draw_grid);
	g_test_add_func ("/studio-api-cinematic/gpu/mesh", test_mesh_from_gpu_mesh);

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
