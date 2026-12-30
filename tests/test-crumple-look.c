/* test-crumple-look.c - the body that is drawn follows the frame that yielded
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * It bends meshes on the GPU, so it needs a window; without one it is skipped.
 */

#include <raylib.h>

#include "lrg-test-car.h"

static GrlWindow *window;

/* A box as a child of the car, with its middle there. */
static LrgMeshRendererComponent *
add_box (TestCar *car,
         gfloat   x,
         gfloat   y,
         gfloat   length,
         gfloat   height,
         gfloat   width)
{
	g_autoptr(GrlMesh)                  mesh = grl_mesh_new_cube (length, height, width);
	g_autoptr(GrlModel)                 model = grl_model_new_from_mesh (mesh);
	g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new ();
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new_with_name ("box");
	const gfloat                        at[3] = { x, y, 0.0f };

	g_assert_nonnull (model);
	lrg_mesh_renderer_component_set_model (renderer, model);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	lrg_entity3d_set_parent (entity, car->entity, FALSE);
	lrg_entity3d_set_position (entity, at);
	return renderer;
}

static void
crash (TestCar *car,
       gfloat   speed)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (1.0f, 1.0f, 3.0f);
	LrgDynamicsWorld          *physics = NULL;
	const gfloat               at[3] = { 6.0f, 1.02f, 0.0f }, to[3] = { speed, 0.0f, 0.0f };
	g_autoptr(GError)          error = NULL;
	guint                      body, id;

	test_car_play (car, 30);
	body = lrg_motor_vehicle_get_body (car->vehicle, &physics);
	(void) lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, NULL, &id, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, to, NULL));
	test_car_play (car, 90);
}

#define SKIP_WITHOUT_WINDOW() \
	do { if (window == NULL) { g_test_skip ("no window"); return; } } while (0)

/* The front gets shorter with its frame, the middle stays the mesh that all cars share. */
static void
test_follows (void)
{
	TestCar                   car;
	LrgMeshRendererComponent *nose, *middle;
	const LrgMeshData        *mesh;
	const gfloat             *at, *normals;
	LrgBoundingBox3D          before, after, kept;
	gdouble                   crush, far = 0.0;
	guint                     n = 0, i;

	SKIP_WITHOUT_WINDOW ();
	test_car_open (&car, NULL, "crumple");
	nose = add_box (&car, 1.4f, 0.8f, 1.0f, 0.5f, 1.4f);
	middle = add_box (&car, 0.0f, 0.8f, 0.6f, 0.5f, 0.4f);
	test_car_play (&car, 5);
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (nose, &before));
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (middle, &kept));
	crash (&car, 14.0f);
	crush = lrg_crumple_get_crush (lrg_motor_vehicle_component_get_crumple (car.is), 0);
	g_assert_cmpfloat (crush, >, 0.2);
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (nose, &after));
	g_test_message ("the frame is %.3f m shorter, the mesh %.3f m", crush, (gdouble) (before.max.x - after.max.x));
	g_assert_cmpfloat (before.max.x - after.max.x, >, 0.8 * crush);
	g_assert_cmpfloat (before.max.x - after.max.x, <, 1.3 * crush);
	/* what is bent can be read, and its normals are normals */
	mesh = lrg_mesh_renderer_component_get_mesh_data (nose);
	g_assert_nonnull (mesh);
	n = lrg_mesh_data_get_n_vertices (mesh);
	at = lrg_mesh_data_get_positions (mesh, NULL);
	normals = lrg_mesh_data_get_normals (mesh, NULL);
	g_assert_cmpuint (n, >, 500);
	for (i = 0; i < n; i++)
	{
		const gdouble size = (gdouble) (normals[i * 3] * normals[i * 3] + normals[i * 3 + 1] * normals[i * 3 + 1] + normals[i * 3 + 2] * normals[i * 3 + 2]);

		g_assert_cmpfloat (fabs (size - 1.0), <, 1e-3);
		far = MAX (far, (gdouble) at[i * 3]);
	}
	g_assert_cmpfloat (fabs (far - (gdouble) after.max.x), <, 1e-4);
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (middle, &after));
	g_assert_cmpfloat (fabsf (after.max.x - kept.max.x) + fabsf (after.min.x - kept.min.x), <, 1e-5f);
	test_car_close (&car);
}

/* A mesh that is read when the crash is long over is bent too. */
static void
test_late (void)
{
	TestCar                   car;
	LrgMeshRendererComponent *nose;
	g_autoptr(GrlModel)       model = NULL;
	LrgBoundingBox3D          box;

	SKIP_WITHOUT_WINDOW ();
	test_car_open (&car, NULL, "crumple");
	nose = add_box (&car, 1.4f, 0.8f, 1.0f, 0.5f, 1.4f);
	model = (GrlModel *) g_object_ref (lrg_mesh_renderer_component_get_model (nose));
	lrg_mesh_renderer_component_set_model (nose, NULL);
	crash (&car, 14.0f);
	lrg_mesh_renderer_component_set_model (nose, model);
	test_car_play (&car, 3);
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (nose, &box));
	g_assert_cmpfloat (box.max.x, <, 0.35f);
	test_car_close (&car);
}

/* The frame gets whole again, or goes: so does what is drawn. */
static void
test_mended (void)
{
	TestCar                   car;
	LrgMeshRendererComponent *nose;
	LrgBoundingBox3D          box;

	SKIP_WITHOUT_WINDOW ();
	test_car_open (&car, NULL, "crumple");
	nose = add_box (&car, 1.4f, 0.8f, 1.0f, 0.5f, 1.4f);
	crash (&car, 14.0f);
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (nose, &box));
	g_assert_cmpfloat (box.max.x, <, 0.35f);
	lrg_crumple_reset (lrg_motor_vehicle_component_get_crumple (car.is));
	test_car_play (&car, 3);
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (nose, &box));
	g_assert_cmpfloat (fabsf (box.max.x - 0.5f), <, 0.002f);
	test_car_close (&car);
	/* and one that is switched off */
	test_car_open (&car, NULL, "crumple");
	nose = add_box (&car, 1.4f, 0.8f, 1.0f, 0.5f, 1.4f);
	crash (&car, 14.0f);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), "crumple", LRG_SUBSTANCE_SWITCH_OFF);
	test_car_play (&car, 3);
	g_assert_null (lrg_motor_vehicle_component_get_crumple (car.is));
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (nose, &box));
	g_assert_cmpfloat (fabsf (box.max.x - 0.5f), <, 1e-5f);
	test_car_close (&car);
}

int
main (int    argc,
      char **argv)
{
	int failed;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (320, 200, "dents");
		if (!IsWindowReady ())
			g_clear_object (&window);
	}
	g_test_add_func ("/crumple-look/follows", test_follows);
	g_test_add_func ("/crumple-look/late", test_late);
	g_test_add_func ("/crumple-look/mended", test_mended);
	failed = g_test_run ();
	g_clear_object (&window);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
