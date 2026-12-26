/* test-dynamics-contact-state.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The dynamics world's contact state (0.18.1): the solver memory a second
 * world needs, beside exact poses, velocities and rest, to step a pile of
 * bodies in moving contact bit for bit like the world it was copied from,
 * although it holds the bodies in other slots.
 *
 * lrg_dyn_save_contact_state() / lrg_dyn_load_contact_state() are internal
 * (G_GNUC_INTERNAL, src/physics/lrg-dynamics-private.h): this test links
 * the static library, not the shared one (see its rule in tests/Makefile).
 */

#include <string.h>
#include <glib.h>
#include <libregnum.h>
#include "physics/lrg-dynamics-private.h"

#define PILE        (16u)     /* dynamic bodies of the pile */
#define WARMUP      (50u)     /* steps before the copy: the pile is landing */
#define RUN         (600u)    /* steps both worlds take after it */
#define STEP        (1.0f / 60.0f)

/* one side: a world, its ground, a ledge, and the pile in pile order */
typedef struct
{
	LrgDynamicsWorld *world;
	guint             ground;
	guint             ledge;
	guint             pile[PILE + 2u];   /* + bodies added mid-run */
	guint             n_pile;
} Side;

/* everything of one body a copy needs */
typedef struct
{
	gfloat   center[3];
	gfloat   orientation[4];
	gfloat   linear[3];
	gfloat   angular[3];
	guint    quiet;
	gboolean sleeping;
	gboolean frozen;
} BodyState;

/* a small deterministic stream for the pile's shapes and spins */
static guint32
next_random (guint32 *state)
{
	*state = *state * 1664525u + 1013904223u;
	return *state >> 8;
}

static gfloat
random_range (guint32 *state,
              gfloat   lo,
              gfloat   hi)
{
	return lo + (hi - lo) * ((gfloat) (next_random (state) & 0xffffu) / 65535.0f);
}

/* the shape of pile body @i: boxes of several sizes, every fourth a slab
 * (generic spheres never quite stop rolling, and the pile has to sleep) */
static LrgPhysicsShape *
pile_shape (guint i)
{
	guint32 seed = 977u + 31u * i;

	if (i % 4u == 3u)
		return lrg_physics_shape_new_box (random_range (&seed, 0.3f, 0.5f), 0.08f, random_range (&seed, 0.2f, 0.35f));
	return lrg_physics_shape_new_box (random_range (&seed, 0.15f, 0.4f), random_range (&seed, 0.12f, 0.3f),
	                                  random_range (&seed, 0.15f, 0.4f));
}

static gfloat
pile_mass (guint i)
{
	return 1.0f + 0.5f * (gfloat) (i % 5u);
}

/* pile_tune:
 * What the owner of a body sets beside its shape and mass, on every side
 * alike: here damping that lets the pile come to rest within a few
 * seconds. */
static void
pile_tune (LrgDynamicsWorld *world,
           guint             body)
{
	g_assert_true (lrg_dynamics_world_set_damping (world, body, 0.4f, 2.5f, NULL));
}

/* side_begin:
 * A world with gravity, a ground plane and a static ledge the pile lands
 * half on. @junk bodies are added first and some removed again, so the
 * ground and everything after it sit in other slots than in a world with
 * another @junk, and the free list is not empty. */
static void
side_begin (Side  *side,
            guint  junk)
{
	g_autoptr(LrgPhysicsShape) ledge = lrg_physics_shape_new_box (1.2f, 0.25f, 1.2f);
	g_autoptr(LrgPhysicsShape) pebble = lrg_physics_shape_new_sphere (0.1f);
	const gfloat               gravity[3] = { 0.0f, -9.81f, 0.0f };
	const gfloat               up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat               ledge_at[3] = { 0.9f, 0.25f, 0.0f };
	guint                      ids[8];
	guint                      i;

	g_assert_cmpuint (junk, <=, G_N_ELEMENTS (ids));
	memset (side, 0, sizeof (*side));
	side->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (side->world, gravity, NULL));
	/* rough ground (the plane takes the world material): what slides off
	 * the pile stops */
	g_assert_true (lrg_dynamics_world_set_material (side->world, 0.0f, 0.9f, NULL));
	for (i = 0; i < junk; i++)
	{
		const gfloat far_away[3] = { 500.0f + (gfloat) i, 0.5f, 500.0f };

		g_assert_true (lrg_dynamics_world_add_body (side->world, pebble, LRG_DYNAMICS_BODY_STATIC, 0.0f, far_away, NULL,
		                                            &ids[i], NULL));
	}
	g_assert_true (lrg_dynamics_world_add_plane (side->world, up, 0.0f, &side->ground, NULL));
	g_assert_true (lrg_dynamics_world_add_body (side->world, ledge, LRG_DYNAMICS_BODY_STATIC, 0.0f, ledge_at, NULL,
	                                            &side->ledge, NULL));
	/* every other junk body goes: holes below the pile's slots */
	for (i = 0; i < junk; i += 2)
		g_assert_true (lrg_dynamics_world_remove_body (side->world, ids[i], NULL));
}

static void
side_clear (Side *side)
{
	g_clear_object (&side->world);
}

/* side_drop_pile:
 * The source side's pile: PILE bodies in a loose column over the ledge's
 * edge, each with a push and a spin, added in pile order. */
static void
side_drop_pile (Side *side)
{
	guint32 seed = 20261218u;
	guint   i;

	for (i = 0; i < PILE; i++)
	{
		g_autoptr(LrgPhysicsShape) shape = pile_shape (i);
		gfloat                     at[3];
		gfloat                     linear[3];
		gfloat                     angular[3];

		at[0] = random_range (&seed, -0.5f, 0.6f);
		at[1] = 1.0f + 0.55f * (gfloat) i;
		at[2] = random_range (&seed, -0.4f, 0.4f);
		linear[0] = random_range (&seed, -0.6f, 0.6f);
		linear[1] = random_range (&seed, -2.5f, -0.5f);
		linear[2] = random_range (&seed, -0.6f, 0.6f);
		angular[0] = random_range (&seed, -3.0f, 3.0f);
		angular[1] = random_range (&seed, -3.0f, 3.0f);
		angular[2] = random_range (&seed, -3.0f, 3.0f);
		g_assert_true (lrg_dynamics_world_add_body (side->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, pile_mass (i), at, NULL,
		                                            &side->pile[i], NULL));
		pile_tune (side->world, side->pile[i]);
		g_assert_true (lrg_dynamics_world_set_linear_velocity (side->world, side->pile[i], linear, NULL));
		g_assert_true (lrg_dynamics_world_set_angular_velocity (side->world, side->pile[i], angular, NULL));
	}
	side->n_pile = PILE;
}

static void
body_state_read (LrgDynamicsWorld *world,
                 guint             body,
                 BodyState        *state)
{
	memset (state, 0, sizeof (*state));
	g_assert_true (lrg_dyn_get_body_exact_pose (world, body, state->center, state->orientation));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (world, body, state->linear, NULL));
	g_assert_true (lrg_dynamics_world_get_angular_velocity (world, body, state->angular, NULL));
	g_assert_true (lrg_dyn_get_body_rest (world, body, &state->quiet, &state->sleeping, &state->frozen));
}

/* body_copy:
 * Makes @state's body again in @world: the way a destructible rebuilds a
 * piece from a snapshot (the public constructor, then the exact pose, the
 * velocities and the rest). */
static guint
body_copy (LrgDynamicsWorld *world,
           guint             i,
           const BodyState  *state)
{
	g_autoptr(LrgPhysicsShape) shape = pile_shape (i);
	const gfloat               origin[3] = { 0.0f, 50.0f + (gfloat) i, 0.0f };
	guint                      body = 0;

	g_assert_true (lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, pile_mass (i), origin, NULL,
	                                            &body, NULL));
	pile_tune (world, body);
	g_assert_true (lrg_dyn_set_body_exact_pose (world, body, state->center, state->orientation));
	if (!state->frozen)
	{
		g_assert_true (lrg_dynamics_world_set_linear_velocity (world, body, state->linear, NULL));
		g_assert_true (lrg_dynamics_world_set_angular_velocity (world, body, state->angular, NULL));
	}
	g_assert_true (lrg_dyn_set_body_rest (world, body, state->quiet, state->sleeping, state->frozen));
	return body;
}

/* side_copy_pile:
 * The pile of @from in @to, the bodies added in REVERSE pile order (so
 * their slots run the other way) but listed in pile order. */
static void
side_copy_pile (Side *to,
                Side *from)
{
	guint i;

	for (i = from->n_pile; i > 0; i--)
	{
		BodyState state;

		body_state_read (from->world, from->pile[i - 1u], &state);
		to->pile[i - 1u] = body_copy (to->world, i - 1u, &state);
	}
	to->n_pile = from->n_pile;
}

/* sides_equal:
 * Every pile body's exact pose, velocities and rest, bit for bit. */
static gboolean
sides_equal (Side *a,
             Side *b)
{
	guint i;

	if (a->n_pile != b->n_pile)
		return FALSE;
	for (i = 0; i < a->n_pile; i++)
	{
		BodyState x;
		BodyState y;

		body_state_read (a->world, a->pile[i], &x);
		body_state_read (b->world, b->pile[i], &y);
		if (memcmp (x.center, y.center, sizeof (x.center)) != 0 ||
		    memcmp (x.orientation, y.orientation, sizeof (x.orientation)) != 0 ||
		    memcmp (x.linear, y.linear, sizeof (x.linear)) != 0 ||
		    memcmp (x.angular, y.angular, sizeof (x.angular)) != 0 ||
		    x.quiet != y.quiet || x.sleeping != y.sleeping || x.frozen != y.frozen)
			return FALSE;
	}
	return TRUE;
}

static GByteArray *
side_save (Side *side)
{
	GByteArray *bytes = g_byte_array_new ();

	g_assert_true (lrg_dyn_save_contact_state (side->world, side->pile, side->n_pile, NULL, NULL, bytes));
	return bytes;
}

static gboolean
bytes_equal (const GByteArray *a,
             const GByteArray *b)
{
	return a->len == b->len && memcmp (a->data, b->data, a->len) == 0;
}

static void
side_step (Side *side)
{
	guint substeps = 0;

	g_assert_true (lrg_dynamics_world_step (side->world, STEP, &substeps, NULL));
	g_assert_cmpuint (substeps, ==, 1);
}

static guint
side_awake (Side *side)
{
	guint n = 0;
	guint i;

	for (i = 0; i < side->n_pile; i++)
	{
		gboolean sleeping = TRUE;

		g_assert_true (lrg_dynamics_world_get_sleeping (side->world, side->pile[i], &sleeping, NULL));
		if (!sleeping)
			n++;
	}
	return n;
}

/* source_prepare:
 * The source side, stepped until its pile is landing: bodies awake and in
 * contact with the ground, the ledge and one another. */
static void
source_prepare (Side *source,
                guint junk)
{
	guint i;

	side_begin (source, junk);
	side_drop_pile (source);
	/* two bodies come and go after the pile: free slots, which the next
	 * new bodies will take (last freed first) */
	{
		g_autoptr(LrgPhysicsShape) pebble = lrg_physics_shape_new_sphere (0.1f);
		const gfloat               far_away[3] = { -500.0f, 0.5f, -500.0f };
		guint                      ids[2];

		for (i = 0; i < 2; i++)
			g_assert_true (lrg_dynamics_world_add_body (source->world, pebble, LRG_DYNAMICS_BODY_STATIC, 0.0f, far_away,
			                                            NULL, &ids[i], NULL));
		g_assert_true (lrg_dynamics_world_remove_body (source->world, ids[0], NULL));
		g_assert_true (lrg_dynamics_world_remove_body (source->world, ids[1], NULL));
	}
	for (i = 0; i < WARMUP; i++)
		side_step (source);
	g_assert_cmpuint (side_awake (source), >=, PILE / 2u);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (source->world), >=, 6);
}

/* run_both:
 * Steps both sides @steps times; returns the first step (from 1) after
 * which they differ, or 0. With @check_memory the two contact states are
 * compared after every step as well: not only where the bodies are, but
 * everything the next step will read. */
static guint
run_both (Side     *a,
          Side     *b,
          guint     steps,
          gboolean  check_memory)
{
	guint i;

	for (i = 0; i < steps; i++)
	{
		side_step (a);
		side_step (b);
		if (!sides_equal (a, b))
			return i + 1u;
		if (check_memory)
		{
			g_autoptr(GByteArray) x = side_save (a);
			g_autoptr(GByteArray) y = side_save (b);

			if (!bytes_equal (x, y))
				return i + 1u;
		}
	}
	return 0;
}

/* The property: a second world that holds the same bodies in other slots
 * (added in reverse, after another number of earlier bodies) and loads
 * the first world's contact state steps bit for bit like it, 600 steps,
 * from moving contact through sleep; a body removed and bodies added on
 * both sides on the way keep it so. */
static void
test_same_bodies_other_slots (void)
{
	Side                  source;
	Side                  copy;
	g_autoptr(GByteArray) saved = NULL;
	g_autoptr(GByteArray) again = NULL;
	g_autoptr(GError)     error = NULL;
	guint                 dropped = 99;
	guint                 parted;
	guint                 i;

	source_prepare (&source, 5);
	side_begin (&copy, 2);
	side_copy_pile (&copy, &source);
	/* the copy is the same bodies ... */
	g_assert_true (sides_equal (&source, &copy));
	/* ... in other slots */
	g_assert_cmpuint (source.ground, !=, copy.ground);
	g_assert_cmpuint (source.pile[0], !=, copy.pile[0]);

	saved = side_save (&source);
	g_assert_true (lrg_dyn_check_contact_state (saved->data, saved->len, source.n_pile));
	g_assert_true (lrg_dyn_load_contact_state (copy.world, copy.pile, copy.n_pile, saved->data, saved->len, NULL, NULL,
	                                           &dropped, &error));
	g_assert_no_error (error);
	/* the ground and the ledge were found by what they are */
	g_assert_cmpuint (dropped, ==, 0);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (copy.world), ==,
	                  lrg_dynamics_world_get_manifold_count (source.world));
	/* what the copy would save now is what it loaded */
	again = side_save (&copy);
	g_assert_true (bytes_equal (saved, again));
	/* loading moved nothing */
	g_assert_true (sides_equal (&source, &copy));

	/* moving contact: 120 steps */
	parted = run_both (&source, &copy, 120, TRUE);
	g_assert_cmpuint (parted, ==, 0);
	g_assert_cmpuint (side_awake (&source), >, 0);

	/* a body leaves and two arrive on both sides: the new bodies get the
	 * same rank on both although their slots differ, and land on the pile */
	g_assert_true (lrg_dynamics_world_remove_body (source.world, source.pile[4], NULL));
	g_assert_true (lrg_dynamics_world_remove_body (copy.world, copy.pile[4], NULL));
	for (i = 0; i < 2; i++)
	{
		BodyState state;
		Side     *sides[2];
		guint     k;

		memset (&state, 0, sizeof (state));
		state.center[0] = 0.1f + 0.3f * (gfloat) i;
		state.center[1] = 4.0f + 0.8f * (gfloat) i;
		state.center[2] = -0.05f;
		state.orientation[3] = 1.0f;
		state.linear[1] = -3.0f;
		state.angular[2] = 1.5f;
		sides[0] = &source;
		sides[1] = &copy;
		for (k = 0; k < 2; k++)
		{
			guint body = body_copy (sides[k]->world, PILE + i, &state);

			if (i == 0)
				sides[k]->pile[4] = body;
			else
				sides[k]->pile[sides[k]->n_pile++] = body;
		}
	}
	g_assert_true (sides_equal (&source, &copy));

	/* to rest and beyond: 600 steps in all */
	parted = run_both (&source, &copy, RUN - 120, TRUE);
	g_assert_cmpuint (parted, ==, 0);
	g_assert_cmpuint (side_awake (&source), ==, 0);
	g_assert_cmpuint (side_awake (&copy), ==, 0);

	side_clear (&copy);
	side_clear (&source);
}

/* The same copy without the contact state parts from the source: the test
 * above can fail. (Exact poses, velocities and rest alone are the 0.18.0
 * snapshot.) */
static void
test_without_it_they_part (void)
{
	Side  source;
	Side  copy;
	guint parted;

	source_prepare (&source, 5);
	side_begin (&copy, 2);
	side_copy_pile (&copy, &source);
	g_assert_true (sides_equal (&source, &copy));
	parted = run_both (&source, &copy, RUN, FALSE);
	g_assert_cmpuint (parted, >, 0);
	g_test_message ("without the contact state the copy parts at step %u", parted);

	side_clear (&copy);
	side_clear (&source);
}

/* Equal slots are not enough either: a copy built in the same order in
 * an equal world still lacks the manifolds (warm start, matched points). */
static void
test_same_slots_without_it_part (void)
{
	Side  source;
	Side  copy;
	guint parted;
	guint i;

	source_prepare (&source, 5);
	side_begin (&copy, 5);
	for (i = 0; i < source.n_pile; i++)
	{
		BodyState state;

		body_state_read (source.world, source.pile[i], &state);
		copy.pile[i] = body_copy (copy.world, i, &state);
	}
	copy.n_pile = source.n_pile;
	g_assert_cmpuint (source.pile[0], ==, copy.pile[0]);
	g_assert_true (sides_equal (&source, &copy));
	parted = run_both (&source, &copy, RUN, FALSE);
	g_assert_cmpuint (parted, >, 0);

	side_clear (&copy);
	side_clear (&source);
}

/* A world that saves and never loads is not changed by saving: it steps
 * like a world that never saved. */
static void
test_saving_changes_nothing (void)
{
	Side  plain;
	Side  saver;
	guint i;

	source_prepare (&plain, 3);
	source_prepare (&saver, 3);
	for (i = 0; i < 200; i++)
	{
		g_autoptr(GByteArray) bytes = side_save (&saver);

		g_assert_cmpuint (bytes->len, >, 0);
		side_step (&plain);
		side_step (&saver);
		g_assert_true (sides_equal (&plain, &saver));
	}
	side_clear (&saver);
	side_clear (&plain);
}

/* partner callbacks: the ledge named 77 by the caller */
static guint64
name_ledge (LrgDynamicsWorld *world,
            guint             body_id,
            gpointer          user_data)
{
	const Side *side = user_data;

	g_assert_true (world == side->world);
	return body_id == side->ledge ? 77u : 0u;
}

static guint
find_ledge (LrgDynamicsWorld *world,
            guint64           name,
            gpointer          user_data)
{
	const Side *side = user_data;

	g_assert_true (world == side->world);
	return name == 77u ? side->ledge : LRG_DYNAMICS_WORLD_BODY;
}

/* a resolver that answers with a body of the list: not acceptable */
static guint
find_wrong (LrgDynamicsWorld *world,
            guint64           name,
            gpointer          user_data)
{
	const Side *side = user_data;

	return side->pile[0];
}

/* A partner outside the list: named and found by the caller's functions;
 * not found, its manifolds are dropped, counted, and the rest loads. */
static void
test_partners (void)
{
	Side                  source;
	Side                  copy;
	Side                  cold;
	Side                  wrong;
	g_autoptr(GByteArray) named = g_byte_array_new ();
	g_autoptr(GError)     error = NULL;
	guint                 dropped = 0;
	guint                 dropped_cold = 0;
	guint                 dropped_wrong = 0;
	guint                 ledge_manifolds = 0;
	guint                 saved_manifolds;
	guint                 i;

	source_prepare (&source, 5);
	/* the pile does touch the ledge */
	for (i = 0; i < lrg_dynamics_world_get_contact_count (source.world); i++)
	{
		LrgDynamicsContactKind kind;
		guint                  body_a = 0;
		guint                  body_b = 0;
		gfloat                 point[3];
		gfloat                 normal[3];
		gfloat                 depth = 0.0f;

		g_assert_true (lrg_dynamics_world_get_contact (source.world, i, &kind, &body_a, &body_b, point, normal, &depth,
		                                               NULL));
		if (body_a == source.ledge || body_b == source.ledge)
			ledge_manifolds++;
	}
	g_assert_cmpuint (ledge_manifolds, >, 0);
	g_assert_true (lrg_dyn_save_contact_state (source.world, source.pile, source.n_pile, name_ledge, &source, named));
	saved_manifolds = lrg_dynamics_world_get_manifold_count (source.world);

	/* found by the caller's function: all of it loads, and the copy runs
	 * like the source */
	side_begin (&copy, 2);
	side_copy_pile (&copy, &source);
	g_assert_true (lrg_dyn_load_contact_state (copy.world, copy.pile, copy.n_pile, named->data, named->len, find_ledge,
	                                           &copy, &dropped, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (dropped, ==, 0);
	g_assert_cmpuint (run_both (&source, &copy, 60, FALSE), ==, 0);

	/* nobody to ask: the ledge's manifolds are dropped, the others load */
	side_begin (&cold, 2);
	side_copy_pile (&cold, &source);
	g_assert_true (lrg_dyn_load_contact_state (cold.world, cold.pile, cold.n_pile, named->data, named->len, NULL, NULL,
	                                           &dropped_cold, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (dropped_cold, >=, ledge_manifolds);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (cold.world), ==, saved_manifolds - dropped_cold);

	/* an answer that is one of the listed bodies is no answer */
	side_begin (&wrong, 2);
	side_copy_pile (&wrong, &source);
	g_assert_true (lrg_dyn_load_contact_state (wrong.world, wrong.pile, wrong.n_pile, named->data, named->len, find_wrong,
	                                           &wrong, &dropped_wrong, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (dropped_wrong, ==, dropped_cold);

	side_clear (&wrong);
	side_clear (&cold);
	side_clear (&copy);
	side_clear (&source);
}

/* A partner that is somewhere else on the loading side (the built-in name
 * is its state): its manifolds are dropped, nothing else is refused. */
static void
test_partner_out_of_step (void)
{
	Side                  source;
	Side                  copy;
	g_autoptr(GByteArray) saved = NULL;
	g_autoptr(GError)     error = NULL;
	const gfloat          elsewhere[3] = { 0.9f, 0.2f, 0.0f };
	const gfloat          upright[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	guint                 dropped = 0;

	source_prepare (&source, 5);
	saved = side_save (&source);
	side_begin (&copy, 2);
	g_assert_true (lrg_dynamics_world_set_pose (copy.world, copy.ledge, elsewhere, upright, NULL));
	side_copy_pile (&copy, &source);
	g_assert_true (lrg_dyn_load_contact_state (copy.world, copy.pile, copy.n_pile, saved->data, saved->len, NULL, NULL,
	                                           &dropped, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (dropped, >, 0);

	side_clear (&copy);
	side_clear (&source);
}

/* refused:
 * @data must be refused by the check and by the load, and the load must
 * leave @copy as it was: its bodies, and what it would save. */
static void
assert_refused (Side         *copy,
                Side         *twin,
                const guint8 *data,
                gsize         size,
                const gchar  *what)
{
	g_autoptr(GByteArray) before = side_save (copy);
	g_autoptr(GByteArray) after = NULL;
	g_autoptr(GError)     error = NULL;
	guint                 dropped = 5;

	if (lrg_dyn_check_contact_state (data, size, copy->n_pile))
		g_error ("the check accepted a contact state with %s", what);
	if (lrg_dyn_load_contact_state (copy->world, copy->pile, copy->n_pile, data, size, NULL, NULL, &dropped, &error))
		g_error ("the load accepted a contact state with %s", what);
	g_assert_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_INVALID);
	g_assert_cmpuint (dropped, ==, 0);
	after = side_save (copy);
	if (!bytes_equal (before, after) || !sides_equal (copy, twin))
		g_error ("a refused contact state with %s changed the world", what);
}

static void
put_u32 (guint8  *at,
         guint32  value)
{
	value = GUINT32_TO_LE (value);
	memcpy (at, &value, 4);
}

static guint32
get_u32 (const guint8 *at)
{
	guint32 value;

	memcpy (&value, at, 4);
	return GUINT32_FROM_LE (value);
}

/* Untrusted bytes: every truncation and a set of damaged fields are
 * refused with nothing changed; a world that only ever saw refused loads
 * steps like one that saw none. */
static void
test_bad_bytes (void)
{
	Side                   source;
	Side                   copy;
	Side                   twin;
	g_autoptr(GByteArray)  saved = NULL;
	g_autofree guint8     *work = NULL;
	g_autoptr(GError)      error = NULL;
	const guint32          nan_bits = 0x7fc00000u;
	gsize                  bodies_at;
	gsize                  manifolds_at;
	guint32                n_free;
	gsize                  size;
	guint                  i;

	source_prepare (&source, 5);
	saved = side_save (&source);
	side_begin (&copy, 2);
	side_copy_pile (&copy, &source);
	side_begin (&twin, 2);
	side_copy_pile (&twin, &source);

	/* every shorter length, and one byte more */
	for (size = 0; size < saved->len; size++)
		assert_refused (&copy, &twin, saved->data, size, "a truncated end");
	work = g_malloc (saved->len + 1u);
	memcpy (work, saved->data, saved->len);
	work[saved->len] = 0;
	assert_refused (&copy, &twin, work, saved->len + 1u, "a byte too many");
	assert_refused (&copy, &twin, NULL, 0, "no bytes");

	/* layout: magic, version, remainder, group counter, rank counter,
	 * free count, free ranks, body count, bodies of 33 bytes, ... */
	n_free = get_u32 (saved->data + 20);
	g_assert_cmpuint (n_free, >, 0);
	bodies_at = 24u + 4u * n_free;
	g_assert_cmpuint (get_u32 (saved->data + bodies_at), ==, source.n_pile);
	manifolds_at = bodies_at + 4u + 33u * source.n_pile;
	g_assert_cmpuint (get_u32 (saved->data + manifolds_at), >, 0);

#define DAMAGE(offset, value, what) \
	G_STMT_START { \
		memcpy (work, saved->data, saved->len); \
		put_u32 (work + (offset), (value)); \
		assert_refused (&copy, &twin, work, saved->len, (what)); \
	} G_STMT_END

	DAMAGE (0, 0x12345678u, "another magic");
	DAMAGE (4, 2u, "another version");
	DAMAGE (8, nan_bits, "a clock remainder that is no number");
	DAMAGE (8, 0xbf800000u, "a negative clock remainder");
	DAMAGE (16, 0xffffffffu, "a rank counter beyond the slot range");
	DAMAGE (16, 0u, "a rank counter below the ranks in use");
	DAMAGE (20, 0x40000000u, "more free ranks than bytes");
	DAMAGE (24, get_u32 (saved->data + bodies_at + 4u), "a free rank that a body holds");
	DAMAGE (bodies_at, source.n_pile + 1u, "another body count");
	DAMAGE (bodies_at, source.n_pile - 1u, "another body count");
	DAMAGE (bodies_at + 4u, get_u32 (saved->data + bodies_at + 4u + 33u), "two bodies of one rank");
	DAMAGE (bodies_at + 4u + 9u, nan_bits, "a box that is no number");
	DAMAGE (manifolds_at, 0x30000000u, "more manifolds than bytes");
	DAMAGE (manifolds_at, get_u32 (saved->data + manifolds_at) + 1u, "a manifold count beyond the bytes");
	DAMAGE (manifolds_at, get_u32 (saved->data + manifolds_at) - 1u, "bytes after the last manifold");
#undef DAMAGE

	/* a body reference beyond the list, wherever the first listed one is */
	for (i = 0; i < 2; i++)
	{
		gsize at = manifolds_at + 4u;

		memcpy (work, saved->data, saved->len);
		/* reference A: kind, then an index (listed) or a name and a rank */
		if (work[at] != 0u)
			at += 1u + 8u + 4u;
		if (work[at] != 0u)
			continue;
		if (i == 0)
			put_u32 (work + at + 1u, source.n_pile);
		else
			work[at] = 3u;
		assert_refused (&copy, &twin, work, saved->len, i == 0 ? "a body index beyond the list" : "an unknown reference kind");
	}

	/* the list itself: an id twice, an unknown id (nothing in the bytes
	 * is wrong, so the error is about the bodies) */
	{
		guint list[PILE + 2u];
		guint dropped = 0;

		memcpy (list, copy.pile, sizeof (list));
		list[1] = list[0];
		g_assert_false (lrg_dyn_load_contact_state (copy.world, list, copy.n_pile, saved->data, saved->len, NULL, NULL,
		                                            &dropped, &error));
		g_assert_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_MISSING);
		g_clear_error (&error);
		list[1] = 0x00ffff00u;
		g_assert_false (lrg_dyn_load_contact_state (copy.world, list, copy.n_pile, saved->data, saved->len, NULL, NULL,
		                                            &dropped, &error));
		g_assert_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_MISSING);
		g_clear_error (&error);
		{
			g_autoptr(GByteArray) none = g_byte_array_new ();

			g_assert_false (lrg_dyn_save_contact_state (copy.world, list, copy.n_pile, NULL, NULL, none));
			g_assert_cmpuint (none->len, ==, 0);
		}
		g_assert_true (sides_equal (&copy, &twin));
	}

	/* after all that the copy is still a world that never loaded: it
	 * steps like its twin */
	g_assert_cmpuint (run_both (&copy, &twin, 120, TRUE), ==, 0);

	/* and the real bytes still load */
	side_clear (&copy);
	side_begin (&copy, 2);
	side_copy_pile (&copy, &source);
	g_assert_true (lrg_dyn_load_contact_state (copy.world, copy.pile, copy.n_pile, saved->data, saved->len, NULL, NULL,
	                                           NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (run_both (&source, &copy, 60, TRUE), ==, 0);

	side_clear (&twin);
	side_clear (&copy);
	side_clear (&source);
}

/* The chain: a world that loaded saves for a third, which holds the
 * bodies in yet other slots, joins later and runs like both. */
static void
test_copy_of_a_copy (void)
{
	Side                  source;
	Side                  second;
	Side                  third;
	g_autoptr(GByteArray) first_bytes = NULL;
	g_autoptr(GByteArray) second_bytes = NULL;
	g_autoptr(GError)     error = NULL;
	guint                 dropped = 0;
	guint                 i;

	source_prepare (&source, 5);
	first_bytes = side_save (&source);
	side_begin (&second, 2);
	side_copy_pile (&second, &source);
	g_assert_true (lrg_dyn_load_contact_state (second.world, second.pile, second.n_pile, first_bytes->data,
	                                           first_bytes->len, NULL, NULL, &dropped, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (run_both (&source, &second, 40, TRUE), ==, 0);

	/* the third copies the second (not the source), forward order, in a
	 * world with no earlier bodies at all */
	second_bytes = side_save (&second);
	side_begin (&third, 0);
	for (i = 0; i < second.n_pile; i++)
	{
		BodyState state;

		body_state_read (second.world, second.pile[i], &state);
		third.pile[i] = body_copy (third.world, i, &state);
	}
	third.n_pile = second.n_pile;
	g_assert_true (lrg_dyn_load_contact_state (third.world, third.pile, third.n_pile, second_bytes->data,
	                                           second_bytes->len, NULL, NULL, &dropped, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (dropped, ==, 0);
	for (i = 0; i < 400; i++)
	{
		side_step (&source);
		side_step (&second);
		side_step (&third);
		g_assert_true (sides_equal (&source, &second));
		g_assert_true (sides_equal (&source, &third));
	}
	g_assert_cmpuint (side_awake (&source), ==, 0);

	side_clear (&third);
	side_clear (&second);
	side_clear (&source);
}

/* A pile at rest: asleep bodies copied asleep wake together when one of
 * them is hit, as the source's do (sleep groups travel). */
static void
test_sleepers_wake_together (void)
{
	Side                  source;
	Side                  copy;
	g_autoptr(GByteArray) saved = NULL;
	g_autoptr(GError)     error = NULL;
	const gfloat          kick[3] = { 4.0f, 6.0f, 0.0f };
	guint                 i;

	source_prepare (&source, 5);
	for (i = 0; i < 600 && side_awake (&source) > 0; i++)
		side_step (&source);
	g_assert_cmpuint (side_awake (&source), ==, 0);

	saved = side_save (&source);
	side_begin (&copy, 2);
	side_copy_pile (&copy, &source);
	g_assert_cmpuint (side_awake (&copy), ==, 0);
	g_assert_true (lrg_dyn_load_contact_state (copy.world, copy.pile, copy.n_pile, saved->data, saved->len, NULL, NULL,
	                                           NULL, &error));
	g_assert_no_error (error);
	/* asleep, both stay as they are */
	g_assert_cmpuint (run_both (&source, &copy, 30, TRUE), ==, 0);

	g_assert_true (lrg_dynamics_world_apply_impulse (source.world, source.pile[2], kick, NULL, NULL));
	g_assert_true (lrg_dynamics_world_apply_impulse (copy.world, copy.pile[2], kick, NULL, NULL));
	/* the hit woke the bodies that slept with it, on both sides alike */
	g_assert_cmpuint (side_awake (&source), >, 1);
	g_assert_cmpuint (side_awake (&source), ==, side_awake (&copy));
	g_assert_cmpuint (run_both (&source, &copy, 400, TRUE), ==, 0);

	side_clear (&copy);
	side_clear (&source);
}

/* leave_alone:
 * A pair function that has nothing to say. */
static gboolean
leave_alone (LrgDynamicsWorld *world,
             LrgDynamicsPair  *pair,
             gpointer          user_data)
{
	(void) world;
	(void) pair;
	(void) user_data;
	return FALSE;
}

/* soft_pair:
 * Everything grips, and lies @user_data (a gfloat, m) deep in what is below. */
static gboolean
soft_pair (LrgDynamicsWorld *world,
           LrgDynamicsPair  *pair,
           gpointer          user_data)
{
	(void) world;
	pair->friction = 0.7f;
	pair->friction_at_rest = 0.7f;
	pair->sink = *(const gfloat *) user_data;
	return TRUE;
}

/* A pair function that returns FALSE leaves every contact as it is without
 * one: the same pile lands and comes to rest bit for bit alike. */
static void
test_pair_left_alone (void)
{
	Side with;
	Side without;

	side_begin (&with, 0);
	side_drop_pile (&with);
	side_begin (&without, 0);
	side_drop_pile (&without);
	lrg_dynamics_world_set_pair_func (with.world, leave_alone, NULL, NULL);
	g_assert_cmpuint (run_both (&with, &without, RUN, TRUE), ==, 0);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (with.world), >, 0);
	side_clear (&with);
	side_clear (&without);
}

/* The contact state carries what a pair function has the contacts remember:
 * with one that says nothing, and with one that lets things sink in. */
static void
test_pair_saved (void)
{
	static gfloat deep = 0.02f;
	guint         c;

	for (c = 0; c < 2; c++)
	{
		const LrgDynamicsPairFunc func = c == 0 ? leave_alone : soft_pair;
		Side                      source;
		Side                      copy;
		g_autoptr(GByteArray)     saved = NULL;
		g_autoptr(GError)         error = NULL;
		guint                     dropped = 99;
		guint                     i;

		side_begin (&source, 5);
		side_drop_pile (&source);
		lrg_dynamics_world_set_pair_func (source.world, func, &deep, NULL);
		for (i = 0; i < WARMUP + 40u; i++)
			side_step (&source);
		side_begin (&copy, 2);
		lrg_dynamics_world_set_pair_func (copy.world, func, &deep, NULL);
		side_copy_pile (&copy, &source);
		saved = side_save (&source);
		g_assert_true (lrg_dyn_load_contact_state (copy.world, copy.pile, copy.n_pile, saved->data, saved->len, NULL, NULL,
		                                           &dropped, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (dropped, ==, 0);
		g_assert_cmpuint (run_both (&source, &copy, 300, TRUE), ==, 0);
		side_clear (&copy);
		side_clear (&source);
	}
}

static gfloat
side_deepest (Side *side)
{
	gfloat deepest = 0.0f;
	guint  i;

	for (i = 0; i < lrg_dynamics_world_get_contact_count (side->world); i++)
	{
		LrgDynamicsContact contact;

		g_assert_true (lrg_dynamics_world_get_contact_info (side->world, i, &contact, NULL));
		deepest = MAX (deepest, contact.depth);
	}
	return deepest;
}

/* A world without a pair function takes over nothing of one: what lay deep
 * in something over there comes out here. And no state may say that things
 * lie deeper than a pair function could have said. */
static void
test_pair_only_there (void)
{
	static gfloat         deep = 0.1f;
	const gfloat          at_rest[3] = { -2.0f, 0.5f, 0.0f };
	g_autoptr(LrgPhysicsShape) shape = pile_shape (0);
	Side                  source;
	Side                  copy;
	g_autoptr(GByteArray) saved = NULL;
	g_autoptr(GByteArray) damaged = NULL;
	g_autoptr(GError)     error = NULL;
	gsize                 at;
	guint                 n_bad = 0;
	guint                 i;

	side_begin (&source, 0);
	/* one box alone on the ground: nothing but the ground can hold it down */
	g_assert_true (lrg_dynamics_world_add_body (source.world, shape, LRG_DYNAMICS_BODY_DYNAMIC, pile_mass (0), at_rest, NULL,
	                                            &source.pile[0], NULL));
	pile_tune (source.world, source.pile[0]);
	source.n_pile = 1;
	lrg_dynamics_world_set_pair_func (source.world, soft_pair, &deep, NULL);
	for (i = 0; i < 300; i++)
		side_step (&source);
	g_assert_cmpfloat (side_deepest (&source), >, 0.08f);
	saved = side_save (&source);

	side_begin (&copy, 0);
	side_copy_pile (&copy, &source);
	g_assert_true (lrg_dyn_load_contact_state (copy.world, copy.pile, copy.n_pile, saved->data, saved->len, NULL, NULL, NULL,
	                                           &error));
	g_assert_no_error (error);
	for (i = 0; i < copy.n_pile; i++)
		g_assert_true (lrg_dynamics_world_wake_body (copy.world, copy.pile[i], NULL));
	for (i = 0; i < 600; i++)
		side_step (&copy);
	g_assert_cmpuint (lrg_dynamics_world_get_contact_count (copy.world), >, 0);
	g_assert_cmpfloat (side_deepest (&copy), <, 0.05f);

	/* every place where the bytes hold that depth is one contact's */
	damaged = g_byte_array_new ();
	for (at = 0; at + 4u <= saved->len; at++)
	{
		const guint32 bits = get_u32 (saved->data + at);
		gfloat        value;

		memcpy (&value, &bits, 4);
		if (!(value > 0.0999f && value < 0.1001f))
			continue;
		g_byte_array_set_size (damaged, 0);
		g_byte_array_append (damaged, saved->data, saved->len);
		/* 1000 m */
		put_u32 (damaged->data + at, 0x447a0000u);
		if (!lrg_dyn_check_contact_state (damaged->data, damaged->len, source.n_pile))
			n_bad++;
	}
	g_assert_cmpuint (n_bad, >, 0);
	side_clear (&copy);
	side_clear (&source);
}

static void
hear_nothing (LrgDynamicsWorld   *world,
              LrgDynamicsContact *contact,
              gpointer            user_data)
{
	(void) world;
	(void) contact;
	(void) user_data;
}

/* throw_down:
 * A box that comes down on the ledge with 30 m/s, up to where that is seen. */
static guint
throw_down (Side            *side,
            LrgPhysicsShape *shape)
{
	const gfloat at[3] = { 0.9f, 3.0f, 0.0f };
	const gfloat down[3] = { 0.0f, -30.0f, 0.0f };
	guint        body = 0;
	guint        i;

	g_assert_true (lrg_dynamics_world_add_body (side->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, at, NULL, &body, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (side->world, body, down, NULL));
	for (i = 0; i < 60 && !(lrg_dyn_world_get_coming_speed (side->world, body, side->ledge) > 0.0f); i++)
		side_step (side);
	g_assert_cmpfloat (lrg_dyn_world_get_coming_speed (side->world, body, side->ledge), >, 25.0f);
	return body;
}

/* How fast a body came is of that body alone: not of the one that is made in
 * its slot, and not of one that a loaded state has put elsewhere. */
static void
test_coming_is_forgotten (void)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.2f, 0.2f, 0.2f);
	const gfloat               beside[3] = { 0.9f, 0.7f, 0.0f };
	g_autoptr(GByteArray)      saved = NULL;
	g_autoptr(GError)          error = NULL;
	Side                       side;
	guint                      first;
	guint                      second = 0;

	side_begin (&side, 0);
	lrg_dyn_world_watch_coming (side.world, hear_nothing, NULL);
	first = throw_down (&side, shape);
	g_assert_true (lrg_dynamics_world_remove_body (side.world, first, NULL));
	g_assert_true (lrg_dynamics_world_add_body (side.world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, beside, NULL, &second, NULL));
	g_assert_cmpfloat (lrg_dyn_world_get_coming_speed (side.world, second, side.ledge), ==, 0.0f);
	g_assert_true (lrg_dynamics_world_remove_body (side.world, second, NULL));

	side.pile[0] = throw_down (&side, shape);
	side.n_pile = 1;
	saved = side_save (&side);
	g_assert_true (lrg_dyn_load_contact_state (side.world, side.pile, side.n_pile, saved->data, saved->len, NULL, NULL, NULL,
	                                           &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_dyn_world_get_coming_speed (side.world, side.pile[0], side.ledge), ==, 0.0f);
	lrg_dyn_world_unwatch_coming (side.world, hear_nothing, NULL);
	side_clear (&side);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/dynamics/contact-state/same-bodies-other-slots", test_same_bodies_other_slots);
	g_test_add_func ("/dynamics/contact-state/without-it-they-part", test_without_it_they_part);
	g_test_add_func ("/dynamics/contact-state/same-slots-without-it-part", test_same_slots_without_it_part);
	g_test_add_func ("/dynamics/contact-state/saving-changes-nothing", test_saving_changes_nothing);
	g_test_add_func ("/dynamics/contact-state/partners", test_partners);
	g_test_add_func ("/dynamics/contact-state/partner-out-of-step", test_partner_out_of_step);
	g_test_add_func ("/dynamics/contact-state/bad-bytes", test_bad_bytes);
	g_test_add_func ("/dynamics/contact-state/copy-of-a-copy", test_copy_of_a_copy);
	g_test_add_func ("/dynamics/contact-state/sleepers-wake-together", test_sleepers_wake_together);
	g_test_add_func ("/dynamics/contact-state/pair-left-alone", test_pair_left_alone);
	g_test_add_func ("/dynamics/contact-state/pair-saved", test_pair_saved);
	g_test_add_func ("/dynamics/contact-state/pair-only-there", test_pair_only_there);
	g_test_add_func ("/dynamics/contact-state/coming-is-forgotten", test_coming_is_forgotten);

	return g_test_run ();
}
