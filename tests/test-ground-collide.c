/* test-ground-collide.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Heightfields that change where they are: beside new ones, and under bodies.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define N (33u)

static LrgPhysicsShape *
field (const gfloat *heights)
{
	g_autoptr(GError) error = NULL;
	LrgPhysicsShape  *shape = lrg_physics_shape_new_heightfield (heights, N * N, N, N, 0.1f, 2.0f, 0.1f, &error);

	g_assert_no_error (error);
	return shape;
}

static void
same (LrgPhysicsShape *a,
      LrgPhysicsShape *b)
{
	gfloat low[2][3];
	gfloat high[2][3];
	guint  i;

	lrg_physics_shape_get_local_bounds (a, low[0], high[0]);
	lrg_physics_shape_get_local_bounds (b, low[1], high[1]);
	g_assert_cmpmem (low[0], sizeof low[0], low[1], sizeof low[1]);
	g_assert_cmpmem (high[0], sizeof high[0], high[1], sizeof high[1]);
	for (i = 0; i < lrg_physics_shape_get_triangle_count (a); i++)
	{
		gfloat   v[2][9];
		guint    edges[2] = { 0, 0 };
		gboolean there = lrg_physics_shape_get_triangle (a, i, v[0], NULL, NULL, &edges[0]);

		g_assert_cmpint (there, ==, lrg_physics_shape_get_triangle (b, i, v[1], NULL, NULL, &edges[1]));
		if (!there)
			continue;
		g_assert_cmpmem (v[0], sizeof v[0], v[1], sizeof v[1]);
		g_assert_cmpuint (edges[0], ==, edges[1]);
	}
}

/* After any changes, holes too, it is what a new one with the same heights is. */
static void
test_same (void)
{
	g_autoptr(GRand)           random = g_rand_new_with_seed (5);
	g_autoptr(LrgPhysicsShape) shape = NULL;
	gfloat heights[N * N] = { 0.0f };
	guint  i;

	shape = field (heights);
	for (i = 0; i < 300u; i++)
	{
		g_autoptr(LrgPhysicsShape) fresh = NULL;
		g_autoptr(GError)          error = NULL;
		const guint x = (guint) g_rand_int_range (random, 0, N);
		const guint z = (guint) g_rand_int_range (random, 0, N);
		const guint n_x = (guint) g_rand_int_range (random, 1, (gint32) (N - x) + 1);
		const guint n_z = (guint) g_rand_int_range (random, 1, (gint32) (N - z) + 1);
		g_autofree gfloat *part = g_new (gfloat, n_x * n_z);
		guint k;

		for (k = 0; k < n_x * n_z; k++)
		{
			part[k] = g_rand_int_range (random, 0, 40) == 0 ? LRG_PHYSICS_HEIGHTFIELD_HOLE : (gfloat) g_rand_double_range (random, -0.1, 0.1);
			heights[(z + k / n_x) * N + x + k % n_x] = part[k];
		}
		g_assert_true (lrg_physics_shape_heightfield_set_heights (shape, x, z, n_x, n_z, part, n_x * n_z, &error));
		g_assert_no_error (error);
		fresh = field (heights);
		same (shape, fresh);
	}
}

static void
test_errors (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)  ball = lrg_physics_shape_new_sphere (0.2f);
	g_autoptr(LrgPhysicsShape)  shape = NULL;
	g_autoptr(LrgPhysicsShape)  fresh = NULL;
	const gfloat at[3] = { 0.0f, 5.0f, 0.0f };
	const gfloat good[2] = { 1.0f, 1.0f };
	const gfloat bad[2] = { 1.0f, NAN };
	gfloat heights[N * N] = { 0.0f };
	guint  id;
	guint  i;

	shape = field (heights);
	fresh = field (heights);
	for (i = 0; i < 6u; i++)
	{
		g_autoptr(GError) error = NULL;
		gboolean ok = TRUE;

		switch (i)
		{
			case 0: ok = lrg_physics_shape_heightfield_set_heights (ball, 0, 0, 2, 1, good, 2, &error); break;
			case 1: ok = lrg_physics_shape_heightfield_set_heights (shape, N - 1u, 0, 2, 1, good, 2, &error); break;
			case 2: ok = lrg_physics_shape_heightfield_set_heights (shape, 0, 0, 2, 2, good, 2, &error); break;
			case 3: ok = lrg_physics_shape_heightfield_set_heights (shape, 0, 0, 2, 1, bad, 2, &error); break;
			case 4: ok = lrg_physics_shape_heightfield_set_heights (shape, G_MAXUINT, 0, 2, 1, good, 2, &error); break;
			default: ok = lrg_physics_shape_heightfield_set_heights (shape, 0, 0, 0, 0, good, 0, &error); break;
		}
		g_assert_false (ok);
		g_assert_error (error, LRG_PHYSICS_SHAPE_ERROR, LRG_PHYSICS_SHAPE_ERROR_INVALID);
	}
	same (shape, fresh);
	g_assert_true (lrg_dynamics_world_add_body (world, ball, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, at, NULL, &id, NULL));
	{
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_dynamics_world_set_heights (world, id, 0, 0, 2, 1, good, 2, &error));
		g_assert_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_STATE);
		g_clear_error (&error);
		g_assert_false (lrg_dynamics_world_set_heights (world, id + 77u, 0, 0, 2, 1, good, 2, &error));
		g_assert_nonnull (error);
	}
}

static void
count (LrgDynamicsWorld *world,
       guint             a,
       guint             b,
       gpointer          user_data)
{
	(*(guint *) user_data)++;
}

typedef struct
{
	LrgDynamicsWorld *world;
	guint             ground;
	guint             box;
} Scene;

/* A box of 100 kg on the middle of a field whose corner is at -1.6, -1.6 */
static void
scene_init (Scene *scene)
{
	g_autoptr(LrgPhysicsShape) shape = NULL;
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.25f, 0.25f, 0.25f);
	const gfloat gravity[3] = { 0.0f, -9.81f, 0.0f };
	const gfloat corner[3] = { -1.6f, 0.0f, -1.6f };
	const gfloat at[3] = { 0.0f, 0.26f, 0.0f };
	gfloat heights[N * N] = { 0.0f };

	g_assert_nonnull (box);
	shape = field (heights);
	scene->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (scene->world, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_body (scene->world, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, corner, NULL, &scene->ground, NULL));
	g_assert_true (lrg_dynamics_world_add_body (scene->world, box, LRG_DYNAMICS_BODY_DYNAMIC, 100.0f, at, NULL, &scene->box, NULL));
}

static void
run (Scene *scene,
     guint  steps)
{
	guint i;

	for (i = 0; i < steps; i++)
		g_assert_true (lrg_dynamics_world_step (scene->world, 1.0f / 60.0f, NULL, NULL));
}

static void
level (Scene  *scene,
       gfloat  height)
{
	gfloat heights[N * N];
	guint  i;

	for (i = 0; i < N * N; i++)
		heights[i] = height / 2.0f;
	g_assert_true (lrg_dynamics_world_set_heights (scene->world, scene->ground, 0, 0, N, N, heights, N * N, NULL));
}

/* Work beside a box that stands there is nothing to it: it is where it would be without,
 * to the bit, and its contact never ends. */
static void
test_contacts_stay (void)
{
	Scene  scenes[2];
	gfloat at[2][3];
	gfloat low[3 * N];
	guint  parted = 0;
	guint  i;

	for (i = 0; i < 2u; i++)
	{
		scene_init (&scenes[i]);
		/* it never sleeps, or there would be nothing to see */
		g_assert_true (lrg_dynamics_world_set_sleep (scenes[i].world, 0.0f, 1000000u, NULL));
		run (&scenes[i], 30);
	}
	g_signal_connect (scenes[0].world, "contact-removed", G_CALLBACK (count), &parted);
	for (i = 1; i <= 60u; i++)
	{
		guint k;

		for (k = 0; k < G_N_ELEMENTS (low); k++)
			low[k] = -0.002f * (gfloat) i;
		g_assert_true (lrg_dynamics_world_set_heights (scenes[0].world, scenes[0].ground, 0, 0, N, 3, low, G_N_ELEMENTS (low), NULL));
		run (&scenes[0], 1);
		run (&scenes[1], 1);
	}
	g_assert_cmpuint (parted, ==, 0);
	for (i = 0; i < 2u; i++)
	{
		g_assert_true (lrg_dynamics_world_get_position (scenes[i].world, scenes[i].box, at[i], NULL));
		g_object_unref (scenes[i].world);
	}
	g_assert_cmpmem (at[0], sizeof at[0], at[1], sizeof at[1]);
}

/* Ground that sinks by a millimetre a step takes the box with it: it neither hops nor
 * wanders, and is never more than 3 mm off. */
static void
test_sinks (void)
{
	Scene  scene;
	gfloat at[3];
	gfloat was;
	guint  i;

	scene_init (&scene);
	run (&scene, 30);
	g_assert_true (lrg_dynamics_world_get_position (scene.world, scene.box, at, NULL));
	was = at[1];
	for (i = 1; i <= 60u; i++)
	{
		level (&scene, -0.001f * (gfloat) i);
		run (&scene, 1);
		g_assert_true (lrg_dynamics_world_get_position (scene.world, scene.box, at, NULL));
		g_assert_cmpfloat (at[1], <=, was + 0.0005f);
		g_assert_cmpfloat_with_epsilon (at[1], 0.25f - 0.001f * (gfloat) i, 0.003f);
		was = at[1];
	}
	g_assert_cmpfloat_with_epsilon (at[0], 0.0f, 0.006f);
	g_assert_cmpfloat_with_epsilon (at[2], 0.0f, 0.006f);
	g_object_unref (scene.world);
}

/* A box of half a metre on cells of 10 cm: more than a hundred points of contact. It stands
 * on all of its face, as deep as on one big cell, and lies still. */
static void
test_fine (void)
{
	Scene  scene;
	gfloat at[3];
	gfloat was[3];
	guint  i;

	scene_init (&scene);
	run (&scene, 60);
	g_assert_true (lrg_dynamics_world_get_position (scene.world, scene.box, was, NULL));
	g_assert_cmpfloat_with_epsilon (was[1], 0.25f, 0.002f);
	for (i = 0; i < 60u; i++)
	{
		run (&scene, 1);
		g_assert_true (lrg_dynamics_world_get_position (scene.world, scene.box, at, NULL));
		g_assert_cmpfloat_with_epsilon (at[0], was[0], 1e-4f);
		g_assert_cmpfloat_with_epsilon (at[1], was[1], 1e-4f);
		g_assert_cmpfloat_with_epsilon (at[2], was[2], 1e-4f);
	}
	g_object_unref (scene.world);
}

/* What sleeps falls when a hole is dug below it, and sleeps on when it is dug elsewhere. */
static void
test_wakes (void)
{
	Scene    scene;
	gfloat   low[8 * 8];
	gfloat   at[3];
	gboolean sleeping = FALSE;
	guint    i;

	for (i = 0; i < G_N_ELEMENTS (low); i++)
		low[i] = -0.25f;
	scene_init (&scene);
	for (i = 0; i < 600u && !sleeping; i++)
	{
		run (&scene, 1);
		g_assert_true (lrg_dynamics_world_get_sleeping (scene.world, scene.box, &sleeping, NULL));
	}
	g_assert_true (sleeping);
	g_assert_true (lrg_dynamics_world_set_heights (scene.world, scene.ground, 0, 0, 4, 4, low, 16, NULL));
	g_assert_true (lrg_dynamics_world_get_sleeping (scene.world, scene.box, &sleeping, NULL));
	g_assert_true (sleeping);
	g_assert_true (lrg_dynamics_world_set_heights (scene.world, scene.ground, 12, 12, 8, 8, low, 64, NULL));
	g_assert_true (lrg_dynamics_world_get_sleeping (scene.world, scene.box, &sleeping, NULL));
	g_assert_false (sleeping);
	run (&scene, 120);
	g_assert_true (lrg_dynamics_world_get_position (scene.world, scene.box, at, NULL));
	g_assert_cmpfloat_with_epsilon (at[1], 0.25f - 0.5f, 0.03f);
	g_object_unref (scene.world);
}

/* No ray passes through a corner, an edge, or the rim of two that lie side by side. */
static void
test_rays (void)
{
	const gfloat               cell = 0.1f;
	const gfloat               down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat               turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autofree gfloat         *heights = g_new (gfloat, 65 * 65);
	guint                      side, i, k, missed = 0;

	for (side = 0; side < 2; side++)
	{
		const gfloat               place[3] = { -10.0f + 6.4f * side, 0.0f, 3.2f };
		g_autoptr(LrgPhysicsShape) shape = NULL;
		guint                      body;

		for (k = 0; k < 65; k++)
			for (i = 0; i < 65; i++)
				heights[k * 65 + i] = 0.2f * sinf (0.4f * (i + 64 * side)) * cosf (0.3f * k);
		shape = lrg_physics_shape_new_heightfield (heights, 65 * 65, 65, 65, cell, 1.0f, cell, NULL);
		g_assert_nonnull (shape);
		g_assert_true (lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, place, turn, &body, NULL));
	}
	for (k = 0; k <= 64; k++)
		for (i = 0; i <= 128; i++)
		{
			const gfloat from[3] = { (gfloat) (-10.0 + 0.1 * i), 5.0f, (gfloat) (3.2 + 0.1 * k) };
			const gfloat high = 0.2f * sinf (0.4f * i) * cosf (0.3f * k);
			LrgRayHit    hit;

			if (!lrg_dynamics_world_raycast (world, from, down, 10.0f, 0xffffffffu, G_MAXUINT, &hit))
				missed++;
			else
				g_assert_cmpfloat_with_epsilon (hit.point[1], high, 1e-4f);
		}
	g_assert_cmpuint (missed, ==, 0);
}

/* A long box over heaps and cuts, on them and deep in them: the ground pushes it up and out
 * and never down, and never by more than the ground stands above its underside. */
static void
test_out_and_up (void)
{
	g_autoptr(GRand)           random = g_rand_new_with_seed (11);
	g_autoptr(LrgPhysicsShape) box = NULL;
	g_autoptr(GArray)          contacts = g_array_new (FALSE, FALSE, sizeof (LrgContactManifold));
	const gfloat               there[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	gfloat                     place[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	gdouble                    deepest = 0.0;
	guint                      round, i, k, met = 0;

	box = lrg_physics_shape_new_box (1.0f, 0.2f, 0.6f);
	for (round = 0; round < 400; round++)
	{
		g_autoptr(LrgPhysicsShape) ground = NULL;
		gfloat                     heights[N * N];
		gfloat                     at[3];
		gfloat                     most = 0.0f;
		const guint                kind = round % 3;

		for (i = 0; i < N * N; i++)
		{
			const gfloat x = 0.1f * (gfloat) (i % N) - 1.6f;

			/* heaps of all sizes, a cut with a wall, a slope with grains on it */
			heights[i] = kind == 0 ? (gfloat) g_rand_double_range (random, 0.0, 0.3)
			           : kind == 1 ? (x > 0.35f ? 0.4f : 0.0f) + (gfloat) g_rand_double_range (random, 0.0, 0.02)
			                       : 0.15f * x + (gfloat) g_rand_double_range (random, 0.0, 0.04);
		}
		at[0] = (gfloat) g_rand_double_range (random, -0.3, 0.3);
		/* its top is always out of the ground: what is all below it stays there */
		at[1] = (gfloat) g_rand_double_range (random, 0.25, 0.65);
		at[2] = (gfloat) g_rand_double_range (random, -0.3, 0.3);
		for (i = 0; i < N * N; i++)
			if (fabsf (2.0f * 0.1f * (gfloat) (i % N) - 3.2f - 2.0f * at[0]) < 2.0f * 1.2f && fabsf (0.1f * (gfloat) (i / N) - 1.6f - at[2]) < 0.8f)
				most = MAX (most, heights[i]);
		ground = lrg_physics_shape_new_heightfield (heights, N * N, N, N, 0.1f, 1.0f, 0.1f, NULL);
		g_array_set_size (contacts, 0);
		memcpy (&place[12], at, sizeof at);
		(void) lrg_collide_shapes_all (box, place, ground, there, 0.02f, contacts);
		for (i = 0; i < contacts->len; i++)
		{
			const LrgContactManifold *m = &g_array_index (contacts, LrgContactManifold, i);

			met++;
			g_assert_cmpfloat (m->normal[1], <=, 1e-4f);
			for (k = 0; k < m->n_points; k++)
			{
				deepest = MAX (deepest, (gdouble) m->depths[k]);
				/* so far it has to go up along a slanted normal */
				g_assert_cmpfloat (-m->normal[1] * m->depths[k], <=, MAX (most - (at[1] - 0.2f), 0.0f) + 0.02f);
			}
		}
	}
	g_test_message ("%u manifolds, the deepest %.3f m", met, deepest);
	g_assert_cmpuint (met, >, 400u);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ground-collide/same", test_same);
	g_test_add_func ("/ground-collide/errors", test_errors);
	g_test_add_func ("/ground-collide/contacts-stay", test_contacts_stay);
	g_test_add_func ("/ground-collide/sinks", test_sinks);
	g_test_add_func ("/ground-collide/fine", test_fine);
	g_test_add_func ("/ground-collide/wakes", test_wakes);
	g_test_add_func ("/ground-collide/rays", test_rays);
	g_test_add_func ("/ground-collide/out-and-up", test_out_and_up);
	return g_test_run ();
}
