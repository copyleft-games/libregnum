/* test-destructible.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The LrgDestructible interface's checked wrappers, used directly
 * without a world: ids, dimensions and bounds; reach tests in 3D and 2D
 * (Z ignored); apply_damage validating the event, leaving out-of-reach
 * events alone, filling the result and owning the state signal; step
 * ignoring bad time steps; restore; the state and debris signal
 * helpers; the LrgSimStateful prerequisite.
 */

#include "destruction-fixture.h"

static const gdouble box_min[3] = { 0.0, 0.0, 0.0 };
static const gdouble box_max[3] = { 2.0, 1.0, 1.0 };
static const gdouble down[3] = { 0.0, -1.0, 0.0 };

static void
on_state (LrgDestructible      *d,
          LrgDestructibleState  old_state,
          LrgDestructibleState  new_state,
          gpointer              user_data)
{
	GArray *log = user_data;
	guint   pair[2] = { old_state, new_state };

	g_array_append_vals (log, pair, 2);
}

static void
on_debris (LrgDestructible *d,
           guint            body,
           gdouble          volume,
           guint            tag,
           gpointer         user_data)
{
	gdouble *out = user_data;

	out[0] = (gdouble) body;
	out[1] = volume;
	out[2] = (gdouble) tag;
}

static void
test_queries (void)
{
	g_autoptr(TestBox) box = test_box_new ("crate", box_min, box_max, "wood");
	g_autoptr(TestBox) flat = test_box_new_flat ("tile", 0, 0, 1, 1);
	LrgDestructible *d = LRG_DESTRUCTIBLE (box);
	gdouble mn[3];
	gdouble mx[3];

	g_assert_true (g_type_is_a (TEST_TYPE_BOX, LRG_TYPE_SIM_STATEFUL));
	g_assert_cmpstr (lrg_destructible_get_destructible_id (d), ==, "crate");
	g_assert_cmpint (lrg_destructible_get_dimension (d), ==, LRG_DESTRUCTION_DIMENSION_3D);
	g_assert_cmpint (lrg_destructible_get_dimension (LRG_DESTRUCTIBLE (flat)), ==, LRG_DESTRUCTION_DIMENSION_2D);
	lrg_destructible_get_bounds (d, mn, mx);
	g_assert_cmpfloat (mx[0], ==, 2.0);
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_destructible_get_material (d)), ==, "wood");
	g_assert_cmpint (lrg_destructible_get_state (d), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
}

static void
test_reaches (void)
{
	g_autoptr(TestBox) box = test_box_new ("crate", box_min, box_max, NULL);
	g_autoptr(TestBox) flat = test_box_new_flat ("tile", 0, 0, 1, 1);
	const gdouble near[3] = { 2.5, 0.5, 0.5 };
	const gdouble far[3] = { 10.0, 0.5, 0.5 };
	const gdouble high[3] = { 0.5, 0.5, 300.0 };
	g_autoptr(LrgDamageEvent) a = lrg_damage_event_new_explosion (near, 1.0, 1.0);
	g_autoptr(LrgDamageEvent) b = lrg_damage_event_new_explosion (far, 1.0, 1.0);
	g_autoptr(LrgDamageEvent) c = lrg_damage_event_new_explosion (high, 1.0, 1.0);

	g_assert_true (lrg_destructible_reaches (LRG_DESTRUCTIBLE (box), a));
	g_assert_false (lrg_destructible_reaches (LRG_DESTRUCTIBLE (box), b));
	g_assert_false (lrg_destructible_reaches (LRG_DESTRUCTIBLE (box), c));
	/* a 2D destructible ignores Z */
	g_assert_true (lrg_destructible_reaches (LRG_DESTRUCTIBLE (flat), c));
}

static void
test_apply (void)
{
	g_autoptr(TestBox) box = test_box_new ("crate", box_min, box_max, "wood");
	g_autoptr(GArray) states = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GError) error = NULL;
	const gdouble top[3] = { 1.0, 1.0, 0.5 };
	const gdouble far[3] = { 50.0, 1.0, 0.5 };
	g_autoptr(LrgDamageEvent) tap = lrg_damage_event_new_impact (top, down, 50.0, 10.0, 0.5);
	g_autoptr(LrgDamageEvent) miss = lrg_damage_event_new_impact (far, down, 1e6, 1e3, 0.5);
	g_autoptr(LrgDamageEvent) smash = lrg_damage_event_new_impact (top, down, 1e6, 1e3, 0.5);
	LrgDamageResult r;
	LrgDamageEvent  bad;

	g_signal_connect (box, "state-changed", G_CALLBACK (on_state), states);

	/* an invalid event is refused, the result still initialised */
	bad = *tap;
	bad.direction[1] = 0.0;
	memset (&r, 0xff, sizeof (r));
	g_assert_false (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (box), &bad, &r, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_cmpuint (r.pieces_broken, ==, 0);

	/* out of reach: nothing, not even a call into the implementation */
	test_box_log_reset ();
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (box), miss, &r, NULL));
	g_assert_false (lrg_damage_result_changed (&r));
	g_assert_cmpuint (test_box_log->len, ==, 0);

	/* a tap damages: result filled, intact -> damaged signalled once */
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (box), tap, &r, &error));
	g_assert_no_error (error);
	g_assert_cmpint (r.state_before, ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpint (r.state_after, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_cmpfloat (r.energy_absorbed, >, 0.0);
	g_assert_true (r.hit);
	g_assert_cmpuint (states->len, ==, 2);
	g_assert_cmpuint (g_array_index (states, guint, 1), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);

	/* a smash destroys; a NULL result is fine */
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (box), smash, NULL, NULL));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (box)), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpuint (states->len, ==, 4);

	/* restore: back to intact, signalled */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (box));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (box)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpuint (states->len, ==, 6);
	g_assert_cmpuint (g_array_index (states, guint, 5), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	/* restoring an intact one emits nothing */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (box));
	g_assert_cmpuint (states->len, ==, 6);

	/* an implementation failure is passed on */
	box->fail_next = TRUE;
	g_assert_false (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (box), tap, &r, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED);
}

static void
test_step_and_signals (void)
{
	g_autoptr(TestBox) box = test_box_new ("crate", box_min, box_max, NULL);
	g_autoptr(GArray) states = g_array_new (FALSE, FALSE, sizeof (guint));
	gdouble debris[3] = { 0.0, 0.0, 0.0 };

	/* bad time steps are ignored */
	lrg_destructible_step (LRG_DESTRUCTIBLE (box), 0.5);
	lrg_destructible_step (LRG_DESTRUCTIBLE (box), -1.0);
	lrg_destructible_step (LRG_DESTRUCTIBLE (box), NAN);
	g_assert_cmpuint (box->steps, ==, 1);

	/* the state helper only emits real changes */
	g_signal_connect (box, "state-changed", G_CALLBACK (on_state), states);
	lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (box), LRG_DESTRUCTIBLE_STATE_BROKEN,
	                                     LRG_DESTRUCTIBLE_STATE_BROKEN);
	g_assert_cmpuint (states->len, ==, 0);
	lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (box), LRG_DESTRUCTIBLE_STATE_DAMAGED,
	                                     LRG_DESTRUCTIBLE_STATE_BROKEN);
	g_assert_cmpuint (states->len, ==, 2);

	/* the debris helper carries body, volume and tag */
	g_signal_connect (box, "debris-spawned", G_CALLBACK (on_debris), debris);
	lrg_destructible_emit_debris_spawned (LRG_DESTRUCTIBLE (box), 42, 0.125, 9);
	g_assert_cmpfloat (debris[0], ==, 42.0);
	g_assert_cmpfloat (debris[1], ==, 0.125);
	g_assert_cmpfloat (debris[2], ==, 9.0);
}

static void
test_world_viewer_culls (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld) dyn = lrg_dynamics_world_new ();
	LrgDebrisManager *debris = lrg_destruction_world_get_debris_manager (w);
	const gfloat  far_pos[3] = { 100.0f, 10.0f, 0.0f };
	const gdouble viewer[3] = { 0.0, 0.0, 0.0 };
	const gdouble bad[3] = { NAN, 0.0, 0.0 };
	guint body = 0;

	lrg_destruction_world_set_dynamics (w, dyn);
	g_object_set (debris, "cull-distance", 50.0, NULL);
	g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, 0.5f, far_pos, NULL, &body, NULL));
	lrg_debris_manager_add_piece (debris, body, 0.1, 0.0, "x", 0);

	/* no viewer: nothing culled; a non-finite viewer is the same as none */
	lrg_destruction_world_set_viewer (w, bad);
	lrg_destruction_world_step (w, 0.0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 1);
	/* the world hands its viewer to the debris manager each step */
	lrg_destruction_world_set_viewer (w, viewer);
	lrg_destruction_world_step (w, 0.0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 0);
	lrg_destruction_world_set_viewer (w, NULL);
}

int
main (int   argc,
      char *argv[])
{
	int ret;

	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/destructible/queries", test_queries);
	g_test_add_func ("/destruction/destructible/reaches", test_reaches);
	g_test_add_func ("/destruction/destructible/apply", test_apply);
	g_test_add_func ("/destruction/destructible/step-and-signals", test_step_and_signals);
	g_test_add_func ("/destruction/destructible/world-viewer-culls", test_world_viewer_culls);

	ret = g_test_run ();
	test_box_log_free ();
	return ret;
}
