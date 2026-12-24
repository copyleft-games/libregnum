/* test-sculpt-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptComponent in an ordinary world: picking, strokes, dents, undo,
 * the same strokes on another machine, saved games and colliders, all
 * without a window; and on the GPU (under xrun.sh) that what is drawn after
 * partial updates is what a renderer that starts afresh draws.
 */

#include <glib/gstdio.h>
#include <math.h>
#include <raylib.h>
#include <string.h>

#include <libregnum.h>

#include "../src/world3d/components/lrg-sculpt-parts-private.h"

#define SIZE (240)

static gboolean gpu_ready = FALSE;

/* An entity with a mesh renderer and a sculpt. */
static LrgSculptComponent *
add_clay (LrgWorld3D        *world,
          LrgPrimitiveType   primitive,
          const LrgMeshData *mesh,
          LrgEntity3D      **out_entity)
{
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgMeshRendererComponent) renderer = NULL;
	LrgSculptComponent                 *sculpt = lrg_sculpt_component_new ();

	renderer = mesh != NULL ? lrg_mesh_renderer_component_new_mesh_data (mesh)
	                        : lrg_mesh_renderer_component_new_primitive (primitive);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (sculpt));
	lrg_world3d_add_entity (world, entity);
	if (out_entity != NULL)
		*out_entity = entity;
	g_object_unref (sculpt);
	return sculpt;
}

static void
assert_same_shape (LrgSculptComponent *a,
                   LrgSculptComponent *b)
{
	const LrgMeshData *x = lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (a));
	const LrgMeshData *y = lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (b));
	gsize              n;
	gsize              m;
	const gfloat      *p = lrg_mesh_data_get_positions (x, &n);
	const gfloat      *q = lrg_mesh_data_get_positions (y, &m);

	g_assert_cmpmem (p, n * 4, q, m * 4);
	p = lrg_mesh_data_get_normals (x, &n);
	q = lrg_mesh_data_get_normals (y, &m);
	g_assert_cmpmem (p, n * 4, q, m * 4);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (x), ==, lrg_mesh_data_get_n_triangles (y));
}

/* ==========================================================================
 * Without a window
 * ========================================================================== */

static void
on_stroke (LrgSculptComponent *sculpt,
           LrgSculptStroke    *stroke,
           GPtrArray          *sent)
{
	g_ptr_array_add (sent, lrg_sculpt_stroke_to_bytes (stroke));
}

/* A moved, turned and scaled ball, sculpted with rays from the world. */
static void
test_strokes (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgWorld3D) other_world = lrg_world3d_new ();
	g_autoptr(GPtrArray)  sent = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	g_autoptr(GError)     error = NULL;
	LrgEntity3D          *entity;
	LrgSculptComponent   *clay = add_clay (world, LRG_PRIMITIVE_UV_SPHERE, NULL, &entity);
	LrgSculptComponent   *other = add_clay (other_world, LRG_PRIMITIVE_UV_SPHERE, NULL, NULL);
	const gfloat          eye[3] = { 10.0f, 2.0f, 5.0f };
	gfloat                way[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat          turned[3] = { 0.0f, 0.5f * (gfloat) G_PI, 0.0f };
	LrgMeshPoint          before;
	LrgMeshPoint          after;
	guint                 i;

	lrg_entity3d_set_position_xyz (entity, 10.0f, 2.0f, 0.0f);
	lrg_entity3d_set_rotation_euler (entity, turned);
	lrg_entity3d_set_scale_xyz (entity, 2.0f, 2.0f, 2.0f);
	g_signal_connect (clay, "stroke-finished", G_CALLBACK (on_stroke), sent);

	/* the radius of the shape is 0.5, twice as large in the world */
	g_assert_true (lrg_sculpt_component_pick (clay, eye, way, &before));
	g_assert_cmpfloat_with_epsilon (before.position[2], 1.0f, 0.01);
	g_assert_cmpfloat_with_epsilon (before.normal[2], 1.0f, 0.01);
	g_assert_cmpfloat_with_epsilon (before.distance, 4.0f, 0.01);
	way[0] = 1.0f;
	g_assert_false (lrg_sculpt_component_pick (clay, eye, way, NULL));
	g_assert_false (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
	way[0] = 0.0f;

	g_object_set (lrg_sculpt_component_get_settings (clay), "strength", 1.0f, "radius", 0.15f, NULL);
	g_assert_true (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
	for (i = 0; i < 20; i++)
	{
		way[0] = 0.002f * (gfloat) i;
		lrg_sculpt_component_continue_stroke (clay, eye, way, 1.0f);
	}
	/* beside the shape the brush rests */
	way[0] = 3.0f;
	g_assert_false (lrg_sculpt_component_continue_stroke (clay, eye, way, 1.0f));
	lrg_sculpt_component_end_stroke (clay);
	g_assert_cmpuint (sent->len, ==, 1);
	way[0] = 0.0f;
	g_assert_true (lrg_sculpt_component_pick (clay, eye, way, &after));
	g_assert_cmpfloat (after.position[2], >, before.position[2] + 0.02f);
	g_assert_true (lrg_sculpt_component_undo (clay));
	lrg_sculpt_component_pick (clay, eye, way, &after);
	g_assert_cmpfloat_with_epsilon (after.position[2], before.position[2], 1e-4);
	g_assert_true (lrg_sculpt_component_redo (clay));
	g_assert_cmpuint (sent->len, ==, 1);

	/* a grab follows the cursor on the plane where it took hold: as far as
	 * the ray there moves */
	g_object_set (lrg_sculpt_component_get_settings (clay), "brush", LRG_SCULPT_BRUSH_GRAB, "detail", 0.03f, NULL);
	g_assert_true (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
	way[1] = 0.3f;
	g_assert_true (lrg_sculpt_component_continue_stroke (clay, eye, way, 1.0f));
	lrg_sculpt_component_end_stroke (clay);
	{
		LrgBoundingBox3D box;

		g_assert_true (lrg_entity3d_get_world_bounds (entity, &box));
		g_assert_cmpfloat_with_epsilon (box.max.y, 2.0f + 0.3f * 3.95f, 0.05);
	}

	/* a shot from above leaves a dent of its size in the world */
	{
		const gfloat hit[3] = { 10.0f, 2.0f, 1.0f };
		const gfloat down[3] = { 0.0f, 0.0f, -5.0f };
		const gfloat place[3] = { 10.0f, 1.0f, 0.0f };
		const gfloat up[3] = { 0.0f, 3.0f, 0.0f };
		const gfloat below[3] = { 10.0f, -5.0f, 0.0f };

		g_object_set (lrg_sculpt_component_get_settings (clay), "detail", 0.0f, NULL);
		lrg_sculpt_component_pick (clay, below, up, &before);
		g_assert_true (lrg_sculpt_component_dent (clay, place, up, 0.4f, 0.2f));
		lrg_sculpt_component_pick (clay, below, up, &after);
		g_assert_cmpfloat_with_epsilon (after.position[1] - before.position[1], 0.2f, 0.01);
		g_assert_cmpint (lrg_mesh_sculpt_get_brush (lrg_sculpt_component_get_sculpt (clay)), ==, LRG_SCULPT_BRUSH_GRAB);
		g_assert_true (lrg_sculpt_component_dent (clay, hit, down, 0.1f, 0.05f));
	}
	g_assert_cmpuint (sent->len, ==, 4);

	/* the other machine only got the strokes */
	for (i = 0; i < sent->len; i++)
	{
		g_autoptr(LrgSculptStroke) stroke = NULL;

		g_assert_cmpuint (g_bytes_get_size ((GBytes *) g_ptr_array_index (sent, i)), <, 3000);
		stroke = lrg_sculpt_stroke_new_from_bytes ((GBytes *) g_ptr_array_index (sent, i), &error);
		g_assert_no_error (error);
		g_assert_true (lrg_sculpt_component_apply_stroke (other, stroke));
	}
	assert_same_shape (clay, other);
}

/* A stroke taken back leaves the shape, the undo list and the other machines
 * as they were. */
static void
test_cancel (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgWorld3D) other_world = lrg_world3d_new ();
	g_autoptr(GPtrArray)  sent = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	LrgSculptComponent   *clay = add_clay (world, LRG_PRIMITIVE_UV_SPHERE, NULL, NULL);
	LrgSculptComponent   *other = add_clay (other_world, LRG_PRIMITIVE_UV_SPHERE, NULL, NULL);
	const gfloat          eye[3] = { 0.0f, 0.0f, 5.0f };
	const gfloat          way[3] = { 0.0f, 0.0f, -1.0f };
	LrgMeshPoint          before;
	LrgMeshPoint          after;

	g_signal_connect (clay, "stroke-finished", G_CALLBACK (on_stroke), sent);
	g_object_set (lrg_sculpt_component_get_settings (clay), "strength", 1.0f, "radius", 0.15f, NULL);
	g_assert_true (lrg_sculpt_component_pick (clay, eye, way, &before));
	g_assert_true (lrg_sculpt_component_pick (other, eye, way, NULL));
	/* no stroke, nothing to take back */
	lrg_sculpt_component_cancel_stroke (clay);

	g_assert_true (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
	lrg_sculpt_component_continue_stroke (clay, eye, way, 1.0f);
	lrg_sculpt_component_pick (clay, eye, way, &after);
	g_assert_cmpfloat (after.position[2], >, before.position[2] + 0.005f);
	lrg_sculpt_component_cancel_stroke (clay);
	lrg_sculpt_component_end_stroke (clay);
	assert_same_shape (clay, other);
	g_assert_cmpuint (sent->len, ==, 0);
	g_assert_false (lrg_sculpt_component_undo (clay));

	/* the next stroke is a stroke like any other */
	g_assert_true (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
	lrg_sculpt_component_end_stroke (clay);
	g_assert_cmpuint (sent->len, ==, 1);
	g_assert_true (lrg_sculpt_component_undo (clay));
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
test_saved_game (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgSculptComponent   *clay = add_clay (world, LRG_PRIMITIVE_CUBE, NULL, NULL);
	LrgSculptComponent   *loaded = add_clay (world, LRG_PRIMITIVE_CUBE, NULL, NULL);
	LrgSculptComponent   *wrong = add_clay (world, LRG_PRIMITIVE_UV_SPHERE, NULL, NULL);
	LrgSculptComponent   *from_file = add_clay (world, LRG_PRIMITIVE_CUBE, NULL, NULL);
	g_autoptr(GBytes)     bytes = NULL;
	g_autoptr(GBytes)     broken = g_bytes_new_static ("nonsense", 8);
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *path = temp_file ("lrg-test-clay-XXXXXX.rmesh");
	const gfloat          top[3] = { 0.0f, 0.5f, 0.0f };
	const gfloat          down[3] = { 0.0f, -1.0f, 0.0f };

	g_assert_null (lrg_sculpt_component_save (clay));
	g_assert_true (lrg_sculpt_component_dent (clay, top, down, 0.2f, 0.1f));
	bytes = lrg_sculpt_component_save (clay);
	g_test_message ("a dent in a cube: %" G_GSIZE_FORMAT " bytes", g_bytes_get_size (bytes));
	g_assert_cmpuint (g_bytes_get_size (bytes), <, 6000);

	g_assert_true (lrg_sculpt_component_load (loaded, bytes, &error));
	g_assert_no_error (error);
	assert_same_shape (clay, loaded);
	/* and it can be saved and loaded again */
	{
		g_autoptr(GBytes) again = lrg_sculpt_component_save (loaded);

		g_assert_true (lrg_sculpt_component_load (loaded, again, NULL));
		assert_same_shape (clay, loaded);
	}
	g_assert_false (lrg_sculpt_component_load (wrong, bytes, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_clear_error (&error);
	g_assert_null (lrg_sculpt_component_get_sculpt (wrong));
	g_assert_false (lrg_sculpt_component_load (clay, broken, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	assert_same_shape (clay, loaded);

	/* a file named by a level */
	g_assert_true (g_file_set_contents (path, g_bytes_get_data (bytes, NULL), (gssize) g_bytes_get_size (bytes), NULL));
	g_object_set (from_file, "sculpt-path", path, NULL);
	lrg_world3d_step (world, 0.05f);
	assert_same_shape (clay, from_file);
	g_unlink (path);
}

/* The sculpt of a model that loads later waits for it. */
static void
test_late_model (void)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new_mesh ("models/late.glb");
	g_autoptr(LrgSculptComponent)       sculpt = lrg_sculpt_component_new ();
	LrgSculptComponent                 *clay = add_clay (world, LRG_PRIMITIVE_CUBE, NULL, NULL);
	g_autoptr(LrgMeshData)              cube = NULL;
	g_autoptr(GBytes)                   bytes = NULL;
	g_autofree gchar                   *dir = g_dir_make_tmp ("lrg-clay-XXXXXX", NULL);
	g_autofree gchar                   *path = g_build_filename (dir, "clay.rmesh", NULL);
	const gfloat                        top[3] = { 0.0f, 0.5f, 0.0f };
	const gfloat                        down[3] = { 0.0f, -1.0f, 0.0f };
	guint                               i;

	g_assert_true (lrg_sculpt_component_start (clay, NULL));
	cube = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (clay)));
	g_assert_true (lrg_sculpt_component_dent (clay, top, down, 0.2f, 0.1f));
	bytes = lrg_sculpt_component_save (clay);
	g_assert_true (g_file_set_contents (path, g_bytes_get_data (bytes, NULL), (gssize) g_bytes_get_size (bytes), NULL));

	g_object_set (sculpt, "sculpt-path", path, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (sculpt));
	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, 0.05f);
	g_assert_null (lrg_sculpt_component_get_sculpt (sculpt));
	lrg_mesh_renderer_component_set_mesh_data (renderer, cube);
	lrg_world3d_step (world, 0.05f);
	g_assert_nonnull (lrg_sculpt_component_get_sculpt (sculpt));
	assert_same_shape (clay, sculpt);
	g_unlink (path);
	g_rmdir (dir);
}

/* A ball lies on a plate; when the plate is dented under it, it goes
 * down. */
static void
test_collider (void)
{
	g_autoptr(LrgWorld3D)              world = lrg_world3d_new ();
	g_autoptr(LrgDynamicsWorld)        physics = lrg_dynamics_world_new ();
	g_autoptr(LrgColliderComponent3D)  plate = lrg_collider_component3d_new (LRG_COLLIDER3D_MESH);
	g_autoptr(LrgEntity3D)             ball = lrg_entity3d_new ();
	g_autoptr(LrgColliderComponent3D)  round = lrg_collider_component3d_new_sphere (0.1f);
	g_autoptr(LrgRigidBodyComponent)   body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	const gfloat                       gravity[3] = { 0.0f, -9.8f, 0.0f };
	const gfloat                       middle[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                             middle_of_ball[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                       down[3] = { 0.0f, -1.0f, 0.0f };
	LrgEntity3D                       *entity;
	LrgSculptComponent                *clay = add_clay (world, LRG_PRIMITIVE_PLANE, NULL, &entity);
	gfloat                             at[3];
	guint                              i;

	g_assert_true (lrg_dynamics_world_set_gravity (physics, gravity, NULL));
	lrg_world3d_set_physics (world, physics);
	lrg_mesh_renderer_component_set_size (LRG_MESH_RENDERER_COMPONENT (
		lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)), 4.0f, 1.0f, 4.0f);
	g_assert_true (lrg_sculpt_component_start (clay, NULL));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (plate));
	lrg_entity3d_set_position_xyz (ball, 0.0f, 0.3f, 0.0f);
	lrg_entity3d_add_component (ball, LRG_COMPONENT (round));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	lrg_world3d_add_entity (world, ball);
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_entity3d_get_world_position (ball, at);
	g_assert_cmpfloat_with_epsilon (at[1], 0.1f, 0.03);

	g_object_set (clay, "collider-interval", 0.5f, NULL);
	g_assert_true (lrg_sculpt_component_dent (clay, middle, down, 1.0f, 0.4f));
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_entity3d_get_world_position (ball, at);
	g_assert_cmpfloat_with_epsilon (at[1], -0.3f, 0.05);

	/* by hand only */
	g_object_set (clay, "collider-interval", -1.0f, NULL);
	g_assert_true (lrg_sculpt_component_undo (clay));
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_entity3d_get_world_position (ball, at);
	g_assert_cmpfloat (at[1], <, -0.2f);
	/* the plate comes up through the ball, which would fall out below */
	lrg_entity3d_set_position_xyz (ball, 0.0f, 0.2f, 0.0f);
	lrg_sculpt_component_refresh_collider (clay);
	lrg_collider_component3d_rebuild (plate);
	for (i = 0; i < 60; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_entity3d_get_world_position (ball, at);
	g_assert_cmpfloat (at[1], >, 0.05f);

	/* made on another thread: the ball sinks once it is there */
	g_object_set (clay, "collider-interval", 0.0f, "collider-thread", TRUE, NULL);
	middle_of_ball[0] = at[0];
	middle_of_ball[2] = at[2];
	g_assert_true (lrg_sculpt_component_dent (clay, middle_of_ball, down, 1.0f, 0.4f));
	for (i = 0; i < 400 && at[1] > -0.2f; i++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		lrg_entity3d_get_world_position (ball, at);
		g_usleep (5000);
	}
	g_assert_cmpfloat (at[1], <=, -0.2f);
}

/* The height of the ground under the middle, as the physics have it. */
static gfloat
ground (LrgDynamicsWorld *physics)
{
	const gfloat  from[3] = { 0.0f, 5.0f, 0.0f };
	const gfloat  way[3] = { 0.0f, -10.0f, 0.0f };
	LrgRayHit     hit;

	if (!lrg_dynamics_world_raycast (physics, from, way, 1.0f, G_MAXUINT32, G_MAXUINT, &hit))
		return -100.0f;
	return from[1] + way[1] * hit.fraction;
}

/* A loaded game has the colliders of the shape in it, and without a sculpt
 * those of the plain mesh come back. */
static void
test_collider_loaded (void)
{
	g_autoptr(LrgWorld3D)              world = lrg_world3d_new ();
	g_autoptr(LrgDynamicsWorld)        physics = lrg_dynamics_world_new ();
	g_autoptr(LrgColliderComponent3D)  plate = lrg_collider_component3d_new (LRG_COLLIDER3D_MESH);
	g_autoptr(GBytes)                  saved = NULL;
	const gfloat                       down[3] = { 0.0f, -1.0f, 0.0f };
	g_autoptr(LrgWorld3D)              elsewhere = lrg_world3d_new ();
	const gfloat                       top[3] = { 0.0f, 0.5f, 0.0f };
	const LrgMeshData                 *cube;
	LrgEntity3D                       *entity;
	LrgSculptComponent                *clay;
	LrgSculptComponent                *other;
	guint                              i;

	/* somebody else's game */
	other = add_clay (elsewhere, LRG_PRIMITIVE_CUBE, NULL, NULL);
	g_assert_true (lrg_sculpt_component_start (other, NULL));
	cube = lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (other));
	clay = add_clay (world, LRG_PRIMITIVE_CUBE, cube, &entity);
	other = add_clay (elsewhere, LRG_PRIMITIVE_CUBE, cube, NULL);
	g_assert_true (lrg_sculpt_component_dent (other, top, down, 0.4f, 0.3f));
	saved = lrg_sculpt_component_save (other);

	lrg_world3d_set_physics (world, physics);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (plate));
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (ground (physics), 0.5f, 0.02f);

	g_assert_true (lrg_sculpt_component_load (clay, saved, NULL));
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (ground (physics), 0.2f, 0.02f);

	lrg_sculpt_component_set_sculpt (clay, NULL);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (ground (physics), 0.5f, 0.02f);
}

/* A built-in shape has no mesh for a collider, until it is a sculpt. */
static void
test_collider_primitive (void)
{
	g_autoptr(LrgWorld3D)              world = lrg_world3d_new ();
	g_autoptr(LrgDynamicsWorld)        physics = lrg_dynamics_world_new ();
	g_autoptr(LrgColliderComponent3D)  round = lrg_collider_component3d_new (LRG_COLLIDER3D_MESH);
	LrgEntity3D                       *entity;
	LrgSculptComponent                *clay = add_clay (world, LRG_PRIMITIVE_CUBE, NULL, &entity);
	guint                              i;

	lrg_world3d_set_physics (world, physics);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (round));
	for (i = 0; i < 5; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_true (lrg_sculpt_component_start (clay, NULL));
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (ground (physics), 0.5f, 0.02f);
}

/* The brush of a component, and lengths and places in the space of its
 * mesh. */
static void
test_brush_space (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgSculptSettings)  brush = lrg_sculpt_settings_new ();
	LrgEntity3D                  *entity;
	LrgSculptComponent           *clay = add_clay (world, LRG_PRIMITIVE_CUBE, NULL, &entity);
	const gfloat                  place[3] = { 3.0f, 0.0f, 0.0f };
	gfloat                        out[3];

	g_object_set (brush, "radius", 0.3f, NULL);
	lrg_sculpt_component_set_settings (clay, brush);
	g_assert_true (lrg_sculpt_component_get_settings (clay) == brush);
	g_assert_true (lrg_sculpt_component_start (clay, NULL));
	g_assert_true (lrg_mesh_sculpt_get_settings (lrg_sculpt_component_get_sculpt (clay)) == brush);

	lrg_entity3d_set_position_xyz (entity, 1.0f, 0.0f, 0.0f);
	lrg_entity3d_set_scale_xyz (entity, 4.0f, 4.0f, 4.0f);
	g_assert_true (lrg_sculpt_component_world_to_local (clay, place, FALSE, out));
	g_assert_cmpfloat_with_epsilon (out[0], 0.5f, 1e-5f);
	g_assert_true (lrg_sculpt_component_world_to_local (clay, place, TRUE, out));
	g_assert_cmpfloat_with_epsilon (out[0], 0.75f, 1e-5f);
	lrg_entity3d_set_scale_xyz (entity, 0.0f, 1.0f, 1.0f);
	g_assert_false (lrg_sculpt_component_world_to_local (clay, place, FALSE, out));
}

/* Components come and go in any order. */
static void
test_life (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	LrgEntity3D              *entity;
	LrgSculptComponent       *clay = add_clay (world, LRG_PRIMITIVE_TORUS, NULL, &entity);
	LrgMeshRendererComponent *renderer;
	g_autoptr(LrgMeshSculpt)  mine = NULL;
	g_autoptr(LrgRegistry)    registry = lrg_registry_new ();
	g_autoptr(GObject)        made = NULL;
	const gfloat              from[3] = { 0.0f, 5.0f, 0.0f };
	const gfloat              way[3] = { 0.075f, -1.0f, 0.0f };

	renderer = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT));
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (renderer));
	g_assert_true (lrg_sculpt_component_pick (clay, from, way, NULL));
	g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (renderer));
	/* turned off, the renderer has its own shape again */
	lrg_component_set_enabled (LRG_COMPONENT (clay), FALSE);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (renderer));
	lrg_component_set_enabled (LRG_COMPONENT (clay), TRUE);
	g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (renderer));
	mine = g_object_ref (lrg_sculpt_component_get_sculpt (clay));
	lrg_sculpt_component_set_sculpt (clay, NULL);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (renderer));
	lrg_sculpt_component_set_sculpt (clay, mine);
	g_assert_true (lrg_mesh_renderer_component_get_mesh_data (renderer) == lrg_mesh_sculpt_get_mesh (mine));
	lrg_entity3d_remove_component (entity, LRG_COMPONENT (renderer));
	lrg_world3d_step (world, 0.05f);
	g_assert_true (lrg_sculpt_component_pick (clay, from, way, NULL));

	/* by name, as a level makes it */
	lrg_registry_register_builtin (registry);
	made = lrg_registry_create (registry, "sculpt3d", NULL);
	g_assert_true (LRG_IS_SCULPT_COMPONENT (made));
}

/* ==========================================================================
 * On the GPU
 * ========================================================================== */

static gboolean
gpu_init (void)
{
	const gchar *display = g_getenv ("DISPLAY");

	if (display == NULL || *display == '\0' || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-sculpt-component");
	return IsWindowReady ();
}

static GrlImage *
draw (LrgWorld3DRenderer *renderer,
      LrgWorld3D         *world)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (SIZE, SIZE);
	g_autoptr(GrlTexture)       texture = NULL;
	g_autoptr(LrgCamera3D)      camera = lrg_camera3d_new ();

	lrg_camera3d_set_position_xyz (camera, 0.8f, 1.2f, 2.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, target, 0, 0));
	texture = grl_render_texture_get_texture (target);
	return grl_texture_to_image (texture);
}

/* Mean difference of two pictures, in steps of 255. */
static gdouble
difference (GrlImage *a,
            GrlImage *b)
{
	gsize         n = 0;
	gsize         m = 0;
	const guint8 *p = grl_image_get_pixels (a, &n);
	const guint8 *q = grl_image_get_pixels (b, &m);
	guint64       sum = 0;
	gsize         i;

	g_assert_cmpuint (n, ==, m);
	for (i = 0; i < n; i++)
		sum += (guint64) ABS ((gint) p[i] - (gint) q[i]);
	return (gdouble) sum / (gdouble) n;
}

static void
test_drawing (void)
{
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgWorld3D)         plain_world = lrg_world3d_new ();
	g_autoptr(GrlImage)           start = NULL;
	g_autoptr(GRand)              rand = g_rand_new_with_seed (4);
	LrgEntity3D                  *plain;
	LrgSculptComponent           *clay;
	LrgSculptSettings            *settings;
	guint64                       bytes[2];
	guint                         buffers[2];
	gdouble                       changed = 0.0;
	guint                         i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (xrun.sh)");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	clay = add_clay (world, LRG_PRIMITIVE_UV_SPHERE, NULL, &plain);
	lrg_mesh_renderer_component_set_color (LRG_MESH_RENDERER_COMPONENT (
		lrg_entity3d_get_component (plain, LRG_TYPE_MESH_RENDERER_COMPONENT)), 0.8f, 0.5f, 0.4f, 1.0f);
	g_object_set (lrg_entity3d_get_component (plain, LRG_TYPE_MESH_RENDERER_COMPONENT), "radius", 0.8f, NULL);
	g_assert_true (lrg_sculpt_component_start (clay, NULL));
	add_clay (plain_world, LRG_PRIMITIVE_CUBE, NULL, &plain);
	lrg_mesh_renderer_component_set_color (LRG_MESH_RENDERER_COMPONENT (
		lrg_entity3d_get_component (plain, LRG_TYPE_MESH_RENDERER_COMPONENT)), 0.8f, 0.5f, 0.4f, 1.0f);

	start = draw (renderer, world);
	settings = lrg_sculpt_component_get_settings (clay);
	for (i = 0; i < 12; i++)
	{
		g_autoptr(GrlImage) live = NULL;
		g_autoptr(GrlImage) fresh = NULL;
		const gfloat        eye[3] = { 0.8f, 1.2f, 2.0f };
		gfloat              way[3];
		gdouble             off;
		guint               k;

		g_object_set (settings, "brush", (gint[6]) { LRG_SCULPT_BRUSH_DRAW, LRG_SCULPT_BRUSH_CREASE,
		                                             LRG_SCULPT_BRUSH_PAINT, LRG_SCULPT_BRUSH_GRAB,
		                                             LRG_SCULPT_BRUSH_CLAY_STRIPS, LRG_SCULPT_BRUSH_SNAKE_HOOK }[i % 6],
		              "radius", 0.25f, "strength", 1.0f, "color-g", 0.1f, "color-b", 0.0f,
		              "detail", i >= 4 ? 0.02f : 0.0f, NULL);
		for (k = 0; k < 3; k++)
			way[k] = -eye[k] + (gfloat) g_rand_double_range (rand, -0.3, 0.3);
		g_assert_true (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
		for (k = 0; k < 8; k++)
		{
			way[0] += 0.04f;
			lrg_sculpt_component_continue_stroke (clay, eye, way, 1.0f);
			/* drawn in between, as a game does */
			if (k % 4 == 1)
			{
				g_autoptr(GrlImage) between = draw (renderer, world);

				g_assert_nonnull (between);
			}
		}
		lrg_sculpt_component_end_stroke (clay);
		if (i == 7)
			g_assert_true (lrg_sculpt_component_undo (clay));
		live = draw (renderer, world);
		lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (
			lrg_entity3d_get_component (plain, LRG_TYPE_MESH_RENDERER_COMPONENT)),
			lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (clay)));
		fresh = draw (renderer, plain_world);
		off = difference (live, fresh);
		changed = difference (live, start);
		g_test_message ("stroke %u: %.4f from a fresh one, %.2f from the start", i, off, changed);
		g_assert_cmpfloat (off, <, 0.05);
	}
	g_assert_cmpfloat (changed, >, 2.0);

	/* one small dab on a large mesh sends a little of it */
	{
		g_autoptr(LrgMeshData) large = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (
			lrg_sculpt_component_get_sculpt (clay)));
		g_autoptr(GrlImage)    first = NULL;
		g_autoptr(GrlImage)    second = NULL;
		const gfloat           eye[3] = { 0.8f, 1.2f, 2.0f };
		const gfloat           way[3] = { -0.8f, -1.2f, -2.0f };

		g_assert_true (lrg_mesh_data_subdivide (large, 2, FALSE, 180.0f, NULL));
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (large), >, 100000);
		clay = add_clay (world, LRG_PRIMITIVE_CUBE, large, NULL);
		g_object_set (lrg_sculpt_component_get_settings (clay), "radius", 0.05f, NULL);
		g_assert_true (lrg_sculpt_component_start (clay, NULL));
		first = draw (renderer, world);
		_lrg_sculpt_component_get_counts (clay, &bytes[0], &buffers[0]);
		g_assert_true (lrg_sculpt_component_begin_stroke (clay, eye, way, 1.0f));
		lrg_sculpt_component_end_stroke (clay);
		second = draw (renderer, world);
		_lrg_sculpt_component_get_counts (clay, &bytes[1], &buffers[1]);
		g_test_message ("%u vertices: %" G_GUINT64_FORMAT " bytes in %u buffers at first, %" G_GUINT64_FORMAT
		                " for a dab", lrg_mesh_data_get_n_vertices (large), bytes[0], buffers[0], bytes[1] - bytes[0]);
		g_assert_cmpuint (buffers[0], ==, buffers[1]);
		g_assert_cmpuint (bytes[1], >, bytes[0]);
		g_assert_cmpuint (bytes[1] - bytes[0], <, bytes[0] / 20);
	}
	lrg_world3d_renderer_release (renderer);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();

	g_test_add_func ("/sculpt-component/strokes", test_strokes);
	g_test_add_func ("/sculpt-component/cancel", test_cancel);
	g_test_add_func ("/sculpt-component/saved-game", test_saved_game);
	g_test_add_func ("/sculpt-component/late-model", test_late_model);
	g_test_add_func ("/sculpt-component/collider", test_collider);
	g_test_add_func ("/sculpt-component/collider-loaded", test_collider_loaded);
	g_test_add_func ("/sculpt-component/collider-primitive", test_collider_primitive);
	g_test_add_func ("/sculpt-component/brush-space", test_brush_space);
	g_test_add_func ("/sculpt-component/life", test_life);
	g_test_add_func ("/sculpt-component/drawing", test_drawing);

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
