/* test-debris-manager.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDebrisManager against a real LrgDynamicsWorld: piece bookkeeping
 * (ids, owners, tags, lookups), the fade curve and removal after
 * lifetime + fade (the body leaves the dynamics world), the budget
 * (oldest first), settling (a resting body is frozen and announced),
 * distance culling, bodies evicted by the world's bounds, owners,
 * clearing, removal signals, time without a dynamics world, and the
 * rollback state (round trip, every truncation and inconsistent records
 * refused without changes).
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* make_dynamics:
 * A world with a floor at y = 0 and quick sleeping. */
static LrgDynamicsWorld *
make_dynamics (void)
{
	LrgDynamicsWorld *dyn = lrg_dynamics_world_new ();
	const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
	guint             plane;

	g_assert_true (lrg_dynamics_world_add_plane (dyn, up, 0.0f, &plane, NULL));
	g_assert_true (lrg_dynamics_world_set_sleep (dyn, 0.01f, 10, NULL));
	return dyn;
}

/* add_ball:
 * A dynamic ball at height @y; returns its body id. */
static guint
add_ball (LrgDynamicsWorld *dyn,
          gfloat            x,
          gfloat            y)
{
	const gfloat p[3] = { x, y, 0.0f };
	guint body = 0;

	g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, 0.2f, p, NULL, &body, NULL));
	return body;
}

/* body_exists:
 * Whether the dynamics world still knows @body. */
static gboolean
body_exists (LrgDynamicsWorld *dyn,
             guint             body)
{
	gfloat p[3];

	return lrg_dynamics_world_get_position (dyn, body, p, NULL);
}

static void
count_removed (LrgDebrisManager *m,
               guint             piece,
               guint             body,
               gpointer          user_data)
{
	(*(guint *) user_data)++;
}

static void
test_bookkeeping (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GArray) ids = NULL;
	guint a;
	guint b;

	g_assert_null (lrg_debris_manager_get_dynamics (m));
	a = lrg_debris_manager_add_piece (m, 10, 0.5, 3.0, "wall", 4);
	b = lrg_debris_manager_add_piece (m, 11, -1.0, NAN, "door", 9);
	g_assert_cmpuint (a, ==, 1);
	g_assert_cmpuint (b, ==, 2);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 2);
	g_assert_true (lrg_debris_manager_has_piece (m, a));
	g_assert_false (lrg_debris_manager_has_piece (m, 99));
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, a), ==, 10);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, 99), ==, G_MAXUINT);
	g_assert_cmpstr (lrg_debris_manager_get_piece_owner (m, b), ==, "door");
	g_assert_null (lrg_debris_manager_get_piece_owner (m, 99));
	g_assert_cmpuint (lrg_debris_manager_get_piece_tag (m, a), ==, 4);
	g_assert_cmpuint (lrg_debris_manager_get_piece_tag (m, 99), ==, G_MAXUINT);
	/* bad volumes and lifetimes become 0 */
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (m, a), ==, 0.5);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (m, b), ==, 0.0);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (m, 99), ==, 0.0);
	g_assert_cmpfloat (lrg_debris_manager_get_total_volume (m), ==, 0.5);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "door", 9), ==, b);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "door", 8), ==, 0);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, 99), ==, -1.0);
	g_assert_false (lrg_debris_manager_is_piece_settled (m, 99));
	ids = lrg_debris_manager_get_piece_ids (m);
	g_assert_cmpuint (ids->len, ==, 2);
	g_assert_cmpuint (g_array_index (ids, guint, 0), ==, a);
	g_assert_cmpuint (g_array_index (ids, guint, 1), ==, b);

	/* without dynamics the manager only keeps time */
	lrg_debris_manager_update (m, 1.0, NULL);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, a), ==, 1.0);
	lrg_debris_manager_update (m, NAN, NULL);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, a), ==, 1.0);
	g_assert_true (lrg_debris_manager_remove_piece (m, a, FALSE));
	g_assert_false (lrg_debris_manager_remove_piece (m, a, FALSE));
	/* ids never come back */
	g_assert_cmpuint (lrg_debris_manager_add_piece (m, 12, 1.0, 0.0, "x", 0), ==, 3);
}

static void
test_fade_and_lifetime (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint body = add_ball (dyn, 0.0f, 0.2f);
	guint forever = add_ball (dyn, 3.0f, 0.2f);
	guint piece;
	guint keeper;
	guint removed = 0;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "fade-time", 2.0, "freeze-delay", 0.0, NULL);
	g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);
	piece = lrg_debris_manager_add_piece (m, body, 0.1, 5.0, "o", 0);
	keeper = lrg_debris_manager_add_piece (m, forever, 0.1, 0.0, "o", 1);

	/* opaque through the lifetime, then a linear fade over fade-time */
	lrg_debris_manager_update (m, 5.0, NULL);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (m, piece), ==, 1.0);
	lrg_debris_manager_update (m, 0.5, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_debris_manager_get_piece_fade (m, piece), 0.75, 1e-12);
	lrg_debris_manager_update (m, 1.0, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_debris_manager_get_piece_fade (m, piece), 0.25, 1e-12);
	g_assert_cmpuint (removed, ==, 0);
	/* past lifetime + fade: gone, and so is its body */
	lrg_debris_manager_update (m, 0.5, NULL);
	g_assert_false (lrg_debris_manager_has_piece (m, piece));
	g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (m, piece), ==, 0.0);
	g_assert_false (body_exists (dyn, body));
	g_assert_cmpuint (removed, ==, 1);
	/* a piece without a lifetime stays */
	g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (m, keeper), ==, 1.0);
	g_assert_true (body_exists (dyn, forever));
}

static void
test_budget (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint bodies[10];
	guint pieces[10];
	guint i;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "max-pieces", 4u, NULL);
	for (i = 0; i < 10; i++)
	{
		bodies[i] = add_ball (dyn, (gfloat) i, 1.0f);
		pieces[i] = lrg_debris_manager_add_piece (m, bodies[i], 0.01, 0.0, "pile", i);
	}
	/* over budget only matters at the next update: then the oldest go */
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 10);
	lrg_debris_manager_update (m, 0.0, NULL);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 4);
	for (i = 0; i < 10; i++)
	{
		g_assert_cmpint (lrg_debris_manager_has_piece (m, pieces[i]), ==, i >= 6);
		g_assert_cmpint (body_exists (dyn, bodies[i]), ==, i >= 6);
	}
	/* 0 = no limit */
	g_object_set (m, "max-pieces", 0u, NULL);
	for (i = 0; i < 6; i++)
		lrg_debris_manager_add_piece (m, add_ball (dyn, (gfloat) i, 2.0f), 0.01, 0.0, "more", i);
	lrg_debris_manager_update (m, 0.0, NULL);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 10);
}

static void
count_settled (LrgDebrisManager *m,
               guint             piece,
               guint             body,
               gpointer          user_data)
{
	(*(guint *) user_data)++;
}

static void
test_settle (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint body = add_ball (dyn, 0.0f, 0.5f);
	guint piece;
	guint settled = 0;
	guint i;
	gfloat before[3];
	gfloat after[3];

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "freeze-delay", 0.5, NULL);
	g_signal_connect (m, "piece-settled", G_CALLBACK (count_settled), &settled);
	piece = lrg_debris_manager_add_piece (m, body, 0.01, 0.0, "o", 0);

	/* let it fall onto the floor and fall asleep */
	for (i = 0; i < 600 && !lrg_debris_manager_is_piece_settled (m, piece); i++)
	{
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
		lrg_debris_manager_update (m, 1.0 / 60.0, NULL);
	}
	g_assert_true (lrg_debris_manager_is_piece_settled (m, piece));
	g_assert_cmpuint (settled, ==, 1);

	/* frozen: a push does not move it */
	lrg_dynamics_world_get_position (dyn, body, before, NULL);
	lrg_dynamics_world_set_linear_velocity (dyn, body, (gfloat[3]) { 5.0f, 0.0f, 0.0f }, NULL);
	for (i = 0; i < 30; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	lrg_dynamics_world_get_position (dyn, body, after, NULL);
	g_assert_cmpfloat (fabsf (after[0] - before[0]), <, 1e-4f);
	/* announced once */
	lrg_debris_manager_update (m, 1.0, NULL);
	g_assert_cmpuint (settled, ==, 1);
}

static void
test_cull_and_eviction (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	const gfloat bmin[3] = { -50.0f, -50.0f, -50.0f };
	const gfloat bmax[3] = { 50.0f, 50.0f, 50.0f };
	const gdouble viewer[3] = { 0.0, 0.0, 0.0 };
	guint near = add_ball (dyn, 1.0f, 1.0f);
	guint far = add_ball (dyn, 30.0f, 1.0f);
	guint fly = add_ball (dyn, -1.0f, 1.0f);
	guint p_near;
	guint p_far;
	guint p_fly;
	guint i;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "cull-distance", 20.0, "freeze-delay", 0.0, NULL);
	p_near = lrg_debris_manager_add_piece (m, near, 0.01, 0.0, "o", 0);
	p_far = lrg_debris_manager_add_piece (m, far, 0.01, 0.0, "o", 1);
	p_fly = lrg_debris_manager_add_piece (m, fly, 0.01, 0.0, "o", 2);

	/* no viewer, no culling */
	lrg_debris_manager_update (m, 0.0, NULL);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 3);
	lrg_debris_manager_update (m, 0.0, viewer);
	g_assert_true (lrg_debris_manager_has_piece (m, p_near));
	g_assert_false (lrg_debris_manager_has_piece (m, p_far));
	g_assert_false (body_exists (dyn, far));

	/* a body thrown out of the world's bounds is evicted: the piece goes */
	g_assert_true (lrg_dynamics_world_set_bounds (dyn, bmin, bmax, NULL));
	lrg_dynamics_world_set_linear_velocity (dyn, fly, (gfloat[3]) { 0.0f, 3000.0f, 0.0f }, NULL);
	for (i = 0; i < 10; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	g_object_set (m, "cull-distance", 0.0, NULL);
	lrg_debris_manager_update (m, 1.0 / 60.0, viewer);
	g_assert_false (lrg_debris_manager_has_piece (m, p_fly));
	g_assert_true (lrg_debris_manager_has_piece (m, p_near));
}

static void
test_owner_and_clear (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint removed = 0;
	guint i;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);
	for (i = 0; i < 6; i++)
		lrg_debris_manager_add_piece (m, add_ball (dyn, (gfloat) i, 1.0f), 0.01, 0.0, i % 2 ? "odd" : "even", i);
	g_assert_cmpuint (lrg_debris_manager_remove_owner (m, "odd"), ==, 3);
	g_assert_cmpuint (lrg_debris_manager_remove_owner (m, "odd"), ==, 0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 3);
	g_assert_cmpuint (removed, ==, 3);
	lrg_debris_manager_clear (m);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 0);
	g_assert_cmpuint (removed, ==, 6);
	/* only the floor plane is left */
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 1);
}

/* ==========================================================================
 * Rollback state
 * ========================================================================== */

static GBytes *
save (LrgDebrisManager *m)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (m), b);
	return lrg_state_buffer_to_bytes (b);
}

static void
test_state (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GBytes) saved = NULL;
	g_autoptr(GError) error = NULL;
	guint64 sum;
	gsize   n;
	gsize   cut;
	guint   i;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (m)), ==, "debris-manager");
	for (i = 0; i < 5; i++)
		lrg_debris_manager_add_piece (m, 100 + i, 0.1 * i, 2.0, "o", i);
	lrg_debris_manager_update (m, 0.75, NULL);
	saved = save (m);
	sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m));

	/* change everything, then roll back */
	lrg_debris_manager_remove_piece (m, 2, FALSE);
	lrg_debris_manager_add_piece (m, 7, 1.0, 1.0, "new", 0);
	lrg_debris_manager_update (m, 0.5, NULL);
	{
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (saved);

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, 3), ==, 0.75);
	/* body ids are not state: a piece the manager already had keeps its
	 * body; rebinding gives it a new one and keeps everything else */
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, 3), ==, 102);
	g_assert_true (lrg_debris_manager_rebind_piece (m, 3, 555));
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, 3), ==, 555);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, 3), ==, 0.75);
	g_assert_cmpuint (lrg_debris_manager_get_piece_tag (m, 3), ==, 2);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	g_assert_false (lrg_debris_manager_rebind_piece (m, 99, 1));
	/* the id counter came back too: the next piece is 6 */
	g_assert_cmpuint (lrg_debris_manager_add_piece (m, 1, 1.0, 0.0, "o", 0), ==, 6);
	lrg_debris_manager_remove_piece (m, 6, FALSE);
	/* (that probe moved the id counter on: it is part of the state) */
	sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m));

	/* a load that drops pieces tells listeners which ones */
	{
		g_autoptr(LrgDebrisManager) fresh = lrg_debris_manager_new ();
		g_autoptr(GBytes) empty = save (fresh);
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (empty);
		g_autoptr(GBytes) back = save (m);
		g_autoptr(LrgStateBuffer) b2 = lrg_state_buffer_new_from_bytes (back);
		guint removed = 0;
		gulong h = g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, NULL));
		g_assert_cmpuint (removed, ==, 5);
		g_signal_handler_disconnect (m, h);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b2, NULL));
	}

	/* every truncation fails and changes nothing */
	g_bytes_get_data (saved, &n);
	for (cut = 0; cut < n; cut++)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (saved, 0, cut);
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (part);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, &error));
		g_clear_error (&error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	}
}

static void
test_state_inconsistent (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GError) error = NULL;
	guint64 sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m));
	guint   variant;

	/* hand-made states that read fine but make no sense */
	for (variant = 0; variant < 4; variant++)
	{
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();

		lrg_state_buffer_write_uint32 (b, variant == 0 ? 0 : 5);      /* next id 0 is impossible */
		lrg_state_buffer_write_uint32 (b, variant == 3 ? 0xffffffffu : 2);
		/* piece 3, then piece (variant 1: 3 again; 2: 9 >= next id) */
		lrg_state_buffer_write_uint32 (b, 3);
		lrg_state_buffer_write_uint32 (b, 1);
		lrg_state_buffer_write_double (b, 0.1);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_boolean (b, FALSE);
		lrg_state_buffer_write_string (b, "o");
		lrg_state_buffer_write_uint32 (b, 0);
		lrg_state_buffer_write_uint32 (b, variant == 1 ? 3 : 9);
		lrg_state_buffer_write_uint32 (b, 2);
		lrg_state_buffer_write_double (b, 0.1);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_double (b, NAN);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_boolean (b, FALSE);
		lrg_state_buffer_write_string (b, "o");
		lrg_state_buffer_write_uint32 (b, 0);
		lrg_state_buffer_rewind (b);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/debris/bookkeeping", test_bookkeeping);
	g_test_add_func ("/destruction/debris/fade-and-lifetime", test_fade_and_lifetime);
	g_test_add_func ("/destruction/debris/budget", test_budget);
	g_test_add_func ("/destruction/debris/settle", test_settle);
	g_test_add_func ("/destruction/debris/cull-and-eviction", test_cull_and_eviction);
	g_test_add_func ("/destruction/debris/owner-and-clear", test_owner_and_clear);
	g_test_add_func ("/destruction/debris/state", test_state);
	g_test_add_func ("/destruction/debris/state-inconsistent", test_state_inconsistent);

	return g_test_run ();
}
