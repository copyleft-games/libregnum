/* test-ai-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * AI that reacts to destruction, with real destructibles (the TestBox of
 * destruction-fixture.h in a real LrgDestructionWorld):
 *
 *   - LrgDestructionSense: hearing falloff and radius, agents served in
 *     registration order, facts only after a step, threat decay, idle
 *     steps that touch no blackboard, cover lost for the registered
 *     cover only, unsafe inside a damaged structure, path-changed, cover
 *     evaluation before and after a wall falls, the event memory,
 *     agents added and removed from signal handlers, state round trips
 *     (rollback restores the blackboards), refused loads, determinism;
 *   - the breach planner: tracing, wood chosen over concrete, walking
 *     round when it is quicker, impossible and clear cases, hits that
 *     match what applying the events really takes, argument checks;
 *   - the leaves: the three conditions, the breach action running to
 *     success with the wall through, failing cleanly without a world,
 *     giving up, and loading from a .rbt document.
 */

#include "destruction-fixture.h"

#define STEP (1.0 / 60.0)

/* arguments that are not numbers, a load direction, a point in a wall */
static const gdouble nan3[3] = { NAN, 0.0, 0.0 };
static const gdouble down3[3] = { 0.0, -1.0, 0.0 };
static const gdouble in_wall[3] = { 5.0, 1.0, 0.0 };
static const gdouble wood_middle[3] = { 5.0, 1.0, 3.0 };

/* ==========================================================================
 * Fixtures
 * ========================================================================== */

/* add_wall:
 * A TestBox @lo .. @hi of @material in @w; the world owns it. */
static TestBox *
add_wall (LrgDestructionWorld *w,
          const gchar         *id,
          gdouble              x0,
          gdouble              y0,
          gdouble              z0,
          gdouble              x1,
          gdouble              y1,
          gdouble              z1,
          const gchar         *material)
{
	g_autoptr(GError) error = NULL;
	gdouble  mn[3] = { x0, y0, z0 };
	gdouble  mx[3] = { x1, y1, z1 };
	TestBox *b = test_box_new (id, mn, mx, material);

	g_assert_true (lrg_destruction_world_add (w, LRG_DESTRUCTIBLE (b), &error));
	g_assert_no_error (error);
	g_object_unref (b);
	return b;
}

/* blast:
 * Applies an explosion now. */
static void
blast (LrgDestructionWorld *w,
       gdouble              x,
       gdouble              y,
       gdouble              z,
       gdouble              radius,
       gdouble              energy)
{
	gdouble                   p[3] = { x, y, z };
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_explosion (p, radius, energy);
	g_autoptr(GError)         error = NULL;

	g_assert_nonnull (e);
	lrg_destruction_world_apply_damage (w, e, &error);
	g_assert_no_error (error);
}

static gint
compare_strings (gconstpointer a,
                 gconstpointer b)
{
	return strcmp (*(const gchar * const *) a, *(const gchar * const *) b);
}

/* dump_sorted:
 * Every key and value of a blackboard, keys sorted: "k=v;k=v;". Objects
 * print by type only, so two runs compare equal. */
static gchar *
dump_sorted (LrgBlackboard *bb)
{
	g_auto(GStrv) keys = lrg_blackboard_dup_keys (bb);
	GString      *out = g_string_new (NULL);
	guint         n = g_strv_length (keys);
	guint         i;

	qsort (keys, n, sizeof (gchar *), compare_strings);
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *text = lrg_blackboard_get_value_type (bb, keys[i]) == G_TYPE_OBJECT
		                         ? g_strdup ("object") : lrg_blackboard_dup_value_text (bb, keys[i]);

		g_string_append_printf (out, "%s=%s;", keys[i], text);
	}
	return g_string_free (out, FALSE);
}

static gfloat
bbf (LrgBlackboard *bb,
     const gchar   *key)
{
	g_assert_true (lrg_blackboard_has_key (bb, key));
	return lrg_blackboard_get_float (bb, key, -999.0f);
}

/* ==========================================================================
 * Sense: hearing
 * ========================================================================== */

static void
test_hearing (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = lrg_destruction_sense_new (w);
	g_autoptr(LrgBlackboard) near = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) edge = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) far = lrg_blackboard_new ();
	g_autoptr(GError) error = NULL;
	const gdouble p_near[3] = { 10.0, 0.0, 0.0 };
	const gdouble p_edge[3] = { 0.0, 0.0, 40.0 };
	const gdouble p_far[3] = { 0.0, 50.0, 0.0 };
	const gdouble origin[3] = { 0.0, 0.0, 0.0 };
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_explosion (origin, 2.0, 1.0e6);
	g_autoptr(LrgDamageEvent) weak = lrg_damage_event_new_explosion (origin, 2.0, 2.5e5);
	g_autoptr(LrgDamageEvent) load = lrg_damage_event_new_crush (origin, down3, 5000.0, 1.0);
	guint64 serial;

	g_assert_true (lrg_destruction_sense_get_world (s) == w);
	g_assert_true (lrg_destruction_sense_add_agent (s, 1, near, 40.0, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_destruction_sense_add_agent (s, 2, edge, 40.0, NULL));
	g_assert_true (lrg_destruction_sense_add_agent (s, 3, far, 40.0, NULL));
	g_assert_cmpuint (lrg_destruction_sense_get_agent_count (s), ==, 3);
	g_assert_true (lrg_destruction_sense_has_agent (s, 2));
	g_assert_false (lrg_destruction_sense_has_agent (s, 9));
	g_assert_true (lrg_destruction_sense_set_agent_position (s, 1, p_near));
	g_assert_true (lrg_destruction_sense_set_agent_position (s, 2, p_edge));
	g_assert_true (lrg_destruction_sense_set_agent_position (s, 3, p_far));

	/* the formula, directly: reference energy at a quarter of the radius */
	g_assert_cmpfloat_with_epsilon (lrg_destruction_sense_loudness (s, e, p_near, 40.0), 0.75, 1e-12);
	g_assert_cmpfloat (lrg_destruction_sense_loudness (s, e, p_edge, 40.0), ==, 0.0);
	g_assert_cmpfloat (lrg_destruction_sense_loudness (s, e, p_far, 40.0), ==, 0.0);
	/* a quarter of the reference energy is a quarter as loud */
	g_assert_cmpfloat_with_epsilon (lrg_destruction_sense_loudness (s, weak, p_near, 40.0), 0.1875, 1e-12);
	/* a pure load has no energy: silent; a bad radius hears nothing */
	g_assert_cmpfloat (lrg_destruction_sense_loudness (s, load, p_near, 40.0), ==, 0.0);
	g_assert_cmpfloat (lrg_destruction_sense_loudness (s, e, p_near, 0.0), ==, 0.0);
	/* per-kind loudness */
	g_assert_cmpfloat (lrg_destruction_sense_get_kind_loudness (s, LRG_DAMAGE_KIND_EXPLOSION), ==, 1.0);
	lrg_destruction_sense_set_kind_loudness (s, LRG_DAMAGE_KIND_EXPLOSION, 0.5);
	g_assert_cmpfloat_with_epsilon (lrg_destruction_sense_loudness (s, e, p_near, 40.0), 0.375, 1e-12);
	lrg_destruction_sense_set_kind_loudness (s, LRG_DAMAGE_KIND_EXPLOSION, 1.0);

	/* nothing is written before a step, not by registering, not by the blast */
	g_assert_cmpuint (lrg_blackboard_get_size (near), ==, 0);
	blast (w, 0, 0, 0, 2.0, 1.0e6);
	g_assert_cmpuint (lrg_destruction_sense_get_pending_count (s), ==, 1);
	g_assert_cmpuint (lrg_blackboard_get_size (near), ==, 0);
	g_assert_cmpfloat (lrg_destruction_sense_get_threat (s, 1), ==, 0.0);

	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (lrg_destruction_sense_get_pending_count (s), ==, 0);
	g_assert_true (lrg_blackboard_get_bool (near, LRG_DESTRUCTION_KEY_HEARD, FALSE));
	g_assert_cmpfloat_with_epsilon (bbf (near, LRG_DESTRUCTION_KEY_BLAST_LOUDNESS), 0.75, 1e-6);
	g_assert_cmpfloat_with_epsilon (bbf (near, LRG_DESTRUCTION_KEY_THREAT), 0.75, 1e-6);
	g_assert_cmpfloat (bbf (near, LRG_DESTRUCTION_KEY_BLAST_ENERGY), ==, 1.0e6f);
	g_assert_cmpfloat (bbf (near, LRG_DESTRUCTION_KEY_BLAST_X), ==, 0.0f);
	g_assert_cmpfloat (bbf (near, LRG_DESTRUCTION_KEY_BLAST_Y), ==, 0.0f);
	g_assert_cmpfloat (bbf (near, LRG_DESTRUCTION_KEY_BLAST_Z), ==, 0.0f);
	g_assert_cmpint (lrg_blackboard_get_int (near, LRG_DESTRUCTION_KEY_BLAST_KIND, -5), ==,
	                 LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpint (lrg_blackboard_get_int (near, LRG_DESTRUCTION_KEY_BLAST_TICK, -5), ==, 0);
	g_assert_cmpfloat_with_epsilon (lrg_destruction_sense_get_threat (s, 1), 0.75, 1e-12);
	/* at the radius and past it: baseline facts, nothing heard */
	g_assert_false (lrg_blackboard_get_bool (edge, LRG_DESTRUCTION_KEY_HEARD, TRUE));
	g_assert_cmpfloat (bbf (edge, LRG_DESTRUCTION_KEY_THREAT), ==, 0.0f);
	g_assert_cmpint (lrg_blackboard_get_int (edge, LRG_DESTRUCTION_KEY_BLAST_KIND, -5), ==, -1);
	g_assert_false (lrg_blackboard_get_bool (far, LRG_DESTRUCTION_KEY_HEARD, TRUE));
	g_assert_cmpfloat (lrg_destruction_sense_get_threat (s, 99), ==, 0.0);

	/* decay: 0.25 a second, linear, down to 0 and no further */
	lrg_destruction_sense_step (s, 1.0);
	g_assert_false (lrg_blackboard_get_bool (near, LRG_DESTRUCTION_KEY_HEARD, TRUE));
	g_assert_cmpfloat_with_epsilon (bbf (near, LRG_DESTRUCTION_KEY_THREAT), 0.5, 1e-6);
	/* the last blast stays known */
	g_assert_cmpfloat_with_epsilon (bbf (near, LRG_DESTRUCTION_KEY_BLAST_LOUDNESS), 0.75, 1e-6);
	lrg_destruction_sense_step (s, 1.0);
	lrg_destruction_sense_step (s, 1.5);
	g_assert_cmpfloat (bbf (near, LRG_DESTRUCTION_KEY_THREAT), ==, 0.0f);
	lrg_destruction_sense_step (s, 1.0);
	g_assert_cmpfloat (bbf (near, LRG_DESTRUCTION_KEY_THREAT), ==, 0.0f);

	/* an idle step writes to no blackboard */
	serial = lrg_blackboard_get_serial (near) + lrg_blackboard_get_serial (edge);
	lrg_destruction_sense_step (s, STEP);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (lrg_blackboard_get_serial (near) + lrg_blackboard_get_serial (edge), ==, serial);

	/* threat adds up and is capped at 1 */
	blast (w, 0, 0, 0, 2.0, 1.0e6);
	blast (w, 0, 0, 0, 2.0, 1.0e6);
	lrg_destruction_sense_step (s, 0.0);
	g_assert_cmpfloat (bbf (near, LRG_DESTRUCTION_KEY_THREAT), ==, 1.0f);

	/* failures */
	g_assert_false (lrg_destruction_sense_add_agent (s, 1, near, 40.0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	g_assert_false (lrg_destruction_sense_add_agent (s, 7, near, 0.0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_destruction_sense_add_agent (s, 7, near, NAN, NULL));
	g_assert_false (lrg_destruction_sense_set_agent_position (s, 99, p_near));
	g_assert_false (lrg_destruction_sense_set_agent_position (s, 1, nan3));
	g_assert_false (lrg_destruction_sense_set_agent_goal (s, 99, p_near));
	g_assert_false (lrg_destruction_sense_set_cover (s, 99, "x", NULL));
	g_assert_false (lrg_destruction_sense_set_cover (s, 1, "", NULL));
	g_assert_null (lrg_destruction_sense_get_cover (s, 99, NULL));
	g_assert_false (lrg_destruction_sense_remove_agent (s, 99));
	g_assert_true (lrg_destruction_sense_remove_agent (s, 2));
	g_assert_cmpuint (lrg_destruction_sense_get_agent_count (s), ==, 2);
	g_assert_false (lrg_destruction_sense_has_agent (s, 2));
}

/* ==========================================================================
 * Sense: order, and agents changing under a signal
 * ========================================================================== */

typedef struct
{
	LrgDestructionSense *sense;
	GArray              *order;      /* guint64 ids in the order "heard" fired */
	guint64              remove_on;  /* when this agent hears ... */
	guint64              victim;     /* ... remove this one */
	guint64              add;        /* ... and add this one (0 = none) */
	LrgBlackboard       *add_bb;
} OrderLog;

static void
on_heard (LrgDestructionSense *sense,
          guint64              agent_id,
          gdouble              loudness,
          gpointer             user_data)
{
	OrderLog *log = user_data;

	g_assert_cmpfloat (loudness, >, 0.0);
	g_array_append_val (log->order, agent_id);
	if (log->remove_on != 0 && agent_id == log->remove_on)
	{
		g_assert_true (lrg_destruction_sense_remove_agent (sense, log->victim));
		if (log->add != 0)
			g_assert_true (lrg_destruction_sense_add_agent (sense, log->add, log->add_bb, 100.0, NULL));
	}
}

static void
test_order_and_reentrancy (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = lrg_destruction_sense_new (w);
	g_autoptr(LrgBlackboard) b30 = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) b10 = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) b20 = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) b99 = lrg_blackboard_new ();
	g_autoptr(GArray) order = g_array_new (FALSE, FALSE, sizeof (guint64));
	OrderLog log = { s, order, 0, 0, 0, b99 };

	/* ids in an order unrelated to their values */
	g_assert_true (lrg_destruction_sense_add_agent (s, 30, b30, 100.0, NULL));
	g_assert_true (lrg_destruction_sense_add_agent (s, 10, b10, 100.0, NULL));
	g_assert_true (lrg_destruction_sense_add_agent (s, 20, b20, 100.0, NULL));
	g_signal_connect (s, "heard", G_CALLBACK (on_heard), &log);

	blast (w, 1, 0, 0, 2.0, 1.0e6);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (order->len, ==, 3);
	g_assert_cmpuint (g_array_index (order, guint64, 0), ==, 30);
	g_assert_cmpuint (g_array_index (order, guint64, 1), ==, 10);
	g_assert_cmpuint (g_array_index (order, guint64, 2), ==, 20);

	/* the first agent's handler removes the second and adds a new one:
	 * the removed one gets no signal, the new one waits for the next step */
	g_array_set_size (order, 0);
	log.remove_on = 30;
	log.victim = 10;
	log.add = 99;
	blast (w, 1, 0, 0, 2.0, 1.0e6);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (order->len, ==, 2);
	g_assert_cmpuint (g_array_index (order, guint64, 0), ==, 30);
	g_assert_cmpuint (g_array_index (order, guint64, 1), ==, 20);
	g_assert_false (lrg_destruction_sense_has_agent (s, 10));
	g_assert_true (lrg_destruction_sense_has_agent (s, 99));
	g_assert_cmpuint (lrg_destruction_sense_get_agent_count (s), ==, 3);
	g_assert_cmpuint (lrg_blackboard_get_size (b99), ==, 0);

	/* an agent removing itself; then the order is 30 (gone after), 20, 99 */
	g_array_set_size (order, 0);
	log.remove_on = 30;
	log.victim = 30;
	log.add = 0;
	blast (w, 1, 0, 0, 2.0, 1.0e6);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (order->len, ==, 3);
	g_assert_cmpuint (g_array_index (order, guint64, 0), ==, 30);
	g_assert_cmpuint (g_array_index (order, guint64, 1), ==, 20);
	g_assert_cmpuint (g_array_index (order, guint64, 2), ==, 99);
	g_assert_cmpuint (lrg_destruction_sense_get_agent_count (s), ==, 2);
	g_assert_true (lrg_blackboard_get_bool (b99, LRG_DESTRUCTION_KEY_HEARD, FALSE));

	/* and the survivors are still served, in order */
	g_array_set_size (order, 0);
	log.remove_on = 0;
	blast (w, 1, 0, 0, 2.0, 1.0e6);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (order->len, ==, 2);
	g_assert_cmpuint (g_array_index (order, guint64, 0), ==, 20);
	g_assert_cmpuint (g_array_index (order, guint64, 1), ==, 99);
}

/* ==========================================================================
 * Sense: cover, unsafe, path
 * ========================================================================== */

static void
count_cover_lost (LrgDestructionSense *sense,
                  guint64              agent_id,
                  const gchar         *destructible_id,
                  gpointer             user_data)
{
	GString *log = user_data;

	g_string_append_printf (log, "%" G_GUINT64_FORMAT ":%s;", agent_id, destructible_id);
}

static void
test_cover_lost (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = lrg_destruction_sense_new (w);
	g_autoptr(LrgBlackboard) ba = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) bb = lrg_blackboard_new ();
	g_autoptr(GString) lost = g_string_new (NULL);
	const gdouble behind_a[3] = { 0.0, 0.5, 1.0 };
	gdouble got[3];
	TestBox *a = add_wall (w, "cover-a", -1, 0, -0.2, 1, 1, 0.2, "concrete");
	TestBox *b = add_wall (w, "cover-b", 19, 0, -0.2, 21, 1, 0.2, "wood");

	g_signal_connect (s, "cover-lost", G_CALLBACK (count_cover_lost), lost);
	lrg_destruction_sense_add_agent (s, 1, ba, 30.0, NULL);
	lrg_destruction_sense_add_agent (s, 2, bb, 30.0, NULL);
	g_assert_true (lrg_destruction_sense_set_cover (s, 1, "cover-a", behind_a));
	g_assert_true (lrg_destruction_sense_set_cover (s, 2, "cover-b", NULL));
	g_assert_cmpstr (lrg_destruction_sense_get_cover (s, 1, got), ==, "cover-a");
	g_assert_cmpfloat (got[2], ==, 1.0);
	g_assert_cmpstr (lrg_destruction_sense_get_cover (s, 2, NULL), ==, "cover-b");

	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (ba, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE));
	g_assert_cmpint (lrg_blackboard_get_int (ba, LRG_DESTRUCTION_KEY_COVER_STATE, -9), ==,
	                 LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE));

	/* b's cover is blown up; a's only scratched */
	blast (w, 20, 0.5, 0, 1.5, 5.0e6);
	blast (w, 0, 0.5, 0, 1.0, 2.0e4);
	g_assert_cmpint (b->state, ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpint (a->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	/* still nothing on the blackboards */
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE));
	lrg_destruction_sense_step (s, STEP);
	g_assert_true (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_COVER_LOST, FALSE));
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_DESTRUCTION_KEY_COVER_STATE, -9), ==,
	                 LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_false (lrg_blackboard_get_bool (ba, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE));
	g_assert_cmpint (lrg_blackboard_get_int (ba, LRG_DESTRUCTION_KEY_COVER_STATE, -9), ==,
	                 LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_cmpstr (lost->str, ==, "2:cover-b;");

	/* signalled once, not every step */
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpstr (lost->str, ==, "2:cover-b;");

	/* moving to standing cover clears the fact; cover that is not in the
	 * world is lost at once; no cover is not lost */
	g_assert_true (lrg_destruction_sense_set_cover (s, 2, "cover-a", NULL));
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE));
	g_assert_true (lrg_destruction_sense_set_cover (s, 2, "no-such-wall", NULL));
	lrg_destruction_sense_step (s, STEP);
	g_assert_true (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_COVER_LOST, FALSE));
	g_assert_cmpstr (lost->str, ==, "2:cover-b;2:no-such-wall;");
	g_assert_true (lrg_destruction_sense_set_cover (s, 2, NULL, NULL));
	g_assert_null (lrg_destruction_sense_get_cover (s, 2, NULL));
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE));
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_DESTRUCTION_KEY_COVER_STATE, -9), ==, -1);

	/* a wall taken out of the world: resync notices */
	g_assert_true (lrg_destruction_world_remove (w, LRG_DESTRUCTIBLE (a)));
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (ba, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE));
	lrg_destruction_sense_resync (s);
	lrg_destruction_sense_step (s, STEP);
	g_assert_true (lrg_blackboard_get_bool (ba, LRG_DESTRUCTION_KEY_COVER_LOST, FALSE));
}

static void
test_unsafe (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = lrg_destruction_sense_new (w);
	g_autoptr(LrgBlackboard) inside = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) outside = lrg_blackboard_new ();
	const gdouble p_in[3] = { 0.0, 1.0, 0.0 };
	const gdouble p_edge[3] = { 3.4, 1.0, 0.0 };   /* 0.4 m outside: inside the 0.5 m margin */
	const gdouble p_out[3] = { 20.0, 1.0, 0.0 };
	TestBox *house = add_wall (w, "house", -3, 0, -3, 3, 3, 3, "concrete");
	TestBox *annex = add_wall (w, "annex", -1, 0, -1, 8, 3, 1, "concrete");

	lrg_destruction_sense_add_agent (s, 1, inside, 5.0, NULL);
	lrg_destruction_sense_add_agent (s, 2, outside, 5.0, NULL);
	lrg_destruction_sense_set_agent_position (s, 1, p_in);
	lrg_destruction_sense_set_agent_position (s, 2, p_out);
	lrg_destruction_sense_step (s, STEP);
	/* an intact structure is safe */
	g_assert_false (lrg_blackboard_get_bool (inside, LRG_DESTRUCTION_KEY_UNSAFE, TRUE));
	g_assert_cmpstr (lrg_blackboard_get_string (inside, LRG_DESTRUCTION_KEY_UNSAFE_ID), ==, "");

	/* damaged, not destroyed (far from both agents' ears: only the state counts) */
	blast (w, -3, 1.5, 3, 2.0, 1.0e6);
	g_assert_cmpint (house->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_cmpint (annex->state, ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	lrg_destruction_sense_step (s, STEP);
	g_assert_true (lrg_blackboard_get_bool (inside, LRG_DESTRUCTION_KEY_UNSAFE, FALSE));
	g_assert_cmpstr (lrg_blackboard_get_string (inside, LRG_DESTRUCTION_KEY_UNSAFE_ID), ==, "house");
	g_assert_false (lrg_blackboard_get_bool (outside, LRG_DESTRUCTION_KEY_UNSAFE, TRUE));

	/* the margin; then walking out */
	lrg_destruction_sense_set_agent_position (s, 1, p_edge);
	lrg_destruction_sense_step (s, STEP);
	g_assert_true (lrg_blackboard_get_bool (inside, LRG_DESTRUCTION_KEY_UNSAFE, FALSE));
	lrg_destruction_sense_set_agent_position (s, 1, p_out);
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (inside, LRG_DESTRUCTION_KEY_UNSAFE, TRUE));

	/* two unsafe structures at once: the smaller id is reported */
	blast (w, 8, 1.5, 0, 1.0, 1.0e6);
	g_assert_cmpint (annex->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	lrg_destruction_sense_set_agent_position (s, 1, p_in);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpstr (lrg_blackboard_get_string (inside, LRG_DESTRUCTION_KEY_UNSAFE_ID), ==, "annex");

	/* repaired: safe again (the restore's state change is heard) */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (annex));
	lrg_destructible_restore (LRG_DESTRUCTIBLE (house));
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (inside, LRG_DESTRUCTION_KEY_UNSAFE, TRUE));

	/* a sense created over an already damaged world knows at once */
	blast (w, -3, 1.5, 3, 2.0, 1.0e6);
	{
		g_autoptr(LrgDestructionSense) late = lrg_destruction_sense_new (w);
		g_autoptr(LrgBlackboard)       bb = lrg_blackboard_new ();

		lrg_destruction_sense_add_agent (late, 5, bb, 5.0, NULL);
		lrg_destruction_sense_set_agent_position (late, 5, p_in);
		lrg_destruction_sense_step (late, STEP);
		g_assert_true (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_UNSAFE, FALSE));
	}
}

static void
test_path_changed (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = lrg_destruction_sense_new (w);
	g_autoptr(LrgBlackboard) bb = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) idle = lrg_blackboard_new ();
	const gdouble start[3] = { 0.0, 1.0, 0.0 };
	const gdouble goal[3] = { 10.0, 1.0, 0.0 };

	add_wall (w, "on-path", 4.85, 0, -1, 5.15, 2, 1, "concrete");
	add_wall (w, "off-path", 4.85, 0, 30, 5.15, 2, 32, "concrete");
	lrg_destruction_sense_add_agent (s, 1, bb, 100.0, NULL);
	lrg_destruction_sense_add_agent (s, 2, idle, 100.0, NULL);   /* no goal */
	lrg_destruction_sense_set_agent_position (s, 1, start);
	lrg_destruction_sense_set_agent_position (s, 2, start);
	g_assert_true (lrg_destruction_sense_set_agent_goal (s, 1, goal));
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED, TRUE));

	/* a wall elsewhere changes: not this agent's business */
	blast (w, 5, 1, 31, 1.0, 1.0e5);
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED, TRUE));

	/* the wall on the way changes */
	blast (w, 5, 1, 0, 1.0, 1.0e5);
	lrg_destruction_sense_step (s, STEP);
	g_assert_true (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED, FALSE));
	g_assert_cmpstr (lrg_blackboard_get_string (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED_ID), ==, "on-path");
	g_assert_false (lrg_blackboard_get_bool (idle, LRG_DESTRUCTION_KEY_PATH_CHANGED, TRUE));

	/* it stays until the agent re-plans (sets its goal again) */
	lrg_destruction_sense_step (s, STEP);
	g_assert_true (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED, FALSE));
	g_assert_true (lrg_destruction_sense_set_agent_goal (s, 1, goal));
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED, TRUE));

	/* no goal: nothing to change */
	g_assert_true (lrg_destruction_sense_set_agent_goal (s, 1, NULL));
	blast (w, 5, 1, 0, 1.0, 5.0e6);
	lrg_destruction_sense_step (s, STEP);
	g_assert_false (lrg_blackboard_get_bool (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED, TRUE));
}

static void
test_evaluate_cover (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = lrg_destruction_sense_new (w);
	g_autoptr(GError) error = NULL;
	const gdouble threat[3] = { 0.0, 1.0, 0.0 };
	const gdouble behind_concrete[3] = { 6.0, 1.0, 0.0 };
	const gdouble behind_wood[3] = { 6.0, 1.0, 10.0 };
	const gdouble threat_wood[3] = { 0.0, 1.0, 10.0 };
	const gdouble open[3] = { 0.0, 1.0, -8.0 };
	const gdouble bad[3] = { INFINITY, 0.0, 0.0 };
	const gchar *id = "unset";
	gdouble score;
	TestBox *concrete = add_wall (w, "c", 4.85, 0, -1, 5.15, 2, 1, "concrete");

	add_wall (w, "wd", 4.85, 0, 9, 5.15, 2, 11, "wood");

	/* 30 cm of intact concrete is the reference: 1.0 */
	g_assert_true (lrg_destruction_sense_line_blocked (s, threat, behind_concrete));
	score = lrg_destruction_sense_evaluate_cover (s, behind_concrete, threat, &id, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (score, 1.0, 1e-9);
	g_assert_cmpstr (id, ==, "c");
	/* 30 cm of wood: 80 kJ/m3 * 0.3 m / 90 kJ/m2 */
	score = lrg_destruction_sense_evaluate_cover (s, behind_wood, threat_wood, &id, NULL);
	g_assert_cmpfloat_with_epsilon (score, 80.0e3 * 0.3 / 9.0e4, 1e-9);
	g_assert_cmpstr (id, ==, "wd");
	/* in the open */
	g_assert_false (lrg_destruction_sense_line_blocked (s, threat, open));
	score = lrg_destruction_sense_evaluate_cover (s, open, threat, &id, NULL);
	g_assert_cmpfloat (score, ==, 0.0);
	g_assert_null (id);

	/* damaged cover is worth less, by the state factor */
	blast (w, 5, 1, 0, 1.0, 2.0e4);
	g_assert_cmpint (concrete->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	score = lrg_destruction_sense_evaluate_cover (s, behind_concrete, threat, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (score, LRG_BREACH_STATE_FACTOR_DAMAGED, 1e-9);

	/* destroyed: no cover, line open */
	blast (w, 5, 1, 0, 1.0, 5.0e7);
	g_assert_cmpint (concrete->state, ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_false (lrg_destruction_sense_line_blocked (s, threat, behind_concrete));
	score = lrg_destruction_sense_evaluate_cover (s, behind_concrete, threat, &id, NULL);
	g_assert_cmpfloat (score, ==, 0.0);
	g_assert_null (id);

	/* a custom reference */
	g_object_set (s, "cover-reference", 80.0e3 * 0.3, NULL);
	score = lrg_destruction_sense_evaluate_cover (s, behind_wood, threat_wood, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (score, 1.0, 1e-9);

	score = lrg_destruction_sense_evaluate_cover (s, bad, threat, NULL, &error);
	g_assert_cmpfloat (score, ==, -1.0);
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
}

static void
test_memory (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = g_object_new (LRG_TYPE_DESTRUCTION_SENSE, "world", w,
	                                                 "memory-size", 4u, NULL);
	LrgDestructionSenseEvent ev[8];
	guint i;

	add_wall (w, "wall", 9, 0, -1, 11, 2, 1, "concrete");
	g_assert_cmpuint (lrg_destruction_sense_get_recent (s, NULL, 0), ==, 0);
	/* no agents at all: events are still remembered, when a step sees them */
	blast (w, 1, 0, 0, 1.0, 1.0e5);
	g_assert_cmpuint (lrg_destruction_sense_get_recent (s, ev, 8), ==, 0);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (lrg_destruction_sense_get_recent (s, ev, 8), ==, 1);
	g_assert_cmpfloat (ev[0].position[0], ==, 1.0);
	g_assert_cmpfloat (ev[0].energy, ==, 1.0e5);
	g_assert_cmpfloat_with_epsilon (ev[0].source_loudness, 0.1, 1e-12);
	g_assert_cmpint (ev[0].kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpuint (ev[0].changed, ==, 0);

	/* six more: the ring keeps the newest four, newest first */
	for (i = 2; i <= 7; i++)
		blast (w, (gdouble) i, 0, 0, 1.0, 1.0e5);
	blast (w, 10, 1, 0, 1.0, 1.0e5);   /* this one damages the wall */
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpuint (lrg_destruction_sense_get_recent (s, ev, 8), ==, 4);
	g_assert_cmpfloat (ev[0].position[0], ==, 10.0);
	g_assert_cmpuint (ev[0].changed, ==, 1);
	g_assert_cmpfloat (ev[1].position[0], ==, 7.0);
	g_assert_cmpfloat (ev[2].position[0], ==, 6.0);
	g_assert_cmpfloat (ev[3].position[0], ==, 5.0);
	/* a short buffer gets the newest and the full count */
	g_assert_cmpuint (lrg_destruction_sense_get_recent (s, ev, 2), ==, 4);
	g_assert_cmpfloat (ev[1].position[0], ==, 7.0);

	lrg_destruction_sense_clear_memory (s);
	g_assert_cmpuint (lrg_destruction_sense_get_recent (s, ev, 8), ==, 0);
}

/* ==========================================================================
 * Sense: state, rollback, determinism
 * ========================================================================== */

/* one scripted world: two walls, three agents, a fixed list of blasts */
typedef struct
{
	LrgDestructionWorld *w;
	LrgDestructionSense *s;
	LrgBlackboard       *bb[3];
} Scene;

static void
scene_init (Scene *sc)
{
	static const gdouble pos[3][3] = { { 6.0, 1.0, 0.0 }, { 0.0, 1.0, 3.0 }, { -30.0, 1.0, 0.0 } };
	static const gdouble goal[3] = { -5.0, 1.0, 0.0 };
	guint i;

	sc->w = lrg_destruction_world_new ();
	add_wall (sc->w, "front", 4.85, 0, -2, 5.15, 2, 2, "concrete");
	add_wall (sc->w, "bunker", -2, 0, 1, 2, 3, 5, "concrete");
	sc->s = lrg_destruction_sense_new (sc->w);
	for (i = 0; i < 3; i++)
	{
		sc->bb[i] = lrg_blackboard_new ();
		g_assert_true (lrg_destruction_sense_add_agent (sc->s, 100 + i, sc->bb[i], 25.0, NULL));
		lrg_destruction_sense_set_agent_position (sc->s, 100 + i, pos[i]);
	}
	lrg_destruction_sense_set_cover (sc->s, 100, "front", pos[0]);
	lrg_destruction_sense_set_agent_goal (sc->s, 100, goal);
}

static void
scene_clear (Scene *sc)
{
	guint i;

	g_clear_object (&sc->s);
	g_clear_object (&sc->w);
	for (i = 0; i < 3; i++)
		g_clear_object (&sc->bb[i]);
}

/* scene_step:
 * Tick @t of the script: queued blasts at fixed ticks, then the world's
 * step, then the sense's. */
static void
scene_step (Scene *sc,
            guint  t)
{
	gdouble p[3] = { 0.0, 1.0, 0.0 };
	g_autoptr(LrgDamageEvent) e = NULL;

	if (t == 3)
	{
		p[0] = 1.0;
		p[2] = 2.0;
		e = lrg_damage_event_new_explosion (p, 2.0, 4.0e5);   /* scratches the bunker */
	}
	else if (t == 10)
	{
		p[0] = 5.0;
		e = lrg_damage_event_new_explosion (p, 1.5, 4.0e5);   /* scratches the front wall */
	}
	else if (t == 20)
	{
		p[0] = 5.0;
		e = lrg_damage_event_new_explosion (p, 1.5, 5.0e7);   /* and takes it down */
	}
	if (e != NULL)
		g_assert_true (lrg_destruction_world_queue_damage (sc->w, e, NULL));
	lrg_destruction_world_step (sc->w, STEP);
	lrg_destruction_sense_step (sc->s, STEP);
}

/* scene_dump:
 * All three blackboards, in agent order. */
static gchar *
scene_dump (Scene *sc)
{
	g_autofree gchar *a = dump_sorted (sc->bb[0]);
	g_autofree gchar *b = dump_sorted (sc->bb[1]);
	g_autofree gchar *c = dump_sorted (sc->bb[2]);

	return g_strconcat (a, "|", b, "|", c, NULL);
}

static void
test_determinism (void)
{
	Scene one;
	Scene two;
	guint t;

	scene_init (&one);
	scene_init (&two);
	for (t = 0; t < 40; t++)
	{
		g_autofree gchar *a = NULL;
		g_autofree gchar *b = NULL;

		scene_step (&one, t);
		scene_step (&two, t);
		a = scene_dump (&one);
		b = scene_dump (&two);
		g_assert_cmpstr (a, ==, b);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (one.s)), ==,
		                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (two.s)));
	}
	/* and the script did what it says */
	g_assert_true (lrg_blackboard_get_bool (one.bb[0], LRG_DESTRUCTION_KEY_COVER_LOST, FALSE));
	g_assert_true (lrg_blackboard_get_bool (one.bb[0], LRG_DESTRUCTION_KEY_PATH_CHANGED, FALSE));
	g_assert_true (lrg_blackboard_get_bool (one.bb[1], LRG_DESTRUCTION_KEY_UNSAFE, FALSE));
	g_assert_cmpfloat (lrg_blackboard_get_float (one.bb[1], LRG_DESTRUCTION_KEY_THREAT, 0.0f), >, 0.0f);
	g_assert_cmpfloat (lrg_blackboard_get_float (one.bb[2], LRG_DESTRUCTION_KEY_THREAT, 1.0f), ==, 0.0f);
	scene_clear (&one);
	scene_clear (&two);
}

static void
test_state_roundtrip (void)
{
	g_autoptr(LrgStateBuffer) world_state = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) sense_state = lrg_state_buffer_new ();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *at_save = NULL;
	g_autofree gchar *at_end = NULL;
	g_autofree gchar *after_load = NULL;
	g_autofree gchar *replayed = NULL;
	LrgDestructionSenseEvent ev[4];
	guint64 sum_save;
	guint64 sum_end;
	Scene   sc;
	guint   t;

	scene_init (&sc);
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (sc.s)), ==, "destruction-sense");
	for (t = 0; t < 12; t++)
		scene_step (&sc, t);
	/* save mid-run, with something in the queue: a blast applied after
	 * the sense's last step */
	blast (sc.w, 0, 1, 9, 1.0, 2.0e5);
	g_assert_cmpuint (lrg_destruction_sense_get_pending_count (sc.s), >, 0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sc.w), world_state);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sc.s), sense_state);
	at_save = scene_dump (&sc);
	sum_save = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (sc.s));

	for (t = 12; t < 40; t++)
		scene_step (&sc, t);
	at_end = scene_dump (&sc);
	sum_end = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (sc.s));
	g_assert_cmpstr (at_save, !=, at_end);
	g_assert_cmpuint (sum_save, !=, sum_end);

	/* roll back: the world first, then the sense */
	lrg_state_buffer_rewind (world_state);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.w), world_state, &error));
	g_assert_no_error (error);
	lrg_state_buffer_rewind (sense_state);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.s), sense_state, &error));
	g_assert_no_error (error);
	/* the blackboards are back, the queue is back, the bytes are the same */
	after_load = scene_dump (&sc);
	g_assert_cmpstr (after_load, ==, at_save);
	g_assert_cmpuint (lrg_destruction_sense_get_pending_count (sc.s), ==, 1);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (sc.s)), ==, sum_save);
	g_assert_cmpuint (lrg_destruction_sense_get_recent (sc.s, ev, 4), ==, 2);

	/* the same future again */
	for (t = 12; t < 40; t++)
		scene_step (&sc, t);
	replayed = scene_dump (&sc);
	g_assert_cmpstr (replayed, ==, at_end);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (sc.s)), ==, sum_end);

	/* refused loads change nothing: truncated bytes, damaged bytes, and
	 * a sense with other agents */
	{
		gsize         size;
		const guint8 *data = lrg_state_buffer_get_data (sense_state, &size);
		g_autofree guint8 *copy = g_memdup2 (data, size);
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (data, size / 2);
		g_autoptr(LrgStateBuffer) empty = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) flipped = NULL;
		g_autoptr(LrgStateBuffer) wild = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.s), cut, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.s), empty, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		copy[0] ^= 0xff;   /* the magic */
		flipped = lrg_state_buffer_new_from_data (copy, size);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.s), flipped, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
		copy[0] ^= 0xff;
		copy[size - 1] ^= 0xff;   /* the last agent's last string */
		copy[8] = 0xff;           /* the memory count */
		wild = lrg_state_buffer_new_from_data (copy, size);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.s), wild, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);

		g_assert_true (lrg_destruction_sense_remove_agent (sc.s, 101));
		lrg_state_buffer_rewind (sense_state);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.s), sense_state, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	{
		g_autofree gchar *untouched = scene_dump (&sc);

		g_assert_cmpstr (untouched, ==, at_end);
	}
	scene_clear (&sc);
}

/* ==========================================================================
 * Planner
 * ========================================================================== */

/* the compound of the planner tests: a concrete wall straight ahead, a
 * wooden one 3 m to the side, both 30 cm thick, 2 x 2 m */
static void
add_two_walls (LrgDestructionWorld *w)
{
	add_wall (w, "concrete-wall", 4.85, 0, -1, 5.15, 2, 1, "concrete");
	add_wall (w, "wood-wall", 4.85, 0, 2, 5.15, 2, 4, "wood");
}

static const gdouble plan_start[3] = { 0.0, 1.0, 0.0 };
static const gdouble plan_goal[3] = { 10.0, 1.0, 0.0 };

/* charge:
 * A 50 kJ blast charge twice a second; a hole of 1.5 m radius covers
 * either wall whole, so the estimates are exact for the test boxes. */
static void
charge (LrgBreachAttacker *a,
        gdouble            detour)
{
	g_autoptr(LrgBreachAttacker) made = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION,
	                                                             LRG_DAMAGE_TYPE_BLAST, 5.0e4, 1.5, 2.0);

	*a = *made;
	a->detour = detour;
}

static void
test_attacker_boxed (void)
{
	g_autoptr(LrgBreachAttacker) a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION,
	                                                          LRG_DAMAGE_TYPE_BLAST, 5.0e4, 1.5, 2.0);
	g_autoptr(LrgBreachAttacker) shot = lrg_breach_attacker_new (LRG_DAMAGE_KIND_PROJECTILE,
	                                                             LRG_DAMAGE_TYPE_PIERCE, 2.0e3, 0.05, 10.0);
	g_autoptr(LrgBreachAttacker) blow = lrg_breach_attacker_new (LRG_DAMAGE_KIND_IMPACT,
	                                                             LRG_DAMAGE_TYPE_BLUNT, 2.0e3, 0.5, 1.0);
	g_autoptr(LrgBreachAttacker) copy = lrg_breach_attacker_copy (a);
	LrgBreachAttacker *boxed = g_boxed_copy (LRG_TYPE_BREACH_ATTACKER, a);
	g_autoptr(GError) error = NULL;
	LrgBreachAttacker bad;

	g_assert_cmpint (a->falloff, ==, LRG_DAMAGE_FALLOFF_INVERSE_SQUARE);
	g_assert_cmpfloat_with_epsilon (a->impulse, sqrt (2.0 * 5.0e4), 1e-9);
	g_assert_cmpint (shot->falloff, ==, LRG_DAMAGE_FALLOFF_CONSTANT);
	g_assert_cmpfloat (shot->impulse, ==, 0.0);
	g_assert_cmpint (blow->falloff, ==, LRG_DAMAGE_FALLOFF_QUADRATIC);
	g_assert_cmpfloat (a->walk_speed, ==, 1.4);
	g_assert_cmpfloat (a->corridor_radius, ==, 0.4);
	g_assert_cmpfloat (a->detour, ==, 0.0);
	g_assert_cmpmem (a, sizeof (*a), copy, sizeof (*copy));
	g_assert_cmpmem (a, sizeof (*a), boxed, sizeof (*boxed));
	g_boxed_free (LRG_TYPE_BREACH_ATTACKER, boxed);
	lrg_breach_attacker_free (NULL);

	g_assert_true (lrg_breach_attacker_validate (a, &error));
	g_assert_no_error (error);
#define REFUSED(field, value) \
	G_STMT_START { \
		bad = *a; \
		bad.field = value; \
		g_assert_false (lrg_breach_attacker_validate (&bad, &error)); \
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT); \
		g_assert_nonnull (strstr (error->message, #field)); \
		g_clear_error (&error); \
	} G_STMT_END
	REFUSED (kind, (LrgDamageKind) 77);
	REFUSED (type, (LrgDamageType) 77);
	REFUSED (falloff, (LrgDamageFalloff) 77);
	REFUSED (energy, 0.0);
	REFUSED (energy, NAN);
	REFUSED (impulse, -1.0);
	REFUSED (radius, 0.0);
	REFUSED (hits_per_second, 0.0);
	REFUSED (walk_speed, -2.0);
	REFUSED (corridor_radius, -0.1);
	REFUSED (detour, INFINITY);
#undef REFUSED

	g_assert_cmpfloat (lrg_breach_state_factor (LRG_DESTRUCTIBLE_STATE_INTACT), ==, 1.0);
	g_assert_cmpfloat (lrg_breach_state_factor (LRG_DESTRUCTIBLE_STATE_DAMAGED), ==,
	                   LRG_BREACH_STATE_FACTOR_DAMAGED);
	g_assert_cmpfloat (lrg_breach_state_factor (LRG_DESTRUCTIBLE_STATE_BROKEN), ==,
	                   LRG_BREACH_STATE_FACTOR_BROKEN);
	g_assert_cmpfloat (lrg_breach_state_factor (LRG_DESTRUCTIBLE_STATE_DESTROYED), ==, 0.0);
}

static void
test_trace (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	LrgBreachCrossing c[4];
	const gdouble far_goal[3] = { 30.0, 1.0, 0.0 };
	const gdouble graze_a[3] = { 0.0, 1.0, 1.3 };
	const gdouble graze_b[3] = { 10.0, 1.0, 1.3 };
	TestBox *third;

	add_two_walls (w);
	third = add_wall (w, "third", 19.5, 0, -1, 20.5, 2, 1, "brick");
	add_wall (w, "flat", 24, 0, 0, 26, 2, 0, "brick");
	TEST_BOX (lrg_destruction_world_lookup (w, "flat"))->flat = TRUE;

	/* the straight line crosses the concrete wall only: 30 cm of it, at x = 4.85 */
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, plan_goal, 0.0, c, 4), ==, 1);
	g_assert_true (c[0].destructible == lrg_destruction_world_lookup (w, "concrete-wall"));
	g_assert_cmpfloat_with_epsilon (c[0].point[0], 4.85, 1e-9);
	g_assert_cmpfloat_with_epsilon (c[0].point[1], 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (c[0].distance, 4.85, 1e-9);
	g_assert_cmpfloat_with_epsilon (c[0].thickness, 0.3, 1e-9);
	g_assert_cmpfloat_with_epsilon (c[0].direction[0], 1.0, 1e-12);

	/* farther: nearest first; a short buffer keeps the nearest, the count is whole */
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, far_goal, 0.0, c, 4), ==, 3);
	g_assert_cmpstr (lrg_destructible_get_destructible_id (c[0].destructible), ==, "concrete-wall");
	g_assert_cmpstr (lrg_destructible_get_destructible_id (c[1].destructible), ==, "third");
	g_assert_cmpstr (lrg_destructible_get_destructible_id (c[2].destructible), ==, "flat");
	g_assert_cmpfloat_with_epsilon (c[1].thickness, 1.0, 1e-9);
	g_assert_cmpuint (lrg_breach_planner_trace (w, far_goal, plan_start, 0.0, c, 1), ==, 3);
	g_assert_cmpstr (lrg_destructible_get_destructible_id (c[0].destructible), ==, "flat");
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, far_goal, 0.0, NULL, 0), ==, 3);

	/* a line 30 cm beside the concrete wall misses it; a 0.4 m corridor grazes it */
	g_assert_cmpuint (lrg_breach_planner_trace (w, graze_a, graze_b, 0.0, c, 4), ==, 0);
	g_assert_cmpuint (lrg_breach_planner_trace (w, graze_a, graze_b, 0.4, c, 4), ==, 1);
	g_assert_cmpstr (lrg_destructible_get_destructible_id (c[0].destructible), ==, "concrete-wall");
	g_assert_cmpfloat_with_epsilon (c[0].point[2], 1.0, 1e-9);   /* its nearest face */
	g_assert_cmpfloat_with_epsilon (c[0].thickness, 0.3, 1e-9);  /* its thinnest side */

	/* a destroyed obstacle does not block */
	blast (w, 20, 1, 0, 1.0, 5.0e7);
	g_assert_cmpint (third->state, ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, far_goal, 0.0, c, 4), ==, 2);

	/* a point: inside or not */
	g_assert_cmpuint (lrg_breach_planner_trace (w, in_wall, in_wall, 0.0, c, 4), ==, 1);
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, plan_start, 0.0, c, 4), ==, 0);
	/* rubbish in: nothing out */
	g_assert_cmpuint (lrg_breach_planner_trace (w, nan3, plan_goal, 0.0, c, 4),
	                  ==, 0);
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, plan_goal, -1.0, c, 4), ==, 0);
}

static void
test_plan_wood_over_concrete (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgBreachPlan) plan = NULL;
	g_autoptr(LrgBreachPlan) straight = NULL;
	g_autoptr(LrgBreachPlan) copy = NULL;
	g_autoptr(GPtrArray) candidates = NULL;
	g_autoptr(GError) error = NULL;
	LrgBreachAttacker a;
	LrgBreachCandidate *cc;
	LrgBreachCandidate *cw;
	LrgBreachCandidate *dup;
	LrgBreachPlan *boxed;

	add_two_walls (w);

	/* without a detour only the straight line exists: the concrete wall,
	 * 360 kJ (1.2 m3 at 300 kJ/m3) at 49.8 kJ a hit (50 kJ minus the
	 * hardness of 200 J): 8 hits */
	charge (&a, 0.0);
	straight = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, -1.0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (straight->decision, ==, LRG_BREACH_DECISION_BREACH);
	g_assert_cmpstr (straight->obstacle_id, ==, "concrete-wall");
	g_assert_cmpfloat_with_epsilon (straight->plug_volume, 1.2, 1e-9);
	g_assert_cmpfloat_with_epsilon (straight->energy_needed, 360.0e3, 1e-6);
	g_assert_cmpfloat_with_epsilon (straight->damage_per_hit, 49.8e3, 1e-6);
	g_assert_cmpuint (straight->hits, ==, 8);
	g_assert_cmpuint (straight->total_hits, ==, 8);
	g_assert_cmpuint (straight->route_obstacles, ==, 1);
	g_assert_cmpfloat_with_epsilon (straight->straight_length, 10.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (straight->breach_time, 10.0 / 1.4 + 8.0 / 2.0, 1e-9);
	g_assert_cmpfloat (straight->around_time, ==, -1.0);
	g_assert_cmpfloat_with_epsilon (straight->point[0], 4.85, 1e-9);
	g_assert_cmpfloat_with_epsilon (straight->direction[0], 1.0, 1e-9);
	g_assert_cmpfloat (straight->via[0], ==, 10.0);

	/* allowed 4 m to the side, the wooden wall is cheaper: 96 kJ at
	 * 49.97 kJ a hit is 2 hits, and the walk is only 1.66 m longer */
	charge (&a, 4.0);
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, -1.0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
	g_assert_cmpstr (plan->obstacle_id, ==, "wood-wall");
	g_assert_cmpuint (plan->hits, ==, 2);
	g_assert_cmpfloat_with_epsilon (plan->energy_needed, 96.0e3, 1e-6);
	g_assert_cmpfloat_with_epsilon (plan->damage_per_hit, 5.0e4 - 30.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (plan->via[0], 5.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (plan->via[1], 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (plan->via[2], 3.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (plan->breach_time, 2.0 * sqrt (25.0 + 9.0) / 1.4 + 2.0 / 2.0, 1e-9);
	g_assert_cmpfloat (plan->breach_time, <, straight->breach_time);
	g_assert_cmpfloat_with_epsilon (plan->point[0], 4.85, 1e-9);

	/* copies */
	copy = lrg_breach_plan_copy (plan);
	g_assert_cmpstr (copy->obstacle_id, ==, "wood-wall");
	g_assert_true (copy->obstacle_id != plan->obstacle_id);
	g_assert_cmpuint (copy->hits, ==, plan->hits);
	boxed = g_boxed_copy (LRG_TYPE_BREACH_PLAN, plan);
	g_assert_cmpstr (boxed->obstacle_id, ==, "wood-wall");
	g_boxed_free (LRG_TYPE_BREACH_PLAN, boxed);
	lrg_breach_plan_free (NULL);

	/* the candidates say why: both walls, in registration order */
	candidates = lrg_breach_planner_candidates (w, plan_start, plan_goal, &a, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (candidates->len, ==, 2);
	cc = g_ptr_array_index (candidates, 0);
	cw = g_ptr_array_index (candidates, 1);
	g_assert_cmpstr (cc->obstacle_id, ==, "concrete-wall");
	g_assert_cmpstr (cw->obstacle_id, ==, "wood-wall");
	g_assert_true (cc->on_direct_line);
	g_assert_false (cw->on_direct_line);
	g_assert_true (cc->passable && cw->passable);
	g_assert_cmpuint (cc->hits, ==, 8);
	g_assert_cmpuint (cw->hits, ==, 2);
	g_assert_cmpfloat_with_epsilon (cc->time, 4.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (cw->time, 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (cc->thickness, 0.3, 1e-9);
	g_assert_cmpfloat (cw->route_time, <, cc->route_time);
	g_assert_cmpfloat_with_epsilon (cw->route_time, plan->breach_time, 1e-9);
	g_assert_cmpuint (cw->route_obstacles, ==, 1);
	g_assert_cmpuint (cw->route_hits, ==, 2);
	g_assert_cmpfloat_with_epsilon (cw->energy_needed, 96.0e3, 1e-6);
	g_assert_cmpfloat_with_epsilon (cw->damage_per_hit, 5.0e4 - 30.0, 1e-6);
	dup = lrg_breach_candidate_copy (cw);
	g_assert_cmpstr (dup->obstacle_id, ==, "wood-wall");
	g_assert_cmpuint (dup->hits, ==, 2);
	lrg_breach_candidate_free (dup);
	dup = g_boxed_copy (LRG_TYPE_BREACH_CANDIDATE, cc);
	g_assert_cmpstr (dup->obstacle_id, ==, "concrete-wall");
	g_boxed_free (LRG_TYPE_BREACH_CANDIDATE, dup);
	lrg_breach_candidate_free (NULL);

	/* a damaged concrete wall is cheaper than it was, by the state factor */
	blast (w, 5, 1, 0, 0.5, 2.0e4);
	g_clear_pointer (&straight, lrg_breach_plan_free);
	charge (&a, 0.0);
	straight = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, -1.0, NULL);
	g_assert_cmpfloat_with_epsilon (straight->energy_needed, 360.0e3 * LRG_BREACH_STATE_FACTOR_DAMAGED, 1e-6);
	g_assert_cmpuint (straight->hits, ==, 6);
}

static void
test_plan_decisions (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionWorld) empty = lrg_destruction_world_new ();
	g_autoptr(GError) error = NULL;
	LrgBreachAttacker a;
	LrgBreachPlan    *plan;
	LrgDamageEvent    event;
	GPtrArray        *none;

	add_two_walls (w);
	charge (&a, 0.0);

	/* straight through costs 10 m of walking (7.14 s) and 8 hits (4 s) */
	/* a 12 m path round: 8.57 s, quicker: walk */
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, 12.0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_GO_AROUND);
	g_assert_cmpfloat_with_epsilon (plan->around_time, 12.0 / 1.4, 1e-9);
	/* the breach it rejected is still described, but makes no event */
	g_assert_cmpstr (plan->obstacle_id, ==, "concrete-wall");
	g_assert_false (lrg_breach_plan_make_event (plan, &a, 0, &event));
	lrg_breach_plan_free (plan);

	/* a 40 m path round: 28.6 s, slower: breach */
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, 40.0, NULL);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
	g_assert_true (lrg_breach_plan_make_event (plan, &a, 0, &event));
	g_assert_true (lrg_damage_event_validate (&event, NULL));
	g_assert_cmpint (event.kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpfloat (event.energy, ==, 5.0e4);
	g_assert_cmpfloat_with_epsilon (event.position[0], 4.85, 1e-9);
	{
		LrgDamageEvent second;
		LrgBreachAttacker broken = a;

		/* every shot has its own seed; an invalid attacker makes none */
		g_assert_true (lrg_breach_plan_make_event (plan, &a, 1, &second));
		g_assert_cmpuint (second.seed, !=, event.seed);
		broken.energy = -1.0;
		g_assert_false (lrg_breach_plan_make_event (plan, &broken, 0, &second));
	}
	lrg_breach_plan_free (plan);

	/* exactly as quick (at 2 m/s: 5 s + 4 s through, 18 m round in 9 s):
	 * walking wins the tie; a hair longer and the breach wins */
	a.walk_speed = 2.0;
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, 18.0, NULL);
	g_assert_cmpfloat (plan->around_time, ==, plan->breach_time);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_GO_AROUND);
	lrg_breach_plan_free (plan);
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, 18.001, NULL);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
	lrg_breach_plan_free (plan);
	a.walk_speed = 1.4;

	/* a weapon below the concrete's hardness (200 J) cannot open it */
	a.energy = 150.0;
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, -1.0, NULL);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_IMPOSSIBLE);
	g_assert_null (plan->obstacle_id);
	g_assert_cmpfloat (plan->breach_time, ==, -1.0);
	lrg_breach_plan_free (plan);
	/* ... but with a path round it just walks, and an infinite path is no path */
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, 500.0, NULL);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_GO_AROUND);
	lrg_breach_plan_free (plan);
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, INFINITY, NULL);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_IMPOSSIBLE);
	lrg_breach_plan_free (plan);
	/* ... and with a detour it finds the wood (hardness 30 J): 96 kJ / 120 J = 800 hits */
	a.detour = 4.0;
	plan = lrg_breach_planner_plan (w, plan_start, plan_goal, &a, -1.0, NULL);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
	g_assert_cmpstr (plan->obstacle_id, ==, "wood-wall");
	/* (801 when the wall's 0.3 m, as 5.15 - 4.85, rounds a hair over) */
	g_assert_cmpuint (plan->hits, >=, 800);
	g_assert_cmpuint (plan->hits, <=, 801);
	lrg_breach_plan_free (plan);
	{
		g_autoptr(GPtrArray) list = lrg_breach_planner_candidates (w, plan_start, plan_goal, &a, NULL);
		LrgBreachCandidate  *c = g_ptr_array_index (list, 0);

		/* the impassable one is listed, marked, with its real need */
		g_assert_cmpstr (c->obstacle_id, ==, "concrete-wall");
		g_assert_false (c->passable);
		g_assert_cmpuint (c->hits, ==, 0);
		g_assert_cmpfloat (c->damage_per_hit, ==, 0.0);
		g_assert_cmpfloat (c->route_time, ==, -1.0);
		g_assert_cmpfloat_with_epsilon (c->energy_needed, 360.0e3, 1e-6);
	}

	/* nothing in the way */
	charge (&a, 4.0);
	plan = lrg_breach_planner_plan (empty, plan_start, plan_goal, &a, 3.0, NULL);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_CLEAR);
	g_assert_null (plan->obstacle_id);
	g_assert_cmpfloat_with_epsilon (plan->breach_time, 10.0 / 1.4, 1e-9);
	g_assert_false (lrg_breach_plan_make_event (plan, &a, 0, &event));
	lrg_breach_plan_free (plan);
	none = lrg_breach_planner_candidates (empty, plan_start, plan_goal, &a, NULL);
	g_assert_cmpuint (none->len, ==, 0);
	g_ptr_array_unref (none);

	/* bad arguments */
	g_assert_null (lrg_breach_planner_plan (w, nan3, plan_goal, &a, -1.0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_breach_planner_plan (w, plan_start, plan_goal, &a, NAN, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	a.radius = 0.0;
	g_assert_null (lrg_breach_planner_plan (w, plan_start, plan_goal, &a, -1.0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_breach_planner_candidates (w, plan_start, plan_goal, &a, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
}

/* hits_to_destroy:
 * Applies the plan's event until the wall is destroyed; the count. */
static guint
hits_to_destroy (LrgDestructionWorld     *w,
                 TestBox                 *wall,
                 const LrgBreachPlan     *plan,
                 const LrgBreachAttacker *a)
{
	guint n = 0;

	while (wall->state != LRG_DESTRUCTIBLE_STATE_DESTROYED && n < 100000)
	{
		LrgDamageEvent    event;
		g_autoptr(GError) error = NULL;

		g_assert_true (lrg_breach_plan_make_event (plan, a, n, &event));
		lrg_destruction_world_apply_damage (w, &event, &error);
		g_assert_no_error (error);
		n++;
	}
	return n;
}

static void
test_plan_hits_match (void)
{
	static const gchar * const materials[] = { "wood", "concrete", "brick", "stone", "glass" };
	guint m;
	guint k;

	/* The stated margin. For a destructible that is one piece and that
	 * the hole covers whole (the plug is capped at its box), the plan's
	 * hits are exactly the hits it takes: same toughness, same per-hit
	 * damage, same rounding. Checked for five materials and three kinds
	 * of weapon. */
	for (m = 0; m < G_N_ELEMENTS (materials); m++)
	{
		for (k = 0; k < 3; k++)
		{
			g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
			g_autoptr(LrgBreachAttacker)   a = NULL;
			g_autoptr(LrgBreachPlan)       plan = NULL;
			TestBox *wall = add_wall (w, "wall", 4.85, 0, -1, 5.15, 2, 1, materials[m]);

			if (k == 0)
				a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST, 3.7e4, 1.5, 2.0);
			else if (k == 1)
				a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_PROJECTILE, LRG_DAMAGE_TYPE_PIERCE, 2.9e4, 1.5, 5.0);
			else
				a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_IMPACT, LRG_DAMAGE_TYPE_BLUNT, 1.3e4, 1.5, 1.0);
			plan = lrg_breach_planner_plan (w, plan_start, plan_goal, a, -1.0, NULL);
			g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
			g_assert_cmpfloat_with_epsilon (plan->plug_volume, 1.2, 1e-9);
			g_assert_cmpuint (plan->hits, >=, 1);
			g_assert_cmpuint (hits_to_destroy (w, wall, plan, a), ==, plan->hits);
		}
	}

	/* A hole smaller than the piece: the plan counts the hole (0.3 m
	 * radius through 0.3 m: 0.085 m3 of the 1.2 m3), a one-piece box only
	 * breaks whole, so it takes more: at most box volume / plug volume
	 * times the plan (rounded up), never less than the plan. */
	{
		g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
		g_autoptr(LrgBreachAttacker)   a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION,
		                                                            LRG_DAMAGE_TYPE_BLAST, 2.0e3, 0.3, 2.0);
		g_autoptr(LrgBreachPlan)       plan = lrg_breach_planner_plan (w, plan_start, plan_goal, a, -1.0, NULL);
		TestBox *wall = add_wall (w, "wall", 4.85, 0, -1, 5.15, 2, 1, "wood");
		guint    real;

		g_clear_pointer (&plan, lrg_breach_plan_free);
		plan = lrg_breach_planner_plan (w, plan_start, plan_goal, a, -1.0, NULL);
		g_assert_cmpfloat_with_epsilon (plan->plug_volume, G_PI * 0.09 * 0.3, 1e-9);
		real = hits_to_destroy (w, wall, plan, a);
		g_assert_cmpuint (real, >=, plan->hits);
		g_assert_cmpuint (real, <=, (guint) ceil (plan->hits * 1.2 / plan->plug_volume));
	}
}

/* ==========================================================================
 * Real matter: a fractured wall instead of a box (0.17 occupancy query)
 * ========================================================================== */

/* add_real_wall:
 * A real LrgDestructibleMesh across the planner's line: 0.3 m thick
 * (x = 4.85 .. 5.15), 3 m high, 4 m wide (z = -2 .. 2), fractured into
 * @chunks pieces of @material, prepared, in @w. */
static LrgDestructibleMesh *
add_real_wall (LrgDestructionWorld *w,
               const gchar         *id,
               const gchar         *material,
               guint                chunks)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset (material, NULL);
	g_autoptr(LrgFracture)            f = lrg_fracture_new ();
	g_autoptr(GError)                 error = NULL;
	LrgDestructibleMesh              *mesh = lrg_destructible_mesh_new (id);
	const gfloat                      half[3] = { 0.15f, 1.5f, 2.0f };
	gfloat                            at[16];

	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "chunk-count", chunks, "seed", 11u, "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.3f,
	              NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	lrg_math3d_identity (at);
	at[12] = 5.0f;
	at[13] = 1.5f;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, f, m, at, NULL), ==, 0);
	g_assert_true (lrg_destructible_mesh_prepare (mesh, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_destruction_world_add (w, LRG_DESTRUCTIBLE (mesh), &error));
	g_assert_no_error (error);
	g_object_unref (mesh);
	return mesh;
}

/* A hole blown in a real wall opens the line of sight, exposes the
 * position behind it and clears the planner's route there, although the
 * wall still stands round the hole and its bounds still span the line.
 * (With bounds boxes for obstacles, all three stayed blocked until the
 * whole wall was gone.) */
static void
test_real_wall_hole (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) sense = lrg_destruction_sense_new (w);
	g_autoptr(LrgBreachAttacker)   a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST,
	                                                            5.0e4, 0.6, 2.0);
	g_autoptr(GError)              error = NULL;
	LrgDestructibleMesh           *wall = add_real_wall (w, "wall", "brick", 48);
	LrgBreachCrossing              crossing;
	LrgBreachPlan                 *plan;
	const gdouble                  near_side[3] = { 0.0, 1.5, 0.0 };
	const gdouble                  far_side[3] = { 10.0, 1.5, 0.0 };
	const gdouble                  behind[3] = { 6.0, 1.5, 0.0 };
	const gdouble                  low_near[3] = { 0.0, 0.3, 1.7 };
	const gdouble                  low_far[3] = { 10.0, 0.3, 1.7 };
	const gdouble                  low_behind[3] = { 6.0, 0.3, 1.7 };
	const gchar                   *cover = NULL;
	gdouble                        lo[3];
	gdouble                        hi[3];
	gdouble                        score;

	/* intact: blocked, and the position behind it is covered */
	g_assert_true (lrg_destruction_sense_line_blocked (sense, near_side, far_side));
	g_assert_true (lrg_destruction_sense_line_blocked (sense, low_near, low_far));
	score = lrg_destruction_sense_evaluate_cover (sense, behind, near_side, &cover, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (score, >, 0.0);
	g_assert_cmpstr (cover, ==, "wall");
	/* the crossing is the wall's real front face and real thickness */
	g_assert_cmpuint (lrg_breach_planner_trace (w, near_side, far_side, 0.0, &crossing, 1), ==, 1);
	g_assert_true (crossing.destructible == LRG_DESTRUCTIBLE (wall));
	g_assert_cmpfloat_with_epsilon (crossing.point[0], 4.85, 1e-3);
	g_assert_cmpfloat_with_epsilon (crossing.distance, 4.85, 1e-3);
	g_assert_cmpfloat_with_epsilon (crossing.thickness, 0.3, 0.01);
	g_assert_cmpfloat (crossing.direction[0], ==, 1.0);
	plan = lrg_breach_planner_plan (w, near_side, far_side, a, -1.0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
	g_assert_cmpstr (plan->obstacle_id, ==, "wall");
	g_assert_cmpfloat_with_epsilon (plan->thickness, 0.3, 0.01);
	lrg_breach_plan_free (plan);

	/* a blast in its middle */
	blast (w, 5.0, 1.5, 0.0, 0.8, 1.0e8);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (wall)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (wall), lo, hi);
	/* the bounds still span the line ... */
	g_assert_cmpfloat (lo[1], <, 1.0);
	g_assert_cmpfloat (hi[1], >, 2.0);
	g_assert_cmpfloat (lo[2], <, -1.0);
	g_assert_cmpfloat (hi[2], >, 1.0);
	/* ... but the line through the hole is open, both ways */
	g_assert_false (lrg_destruction_sense_line_blocked (sense, near_side, far_side));
	g_assert_false (lrg_destruction_sense_line_blocked (sense, far_side, near_side));
	g_assert_cmpuint (lrg_breach_planner_trace (w, near_side, far_side, 0.0, NULL, 0), ==, 0);
	/* the position behind the hole is exposed */
	cover = "unset";
	score = lrg_destruction_sense_evaluate_cover (sense, behind, near_side, &cover, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (score, ==, 0.0);
	g_assert_null (cover);
	/* a route through the hole costs nothing: nothing to open there */
	a->corridor_radius = 0.2;
	plan = lrg_breach_planner_plan (w, near_side, far_side, a, -1.0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_CLEAR);
	g_assert_cmpuint (plan->total_hits, ==, 0);
	lrg_breach_plan_free (plan);

	/* what still stands still blocks, covers and has to be opened */
	g_assert_true (lrg_destruction_sense_line_blocked (sense, low_near, low_far));
	score = lrg_destruction_sense_evaluate_cover (sense, low_behind, low_near, &cover, &error);
	g_assert_cmpfloat (score, >, 0.0);
	g_assert_cmpstr (cover, ==, "wall");
	plan = lrg_breach_planner_plan (w, low_near, low_far, a, -1.0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
	g_assert_cmpstr (plan->obstacle_id, ==, "wall");
	lrg_breach_plan_free (plan);
}

/* hits_to_open:
 * Applies the plan's events to the world, one a step, until the
 * attacker's corridor from @start to @goal is open (at most @limit
 * hits); returns how many it took. */
static guint
hits_to_open (LrgDestructionWorld     *w,
              const LrgBreachPlan     *plan,
              const LrgBreachAttacker *a,
              const gdouble           *start,
              const gdouble           *goal,
              guint                    limit)
{
	guint n = 0;

	while (n < limit && lrg_breach_planner_trace (w, start, goal, a->corridor_radius, NULL, 0) > 0)
	{
		g_autoptr(GError) error = NULL;
		LrgDamageEvent    event;

		g_assert_true (lrg_breach_plan_make_event (plan, a, n, &event));
		lrg_destruction_world_apply_damage (w, &event, &error);
		g_assert_no_error (error);
		lrg_destruction_world_step (w, STEP);
		n++;
	}
	return n;
}

/* The planner's hits against a real fractured wall. A prepared
 * LrgDestructibleMesh is counted chunk by chunk with the mesh's own rule
 * for a hit (every standing chunk in the corridor takes the event's
 * energy at its nearest point off its own health), so the stated margin
 * is tight: the hits it really takes to open the attacker's corridor are
 * never more than the plan and never less than half of it (chunks that
 * lose their support fall without being hit, which can only save hits).
 * Checked for three materials, two weapons, two hole sizes, three chunk
 * counts and weak to strong hits (1 to some hundred hits). */
static void
test_plan_hits_real_mesh (void)
{
	static const gchar * const materials[] = { "wood", "brick", "concrete" };
	static const guint         chunk_counts[] = { 24, 48, 96 };
	static const gdouble       radii[] = { 0.6, 0.9 };
	static const gdouble       energies[] = { 5.0e3, 2.0e4, 4.0e4 };
	guint                      exact = 0;
	guint                      cases = 0;
	guint                      m;
	guint                      c;
	guint                      r;
	guint                      e;
	guint                      k;

	for (m = 0; m < G_N_ELEMENTS (materials); m++)
		for (c = 0; c < G_N_ELEMENTS (chunk_counts); c++)
			for (r = 0; r < G_N_ELEMENTS (radii); r++)
				for (e = 0; e < G_N_ELEMENTS (energies); e++)
					for (k = 0; k < 2; k++)
					{
						g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
						g_autoptr(LrgBreachAttacker)   a = NULL;
						g_autoptr(LrgBreachPlan)       plan = NULL;
						guint                          real;

						add_real_wall (w, "wall", materials[m], chunk_counts[c]);
						if (k == 0)
							a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST,
							                             energies[e], radii[r], 2.0);
						else
							a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_IMPACT, LRG_DAMAGE_TYPE_BLUNT,
							                             energies[e], radii[r], 1.0);
						plan = lrg_breach_planner_plan (w, plan_start, plan_goal, a, -1.0, NULL);
						g_assert_nonnull (plan);
						g_assert_cmpint (plan->decision, ==, LRG_BREACH_DECISION_BREACH);
						g_assert_cmpfloat_with_epsilon (plan->thickness, 0.3, 0.01);
						/* the hole asked for is still reported */
						g_assert_cmpfloat_with_epsilon (plan->plug_volume,
						                                G_PI * radii[r] * radii[r] * plan->thickness, 1e-9);
						g_assert_cmpfloat (plan->energy_needed, >, 0.0);
						g_assert_cmpfloat (plan->damage_per_hit, >, 0.0);
						g_assert_cmpuint (plan->hits, >=, 1);
						real = hits_to_open (w, plan, a, plan_start, plan_goal, plan->hits + 10);
						g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, plan_goal, a->corridor_radius,
						                                            NULL, 0), ==, 0);
						/* the stated margin */
						g_assert_cmpuint (real, >=, 1);
						g_assert_cmpuint (real, <=, plan->hits);
						g_assert_cmpuint (2 * real, >=, plan->hits);
						cases++;
						if (real == plan->hits)
							exact++;
					}
	g_test_message ("hits against a real wall: %u of %u plans were exact", exact, cases);
	/* most are exact: the margin is for collapses */
	g_assert_cmpuint (4 * exact, >=, 3 * cases);
}

/* ==========================================================================
 * Leaves
 * ========================================================================== */

static void
test_conditions (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) s = lrg_destruction_sense_new (w);
	g_autoptr(LrgBlackboard) bb = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) nobody = lrg_blackboard_new ();
	g_autoptr(LrgBTHeardBlast) heard = lrg_bt_heard_blast_new (0.5f);
	g_autoptr(LrgBTCoverIntact) cover = lrg_bt_cover_intact_new ();
	g_autoptr(LrgBTIsUnsafe) unsafe = lrg_bt_is_unsafe_new ();
	const gdouble p[3] = { 0.0, 1.0, 0.0 };
	TestBox *wall = add_wall (w, "wall", -2, 0, -2, 2, 2, 2, "concrete");

	g_assert_cmpfloat (lrg_bt_heard_blast_get_threshold (heard), ==, 0.5f);
	g_assert_cmpint (lrg_bt_cover_intact_get_max_state (cover), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);

	/* a blackboard no sense writes to: every condition fails, none crashes */
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (heard), nobody, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (cover), nobody, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (unsafe), nobody, 0.1f), ==, LRG_BT_STATUS_FAILURE);

	lrg_destruction_sense_add_agent (s, 1, bb, 50.0, NULL);
	lrg_destruction_sense_set_agent_position (s, 1, p);
	lrg_destruction_sense_step (s, STEP);
	/* calm, no cover, safe */
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (heard), bb, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (cover), bb, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (unsafe), bb, 0.1f), ==, LRG_BT_STATUS_FAILURE);

	lrg_destruction_sense_set_cover (s, 1, "wall", p);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (cover), bb, 0.1f), ==, LRG_BT_STATUS_SUCCESS);

	/* a blast 10 m away damages the wall the agent stands in: loudness
	 * 0.8, above the 0.5 threshold */
	blast (w, 10, 1, 0, 9.0, 1.0e6);
	g_assert_cmpint (wall->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (heard), bb, 0.1f), ==, LRG_BT_STATUS_SUCCESS);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (unsafe), bb, 0.1f), ==, LRG_BT_STATUS_SUCCESS);
	/* damaged cover still counts, unless the tree is stricter */
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (cover), bb, 0.1f), ==, LRG_BT_STATUS_SUCCESS);
	lrg_bt_cover_intact_set_max_state (cover, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpint (lrg_bt_cover_intact_get_max_state (cover), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (cover), bb, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	lrg_bt_cover_intact_set_max_state (cover, LRG_DESTRUCTIBLE_STATE_BROKEN);

	/* the threat fades below the threshold; a lower threshold still fires */
	lrg_destruction_sense_step (s, 2.0);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (heard), bb, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	lrg_bt_heard_blast_set_threshold (heard, 0.25f);
	g_assert_cmpfloat (lrg_bt_heard_blast_get_threshold (heard), ==, 0.25f);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (heard), bb, 0.1f), ==, LRG_BT_STATUS_SUCCESS);

	/* the cover is destroyed */
	blast (w, 0, 1, 0, 3.0, 1.0e9);
	g_assert_cmpint (wall->state, ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	lrg_destruction_sense_step (s, STEP);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (cover), bb, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	/* nothing left to fall on anyone */
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (unsafe), bb, 0.1f), ==, LRG_BT_STATUS_FAILURE);
}

/* breach_blackboard:
 * A blackboard with everything the breach action reads. */
static LrgBlackboard *
breach_blackboard (LrgDestructionWorld     *w,
                   const LrgBreachAttacker *a)
{
	LrgBlackboard *bb = lrg_blackboard_new ();

	if (w != NULL)
		lrg_blackboard_set_object (bb, LRG_BREACH_KEY_WORLD, G_OBJECT (w));
	lrg_bt_destruction_set_vector (bb, LRG_BREACH_KEY_START, plan_start);
	lrg_bt_destruction_set_vector (bb, LRG_BREACH_KEY_GOAL, plan_goal);
	if (a != NULL)
		lrg_bt_destruction_set_attacker (bb, a);
	return bb;
}

/* run_breach:
 * Ticks the action and steps the world until it stops running. */
static LrgBTStatus
run_breach (LrgBTBreach         *leaf,
            LrgBlackboard       *bb,
            LrgDestructionWorld *w,
            guint               *ticks)
{
	LrgBTStatus status = LRG_BT_STATUS_RUNNING;
	guint       n = 0;

	while (status == LRG_BT_STATUS_RUNNING && n < 100000)
	{
		status = lrg_bt_node_tick (LRG_BT_NODE (leaf), bb, (gfloat) STEP);
		lrg_destruction_world_step (w, STEP);
		n++;
	}
	if (ticks != NULL)
		*ticks = n;
	return status;
}

static void
test_breach_leaf (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgBTBreach) leaf = lrg_bt_breach_new ();
	g_autoptr(LrgBlackboard) bb = NULL;
	LrgBreachAttacker a;
	LrgBreachAttacker back;
	gdouble v[3];
	guint   ticks;
	TestBox *wood;
	TestBox *concrete;

	add_two_walls (w);
	concrete = TEST_BOX (lrg_destruction_world_lookup (w, "concrete-wall"));
	wood = TEST_BOX (lrg_destruction_world_lookup (w, "wood-wall"));
	charge (&a, 4.0);
	a.instigator = 7;
	bb = breach_blackboard (w, &a);

	/* the blackboard helpers round-trip */
	g_assert_true (lrg_bt_destruction_get_vector (bb, LRG_BREACH_KEY_GOAL, v));
	g_assert_cmpfloat (v[0], ==, 10.0);
	g_assert_cmpfloat (v[1], ==, 1.0);
	g_assert_false (lrg_bt_destruction_get_vector (bb, "no.such.vector", v));
	g_assert_true (lrg_bt_destruction_get_attacker (bb, &back));
	g_assert_cmpint (back.kind, ==, a.kind);
	g_assert_cmpint (back.falloff, ==, a.falloff);
	g_assert_cmpfloat (back.energy, ==, a.energy);
	g_assert_cmpfloat (back.radius, ==, a.radius);
	g_assert_cmpfloat (back.detour, ==, a.detour);
	g_assert_cmpuint (back.instigator, ==, 7);

	g_assert_null (lrg_bt_breach_get_plan (leaf));
	g_assert_cmpfloat (lrg_bt_breach_get_max_hits_factor (leaf), ==, 3.0f);

	/* first tick: plans, publishes, fires the first charge (queued) */
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), bb, (gfloat) STEP), ==, LRG_BT_STATUS_RUNNING);
	g_assert_cmpstr (lrg_bt_breach_get_plan (leaf)->obstacle_id, ==, "wood-wall");
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_BREACH_KEY_DECISION, -1), ==, LRG_BREACH_DECISION_BREACH);
	g_assert_cmpstr (lrg_blackboard_get_string (bb, LRG_BREACH_KEY_TARGET_ID), ==, "wood-wall");
	g_assert_true (lrg_bt_destruction_get_vector (bb, LRG_BREACH_KEY_TARGET, v));
	g_assert_cmpfloat_with_epsilon (v[0], 4.85, 1e-6);
	g_assert_true (lrg_bt_destruction_get_vector (bb, LRG_BREACH_KEY_VIA, v));
	g_assert_cmpfloat_with_epsilon (v[2], 3.0, 1e-6);
	g_assert_cmpfloat (lrg_blackboard_get_float (bb, LRG_BREACH_KEY_TIME, 0.0f), >, 0.0f);
	g_assert_cmpfloat (lrg_blackboard_get_float (bb, LRG_BREACH_KEY_AROUND_TIME, 0.0f), ==, -1.0f);
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_BREACH_KEY_HITS_FIRED, -1), ==, 1);
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_BREACH_KEY_HITS_LEFT, -1), ==, 1);
	/* queued, not applied: the wall is untouched until the world steps */
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 1);
	g_assert_cmpint (wood->state, ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	lrg_destruction_world_step (w, STEP);
	g_assert_cmpint (wood->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);

	/* it keeps the rate: the second of two charges comes half a second
	 * later, then the wall is through and the action succeeds */
	g_assert_cmpint (run_breach (leaf, bb, w, &ticks), ==, LRG_BT_STATUS_SUCCESS);
	g_assert_cmpint (wood->state, ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpint (concrete->state, ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpuint (lrg_bt_breach_get_hits_fired (leaf), ==, 2);
	g_assert_cmpuint (lrg_bt_breach_get_hits_fired (leaf), ==, lrg_bt_breach_get_plan (leaf)->hits);
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_BREACH_KEY_HITS_LEFT, -1), ==, 0);
	g_assert_cmpuint (ticks, >=, 29);
	g_assert_cmpuint (ticks, <=, 33);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);
	/* the way is open now */
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, wood_middle, 0.4, NULL, 0), ==, 0);

	/* run again with the route open: the via route is clear, but the
	 * straight line still is not, and the planner takes the open door's
	 * neighbour... no: the wood is gone, so only the concrete is left */
	lrg_bt_node_reset (LRG_BT_NODE (leaf));
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), bb, (gfloat) STEP), ==, LRG_BT_STATUS_RUNNING);
	g_assert_cmpstr (lrg_bt_breach_get_plan (leaf)->obstacle_id, ==, "concrete-wall");
	/* aborted: no more charges, and a later tick starts over */
	lrg_bt_node_abort (LRG_BT_NODE (leaf));
	lrg_destruction_world_step (w, STEP);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);
	g_assert_cmpint (concrete->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);

	/* a path round that is quicker: the action fails, the tree walks */
	lrg_blackboard_set_float (bb, LRG_BREACH_KEY_AROUND_LENGTH, 11.0f);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), bb, (gfloat) STEP), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_BREACH_KEY_DECISION, -1), ==,
	                 LRG_BREACH_DECISION_GO_AROUND);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);

	/* nothing in the way: success at once, nothing fired */
	{
		g_autoptr(LrgDestructionWorld) open = lrg_destruction_world_new ();
		g_autoptr(LrgBlackboard)       obb = breach_blackboard (open, &a);
		g_autoptr(LrgBTBreach)         l2 = lrg_bt_breach_new ();

		g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (l2), obb, (gfloat) STEP), ==, LRG_BT_STATUS_SUCCESS);
		g_assert_cmpuint (lrg_bt_breach_get_hits_fired (l2), ==, 0);
		g_assert_cmpint (lrg_blackboard_get_int (obb, LRG_BREACH_KEY_DECISION, -1), ==,
		                 LRG_BREACH_DECISION_CLEAR);
	}
}

/* LrgBTBreach against a real wall: "through" is the corridor being open
 * where the plan goes, not a volume count. */
static void
test_breach_leaf_real_mesh (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionSense) sense = lrg_destruction_sense_new (w);
	g_autoptr(LrgBTBreach)         leaf = lrg_bt_breach_new ();
	g_autoptr(LrgBTBreach)         again = lrg_bt_breach_new ();
	g_autoptr(LrgBreachAttacker)   a = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST,
	                                                            1.0e4, 0.9, 2.0);
	g_autoptr(LrgBlackboard)       bb = NULL;
	LrgDestructibleMesh           *wall = add_real_wall (w, "wall", "brick", 48);
	const LrgBreachPlan           *plan;
	guint                          ticks = 0;

	bb = breach_blackboard (w, a);
	g_assert_true (lrg_destruction_sense_line_blocked (sense, plan_start, plan_goal));
	g_assert_cmpint (run_breach (leaf, bb, w, &ticks), ==, LRG_BT_STATUS_SUCCESS);
	plan = lrg_bt_breach_get_plan (leaf);
	g_test_message ("breach of a real wall: planned %u hits, fired %u in %u ticks", plan->hits,
	                lrg_bt_breach_get_hits_fired (leaf), ticks);
	g_assert_cmpstr (plan->obstacle_id, ==, "wall");
	g_assert_cmpuint (plan->hits, >, 1);
	g_assert_cmpuint (lrg_bt_breach_get_hits_fired (leaf), >=, 1);
	g_assert_cmpuint (lrg_bt_breach_get_hits_fired (leaf), <=, plan->hits);
	/* the wall still stands round the hole: it was not "destroyed" */
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (wall)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (wall, LRG_DESTRUCTION_CHUNK_ATTACHED), >, 0);
	/* and the way is open: the corridor, and so the line of sight */
	g_assert_cmpuint (lrg_breach_planner_trace (w, plan_start, plan_goal, a->corridor_radius, NULL, 0), ==, 0);
	g_assert_false (lrg_destruction_sense_line_blocked (sense, plan_start, plan_goal));

	/* asked again, there is nothing to do: success at once, nothing fired */
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (again), bb, (gfloat) STEP), ==, LRG_BT_STATUS_SUCCESS);
	g_assert_cmpuint (lrg_bt_breach_get_hits_fired (again), ==, 0);
	g_assert_cmpint (lrg_blackboard_get_int (bb, LRG_BREACH_KEY_DECISION, -1), ==, LRG_BREACH_DECISION_CLEAR);
}

static void
test_breach_leaf_failures (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgBTBreach) leaf = lrg_bt_breach_new ();
	g_autoptr(LrgBlackboard) empty = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) no_world = NULL;
	g_autoptr(LrgBlackboard) wrong_world = NULL;
	g_autoptr(LrgBlackboard) no_weapon = NULL;
	g_autoptr(LrgBlackboard) bad_weapon = NULL;
	g_autoptr(LrgBlackboard) no_goal = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) stubborn = NULL;
	LrgBreachAttacker a;
	LrgBreachAttacker out;
	TestBox *wall;

	wall = add_wall (w, "wall", 4.85, 0, -1, 5.15, 2, 1, "wood");
	charge (&a, 0.0);

	/* nothing at all; no world; an object that is not a world; no weapon;
	 * a weapon out of range; no goal: failure, no crash, nothing queued */
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), empty, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	no_world = breach_blackboard (NULL, &a);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), no_world, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	wrong_world = breach_blackboard (NULL, &a);
	lrg_blackboard_set_object (wrong_world, LRG_BREACH_KEY_WORLD, G_OBJECT (empty));
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), wrong_world, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	no_weapon = breach_blackboard (w, NULL);
	g_assert_false (lrg_bt_destruction_get_attacker (no_weapon, &out));
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), no_weapon, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	bad_weapon = breach_blackboard (w, &a);
	lrg_blackboard_set_int (bad_weapon, LRG_BREACH_KEY_WEAPON ".kind", 99);
	g_assert_false (lrg_bt_destruction_get_attacker (bad_weapon, &out));
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), bad_weapon, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	lrg_blackboard_set_int (bad_weapon, LRG_BREACH_KEY_WEAPON ".kind", (gint) a.kind);
	lrg_blackboard_set_float (bad_weapon, LRG_BREACH_KEY_WEAPON ".rate", 0.0f);
	g_assert_false (lrg_bt_destruction_get_attacker (bad_weapon, &out));
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), bad_weapon, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	lrg_blackboard_set_object (no_goal, LRG_BREACH_KEY_WORLD, G_OBJECT (w));
	lrg_bt_destruction_set_vector (no_goal, LRG_BREACH_KEY_START, plan_start);
	lrg_bt_destruction_set_attacker (no_goal, &a);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), no_goal, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (w), ==, 0);
	g_assert_cmpint (wall->state, ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* a weapon too weak for anything, no way round: impossible */
	a.energy = 20.0;
	g_clear_object (&bad_weapon);
	bad_weapon = breach_blackboard (w, &a);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), bad_weapon, 0.1f), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpint (lrg_blackboard_get_int (bad_weapon, LRG_BREACH_KEY_DECISION, -1), ==,
	                 LRG_BREACH_DECISION_IMPOSSIBLE);

	/* a wall that does not give: the plan wants a small hole (4 hits),
	 * the one-piece box needs 49; at factor 2 the action fires 8 and
	 * gives up */
	a.energy = 2.0e3;
	a.radius = 0.3;
	a.hits_per_second = 30.0;
	stubborn = breach_blackboard (w, &a);
	lrg_bt_breach_set_max_hits_factor (leaf, 2.0f);
	g_assert_cmpfloat (lrg_bt_breach_get_max_hits_factor (leaf), ==, 2.0f);
	g_assert_cmpint (run_breach (leaf, stubborn, w, NULL), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpuint (lrg_bt_breach_get_plan (leaf)->hits, ==, 4);
	g_assert_cmpuint (lrg_bt_breach_get_hits_fired (leaf), ==, 8);
	g_assert_cmpint (wall->state, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);

	/* the wall is taken out of the world mid-run: through, success */
	lrg_bt_breach_set_max_hits_factor (leaf, 1000.0f);
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), stubborn, (gfloat) STEP), ==, LRG_BT_STATUS_RUNNING);
	g_assert_true (lrg_destruction_world_remove (w, LRG_DESTRUCTIBLE (wall)));
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (leaf), stubborn, (gfloat) STEP), ==, LRG_BT_STATUS_SUCCESS);
}

static void
test_tree_asset (void)
{
	static const gchar *text =
		"root:\n"
		"  type: selector\n"
		"  id: root\n"
		"  children:\n"
		"  - {type: is_unsafe, id: unsafe}\n"
		"  - {type: heard_blast, id: heard, threshold: 0.6}\n"
		"  - type: sequence\n"
		"    id: assault\n"
		"    children:\n"
		"    - type: inverter\n"
		"      id: exposed\n"
		"      child: {type: cover_intact, id: cover, max_state: 1}\n"
		"    - {type: breach, id: breach, max_hits_factor: 2.5}\n";
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgBtAsset)  asset = NULL;
	g_autoptr(LrgBtRunner) runner = NULL;
	g_autoptr(LrgBlackboard) bb = NULL;
	g_autoptr(GError) error = NULL;
	LrgBtNodeKind kind;
	LrgBreachAttacker a;
	LrgBTStatus status = LRG_BT_STATUS_RUNNING;
	TestBox *wall = add_wall (w, "wall", 4.85, 0, -1, 5.15, 2, 1, "wood");
	guint n = 0;

	lrg_bt_destruction_register_node_types ();
	lrg_bt_destruction_register_node_types ();   /* twice is harmless */
	g_assert_true (lrg_bt_lookup_node_type ("heard_blast", &kind));
	g_assert_cmpint (kind, ==, LRG_BT_NODE_KIND_LEAF);
	g_assert_true (lrg_bt_lookup_node_type ("cover_intact", NULL));
	g_assert_true (lrg_bt_lookup_node_type ("is_unsafe", NULL));
	g_assert_true (lrg_bt_lookup_node_type ("breach", NULL));

	charge (&a, 0.0);
	bb = breach_blackboard (w, &a);
	asset = lrg_bt_asset_new_from_data (text, -1, &error);
	g_assert_no_error (error);
	runner = lrg_bt_runner_new (asset, NULL, bb, &error);
	g_assert_no_error (error);
	g_assert_nonnull (runner);

	/* the keys of the file reached the nodes' properties */
	g_assert_true (LRG_IS_BT_HEARD_BLAST (lrg_bt_runner_get_node (runner, "heard")));
	g_assert_cmpfloat (lrg_bt_heard_blast_get_threshold (
	                       LRG_BT_HEARD_BLAST (lrg_bt_runner_get_node (runner, "heard"))), ==, 0.6f);
	g_assert_cmpint (lrg_bt_cover_intact_get_max_state (
	                     LRG_BT_COVER_INTACT (lrg_bt_runner_get_node (runner, "cover"))), ==, 1);
	g_assert_cmpfloat (lrg_bt_breach_get_max_hits_factor (
	                       LRG_BT_BREACH (lrg_bt_runner_get_node (runner, "breach"))), ==, 2.5f);
	g_assert_true (LRG_IS_BT_IS_UNSAFE (lrg_bt_runner_get_node (runner, "unsafe")));

	/* not unsafe, heard nothing, no cover: the tree breaches the wall */
	while (status == LRG_BT_STATUS_RUNNING && n < 1000)
	{
		status = lrg_bt_runner_tick (runner, (gfloat) STEP);
		lrg_destruction_world_step (w, STEP);
		n++;
	}
	g_assert_cmpint (status, ==, LRG_BT_STATUS_SUCCESS);
	g_assert_cmpint (wall->state, ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/ai-destruction/sense/hearing", test_hearing);
	g_test_add_func ("/ai-destruction/sense/order-and-reentrancy", test_order_and_reentrancy);
	g_test_add_func ("/ai-destruction/sense/cover-lost", test_cover_lost);
	g_test_add_func ("/ai-destruction/sense/unsafe", test_unsafe);
	g_test_add_func ("/ai-destruction/sense/path-changed", test_path_changed);
	g_test_add_func ("/ai-destruction/sense/evaluate-cover", test_evaluate_cover);
	g_test_add_func ("/ai-destruction/sense/memory", test_memory);
	g_test_add_func ("/ai-destruction/sense/determinism", test_determinism);
	g_test_add_func ("/ai-destruction/sense/state-roundtrip", test_state_roundtrip);
	g_test_add_func ("/ai-destruction/planner/attacker", test_attacker_boxed);
	g_test_add_func ("/ai-destruction/planner/trace", test_trace);
	g_test_add_func ("/ai-destruction/planner/wood-over-concrete", test_plan_wood_over_concrete);
	g_test_add_func ("/ai-destruction/planner/decisions", test_plan_decisions);
	g_test_add_func ("/ai-destruction/planner/hits-match", test_plan_hits_match);
	g_test_add_func ("/ai-destruction/planner/real-wall-hole", test_real_wall_hole);
	g_test_add_func ("/ai-destruction/planner/hits-real-mesh", test_plan_hits_real_mesh);
	g_test_add_func ("/ai-destruction/leaves/conditions", test_conditions);
	g_test_add_func ("/ai-destruction/leaves/breach", test_breach_leaf);
	g_test_add_func ("/ai-destruction/leaves/breach-real-mesh", test_breach_leaf_real_mesh);
	g_test_add_func ("/ai-destruction/leaves/breach-failures", test_breach_leaf_failures);
	g_test_add_func ("/ai-destruction/leaves/tree-asset", test_tree_asset);

	result = g_test_run ();
	test_box_log_free ();
	return result;
}
