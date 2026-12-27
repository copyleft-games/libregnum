/* test-life-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The creatures of a server on the machine of a player, and creatures in a rollback
 * session.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "net-rollback.h"

#define STEP  (1.0 / 60.0)
#define FIRST (G_GUINT64_CONSTANT (1) << 40)
#define JUMP_MOST 1.5

static const gchar deer_text[] =
	"type: creature\n"
	"name: deer\n"
	"food: [grass]\n"
	"fears: { wolf: 1 }\n";
static const gchar wolf_text[] =
	"type: creature\n"
	"name: wolf\n"
	"mass: 40\n"
	"run: 16\n"
	"bite: 240\n"
	"food: [deer]\n";

typedef struct
{
	LrgLife           *here;
	LrgLife           *there;
	LrgMmoReplicator  *pages;
	LrgLifeReplicator *host;
	LrgLifeReplica    *guest;
	gdouble            eye[3];
	gdouble            radius;
	gdouble            loss;       /* of pages and of what says that they came */
	GRand             *random;
	guint              steps;
	guint              deaths;
	guint              actions;
	guint              n_pages;
	gsize              bytes;
} Pair;

static void
on_died (LrgLife *life, guint id, guint who, const gchar *cause, gpointer data)
{
	((Pair *) data)->deaths++;
}

static void
on_action (LrgLife *life, guint id, LrgLifeAction action, gpointer data)
{
	((Pair *) data)->actions++;
}

static LrgLife *
make_life (guint seed)
{
	static const gchar *const texts[] = { deer_text, wolf_text };
	LrgLife                  *life = lrg_life_new (NULL);
	guint                     i;

	lrg_life_set_seed (life, seed);
	for (i = 0; i < G_N_ELEMENTS (texts); i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgSpecies) species = lrg_species_new_from_data (texts[i], &error);

		g_assert_no_error (error);
		g_assert_true (lrg_life_add_species (life, species, &error));
		g_assert_no_error (error);
	}
	return life;
}

static void
pair_init (Pair *self)
{
	memset (self, 0, sizeof *self);
	self->here = make_life (1);
	self->there = make_life (2);
	self->pages = lrg_mmo_replicator_new (4096, 8, 100.0);
	self->host = lrg_life_replicator_new (self->here, self->pages, "valley", FIRST);
	self->guest = lrg_life_replica_new (self->there, FIRST);
	self->radius = 400.0;
	self->random = g_rand_new_with_seed (3);
	g_signal_connect (self->there, "died", G_CALLBACK (on_died), self);
	g_signal_connect (self->there, "action-changed", G_CALLBACK (on_action), self);
}

static void
pair_clear (Pair *self)
{
	g_clear_object (&self->host);
	g_clear_object (&self->guest);
	g_clear_object (&self->pages);
	g_clear_object (&self->here);
	g_clear_object (&self->there);
	g_rand_free (self->random);
}

static guint
add (LrgLife     *life,
     const gchar *species,
     const gchar *name,
     gdouble      x,
     gdouble      z)
{
	const gdouble     at[3] = { x, 0.0, z };
	g_autoptr(GError) error = NULL;
	const guint       id = lrg_life_add (life, species, name, at, &error);

	g_assert_no_error (error);
	return id;
}

static void
send (Pair *self)
{
	g_autoptr(GError) error = NULL;
	gboolean          more = TRUE;
	guint             i;

	lrg_life_replicator_update (self->host, 0.1, &error);
	g_assert_no_error (error);
	for (i = 0; i < 8 && more; i++)
	{
		g_autoptr(GVariant) page = lrg_mmo_replicator_build_page (self->pages, 7, "valley", self->eye[0], self->eye[1], self->eye[2],
		                                                          self->radius, 4096, &more, &error);
		guint64             sequence = 0;
		g_autoptr(GVariant) updates = NULL;
		g_autoptr(GVariant) removed = NULL;

		g_assert_no_error (error);
		g_variant_ref_sink (page);
		g_variant_get (page, "(t@a(ttddday)@at)", &sequence, &updates, &removed);
		if (g_variant_n_children (updates) + g_variant_n_children (removed) > 0)
		{
			self->n_pages++;
			self->bytes += g_variant_get_size (page);
		}
		if (g_rand_double (self->random) < self->loss)
			return;
		lrg_life_replica_apply (self->guest, page, &error);
		g_assert_no_error (error);
		/* what says that it came gets lost: it comes once more */
		if (g_rand_double (self->random) < self->loss)
			return;
		lrg_mmo_replicator_acknowledge (self->pages, 7, sequence, &error);
		g_assert_no_error (error);
	}
}

static void
pair_step (Pair *self)
{
	lrg_life_step (self->here, STEP);
	if (self->steps++ % 6 == 0)
		send (self);
	lrg_life_step (self->there, STEP);
}

/* The number on the guest */
static guint
other (Pair  *self,
       guint  id)
{
	return lrg_life_replica_find (self->guest, FIRST + id);
}

static LrgLifeReading
reading_of (LrgLife *life,
            guint    id)
{
	LrgLifeReading reading;

	g_assert_true (lrg_life_read (life, id, &reading));
	return reading;
}

static gdouble
find_apart (Pair  *self,
            guint  id)
{
	const LrgLifeReading a = reading_of (self->here, id);
	const LrgLifeReading b = reading_of (self->there, other (self, id));

	return hypot (a.position[0] - b.position[0], a.position[2] - b.position[2]);
}

/* ==========================================================================
 * Cases
 * ========================================================================== */

/* Who stands there, goes, and dies there does it here */
static void
test_follow (void)
{
	const gdouble  goal[3] = { 40.0, 0.0, 10.0 };
	Pair           pair;
	LrgLifeReading a;
	LrgLifeReading b;
	gdouble        most = 0.0;
	guint          doe;
	guint          i;

	pair_init (&pair);
	doe = add (pair.here, "deer", "Doe", 0.0, 0.0);
	pair_step (&pair);
	g_assert_cmpuint (other (&pair, doe), !=, 0);
	g_assert_cmpuint (lrg_life_replica_get_entity (pair.guest, other (&pair, doe)), ==, FIRST + doe);
	g_assert_cmpuint (lrg_life_replica_get_entity (pair.guest, 4711), ==, 0);
	g_assert_cmpuint (lrg_life_replica_find (pair.guest, doe), ==, 0);
	g_assert_true (lrg_life_send (pair.here, doe, goal, 4.0));
	for (i = 0; i < 1200; i++)
	{
		pair_step (&pair);
		most = MAX (most, find_apart (&pair, doe));
	}
	a = reading_of (pair.here, doe);
	b = reading_of (pair.there, other (&pair, doe));
	g_assert_cmpfloat (a.position[0], >, 30.0);
	g_assert_cmpfloat (most, <, 0.6);
	g_assert_cmpfloat (find_apart (&pair, doe), <, 0.15);
	g_assert_cmpstr (b.species, ==, "deer");
	g_assert_cmpstr (b.name, ==, "Doe");
	g_assert_cmpfloat (a.heading[0] * b.heading[0] + a.heading[2] * b.heading[2], >, 0.99);

	/* half dead it limps; a scratch is not told */
	g_assert_true (lrg_life_hurt (pair.here, doe, 0.1, NULL, 0, NULL));
	for (i = 0; i < 12; i++)
		pair_step (&pair);
	g_assert_cmpfloat (reading_of (pair.there, other (&pair, doe)).health, ==, 1.0);
	g_assert_true (lrg_life_hurt (pair.here, doe, 0.5, NULL, 0, NULL));
	for (i = 0; i < 12; i++)
		pair_step (&pair);
	g_assert_cmpfloat (fabs (reading_of (pair.there, other (&pair, doe)).health - 0.4), <, 0.06);
	g_assert_false (lrg_life_hurt (pair.here, doe, 1.0, NULL, 0, NULL));
	g_assert_cmpuint (pair.deaths, ==, 0);
	for (i = 0; i < 12; i++)
		pair_step (&pair);
	g_assert_cmpuint (pair.deaths, ==, 1);
	g_assert_false (reading_of (pair.there, other (&pair, doe)).alive);
	g_assert_true (lrg_life_remove (pair.here, doe));
	for (i = 0; i < 12; i++)
		pair_step (&pair);
	g_assert_cmpuint (other (&pair, doe), ==, 0);
	g_assert_cmpuint (lrg_life_count (pair.there, NULL), ==, 0);
	pair_clear (&pair);
}

/* Two servers that differ in all that a player must not know send the same bytes */
static void
test_hidden (void)
{
	GVariant           *pages[2] = { NULL, NULL };
	guint               i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgLife)           life = make_life (9);
		g_autoptr(LrgMmoReplicator)  built = lrg_mmo_replicator_new (100, 2, 100.0);
		g_autoptr(LrgLifeReplicator) host = lrg_life_replicator_new (life, built, "z", 0);
		const guint                  doe = add (life, "deer", "Doe", 0.0, 0.0);
		const guint                  wolf = add (life, "wolf", NULL, 30.0, 0.0);
		const gdouble                goal[3] = { 3.0, 0.0, 77.0 };
		g_autoptr(GError)            error = NULL;
		gboolean                     more = FALSE;

		if (i == 1)
		{
			g_assert_true (lrg_life_set_need (life, doe, LRG_LIFE_NEED_FOOD, 90.0));
			g_assert_true (lrg_life_set_need (life, wolf, LRG_LIFE_NEED_WATER, 30.0));
			g_assert_true (lrg_life_remember (life, wolf, "robbery", doe, goal, 0.9));
			g_assert_true (lrg_life_change_opinion (life, doe, wolf, -0.8));
			g_assert_true (lrg_life_send (life, wolf, goal, 3.0));
			g_assert_true (lrg_life_hurt (life, wolf, 0.05, "wolf", doe, NULL));
		}
		lrg_life_replicator_update (host, 0.1, &error);
		g_assert_no_error (error);
		pages[i] = g_variant_ref_sink (lrg_mmo_replicator_build_page (built, 1, "z", 0.0, 0.0, 0.0, 100.0, 4096, &more, &error));
		g_assert_no_error (error);
	}
	g_assert_true (g_variant_equal (pages[0], pages[1]));
	g_variant_unref (pages[0]);
	g_variant_unref (pages[1]);
}

/* A wolf that hunts and one that strolls look the same */
static void
test_intentions (void)
{
	Pair  pair;
	guint wolf;
	guint doe;
	guint hunts = 0;
	guint flees = 0;
	guint i;

	pair_init (&pair);
	wolf = add (pair.here, "wolf", NULL, 0.0, 0.0);
	doe = add (pair.here, "deer", NULL, 40.0, 0.0);
	(void) lrg_life_set_need (pair.here, wolf, LRG_LIFE_NEED_FOOD, 200.0);
	for (i = 0; i < 3000 && reading_of (pair.here, doe).alive; i++)
	{
		LrgLifeReading b;

		pair_step (&pair);
		hunts += reading_of (pair.here, wolf).action == LRG_LIFE_ACTION_HUNT ? 1u : 0u;
		flees += reading_of (pair.here, doe).action == LRG_LIFE_ACTION_FLEE ? 1u : 0u;
		b = reading_of (pair.there, other (&pair, wolf));
		g_assert_cmpint (b.action, !=, LRG_LIFE_ACTION_HUNT);
		g_assert_cmpuint (b.target, ==, 0);
		b = reading_of (pair.there, other (&pair, doe));
		g_assert_cmpint (b.action, !=, LRG_LIFE_ACTION_FLEE);
	}
	g_assert_cmpuint (hunts, >, 0);
	g_assert_cmpuint (flees, >, 0);
	pair_clear (&pair);
}

/* Out of sight it is away, hidden it was never there, and a late guest sees all at once */
static void
test_sight (void)
{
	Pair  pair;
	guint near;
	guint far;
	guint spy;
	guint own;

	pair_init (&pair);
	pair.radius = 50.0;
	/* the same creature is in the level of both */
	near = add (pair.here, "deer", "Doe", 0.0, 0.0);
	far = add (pair.here, "deer", "Buck", 300.0, 0.0);
	spy = add (pair.here, "wolf", "Spy", 5.0, 0.0);
	g_clear_object (&pair.guest);
	own = add (pair.there, "deer", "Doe", 1.0, 1.0);
	(void) add (pair.there, "deer", "Stray", 2.0, 2.0);
	pair.guest = lrg_life_replica_new (pair.there, FIRST);
	g_assert_true (lrg_life_is_away (pair.there, own));
	lrg_life_replicator_set_hidden (pair.host, spy, TRUE);
	send (&pair);
	g_assert_cmpuint (other (&pair, near), ==, own);
	g_assert_false (lrg_life_is_away (pair.there, own));
	g_assert_cmpuint (other (&pair, far), ==, 0);
	g_assert_cmpuint (other (&pair, spy), ==, 0);
	g_assert_cmpuint (lrg_life_count (pair.there, NULL), ==, 1);

	/* it comes out, and somebody goes over there */
	lrg_life_replicator_set_hidden (pair.host, spy, FALSE);
	send (&pair);
	g_assert_cmpuint (other (&pair, spy), !=, 0);
	pair.eye[0] = 300.0;
	send (&pair);
	g_assert_cmpuint (other (&pair, near), ==, 0);
	g_assert_true (lrg_life_is_away (pair.there, own));
	g_assert_cmpuint (other (&pair, far), !=, 0);
	pair.eye[0] = 0.0;
	send (&pair);
	g_assert_cmpuint (other (&pair, near), ==, own);
	lrg_life_replicator_set_hidden (pair.host, spy, TRUE);
	send (&pair);
	g_assert_cmpuint (other (&pair, spy), ==, 0);

	/* without the server they are its own again */
	g_clear_object (&pair.guest);
	g_assert_cmpuint (lrg_life_count (pair.there, NULL), ==, 2);
	g_assert_true (lrg_life_set_need (pair.there, own, LRG_LIFE_NEED_FOOD, 3.0));
	lrg_life_step (pair.there, STEP);
	pair_clear (&pair);
}

/* Nobody decides on the guest but the server; its own player stays its own */
static void
test_guest_waits (void)
{
	const gdouble  goal[3] = { 9.0, 0.0, 9.0 };
	const gdouble  place[3] = { 4.0, 0.0, 4.0 };
	const gdouble  speed[3] = { 1.0, 0.0, 0.0 };
	Pair           pair;
	guint          doe;
	guint          mine;
	guint          id;
	LrgLifeReading b;
	gdouble        unfed;
	guint          i;

	pair_init (&pair);
	doe = add (pair.here, "deer", "Doe", 0.0, 0.0);
	mine = add (pair.there, "deer", "Player", 0.0, 5.0);
	send (&pair);
	id = other (&pair, doe);
	g_assert_false (lrg_life_send (pair.there, id, goal, 2.0));
	g_assert_false (lrg_life_set_need (pair.there, id, LRG_LIFE_NEED_FOOD, 90.0));
	g_assert_true (lrg_life_hurt (pair.there, id, 1.0, NULL, 0, NULL));
	g_assert_true (reading_of (pair.there, id).alive);
	g_assert_true (lrg_life_put (pair.there, mine, place, speed, NULL));
	unfed = reading_of (pair.there, mine).unfed;
	for (i = 0; i < 600; i++)
		lrg_life_step (pair.there, STEP);
	b = reading_of (pair.there, id);
	g_assert_cmpfloat (hypot (b.position[0], b.position[2]), <, 1.0);
	b = reading_of (pair.there, mine);
	g_assert_cmpfloat (b.position[0], ==, 4.0);
	/* and nobody gets hungry by himself */
	g_assert_cmpfloat (b.unfed, ==, unfed);
	pair_clear (&pair);
}

/* The server falls silent: nobody runs on for ever */
static void
test_silence (void)
{
	const gdouble goal[3] = { 4000.0, 0.0, 0.0 };
	Pair          pair;
	guint         doe;
	guint         i;
	gdouble       at;

	pair_init (&pair);
	doe = add (pair.here, "deer", "Doe", 0.0, 0.0);
	(void) lrg_life_send (pair.here, doe, goal, 5.0);
	for (i = 0; i < 120; i++)
		pair_step (&pair);
	at = reading_of (pair.there, other (&pair, doe)).position[0];
	for (i = 0; i < 1200; i++)
		lrg_life_step (pair.there, STEP);
	g_assert_cmpfloat (reading_of (pair.there, other (&pair, doe)).position[0] - at, <, 12.0);
	g_assert_cmpfloat (reading_of (pair.there, other (&pair, doe)).position[0] - at, >, 5.0);
	pair_clear (&pair);
}

/* A herd and two wolves for two minutes; a third of the pages and of the answers is lost */
static void
test_loss (void)
{
	guint seed;

	for (seed = 0; seed < 10; seed++)
	{
		Pair              pair;
		g_autoptr(GArray) ids = NULL;
		guint             alive[2] = { 0, 0 };
		guint             i;

		pair_init (&pair);
		g_rand_set_seed (pair.random, seed);
		lrg_life_set_seed (pair.here, seed);
		pair.loss = 0.33;
		for (i = 0; i < 20; i++)
			(void) add (pair.here, "deer", NULL, (gdouble) (i % 5) * 4.0, (gdouble) (i / 5) * 4.0);
		for (i = 0; i < 2; i++)
			(void) lrg_life_set_need (pair.here, add (pair.here, "wolf", NULL, 60.0, (gdouble) i * 5.0), LRG_LIFE_NEED_FOOD, 200.0);
		for (i = 0; i < 7200; i++)
			pair_step (&pair);
		/* some seconds without loss, and it is all there */
		pair.loss = 0.0;
		pair.radius = 400.0;
		for (i = 0; i < 3; i++)
			send (&pair);
		ids = lrg_life_list (pair.here);
		for (i = 0; i < ids->len; i++)
		{
			const guint    id = g_array_index (ids, guint, i);
			LrgLifeReading a = reading_of (pair.here, id);

			if (hypot (a.position[0], a.position[2]) > 390.0)
				continue;
			g_assert_cmpuint (other (&pair, id), !=, 0);
			alive[0] += a.alive ? 1u : 0u;
			alive[1] += reading_of (pair.there, other (&pair, id)).alive ? 1u : 0u;
			g_assert_cmpfloat (find_apart (&pair, id), <, JUMP_MOST);
		}
		g_assert_cmpuint (alive[0], ==, alive[1]);
		pair_clear (&pair);
	}
}

/* Who stands costs nothing, and who goes straight little */
static void
test_cost (void)
{
	const gdouble goal[3] = { 4000.0, 0.0, 0.0 };
	Pair          pair;
	guint         doe;
	guint         i;

	pair_init (&pair);
	doe = add (pair.here, "deer", "Doe", 0.0, 0.0);
	(void) lrg_life_send (pair.here, doe, goal, 5.0);
	for (i = 0; i < 300; i++)
		pair_step (&pair);
	pair.n_pages = 0;
	pair.bytes = 0;
	for (i = 0; i < 1200; i++)
		pair_step (&pair);
	/* of 200 that could have been */
	g_assert_cmpuint (pair.n_pages, <=, 25);
	g_assert_cmpuint (pair.bytes, <, 25 * 160);
	(void) lrg_life_hurt (pair.here, doe, 1.0, NULL, 0, NULL);
	for (i = 0; i < 60; i++)
		pair_step (&pair);
	pair.n_pages = 0;
	for (i = 0; i < 600; i++)
		pair_step (&pair);
	g_assert_cmpuint (pair.n_pages, ==, 0);
	pair_clear (&pair);
}

static GVariant *
make_page (guint64       sequence,
           guint64       entity_id,
           gdouble       x,
           const guint8 *state,
           gsize         size)
{
	GVariantBuilder updates;

	g_variant_builder_init (&updates, G_VARIANT_TYPE ("a(ttddday)"));
	g_variant_builder_add (&updates, "(ttddd@ay)", entity_id, G_GUINT64_CONSTANT (1), x, 0.0, 0.0,
	                       g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, state, size, 1));
	return g_variant_ref_sink (g_variant_new ("(t@a(ttddday)@at)", sequence, g_variant_builder_end (&updates),
	                                          g_variant_new_array (G_VARIANT_TYPE_UINT64, NULL, 0)));
}

static void
refuse (Pair     *self,
        GVariant *page,
        gint      code)
{
	g_autoptr(GVariant) held = page;
	g_autoptr(GError)   error = NULL;

	g_assert_false (lrg_life_replica_apply (self->guest, held, &error));
	g_assert_error (error, G_IO_ERROR, code);
	g_assert_cmpuint (lrg_life_count (self->there, NULL), ==, 0);
}

static void
test_bad (void)
{
	Pair                 pair;
	g_autoptr(GVariant)  page = NULL;
	g_autoptr(GVariant)  state = NULL;
	g_autoptr(GVariant)  foreign = NULL;
	g_autoptr(GError)    error = NULL;
	g_autofree guint8   *copy = NULL;
	const guint8        *data;
	gboolean             more;
	gsize                size;
	gsize                i;
	guint                n = 100;

	pair_init (&pair);
	(void) add (pair.here, "deer", "Doe", 0.0, 0.0);
	lrg_life_replicator_update (pair.host, 0.1, &error);
	g_assert_no_error (error);
	page = g_variant_ref_sink (lrg_mmo_replicator_build_page (pair.pages, 1, "valley", 0.0, 0.0, 0.0, 100.0, 4096, &more, &error));
	g_variant_get_child (page, 1, "@a(ttddday)", &state);
	{
		g_autoptr(GVariant) one = g_variant_get_child_value (state, 0);
		g_autoptr(GVariant) bytes = g_variant_get_child_value (one, 5);

		data = g_variant_get_fixed_array (bytes, &size, 1);
		copy = g_memdup2 (data, size);
	}
	for (i = 0; i < size; i++)
		refuse (&pair, make_page (n, FIRST + 1, 0.0, copy, i), G_IO_ERROR_INVALID_DATA);
	refuse (&pair, make_page (n, FIRST + 1, NAN, copy, size), G_IO_ERROR_INVALID_DATA);
	refuse (&pair, make_page (n, FIRST + 1, 1e9, copy, size), G_IO_ERROR_INVALID_DATA);
	refuse (&pair, g_variant_ref_sink (g_variant_new_string ("no page")), G_IO_ERROR_INVALID_DATA);
	copy[4]++;
	refuse (&pair, make_page (n, FIRST + 1, 0.0, copy, size), G_IO_ERROR_NOT_SUPPORTED);
	copy[4]--;
	/* something else of the game is not looked at */
	foreign = make_page (n++, 5, 0.0, (const guint8 *) "abc", 3);
	g_assert_true (lrg_life_replica_apply (pair.guest, foreign, &error));
	g_assert_cmpuint (lrg_life_count (pair.there, NULL), ==, 0);
	for (i = 0; i < 20000; i++)
	{
		g_autofree guint8   *other_bytes = g_memdup2 (copy, size);
		g_autoptr(GVariant)  made = NULL;
		guint                turns = (guint) g_rand_int_range (pair.random, 1, 4);

		while (turns-- > 0)
		{
			/* not in the name of the species: each unknown one is warned of */
			gint at = g_rand_int_range (pair.random, 0, (gint) size);

			if (at < 5 || at >= 17)
				other_bytes[at] ^= (guint8) (1u << g_rand_int_range (pair.random, 0, 8));
		}
		made = make_page (n++, FIRST + 1 + i % 3, 0.0, other_bytes, size);
		(void) lrg_life_replica_apply (pair.guest, made, NULL);
		if (i % 20 == 0)
			lrg_life_step (pair.there, STEP);
	}
	pair_clear (&pair);
}

/* A species nobody knows here is left out, with one warning, and its name is no path */
static void
test_unknown (void)
{
	Pair                  pair;
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgSpecies) griffin = lrg_species_new_from_data ("type: creature\nname: griffin\n", &error);
	guint                 doe;
	guint                 other_one;

	g_assert_no_error (error);
	pair_init (&pair);
	g_assert_true (lrg_life_add_species (pair.here, griffin, NULL));
	other_one = add (pair.here, "griffin", NULL, 0.0, 0.0);
	doe = add (pair.here, "deer", NULL, 5.0, 0.0);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*griffin*");
	send (&pair);
	g_test_assert_expected_messages ();
	(void) lrg_life_hurt (pair.here, other_one, 0.6, NULL, 0, NULL);
	send (&pair);
	g_assert_cmpuint (other (&pair, other_one), ==, 0);
	g_assert_cmpuint (other (&pair, doe), !=, 0);
	pair_clear (&pair);
}

/* ==========================================================================
 * In a level
 * ========================================================================== */

static const gchar level_text[] =
	"type: level\n"
	"name: life-net\n"
	"nodes:\n"
	"  - name: Life\n"
	"    components:\n"
	"      - {type: life3d, props: {hour: 12, seed: 7, wind: '0 0', species: '%s'}}\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 100, half-extent-y: 0.5, half-extent-z: 100}}\n"
	"  - name: Doe\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: deer}}\n"
	"  - name: Buck\n"
	"    transform: {location: [80, 0, 0]}\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: deer}}\n"
	"  - name: Me\n"
	"    transform: {location: [0, 0, 8]}\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: deer, guided: true}}\n";

static LrgWorld3D *
load_level (const gchar *species)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *text = g_strdup_printf (level_text, species);
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	lrg_level_instantiate_3d (level, world, NULL, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	return world;
}

static void
get_at (LrgWorld3D  *world,
        const gchar *name,
        gfloat      *out)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	lrg_entity3d_get_world_position (entity, out);
}

static void
test_level (void)
{
	g_autofree gchar            *dir = g_dir_make_tmp ("lrg-life-net-XXXXXX", NULL);
	g_autofree gchar            *deer = g_build_filename (dir, "deer.creature.yaml", NULL);
	g_autoptr(LrgWorld3D)        server = NULL;
	g_autoptr(LrgWorld3D)        client = NULL;
	g_autoptr(LrgMmoReplicator)  pages = lrg_mmo_replicator_new (100, 2, 100.0);
	g_autoptr(LrgLifeReplicator) host = NULL;
	g_autoptr(LrgLifeReplica)    guest = NULL;
	g_autoptr(GError)            error = NULL;
	LrgLifeComponent            *lives[2];
	const gdouble                goal[3] = { 12.0, 0.0, 0.0 };
	LrgEntity3D                 *fawn;
	gfloat                       a[3];
	gfloat                       b[3];
	guint                        id;
	guint                        i;

	g_assert_true (g_file_set_contents (deer, deer_text, -1, NULL));
	server = load_level (deer);
	client = load_level (deer);
	lrg_world3d_fixed_update (server, (gfloat) STEP);
	lrg_world3d_fixed_update (client, (gfloat) STEP);
	lives[0] = lrg_life_component_find (server);
	lives[1] = lrg_life_component_find (client);
	host = lrg_life_replicator_new (lrg_life_component_get_life (lives[0]), pages, "z", FIRST);
	guest = lrg_life_replica_new (lrg_life_component_get_life (lives[1]), FIRST);
	lrg_life_replicator_set_hidden (host, lrg_life_find (lrg_life_component_get_life (lives[0]), "Me"), TRUE);
	/* one more, that is only on the server */
	id = lrg_life_add (lrg_life_component_get_life (lives[0]), "deer", "Fawn", goal, &error);
	g_assert_no_error (error);
	(void) lrg_life_send (lrg_life_component_get_life (lives[0]), lrg_life_find (lrg_life_component_get_life (lives[0]), "Doe"), goal, 3.0);
	for (i = 0; i < 600; i++)
	{
		lrg_world3d_fixed_update (server, (gfloat) STEP);
		if (i % 6 == 0)
		{
			g_autoptr(GVariant) page = NULL;
			guint64             sequence = 0;
			gboolean            more;

			lrg_life_replicator_update (host, 0.1, &error);
			g_assert_no_error (error);
			page = g_variant_ref_sink (lrg_mmo_replicator_build_page (pages, 1, "z", 0.0, 0.0, 0.0, 50.0, 4096, &more, &error));
			g_assert_no_error (error);
			g_assert_true (lrg_life_replica_apply (guest, page, &error));
			g_variant_get_child (page, 0, "t", &sequence);
			g_assert_true (lrg_mmo_replicator_acknowledge (pages, 1, sequence, &error));
		}
		lrg_world3d_fixed_update (client, (gfloat) STEP);
	}
	get_at (server, "Doe", a);
	get_at (client, "Doe", b);
	g_assert_cmpfloat (a[0], >, 6.0f);
	g_assert_cmpfloat (hypotf (a[0] - b[0], a[2] - b[2]), <, 0.3f);
	g_assert_cmpfloat (fabsf (b[1]), <, 0.05f);
	/* one is too far away to be seen: it is not there */
	g_assert_false (lrg_entity3d_is_active_in_hierarchy (lrg_world3d_find_by_name (client, "Buck")));
	g_assert_true (lrg_entity3d_is_active_in_hierarchy (lrg_world3d_find_by_name (client, "Doe")));
	g_assert_true (lrg_entity3d_is_active_in_hierarchy (lrg_world3d_find_by_name (client, "Me")));
	get_at (client, "Me", b);
	g_assert_cmpfloat (b[2], ==, 8.0f);
	/* one that the server made has a body here, and it goes with it */
	fawn = lrg_life_component_find_creature (lives[1], lrg_life_replica_find (guest, FIRST + id));
	g_assert_nonnull (fawn);
	g_assert_cmpstr (lrg_entity3d_get_name (fawn), ==, "Fawn");
	(void) lrg_life_remove (lrg_life_component_get_life (lives[0]), id);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(GVariant) page = NULL;
		gboolean            more;

		lrg_life_replicator_update (host, 0.1, &error);
		page = g_variant_ref_sink (lrg_mmo_replicator_build_page (pages, 1, "z", 0.0, 0.0, 0.0, 50.0, 4096, &more, &error));
		g_assert_true (lrg_life_replica_apply (guest, page, &error));
		lrg_world3d_fixed_update (client, (gfloat) STEP);
	}
	g_assert_null (lrg_world3d_find_by_name (client, "Fawn"));
	/* and without a server the level is one of its own */
	g_clear_object (&guest);
	for (i = 0; i < 60; i++)
		lrg_world3d_fixed_update (client, (gfloat) STEP);
	g_assert_true (lrg_entity3d_is_active_in_hierarchy (lrg_world3d_find_by_name (client, "Buck")));
	g_assert_cmpuint (lrg_life_count (lrg_life_component_get_life (lives[1]), NULL), ==, 3);
	(void) g_remove (deer);
	(void) g_rmdir (dir);
}

/* ==========================================================================
 * Rollback
 * ========================================================================== */

static gpointer
rollback_make (LrgSimulation *simulation,
               guint64        seed)
{
	LrgLife *life = make_life ((guint) seed);
	guint    i;

	for (i = 0; i < 6; i++)
		(void) add (life, i < 5 ? "deer" : "wolf", NULL, (gdouble) i * 6.0, (gdouble) (i % 2) * 5.0);
	lrg_simulation_add_object (simulation, G_OBJECT (life));
	return life;
}

static void
rollback_tick (gpointer       game,
               LrgSimulation *simulation,
               gdouble        step)
{
	LrgLife          *life = game;
	g_autoptr(GArray) ids = lrg_life_list (life);
	guint             p;

	for (p = 0; p < ROLLBACK_PLAYERS; p++)
	{
		const guint   id = ids->len > p ? g_array_index (ids, guint, p) : 0;
		const gdouble goal[3] = { 10.0 * p, 0.0, 30.0 };

		if (lrg_simulation_is_pressed (simulation, p, "a"))
			(void) lrg_life_send (life, id, goal, 4.0);
		if (lrg_simulation_is_pressed (simulation, p, "b"))
			(void) lrg_life_send (life, id, NULL, 0.0);
		if (lrg_simulation_is_pressed (simulation, p, "c"))
			(void) lrg_life_hurt (life, id, 0.3, "wolf", 0, NULL);
		if (lrg_simulation_is_pressed (simulation, p, "d"))
			(void) add (life, "deer", NULL, -5.0 * p, -5.0);
		if (lrg_simulation_is_pressed (simulation, p, "e"))
			(void) lrg_life_remove (life, id);
		if (lrg_simulation_is_pressed (simulation, p, "f"))
			lrg_life_make_noise (life, "shot", 0, goal, 90.0);
	}
	lrg_life_step (life, step);
}

static void
test_rollback (void)
{
	static const RollbackGame game = { rollback_make, rollback_tick, g_object_unref, 6 };
	const guint               seeds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 6 : 60;
	guint                     seed;

	for (seed = 0; seed < seeds; seed++)
		rollback_check (&game, seed, 400);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/life-net/follow", test_follow);
	g_test_add_func ("/life-net/hidden", test_hidden);
	g_test_add_func ("/life-net/intentions", test_intentions);
	g_test_add_func ("/life-net/sight", test_sight);
	g_test_add_func ("/life-net/guest-waits", test_guest_waits);
	g_test_add_func ("/life-net/silence", test_silence);
	g_test_add_func ("/life-net/loss", test_loss);
	g_test_add_func ("/life-net/cost", test_cost);
	g_test_add_func ("/life-net/bad", test_bad);
	g_test_add_func ("/life-net/unknown", test_unknown);
	g_test_add_func ("/life-net/level", test_level);
	g_test_add_func ("/life-net/rollback", test_rollback);

	return g_test_run ();
}
