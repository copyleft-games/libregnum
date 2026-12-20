/* test-voxel-physics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel collision and destruction: collision surfaces (counts, merging,
 * chunk borders, non-collidable blocks, winding), the collider (ray
 * casts, edits, unloads, character controllers, static dynamics
 * bodies; the default mode before and after a replication snapshot), the grid AABB mover (falls, walls, steps, ceilings, scale,
 * double precision one million blocks out), carving, island detection and falling voxel bodies.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	LrgVoxelWorld *world;
	guint16        stone;
	guint16        water;
} Fixture;

static void
fixture_init (Fixture *f)
{
	LrgVoxelBlockRegistry *reg;

	f->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (f->world);
	f->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	f->water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, f->water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, f->water, FALSE);
}

static void
fixture_clear (Fixture *f)
{
	g_clear_object (&f->world);
}

/* floor:
 * A stone slab over x, z in [x0, x1) at y = 0 (top face at y = 1). */
static void
floor_slab (Fixture *f,
            gint     x0,
            gint     x1,
            gint     z0,
            gint     z1)
{
	gint x;
	gint z;

	lrg_voxel_world_begin_batch (f->world);
	for (z = z0; z < z1; z++)
		for (x = x0; x < x1; x++)
			lrg_voxel_world_set_voxel (f->world, x, 0, z, f->stone);
	lrg_voxel_world_end_batch (f->world);
}

/* ==========================================================================
 * Collision surfaces
 * ========================================================================== */

static void
test_triangles_counts (void)
{
	Fixture f;
	g_autoptr(GArray) t = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint i;

	fixture_init (&f);
	/* one voxel: six faces, twelve triangles, every normal outward */
	lrg_voxel_world_set_voxel (f.world, 5, 5, 5, f.stone);
	g_assert_cmpuint (lrg_voxel_world_build_collision_triangles (f.world, 0, 0, 0, FALSE, t), ==, 12);
	for (i = 0; i < t->len; i += 9)
	{
		gfloat *v = &g_array_index (t, gfloat, i);
		gfloat  e0[3] = { v[3] - v[0], v[4] - v[1], v[5] - v[2] };
		gfloat  e1[3] = { v[6] - v[0], v[7] - v[1], v[8] - v[2] };
		gfloat  n[3] = { e0[1] * e1[2] - e0[2] * e1[1], e0[2] * e1[0] - e0[0] * e1[2], e0[0] * e1[1] - e0[1] * e1[0] };
		gfloat  c[3] = { (v[0] + v[3] + v[6]) / 3.0f - 5.5f, (v[1] + v[4] + v[7]) / 3.0f - 5.5f,
		                 (v[2] + v[5] + v[8]) / 3.0f - 5.5f };

		g_assert_cmpfloat (n[0] * c[0] + n[1] * c[1] + n[2] * c[2], >, 0.0f);
	}

	/* a bar merges into six rectangles */
	g_array_set_size (t, 0);
	lrg_voxel_world_set_voxel (f.world, 6, 5, 5, f.stone);
	lrg_voxel_world_set_voxel (f.world, 7, 5, 5, f.stone);
	g_assert_cmpuint (lrg_voxel_world_build_collision_triangles (f.world, 0, 0, 0, FALSE, t), ==, 12);

	/* water neither collides nor hides stone's faces */
	g_array_set_size (t, 0);
	lrg_voxel_world_set_voxel (f.world, 8, 5, 5, f.water);
	g_assert_cmpuint (lrg_voxel_world_build_collision_triangles (f.world, 0, 0, 0, FALSE, t), ==, 12);

	/* an absent chunk has nothing */
	g_assert_cmpuint (lrg_voxel_world_build_collision_triangles (f.world, 9, 9, 9, FALSE, t), ==, 0);
	fixture_clear (&f);
}

static void
test_triangles_borders (void)
{
	Fixture f;
	g_autoptr(GArray) a = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) b = g_array_new (FALSE, FALSE, sizeof (gfloat));
	gfloat s;

	fixture_init (&f);
	lrg_voxel_world_set_voxel_size (f.world, 0.5f);
	/* two voxels touching across the x = 32 chunk border */
	lrg_voxel_world_set_voxel (f.world, 31, 3, 3, f.stone);
	lrg_voxel_world_set_voxel (f.world, 32, 3, 3, f.stone);
	/* each chunk keeps its own five faces; the shared one is gone */
	g_assert_cmpuint (lrg_voxel_world_build_collision_triangles (f.world, 0, 0, 0, FALSE, a), ==, 10);
	g_assert_cmpuint (lrg_voxel_world_build_collision_triangles (f.world, 1, 0, 0, TRUE, b), ==, 10);
	/* world units scale; local output is relative to the chunk corner */
	s = 0.0f;
	{
		guint i;

		for (i = 0; i < a->len; i += 3)
			s = MAX (s, g_array_index (a, gfloat, i));
		g_assert_cmpfloat_with_epsilon (s, 16.0f, 1e-5);
		s = G_MAXFLOAT;
		for (i = 0; i < b->len; i += 3)
			s = MIN (s, g_array_index (b, gfloat, i));
		g_assert_cmpfloat_with_epsilon (s, 0.0f, 1e-5);
	}
	fixture_clear (&f);
}

/* ==========================================================================
 * Collider
 * ========================================================================== */

/* ray_down:
 * Height hit by a ray straight down at (x, z), or -1. */
static gfloat
ray_down (LrgVoxelCollider *c,
          gfloat            x,
          gfloat            z)
{
	gfloat          o[3] = { x, 50.0f, z };
	gfloat          d[3] = { 0.0f, -1.0f, 0.0f };
	LrgCollisionHit hit;

	if (!lrg_collision_mesh_raycast (lrg_voxel_collider_get_mesh (c), o, d, 100.0f, &hit))
		return -1.0f;
	return hit.position[1];
}

static void
test_collider (void)
{
	Fixture f;
	g_autoptr(LrgVoxelCollider) c = NULL;

	fixture_init (&f);
	floor_slab (&f, 0, 40, 0, 16);
	c = lrg_voxel_collider_new (f.world);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	g_assert_cmpuint (lrg_voxel_collider_update (c, 0), >=, 2);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 2);
	g_assert_cmpuint (lrg_voxel_collider_get_triangle_count (c), >, 0);
	g_assert_true (lrg_voxel_collider_get_world (c) == f.world);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 8.5f, 8.5f), 1.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 35.5f, 8.5f), 1.0f, 1e-4);

	/* an edit is seen after the next update */
	lrg_voxel_world_set_voxel (f.world, 8, 1, 8, f.stone);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	lrg_voxel_collider_update (c, 0);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 8.5f, 8.5f), 2.0f, 1e-4);

	/* budgets: one chunk at a time */
	lrg_voxel_world_set_voxel (f.world, 33, 1, 3, f.stone);
	g_assert_cmpuint (lrg_voxel_collider_update (c, 1), ==, 1);

	/* unloading drops the chunk's geometry */
	lrg_voxel_collider_update (c, 0);
	lrg_voxel_world_remove_chunk (f.world, 1, 0, 0);
	lrg_voxel_collider_update (c, 0);
	g_assert_cmpfloat (ray_down (c, 35.5f, 8.5f), <, 0.0f);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 1);
	lrg_voxel_collider_rebuild_all (c);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 1);
	g_clear_object (&c);
	fixture_clear (&f);
}

static void
test_collider_character_controller (void)
{
	Fixture f;
	g_autoptr(LrgVoxelCollider)       c = NULL;
	g_autoptr(LrgCharacterController) cc = lrg_character_controller_new (0.3f, 1.8f);
	LrgCharacterMove move;
	gfloat feet[3] = { 4.5f, 1.0f, 4.5f };
	gfloat walk[3] = { 0.25f, 0.0f, 0.0f };
	gint   i;
	gint   y;

	fixture_init (&f);
	floor_slab (&f, 0, 30, 0, 10);
	/* a one-voxel step at x = 8 and a three-voxel wall at x = 14 */
	for (i = 0; i < 10; i++)
	{
		gint x;

		for (x = 8; x < 30; x++)
			lrg_voxel_world_set_voxel (f.world, x, 1, i, f.stone);
		for (y = 2; y < 5; y++)
			lrg_voxel_world_set_voxel (f.world, 14, y, i, f.stone);
	}
	c = lrg_voxel_collider_new (f.world);
	lrg_voxel_collider_update (c, 0);
	lrg_character_controller_set_world (cc, lrg_voxel_collider_get_mesh (c));
	lrg_character_controller_set_step_height (cc, 1.05f);

	/* walk +x: climb the step, stop at the wall */
	for (i = 0; i < 80; i++)
	{
		lrg_character_controller_move (cc, feet, walk, TRUE, &move);
		memcpy (feet, move.position, sizeof feet);
	}
	g_assert_cmpfloat_with_epsilon (feet[1], 2.0f, 0.05f);
	g_assert_cmpfloat (feet[0], <, 14.0f - 0.29f);
	g_assert_cmpfloat (feet[0], >, 13.0f);
	g_assert_true (move.grounded);
	g_clear_object (&c);
	fixture_clear (&f);
}

static void
test_collider_dynamics (void)
{
	Fixture f;
	g_autoptr(LrgVoxelCollider)  c = NULL;
	g_autoptr(LrgDynamicsWorld)  dyn = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)   box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	gfloat g[3] = { 0.0f, -9.81f, 0.0f };
	gfloat at[3] = { 5.0f, 6.0f, 5.0f };
	gfloat p[3];
	guint  body;
	gint   i;

	fixture_init (&f);
	floor_slab (&f, 0, 12, 0, 12);
	c = lrg_voxel_collider_new (f.world);
	lrg_dynamics_world_set_gravity (dyn, g, NULL);
	lrg_voxel_collider_set_dynamics (c, dyn);
	g_assert_true (lrg_voxel_collider_get_dynamics (c) == dyn);
	lrg_voxel_collider_update (c, 0);
	g_assert_true (lrg_dynamics_world_add_body (dyn, box, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, at, NULL, &body, NULL));
	for (i = 0; i < 240; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	lrg_dynamics_world_get_position (dyn, body, p, NULL);
	/* resting on the slab's top (y = 1), half a metre up */
	g_assert_cmpfloat_with_epsilon (p[1], 1.5f, 0.05f);

	/* taking the collider out of the world removes its bodies */
	lrg_voxel_collider_set_dynamics (c, NULL);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 1);
	g_clear_object (&c);
	fixture_clear (&f);
}

/* same_ids:
 * Whether two lists of dynamics body ids are the same bodies. */
static gboolean
same_ids (GArray *a,
          GArray *b)
{
	return a->len == b->len && (a->len == 0 || memcmp (a->data, b->data, (gsize) a->len * sizeof (guint)) == 0);
}

static void
count_notify (GObject    *object,
              GParamSpec *pspec,
              gpointer    user_data)
{
	(*(guint *) user_data)++;
}

/* Immediate mode (0.24): a change is collision by the time the edit
 * returns, without update() and without a budget; and a chunk's body is
 * replaced exactly when its triangles changed, so what rests on the
 * voxels is not woken by a notification that changes nothing. */
static void
test_collider_immediate (void)
{
	Fixture f;
	g_autoptr(LrgVoxelCollider)  c = NULL;
	g_autoptr(LrgDynamicsWorld)  dyn = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)   box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(GArray)            before = NULL;
	g_autoptr(GArray)            after = NULL;
	gfloat    g[3] = { 0.0f, -9.81f, 0.0f };
	gfloat    at[3] = { 5.0f, 2.0f, 5.0f };
	gboolean  flag = TRUE;
	gboolean  asleep = FALSE;
	guint     notified = 0;
	guint     body;
	guint     triangles;
	gint      i;

	fixture_init (&f);
	floor_slab (&f, 0, 40, 0, 16);
	c = lrg_voxel_collider_new (f.world);
	lrg_dynamics_world_set_gravity (dyn, g, NULL);

	/* off by default; the property and the functions are one thing */
	g_assert_false (lrg_voxel_collider_get_immediate (c));
	g_object_get (c, "immediate", &flag, NULL);
	g_assert_false (flag);
	g_signal_connect (c, "notify::immediate", G_CALLBACK (count_notify), &notified);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	/* turning it on builds what waits */
	lrg_voxel_collider_set_immediate (c, TRUE);
	g_assert_cmpuint (notified, ==, 1);
	lrg_voxel_collider_set_immediate (c, TRUE);
	g_assert_cmpuint (notified, ==, 1);
	g_assert_true (lrg_voxel_collider_get_immediate (c));
	g_object_get (c, "immediate", &flag, NULL);
	g_assert_true (flag);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 2);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 8.5f, 8.5f), 1.0f, 1e-4);
	g_assert_cmpuint (lrg_voxel_collider_update (c, 0), ==, 0);

	/* a dynamics world: its bodies are there at once too */
	lrg_voxel_collider_set_dynamics (c, dyn);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 2);

	/* an edit is collision when set_voxel() returns */
	lrg_voxel_world_set_voxel (f.world, 8, 1, 8, f.stone);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	g_assert_cmpfloat_with_epsilon (ray_down (c, 8.5f, 8.5f), 2.0f, 1e-4);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 2);

	/* a box comes to rest and falls asleep on chunk 0 */
	g_assert_true (lrg_dynamics_world_add_body (dyn, box, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, at, NULL, &body, NULL));
	for (i = 0; i < 600 && !asleep; i++)
	{
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
		g_assert_true (lrg_dynamics_world_get_sleeping (dyn, body, &asleep, NULL));
	}
	g_assert_true (asleep);
	before = lrg_dynamics_world_get_body_ids (dyn);
	triangles = lrg_voxel_collider_get_triangle_count (c);

	/* reports that change no triangle leave every body alone and the box
	 * asleep: a chunk marked dirty (what the lighting does), a voxel that
	 * is written as it is, an edit that touches only the other chunk and
	 * reports this one as its neighbour, a non-collidable block */
	lrg_voxel_world_mark_dirty (f.world, 0, 0, 0);
	lrg_voxel_world_set_voxel (f.world, 3, 0, 3, f.stone);
	lrg_voxel_world_set_voxel (f.world, 20, 5, 8, f.water);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	g_assert_cmpuint (lrg_voxel_collider_get_triangle_count (c), ==, triangles);
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_true (same_ids (before, after));
	g_assert_true (lrg_dynamics_world_get_sleeping (dyn, body, &asleep, NULL));
	g_assert_true (asleep);
	g_clear_pointer (&after, g_array_unref);

	/* an edit of the other chunk, away from the border, replaces that
	 * chunk's body and no other: the box sleeps on */
	lrg_voxel_world_set_voxel (f.world, 36, 1, 8, f.stone);
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_false (same_ids (before, after));
	g_assert_cmpuint (after->len, ==, before->len);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 36.5f, 8.5f), 2.0f, 1e-4);
	g_assert_true (lrg_dynamics_world_get_sleeping (dyn, body, &asleep, NULL));
	g_assert_true (asleep);
	g_clear_pointer (&after, g_array_unref);
	g_clear_pointer (&before, g_array_unref);

	/* an edit of the chunk it lies on replaces that body: it wakes */
	lrg_voxel_world_set_voxel (f.world, 12, 1, 12, f.stone);
	g_assert_true (lrg_dynamics_world_get_sleeping (dyn, body, &asleep, NULL));
	g_assert_false (asleep);

	/* a batch over both chunks and a new one: all there when it ends,
	 * nothing while it is open */
	lrg_voxel_world_begin_batch (f.world);
	lrg_voxel_world_set_voxel (f.world, 2, 1, 2, f.stone);
	lrg_voxel_world_set_voxel (f.world, 34, 1, 2, f.stone);
	lrg_voxel_world_set_voxel (f.world, 70, 0, 2, f.stone);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 2.5f, 2.5f), 1.0f, 1e-4);
	lrg_voxel_world_end_batch (f.world);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	g_assert_cmpfloat_with_epsilon (ray_down (c, 2.5f, 2.5f), 2.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 34.5f, 2.5f), 2.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 70.5f, 2.5f), 1.0f, 1e-4);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 3);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 4);

	/* unloading a chunk drops its geometry and its body at once; a chunk
	 * put there again (another object, whose revisions start anew) is
	 * collision at once */
	{
		g_autoptr(LrgVoxelChunk) chunk = g_object_ref (lrg_voxel_world_get_chunk (f.world, 1, 0, 0));
		g_autoptr(LrgVoxelChunk) copy = lrg_voxel_chunk_copy (chunk);

		g_assert_true (lrg_voxel_world_remove_chunk (f.world, 1, 0, 0));
		g_assert_true (lrg_voxel_collider_is_idle (c));
		g_assert_cmpfloat (ray_down (c, 35.5f, 8.5f), <, 0.0f);
		g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 2);
		g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 3);
		lrg_voxel_chunk_set (copy, 3, 1, 8, f.stone);
		g_assert_true (lrg_voxel_world_insert_chunk (f.world, 1, 0, 0, copy));
		g_assert_true (lrg_voxel_collider_is_idle (c));
		g_assert_cmpfloat_with_epsilon (ray_down (c, 35.5f, 8.5f), 2.0f, 1e-4);
		g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 3);
		g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 4);
	}

	/* everything again (a block's collidable flag is no chunk change) */
	lrg_voxel_block_registry_set_collidable (lrg_voxel_world_get_registry (f.world), f.stone, FALSE);
	lrg_voxel_collider_rebuild_all (c);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 0);
	lrg_voxel_block_registry_set_collidable (lrg_voxel_world_get_registry (f.world), f.stone, TRUE);
	lrg_voxel_collider_rebuild_all (c);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 3);

	/* off again (through the property): changes wait for update() */
	g_object_set (c, "immediate", FALSE, NULL);
	g_assert_cmpuint (notified, ==, 2);
	g_assert_false (lrg_voxel_collider_get_immediate (c));
	lrg_voxel_world_set_voxel (f.world, 8, 2, 8, f.stone);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	g_assert_cmpfloat_with_epsilon (ray_down (c, 8.5f, 8.5f), 2.0f, 1e-4);
	lrg_voxel_collider_update (c, 0);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 8.5f, 8.5f), 3.0f, 1e-4);
	/* ... and in that mode a report replaces the body whatever it holds */
	before = lrg_dynamics_world_get_body_ids (dyn);
	lrg_voxel_world_mark_dirty (f.world, 0, 0, 0);
	lrg_voxel_collider_update (c, 0);
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_false (same_ids (before, after));

	lrg_voxel_collider_set_dynamics (c, NULL);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 1);
	g_clear_object (&c);
	fixture_clear (&f);
}

/* sleep_box:
 * Steps until the box sleeps. */
static void
sleep_box (LrgDynamicsWorld *dyn,
           guint             body)
{
	gboolean asleep = FALSE;
	gint     i;

	for (i = 0; i < 600 && !asleep; i++)
	{
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
		g_assert_true (lrg_dynamics_world_get_sleeping (dyn, body, &asleep, NULL));
	}
	g_assert_true (asleep);
}

static gboolean
is_asleep (LrgDynamicsWorld *dyn,
           guint             body)
{
	gboolean asleep = FALSE;

	g_assert_true (lrg_dynamics_world_get_sleeping (dyn, body, &asleep, NULL));
	return asleep;
}

/* The default (queued) mode and replication snapshots (0.25.1).
 *
 * A world whose LrgVoxelDestructible has exact-snapshots off (the
 * default) replaces chunk bodies when it always did, whether it saves
 * snapshots or not: in update(), within the budget, in key order, and
 * whatever the chunk holds (first block: once without a snapshot, once
 * with one saved while chunks wait).
 *
 * With exact-snapshots on, a snapshot brings the collider up to date
 * and, from then on, a body is replaced only when its triangles
 * changed; when is still update()'s business (second block). */
static void
test_collider_queued_snapshots (void)
{
	Fixture f;
	g_autoptr(LrgVoxelCollider)     c = NULL;
	g_autoptr(LrgVoxelCollider)     elsewhere = NULL;
	g_autoptr(LrgDynamicsWorld)     dyn = lrg_dynamics_world_new ();
	g_autoptr(LrgDestructionWorld)  dw = lrg_destruction_world_new ();
	g_autoptr(LrgVoxelDestructible) vd = NULL;
	g_autoptr(LrgPhysicsShape)      box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(GArray)               before = NULL;
	g_autoptr(GArray)               after = NULL;
	g_autoptr(GBytes)               first = NULL;
	g_autoptr(GBytes)               second = NULL;
	gfloat  g[3] = { 0.0f, -9.81f, 0.0f };
	gfloat  at[3] = { 5.0f, 2.0f, 5.0f };
	guint   body;
	guint   round;
	gboolean flag = TRUE;

	fixture_init (&f);
	floor_slab (&f, 0, 40, 0, 16);
	lrg_dynamics_world_set_gravity (dyn, g, NULL);
	lrg_destruction_world_set_dynamics (dw, dyn);
	vd = lrg_voxel_destructible_new ("ground", f.world, NULL);
	/* off by default */
	g_object_get (vd, "exact-snapshots", &flag, NULL);
	g_assert_false (flag);
	g_assert_true (lrg_destruction_world_add (dw, LRG_DESTRUCTIBLE (vd), NULL));
	c = lrg_voxel_collider_new (f.world);
	lrg_voxel_collider_set_dynamics (c, dyn);
	/* a collider of the same voxels that keeps no bodies in that world:
	 * no snapshot has any business with it */
	elsewhere = lrg_voxel_collider_new (f.world);
	g_assert_cmpuint (lrg_voxel_collider_update (c, 0), >, 0);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 2);
	g_assert_true (lrg_dynamics_world_add_body (dyn, box, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, at, NULL, &body, NULL));

	/* --- no snapshot, ever: twice the same, to show nothing wears off --- */
	for (round = 0; round < 2; round++)
	{
		sleep_box (dyn, body);
		before = lrg_dynamics_world_get_body_ids (dyn);
		/* a report that changes nothing: the chunk and its six neighbours
		 * wait, nothing has happened yet */
		lrg_voxel_world_mark_dirty (f.world, 0, 0, 0);
		g_assert_false (lrg_voxel_collider_is_idle (c));
		/* the second time round a snapshot is saved here, with the
		 * property as it is by default: it does nothing to the collider */
		if (round == 1)
		{
			g_autoptr(GBytes) plain = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (vd));

			g_assert_nonnull (plain);
			g_assert_false (lrg_voxel_collider_is_idle (c));
		}
		after = lrg_dynamics_world_get_body_ids (dyn);
		g_assert_true (same_ids (before, after));
		g_clear_pointer (&after, g_array_unref);
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
		g_assert_true (is_asleep (dyn, body));
		/* the budget: one chunk a call, lowest key first; seven wait */
		g_assert_cmpuint (lrg_voxel_collider_update (c, 1), ==, 1);
		g_assert_false (lrg_voxel_collider_is_idle (c));
		g_assert_cmpuint (lrg_voxel_collider_update (c, 0), ==, 6);
		g_assert_true (lrg_voxel_collider_is_idle (c));
		/* both chunks' bodies are new (chunk 1 is a neighbour), and the
		 * box was woken: every reported chunk is replaced */
		after = lrg_dynamics_world_get_body_ids (dyn);
		g_assert_cmpuint (after->len, ==, before->len);
		g_assert_false (same_ids (before, after));
		g_assert_false (is_asleep (dyn, body));
		g_clear_pointer (&after, g_array_unref);
		g_clear_pointer (&before, g_array_unref);
		/* an edit waits for update() too */
		lrg_voxel_world_set_voxel (f.world, 36, 1 + (gint) round, 8, f.stone);
		g_assert_cmpfloat_with_epsilon (ray_down (c, 36.5f, 8.5f), 1.0f + (gfloat) round, 1e-4);
		lrg_voxel_collider_update (c, 0);
		g_assert_cmpfloat_with_epsilon (ray_down (c, 36.5f, 8.5f), 2.0f + (gfloat) round, 1e-4);
	}

	/* --- the first snapshot: what waits is built, by the save itself --- */
	sleep_box (dyn, body);
	lrg_voxel_world_set_voxel (f.world, 37, 1, 8, f.stone);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	g_assert_false (lrg_voxel_collider_is_idle (elsewhere));
	g_assert_cmpfloat_with_epsilon (ray_down (c, 37.5f, 8.5f), 1.0f, 1e-4);
	g_object_set (vd, "exact-snapshots", TRUE, NULL);
	g_object_get (vd, "exact-snapshots", &flag, NULL);
	g_assert_true (flag);
	first = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (vd));
	g_assert_nonnull (first);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	g_assert_cmpfloat_with_epsilon (ray_down (c, 37.5f, 8.5f), 2.0f, 1e-4);
	g_assert_false (lrg_voxel_collider_is_idle (elsewhere));
	g_assert_false (lrg_voxel_collider_get_immediate (c));

	/* --- from then on: a report that changes nothing replaces nothing,
	 * and still nothing happens before update() --- */
	sleep_box (dyn, body);
	before = lrg_dynamics_world_get_body_ids (dyn);
	lrg_voxel_world_mark_dirty (f.world, 0, 0, 0);
	lrg_voxel_world_set_voxel (f.world, 3, 0, 3, f.stone);
	lrg_voxel_world_set_voxel (f.world, 20, 5, 8, f.water);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	g_assert_cmpuint (lrg_voxel_collider_update (c, 1), ==, 1);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	g_assert_cmpuint (lrg_voxel_collider_update (c, 0), >, 0);
	g_assert_true (lrg_voxel_collider_is_idle (c));
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_true (same_ids (before, after));
	g_assert_true (is_asleep (dyn, body));
	g_clear_pointer (&after, g_array_unref);

	/* a real edit of the other chunk waits for update(), then replaces
	 * that chunk's body and no other: the box sleeps on */
	lrg_voxel_world_set_voxel (f.world, 36, 3, 8, f.stone);
	g_assert_false (lrg_voxel_collider_is_idle (c));
	g_assert_cmpfloat_with_epsilon (ray_down (c, 36.5f, 8.5f), 3.0f, 1e-4);
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_true (same_ids (before, after));
	g_clear_pointer (&after, g_array_unref);
	lrg_voxel_collider_update (c, 0);
	g_assert_cmpfloat_with_epsilon (ray_down (c, 36.5f, 8.5f), 4.0f, 1e-4);
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_false (same_ids (before, after));
	g_assert_cmpuint (after->len, ==, before->len);
	g_assert_true (is_asleep (dyn, body));
	g_clear_pointer (&after, g_array_unref);
	g_clear_pointer (&before, g_array_unref);

	/* an edit of the chunk it lies on: after update() it is awake */
	lrg_voxel_world_set_voxel (f.world, 12, 1, 12, f.stone);
	g_assert_true (is_asleep (dyn, body));
	lrg_voxel_collider_update (c, 0);
	g_assert_false (is_asleep (dyn, body));

	/* a second snapshot with nothing waiting changes no body, and is the
	 * first one's bytes when nothing happened in between */
	sleep_box (dyn, body);
	first = (g_bytes_unref (first), lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (vd)));
	before = lrg_dynamics_world_get_body_ids (dyn);
	second = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (vd));
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_true (same_ids (before, after));
	g_assert_true (g_bytes_equal (first, second));
	g_assert_true (is_asleep (dyn, body));
	g_clear_pointer (&after, g_array_unref);

	/* through immediate mode and back: the records are kept */
	lrg_voxel_collider_set_immediate (c, TRUE);
	lrg_voxel_world_mark_dirty (f.world, 0, 0, 0);
	lrg_voxel_collider_set_immediate (c, FALSE);
	lrg_voxel_world_mark_dirty (f.world, 0, 0, 0);
	lrg_voxel_collider_update (c, 0);
	after = lrg_dynamics_world_get_body_ids (dyn);
	g_assert_true (same_ids (before, after));
	g_assert_true (is_asleep (dyn, body));
	g_clear_pointer (&after, g_array_unref);
	g_clear_pointer (&before, g_array_unref);

	/* rebuild_all() after a collidable flag change, as in every mode */
	lrg_voxel_block_registry_set_collidable (lrg_voxel_world_get_registry (f.world), f.stone, FALSE);
	lrg_voxel_collider_rebuild_all (c);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 0);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 1);
	lrg_voxel_block_registry_set_collidable (lrg_voxel_world_get_registry (f.world), f.stone, TRUE);
	lrg_voxel_collider_rebuild_all (c);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (c), ==, 2);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 3);

	lrg_destruction_world_remove (dw, LRG_DESTRUCTIBLE (vd));
	lrg_voxel_collider_set_dynamics (c, NULL);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 1);
	g_clear_object (&elsewhere);
	g_clear_object (&c);
	g_clear_object (&vd);
	fixture_clear (&f);
}

/* ==========================================================================
 * AABB mover
 * ========================================================================== */

static void
test_move_aabb (void)
{
	Fixture f;
	LrgVoxelMove m;
	gfloat feet[3] = { 5.5f, 5.0f, 5.5f };
	gfloat fall[3] = { 0.0f, -10.0f, 0.0f };
	gfloat east[3] = { 6.0f, 0.0f, 0.0f };
	gfloat up[3] = { 0.0f, 6.0f, 0.0f };

	fixture_init (&f);
	floor_slab (&f, 0, 20, 0, 20);
	/* fall onto the floor */
	lrg_voxel_world_move_aabb (f.world, feet, 0.3f, 1.8f, fall, 0.0f, &m);
	g_assert_true (m.hit_y);
	g_assert_true (m.grounded);
	g_assert_cmpfloat_with_epsilon (m.position[1], 1.0f, 1e-3);

	/* a wall at x = 9 stops the box's face just short of it */
	lrg_voxel_world_set_voxel (f.world, 9, 1, 5, f.stone);
	lrg_voxel_world_set_voxel (f.world, 9, 2, 5, f.stone);
	memcpy (feet, m.position, sizeof feet);
	lrg_voxel_world_move_aabb (f.world, feet, 0.3f, 1.8f, east, 0.0f, &m);
	g_assert_true (m.hit_x);
	g_assert_false (m.hit_z);
	g_assert_cmpfloat (m.position[0] + 0.3f, <=, 9.0f);
	g_assert_cmpfloat (m.position[0] + 0.3f, >, 8.99f);

	/* a one-high ledge (x >= 9) is a step: climbed with a step height of 1 */
	lrg_voxel_world_set_voxel (f.world, 9, 2, 5, LRG_VOXEL_AIR);
	{
		gint x;

		for (x = 9; x < 20; x++)
			lrg_voxel_world_set_voxel (f.world, x, 1, 5, f.stone);
	}
	lrg_voxel_world_move_aabb (f.world, feet, 0.3f, 1.8f, east, 1.0f, &m);
	g_assert_true (m.stepped);
	g_assert_cmpfloat_with_epsilon (m.position[1], 2.0f, 1e-3);
	g_assert_cmpfloat (m.position[0], >, 11.0f);
	/* but not two */
	lrg_voxel_world_set_voxel (f.world, 9, 2, 5, f.stone);
	lrg_voxel_world_move_aabb (f.world, feet, 0.3f, 1.8f, east, 1.0f, &m);
	g_assert_false (m.stepped);
	g_assert_true (m.hit_x);

	/* a jump under a ceiling at y = 4 */
	lrg_voxel_world_set_voxel (f.world, 5, 4, 5, f.stone);
	lrg_voxel_world_move_aabb (f.world, feet, 0.3f, 1.8f, up, 0.0f, &m);
	g_assert_true (m.hit_y);
	g_assert_false (m.grounded);
	g_assert_cmpfloat (m.position[1] + 1.8f, <=, 4.0f);

	/* clear-box queries */
	g_assert_true (lrg_voxel_world_box_is_clear (f.world, feet, 0.3f, 1.8f));
	feet[1] = 0.5f;
	g_assert_false (lrg_voxel_world_box_is_clear (f.world, feet, 0.3f, 1.8f));
	fixture_clear (&f);
}

static void
test_move_aabb_scaled (void)
{
	Fixture f;
	LrgVoxelMove m;
	gfloat feet[3] = { 2.75f, 3.0f, 2.75f };
	gfloat fall[3] = { 0.0f, -10.0f, 0.0f };

	fixture_init (&f);
	/* half-unit voxels: the floor's top is at y = 0.5 */
	lrg_voxel_world_set_voxel_size (f.world, 0.5f);
	floor_slab (&f, 0, 12, 0, 12);
	lrg_voxel_world_move_aabb (f.world, feet, 0.2f, 0.9f, fall, 0.0f, &m);
	g_assert_cmpfloat_with_epsilon (m.position[1], 0.5f, 1e-3);
	g_assert_true (m.grounded);
	fixture_clear (&f);
}

/* test_move_aabb_far:
 * The double mover one million blocks out on both signs of X and Z:
 * landing on a floor puts the feet exactly MOVE_GAP (1e-4) above the
 * block top, three hundred 1 cm steps add up to exactly 3 m, a wall
 * stops the face exactly 1e-4 short, and a step lands exactly on top of
 * the ledge. Each of those is beyond a float there (its step is 0.0625:
 * a 1 cm step would be lost and the gap rounded away). */
static void
test_move_aabb_far (void)
{
	static const gint signs[2] = { 1, -1 };
	guint si;

	for (si = 0; si < G_N_ELEMENTS (signs); si++)
	{
		Fixture       f;
		LrgVoxelMoveD m;
		gint          X0 = signs[si] * 1000000;
		gint          Z0 = -signs[si] * 999999;
		gdouble       feet[3];
		gdouble       fall[3] = { 0.0, -10.0, 0.0 };
		gdouble       walk[3] = { 0.01, 0.0, 0.0 };
		gdouble       east[3] = { 20.0, 0.0, 0.0 };
		gdouble       start_x;
		gint          i;

		fixture_init (&f);
		floor_slab (&f, X0 - 4, X0 + 24, Z0 - 4, Z0 + 4);

		/* --- fall and land exactly on the block top (+ the gap) --- */
		feet[0] = (gdouble) X0 + 0.5;
		feet[1] = 5.0;
		feet[2] = (gdouble) Z0 + 0.5;
		lrg_voxel_world_move_aabb_d (f.world, feet, 0.3, 1.8, fall, 0.0, &m);
		g_assert_true (m.hit_y);
		g_assert_true (m.grounded);
		g_assert_cmpfloat_with_epsilon (m.position[1], 1.0 + 1e-4, 1e-9);
		g_assert_cmpfloat_with_epsilon (m.position[0], (gdouble) X0 + 0.5, 1e-9);
		g_assert_cmpfloat_with_epsilon (m.position[2], (gdouble) Z0 + 0.5, 1e-9);
		memcpy (feet, m.position, sizeof feet);

		/* --- walk 300 steps of 1 cm along the floor --- */
		start_x = feet[0];
		for (i = 0; i < 300; i++)
		{
			lrg_voxel_world_move_aabb_d (f.world, feet, 0.3, 1.8, walk, 0.0, &m);
			g_assert_false (m.hit_x);
			g_assert_true (m.grounded);
			memcpy (feet, m.position, sizeof feet);
		}
		g_assert_cmpfloat_with_epsilon (feet[0] - start_x, 3.0, 1e-8);
		g_assert_cmpfloat_with_epsilon (feet[1], 1.0 + 1e-4, 1e-9);

		/* --- a wall at X0 + 10 stops the face 1e-4 short of it --- */
		lrg_voxel_world_set_voxel (f.world, X0 + 10, 1, Z0, f.stone);
		lrg_voxel_world_set_voxel (f.world, X0 + 10, 2, Z0, f.stone);
		lrg_voxel_world_move_aabb_d (f.world, feet, 0.3, 1.8, east, 0.0, &m);
		g_assert_true (m.hit_x);
		g_assert_false (m.hit_z);
		g_assert_cmpfloat_with_epsilon (m.position[0] + 0.3, (gdouble) (X0 + 10) - 1e-4, 1e-8);
		memcpy (feet, m.position, sizeof feet);
		g_assert_true (lrg_voxel_world_box_is_clear_d (f.world, feet, 0.3, 1.8));

		/* --- a one-high ledge from X0 + 10 on: stepped onto exactly --- */
		lrg_voxel_world_set_voxel (f.world, X0 + 10, 2, Z0, LRG_VOXEL_AIR);
		for (i = X0 + 10; i < X0 + 24; i++)
			lrg_voxel_world_set_voxel (f.world, i, 1, Z0, f.stone);
		walk[0] = 0.5;
		lrg_voxel_world_move_aabb_d (f.world, feet, 0.3, 1.8, walk, 1.0, &m);
		g_assert_true (m.stepped);
		g_assert_true (m.grounded);
		g_assert_cmpfloat_with_epsilon (m.position[1], 2.0 + 1e-4, 1e-9);
		g_assert_cmpfloat_with_epsilon (m.position[0], feet[0] + 0.5, 1e-8);

		/* --- box tests far out --- */
		feet[1] = 0.5;
		g_assert_false (lrg_voxel_world_box_is_clear_d (f.world, feet, 0.3, 1.8));
		fixture_clear (&f);
	}
}

/* test_move_aabb_float_wraps_double:
 * The float mover is a wrapper: near the origin it gives the double
 * mover's result rounded to float. */
static void
test_move_aabb_float_wraps_double (void)
{
	Fixture       f;
	LrgVoxelMove  mf;
	LrgVoxelMoveD md;
	gfloat        feet_f[3] = { 5.5f, 5.0f, 5.5f };
	gfloat        fall_f[3] = { 0.25f, -10.0f, -0.125f };
	gdouble       feet_d[3] = { 5.5, 5.0, 5.5 };
	gdouble       fall_d[3] = { 0.25, -10.0, -0.125 };
	guint         a;

	fixture_init (&f);
	floor_slab (&f, 0, 20, 0, 20);
	lrg_voxel_world_move_aabb (f.world, feet_f, 0.3f, 1.8f, fall_f, 0.5f, &mf);
	lrg_voxel_world_move_aabb_d (f.world, feet_d, (gdouble) 0.3f, (gdouble) 1.8f, fall_d,
	                             (gdouble) 0.5f, &md);
	for (a = 0; a < 3; a++)
		g_assert_cmpfloat (mf.position[a], ==, (gfloat) md.position[a]);
	g_assert_cmpint (mf.grounded, ==, md.grounded);
	g_assert_cmpint (mf.hit_y, ==, md.hit_y);
	fixture_clear (&f);
}

/* ==========================================================================
 * Destruction
 * ========================================================================== */

static void
test_carve_and_islands (void)
{
	Fixture f;
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	g_autoptr(GPtrArray)         bodies = NULL;
	g_autoptr(GError)            error = NULL;
	gint mn[3] = { 0, 0, 0 };
	gint mx[3] = { 19, 19, 19 };
	gint x;
	gint y;
	gint z;
	guint n;

	fixture_init (&f);
	/* a pillar 10 high on a slab, with a 3 x 3 x 3 block on top */
	floor_slab (&f, 0, 20, 0, 20);
	for (y = 1; y <= 10; y++)
		lrg_voxel_world_set_voxel (f.world, 10, y, 10, f.stone);
	for (z = 9; z <= 11; z++)
		for (y = 11; y <= 13; y++)
			for (x = 9; x <= 11; x++)
				lrg_voxel_world_set_voxel (f.world, x, y, z, f.stone);

	/* blast the pillar's middle: the one cell within half a voxel of (10, 5, 10) */
	n = lrg_voxel_world_carve_sphere (f.world, 10.5, 5.5, 10.5, 0.5, &undo);
	g_assert_cmpuint (n, ==, 1);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f.world, 10, 5, 10), ==, LRG_VOXEL_AIR);

	/* the top half of the pillar and the block float free; the slab
	 * reaches the box's faces and stays */
	bodies = lrg_voxel_world_detach_islands (f.world, mn, mx, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (bodies->len, ==, 1);
	{
		LrgVoxelBody *b = g_ptr_array_index (bodies, 0);
		guint sx;
		guint sy;
		guint sz;

		g_assert_cmpuint (lrg_voxel_body_get_voxel_count (b), ==, 5 + 27);
		lrg_voxel_volume_get_size (lrg_voxel_body_get_volume (b), &sx, &sy, &sz);
		g_assert_cmpuint (sx, ==, 3);
		g_assert_cmpuint (sy, ==, 8);
		/* a pillar and a block: two boxes */
		g_assert_cmpuint (lrg_voxel_body_get_box_count (b), ==, 2);
	}
	/* they left the world */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f.world, 10, 12, 10), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f.world, 10, 4, 10), ==, f.stone);

	/* an undo puts the carved voxel back */
	{
		g_autoptr(LrgVoxelEditBatch) redo = lrg_voxel_edit_batch_apply (undo, f.world);

		g_assert_cmpuint (lrg_voxel_edit_batch_get_count (redo), ==, 1);
	}
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f.world, 10, 5, 10), ==, f.stone);

	/* box limits */
	{
		gint big[3] = { 300, 1, 1 };
		g_autoptr(GPtrArray) none = lrg_voxel_world_detach_islands (f.world, mn, big, 0, &error);

		g_assert_null (none);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	}
	fixture_clear (&f);
}

static void
test_body_falls_and_settles (void)
{
	Fixture f;
	g_autoptr(LrgVoxelCollider)  c = NULL;
	g_autoptr(LrgDynamicsWorld)  dyn = lrg_dynamics_world_new ();
	g_autoptr(LrgVoxelVolume)    v = lrg_voxel_volume_new (2, 2, 2);
	g_autoptr(LrgVoxelBody)      body = NULL;
	g_autoptr(LrgVoxelMesher)    mesher = NULL;
	g_autoptr(LrgVoxelMeshData)  mesh = lrg_voxel_mesh_data_new ();
	gfloat g[3] = { 0.0f, -9.81f, 0.0f };
	gint   origin[3] = { 6, 10, 6 };
	gfloat pos[3];
	gfloat m[16];
	gfloat center[3];
	gboolean asleep = FALSE;
	gint i;

	fixture_init (&f);
	floor_slab (&f, 0, 16, 0, 16);
	c = lrg_voxel_collider_new (f.world);
	lrg_dynamics_world_set_gravity (dyn, g, NULL);
	lrg_voxel_collider_set_dynamics (c, dyn);
	lrg_voxel_collider_update (c, 0);

	lrg_voxel_volume_fill (v, f.stone);
	body = lrg_voxel_body_new (v, origin, 1.0f);
	g_assert_nonnull (body);
	lrg_voxel_body_get_center (body, center);
	g_assert_cmpfloat (center[0], ==, 1.0f);
	lrg_voxel_body_get_pose (body, pos, NULL);
	g_assert_cmpfloat_with_epsilon (pos[1], 11.0f, 1e-5);
	g_assert_true (lrg_voxel_body_add_to_dynamics (body, dyn, 10.0f, NULL));
	g_assert_cmpuint (lrg_voxel_body_get_body_id (body), !=, G_MAXUINT);
	for (i = 0; i < 600 && !asleep; i++)
	{
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
		asleep = lrg_voxel_body_sync (body);
	}
	lrg_voxel_body_get_pose (body, pos, NULL);
	/* the 2 x 2 x 2 body lies on the slab: its centre one voxel up */
	g_assert_cmpfloat_with_epsilon (pos[1], 2.0f, 0.05f);
	lrg_voxel_body_get_transform (body, m);
	g_assert_cmpfloat_with_epsilon (m[13], pos[1], 1e-6);

	/* its mesh is centred */
	mesher = lrg_voxel_mesher_new (lrg_voxel_world_get_registry (f.world));
	lrg_voxel_body_mesh (body, mesher, mesh, NULL);
	{
		gfloat mn[3];
		gfloat mx[3];

		lrg_voxel_mesh_data_get_bounds (mesh, mn, mx);
		g_assert_cmpfloat_with_epsilon (mn[0], -1.0f, 1e-5);
		g_assert_cmpfloat_with_epsilon (mx[1], 1.0f, 1e-5);
	}

	/* written back where it rests: 8 voxels on top of the slab */
	lrg_voxel_body_remove_from_dynamics (body);
	g_assert_cmpuint (lrg_voxel_body_settle_into_world (body, f.world), ==, 8);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f.world, (gint) floorf (pos[0]), 1,
	                                             (gint) floorf (pos[2])), ==, f.stone);
	/* writing again finds no air and writes nothing */
	g_assert_cmpuint (lrg_voxel_body_settle_into_world (body, f.world), ==, 0);
	g_clear_object (&c);
	fixture_clear (&f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/physics/triangles-counts", test_triangles_counts);
	g_test_add_func ("/voxel/physics/triangles-borders", test_triangles_borders);
	g_test_add_func ("/voxel/physics/collider", test_collider);
	g_test_add_func ("/voxel/physics/character-controller", test_collider_character_controller);
	g_test_add_func ("/voxel/physics/dynamics", test_collider_dynamics);
	g_test_add_func ("/voxel/physics/collider-immediate", test_collider_immediate);
	g_test_add_func ("/voxel/physics/collider-queued-snapshots", test_collider_queued_snapshots);
	g_test_add_func ("/voxel/physics/move-aabb", test_move_aabb);
	g_test_add_func ("/voxel/physics/move-aabb-scaled", test_move_aabb_scaled);
	g_test_add_func ("/voxel/physics/move-aabb-far", test_move_aabb_far);
	g_test_add_func ("/voxel/physics/move-aabb-float-wraps-double", test_move_aabb_float_wraps_double);
	g_test_add_func ("/voxel/physics/carve-islands", test_carve_and_islands);
	g_test_add_func ("/voxel/physics/body-falls-settles", test_body_falls_and_settles);

	return g_test_run ();
}
