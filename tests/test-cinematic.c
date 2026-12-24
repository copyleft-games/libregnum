/* test-cinematic.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The cinematics module: physical camera, shots, paths, rigs, frame
 * renderers and LrgCinematicRenderer.  Everything but the /gpu tests runs
 * without a display, filming through a small ray caster written against
 * the LrgFrameRenderer interface.
 *
 * LRG_TEST_CINEMATIC_OUT=DIR keeps the pictures of the GPU tests.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <raylib.h>
#include <string.h>

#define EPS (1e-3f)
#define RAD (180.0f / (gfloat) G_PI)

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static LrgEntity3D *
add_entity (LrgWorld3D  *world,
            const gchar *name,
            gfloat       x,
            gfloat       y,
            gfloat       z)
{
	LrgEntity3D  *e = lrg_entity3d_new_with_name (name);
	const gfloat  p[3] = { x, y, z };

	lrg_entity3d_set_guid (e, name);
	lrg_entity3d_set_position (e, p);
	lrg_world3d_add_entity (world, e);
	g_object_unref (e);
	return e;
}

/* Adds a component made by @c, dropping our reference. */
static gpointer
add_component (LrgEntity3D *e,
               gpointer     c)
{
	g_assert_true (lrg_entity3d_add_component (e, LRG_COMPONENT (c)));
	g_object_unref (c);
	return c;
}

static LrgEntity3D *
add_camera (LrgWorld3D  *world,
            const gchar *name,
            gfloat       x,
            gfloat       y,
            gfloat       z)
{
	LrgEntity3D *e = add_entity (world, name, x, y, z);

	add_component (e, lrg_camera_component_new ());
	add_component (e, lrg_physical_camera_new ());
	return e;
}

/* Where @point is in the picture of @view: -1 .. 1, right and up. */
static gboolean
project (const LrgWorld3DView *view,
         const gfloat         *point,
         gfloat               *x,
         gfloat               *y)
{
	gfloat v[16], p[16], m[16], w;
	gfloat out[2];
	guint  i;

	lrg_world3d_view_get_view_matrix (view, v);
	lrg_world3d_view_get_projection_matrix (view, p);
	lrg_math3d_multiply (p, v, m);
	w = m[3] * point[0] + m[7] * point[1] + m[11] * point[2] + m[15];
	for (i = 0; i < 2; i++)
		out[i] = (m[i] * point[0] + m[4 + i] * point[1] + m[8 + i] * point[2] + m[12 + i]) / w;
	*x = out[0];
	*y = out[1];
	return w > 0.0f;
}

static void
shot_of (LrgEntity3D   *camera,
         gint           width,
         gint           height,
         LrgCameraShot *shot)
{
	g_assert_true (lrg_camera_shot_init_from_entity (shot, camera, width, height, 24.0f));
}

static void
remove_dir (const gchar *dir)
{
	g_autoptr(GDir) d = g_dir_open (dir, 0, NULL);
	const gchar    *name;

	while (d != NULL && (name = g_dir_read_name (d)) != NULL)
	{
		g_autofree gchar *path = g_build_filename (dir, name, NULL);

		g_unlink (path);
	}
	g_rmdir (dir);
}

/* ==========================================================================
 * A frame renderer in a few lines: white balls on black
 * ========================================================================== */

#define TEST_TYPE_BALLS (test_balls_get_type ())
G_DECLARE_FINAL_TYPE (TestBalls, test_balls, TEST, BALLS, GObject)

struct _TestBalls
{
	GObject  parent_instance;

	gfloat   radius;
	guint    begun;
	guint    ended;
	guint    calls;
	guint    fail_at;      /* call that fails, 0 for none */
	gint     width;
	gint     height;
	GArray  *times;        /* gdouble */
	LrgWorld3DRenderer *held;  /* as the GPU frame renderer has one */
};

enum
{
	BALLS_PROP_0,
	BALLS_PROP_RADIUS,
	BALLS_PROP_HELD
};

static gboolean
balls_begin (LrgFrameRenderer  *iface,
             gint               width,
             gint               height,
             GError           **error)
{
	TestBalls *self = TEST_BALLS (iface);

	(void) error;
	self->begun++;
	self->width = width;
	self->height = height;
	return TRUE;
}

static gboolean
balls_render (LrgFrameRenderer      *iface,
              LrgWorld3D            *world,
              const LrgCameraShot   *shot,
              const LrgFrameSample  *sample,
              LrgHdrImage           *out,
              GError               **error)
{
	TestBalls            *self = TEST_BALLS (iface);
	g_autoptr(GPtrArray)  balls = lrg_world3d_find_by_tag (world, "ball");
	LrgWorld3DView        view;
	gfloat                m[16], inv[16];
	gfloat                gain = exp2f (shot->exposure);
	gint                  x, y;
	guint                 i;

	self->calls++;
	if (self->fail_at != 0 && self->calls == self->fail_at)
	{
		g_set_error_literal (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER, "asked to fail");
		return FALSE;
	}
	g_assert_cmpint ((gint) lrg_hdr_image_get_width (out), ==, self->width);
	g_assert_cmpint ((gint) lrg_hdr_image_get_height (out), ==, self->height);
	g_assert_cmpuint (sample->index, <, sample->count);
	g_array_append_val (self->times, sample->time);

	lrg_camera_shot_jitter (shot, sample->lens_x, sample->lens_y, sample->pixel_x, sample->pixel_y, &view);
	lrg_world3d_view_get_view_matrix (&view, m);
	lrg_math3d_invert (m, inv);
	for (y = 0; y < self->height; y++)
	{
		for (x = 0; x < self->width; x++)
		{
			gfloat t = tanf (view.fovy / RAD * 0.5f);
			gfloat d[3] = { (2.0f * ((gfloat) x + 0.5f) / (gfloat) self->width - 1.0f) * t * view.width / view.height,
			                (1.0f - 2.0f * ((gfloat) y + 0.5f) / (gfloat) self->height) * t, -1.0f };
			gfloat v = 0.0f, len;
			gfloat rgb[3];

			lrg_math3d_transform_direction (inv, d, d);
			len = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			for (i = 0; i < balls->len; i++)
			{
				gfloat c[3], along, dist2;

				lrg_entity3d_get_world_position (g_ptr_array_index (balls, i), c);
				c[0] -= view.position[0];
				c[1] -= view.position[1];
				c[2] -= view.position[2];
				along = (c[0] * d[0] + c[1] * d[1] + c[2] * d[2]) / len;
				dist2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] - along * along;
				if (along > 0.0f && dist2 < self->radius * self->radius)
					v = gain;
			}
			rgb[0] = rgb[1] = rgb[2] = v;
			lrg_hdr_image_set_pixel (out, (guint) x, (guint) y, rgb);
		}
	}
	return TRUE;
}

static void
balls_end (LrgFrameRenderer *iface)
{
	TEST_BALLS (iface)->ended++;
}

static void
balls_iface_init (LrgFrameRendererInterface *iface)
{
	iface->begin = balls_begin;
	iface->render = balls_render;
	iface->end = balls_end;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestBalls, test_balls, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_FRAME_RENDERER, balls_iface_init))

static void
test_balls_get_property (GObject    *object,
                         guint       id,
                         GValue     *value,
                         GParamSpec *pspec)
{
	(void) pspec;
	if (id == BALLS_PROP_HELD)
		g_value_set_object (value, TEST_BALLS (object)->held);
	else
		g_value_set_float (value, TEST_BALLS (object)->radius);
}

static void
test_balls_set_property (GObject      *object,
                         guint         id,
                         const GValue *value,
                         GParamSpec   *pspec)
{
	(void) pspec;
	if (id == BALLS_PROP_HELD)
		g_set_object (&TEST_BALLS (object)->held, g_value_get_object (value));
	else
		TEST_BALLS (object)->radius = g_value_get_float (value);
}

static void
test_balls_finalize (GObject *object)
{
	g_array_unref (TEST_BALLS (object)->times);
	g_clear_object (&TEST_BALLS (object)->held);
	G_OBJECT_CLASS (test_balls_parent_class)->finalize (object);
}

static void
test_balls_class_init (TestBallsClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = test_balls_get_property;
	object_class->set_property = test_balls_set_property;
	object_class->finalize = test_balls_finalize;
	g_object_class_install_property (object_class, BALLS_PROP_RADIUS,
	                                 g_param_spec_float ("radius", NULL, NULL, 0.0f, 100.0f, 0.5f,
	                                                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
	g_object_class_install_property (object_class, BALLS_PROP_HELD,
	                                 g_param_spec_object ("held", NULL, NULL, LRG_TYPE_WORLD3D_RENDERER,
	                                                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
test_balls_init (TestBalls *self)
{
	self->radius = 0.5f;
	self->times = g_array_new (FALSE, FALSE, sizeof (gdouble));
}

/* ==========================================================================
 * Physical camera
 * ========================================================================== */

static void
test_physical_fov (void)
{
	g_autoptr(LrgPhysicalCamera) c = lrg_physical_camera_new ();
	gfloat                       w, h;

	/* A 50 mm lens on 36 x 24 mm: 26.99 degrees tall, 39.6 wide */
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_fov (c, 0.0f), 26.991f, 0.01f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_fov (c, 1.5f), 26.991f, 0.01f);
	/* 16:9 inside the sensor keeps its width: 20.25 mm tall */
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (c, 16.0f / 9.0f), 20.25f, EPS);
	/* a square keeps its height */
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (c, 1.0f), 24.0f, EPS);
	g_object_set (c, "sensor-fit", LRG_SENSOR_FIT_VERTICAL, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (c, 16.0f / 9.0f), 24.0f, EPS);
	g_object_set (c, "sensor-fit", LRG_SENSOR_FIT_HORIZONTAL, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (c, 1.0f), 36.0f, EPS);
	g_object_set (c, "sensor-fit", LRG_SENSOR_FIT_OVERSCAN, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (c, 16.0f / 9.0f), 24.0f, EPS);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (c, 1.0f), 36.0f, EPS);

	/* Anamorphic: a 21.95 mm sensor sees 43.9 mm */
	g_object_set (c, "sensor-fit", LRG_SENSOR_FIT_FILL, "squeeze", 2.0f, NULL);
	lrg_physical_camera_set_sensor_size (c, 21.95f, 18.6f);
	lrg_physical_camera_get_sensor_size (c, &w, &h);
	g_assert_cmpfloat (w, ==, 21.95f);
	g_assert_cmpfloat (h, ==, 18.6f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_picture_height (c, 2.39f), 43.9f / 2.39f, EPS);

	lrg_physical_camera_set_fov (c, 40.0f, 2.39f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_fov (c, 2.39f), 40.0f, 0.001f);

	/* Settings are clamped, nonsense is ignored */
	lrg_physical_camera_set_focal_length (c, -5.0f);
	g_assert_cmpfloat (lrg_physical_camera_get_focal_length (c), ==, 1.0f);
	lrg_physical_camera_set_focal_length (c, NAN);
	g_assert_cmpfloat (lrg_physical_camera_get_focal_length (c), ==, 1.0f);
	g_type_class_unref (g_type_class_ref (LRG_TYPE_SENSOR_FIT));
}

static void
test_physical_exposure (void)
{
	g_autoptr(LrgPhysicalCamera) c = lrg_physical_camera_new ();
	gfloat                       base;

	/* f/2.8, 1/48 s, ISO 100 */
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_shutter_time (c, 0.0f), 1.0f / 48.0f, 1e-6f);
	base = lrg_physical_camera_get_ev100 (c, 0.0f);
	g_assert_cmpfloat_with_epsilon (base, log2f (2.8f * 2.8f * 48.0f), EPS);
	/* The settings do not matter until they are asked to */
	lrg_physical_camera_set_f_number (c, 8.0f);
	g_assert_cmpfloat (lrg_physical_camera_get_exposure (c, 0.0f), ==, 0.0f);
	g_object_set (c, "exposure-compensation", 1.5f, NULL);
	g_assert_cmpfloat (lrg_physical_camera_get_exposure (c, 0.0f), ==, 1.5f);

	g_object_set (c, "exposure-compensation", 0.0f, "physical-exposure", TRUE, NULL);
	lrg_physical_camera_set_f_number (c, 2.8f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_exposure (c, 0.0f), 0.0f, EPS);
	/* One stop each: aperture, shutter, sensitivity */
	lrg_physical_camera_set_f_number (c, 2.8f * sqrtf (2.0f));
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_exposure (c, 0.0f), -1.0f, EPS);
	lrg_physical_camera_set_shutter_angle (c, 90.0f);
	g_assert_cmpfloat (lrg_physical_camera_get_shutter_angle (c), ==, 90.0f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_exposure (c, 0.0f), -2.0f, EPS);
	g_object_set (c, "iso", 400.0f, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_exposure (c, 0.0f), 0.0f, EPS);
	/* 48 frames a second halve the time */
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_exposure (c, 48.0f), -1.0f, EPS);
	/* a closed shutter is still finite */
	lrg_physical_camera_set_shutter_angle (c, 0.0f);
	g_assert_true (isfinite (lrg_physical_camera_get_exposure (c, 0.0f)));
}

static void
test_physical_focus_range (void)
{
	g_autoptr(LrgPhysicalCamera) c = lrg_physical_camera_new ();
	gfloat                       n, f, n2, f2;

	/* 50 mm f/2.8 at 3 m, circle of confusion 0.02884 mm: the textbook
	 * hyperfocal distance is 31.0 m, so 2.736 .. 3.32 m */
	lrg_physical_camera_set_focus_distance (c, 3.0f);
	lrg_physical_camera_get_focus_range (c, &n, &f);
	g_assert_cmpfloat_with_epsilon (n, 2.739f, 0.01f);
	g_assert_cmpfloat_with_epsilon (f, 3.316f, 0.01f);
	/* in centimetre units the same lens gives the same picture */
	g_object_set (c, "meters-per-unit", 0.01f, NULL);
	lrg_physical_camera_set_focus_distance (c, 300.0f);
	lrg_physical_camera_get_focus_range (c, &n2, &f2);
	g_assert_cmpfloat_with_epsilon (n2, n * 100.0f, 0.1f);
	g_assert_cmpfloat_with_epsilon (f2, f * 100.0f, 0.1f);
	lrg_physical_camera_set_focus_distance (c, 5000.0f);
	lrg_physical_camera_get_focus_range (c, NULL, &f);
	g_assert_cmpfloat (f, ==, G_MAXFLOAT);
}

/* The camera component follows the lens, also from a sequence. */
static void
test_physical_drives_camera (void)
{
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	LrgEntity3D                 *e = add_camera (world, "cam", 0, 0, 0);
	LrgCameraComponent          *cc = (LrgCameraComponent *) lrg_entity3d_get_component (e, LRG_TYPE_CAMERA_COMPONENT);
	LrgPhysicalCamera           *lens = lrg_physical_camera_from_entity (e);
	g_autoptr(LrgSequence)       seq = lrg_sequence_new ();
	g_autoptr(LrgSequenceTrack)  track = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_PROPERTY, "zoom");
	g_autoptr(LrgSequencePlayer) player = NULL;

	g_assert_nonnull (lens);
	g_assert_cmpfloat_with_epsilon (lrg_camera_component_get_fov (cc), 26.991f, 0.01f);
	g_assert_cmpfloat_with_epsilon (lrg_camera3d_get_fovy (lrg_camera_component_get_camera (cc)), 26.991f, 0.01f);
	lrg_physical_camera_set_focal_length (lens, 24.0f);
	g_assert_cmpfloat_with_epsilon (lrg_camera_component_get_fov (cc), 53.13f, 0.01f);

	lrg_sequence_set_length (seq, 2.0f);
	lrg_sequence_track_set_binding (track, "cam");
	lrg_sequence_track_set_component_type (track, "LrgPhysicalCamera");
	lrg_sequence_track_set_property_name (track, "focal-length");
	lrg_sequence_curve_set_key (lrg_sequence_track_get_curve (track), 0.0f, 24.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_curve_set_key (lrg_sequence_track_get_curve (track), 2.0f, 74.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_add_track (seq, track);
	player = lrg_sequence_player_new (seq);
	lrg_sequence_player_set_world (player, world);
	lrg_sequence_player_set_time (player, 1.04f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focal_length (lens), 50.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon (lrg_camera_component_get_fov (cc), 26.991f, 0.01f);

	/* A camera component that comes later is found in late update */
	{
		LrgEntity3D        *e2 = add_entity (world, "late", 0, 0, 0);
		LrgCameraComponent *cc2;

		add_component (e2, lrg_physical_camera_new ());
		cc2 = add_component (e2, lrg_camera_component_new ());
		lrg_world3d_step (world, 0.1f);
		g_assert_cmpfloat_with_epsilon (lrg_camera_component_get_fov (cc2), 26.991f, 0.01f);
		lrg_physical_camera_sync (lrg_physical_camera_from_entity (e2));
	}
}

/* ==========================================================================
 * Shots
 * ========================================================================== */

static void
test_shot_from_entity (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	LrgEntity3D           *e = add_camera (world, "cam", 1, 2, 3);
	LrgEntity3D           *plain = add_entity (world, "plain", 0, 0, 0);
	LrgPhysicalCamera     *lens = lrg_physical_camera_from_entity (e);
	const gfloat           turn[3] = { 0.0f, (gfloat) G_PI / 2.0f, 0.0f };
	g_autoptr(LrgCamera3D) free_camera = lrg_camera3d_new ();
	g_autoptr(LrgCameraShot) copy = NULL;
	LrgCameraShot          s, s2;
	gfloat                 q[4], fwd[3];
	const gfloat           ahead[3] = { 0.0f, 0.0f, -1.0f };

	lrg_entity3d_set_rotation_euler (e, turn);
	g_object_set (lrg_entity3d_get_component (e, LRG_TYPE_CAMERA_COMPONENT), "near", 0.5f, "far", 50.0f,
	              "cull-mask", 5u, NULL);
	shot_of (e, 1920, 1080, &s);
	/* turned a quarter to the left: looking down -X */
	g_assert_cmpfloat_with_epsilon (s.view.position[1], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon (s.view.target[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon (s.view.target[2], 3.0f, EPS);
	g_assert_cmpfloat (s.view.near_plane, ==, 0.5f);
	g_assert_cmpfloat (s.view.far_plane, ==, 50.0f);
	g_assert_cmpuint (s.view.cull_mask, ==, 5);
	/* the field of view is this picture's, not the sensor's */
	g_assert_cmpfloat_with_epsilon (s.view.fovy, lrg_physical_camera_get_fov (lens, 16.0f / 9.0f), EPS);
	g_assert_cmpfloat (s.f_number, ==, 2.8f);
	lrg_camera_shot_get_rotation (&s, q);
	lrg_math3d_quat_rotate_vector (q, ahead, fwd);
	g_assert_cmpfloat_with_epsilon (fwd[0], -1.0f, EPS);

	/* the same through the component's camera */
	lrg_camera_shot_init_from_camera (&s2, lrg_camera_component_get_camera (
	                                  (LrgCameraComponent *) lrg_entity3d_get_component (e, LRG_TYPE_CAMERA_COMPONENT)),
	                                  1920, 1080, 24.0f);
	g_assert_cmpmem (&s, sizeof s, &s2, sizeof s2);
	copy = lrg_camera_shot_copy (&s);
	g_assert_cmpmem (&s, sizeof s, copy, sizeof *copy);

	/* a camera of its own is a pinhole */
	lrg_camera3d_set_fovy (free_camera, 33.0f);
	lrg_camera_shot_init_from_camera (&s2, free_camera, 100, 100, 0.0f);
	g_assert_cmpfloat (s2.view.fovy, ==, 33.0f);
	g_assert_cmpfloat (lrg_camera_shot_get_lens_radius (&s2), ==, 0.0f);
	g_assert_cmpfloat (lrg_camera_shot_get_blur (&s2, 3.0f), ==, 0.0f);

	/* and an entity without a camera says so */
	g_assert_false (lrg_camera_shot_init_from_entity (&s2, plain, 100, 100, 0.0f));

	lrg_camera_shot_apply (&s, free_camera);
	g_assert_cmpfloat_with_epsilon (lrg_camera3d_get_fovy (free_camera), s.view.fovy, EPS);
	lrg_camera_shot_init_from_camera (&s2, free_camera, 1920, 1080, 0.0f);
	g_assert_cmpfloat_with_epsilon (s2.view.target[0], s.view.target[0], EPS);
}

/* The blur of a shot, of LrgPhotoDof set up from it, and of the views of
 * its lens agree. */
static void
test_shot_lens (void)
{
	g_autoptr(LrgPhotoDof) dof = lrg_photo_dof_new ();
	LrgCameraShot          s;
	guint                  k;
	const gfloat           heights[3] = { 24.0f, 10.0f, 52.0f };

	for (k = 0; k < G_N_ELEMENTS (heights); k++)
	{
		gfloat       focus[3], behind[3];
		gfloat       x, y, cx, cy, widest = 0.0f;
		const gfloat d = 12.0f;
		guint        i;

		lrg_camera_shot_init (&s, 1920, 1080);
		s.view.position[0] = 1.0f;
		s.view.position[1] = 2.0f;
		s.view.position[2] = 5.0f;
		s.view.target[0] = 1.0f;
		s.view.target[1] = 2.0f;
		s.view.target[2] = 0.0f;
		s.picture_height = heights[k];
		s.focal_length = 50.0f;
		s.view.fovy = 2.0f * atanf (s.picture_height / 100.0f) * RAD;
		s.f_number = 1.4f;
		s.focus_distance = 4.0f;

		/* 50 mm / 2.8 = 17.86 mm across at f/2.8: 35.7 at f/1.4 */
		g_assert_cmpfloat_with_epsilon (lrg_camera_shot_get_lens_radius (&s), 0.05f / 2.8f, 1e-5f);
		g_assert_cmpfloat (lrg_camera_shot_get_blur (&s, 4.0f), ==, 0.0f);

		lrg_camera_shot_configure_dof (&s, dof);
		lrg_photo_dof_set_max_blur (dof, 64.0f);
		g_assert_true (lrg_photo_dof_get_enabled (dof));
		/* (the effect counts the lens moving out to focus: up to 3 %) */
		g_assert_cmpfloat_with_epsilon (lrg_photo_dof_get_coc (dof, d, 1080) / lrg_camera_shot_get_blur (&s, d),
		                                1.0f, 0.035f);

		/* The point in focus stays put, others spread to the blur */
		focus[0] = behind[0] = 1.3f;
		focus[1] = behind[1] = 2.2f;
		focus[2] = 1.0f;
		behind[2] = 5.0f - d;
		project (&s.view, behind, &cx, &cy);
		for (i = 0; i < 64; i++)
		{
			LrgFrameSample sample;
			LrgWorld3DView v;
			gfloat         fx, fy, dist;

			lrg_frame_sample_init (&sample, 0, i, 64, 0.0);
			g_assert_cmpfloat (sample.lens_x * sample.lens_x + sample.lens_y * sample.lens_y, <=, 1.0001f);
			g_assert_cmpfloat (fabsf (sample.pixel_x), <=, 0.5f);
			lrg_camera_shot_jitter (&s, sample.lens_x, sample.lens_y, 0.0f, 0.0f, &v);
			project (&s.view, focus, &fx, &fy);
			project (&v, focus, &x, &y);
			g_assert_cmpfloat_with_epsilon (x, fx, 1e-3f);
			g_assert_cmpfloat_with_epsilon (y, fy, 1e-3f);
			project (&v, behind, &x, &y);
			dist = hypotf ((x - cx) * 960.0f, (y - cy) * 540.0f);
			widest = MAX (widest, dist);
		}
		g_assert_cmpfloat (widest, <, lrg_camera_shot_get_blur (&s, d) * 1.03f);
		g_assert_cmpfloat (widest, >, lrg_camera_shot_get_blur (&s, d) * 0.9f);
	}

	/* The pixel shift moves the picture by that many pixels */
	{
		LrgWorld3DView v;
		const gfloat   p[3] = { 1.0f, 2.0f, 1.0f };
		gfloat         x, y;

		lrg_camera_shot_jitter (&s, 0.0f, 0.0f, 0.5f, -0.25f, &v);
		project (&v, p, &x, &y);
		g_assert_cmpfloat_with_epsilon (x * 960.0f, 0.5f, 0.01f);
		g_assert_cmpfloat_with_epsilon (-y * 540.0f, -0.25f, 0.01f);
		s.view.orthographic = TRUE;
		lrg_camera_shot_jitter (&s, 1.0f, 1.0f, 0.5f, -0.25f, &v);
		project (&v, p, &x, &y);
		g_assert_cmpfloat_with_epsilon (x * 960.0f, 0.5f, 0.01f);
		g_assert_cmpfloat_with_epsilon (-y * 540.0f, -0.25f, 0.01f);
	}

	/* A pinhole turns the effect off */
	s.f_number = 0.0f;
	lrg_camera_shot_configure_dof (&s, dof);
	g_assert_false (lrg_photo_dof_get_enabled (dof));
}

static void
test_shot_blend (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *a = add_camera (world, "a", 0, 0, 0);
	LrgEntity3D          *b = add_camera (world, "b", 4, 0, 0);
	const gfloat          turn[3] = { 0.0f, (gfloat) G_PI / 2.0f, 0.0f };
	LrgCameraShot         sa, sb, m;
	gfloat                q[4], fwd[3];
	const gfloat          ahead[3] = { 0.0f, 0.0f, -1.0f };

	lrg_entity3d_set_rotation_euler (b, turn);
	lrg_physical_camera_set_focal_length (lrg_physical_camera_from_entity (a), 25.0f);
	lrg_physical_camera_set_focal_length (lrg_physical_camera_from_entity (b), 100.0f);
	lrg_physical_camera_set_focus_distance (lrg_physical_camera_from_entity (a), 1.0f);
	lrg_physical_camera_set_focus_distance (lrg_physical_camera_from_entity (b), 100.0f);
	shot_of (a, 300, 200, &sa);
	shot_of (b, 300, 200, &sb);

	lrg_camera_shot_blend (&sa, &sb, 0.5f, &m);
	g_assert_cmpfloat_with_epsilon (m.view.position[0], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon (m.focal_length, 50.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (m.view.fovy, 26.991f, 0.01f);
	g_assert_cmpfloat_with_epsilon (m.focus_distance, 1.0f / 0.505f, EPS);
	lrg_camera_shot_get_rotation (&m, q);
	lrg_math3d_quat_rotate_vector (q, ahead, fwd);
	g_assert_cmpfloat_with_epsilon (fwd[0], -sqrtf (0.5f), EPS);
	g_assert_cmpfloat_with_epsilon (fwd[2], -sqrtf (0.5f), EPS);

	/* the ends are the shots themselves; writing over an input works */
	lrg_camera_shot_blend (&sa, &sb, 1.0f, &sa);
	g_assert_cmpfloat_with_epsilon (sa.view.position[0], 4.0f, EPS);
	g_assert_cmpfloat_with_epsilon (sa.focal_length, 100.0f, 0.01f);
	/* a pinhole borrows the other's lens */
	sa.f_number = 0.0f;
	lrg_camera_shot_blend (&sa, &sb, 0.2f, &m);
	g_assert_cmpfloat (m.f_number, ==, sb.f_number);
}

/* ==========================================================================
 * Paths
 * ========================================================================== */

static void
test_path (void)
{
	g_autoptr(LrgCameraPath) path = lrg_camera_path_new ();
	const gfloat             bent[12] = { 0, 0, 0, 1, 0, 0, 10, 0, 0, 10, 0, 10 };
	const gfloat             square[12] = { 1, 0, 1, -1, 0, 1, -1, 0, -1, 1, 0, -1 };
	gfloat                   p[3], q[3], t[3], length, best;
	guint                    i;

	g_assert_false (lrg_camera_path_evaluate (path, 0.0f, p, NULL));
	lrg_camera_path_add_point (path, 1.0f, 2.0f, 3.0f);
	g_assert_true (lrg_camera_path_evaluate (path, 5.0f, p, t));
	g_assert_cmpfloat (p[1], ==, 2.0f);
	g_assert_cmpfloat (lrg_camera_path_get_length (path), ==, 0.0f);

	/* Two points are a straight line */
	lrg_camera_path_add_point (path, 1.0f, 2.0f, 13.0f);
	g_assert_cmpfloat_with_epsilon (lrg_camera_path_get_length (path), 10.0f, EPS);
	g_assert_true (lrg_camera_path_evaluate (path, 2.5f, p, t));
	g_assert_cmpfloat_with_epsilon (p[2], 5.5f, EPS);
	g_assert_cmpfloat_with_epsilon (t[2], 1.0f, EPS);

	/* It passes through every point, at an even speed although the
	 * points are not evenly spaced */
	lrg_camera_path_set_points (path, bent, 4);
	g_assert_cmpuint (lrg_camera_path_get_n_points (path), ==, 4);
	length = lrg_camera_path_get_length (path);
	g_assert_cmpfloat (length, >, 20.0f);
	g_assert_cmpfloat (length, <, 23.0f);
	best = G_MAXFLOAT;
	lrg_camera_path_evaluate (path, 0.0f, q, NULL);
	for (i = 1; i <= 400; i++)
	{
		gfloat step;

		lrg_camera_path_evaluate (path, length * (gfloat) i / 400.0f, p, t);
		step = sqrtf ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
		g_assert_cmpfloat_with_epsilon (step, length / 400.0f, length / 400.0f * 0.03f);
		best = MIN (best, hypotf (p[0] - 10.0f, p[2]));
		memcpy (q, p, sizeof q);
	}
	g_assert_cmpfloat (best, <, 0.05f);
	/* past the ends it stays */
	lrg_camera_path_evaluate (path, 1000.0f, p, NULL);
	g_assert_cmpfloat_with_epsilon (p[2], 10.0f, EPS);

	/* A loop wraps */
	lrg_camera_path_set_points (path, square, 4);
	g_assert_false (lrg_camera_path_get_closed (path));
	lrg_camera_path_set_closed (path, TRUE);
	g_assert_true (lrg_camera_path_get_closed (path));
	length = lrg_camera_path_get_length (path);
	lrg_camera_path_evaluate (path, length * 0.25f, p, NULL);
	g_assert_cmpfloat_with_epsilon (p[0], -1.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (p[2], 1.0f, 0.01f);
	lrg_camera_path_evaluate (path, -length * 0.75f, q, NULL);
	g_assert_cmpfloat_with_epsilon (p[0], q[0], 0.01f);
	g_assert_cmpfloat_with_epsilon (p[2], q[2], 0.01f);
}

/* ==========================================================================
 * Rigs
 * ========================================================================== */

/* The target is where it was asked to be, for awkward directions, picture
 * shapes, offsets and rolls. */
static void
test_rig_framing (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *hero = add_entity (world, "hero", 0, 0, 0);
	LrgEntity3D          *cam = add_camera (world, "cam", 0, 0, 0);
	LrgFramingRig        *rig = add_component (cam, lrg_framing_rig_new ());
	const gfloat          places[5][3] = { { 0, 0, -5 }, { 4, 3, 2 }, { -6, -2, 0.1f }, { 0, 9, 3 }, { 7, 0, 0 } };
	const gfloat          asks[3][3] = { { 0, 0, 0 }, { -0.333f, 0.4f, 0 }, { 0.6f, -0.2f, 25 } };
	guint                 i, j;

	g_object_set (lrg_physical_camera_from_entity (cam), "aspect", 2.0f, NULL);
	lrg_camera_rig_set_target (LRG_CAMERA_RIG (rig), "hero", 0.0f, 0.5f, 0.0f);
	g_assert_cmpstr (lrg_camera_rig_get_target (LRG_CAMERA_RIG (rig)), ==, "hero");
	for (i = 0; i < G_N_ELEMENTS (places); i++)
	{
		for (j = 0; j < G_N_ELEMENTS (asks); j++)
		{
			LrgCameraShot s;
			gfloat        p[3], x, y;

			lrg_entity3d_set_position (hero, places[i]);
			g_object_set (rig, "screen-x", asks[j][0], "screen-y", asks[j][1], "roll", asks[j][2], NULL);
			lrg_world3d_step (world, 0.1f);
			shot_of (cam, 800, 400, &s);
			g_assert_true (lrg_camera_rig_get_target_position (LRG_CAMERA_RIG (rig), p));
			g_assert_cmpfloat_with_epsilon (p[1], places[i][1] + 0.5f, EPS);
			g_assert_true (project (&s.view, p, &x, &y));
			g_assert_cmpfloat_with_epsilon (x, asks[j][0], 0.005f);
			g_assert_cmpfloat_with_epsilon (y, asks[j][1], 0.005f);
			if (asks[j][2] == 0.0f)
			{
				/* level: no sideways up vector */
				gfloat right[3];

				lrg_entity3d_get_right (cam, right);
				g_assert_cmpfloat_with_epsilon (right[1], 0.0f, EPS);
			}
		}
	}

	/* A target that is not there leaves the camera alone */
	{
		gfloat before[4], after[4];

		lrg_entity3d_get_rotation (cam, before);
		lrg_camera_rig_set_target (LRG_CAMERA_RIG (rig), "nobody", 0, 0, 0);
		g_assert_false (lrg_camera_rig_get_target_position (LRG_CAMERA_RIG (rig), after));
		g_assert_null (lrg_camera_rig_find_entity (LRG_CAMERA_RIG (rig), "nobody"));
		g_assert_true (lrg_camera_rig_find_entity (LRG_CAMERA_RIG (rig), "hero") == hero);
		lrg_world3d_step (world, 0.1f);
		/* back to the authored rotation, which was none */
		lrg_entity3d_get_rotation (cam, after);
		g_assert_cmpfloat_with_epsilon (after[3], 1.0f, EPS);
	}
}

static void
test_rig_damping (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *hero = add_entity (world, "hero", 0, 0, -10);
	LrgEntity3D          *cam = add_camera (world, "cam", 0, 0, 0);
	LrgCameraRig         *rig = add_component (cam, lrg_framing_rig_new ());
	const gfloat          aside[3] = { 10, 0, 0 };   /* a quarter turn right */
	gfloat                fwd[3], fwd2[3];
	guint                 i;

	lrg_camera_rig_set_target (rig, "hero", 0, 0, 0);
	lrg_camera_rig_set_damping (rig, 0.5f);
	g_assert_cmpfloat (lrg_camera_rig_get_damping (rig), ==, 0.5f);
	g_assert_cmpfloat_with_epsilon (lrg_camera_rig_get_damping_factor (rig, 0.5f), 1.0f - expf (-1.0f), EPS);
	/* The first step goes straight there */
	lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_forward (cam, fwd);
	g_assert_cmpfloat_with_epsilon (fwd[2], -1.0f, EPS);

	/* 63 % of the turn after one time constant, in one step or in ten */
	lrg_entity3d_set_position (hero, aside);
	lrg_world3d_step (world, 0.5f);
	lrg_entity3d_get_forward (cam, fwd);
	g_assert_cmpfloat_with_epsilon (atan2f (fwd[0], -fwd[2]) * RAD, 90.0f * (1.0f - expf (-1.0f)), 0.05f);
	lrg_camera_rig_reset (rig);
	lrg_entity3d_set_position (hero, (const gfloat[3]) { 0, 0, -10 });
	lrg_world3d_step (world, 0.1f);
	lrg_entity3d_set_position (hero, aside);
	for (i = 0; i < 10; i++)
		lrg_world3d_step (world, 0.05f);
	lrg_entity3d_get_forward (cam, fwd2);
	g_assert_cmpfloat_with_epsilon (fwd2[0], fwd[0], 1e-3f);

	/* Inside the dead zone nothing moves; outside it, the target is
	 * brought to its edge */
	lrg_camera_rig_set_damping (rig, 0.0f);
	g_object_set (rig, "dead-zone-x", 0.3f, "dead-zone-y", 0.3f, NULL);
	g_object_set (lrg_physical_camera_from_entity (cam), "aspect", 1.0f, NULL);
	lrg_camera_rig_reset (rig);
	lrg_entity3d_set_position (hero, (const gfloat[3]) { 0, 0, -10 });
	lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_forward (cam, fwd);
	lrg_entity3d_set_position (hero, (const gfloat[3]) { 0.5f, 0, -10 });
	lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_forward (cam, fwd2);
	g_assert_cmpfloat_with_epsilon (fwd2[0], fwd[0], 1e-5f);
	{
		LrgCameraShot s;
		const gfloat  far_aside[3] = { 2.0f, 0, -10 };
		gfloat        x, y;

		lrg_entity3d_set_position (hero, far_aside);
		lrg_world3d_step (world, 0.1f);
		shot_of (cam, 100, 100, &s);
		project (&s.view, far_aside, &x, &y);
		g_assert_cmpfloat_with_epsilon (x, 0.3f, 0.002f);
	}
}

static void
test_rig_dolly (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	LrgEntity3D             *rails = add_entity (world, "rails", 0, 1, 0);
	LrgEntity3D             *cam = add_camera (world, "cam", 50, 50, 50);
	LrgDollyRig             *rig = add_component (cam, lrg_dolly_rig_new ("rails"));
	g_autoptr(LrgCameraPath) track = lrg_camera_path_new ();
	gfloat                   p[3];
	guint                    i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgEntity3D) point = lrg_entity3d_new ();
		const gfloat           at[3] = { (gfloat) i * 5.0f, 0.0f, 0.0f };

		lrg_entity3d_set_position (point, at);
		lrg_entity3d_add_child (rails, point);
	}
	g_object_set (rig, "progress", 0.25f, "height", 0.5f, "follow", TRUE, NULL);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpuint (lrg_camera_path_get_n_points (lrg_dolly_rig_get_track (rig)), ==, 3);
	lrg_entity3d_get_world_position (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 2.5f, EPS);
	g_assert_cmpfloat_with_epsilon (p[1], 1.5f, EPS);
	/* looking where the track leads */
	lrg_entity3d_get_forward (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 1.0f, EPS);

	/* The track follows its entity; the drive adds distance and stops at
	 * the end */
	lrg_entity3d_set_position (rails, (const gfloat[3]) { 100, 0, 0 });
	g_object_set (rig, "speed", 2.0f, NULL);
	for (i = 0; i < 10; i++)
		lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_world_position (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 104.5f, 0.005f);
	for (i = 0; i < 100; i++)
		lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_world_position (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 110.0f, EPS);

	/* A path from code; a loop goes on for ever */
	lrg_camera_path_set_points (track, (const gfloat[9]) { 0, 0, 0, 4, 0, 0, 0, 0, 4 }, 3);
	lrg_camera_path_set_closed (track, TRUE);
	lrg_dolly_rig_set_track (rig, track);
	g_assert_true (lrg_dolly_rig_get_track (rig) == track);
	g_object_set (rig, "progress", 0.0f, "speed", lrg_camera_path_get_length (track), "height", 0.0f, NULL);
	lrg_camera_rig_reset (LRG_CAMERA_RIG (rig));
	for (i = 0; i < 20; i++)
		lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_world_position (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 0.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon (p[2], 0.0f, 0.02f);
}

static void
test_rig_crane_orbit (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *parent = add_entity (world, "parent", 3, 0, 0);
	LrgEntity3D          *cam = add_camera (world, "crane-cam", 0, 0, 0);
	LrgEntity3D          *cam2 = add_camera (world, "orbit-cam", 0, 0, 0);
	LrgCraneRig          *crane = add_component (cam, lrg_crane_rig_new ());
	LrgOrbitRig          *orbit = add_component (cam2, lrg_orbit_rig_new ());
	gfloat                p[3], f[3];
	guint                 i;

	/* Under a moved, turned parent the pose is still the world's */
	lrg_entity3d_set_rotation_euler (parent, (const gfloat[3]) { 0.3f, 1.0f, 0.2f });
	lrg_entity3d_set_parent (cam, parent, FALSE);
	lrg_camera_rig_set_target (LRG_CAMERA_RIG (crane), NULL, 10, 0, 0);
	g_object_set (crane, "arm-length", 2.0f, "column-height", 1.0f, "arm-yaw", 90.0f, "arm-pitch", 30.0f, NULL);
	lrg_world3d_step (world, 0.1f);
	/* yaw 90 swings from -Z to -X */
	lrg_entity3d_get_world_position (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 10.0f - 2.0f * cosf (30.0f / RAD), EPS);
	g_assert_cmpfloat_with_epsilon (p[1], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon (p[2], 0.0f, EPS);
	lrg_entity3d_get_forward (cam, f);
	g_assert_cmpfloat_with_epsilon (f[0], -1.0f, EPS);
	g_assert_cmpfloat_with_epsilon (f[1], 0.0f, EPS);
	g_object_set (crane, "head-yaw", 90.0f, "head-pitch", -90.0f + 1.0f, NULL);
	lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_forward (cam, f);
	g_assert_cmpfloat (f[1], <, -0.99f);

	/* The orbit looks at its target from any side */
	lrg_camera_rig_set_target (LRG_CAMERA_RIG (orbit), "parent", 0, 1, 0);
	g_object_set (orbit, "distance", 4.0f, "pitch", 20.0f, "yaw-speed", 90.0f, NULL);
	for (i = 0; i < 10; i++)
	{
		gfloat t[3], d[3];

		lrg_world3d_step (world, 0.1f);
		lrg_entity3d_get_world_position (cam2, p);
		lrg_entity3d_get_forward (cam2, f);
		lrg_camera_rig_get_target_position (LRG_CAMERA_RIG (orbit), t);
		d[0] = t[0] - p[0];
		d[1] = t[1] - p[1];
		d[2] = t[2] - p[2];
		g_assert_cmpfloat_with_epsilon ((d[0] * f[0] + d[1] * f[1] + d[2] * f[2]), 4.0f, EPS);
	}
	/* a quarter turn in a second: from +Z to +X */
	g_assert_cmpfloat_with_epsilon (p[0], 3.0f + 4.0f * cosf (20.0f / RAD), 0.01f);
	g_assert_cmpfloat_with_epsilon (p[2], 0.0f, 0.01f);
}

static void
test_rig_lens (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *cam = add_camera (world, "cam", 0, 0, 0);
	LrgPhysicalCamera    *lens = lrg_physical_camera_from_entity (cam);
	LrgFocusRig          *focus;
	LrgDollyZoomRig      *zoom;
	LrgCameraShot         s;
	gfloat                x, y, top, z;

	add_entity (world, "near", 1, 0, -2);
	add_entity (world, "far", -3, 0, -8);
	focus = add_component (cam, lrg_focus_rig_new ());
	lrg_camera_rig_set_target (LRG_CAMERA_RIG (focus), "near", 0, 0, 0);
	g_object_set (focus, "target-b", "far", NULL);
	lrg_world3d_step (world, 0.1f);
	/* depth, not distance */
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focus_distance (lens), 2.0f, EPS);
	g_object_set (focus, "pull", 1.0f, NULL);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focus_distance (lens), 8.0f, EPS);
	g_object_set (focus, "pull", 0.5f, NULL);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focus_distance (lens), 3.2f, EPS);
	g_object_set (focus, "pull", 0.0f, "offset", 0.25f, NULL);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focus_distance (lens), 2.25f, EPS);

	/* Faded out, the authored focus is back (not the last result) */
	lrg_camera_rig_set_weight (LRG_CAMERA_RIG (focus), 0.0f);
	g_assert_cmpfloat (lrg_camera_rig_get_weight (LRG_CAMERA_RIG (focus)), ==, 0.0f);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focus_distance (lens), 10.0f, EPS);

	/* The vertigo shot: the subject keeps its size while backing off */
	zoom = add_component (cam, lrg_dolly_zoom_rig_new ());
	lrg_camera_rig_set_target (LRG_CAMERA_RIG (zoom), NULL, 0, 0, -4);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focal_length (lens), 50.0f, 0.01f);
	shot_of (cam, 100, 100, &s);
	project (&s.view, (const gfloat[3]) { 0, 0.5f, -4 }, &x, &top);
	for (z = 1.0f; z < 6.0f; z += 1.0f)
	{
		lrg_entity3d_set_position (cam, (const gfloat[3]) { 0, 0, z });
		lrg_world3d_step (world, 0.1f);
		g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focal_length (lens), 50.0f * (4.0f + z) / 4.0f, 0.01f);
		shot_of (cam, 100, 100, &s);
		project (&s.view, (const gfloat[3]) { 0, 0.5f, -4 }, &x, &y);
		g_assert_cmpfloat_with_epsilon (y, top, EPS);
	}
	g_object_set (zoom, "reference-focal-length", 30.0f, "reference-distance", 9.0f, NULL);
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focal_length (lens), 30.0f, 0.01f);
}

/* A dolly that hit the end of its track leaves it at once when the drive
 * turns round, also when it did not start at 0. */
static void
test_rig_dolly_end (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	LrgEntity3D             *cam = add_camera (world, "cam", 0, 0, 0);
	LrgDollyRig             *rig = add_component (cam, lrg_dolly_rig_new (NULL));
	g_autoptr(LrgCameraPath) track = lrg_camera_path_new ();
	const gfloat             bad[6] = { 0, 0, 0, NAN, 0, 0 };
	gfloat                   p[3];
	guint                    i;

	lrg_camera_path_set_points (track, (const gfloat[6]) { 0, 0, 0, 10, 0, 0 }, 2);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*isfinite*");
	lrg_camera_path_set_points (track, bad, 2);
	g_test_assert_expected_messages ();
	g_assert_cmpfloat_with_epsilon (lrg_camera_path_get_length (track), 10.0f, EPS);

	lrg_dolly_rig_set_track (rig, track);
	g_object_set (rig, "progress", 0.5f, "speed", 10.0f, NULL);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_world_position (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 10.0f, EPS);
	g_object_set (rig, "speed", -10.0f, NULL);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_world_position (cam, p);
	g_assert_cmpfloat_with_epsilon (p[0], 7.0f, 0.01f);
}

/* A dolly zoom under an off-centre composition: the target keeps its size
 * and its place. */
static void
test_rig_zoom_framed (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *cam = add_camera (world, "cam", 0, 0, 4);
	LrgCameraRig         *zoom = add_component (cam, lrg_dolly_zoom_rig_new ());
	LrgCameraRig         *framing = add_component (cam, lrg_framing_rig_new ());
	const gfloat          target[3] = { 0, 0.3f, 0 };
	gfloat                first = 0.0f, z;

	lrg_camera_rig_set_target (zoom, NULL, target[0], target[1], target[2]);
	lrg_camera_rig_set_target (framing, NULL, target[0], target[1], target[2]);
	g_object_set (framing, "screen-x", -0.6f, "screen-y", 0.4f, NULL);
	g_object_set (lrg_physical_camera_from_entity (cam), "aspect", 2.0f, "focal-length", 24.0f, NULL);
	for (z = 4.0f; z <= 20.0f; z += 4.0f)
	{
		LrgCameraShot s;
		gfloat        x, y, size, depth = 0.0f, f[3];
		guint         i;

		lrg_entity3d_set_position (cam, (const gfloat[3]) { 0, 0, z });
		lrg_world3d_step (world, 0.1f);
		shot_of (cam, 800, 400, &s);
		g_assert_true (project (&s.view, target, &x, &y));
		g_assert_cmpfloat_with_epsilon (x, -0.6f, 0.005f);
		g_assert_cmpfloat_with_epsilon (y, 0.4f, 0.005f);
		lrg_entity3d_get_forward (cam, f);
		for (i = 0; i < 3; i++)
			depth += (target[i] - s.view.position[i]) * f[i];
		size = s.focal_length / depth;
		if (first == 0.0f)
			first = size;
		g_assert_cmpfloat_with_epsilon (size / first, 1.0f, 0.005f);
	}
}

/* Shake sits on top of the pose, however long it runs and whichever
 * channels a sequence writes. */
static void
test_rig_handheld (void)
{
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	LrgEntity3D                 *cam = add_camera (world, "cam", 1, 2, 3);
	LrgEntity3D                 *twin = add_camera (world, "twin", 1, 2, 3);
	LrgEntity3D                 *keyed = add_camera (world, "keyed", 1, 2, 3);
	g_autoptr(LrgSequence)       seq = lrg_sequence_new ();
	g_autoptr(LrgSequenceTrack)  track = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_TRANSFORM, NULL);
	g_autoptr(LrgSequencePlayer) player = NULL;
	gfloat                       moved = 0.0f, turned = 0.0f;
	guint                        i;

	add_component (cam, lrg_handheld_rig_new (7));
	add_component (twin, lrg_handheld_rig_new (7));
	add_component (keyed, lrg_handheld_rig_new (9));
	lrg_sequence_set_length (seq, 100.0f);
	lrg_sequence_track_set_binding (track, "keyed");
	lrg_sequence_curve_set_key (lrg_sequence_track_ensure_channel_curve (track, LRG_SEQUENCE_CHANNEL_LOCATION_X),
	                            0.0f, 5.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_curve_set_key (lrg_sequence_track_ensure_channel_curve (track, LRG_SEQUENCE_CHANNEL_ROTATION_Y),
	                            0.0f, 0.5f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_add_track (seq, track);
	player = lrg_sequence_player_new (seq);
	lrg_sequence_player_set_world (player, world);

	for (i = 0; i < 2000; i++)
	{
		gfloat p[3], q[4], p2[3], q2[4], e[3];

		lrg_sequence_player_scrub (player, (gfloat) i * 0.05f);
		lrg_world3d_step (world, 0.05f);
		lrg_entity3d_get_position (cam, p);
		lrg_entity3d_get_rotation (cam, q);
		lrg_entity3d_get_position (twin, p2);
		lrg_entity3d_get_rotation (twin, q2);
		g_assert_cmpmem (p, sizeof p, p2, sizeof p2);
		g_assert_cmpmem (q, sizeof q, q2, sizeof q2);
		g_assert_cmpfloat (fabsf (p[0] - 1.0f), <=, 0.0201f + 1e-5f);
		g_assert_cmpfloat (fabsf (p[1] - 2.0f), <=, 0.0201f * 1.8f);
		moved = MAX (moved, fabsf (p[1] - 2.0f));
		turned = MAX (turned, 2.0f * acosf (MIN (fabsf (q[3]), 1.0f)) * RAD);

		lrg_entity3d_get_position (keyed, p);
		lrg_math3d_quat_to_euler ((lrg_entity3d_get_rotation (keyed, q), q), e);
		g_assert_cmpfloat (fabsf (p[0] - 5.0f), <, 0.04f);
		g_assert_cmpfloat (fabsf (p[1] - 2.0f), <, 0.04f);
		g_assert_cmpfloat (fabsf (p[2] - 3.0f), <, 0.04f);
		g_assert_cmpfloat (fabsf (e[0]) * RAD, <, 1.2f);
		g_assert_cmpfloat (fabsf (e[1] - 0.5f) * RAD, <, 1.2f);
	}
	/* it does shake */
	g_assert_cmpfloat (moved, >, 0.008f);
	g_assert_cmpfloat (turned, >, 0.3f);
	g_assert_cmpfloat (turned, <, 1.2f);
}

/* Rigs run by stage, not in the order they were added; without a physical
 * camera a rig still zooms the plain one. */
static void
test_rig_stages (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *cam = add_camera (world, "cam", 0, 0, 0);
	LrgEntity3D          *plain = add_entity (world, "plain", 0, 0, 0);
	LrgCameraComponent   *cc = add_component (plain, lrg_camera_component_new ());
	LrgCameraRig         *focus = add_component (cam, lrg_focus_rig_new ());
	LrgCameraRig         *framing = add_component (cam, lrg_framing_rig_new ());
	LrgCameraRig         *crane = add_component (cam, lrg_crane_rig_new ());
	LrgCameraRig         *zoom = add_component (plain, lrg_dolly_zoom_rig_new ());
	GEnumClass           *stages = g_type_class_ref (LRG_TYPE_CAMERA_RIG_STAGE);
	gfloat                yaw = 0.0f, pitch = 0.0f, f[3];

	g_assert_cmpuint (stages->n_values, ==, 4);
	g_type_class_unref (stages);
	lrg_camera_rig_set_target (focus, NULL, 0, 1, 10);
	lrg_camera_rig_set_target (framing, NULL, 0, 1, 10);
	g_object_set (crane, "arm-length", 4.0f, NULL);
	lrg_world3d_step (world, 0.1f);
	/* the crane put it at z = -4, the framing turned it round, and only
	 * then is the depth 14 */
	g_assert_cmpfloat_with_epsilon (lrg_physical_camera_get_focus_distance (lrg_physical_camera_from_entity (cam)),
	                                14.0f, EPS);
	/* disabling the first rig does not stop the others */
	lrg_component_set_enabled (LRG_COMPONENT (focus), FALSE);
	g_object_set (crane, "arm-length", 6.0f, NULL);
	lrg_world3d_step (world, 0.1f);
	lrg_entity3d_get_world_position (cam, f);
	g_assert_cmpfloat_with_epsilon (f[2], -6.0f, EPS);
	/* half a weight, half the way from the authored place */
	lrg_camera_rig_set_weight (crane, 0.5f);
	lrg_camera_rig_update_entity (cam, 0.1f);
	lrg_entity3d_get_world_position (cam, f);
	g_assert_cmpfloat_with_epsilon (f[2], -3.0f, EPS);

	lrg_camera_rig_solve_aim ((const gfloat[3]) { -1, 0, -1 }, 0.0f, 0.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw * RAD, 45.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (pitch, 0.0f, EPS);

	lrg_camera_component_set_fov (cc, 40.0f);
	lrg_camera_rig_set_target (zoom, NULL, 0, 0, -5);
	lrg_camera_rig_reset (zoom);
	lrg_world3d_step (world, 0.1f);
	lrg_entity3d_set_position (plain, (const gfloat[3]) { 0, 0, 5 });
	lrg_world3d_step (world, 0.1f);
	g_assert_cmpfloat_with_epsilon (tanf (lrg_camera_component_get_fov (cc) / RAD / 2.0f),
	                                tanf (20.0f / RAD) / 2.0f, EPS);
}

/* Every rig and the camera can be made from a level file. */
static void
test_registry (void)
{
	g_autoptr(LrgRegistry) registry = lrg_registry_new ();
	const gchar           *names[] = { "physical-camera", "dolly-rig", "crane-rig", "orbit-rig", "framing-rig",
		                               "focus-rig", "dolly-zoom-rig", "handheld-rig" };
	guint                  i;

	lrg_registry_register_builtin (registry);
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(GObject) o = lrg_registry_create (registry, names[i], NULL);

		g_assert_true (LRG_IS_COMPONENT (o));
		g_assert_true (i == 0 || LRG_IS_CAMERA_RIG (o));
	}
}

/* ==========================================================================
 * Reading sequences
 * ========================================================================== */

static void
add_cut (LrgSequenceTrack *track,
         gfloat            start,
         gfloat            duration,
         const gchar      *camera)
{
	g_autoptr(LrgSequenceSection) s = lrg_sequence_section_new (start, camera);

	s->duration = duration;
	lrg_sequence_track_add_section (track, s);
}

static void
test_sequence_blend (void)
{
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	g_autoptr(LrgSequence)       seq = lrg_sequence_new ();
	g_autoptr(LrgSequence)       outer = lrg_sequence_new ();
	g_autoptr(LrgSequenceTrack)  cuts = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_CAMERA_CUT, NULL);
	g_autoptr(LrgSequenceTrack)  sub = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_SUBSEQUENCE, NULL);
	g_autoptr(LrgSequencePlayer) player = NULL;
	g_autoptr(LrgSequencePlayer) nested = NULL;
	const gchar                 *from, *to;
	gfloat                       w;

	add_cut (cuts, 1.0f, 4.0f, "a");    /* 1 .. 5 */
	add_cut (cuts, 4.0f, 0.0f, "b");    /* 4 .. 8, blended 4 .. 5 */
	add_cut (cuts, 8.0f, 2.0f, "c");    /* a cut: b is open-ended */
	add_cut (cuts, 8.5f, 0.5f, "d");    /* inside c: cuts both ways */
	lrg_sequence_set_length (seq, 10.0f);
	lrg_sequence_add_track (seq, cuts);
	player = lrg_sequence_player_new (seq);
	lrg_sequence_player_set_world (player, world);

	g_assert_false (lrg_sequence_player_get_camera_blend (player, &from, &to, &w));
	lrg_sequence_player_set_time (player, 3.9f);
	g_assert_true (lrg_sequence_player_get_camera_blend (player, &from, &to, &w));
	g_assert_null (from);
	g_assert_cmpstr (to, ==, "a");
	g_assert_cmpfloat (w, ==, 1.0f);
	lrg_sequence_player_set_time (player, 4.5f);
	g_assert_true (lrg_sequence_player_get_camera_blend (player, &from, &to, &w));
	g_assert_cmpstr (from, ==, "a");
	g_assert_cmpstr (to, ==, "b");
	g_assert_cmpfloat_with_epsilon (w, 0.5f, EPS);
	lrg_sequence_player_set_time (player, 4.25f);
	lrg_sequence_player_get_camera_blend (player, NULL, NULL, &w);
	g_assert_cmpfloat_with_epsilon (w, 0.15625f, EPS);
	lrg_sequence_player_set_time (player, 5.0f);
	lrg_sequence_player_get_camera_blend (player, &from, &to, NULL);
	g_assert_null (from);
	lrg_sequence_player_set_time (player, 8.1f);
	lrg_sequence_player_get_camera_blend (player, &from, &to, NULL);
	g_assert_null (from);
	g_assert_cmpstr (to, ==, "c");
	lrg_sequence_player_set_time (player, 8.7f);
	lrg_sequence_player_get_camera_blend (player, &from, &to, NULL);
	g_assert_null (from);
	g_assert_cmpstr (to, ==, "d");

	/* Through a sub-sequence that starts at 2 */
	lrg_sequence_set_length (outer, 20.0f);
	lrg_sequence_track_add_subsequence (sub, 2.0f, 0.0f, "inner", 0.0f, 1.0f, FALSE);
	lrg_sequence_add_track (outer, sub);
	nested = lrg_sequence_player_new (outer);
	lrg_sequence_player_add_sequence (nested, "inner", seq);
	lrg_sequence_player_set_time (nested, 6.5f);
	g_assert_true (lrg_sequence_player_get_camera_blend (nested, &from, &to, &w));
	g_assert_cmpstr (from, ==, "a");
	g_assert_cmpfloat_with_epsilon (w, 0.5f, EPS);
}

static void
test_sequence_audio_cues (void)
{
	g_autoptr(LrgSequence)       seq = lrg_sequence_new ();
	g_autoptr(LrgSequence)       inner = lrg_sequence_new ();
	g_autoptr(LrgSequenceTrack)  audio = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_AUDIO, NULL);
	g_autoptr(LrgSequenceTrack)  audio2 = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_AUDIO, NULL);
	g_autoptr(LrgSequenceTrack)  events = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_EVENT, NULL);
	g_autoptr(LrgSequenceTrack)  sub = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_SUBSEQUENCE, NULL);
	g_autoptr(LrgSequencePlayer) player = NULL;
	g_autoptr(GPtrArray)         cues = NULL;
	const LrgSequenceSection    *s;

	lrg_sequence_set_length (seq, 10.0f);
	lrg_sequence_set_length (inner, 4.0f);
	lrg_sequence_track_add_audio (audio, 6.0f, "late.wav", 0.5f, 1.5f);
	lrg_sequence_track_add_audio (audio, 0.0f, "first.wav", 1.0f, 0.0f);
	lrg_sequence_track_add_event (events, 1.0f, "boom", NULL);
	lrg_sequence_track_add_audio (audio2, 1.0f, "inner.wav", 1.0f, 2.0f);
	lrg_sequence_track_add_subsequence (sub, 2.0f, 0.0f, "inner", 0.0f, 2.0f, FALSE);
	lrg_sequence_add_track (inner, audio2);
	lrg_sequence_add_track (seq, audio);
	lrg_sequence_add_track (seq, events);
	lrg_sequence_add_track (seq, sub);
	player = lrg_sequence_player_new (seq);
	lrg_sequence_player_add_sequence (player, "inner", inner);
	cues = lrg_sequence_player_get_audio_cues (player);
	g_assert_cmpuint (cues->len, ==, 3);
	s = g_ptr_array_index (cues, 0);
	g_assert_cmpstr (s->name, ==, "first.wav");
	g_assert_cmpfloat (s->start, ==, 0.0f);
	g_assert_cmpfloat (s->duration, ==, 0.0f);
	s = g_ptr_array_index (cues, 1);
	g_assert_cmpstr (s->name, ==, "inner.wav");
	g_assert_cmpfloat_with_epsilon (s->start, 2.5f, EPS);
	g_assert_cmpfloat_with_epsilon (s->duration, 1.0f, EPS);
	s = g_ptr_array_index (cues, 2);
	g_assert_cmpfloat (s->weight, ==, 0.5f);
	g_assert_cmpfloat_with_epsilon (s->duration, 1.5f, EPS);
}

/* ==========================================================================
 * Filming
 * ========================================================================== */

#define W (64)
#define H (36)

typedef struct
{
	LrgWorld3D           *world;
	LrgEntity3D          *ball;
	LrgEntity3D          *cam_a;
	LrgEntity3D          *cam_b;
	LrgSequence          *seq;
	LrgSequenceTrack     *move;
	LrgSequenceTrack     *cuts;
	TestBalls            *balls;
	LrgCinematicRenderer *film;
	GPtrArray            *frames;    /* GBytes, from frame-rendered */
	GArray               *numbers;   /* guint */
	guint                 progress;
} Film;

static void
on_frame (LrgCinematicRenderer *film,
          guint                 frame,
          GrlImage             *image,
          Film                 *f)
{
	gsize         n = 0;
	const guint8 *p = grl_image_get_pixels (image, &n);

	(void) film;
	g_ptr_array_add (f->frames, g_bytes_new (p, n));
	g_array_append_val (f->numbers, frame);
}

static void
on_progress (LrgCinematicRenderer *film,
             guint                 done,
             guint                 total,
             Film                 *f)
{
	(void) film;
	g_assert_cmpuint (done, ==, f->progress + 1);
	g_assert_cmpuint (done, <=, total);
	f->progress = done;
}

/* A ball crossing the picture in a second, seen by camera a, which an
 * operator holds; b looks from the other side. */
static void
film_setup (Film *f)
{
	LrgSequenceCurve *x;
	LrgCameraRig     *framing;

	memset (f, 0, sizeof *f);
	f->world = lrg_world3d_new ();
	f->ball = add_entity (f->world, "ball", 0, 0, 0);
	lrg_entity3d_add_tag (f->ball, "ball");
	f->cam_a = add_camera (f->world, "a", 0, 0, 8);
	f->cam_b = add_camera (f->world, "b", 0, 0, -8);
	lrg_entity3d_set_rotation_euler (f->cam_b, (const gfloat[3]) { 0, (gfloat) G_PI, 0 });
	g_object_set (lrg_physical_camera_from_entity (f->cam_a), "f-number", 22.0f, "focus-distance", 8.0f,
	              "shutter-angle", 180.0f, NULL);
	add_component (f->cam_a, lrg_handheld_rig_new (3));
	framing = add_component (f->cam_a, lrg_framing_rig_new ());
	lrg_camera_rig_set_target (framing, "ball", 0, 0, 0);
	lrg_camera_rig_set_damping (framing, 2.0f);

	f->seq = lrg_sequence_new ();
	lrg_sequence_set_length (f->seq, 1.0f);
	lrg_sequence_set_fps (f->seq, 8.0f);
	f->move = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_TRANSFORM, "move");
	lrg_sequence_track_set_binding (f->move, "ball");
	x = lrg_sequence_track_ensure_channel_curve (f->move, LRG_SEQUENCE_CHANNEL_LOCATION_X);
	lrg_sequence_curve_set_key (x, 0.0f, -2.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_curve_set_key (x, 1.0f, 2.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_add_track (f->seq, f->move);
	f->cuts = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_CAMERA_CUT, "cuts");
	add_cut (f->cuts, 0.0f, 0.0f, "a");
	lrg_sequence_add_track (f->seq, f->cuts);

	f->balls = g_object_new (TEST_TYPE_BALLS, NULL);
	f->film = lrg_cinematic_renderer_new (f->world, f->seq, LRG_FRAME_RENDERER (f->balls));
	lrg_cinematic_renderer_set_size (f->film, W, H);
	f->frames = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	f->numbers = g_array_new (FALSE, FALSE, sizeof (guint));
	g_signal_connect (f->film, "frame-rendered", G_CALLBACK (on_frame), f);
	g_signal_connect (f->film, "progress", G_CALLBACK (on_progress), f);
}

static void
film_teardown (Film *f)
{
	g_clear_object (&f->film);
	g_clear_object (&f->balls);
	g_clear_object (&f->move);
	g_clear_object (&f->cuts);
	g_clear_object (&f->seq);
	g_clear_object (&f->world);
	g_clear_pointer (&f->frames, g_ptr_array_unref);
	g_clear_pointer (&f->numbers, g_array_unref);
}

static void
film_forget (Film *f)
{
	g_ptr_array_set_size (f->frames, 0);
	g_array_set_size (f->numbers, 0);
	f->progress = 0;
}

/* Films without an exporter, frame by frame. */
static void
film_run (Film *f)
{
	g_autoptr(GError) error = NULL;

	film_forget (f);
	g_assert_true (lrg_cinematic_renderer_begin (f->film, NULL, &error));
	g_assert_no_error (error);
	while (lrg_cinematic_renderer_step (f->film, &error))
		;
	g_assert_no_error (error);
	g_assert_true (lrg_cinematic_renderer_finish (f->film, &error));
	g_assert_no_error (error);
}

/* The mean of the green channel over a row range, in linear light. */
static gfloat
brightness (GBytes *frame)
{
	const guint8 *p = g_bytes_get_data (frame, NULL);
	gdouble       sum = 0.0;
	guint         i;

	for (i = 0; i < W * H; i++)
	{
		gdouble v = (gdouble) p[i * 4 + 1] / 255.0;

		sum += (v <= 0.04045) ? v / 12.92 : pow ((v + 0.055) / 1.055, 2.4);
	}
	return (gfloat) (sum / (W * H));
}

/* How many columns of the middle row are not black, and the brightest. */
static guint
lit_columns (GBytes *frame,
             guint8 *peak)
{
	const guint8 *p = (const guint8 *) g_bytes_get_data (frame, NULL) + H / 2 * W * 4;
	guint         i, n = 0;

	*peak = 0;
	for (i = 0; i < W; i++)
	{
		if (p[i * 4] > 0)
			n++;
		*peak = MAX (*peak, p[i * 4]);
	}
	return n;
}

static void
test_film_clock (void)
{
	Film   f;
	guint  first, i;

	film_setup (&f);
	g_assert_cmpfloat (lrg_cinematic_renderer_get_fps (f.film), ==, 8.0);
	g_assert_cmpuint (lrg_cinematic_renderer_get_frames (f.film, &first), ==, 8);
	g_assert_cmpuint (first, ==, 0);
	lrg_cinematic_renderer_set_fps (f.film, 24.0);
	g_assert_cmpuint (lrg_cinematic_renderer_get_frames (f.film, NULL), ==, 24);
	lrg_cinematic_renderer_set_range (f.film, 0.25, 0.5);
	g_assert_cmpuint (lrg_cinematic_renderer_get_frames (f.film, &first), ==, 6);
	g_assert_cmpuint (first, ==, 6);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 99.0);
	g_assert_cmpuint (lrg_cinematic_renderer_get_frames (f.film, NULL), ==, 24);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.0);
	lrg_cinematic_renderer_set_fps (f.film, 0.0);

	/* Half the frame open, four moments, two pictures each */
	lrg_cinematic_renderer_set_samples (f.film, 4, 2);
	film_run (&f);
	g_assert_cmpuint (f.frames->len, ==, 8);
	g_assert_cmpuint (f.progress, ==, 8);
	g_assert_cmpuint (f.balls->begun, ==, 1);
	g_assert_cmpuint (f.balls->ended, ==, 1);
	g_assert_cmpuint (f.balls->times->len, ==, 8 * 4 * 2);
	for (i = 0; i < f.balls->times->len; i++)
	{
		gdouble want = (gdouble) (i / 8) / 8.0 + (gdouble) (i / 2 % 4) / 4.0 / 16.0;

		g_assert_cmpfloat_with_epsilon (g_array_index (f.balls->times, gdouble, i), want, 1e-9);
	}
	/* The world has its cameras back as they were */
	{
		gfloat aspect = -1.0f;

		g_object_get (lrg_physical_camera_from_entity (f.cam_a), "aspect", &aspect, NULL);
		g_assert_cmpfloat (aspect, ==, 0.0f);
		g_assert_null (lrg_sequence_player_get_camera_binding (lrg_cinematic_renderer_get_player (f.film)));
	}
	/* Without motion blur one moment is enough */
	lrg_physical_camera_set_shutter_angle (lrg_physical_camera_from_entity (f.cam_a), 0.0f);
	g_array_set_size (f.balls->times, 0);
	film_run (&f);
	g_assert_cmpuint (f.balls->times->len, ==, 8 * 2);
	film_teardown (&f);
}

/* The same film twice, in parts, one frame of it, or resumed: the same
 * pictures, rigs with damping and shake included. */
static void
test_film_deterministic (void)
{
	Film                f, g;
	g_autoptr(GrlImage) still = NULL;
	g_autoptr(GError)   error = NULL;
	g_autoptr(GBytes)   still_bytes = NULL;
	gsize               n;
	const guint8       *p;
	guint               i;

	film_setup (&f);
	film_setup (&g);
	lrg_cinematic_renderer_set_samples (f.film, 4, 2);
	lrg_cinematic_renderer_set_samples (g.film, 4, 2);
	film_run (&f);
	film_run (&g);
	for (i = 0; i < 8; i++)
		g_assert_true (g_bytes_equal (g_ptr_array_index (f.frames, i), g_ptr_array_index (g.frames, i)));
	g_assert_false (g_bytes_equal (g_ptr_array_index (f.frames, 2), g_ptr_array_index (f.frames, 3)));

	/* again with the same objects */
	film_run (&g);
	for (i = 0; i < 8; i++)
		g_assert_true (g_bytes_equal (g_ptr_array_index (f.frames, i), g_ptr_array_index (g.frames, i)));

	/* only the last three */
	lrg_cinematic_renderer_set_range (g.film, 5.0 / 8.0, 0.0);
	film_run (&g);
	g_assert_cmpuint (g.frames->len, ==, 3);
	for (i = 0; i < 3; i++)
	{
		g_assert_cmpuint (g_array_index (g.numbers, guint, i), ==, 5 + i);
		g_assert_true (g_bytes_equal (g_ptr_array_index (f.frames, 5 + i), g_ptr_array_index (g.frames, i)));
	}

	still = lrg_cinematic_renderer_render_still (g.film, 6, &error);
	g_assert_no_error (error);
	p = grl_image_get_pixels (still, &n);
	still_bytes = g_bytes_new (p, n);
	g_assert_true (g_bytes_equal (still_bytes, g_ptr_array_index (f.frames, 6)));
	film_teardown (&f);
	film_teardown (&g);
}

/* Falling bodies too: a frame alone is the frame of the whole film. */
static void
test_film_physics (void)
{
	Film                f, g;
	g_autoptr(GrlImage) alone = NULL;
	g_autoptr(GError)   error = NULL;
	g_autoptr(GBytes)   bytes = NULL;
	const guint8       *p;
	gfloat              at[3];
	gsize               n;
	Film               *films[2];
	LrgEntity3D        *stone = NULL;
	guint               i;

	films[0] = &f;
	films[1] = &g;
	for (i = 0; i < 2; i++)
	{
		film_setup (films[i]);
		lrg_world3d_ensure_physics (films[i]->world);
		stone = add_entity (films[i]->world, "stone", 1.0f, 1.0f, 0.0f);
		lrg_entity3d_add_tag (stone, "ball");
		add_component (stone, lrg_collider_component3d_new_sphere (0.5f));
		add_component (stone, lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC));
		lrg_cinematic_renderer_set_samples (films[i]->film, 3, 1);
	}
	film_run (&f);
	alone = lrg_cinematic_renderer_render_still (g.film, 5, &error);
	g_assert_no_error (error);
	/* it fell: g t^2 / 2 of 0.65 s is 2 units */
	lrg_entity3d_get_world_position (stone, at);
	g_assert_cmpfloat (at[1], <, -0.5f);
	p = grl_image_get_pixels (alone, &n);
	bytes = g_bytes_new (p, n);
	g_assert_true (g_bytes_equal (bytes, g_ptr_array_index (f.frames, 5)));
	film_teardown (&f);
	film_teardown (&g);
}

/* Motion blur spreads the ball without adding or losing light. */
static void
test_film_motion_blur (void)
{
	Film    f;
	gfloat  sharp, blurred;
	guint   a, b;
	guint8  peak_a, peak_b;

	film_setup (&f);
	/* a tripod */
	g_object_set (lrg_entity3d_get_component (f.cam_a, LRG_TYPE_HANDHELD_RIG), "enabled", FALSE, NULL);
	g_object_set (lrg_entity3d_get_component (f.cam_a, LRG_TYPE_FRAMING_RIG), "enabled", FALSE, NULL);
	lrg_cinematic_renderer_set_samples (f.film, 1, 16);
	film_run (&f);
	sharp = brightness (g_ptr_array_index (f.frames, 3));
	a = lit_columns (g_ptr_array_index (f.frames, 3), &peak_a);
	lrg_physical_camera_set_shutter_angle (lrg_physical_camera_from_entity (f.cam_a), 360.0f);
	lrg_cinematic_renderer_set_samples (f.film, 16, 1);
	film_run (&f);
	blurred = brightness (g_ptr_array_index (f.frames, 3));
	b = lit_columns (g_ptr_array_index (f.frames, 3), &peak_b);
	g_assert_cmpfloat (sharp, >, 0.005f);
	g_assert_cmpfloat_with_epsilon (blurred / sharp, 1.0f, 0.03f);
	g_assert_cmpuint (peak_a, ==, 255);
	/* 4 units a second for 1/8 s: half a unit, of about 9.7 across */
	g_assert_cmpuint (b, >=, a + 2);
	g_assert_cmpuint (b, <=, a + 5);
	film_teardown (&f);
}

/* Exposure and defocus reach the picture. */
static void
test_film_exposure_dof (void)
{
	Film    f;
	gfloat  base, open;
	guint8  peak;
	guint   sharp, soft;

	film_setup (&f);
	lrg_cinematic_renderer_set_range (f.film, 0.5, 0.6);
	g_object_set (lrg_physical_camera_from_entity (f.cam_a), "exposure-compensation", -1.0f, "shutter-angle", 0.0f,
	              NULL);
	lrg_cinematic_renderer_set_samples (f.film, 1, 64);
	film_run (&f);
	base = brightness (g_ptr_array_index (f.frames, 0));
	sharp = lit_columns (g_ptr_array_index (f.frames, 0), &peak);
	/* half of white is 188 in sRGB */
	g_assert_cmpuint (peak, ==, 188);

	/* a fast lens focused far too near: bigger, dimmer, as much light */
	g_object_set (lrg_physical_camera_from_entity (f.cam_a), "f-number", 0.5f, "focal-length", 50.0f,
	              "focus-distance", 0.8f, NULL);
	film_run (&f);
	open = brightness (g_ptr_array_index (f.frames, 0));
	soft = lit_columns (g_ptr_array_index (f.frames, 0), &peak);
	g_assert_cmpuint (soft, >, sharp + 4);
	g_assert_cmpfloat_with_epsilon (open / base, 1.0f, 0.06f);
	film_teardown (&f);
}

/* A cut while the shutter is open waits for the next frame; overlapping
 * sections blend. */
static void
test_film_cuts (void)
{
	Film          f;
	LrgCameraShot shot;
	guint         i;

	film_setup (&f);
	lrg_component_set_enabled (lrg_entity3d_get_component (f.cam_a, LRG_TYPE_HANDHELD_RIG), FALSE);
	lrg_component_set_enabled (lrg_entity3d_get_component (f.cam_a, LRG_TYPE_FRAMING_RIG), FALSE);
	lrg_physical_camera_set_shutter_angle (lrg_physical_camera_from_entity (f.cam_b), 360.0f);
	lrg_physical_camera_set_shutter_angle (lrg_physical_camera_from_entity (f.cam_a), 360.0f);
	while (lrg_sequence_track_remove_section (f.cuts, 0))
		;
	add_cut (f.cuts, 0.0f, 0.0f, "a");
	add_cut (f.cuts, 0.43f, 0.0f, "b");      /* inside frame 3 (0.375 .. 0.5) */
	lrg_cinematic_renderer_set_samples (f.film, 8, 1);
	film_run (&f);
	/* The ball is at x -0.5 .. 0 in frame 3 and 0 .. 0.5 in frame 4: left
	 * of the middle from the front, then left from behind.  Frame 3 seen
	 * partly from behind would show it far on the right too */
	for (i = 3; i <= 4; i++)
	{
		const guint8 *p = (const guint8 *) g_bytes_get_data (g_ptr_array_index (f.frames, i), NULL) + H / 2 * W * 4;
		guint         left = 0, right = 0, x;

		for (x = 0; x < W; x++)
		{
			if (p[x * 4] > 0 && x < W / 2 - 8)
				left++;
			if (p[x * 4] > 0 && x >= W / 2 + 8)
				right++;
		}
		g_assert_cmpuint (right, ==, 0);
		g_assert_cmpuint (left, >, 0);
	}

	/* Blends */
	while (lrg_sequence_track_remove_section (f.cuts, 0))
		;
	add_cut (f.cuts, 0.0f, 0.75f, "a");
	add_cut (f.cuts, 0.25f, 0.0f, "b");
	{
		LrgSequencePlayer *player = lrg_cinematic_renderer_get_player (f.film);

		g_assert_true (lrg_cinematic_renderer_get_frame_renderer (f.film) == LRG_FRAME_RENDERER (f.balls));
		lrg_sequence_player_set_time (player, 0.5f);
		g_assert_true (lrg_cinematic_renderer_get_shot (f.film, &shot));
		g_assert_cmpfloat_with_epsilon (shot.view.position[2], 0.0f, 0.05f);
		g_object_set (f.film, "camera-blends", FALSE, NULL);
		g_assert_true (lrg_cinematic_renderer_get_shot (f.film, &shot));
		g_assert_cmpfloat_with_epsilon (shot.view.position[2], -8.0f, EPS);
		lrg_sequence_player_stop (player);
	}

	/* No cut: the camera that was set, else the world's, else an error */
	while (lrg_sequence_track_remove_section (f.cuts, 0))
		;
	lrg_cinematic_renderer_set_camera (f.film, f.cam_b);
	g_assert_true (lrg_cinematic_renderer_get_shot (f.film, &shot));
	g_assert_cmpfloat_with_epsilon (shot.view.position[2], -8.0f, EPS);
	lrg_cinematic_renderer_set_camera (f.film, NULL);
	lrg_world3d_set_active_camera (f.world, LRG_CAMERA (lrg_camera_component_get_camera (
	                               (LrgCameraComponent *) lrg_entity3d_get_component (f.cam_a, LRG_TYPE_CAMERA_COMPONENT))));
	g_assert_true (lrg_cinematic_renderer_get_shot (f.film, &shot));
	g_assert_cmpfloat (shot.view.position[2], >, 7.0f);
	lrg_world3d_set_active_camera (f.world, NULL);
	g_object_set (lrg_entity3d_get_component (f.cam_a, LRG_TYPE_CAMERA_COMPONENT), "active", FALSE, NULL);
	g_object_set (lrg_entity3d_get_component (f.cam_b, LRG_TYPE_CAMERA_COMPONENT), "active", FALSE, NULL);
	g_assert_false (lrg_cinematic_renderer_get_shot (f.film, &shot));
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_cinematic_renderer_render_still (f.film, 0, &error));
		g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_NO_CAMERA);
	}
	film_teardown (&f);
}

/* What a film leaves behind and what it does not depend on: the game's
 * active camera, a camera's own aspect, a paused world, a frame rate so low
 * that the world's step limit would lose time, silly ranges. */
static void
test_film_world (void)
{
	Film          f;
	LrgCamera    *mine;
	LrgCameraShot shot;
	LrgEntity3D  *stone;
	gfloat        x, y, at[3], aspect = 0.0f;
	const gfloat  centre[3] = { 0, 0, 0 };
	LrgCameraRig *framing;
	guint         first;

	film_setup (&f);
	mine = LRG_CAMERA (lrg_camera_component_get_camera ((LrgCameraComponent *)
	                   lrg_entity3d_get_component (f.cam_b, LRG_TYPE_CAMERA_COMPONENT)));
	lrg_world3d_set_active_camera (f.world, mine);
	film_run (&f);
	g_assert_true (lrg_world3d_get_active_camera (f.world) == mine);
	lrg_world3d_set_active_camera (f.world, NULL);

	/* A square game camera films wide: the target is where it was asked */
	framing = (LrgCameraRig *) lrg_entity3d_get_component (f.cam_a, LRG_TYPE_FRAMING_RIG);
	lrg_component_set_enabled (lrg_entity3d_get_component (f.cam_a, LRG_TYPE_HANDHELD_RIG), FALSE);
	lrg_camera_rig_set_target (framing, NULL, 0, 0, 0);
	lrg_camera_rig_set_damping (framing, 0.0f);
	g_object_set (framing, "screen-x", 0.5f, NULL);
	g_object_set (lrg_physical_camera_from_entity (f.cam_a), "aspect", 1.0f, NULL);
	{
		g_autoptr(GError) error = NULL;

		film_forget (&f);
		g_assert_true (lrg_cinematic_renderer_begin (f.film, NULL, &error));
		g_assert_true (lrg_cinematic_renderer_step (f.film, &error));
		g_assert_true (lrg_cinematic_renderer_get_shot (f.film, &shot));
		project (&shot.view, centre, &x, &y);
		g_assert_cmpfloat_with_epsilon (x, 0.5f, 0.005f);
		g_assert_true (lrg_cinematic_renderer_finish (f.film, &error));
	}
	g_object_get (lrg_physical_camera_from_entity (f.cam_a), "aspect", &aspect, NULL);
	g_assert_cmpfloat (aspect, ==, 1.0f);

	/* Paused, the world stands still but the cameras still follow */
	lrg_world3d_set_paused (f.world, TRUE);
	lrg_camera_rig_set_target (framing, "ball", 0, 0, 0);
	g_object_set (framing, "screen-x", 0.0f, NULL);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.0);
	{
		g_autoptr(GError) error = NULL;
		gfloat            ball[3];

		film_forget (&f);
		g_assert_true (lrg_cinematic_renderer_begin (f.film, NULL, &error));
		while (lrg_cinematic_renderer_step (f.film, &error))
			;
		g_assert_no_error (error);
		g_assert_true (lrg_cinematic_renderer_get_shot (f.film, &shot));
		lrg_entity3d_get_world_position (f.ball, ball);
		project (&shot.view, ball, &x, &y);
		g_assert_cmpfloat_with_epsilon (x, 0.0f, 0.005f);
		g_assert_true (lrg_cinematic_renderer_finish (f.film, &error));
	}
	lrg_world3d_set_paused (f.world, FALSE);
	film_teardown (&f);

	/* Two frames a second: half a second is more than the world steps at
	 * once, and still half a second */
	film_setup (&f);
	lrg_world3d_ensure_physics (f.world);
	stone = add_entity (f.world, "stone", 5.0f, 0.0f, 0.0f);
	add_component (stone, lrg_collider_component3d_new_sphere (0.5f));
	add_component (stone, lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC));
	lrg_cinematic_renderer_set_fps (f.film, 2.0);
	film_run (&f);
	lrg_entity3d_get_world_position (stone, at);
	g_assert_cmpfloat_with_epsilon (at[1], -0.5f * 9.81f * 0.25f, 0.12f);

	/* No range or length overflows the frame count */
	lrg_cinematic_renderer_set_range (f.film, 1e300, 0.0);
	g_assert_cmpuint (lrg_cinematic_renderer_get_frames (f.film, &first), ==, 0);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.0);
	lrg_sequence_set_length (f.seq, 1e30f);
	lrg_cinematic_renderer_set_fps (f.film, 1000.0);
	g_assert_cmpuint (lrg_cinematic_renderer_get_frames (f.film, NULL), <=, G_MAXINT);
	g_assert_cmpuint (lrg_cinematic_renderer_get_frames (f.film, NULL), >, 0);
	film_teardown (&f);
}

typedef struct
{
	guint at;      /* finish when this many frames are done */
	guint calls;
} Ender;

static void
end_in_progress (LrgCinematicRenderer *film,
                 guint                 done,
                 guint                 total,
                 Ender                *ender)
{
	(void) total;
	ender->calls++;
	if (done == ender->at)
		g_assert_true (lrg_cinematic_renderer_finish (film, NULL));
}

static void
end_in_frame (LrgCinematicRenderer *film,
              guint                 frame,
              GrlImage             *image,
              Ender                *ender)
{
	(void) image;
	ender->calls++;
	if (frame + 1 == ender->at)
		g_assert_true (lrg_cinematic_renderer_finish (film, NULL));
}

/* A handler may end the film: it stops there, and says so. */
static void
test_film_ended_by_handler (void)
{
	Film              f;
	Ender             ender = { 3, 0 };
	gulong            id;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);

	film_setup (&f);
	id = g_signal_connect (f.film, "progress", G_CALLBACK (end_in_progress), &ender);
	g_assert_false (lrg_cinematic_renderer_render_images (f.film, dir, "e%d", LRG_REEL_IMAGE_FORMAT_PNG, FALSE,
	                                                      NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_assert_cmpuint (ender.calls, ==, 3);
	g_clear_error (&error);
	g_signal_handler_disconnect (f.film, id);

	ender.calls = 0;
	film_forget (&f);
	id = g_signal_connect (f.film, "frame-rendered", G_CALLBACK (end_in_frame), &ender);
	g_assert_true (lrg_cinematic_renderer_begin (f.film, NULL, &error));
	while (lrg_cinematic_renderer_step (f.film, &error))
		;
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_assert_cmpuint (ender.calls, ==, 3);
	g_clear_error (&error);
	g_signal_handler_disconnect (f.film, id);

	/* Ending it with the last frame is no failure */
	ender.at = 8;
	ender.calls = 0;
	film_forget (&f);
	id = g_signal_connect (f.film, "progress", G_CALLBACK (end_in_progress), &ender);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir, "e%d", LRG_REEL_IMAGE_FORMAT_PNG, FALSE,
	                                                     NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (ender.calls, ==, 8);
	g_signal_handler_disconnect (f.film, id);

	film_forget (&f);
	/* Stills: the last frame, and none after it */
	{
		g_autoptr(GrlImage) last = lrg_cinematic_renderer_render_still (f.film, 7, &error);

		g_assert_no_error (error);
		g_assert_nonnull (last);
	}
	g_assert_null (lrg_cinematic_renderer_render_still (f.film, 8, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RANGE);
	g_clear_error (&error);
	g_assert_null (lrg_cinematic_renderer_render_still (f.film, G_MAXUINT, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RANGE);
	film_teardown (&f);
	remove_dir (dir);
}

static void
test_film_finish (void)
{
	Film                    f;
	g_autoptr(LrgPhotoLook) look = lrg_photo_look_new_for_preset (LRG_PHOTO_PRESET_NOIR);
	GrlRectangle            open;
	const guint8           *p;
	gint                    w, h;
	guint                   grey = 0, i;

	film_setup (&f);
	lrg_cinematic_renderer_get_size (f.film, &w, &h);
	g_assert_cmpint (w, ==, W);
	g_assert_cmpint (h, ==, H);
	lrg_cinematic_renderer_get_picture_rect (f.film, &open);
	g_assert_cmpfloat (open.height, ==, H);

	/* 64 / 2.39 = 26.8: five lines of black, four at the bottom */
	g_object_set (f.balls, "radius", 100.0f, NULL);       /* all white */
	g_object_set (f.film, "letterbox", 2.39f, NULL);
	lrg_cinematic_renderer_get_picture_rect (f.film, &open);
	g_assert_cmpfloat (open.width, ==, W);
	g_assert_cmpfloat (open.height, ==, 27.0f);
	g_assert_cmpfloat (open.y, ==, 4.0f);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.1);
	film_run (&f);
	p = g_bytes_get_data (g_ptr_array_index (f.frames, 0), NULL);
	for (i = 0; i < H; i++)
		g_assert_cmpuint (p[(i * W + 5) * 4], ==, (i >= 4 && i < 31) ? 255 : 0);
	/* pillars for a narrower picture */
	g_object_set (f.film, "letterbox", 1.0f, NULL);
	lrg_cinematic_renderer_get_picture_rect (f.film, &open);
	g_assert_cmpfloat (open.width, ==, H);
	g_assert_cmpfloat (open.x, ==, (W - H) / 2);

	/* Guides show on black */
	g_object_set (f.balls, "radius", 0.0f, NULL);
	g_object_set (f.film, "letterbox", 0.0f, "safe-areas", TRUE, NULL);
	film_run (&f);
	p = g_bytes_get_data (g_ptr_array_index (f.frames, 0), NULL);
	g_assert_cmpuint (p[(H / 2 * W + W / 2) * 4], ==, 170);
	g_assert_cmpuint (p[(H / 2 * W + 2) * 4], >, 0);
	g_assert_cmpuint (p[(H / 2 * W) * 4], ==, 0);

	/* The look: grain that changes from frame to frame */
	g_object_set (f.balls, "radius", 100.0f, NULL);
	g_object_set (f.film, "safe-areas", FALSE, NULL);
	g_object_set (lrg_physical_camera_from_entity (f.cam_a), "exposure-compensation", -2.0f, NULL);
	lrg_photo_look_set_grain (look, 0.5f);
	lrg_cinematic_renderer_set_look (f.film, look);
	g_assert_true (lrg_cinematic_renderer_get_look (f.film) == look);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.25);
	film_run (&f);
	g_assert_cmpuint (f.frames->len, ==, 2);
	g_assert_false (g_bytes_equal (g_ptr_array_index (f.frames, 0), g_ptr_array_index (f.frames, 1)));
	p = g_bytes_get_data (g_ptr_array_index (f.frames, 0), NULL);
	for (i = 0; i < W * H; i++)
		grey += (p[i * 4] == p[i * 4 + 1] && p[i * 4 + 1] == p[i * 4 + 2]);
	g_assert_cmpuint (grey, >, W * H * 9 / 10);
	film_teardown (&f);
}

/* ==========================================================================
 * Image sequences, GIFs, video
 * ========================================================================== */

static void
cancel_at_three (LrgCinematicRenderer *film,
                 guint                 done,
                 guint                 total,
                 GCancellable         *cancellable)
{
	(void) film;
	(void) total;
	if (done == 3)
		g_cancellable_cancel (cancellable);
}

static GBytes *
file_bytes (const gchar *dir,
            const gchar *name)
{
	g_autofree gchar  *path = g_build_filename (dir, name, NULL);
	g_autoptr(GError)  error = NULL;
	gchar             *data;
	gsize              n;

	g_file_get_contents (path, &data, &n, &error);
	g_assert_no_error (error);
	return g_bytes_new_take (data, n);
}

static void
test_images_resume (void)
{
	Film                    f, whole;
	g_autoptr(GError)       error = NULL;
	g_autoptr(GCancellable) cancellable = g_cancellable_new ();
	g_autofree gchar       *dir = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
	g_autofree gchar       *dir2 = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
	g_autofree gchar       *cut_short = g_build_filename (dir, "shot_0002.png", NULL);
	g_autofree gchar       *stamp = g_build_filename (dir, LRG_CINEMATIC_STAMP_NAME, NULL);
	gulong                  id;
	guint                   i;

	film_setup (&whole);
	lrg_cinematic_renderer_set_samples (whole.film, 2, 2);
	g_assert_true (lrg_cinematic_renderer_render_images (whole.film, dir2, "shot_%04d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     FALSE, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (whole.progress, ==, 8);

	/* Interrupted after three frames, the third cut short */
	film_setup (&f);
	lrg_cinematic_renderer_set_samples (f.film, 2, 2);
	id = g_signal_connect (f.film, "progress", G_CALLBACK (cancel_at_three), cancellable);
	g_assert_false (lrg_cinematic_renderer_render_images (f.film, dir, "shot_%04d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                      FALSE, cancellable, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_clear_error (&error);
	g_assert_cmpuint (f.frames->len, ==, 3);
	g_signal_handler_disconnect (f.film, id);
	{
		g_autoptr(GBytes) b = file_bytes (dir, "shot_0002.png");

		g_assert_true (g_file_set_contents (cut_short, g_bytes_get_data (b, NULL), (gssize) g_bytes_get_size (b) / 2,
		                                    NULL));
	}

	/* A fresh process: a new world */
	film_teardown (&f);
	film_setup (&f);
	lrg_cinematic_renderer_set_samples (f.film, 2, 2);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir, "shot_%04d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     TRUE, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (f.progress, ==, 8);
	g_assert_cmpuint (f.frames->len, ==, 6);
	g_assert_cmpuint (g_array_index (f.numbers, guint, 0), ==, 2);
	for (i = 0; i < 8; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("shot_%04u.png", i);
		g_autoptr(GBytes) a = file_bytes (dir, name);
		g_autoptr(GBytes) b = file_bytes (dir2, name);

		g_assert_true (g_bytes_equal (a, b));
	}

	/* Other settings do not mix in */
	lrg_cinematic_renderer_set_samples (f.film, 4, 2);
	film_forget (&f);
	g_assert_false (lrg_cinematic_renderer_render_images (f.film, dir, "shot_%04d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                      TRUE, NULL, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME);
	g_clear_error (&error);
	lrg_cinematic_renderer_set_samples (f.film, 2, 2);
	g_object_set (f.balls, "radius", 0.7f, NULL);
	g_assert_false (lrg_cinematic_renderer_render_images (f.film, dir, "shot_%04d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                      TRUE, NULL, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME);
	g_clear_error (&error);
	g_object_set (f.balls, "radius", 0.5f, NULL);
	g_unlink (stamp);
	g_assert_false (lrg_cinematic_renderer_render_images (f.film, dir, "shot_%04d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                      TRUE, NULL, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME);
	g_clear_error (&error);

	film_teardown (&f);
	film_teardown (&whole);
	remove_dir (dir);
	remove_dir (dir2);
}

/* A world that runs faster than the clock still gets all its steps. */
static void
test_time_scale (void)
{
	const gfloat scales[] = { 0.0f, 1.0f, 4.0f, 100.0f };
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (scales); i++)
	{
		Film f;

		film_setup (&f);
		lrg_world3d_set_time_scale (f.world, scales[i]);
		film_run (&f);
		g_assert_cmpfloat_with_epsilon (lrg_world3d_get_time (f.world), 0.875 * (gdouble) scales[i], 1e-2);
		g_assert_cmpfloat_with_epsilon (lrg_world3d_get_fixed_time (f.world), lrg_world3d_get_time (f.world),
		                                (gdouble) lrg_world3d_get_fixed_step (f.world) + 1e-2);
		film_teardown (&f);
	}
}

/* A lookup table of one colour. */
static LrgPhotoLook *
tinted_look (const gchar *rgb)
{
	LrgPhotoLook            *look = lrg_photo_look_new ();
	g_autoptr(GString)       cube = g_string_new ("LUT_3D_SIZE 2\n");
	g_autoptr(LrgColorLut)   lut = NULL;
	guint                    i;

	for (i = 0; i < 8; i++)
		g_string_append_printf (cube, "%s\n", rgb);
	lut = lrg_color_lut_new_from_cube (cube->str, -1, NULL);
	g_assert_nonnull (lut);
	lrg_photo_look_set_lut (look, lut);
	return look;
}

/* A sequence that is played by the one filmed, and the contents of a lookup
 * table, are settings: a film is not resumed with others. */
static void
test_resume_inside (void)
{
	guint i;

	for (i = 0; i < 4; i++)
	{
		const gboolean      table = (i & 1) != 0;
		const gboolean      change = (i & 2) != 0;
		g_autoptr(GError)   error = NULL;
		g_autofree gchar   *dir = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
		g_autofree gchar   *out = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
		g_autofree gchar   *inner = g_build_filename (dir, "inner.rseq", NULL);
		guint               run;

		for (run = 0; run < 2; run++)
		{
			const gboolean                 other = run == 1 && change;
			g_autoptr(LrgPhotoLook)        look = tinted_look (other ? "1 0 0" : "0 1 0");
			g_autoptr(LrgSequence)         sub = lrg_sequence_new ();
			g_autoptr(LrgSequenceTrack)    move = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_TRANSFORM, "up");
			g_autoptr(LrgSequenceTrack)    plays = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_SUBSEQUENCE, "inner");
			g_autoptr(LrgSequenceSection)  section = lrg_sequence_section_new (0.0f, "inner.rseq");
			Film                           f;

			film_setup (&f);
			if (table)
				lrg_cinematic_renderer_set_look (f.film, look);
			else
			{
				lrg_sequence_set_length (sub, 1.0f);
				lrg_sequence_track_set_binding (move, "ball");
				lrg_sequence_curve_set_key (lrg_sequence_track_ensure_channel_curve (move, LRG_SEQUENCE_CHANNEL_LOCATION_Y),
				                            0.0f, other ? 1.5f : -1.5f, LRG_SEQUENCE_TANGENT_LINEAR);
				lrg_sequence_add_track (sub, move);
				g_assert_true (lrg_sequence_save_to_file (sub, inner, &error));
				lrg_sequence_set_base_dir (f.seq, dir);
				section->duration = 1.0f;
				lrg_sequence_track_add_section (plays, section);
				lrg_sequence_add_track (f.seq, plays);
			}
			g_assert_true (lrg_cinematic_renderer_render_images (f.film, out, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
			                                                     run == 1, NULL, &error) != other);
			if (other)
				g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME);
			else
				g_assert_no_error (error);
			g_clear_error (&error);
			film_teardown (&f);
		}
		remove_dir (dir);
		remove_dir (out);
	}
}

/* Pictures an older film left in the directory never get into this one, and
 * neither do settings of the renderer inside the frame renderer. */
static void
test_images_stale (void)
{
	Film                               f;
	g_autoptr(GError)                  error = NULL;
	g_autoptr(GCancellable)            cancellable = g_cancellable_new ();
	g_autoptr(LrgWorld3DRenderer)      held = lrg_world3d_renderer_new ();
	g_autofree gchar                  *dir = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
	g_autofree gchar                  *dir2 = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
	const gchar                       *patterns[] = { "frame", "f%s", "f%d%d", "f%n", "f%", "f%5.2f", "f%ld", "f%*d", "a/f%d" };
	gulong                             id;
	guint                              i;

	/* The whole film at one exposure */
	film_setup (&f);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     FALSE, NULL, &error));
	g_assert_no_error (error);
	film_teardown (&f);
	g_usleep (50000);

	/* Another film over it, stopped after three frames, then resumed */
	for (i = 0; i < 2; i++)
	{
		film_setup (&f);
		lrg_cinematic_renderer_set_samples (f.film, 1, 4);
		id = g_signal_connect (f.film, "progress", G_CALLBACK (cancel_at_three), cancellable);
		if (i == 1)
			g_signal_handler_disconnect (f.film, id);
		g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
		                                                     i == 1, i == 0 ? cancellable : NULL, &error) == (i == 1));
		if (i == 0)
			g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
		else
			g_assert_no_error (error);
		g_clear_error (&error);
		film_teardown (&f);
	}
	film_setup (&f);
	lrg_cinematic_renderer_set_samples (f.film, 1, 4);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir2, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     FALSE, NULL, &error));
	for (i = 0; i < 8; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("s%02u.png", i);
		g_autoptr(GBytes) a = file_bytes (dir, name);
		g_autoptr(GBytes) b = file_bytes (dir2, name);

		g_assert_true (g_bytes_equal (a, b));
	}

	/* A pattern has one number and nothing else */
	for (i = 0; i < G_N_ELEMENTS (patterns); i++)
	{
		g_assert_false (lrg_cinematic_renderer_render_images (f.film, dir2, patterns[i], LRG_REEL_IMAGE_FORMAT_PNG,
		                                                      FALSE, NULL, &error));
		g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_FORMAT);
		g_clear_error (&error);
	}
	film_forget (&f);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir2, "100%%-%04i", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     FALSE, NULL, &error));
	g_assert_no_error (error);

	/* The settings of a renderer that the frame renderer wraps count too */
	g_object_set (f.balls, "held", held, NULL);
	film_forget (&f);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir2, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     FALSE, NULL, &error));
	g_assert_no_error (error);
	film_forget (&f);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir2, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     TRUE, NULL, &error));
	g_assert_no_error (error);
	lrg_world3d_renderer_set_flags (held, lrg_world3d_renderer_get_flags (held) ^ LRG_WORLD3D_RENDER_FLAG_POST);
	g_assert_false (lrg_cinematic_renderer_render_images (f.film, dir2, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                      TRUE, NULL, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME);
	g_clear_error (&error);
	lrg_world3d_renderer_set_flags (held, lrg_world3d_renderer_get_flags (held) ^ LRG_WORLD3D_RENDER_FLAG_POST);

	/* Two parts of one film, each started afresh, are both kept */
	remove_dir (dir2);
	film_forget (&f);
	g_usleep (20000);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.5);
	film_forget (&f);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir2, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     FALSE, NULL, &error));
	g_usleep (20000);
	film_forget (&f);
	lrg_cinematic_renderer_set_range (f.film, 0.5, 0.0);
	film_forget (&f);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir2, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     FALSE, NULL, &error));
	film_forget (&f);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.0);
	film_forget (&f);
	g_assert_true (lrg_cinematic_renderer_render_images (f.film, dir2, "s%02d", LRG_REEL_IMAGE_FORMAT_PNG,
	                                                     TRUE, NULL, &error));
	g_assert_no_error (error);
	/* all but the newest, which is always redone */
	g_assert_cmpuint (f.frames->len, ==, 1);
	film_teardown (&f);
	remove_dir (dir);
	remove_dir (dir2);
}

static void
test_seq_exporter_index (void)
{
	g_autofree gchar              *dir = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
	g_autoptr(LrgReelSeqExporter)  e = lrg_reel_seq_exporter_new (dir, "f%03d", LRG_REEL_IMAGE_FORMAT_PNG);
	g_autoptr(GrlColor)            red = grl_color_new (255, 0, 0, 255);
	g_autoptr(GrlImage)            image = grl_image_new_color (4, 4, red);
	g_autofree gchar              *path = lrg_reel_seq_exporter_get_frame_path (e, 12);
	g_autoptr(GError)              error = NULL;

	g_assert_true (g_str_has_suffix (path, "f012.png"));
	g_assert_true (lrg_reel_exporter_begin (LRG_REEL_EXPORTER (e), 4, 4, 24.0, &error));
	lrg_reel_seq_exporter_set_index (e, 12);
	g_assert_true (lrg_reel_exporter_add_frame (LRG_REEL_EXPORTER (e), image, &error));
	g_assert_true (g_file_test (path, G_FILE_TEST_IS_REGULAR));
	g_assert_cmpuint (lrg_reel_seq_exporter_get_frame_count (e), ==, 13);
	remove_dir (dir);
}

static void
test_errors (void)
{
	Film                          f;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *dir = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
	g_autofree gchar             *gif = g_build_filename (dir, "out.gif", NULL);
	g_autoptr(LrgReelGifExporter) exporter = NULL;

	film_setup (&f);
	g_assert_false (lrg_cinematic_renderer_render_file (f.film, "film.txt", NULL, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_FORMAT);
	g_clear_error (&error);
	lrg_cinematic_renderer_set_range (f.film, 3.0, 4.0);
	g_assert_false (lrg_cinematic_renderer_render_file (f.film, gif, NULL, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RANGE);
	g_clear_error (&error);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.0);

	/* A renderer that fails is ended, the exporter closed */
	f.balls->fail_at = f.balls->calls + 3;
	exporter = lrg_reel_gif_exporter_new (gif, &error);
	g_assert_false (lrg_cinematic_renderer_render (f.film, LRG_REEL_EXPORTER (exporter), NULL, &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER);
	g_clear_error (&error);
	g_assert_cmpuint (f.balls->begun, ==, f.balls->ended);

	/* and the next render works */
	film_forget (&f);
	f.balls->fail_at = 0;
	g_assert_true (lrg_cinematic_renderer_render_file (f.film, gif, NULL, &error));
	g_assert_no_error (error);
	{
		g_autoptr(GBytes) b = file_bytes (dir, "out.gif");

		g_assert_cmpuint (g_bytes_get_size (b), >, 500);
		g_assert_cmpmem (g_bytes_get_data (b, NULL), 3, "GIF", 3);
	}

	/* Without a window the GPU renderer says so */
	{
		g_autoptr(LrgWorld3DFrameRenderer) gpu = lrg_world3d_frame_renderer_new (NULL);

		if (!IsWindowReady ())
		{
			g_assert_false (lrg_frame_renderer_begin (LRG_FRAME_RENDERER (gpu), 16, 16, &error));
			g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER);
			g_clear_error (&error);
			lrg_frame_renderer_end (LRG_FRAME_RENDERER (gpu));
		}
	}
	film_teardown (&f);
	remove_dir (dir);
}

/* Events fire once, in order; the simulation runs, or does not. */
static void
on_event (LrgSequencePlayer *player,
          LrgSequenceTrack  *track,
          const gchar       *name,
          const gchar       *payload,
          gfloat             time,
          gboolean           reverse,
          GString           *log)
{
	(void) player;
	(void) track;
	(void) payload;
	(void) time;
	g_assert_false (reverse);
	g_string_append (log, name);
}

static void
test_film_events (void)
{
	Film                        f;
	g_autoptr(LrgSequenceTrack) events = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_EVENT, NULL);
	g_autoptr(GString)          log = g_string_new (NULL);
	gdouble                     before;

	film_setup (&f);
	lrg_sequence_track_add_event (events, 0.0f, "a", NULL);
	lrg_sequence_track_add_event (events, 0.3f, "b", NULL);
	lrg_sequence_track_add_event (events, 0.5f, "c", NULL);
	lrg_sequence_track_add_event (events, 0.8f, "d", NULL);
	lrg_sequence_add_track (f.seq, events);
	g_signal_connect (lrg_cinematic_renderer_get_player (f.film), "event", G_CALLBACK (on_event), log);
	lrg_cinematic_renderer_set_samples (f.film, 3, 1);
	before = lrg_world3d_get_time (f.world);
	film_run (&f);
	g_assert_cmpstr (log->str, ==, "abcd");
	/* to the last moment of the last frame: 7/8 + 2/3 of 1/16 */
	g_assert_cmpfloat_with_epsilon (lrg_world3d_get_time (f.world) - before, 0.875 + 2.0 / 48.0, 1e-4);

	g_object_set (f.film, "simulate", FALSE, NULL);
	before = lrg_world3d_get_time (f.world);
	film_run (&f);
	g_assert_cmpfloat_with_epsilon (lrg_world3d_get_time (f.world) - before, 0.0, 1e-9);
	film_teardown (&f);
}

static void
test_audio (void)
{
	Film                        f;
	g_autoptr(LrgSequenceTrack) audio = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_AUDIO, NULL);
	g_autoptr(LrgWaveData)      tone = lrg_wave_data_new_procedural (8000, 1, 0.5f);
	g_autoptr(LrgWaveData)      mix = NULL;
	g_autoptr(GError)           error = NULL;
	g_autofree gchar           *dir = g_dir_make_tmp ("lrg-film-XXXXXX", NULL);
	g_autofree gchar           *wav = g_build_filename (dir, "tone.wav", NULL);
	g_autofree gchar           *mp4 = g_build_filename (dir, "out.mp4", NULL);
	g_autofree gfloat          *samples = NULL;
	g_autofree gfloat          *heard = NULL;
	gsize                       n;
	guint                       i;

	film_setup (&f);
	/* silence: no mix and no error */
	mix = lrg_cinematic_renderer_mix_audio (f.film, 8000, 1, &error);
	g_assert_null (mix);
	g_assert_no_error (error);

	samples = g_new (gfloat, 4000);
	for (i = 0; i < 4000; i++)
		samples[i] = 0.5f;
	lrg_wave_data_set_samples (tone, samples, 4000);
	g_assert_true (lrg_wave_data_export_wav (tone, wav, &error));
	g_assert_no_error (error);
	/* 0.31 s in, for 0.25 s, at half volume */
	lrg_sequence_track_set_binding (audio, "ball");
	lrg_sequence_track_add_audio (audio, 0.31f, "tone.wav", 0.5f, 0.25f);
	lrg_sequence_add_track (f.seq, audio);
	mix = lrg_cinematic_renderer_mix_audio (f.film, 8000, 1, &error);
	g_assert_null (mix);
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_AUDIO);
	g_clear_error (&error);

	g_object_set (f.film, "asset-dir", dir, NULL);
	mix = lrg_cinematic_renderer_mix_audio (f.film, 8000, 1, &error);
	g_assert_no_error (error);
	g_assert_nonnull (mix);
	g_assert_cmpfloat_with_epsilon (lrg_wave_data_get_duration (mix), 1.0f, 0.01f);
	heard = lrg_wave_data_get_samples (mix, &n);
	g_assert_cmpuint (n, >=, 7990);
	g_assert_cmpfloat (fabsf (heard[2470]), <, 0.01f);
	g_assert_cmpfloat_with_epsilon (heard[2490], 0.25f, 0.01f);
	g_assert_cmpfloat_with_epsilon (heard[4470], 0.25f, 0.01f);
	g_assert_cmpfloat (fabsf (heard[4490]), <, 0.01f);
	g_clear_object (&mix);
	g_clear_pointer (&heard, g_free);

	/* A range that starts in the middle of it joins in (frame 3, 0.375 s) */
	lrg_cinematic_renderer_set_range (f.film, 0.375, 0.0);
	mix = lrg_cinematic_renderer_mix_audio (f.film, 8000, 1, &error);
	g_assert_no_error (error);
	heard = lrg_wave_data_get_samples (mix, &n);
	g_assert_cmpfloat_with_epsilon (heard[5], 0.25f, 0.01f);
	g_assert_cmpfloat_with_epsilon (heard[1470], 0.25f, 0.01f);
	g_assert_cmpfloat (fabsf (heard[1490]), <, 0.01f);
	lrg_cinematic_renderer_set_range (f.film, 0.0, 0.0);

	/* Into a video, when there is an encoder */
	if (lrg_reel_video_exporter_is_ffmpeg_available ())
	{
		g_autoptr(LrgReelVideoExporter) video = lrg_reel_video_exporter_new (mp4, LRG_REEL_VIDEO_CODEC_H264);

		g_assert_null (lrg_reel_video_exporter_get_audio (video));
		if (lrg_cinematic_renderer_render (f.film, LRG_REEL_EXPORTER (video), NULL, &error))
		{
			g_autoptr(GBytes) b = file_bytes (dir, "out.mp4");

			g_assert_nonnull (lrg_reel_video_exporter_get_audio (video));
			g_assert_cmpuint (g_bytes_get_size (b), >, 1000);
		}
		else
		{
			/* an ffmpeg without the encoder is not our failure */
			g_assert_error (error, LRG_REEL_EXPORTER_ERROR, LRG_REEL_EXPORTER_ERROR_ENCODER_NOT_FOUND);
			g_test_message ("no H.264 encoder: %s", error->message);
		}
	}
	else
		g_test_message ("no ffmpeg program: video not tested");
	film_teardown (&f);
	remove_dir (dir);
}

/* ==========================================================================
 * The GPU renderer
 * ========================================================================== */

#define GW (320)
#define GH (180)

static void
keep_picture (GrlImage    *image,
              const gchar *name)
{
	const gchar      *dir = g_getenv ("LRG_TEST_CINEMATIC_OUT");
	g_autofree gchar *path = NULL;

	if (dir == NULL)
		return;
	g_mkdir_with_parents (dir, 0755);
	path = g_build_filename (dir, name, NULL);
	g_assert_true (grl_image_export (image, path));
}

/* The strongest step between neighbours in a part of a row: how sharp an
 * edge there is. */
static gint
sharpest (GrlImage *image,
          gint      row,
          gint      from,
          gint      to)
{
	const guint8 *p = grl_image_get_pixels (image, NULL);
	gint          best = 0, x;

	for (x = from; x < to; x++)
		best = MAX (best, ABS ((gint) p[(row * GW + x) * 4 + 1] - (gint) p[(row * GW + x + 1) * 4 + 1]));
	return best;
}

static void
add_box (LrgWorld3D *world,
         const gchar *name,
         gfloat       x,
         gfloat       y,
         gfloat       z,
         gfloat       size,
         guint8       r,
         guint8       g,
         guint8       b)
{
	LrgEntity3D              *e = add_entity (world, name, x, y, z);
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	const gfloat              s[3] = { size, size, size };

	lrg_mesh_renderer_component_set_color (mesh, (gfloat) r / 255.0f, (gfloat) g / 255.0f, (gfloat) b / 255.0f, 1.0f);
	lrg_entity3d_set_scale (e, s);
	add_component (e, mesh);
}

static GrlImage *
still (LrgCinematicRenderer *film,
       const gchar          *name)
{
	g_autoptr(GError)  error = NULL;
	GrlImage          *image = lrg_cinematic_renderer_render_still (film, 0, &error);

	g_assert_no_error (error);
	g_assert_nonnull (image);
	keep_picture (image, name);
	return image;
}

static void
test_gpu (void)
{
	g_autoptr(LrgWorld3D)              world = NULL;
	g_autoptr(LrgSequence)             seq = NULL;
	g_autoptr(LrgSequenceTrack)        track = NULL;
	g_autoptr(LrgWorld3DFrameRenderer) gpu = NULL;
	g_autoptr(LrgCinematicRenderer)    film = NULL;
	g_autoptr(GrlImage)                plain = NULL, again = NULL, super = NULL, lens = NULL, post = NULL;
	g_autoptr(GrlImage)                chain = NULL, moving = NULL, dark = NULL, direct = NULL;
	LrgWorld3DRenderer                *renderer;
	LrgEntity3D                       *cam;
	LrgPhysicalCamera                 *pc;
	GEnumClass                        *kinds;
	LrgSequenceCurve                  *x;
	gsize                              n;
	/* the near box is left, the far one right, both cross the middle row */
	const gint                         row = GH / 2;

	if ((g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL))
	{
		g_test_skip ("No display (run under build-aux/xrun.sh)");
		return;
	}
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	SetTraceLogLevel (LOG_WARNING);
	InitWindow (64, 64, "test-cinematic");
	if (!IsWindowReady ())
	{
		g_test_skip ("No GL context");
		return;
	}

	world = lrg_world3d_new ();
	add_box (world, "near", -0.55f, 0.0f, 0.0f, 0.6f, 220, 90, 60);
	add_box (world, "far", 3.0f, 0.0f, -14.0f, 3.0f, 90, 160, 220);
	add_box (world, "ground", 0.0f, -51.5f, 0.0f, 100.0f, 120, 130, 110);
	cam = add_camera (world, "cam", 0, 0, 3);
	pc = lrg_physical_camera_from_entity (cam);
	g_object_set (pc, "f-number", 1.0f, "focus-distance", 2.7f, "shutter-angle", 0.0f, NULL);
	seq = lrg_sequence_new ();
	lrg_sequence_set_length (seq, 1.0f);
	lrg_sequence_set_fps (seq, 24.0f);
	track = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_TRANSFORM, NULL);
	lrg_sequence_track_set_binding (track, "near");
	x = lrg_sequence_track_ensure_channel_curve (track, LRG_SEQUENCE_CHANNEL_LOCATION_X);
	lrg_sequence_curve_set_key (x, 0.0f, -0.55f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_curve_set_key (x, 1.0f, 9.0f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_add_track (seq, track);

	gpu = lrg_world3d_frame_renderer_new (NULL);
	renderer = lrg_world3d_frame_renderer_get_renderer (gpu);
	g_assert_true (LRG_IS_WORLD3D_RENDERER (renderer));
	kinds = g_type_class_ref (LRG_TYPE_FRAME_DOF);
	g_assert_cmpuint (kinds->n_values, ==, 3);
	g_type_class_unref (kinds);
	film = lrg_cinematic_renderer_new (world, seq, LRG_FRAME_RENDERER (gpu));
	lrg_cinematic_renderer_set_size (film, GW, GH);

	/* --- One sample is exactly the renderer's own picture --------------- */
	lrg_world3d_frame_renderer_set_dof (gpu, LRG_FRAME_DOF_OFF);
	g_assert_cmpint (lrg_world3d_frame_renderer_get_dof (gpu), ==, LRG_FRAME_DOF_OFF);
	plain = still (film, "plain.png");
	{
		RenderTexture2D rt = LoadRenderTexture (GW, GH);
		LrgCameraShot   shot;
		Image           read;

		shot_of (cam, GW, GH, &shot);
		BeginTextureMode (rt);
		g_assert_true (lrg_world3d_renderer_render_view (renderer, world, &shot.view));
		EndTextureMode ();
		read = LoadImageFromTexture (rt.texture);
		ImageFlipVertical (&read);
		direct = grl_image_new_from_pixels (GW, GH, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, read.data);
		UnloadImage (read);
		UnloadRenderTexture (rt);
		grl_image_get_pixels (direct, &n);
		g_assert_cmpmem (grl_image_get_pixels (plain, NULL), n, grl_image_get_pixels (direct, NULL), n);
	}
	again = still (film, "again.png");
	g_assert_cmpmem (grl_image_get_pixels (plain, NULL), n, grl_image_get_pixels (again, NULL), n);
	/* both boxes have hard edges */
	g_assert_cmpint (sharpest (plain, row, 0, 140), >, 40);
	g_assert_cmpint (sharpest (plain, row, 170, GW - 1), >, 30);

	/* --- Supersampling ----------------------------------------------------- */
	lrg_world3d_frame_renderer_set_supersampling (gpu, 3);
	g_assert_cmpuint (lrg_world3d_frame_renderer_get_supersampling (gpu), ==, 3);
	super = still (film, "supersampled.png");
	{
		const guint8 *a = grl_image_get_pixels (plain, NULL);
		const guint8 *b = grl_image_get_pixels (super, NULL);
		gdouble       diff = 0.0;
		guint         changed = 0, i;

		for (i = 0; i < GW * GH; i++)
		{
			gint d = ABS ((gint) a[i * 4 + 1] - (gint) b[i * 4 + 1]);

			diff += d;
			changed += (d > 8);
		}
		/* the same picture, other edges */
		g_assert_cmpfloat (diff / (GW * GH), <, 3.0);
		g_assert_cmpuint (changed, >, 20);
	}
	lrg_world3d_frame_renderer_set_supersampling (gpu, 1);

	/* --- Depth of field: near sharp, far soft, both ways ----------------- */
	lrg_world3d_frame_renderer_set_dof (gpu, LRG_FRAME_DOF_LENS);
	lrg_cinematic_renderer_set_samples (film, 1, 48);
	lens = still (film, "lens.png");
	g_assert_cmpint (sharpest (lens, row, 0, 140), >, 30);
	g_assert_cmpint (sharpest (lens, row, 170, GW - 1), <, sharpest (plain, row, 170, GW - 1) / 2);

	lrg_world3d_frame_renderer_set_dof (gpu, LRG_FRAME_DOF_POST);
	g_assert_true (LRG_IS_PHOTO_DOF (lrg_world3d_frame_renderer_get_photo_dof (gpu)));
	lrg_cinematic_renderer_set_samples (film, 1, 1);
	post = still (film, "post.png");
	g_assert_cmpint (sharpest (post, row, 0, 140), >, 30);
	g_assert_cmpint (sharpest (post, row, 170, GW - 1), <, sharpest (plain, row, 170, GW - 1) / 2);
	{
		/* the sky at the top does not leak into the ground's last row */
		const guint8 *a = (const guint8 *) grl_image_get_pixels (plain, NULL) + 4 * ((GH - 1) * GW + GW / 2);
		const guint8 *b = (const guint8 *) grl_image_get_pixels (post, NULL) + 4 * ((GH - 1) * GW + GW / 2);

		g_assert_cmpint (ABS ((gint) a[2] - (gint) b[2]), <=, 3);
	}

	/* and with the renderer's post chain, which hides the depth */
	{
		g_autoptr(LrgPostProcessor) processor = lrg_world3d_renderer_new_preview_post_processor ();
		LrgWorld3DRenderFlags       flags = lrg_world3d_renderer_get_flags (renderer);

		lrg_world3d_renderer_set_post_processor (renderer, processor);
		lrg_world3d_renderer_set_flags (renderer, flags | LRG_WORLD3D_RENDER_FLAG_POST);
		chain = still (film, "post-chain.png");
		g_assert_cmpint (lrg_world3d_renderer_get_flags (renderer), ==, flags | LRG_WORLD3D_RENDER_FLAG_POST);
		g_assert_cmpint (sharpest (chain, row, 0, 140), >, 30);
		g_assert_cmpint (sharpest (chain, row, 170, GW - 1), <, sharpest (plain, row, 170, GW - 1) / 2);
		lrg_world3d_renderer_set_flags (renderer, flags);
		lrg_world3d_renderer_set_post_processor (renderer, NULL);
	}

	/* --- Motion blur: the moving box smears, the still one does not ------ */
	lrg_world3d_frame_renderer_set_dof (gpu, LRG_FRAME_DOF_OFF);
	lrg_physical_camera_set_shutter_angle (pc, 180.0f);
	lrg_cinematic_renderer_set_samples (film, 24, 1);
	moving = still (film, "motion.png");
	g_assert_cmpint (sharpest (moving, row, 0, 90), <, sharpest (plain, row, 0, 90) / 2);
	g_assert_cmpint (sharpest (moving, row, 190, GW - 1), >, sharpest (plain, row, 190, GW - 1) / 2);

	/* --- Exposure ------------------------------------------------------------- */
	lrg_physical_camera_set_shutter_angle (pc, 0.0f);
	lrg_cinematic_renderer_set_samples (film, 1, 1);
	g_object_set (pc, "exposure-compensation", -2.0f, NULL);
	dark = still (film, "dark.png");
	{
		const guint8 *a = (const guint8 *) grl_image_get_pixels (plain, NULL) + 4 * (GW * 10 + 10) + 2;
		const guint8 *b = (const guint8 *) grl_image_get_pixels (dark, NULL) + 4 * (GW * 10 + 10) + 2;

		g_assert_cmpfloat_with_epsilon (powf ((gfloat) *b / 255.0f, 2.2f) / powf ((gfloat) *a / 255.0f, 2.2f),
		                                0.25f, 0.03f);
	}

	/* --- Brighter than white: a lamp two stops down is still white, and
	 * out of focus it is a bright disc -------------------------------------- */
	{
		LrgEntity3D              *lamp = add_entity (world, "lamp", 0.0f, 0.6f, -3.0f);
		LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
		g_autoptr(LrgMaterial)    glow = lrg_material_new ();
		g_autoptr(GrlImage)       down = NULL, disc = NULL;
		const gfloat              size[3] = { 0.12f, 0.12f, 0.12f };
		const guint8             *p;
		gint                      px, py;
		gfloat                    lx, ly, t;
		LrgCameraShot             shot;
		const gfloat              at[3] = { 0.0f, 0.6f, -3.0f };

		lrg_material_set_emission_color (glow, 1.0f, 0.9f, 0.7f);
		lrg_material_set_emission_strength (glow, 40.0f);
		lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (glow));
		lrg_entity3d_set_scale (lamp, size);
		add_component (lamp, mesh);
		shot_of (cam, GW, GH, &shot);
		project (&shot.view, at, &lx, &ly);
		px = (gint) ((lx + 1.0f) * 0.5f * GW);
		py = (gint) ((1.0f - ly) * 0.5f * GH);
		down = still (film, "lamp-dark.png");
		p = (const guint8 *) grl_image_get_pixels (down, NULL) + 4 * (py * GW + px);
		g_assert_cmpuint (p[1], ==, 255);

		g_object_set (pc, "exposure-compensation", 0.0f, "f-number", 0.5f, "focus-distance", 1.0f, NULL);
		shot_of (cam, GW, GH, &shot);
		lrg_world3d_frame_renderer_set_dof (gpu, LRG_FRAME_DOF_LENS);
		lrg_cinematic_renderer_set_samples (film, 1, 64);
		disc = still (film, "lamp-disc.png");
		/* half way to the rim of the disc, outside the lamp itself */
		t = lrg_camera_shot_get_blur (&shot, 6.0f) * 0.5f;
		p = (const guint8 *) grl_image_get_pixels (disc, NULL) + 4 * (py * GW + px + (gint) t);
		g_test_message ("disc at %.1f px: %u %u %u", t, p[0], p[1], p[2]);
		g_assert_cmpfloat (t, >, 6.0f);
		g_assert_cmpuint (p[0], >=, 250);
		g_assert_cmpuint (p[1], >=, 250);
	}

	/* --- Too large ------------------------------------------------------------ */
	{
		g_autoptr(GError) error = NULL;

		lrg_world3d_frame_renderer_set_supersampling (gpu, 8);
		g_assert_false (lrg_frame_renderer_begin (LRG_FRAME_RENDERER (gpu), 4096, 100, &error));
		g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER);
		g_clear_error (&error);
		/* each side is allowed, but 2 GB cannot be read back */
		g_assert_false (lrg_frame_renderer_begin (LRG_FRAME_RENDERER (gpu), 2048, 2048, &error));
		g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER);
	}

	lrg_world3d_renderer_release (renderer);
	g_clear_object (&film);
	g_clear_object (&gpu);
	g_clear_object (&world);
	CloseWindow ();
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	SetTraceLogLevel (LOG_WARNING);

	g_test_add_func ("/cinematic/physical/fov", test_physical_fov);
	g_test_add_func ("/cinematic/physical/exposure", test_physical_exposure);
	g_test_add_func ("/cinematic/physical/focus-range", test_physical_focus_range);
	g_test_add_func ("/cinematic/physical/drives-camera", test_physical_drives_camera);
	g_test_add_func ("/cinematic/shot/from-entity", test_shot_from_entity);
	g_test_add_func ("/cinematic/shot/lens", test_shot_lens);
	g_test_add_func ("/cinematic/shot/blend", test_shot_blend);
	g_test_add_func ("/cinematic/path", test_path);
	g_test_add_func ("/cinematic/rig/framing", test_rig_framing);
	g_test_add_func ("/cinematic/rig/damping", test_rig_damping);
	g_test_add_func ("/cinematic/rig/dolly", test_rig_dolly);
	g_test_add_func ("/cinematic/rig/dolly-end", test_rig_dolly_end);
	g_test_add_func ("/cinematic/rig/zoom-framed", test_rig_zoom_framed);
	g_test_add_func ("/cinematic/rig/crane-orbit", test_rig_crane_orbit);
	g_test_add_func ("/cinematic/rig/lens", test_rig_lens);
	g_test_add_func ("/cinematic/rig/handheld", test_rig_handheld);
	g_test_add_func ("/cinematic/rig/stages", test_rig_stages);
	g_test_add_func ("/cinematic/registry", test_registry);
	g_test_add_func ("/cinematic/sequence/blend", test_sequence_blend);
	g_test_add_func ("/cinematic/sequence/audio-cues", test_sequence_audio_cues);
	g_test_add_func ("/cinematic/film/clock", test_film_clock);
	g_test_add_func ("/cinematic/film/deterministic", test_film_deterministic);
	g_test_add_func ("/cinematic/film/physics", test_film_physics);
	g_test_add_func ("/cinematic/film/motion-blur", test_film_motion_blur);
	g_test_add_func ("/cinematic/film/exposure-dof", test_film_exposure_dof);
	g_test_add_func ("/cinematic/film/cuts", test_film_cuts);
	g_test_add_func ("/cinematic/film/world", test_film_world);
	g_test_add_func ("/cinematic/film/finish", test_film_finish);
	g_test_add_func ("/cinematic/film/ended-by-handler", test_film_ended_by_handler);
	g_test_add_func ("/cinematic/film/events", test_film_events);
	g_test_add_func ("/cinematic/export/resume", test_images_resume);
	g_test_add_func ("/cinematic/export/resume-inside", test_resume_inside);
	g_test_add_func ("/cinematic/time-scale", test_time_scale);
	g_test_add_func ("/cinematic/export/stale", test_images_stale);
	g_test_add_func ("/cinematic/export/index", test_seq_exporter_index);
	g_test_add_func ("/cinematic/export/errors", test_errors);
	g_test_add_func ("/cinematic/export/audio", test_audio);
	g_test_add_func ("/cinematic/gpu", test_gpu);
	return g_test_run ();
}
