/* test-destruction-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionWorld with the TestBox destructible: registration and
 * ids, the grid index against a brute-force reference (random boxes,
 * 2D items, oversized items, cell size changes), one event reaching
 * every overlapping destructible in registration order, failures,
 * queued events and the budget, contact damage from a real dynamics
 * world, debris forwarding, the event log replayed into a fresh world
 * (same checksum), restore, rollback state (round trip, failed loads
 * leave everything unchanged, mismatched worlds refused) and saves.
 */

#include "destruction-fixture.h"

static const gdouble zero3[3] = { 0.0, 0.0, 0.0 };

/* box_at:
 * A unit-ish box centred at (x, y, z) with half size @h. */
static TestBox *
box_at (const gchar *id,
        gdouble      x,
        gdouble      y,
        gdouble      z,
        gdouble      h)
{
	gdouble mn[3] = { x - h, y - h, z - h };
	gdouble mx[3] = { x + h, y + h, z + h };

	return test_box_new (id, mn, mx, NULL);
}

/* add_box:
 * Adds a box to the world and drops our reference. */
static TestBox *
add_box (LrgDestructionWorld *w,
         TestBox             *b)
{
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_destruction_world_add (w, LRG_DESTRUCTIBLE (b), &error));
	g_assert_no_error (error);
	g_object_unref (b);
	return b;
}

/* ==========================================================================
 * Registration
 * ========================================================================== */

static void
test_add_remove (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(GError) error = NULL;
	TestBox *a = add_box (w, box_at ("a", 0, 0, 0, 1));
	TestBox *b = add_box (w, box_at ("b", 5, 0, 0, 1));
	g_autoptr(TestBox) dup = box_at ("a", 9, 9, 9, 1);
	g_autoptr(TestBox) empty = box_at ("", 9, 9, 9, 1);

	g_assert_cmpuint (lrg_destruction_world_get_count (w), ==, 2);
	g_assert_true (lrg_destruction_world_get_nth (w, 0) == LRG_DESTRUCTIBLE (a));
	g_assert_true (lrg_destruction_world_get_nth (w, 1) == LRG_DESTRUCTIBLE (b));
	g_assert_null (lrg_destruction_world_get_nth (w, 2));
	g_assert_true (lrg_destruction_world_lookup (w, "b") == LRG_DESTRUCTIBLE (b));
	g_assert_null (lrg_destruction_world_lookup (w, "zz"));
	/* attach hook ran */
	g_assert_true (a->world == w);

	g_assert_false (lrg_destruction_world_add (w, LRG_DESTRUCTIBLE (dup), &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	g_assert_false (lrg_destruction_world_add (w, LRG_DESTRUCTIBLE (empty), &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);

	/* a same-id stranger is not removed; the real one is (detach runs) */
	g_assert_false (lrg_destruction_world_remove (w, LRG_DESTRUCTIBLE (dup)));
	g_object_ref (a);
	g_assert_true (lrg_destruction_world_remove (w, LRG_DESTRUCTIBLE (a)));
	g_assert_null (a->world);
	g_object_unref (a);
	g_assert_cmpuint (lrg_destruction_world_get_count (w), ==, 1);
	g_assert_true (lrg_destruction_world_get_nth (w, 0) == LRG_DESTRUCTIBLE (b));
}

/* ==========================================================================
 * Grid index against a brute-force reference
 * ========================================================================== */

/* brute_force:
 * The ids that overlap the box, by testing every box. */
static GPtrArray *
brute_force (TestBox      **boxes,
             guint          n,
             const gdouble *mn,
             const gdouble *mx)
{
	GPtrArray *out = g_ptr_array_new ();
	guint      i;

	for (i = 0; i < n; i++)
	{
		TestBox *b = boxes[i];
		guint    axes = b->flat ? 2 : 3;
		guint    k;
		gboolean hit = TRUE;

		for (k = 0; k < axes; k++)
		{
			if (mx[k] < b->bmin[k] || mn[k] > b->bmax[k])
				hit = FALSE;
		}
		if (hit)
			g_ptr_array_add (out, b);
	}
	return out;
}

static void
test_query_fuzz (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	GRand    *rng = g_rand_new_with_seed (77);
	TestBox  *boxes[300];
	guint     n = 0;
	guint     round;
	guint     q;

	/* boxes of very mixed sizes: tiny, normal, a few huge (oversized),
	 * some flat ones in the XY plane, across negative coordinates */
	for (n = 0; n < G_N_ELEMENTS (boxes); n++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", n);
		gdouble c[3];
		gdouble h;
		guint   k;

		for (k = 0; k < 3; k++)
			c[k] = g_rand_double_range (rng, -200.0, 200.0);
		h = n % 50 == 0 ? g_rand_double_range (rng, 100.0, 400.0)
		                : g_rand_double_range (rng, 0.01, 20.0);
		if (n % 7 == 0)
			boxes[n] = add_box (w, test_box_new_flat (id, c[0] - h, c[1] - h, c[0] + h, c[1] + h));
		else
			boxes[n] = add_box (w, box_at (id, c[0], c[1], c[2], h));
	}

	for (round = 0; round < 2; round++)
	{
		for (q = 0; q < 400; q++)
		{
			g_autoptr(GPtrArray) got = NULL;
			g_autoptr(GPtrArray) want = NULL;
			gdouble mn[3];
			gdouble mx[3];
			guint   k;

			for (k = 0; k < 3; k++)
			{
				gdouble c = g_rand_double_range (rng, -250.0, 250.0);
				gdouble h = q % 40 == 0 ? g_rand_double_range (rng, 200.0, 2000.0)
				                        : g_rand_double_range (rng, 0.0, 30.0);

				mn[k] = c - h;
				mx[k] = c + h;
			}
			got = lrg_destruction_world_query_box (w, mn, mx);
			want = brute_force (boxes, n, mn, mx);
			/* same set, and registration order */
			g_assert_cmpuint (got->len, ==, want->len);
			for (k = 0; k < got->len; k++)
				g_assert_true (g_ptr_array_index (got, k) == g_ptr_array_index (want, k));
		}
		/* a second round with a different cell size: the index is rebuilt */
		g_object_set (w, "cell-size", 3.5, NULL);
	}
	g_rand_free (rng);
}

static void
test_flat_ignores_z (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	TestBox *flat = add_box (w, test_box_new_flat ("flat", 0, 0, 10, 10));
	const gdouble mn[3] = { 4.0, 4.0, 500.0 };
	const gdouble mx[3] = { 5.0, 5.0, 501.0 };
	g_autoptr(GPtrArray) hits = lrg_destruction_world_query_box (w, mn, mx);

	/* a box far away in Z still hits a 2D destructible */
	g_assert_cmpuint (hits->len, ==, 1);
	g_assert_true (g_ptr_array_index (hits, 0) == flat);
}

/* ==========================================================================
 * Delivery
 * ========================================================================== */

/* one counter per signal signature: handlers must match the signal's
 * argument list exactly */
static void
count_damaged (LrgDestructionWorld   *w,
               LrgDestructible       *d,
               const LrgDamageEvent  *e,
               const LrgDamageResult *r,
               gpointer               user_data)
{
	(*(guint *) user_data)++;
}

static void
count_applied (LrgDestructionWorld  *w,
               const LrgDamageEvent *e,
               guint                 changed,
               gpointer              user_data)
{
	(*(guint *) user_data)++;
}

static void
count_debris (LrgDestructionWorld *w,
              LrgDestructible     *d,
              guint                body,
              gdouble              volume,
              guint                piece,
              gpointer             user_data)
{
	(*(guint *) user_data)++;
}

static void
count_state (LrgDestructionWorld  *w,
             LrgDestructible      *d,
             LrgDestructibleState  old_state,
             LrgDestructibleState  new_state,
             gpointer              user_data)
{
	(*(guint *) user_data)++;
}

static void
test_dispatch_order (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (zero3, 6.0, 5.0e6);
	g_autoptr(GError) error = NULL;
	guint damaged = 0;
	guint applied = 0;
	guint changed;

	test_box_log_reset ();
	/* registered in an order unrelated to space or hashing */
	add_box (w, box_at ("zulu", 4, 0, 0, 0.5));
	add_box (w, box_at ("alpha", -3, 0, 0, 0.5));
	add_box (w, box_at ("far", 100, 0, 0, 0.5));
	add_box (w, box_at ("mike", 0, 2, 0, 0.5));
	g_signal_connect (w, "damaged", G_CALLBACK (count_damaged), &damaged);
	g_signal_connect (w, "event-applied", G_CALLBACK (count_applied), &applied);

	changed = lrg_destruction_world_apply_damage (w, blast, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (changed, ==, 3);
	g_assert_cmpuint (damaged, ==, 3);
	g_assert_cmpuint (applied, ==, 1);
	/* registration order, the far box untouched */
	g_assert_cmpuint (test_box_log->len, ==, 3);
	g_assert_cmpstr (g_ptr_array_index (test_box_log, 0), ==, "zulu");
	g_assert_cmpstr (g_ptr_array_index (test_box_log, 1), ==, "alpha");
	g_assert_cmpstr (g_ptr_array_index (test_box_log, 2), ==, "mike");
	g_assert_cmpint (lrg_destructible_get_state (lrg_destruction_world_lookup (w, "far")), ==,
	                 LRG_DESTRUCTIBLE_STATE_INTACT);
}

static void
test_invalid_and_failing (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (zero3, 6.0, 5.0e6);
	g_autoptr(GError) error = NULL;
	TestBox *a = add_box (w, box_at ("a", 1, 0, 0, 0.5));
	TestBox *b = add_box (w, box_at ("b", -1, 0, 0, 0.5));
	LrgDamageEvent bad;

	/* invalid events are refused up front */
	bad = *blast;
	bad.radius = -1.0;
	g_assert_cmpuint (lrg_destruction_world_apply_damage (w, &bad, &error), ==, 0);
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_destruction_world_queue_damage (w, &bad, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);

	/* a failing destructible is reported; the others still take the hit */
	a->fail_next = TRUE;
	g_assert_cmpuint (lrg_destruction_world_apply_damage (w, blast, &error), ==, 1);
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED);
	g_assert_cmpint (b->state, !=, LRG_DESTRUCTIBLE_STATE_INTACT);
}

static void
on_damaged_remove_other (LrgDestructionWorld   *w,
                         LrgDestructible       *d,
                         const LrgDamageEvent  *e,
                         const LrgDamageResult *r,
                         gpointer               user_data)
{
	LrgDestructible *victim = lrg_destruction_world_lookup (w, user_data);

	if (victim != NULL)
		lrg_destruction_world_remove (w, victim);
}

static void
test_remove_during_delivery (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (zero3, 6.0, 5.0e6);

	test_box_log_reset ();
	add_box (w, box_at ("first", 1, 0, 0, 0.5));
	add_box (w, box_at ("second", -1, 0, 0, 0.5));
	/* the first damage removes the second before it is served */
	g_signal_connect (w, "damaged", G_CALLBACK (on_damaged_remove_other), (gpointer) "second");
	lrg_destruction_world_apply_damage (w, blast, NULL);
	g_assert_cmpuint (test_box_log->len, ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_count (w), ==, 1);
}

static void
test_queue_and_budget (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDamageEvent) tap = lrg_damage_event_new_impact (zero3, (gdouble[3]) { 0, -1, 0 }, 10.0, 30.0, 1.0);
	TestBox *box = add_box (w, box_at ("box", 0, 0, 0, 0.5));
	guint i;

	test_box_log_reset ();
	g_object_set (w, "event-budget", 2u, NULL);
	for (i = 0; i < 5; i++)
		g_assert_true (lrg_destruction_world_queue_damage (w, tap, NULL));
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 5);
	/* nothing applies until a step; each step applies two */
	g_assert_cmpuint (test_box_log->len, ==, 0);
	lrg_destruction_world_step (w, 1.0 / 60.0);
	g_assert_cmpuint (test_box_log->len, ==, 2);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 3);
	g_assert_cmpuint (lrg_destruction_world_get_tick (w), ==, 1);
	lrg_destruction_world_step (w, 1.0 / 60.0);
	lrg_destruction_world_step (w, 1.0 / 60.0);
	g_assert_cmpuint (test_box_log->len, ==, 5);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);
	/* every step stepped the box */
	g_assert_cmpuint (box->steps, ==, 3);
	/* no budget: everything at once */
	g_object_set (w, "event-budget", 0u, NULL);
	for (i = 0; i < 4; i++)
		lrg_destruction_world_queue_damage (w, tap, NULL);
	lrg_destruction_world_step (w, -5.0);   /* a bad dt is treated as 0 */
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);
	g_assert_cmpuint (test_box_log->len, ==, 9);
}

/* ==========================================================================
 * Physics: contact damage and debris
 * ========================================================================== */

/* make_dynamics:
 * A world with a floor plane at y = 0. */
static LrgDynamicsWorld *
make_dynamics (void)
{
	LrgDynamicsWorld *dyn = lrg_dynamics_world_new ();
	const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
	guint             plane;

	g_assert_true (lrg_dynamics_world_add_plane (dyn, up, 0.0f, &plane, NULL));
	return dyn;
}

/* the same blow, taken for a hundredth of what it is, does nothing; for all of it, it does */
static void
test_contact_scale (void)
{
	guint n;

	for (n = 0; n < 2; n++)
	{
		g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
		g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
		TestBox *target = add_box (w, box_at ("target", 0, 0.5, 0, 0.5));
		const gfloat pos_t[3] = { 0.0f, 0.5f, 0.0f };
		const gfloat pos_b[3] = { 0.0f, 3.0f, 0.0f };
		const gfloat vel[3] = { 0.0f, -40.0f, 0.0f };
		gdouble scale;
		guint body_t = 0;
		guint body_b = 0;
		guint i;

		lrg_destruction_world_set_dynamics (w, dyn);
		g_object_get (w, "contact-scale", &scale, NULL);
		g_assert_cmpfloat (scale, ==, 1.0);
		g_object_set (w, "contact-threshold", 500.0, NULL);
		if (n == 0)
			g_object_set (w, "contact-scale", 0.01, NULL);
		g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_STATIC, 0.0f, 0.5f, pos_t, NULL, &body_t, NULL));
		g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_DYNAMIC, 200.0f, 0.4f, pos_b, NULL, &body_b, NULL));
		g_assert_true (lrg_dynamics_world_set_linear_velocity (dyn, body_b, vel, NULL));
		lrg_destruction_world_bind_body (w, body_t, LRG_DESTRUCTIBLE (target));
		for (i = 0; i < 60 && lrg_destruction_world_get_pending_count (w) == 0; i++)
			lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
		g_assert_true ((lrg_destruction_world_get_pending_count (w) > 0) == (n == 1));
	}
}

static void
test_contact_damage (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	TestBox *target = add_box (w, box_at ("target", 0, 0.5, 0, 0.5));
	const gfloat pos_t[3] = { 0.0f, 0.5f, 0.0f };
	const gfloat pos_b[3] = { 0.0f, 3.0f, 0.0f };
	const gfloat vel[3] = { 0.0f, -40.0f, 0.0f };
	guint body_t = 0;
	guint body_b = 0;
	guint i;

	test_box_log_reset ();
	lrg_destruction_world_set_dynamics (w, dyn);
	g_assert_true (lrg_destruction_world_get_dynamics (w) == dyn);
	g_object_set (w, "contact-threshold", 5.0, NULL);
	/* the target sits on the floor; a heavy ball falls on it fast */
	g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_STATIC, 0.0f, 0.5f, pos_t, NULL, &body_t, NULL));
	g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_DYNAMIC, 200.0f, 0.4f, pos_b, NULL, &body_b, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (dyn, body_b, vel, NULL));
	lrg_destruction_world_bind_body (w, body_t, LRG_DESTRUCTIBLE (target));
	g_assert_true (lrg_destruction_world_get_body_owner (w, body_t) == LRG_DESTRUCTIBLE (target));
	g_assert_null (lrg_destruction_world_get_body_owner (w, body_b));

	/* step physics until the contact queues an impact, then apply it */
	for (i = 0; i < 60 && lrg_destruction_world_get_pending_count (w) == 0; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), >, 0);
	lrg_destruction_world_step (w, 1.0 / 60.0);
	g_assert_cmpuint (test_box_log->len, >, 0);
	g_assert_cmpint (target->state, !=, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* unbinding stops it */
	g_assert_true (lrg_destruction_world_unbind_body (w, body_t));
	g_assert_false (lrg_destruction_world_unbind_body (w, body_t));
	g_assert_null (lrg_destruction_world_get_body_owner (w, body_t));
}

static void
test_debris_forwarding (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion ((gdouble[3]) { 0, 2, 0 }, 4.0, 1.0e9);
	LrgDebrisManager *debris = lrg_destruction_world_get_debris_manager (w);
	TestBox *box;
	guint spawned = 0;
	guint state_changes = 0;
	guint piece;

	lrg_destruction_world_set_dynamics (w, dyn);
	g_assert_true (lrg_debris_manager_get_dynamics (debris) == dyn);
	box = add_box (w, box_at ("crate", 0, 2, 0, 0.5));
	g_signal_connect (w, "debris-spawned", G_CALLBACK (count_debris), &spawned);
	g_signal_connect (w, "state-changed", G_CALLBACK (count_state), &state_changes);

	lrg_destruction_world_apply_damage (w, blast, NULL);
	g_assert_cmpint (box->state, ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpuint (spawned, ==, 1);
	g_assert_cmpuint (state_changes, ==, 1);
	/* the manager has the piece, with the material's lifetime and the tag */
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 1);
	piece = lrg_debris_manager_find_piece (debris, "crate", 7);
	g_assert_cmpuint (piece, !=, 0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (debris, piece), ==, box->debris_body);

	/* restore_all: destructibles intact, debris and queue gone, tick 0 */
	lrg_destruction_world_step (w, 0.1);
	lrg_destruction_world_queue_damage (w, blast, NULL);
	lrg_destruction_world_restore_all (w);
	g_assert_cmpint (box->state, ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_tick (w), ==, 0);
}

/* ==========================================================================
 * Log, determinism, rollback, saves
 * ========================================================================== */

/* make_level:
 * A row of boxes of different materials. */
static LrgDestructionWorld *
make_level (void)
{
	LrgDestructionWorld *w = lrg_destruction_world_new ();
	const gchar *mats[] = { "concrete", "wood", "glass", "brick", "metal" };
	guint i;

	for (i = 0; i < 10; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("box-%u", i);
		gdouble mn[3] = { (gdouble) i * 2.0, 0.0, 0.0 };
		gdouble mx[3] = { (gdouble) i * 2.0 + 1.0, 1.0, 1.0 };

		add_box (w, test_box_new (id, mn, mx, mats[i % 5]));
	}
	return w;
}

static void
test_log_replay (void)
{
	g_autoptr(LrgDestructionWorld) live = make_level ();
	g_autoptr(LrgDestructionWorld) replay = make_level ();
	GRand *rng = g_rand_new_with_seed (5);
	GPtrArray *log;
	guint i;
	guint64 tick = 0;

	lrg_destruction_world_set_recording (live, TRUE);
	g_assert_true (lrg_destruction_world_get_log (live)->len == 0);
	/* random events over 60 steps */
	for (i = 0; i < 60; i++)
	{
		if (g_rand_int_range (rng, 0, 3) == 0)
		{
			gdouble p[3] = { g_rand_double_range (rng, -2, 22), 0.5, 0.5 };
			g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_explosion (p, g_rand_double_range (rng, 0.5, 4.0),
			                                                              g_rand_double_range (rng, 1e3, 1e6));

			e->seed = g_rand_int (rng);
			lrg_destruction_world_queue_damage (live, e, NULL);
		}
		lrg_destruction_world_step (live, 1.0 / 60.0);
	}
	log = lrg_destruction_world_get_log (live);
	g_assert_cmpuint (log->len, >, 0);

	/* the log, fed at each event's tick, gives the same world */
	i = 0;
	for (tick = 0; tick < 60; tick++)
	{
		while (i < log->len && ((LrgDamageEvent *) g_ptr_array_index (log, i))->tick == tick)
		{
			lrg_destruction_world_apply_damage (replay, g_ptr_array_index (log, i), NULL);
			i++;
		}
		lrg_destruction_world_step (replay, 1.0 / 60.0);
	}
	g_assert_cmpuint (lrg_destruction_world_checksum (replay), ==, lrg_destruction_world_checksum (live));

	lrg_destruction_world_clear_log (live);
	g_assert_cmpuint (lrg_destruction_world_get_log (live)->len, ==, 0);
	lrg_destruction_world_set_recording (live, FALSE);
	g_rand_free (rng);
}

/* save_world:
 * The world's state bytes. */
static GBytes *
save_world (LrgDestructionWorld *w)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w), b);
	return lrg_state_buffer_to_bytes (b);
}

static void
test_state_round_trip (void)
{
	g_autoptr(LrgDestructionWorld) w = make_level ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion ((gdouble[3]) { 4.5, 0.5, 0.5 }, 3.0, 2.0e5);
	g_autoptr(GBytes) saved = NULL;
	g_autoptr(LrgStateBuffer) b = NULL;
	g_autoptr(GError) error = NULL;
	guint64 sum;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (w)), ==, "destruction-world");
	lrg_destruction_world_apply_damage (w, blast, NULL);
	lrg_destruction_world_queue_damage (w, blast, NULL);
	lrg_destruction_world_step (w, 0.1);
	lrg_destruction_world_queue_damage (w, blast, NULL);   /* pending in the state */
	saved = save_world (w);
	sum = lrg_destruction_world_checksum (w);

	/* move on, then roll back */
	lrg_destruction_world_step (w, 0.1);
	lrg_destruction_world_apply_damage (w, blast, NULL);
	g_assert_cmpuint (lrg_destruction_world_checksum (w), !=, sum);
	b = lrg_state_buffer_new_from_bytes (saved);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), b, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destruction_world_checksum (w), ==, sum);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_tick (w), ==, 1);
}

static void
test_state_failed_load_changes_nothing (void)
{
	g_autoptr(LrgDestructionWorld) w = make_level ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion ((gdouble[3]) { 4.5, 0.5, 0.5 }, 3.0, 2.0e5);
	g_autoptr(GBytes) saved = NULL;
	g_autoptr(GError) error = NULL;
	TestBox *last;
	guint64 sum;
	gsize   n;
	gsize   cut;

	lrg_destruction_world_apply_damage (w, blast, NULL);
	saved = save_world (w);
	lrg_destruction_world_restore_all (w);
	lrg_destruction_world_step (w, 0.5);
	sum = lrg_destruction_world_checksum (w);

	/* the last destructible refuses its state: everything is put back */
	last = TEST_BOX (lrg_destruction_world_get_nth (w, lrg_destruction_world_get_count (w) - 1));
	last->fail_load = TRUE;
	{
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (saved);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), b, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	last->fail_load = FALSE;
	g_assert_cmpuint (lrg_destruction_world_checksum (w), ==, sum);

	/* every truncation fails without changing anything */
	g_bytes_get_data (saved, &n);
	for (cut = 0; cut < n; cut += 7)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (saved, 0, cut);
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (part);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), b, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_cmpuint (lrg_destruction_world_checksum (w), ==, sum);
	}
}

static void
test_state_mismatched_world (void)
{
	g_autoptr(LrgDestructionWorld) a = make_level ();
	g_autoptr(LrgDestructionWorld) b = lrg_destruction_world_new ();
	g_autoptr(GBytes) saved = save_world (a);
	g_autoptr(GError) error = NULL;

	/* fewer destructibles */
	add_box (b, box_at ("box-0", 0, 0, 0, 1));
	{
		g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new_from_bytes (saved);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), buf, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* same count, other ids */
	{
		g_autoptr(LrgDestructionWorld) c = lrg_destruction_world_new ();
		g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new_from_bytes (saved);
		guint i;

		for (i = 0; i < 10; i++)
		{
			g_autofree gchar *id = g_strdup_printf ("other-%u", i);

			add_box (c, box_at (id, i, 0, 0, 0.5));
		}
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (c), buf, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
	}
}

/* write_null_block:
 * The state buffer's NULL marker where a data block belongs (never
 * written by the world itself: a crafted or damaged state). */
static void
write_null_block (LrgStateBuffer *b)
{
	lrg_state_buffer_write_uint32 (b, 0xffffffffu);
}

static void
test_state_null_blocks (void)
{
	g_autoptr(LrgDestructionWorld) w = make_level ();
	guint64 sum = lrg_destruction_world_checksum (w);
	guint   where;

	/* a NULL block as the queued event, the debris state or a
	 * destructible's state: refused as corrupt, nothing changed */
	for (where = 0; where < 3; where++)
	{
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
		g_autoptr(GError) error = NULL;
		g_autoptr(LrgDebrisManager) dm = lrg_debris_manager_new ();
		const guint8 *data;
		gsize size = 0;
		guint i;

		lrg_state_buffer_write_uint64 (b, 5);
		lrg_state_buffer_write_uint32 (b, where == 0 ? 1 : 0);
		if (where == 0)
			write_null_block (b);
		if (where == 1)
			write_null_block (b);
		else
		{
			g_autoptr(LrgStateBuffer) inner = lrg_state_buffer_new ();

			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (dm), inner);
			data = lrg_state_buffer_get_data (inner, &size);
			lrg_state_buffer_write_data (b, data, size);
		}
		lrg_state_buffer_write_uint32 (b, lrg_destruction_world_get_count (w));
		for (i = 0; i < lrg_destruction_world_get_count (w); i++)
		{
			LrgDestructible *d = lrg_destruction_world_get_nth (w, i);

			lrg_state_buffer_write_string (b, lrg_destructible_get_destructible_id (d));
			if (where == 2 && i == 3)
				write_null_block (b);
			else
			{
				g_autoptr(LrgStateBuffer) inner = lrg_state_buffer_new ();

				lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (d), inner);
				data = lrg_state_buffer_get_data (inner, &size);
				lrg_state_buffer_write_data (b, data, size);
			}
		}
		lrg_state_buffer_rewind (b);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), b, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_assert_cmpuint (lrg_destruction_world_checksum (w), ==, sum);
	}
}

static void
test_contact_both_bound (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	TestBox *lower = add_box (w, box_at ("lower", 0, 0.5, 0, 0.5));
	TestBox *upper = add_box (w, box_at ("upper", 0, 2.0, 0, 0.5));
	const gfloat pos_l[3] = { 0.0f, 0.5f, 0.0f };
	const gfloat pos_u[3] = { 0.0f, 2.0f, 0.0f };
	const gfloat vel[3] = { 0.0f, -40.0f, 0.0f };
	guint body_l = 0;
	guint body_u = 0;
	guint i;

	lrg_destruction_world_set_dynamics (w, dyn);
	g_object_set (w, "contact-threshold", 5.0, NULL);
	g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_STATIC, 0.0f, 0.5f, pos_l, NULL, &body_l, NULL));
	g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_DYNAMIC, 200.0f, 0.5f, pos_u, NULL, &body_u, NULL));
	lrg_dynamics_world_set_linear_velocity (dyn, body_u, vel, NULL);
	lrg_destruction_world_bind_body (w, body_l, LRG_DESTRUCTIBLE (lower));
	lrg_destruction_world_bind_body (w, body_u, LRG_DESTRUCTIBLE (upper));

	/* the first contact queues exactly one event (it reaches both by area) */
	for (i = 0; i < 60 && lrg_destruction_world_get_pending_count (w) == 0; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 1);

	/* unbinding both stops new events */
	lrg_destruction_world_step (w, 1.0 / 60.0);
	lrg_destruction_world_unbind_body (w, body_l);
	lrg_destruction_world_unbind_body (w, body_u);
	lrg_dynamics_world_set_linear_velocity (dyn, body_u, vel, NULL);
	for (i = 0; i < 30; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);
}

static void
on_damaged_remove_self (LrgDestructionWorld   *w,
                        LrgDestructible       *d,
                        const LrgDamageEvent  *e,
                        const LrgDamageResult *r,
                        gpointer               user_data)
{
	lrg_destruction_world_remove (w, d);
}

static void
on_state_remove_other (LrgDestructionWorld  *w,
                       LrgDestructible      *d,
                       LrgDestructibleState  o,
                       LrgDestructibleState  n,
                       gpointer              user_data)
{
	LrgDestructible *victim = lrg_destruction_world_lookup (w, user_data);

	if (victim != NULL && victim != d)
		lrg_destruction_world_remove (w, victim);
}

static void
test_remove_current_and_in_step (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion ((gdouble[3]) { 0, 0, 0 }, 6.0, 5.0e6);
	gulong id;

	/* every target removes itself from ::damaged */
	add_box (w, box_at ("a", 1, 0, 0, 0.5));
	add_box (w, box_at ("b", -1, 0, 0, 0.5));
	id = g_signal_connect (w, "damaged", G_CALLBACK (on_damaged_remove_self), NULL);
	g_assert_cmpuint (lrg_destruction_world_apply_damage (w, blast, NULL), ==, 2);
	g_assert_cmpuint (lrg_destruction_world_get_count (w), ==, 0);
	g_signal_handler_disconnect (w, id);

	/* a state change during restore_all removes a later destructible */
	add_box (w, box_at ("c", 1, 0, 0, 0.5));
	add_box (w, box_at ("d", -1, 0, 0, 0.5));
	lrg_destruction_world_apply_damage (w, blast, NULL);
	g_signal_connect (w, "state-changed", G_CALLBACK (on_state_remove_other), (gpointer) "d");
	lrg_destruction_world_restore_all (w);
	lrg_destruction_world_step (w, 0.1);
	g_assert_cmpuint (lrg_destruction_world_get_count (w), ==, 1);
}

static void
test_saveable (void)
{
	g_autoptr(LrgDestructionWorld) w = make_level ();
	g_autoptr(LrgDestructionWorld) fresh = make_level ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion ((gdouble[3]) { 8.5, 0.5, 0.5 }, 3.0, 5.0e5);
	g_autoptr(LrgSaveContext) save = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) load = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *yaml = NULL;

	lrg_destruction_world_apply_damage (w, blast, NULL);
	lrg_destruction_world_step (w, 0.25);
	g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (w)), ==, "destruction-world");

	/* through a real save document */
	lrg_save_context_begin_section (save, "destruction-world");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (w), save, &error));
	lrg_save_context_end_section (save);
	yaml = lrg_save_context_to_string (save, &error);
	g_assert_no_error (error);
	load = lrg_save_context_new_for_load (yaml, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (load, "destruction-world"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (fresh), load, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destruction_world_checksum (fresh), ==, lrg_destruction_world_checksum (w));
}

int
main (int   argc,
      char *argv[])
{
	int ret;

	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/world/add-remove", test_add_remove);
	g_test_add_func ("/destruction/world/query-fuzz", test_query_fuzz);
	g_test_add_func ("/destruction/world/flat-ignores-z", test_flat_ignores_z);
	g_test_add_func ("/destruction/world/dispatch-order", test_dispatch_order);
	g_test_add_func ("/destruction/world/invalid-and-failing", test_invalid_and_failing);
	g_test_add_func ("/destruction/world/remove-during-delivery", test_remove_during_delivery);
	g_test_add_func ("/destruction/world/queue-and-budget", test_queue_and_budget);
	g_test_add_func ("/destruction/world/contact-damage", test_contact_damage);
	g_test_add_func ("/destruction/world/contact-scale", test_contact_scale);
	g_test_add_func ("/destruction/world/debris-forwarding", test_debris_forwarding);
	g_test_add_func ("/destruction/world/log-replay", test_log_replay);
	g_test_add_func ("/destruction/world/state-round-trip", test_state_round_trip);
	g_test_add_func ("/destruction/world/state-failed-load", test_state_failed_load_changes_nothing);
	g_test_add_func ("/destruction/world/state-mismatched-world", test_state_mismatched_world);
	g_test_add_func ("/destruction/world/state-null-blocks", test_state_null_blocks);
	g_test_add_func ("/destruction/world/contact-both-bound", test_contact_both_bound);
	g_test_add_func ("/destruction/world/remove-current-and-in-step", test_remove_current_and_in_step);
	g_test_add_func ("/destruction/world/saveable", test_saveable);

	ret = g_test_run ();
	test_box_log_free ();
	return ret;
}
