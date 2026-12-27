/* test-memory.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What creatures remember of places, dangers and each other: how much, for how long, and
 * how news gets round.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* @day_length: seconds that a day takes */
static LrgLife *
make_life (gdouble day_length)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   outdoors = NULL;

	g_assert_true (lrg_world_clock_set_date (clock, 2026, 6, 15, 10.0));
	lrg_world_clock_set_day_length (clock, day_length);
	outdoors = lrg_outdoors_new (clock);
	return lrg_life_new (outdoors);
}

/* One that needs nothing for a long time, and neither joins nor sleeps. */
static LrgSpecies *
make_species (const gchar *name)
{
	LrgSpecies               *species = lrg_species_new (name);
	static const struct
	{
		const gchar *key;
		gdouble      value;
	} quiet[] = { { "company", 0.0 }, { "sleep", 0.0 }, { "coat", 25.0 }, { "hungry-after", 5000.0 }, { "starves-after", 9000.0 }, { "thirsty-after", 5000.0 }, { "dies-of-thirst-after", 9000.0 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (quiet); i++)
		g_assert_true (lrg_species_set_number (species, quiet[i].key, quiet[i].value, NULL));
	return species;
}

static guint
add (LrgLife     *life,
     const gchar *species,
     gdouble      x,
     gdouble      z)
{
	const gdouble at[3] = { x, 0.0, z };
	const guint   id = lrg_life_add (life, species, NULL, at, NULL);

	g_assert_cmpuint (id, !=, 0);
	return id;
}

static void
go_on (LrgLife *life,
       gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 20.0 + 0.5); i++)
		lrg_life_step (life, 0.05);
}

/* What it remembers of @kind; the strength is 0 when there is nothing. */
static LrgLifeMemory
recall (LrgLife     *life,
        guint        id,
        const gchar *kind)
{
	LrgLifeMemory all[16];
	LrgLifeMemory none;
	const guint   n = lrg_life_get_memories (life, id, all, G_N_ELEMENTS (all));
	guint         i;

	g_assert_cmpuint (n, <=, 16);
	for (i = 0; i < n; i++)
	{
		if (i > 0)
			g_assert_cmpfloat (all[i].strength, <=, all[i - 1].strength);
		if (strcmp (all[i].kind, kind) == 0)
			return all[i];
	}
	memset (&none, 0, sizeof none);
	return none;
}

/* Sixteen and no more: the weakest goes for a stronger one. */
static void
test_bounds (void)
{
	g_autoptr(LrgLife)    life = make_life (86400.0);
	g_autoptr(LrgSpecies) person = make_species ("person");
	g_autoptr(LrgSpecies) fly = make_species ("fly");
	const gdouble         at[3] = { 0.0, 0.0, 0.0 };
	const gdouble         nowhere[3] = { NAN, 0.0, 0.0 };
	LrgLifeTie            ties[8];
	guint                 tom;
	guint                 other;
	guint                 i;

	g_assert_true (lrg_life_add_species (life, person, NULL));
	g_assert_true (lrg_species_set_number (fly, "remembers", 0.0, NULL));
	g_assert_true (lrg_life_add_species (life, fly, NULL));
	tom = add (life, "person", 0.0, 0.0);
	other = add (life, "fly", 5.0, 0.0);
	for (i = 0; i < 16; i++)
	{
		g_autofree gchar *kind = g_strdup_printf ("event-%u", i);

		g_assert_true (lrg_life_remember (life, tom, kind, 0, at, 0.2 + 0.04 * i));
	}
	g_assert_cmpuint (lrg_life_get_memories (life, tom, NULL, 0), ==, 16);
	/* weaker than all of them */
	g_assert_true (lrg_life_remember (life, tom, "trifle", 0, at, 0.1));
	g_assert_cmpfloat (recall (life, tom, "trifle").strength, ==, 0.0);
	g_assert_cmpfloat (recall (life, tom, "event-0").strength, ==, 0.2);
	g_assert_true (lrg_life_remember (life, tom, "fire", 0, at, 1.0));
	g_assert_cmpfloat (recall (life, tom, "fire").strength, ==, 1.0);
	g_assert_cmpfloat (recall (life, tom, "event-0").strength, ==, 0.0);
	g_assert_cmpuint (lrg_life_get_memories (life, tom, NULL, 0), ==, 16);
	/* near by it is the same thing, further away another */
	{
		const gdouble near[3] = { 20.0, 0.0, 0.0 };
		const gdouble far[3] = { 100.0, 0.0, 0.0 };

		g_assert_true (lrg_life_forget (life, tom));
		g_assert_true (lrg_life_remember (life, tom, "fire", 0, at, 0.5));
		g_assert_true (lrg_life_remember (life, tom, "fire", 0, near, 0.6));
		g_assert_cmpuint (lrg_life_get_memories (life, tom, NULL, 0), ==, 1);
		g_assert_cmpfloat (recall (life, tom, "fire").position[0], ==, 20.0);
		g_assert_true (lrg_life_remember (life, tom, "fire", 0, far, 0.6));
		g_assert_cmpuint (lrg_life_get_memories (life, tom, NULL, 0), ==, 2);
	}
	/* eight others */
	for (i = 0; i < 8; i++)
		g_assert_true (lrg_life_change_opinion (life, tom, 100 + i, i % 2 == 0 ? 0.3 : -0.3));
	g_assert_cmpuint (lrg_life_get_ties (life, tom, ties, 8), ==, 8);
	g_assert_true (lrg_life_change_opinion (life, tom, 200, 0.1));
	g_assert_cmpfloat (lrg_life_get_opinion (life, tom, 200), ==, 0.0);
	g_assert_true (lrg_life_change_opinion (life, tom, 200, 2.0));
	g_assert_cmpfloat (lrg_life_get_opinion (life, tom, 200), ==, 1.0);
	g_assert_cmpuint (lrg_life_get_ties (life, tom, ties, 8), ==, 8);
	g_assert_cmpuint (ties[0].who, ==, 200);
	/* what is refused */
	g_assert_false (lrg_life_remember (life, 999, "fire", 0, at, 0.5));
	g_assert_false (lrg_life_remember (life, tom, "fire", 0, nowhere, 0.5));
	g_assert_false (lrg_life_remember (life, tom, "fire", 0, at, 1.5));
	g_assert_false (lrg_life_remember (life, tom, "fire", 0, at, NAN));
	g_assert_false (lrg_life_remember (life, other, "fire", 0, at, 0.5));
	g_assert_false (lrg_life_change_opinion (life, other, tom, 0.5));
	g_assert_false (lrg_life_change_opinion (life, tom, tom, 0.5));
	g_assert_false (lrg_life_change_opinion (life, tom, 0, 0.5));
	g_assert_false (lrg_life_change_opinion (life, tom, other, NAN));
	g_assert_false (lrg_life_change_opinion (life, 999, tom, 0.5));
	g_assert_false (lrg_life_forget (life, 999));
	g_assert_cmpfloat (lrg_life_get_opinion (life, 999, tom), ==, 0.0);
	g_assert_cmpuint (lrg_life_get_memories (life, 999, NULL, 0), ==, 0);
	g_assert_cmpuint (lrg_life_get_ties (life, 999, NULL, 0), ==, 0);
}

/* Half of it is gone after "remembers", whatever the steps; an opinion lasts four times as
 * long. */
static void
test_fades (void)
{
	g_autoptr(LrgLife)    life = make_life (40.0);
	g_autoptr(LrgSpecies) person = make_species ("person");
	const gdouble         at[3] = { 0.0, 0.0, 500.0 };
	LrgLifeMemory         now;
	guint                 tom;

	g_assert_true (lrg_species_set_number (person, "remembers", 2.0, NULL));
	g_assert_true (lrg_life_add_species (life, person, NULL));
	tom = add (life, "person", 0.0, 0.0);
	g_assert_true (lrg_life_remember (life, tom, "robbery", 77, at, 0.8));
	g_assert_true (lrg_life_change_opinion (life, tom, 77, -0.8));
	go_on (life, 80.0);
	now = recall (life, tom, "robbery");
	/* it thinks four times a second, so up to 0.25 s of the 80 are still to come */
	g_assert_cmpfloat_with_epsilon (now.strength, 0.4, 0.4 * 0.004);
	g_assert_cmpfloat_with_epsilon (now.age, 48.0, 0.2);
	g_assert_cmpuint (now.who, ==, 77);
	g_assert_false (now.told);
	g_assert_cmpfloat_with_epsilon (lrg_life_get_opinion (life, tom, 77), -0.8 * pow (0.5, 0.25), 1e-3);
	/* 0.8 to 0.05 takes four halves */
	go_on (life, 235.0);
	g_assert_cmpfloat (recall (life, tom, "robbery").strength, >, 0.05);
	go_on (life, 10.0);
	g_assert_cmpfloat (recall (life, tom, "robbery").strength, ==, 0.0);
	g_assert_cmpfloat (lrg_life_get_opinion (life, tom, 77), <, -0.3);
}

typedef struct
{
	guint to[8];
	guint from[8];
	guint n;
} Told;

static void
on_told (LrgLife     *life,
         guint        id,
         guint        from,
         const gchar *kind,
         gpointer     user_data)
{
	Told *told = user_data;

	(void) life;
	if (strcmp (kind, "robbery") != 0)
		return;
	g_assert_cmpuint (told->n, <, 8);
	told->to[told->n] = id;
	told->from[told->n++] = from;
}

/* A chain of people, each brought to the next: it is told on, worth less each time, and
 * to nobody who met none of them. */
static void
test_news (void)
{
	g_autoptr(LrgLife)    life = make_life (86400.0);
	g_autoptr(LrgSpecies) person = make_species ("person");
	g_autoptr(LrgSpecies) deer = make_species ("deer");
	const gdouble         where[3] = { 0.0, 0.0, 900.0 };
	Told                  told;
	guint                 ids[8];
	guint                 doe;
	guint                 hermit;
	gdouble               strength = 1.0;
	guint                 i;

	memset (&told, 0, sizeof told);
	g_assert_true (lrg_species_set_number (person, "talks", 3.0, NULL));
	g_assert_true (lrg_life_add_species (life, person, NULL));
	g_assert_true (lrg_life_add_species (life, deer, NULL));
	for (i = 0; i < 8; i++)
	{
		const gdouble at[3] = { 200.0 * i, 0.0, 0.0 };

		ids[i] = add (life, "person", at[0], 0.0);
		g_assert_true (lrg_life_put (life, ids[i], at, NULL, NULL));
	}
	hermit = add (life, "person", 0.0, 6.0);
	g_assert_true (lrg_life_put (life, hermit, (const gdouble[3]) { 0.0, 0.0, 6.0 }, NULL, NULL));
	doe = add (life, "deer", 1.0, 1.0);
	g_assert_true (lrg_life_put (life, doe, (const gdouble[3]) { 1.0, 0.0, 1.0 }, NULL, NULL));
	g_signal_connect (life, "told", G_CALLBACK (on_told), &told);
	g_assert_true (lrg_life_remember (life, ids[0], "robbery", 77, where, 1.0));
	g_assert_true (lrg_life_change_opinion (life, ids[0], 77, -1.0));
	go_on (life, 5.0);
	g_assert_cmpuint (told.n, ==, 0);
	for (i = 1; i < 8; i++)
	{
		const gdouble at[3] = { 200.0 * i - 2.0, 0.0, 0.0 };
		LrgLifeMemory now;

		/* the one before comes and stays for a while */
		g_assert_true (lrg_life_put (life, ids[i - 1], at, NULL, NULL));
		go_on (life, 3.0);
		now = recall (life, ids[i], "robbery");
		/* below 0.2 it is not worth telling: 0.7 to the power of 5 is 0.17 */
		if (i <= 5)
		{
			strength *= 0.7;
			g_assert_cmpfloat_with_epsilon (now.strength, strength, 1e-3);
			g_assert_true (now.told);
			g_assert_cmpuint (now.who, ==, 77);
			g_assert_cmpfloat (now.position[2], ==, 900.0);
			g_assert_cmpuint (told.to[i - 1], ==, ids[i]);
			g_assert_cmpuint (told.from[i - 1], ==, ids[i - 1]);
		}
		else
			g_assert_cmpfloat (now.strength, ==, 0.0);
	}
	/* each has heard it once */
	g_assert_cmpuint (told.n, ==, 5);
	g_assert_cmpfloat (recall (life, hermit, "robbery").strength, ==, 0.0);
	g_assert_cmpfloat (recall (life, doe, "robbery").strength, ==, 0.0);
	/* and what the first thinks of the robber the next takes over in part */
	g_assert_cmpfloat_with_epsilon (lrg_life_get_opinion (life, ids[1], 77), -0.3, 1e-3);
	g_assert_cmpfloat_with_epsilon (lrg_life_get_opinion (life, ids[2], 77), -0.09, 1e-3);
	g_assert_cmpfloat (lrg_life_get_opinion (life, hermit, 77), ==, 0.0);
	/* one it cannot stand is told nothing by it, nor listened to */
	g_assert_true (lrg_life_change_opinion (life, hermit, ids[7], -1.0));
	g_assert_true (lrg_life_remember (life, hermit, "robbery", 78, where, 1.0));
	g_assert_true (lrg_life_put (life, ids[6], (const gdouble[3]) { 0.0, 0.0, -500.0 }, NULL, NULL));
	g_assert_true (lrg_life_put (life, hermit, (const gdouble[3]) { 1400.0, 0.0, 1.0 }, NULL, NULL));
	go_on (life, 3.0);
	g_assert_cmpfloat (recall (life, ids[7], "robbery").strength, ==, 0.0);
}

/* Those who are together get to like each other; up to a point. */
static void
test_friends (void)
{
	g_autoptr(LrgLife)    life = make_life (240.0);
	g_autoptr(LrgSpecies) person = make_species ("person");
	guint                 one;
	guint                 two;
	gdouble               had;

	g_assert_true (lrg_species_set_number (person, "talks", 3.0, NULL));
	g_assert_true (lrg_life_add_species (life, person, NULL));
	one = add (life, "person", 0.0, 0.0);
	two = add (life, "person", 2.0, 0.0);
	g_assert_true (lrg_life_put (life, one, (const gdouble[3]) { 0.0, 0.0, 0.0 }, NULL, NULL));
	g_assert_true (lrg_life_put (life, two, (const gdouble[3]) { 2.0, 0.0, 0.0 }, NULL, NULL));
	/* ten hours */
	go_on (life, 100.0);
	had = lrg_life_get_opinion (life, one, two);
	g_assert_cmpfloat_with_epsilon (had, 0.23, 0.01);
	g_assert_cmpfloat_with_epsilon (lrg_life_get_opinion (life, two, one), had, 1e-3);
	go_on (life, 400.0);
	g_assert_cmpfloat (lrg_life_get_opinion (life, one, two), <=, 0.6);
	g_assert_cmpfloat (lrg_life_get_opinion (life, one, two), >, 0.55);
	/* who is taken out is forgotten */
	g_assert_true (lrg_life_remember (life, one, "robbery", two, (const gdouble[3]) { 0.0, 0.0, 0.0 }, 1.0));
	g_assert_true (lrg_life_remove (life, two));
	g_assert_cmpuint (lrg_life_get_ties (life, one, NULL, 0), ==, 0);
	g_assert_cmpfloat (recall (life, one, "robbery").strength, ==, 1.0);
	g_assert_cmpuint (recall (life, one, "robbery").who, ==, 0);
}

/* A deer runs from people, but not from the one who has fed it; and one that hurt it, it
 * fears more. */
static gboolean
runs (gdouble opinion)
{
	g_autoptr(LrgLife)    life = make_life (86400.0);
	g_autoptr(LrgSpecies) deer = make_species ("deer");
	const gdouble         at[3] = { 60.0, 0.0, 0.0 };
	LrgLifeReading        now;
	guint                 player;
	guint                 doe;

	lrg_species_set_fear (deer, "person", 0.5);
	g_assert_true (lrg_life_add_species (life, deer, NULL));
	doe = add (life, "deer", 0.0, 0.0);
	player = lrg_life_set_thing (life, 0, "person", at, 1.7, 0.0, 0.0);
	g_assert_cmpuint (player, !=, 0);
	if (opinion != 0.0)
		g_assert_true (lrg_life_change_opinion (life, doe, player, opinion));
	go_on (life, 1.0);
	g_assert_true (lrg_life_read (life, doe, &now));
	/* a thing that goes is forgotten as well */
	g_assert_true (lrg_life_remove_thing (life, player));
	g_assert_cmpfloat (lrg_life_get_opinion (life, doe, player), ==, 0.0);
	return now.action == LRG_LIFE_ACTION_FLEE;
}

static void
test_fear (void)
{
	g_assert_true (runs (0.0));
	g_assert_false (runs (0.9));
	g_assert_true (runs (-0.9));
}

/* The bitten one bears a grudge; a dog that is hurt by a small one bites back. */
static void
test_grudge (void)
{
	g_autoptr(LrgLife)    life = make_life (86400.0);
	g_autoptr(LrgSpecies) dog = make_species ("dog");
	g_autoptr(LrgSpecies) thief = make_species ("thief");
	LrgLifeReading        now;
	guint                 rex;
	guint                 joe;
	guint                 ann;

	g_assert_true (lrg_species_set_number (dog, "bite", 100.0, NULL));
	g_assert_true (lrg_species_set_number (dog, "shy", 0.0, NULL));
	g_assert_true (lrg_life_add_species (life, dog, NULL));
	g_assert_true (lrg_life_add_species (life, thief, NULL));
	rex = add (life, "dog", 0.0, 0.0);
	joe = add (life, "thief", 20.0, 0.0);
	ann = add (life, "thief", 10.0, 0.0);
	go_on (life, 1.0);
	g_assert_true (lrg_life_read (life, rex, &now));
	g_assert_cmpint (now.action, !=, LRG_LIFE_ACTION_HUNT);
	g_assert_true (lrg_life_change_opinion (life, rex, joe, -0.9));
	go_on (life, 1.0);
	g_assert_true (lrg_life_read (life, rex, &now));
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_HUNT);
	g_assert_cmpuint (now.target, ==, joe);
	go_on (life, 20.0);
	g_assert_true (lrg_life_read (life, joe, &now));
	g_assert_cmpfloat (now.health, <, 1.0);
	/* who was bitten knows by whom */
	g_assert_cmpfloat (lrg_life_get_opinion (life, joe, rex), <, -0.3);
	g_assert_cmpfloat (lrg_life_get_opinion (life, rex, ann), ==, 0.0);
	g_assert_true (lrg_life_read (life, ann, &now));
	g_assert_cmpfloat (now.health, ==, 1.0);
}

/* It keeps clear of where it met the wolf, as long as it remembers. */
static void
test_places (void)
{
	g_autoptr(LrgLife)    life = make_life (86400.0);
	g_autoptr(LrgSpecies) deer = make_species ("deer");
	const gdouble         near[3] = { 30.0, 0.0, 0.0 };
	const gdouble         far[3] = { -90.0, 0.0, 0.0 };
	LrgLifePlace          water;
	LrgLifeReading        now;
	guint                 pond;
	guint                 brook;
	guint                 doe;

	lrg_species_set_fear (deer, "wolf", 1.0);
	g_assert_true (lrg_life_add_species (life, deer, NULL));
	doe = add (life, "deer", 0.0, 0.0);
	lrg_life_place_init (&water, "water", near);
	pond = lrg_life_add_place (life, &water, NULL);
	lrg_life_place_init (&water, "water", far);
	brook = lrg_life_add_place (life, &water, NULL);
	g_assert_true (lrg_life_remember (life, doe, "wolf", 0, near, 1.0));
	g_assert_true (lrg_life_set_need (life, doe, LRG_LIFE_NEED_WATER, 7500.0));
	go_on (life, 1.0);
	g_assert_true (lrg_life_read (life, doe, &now));
	g_assert_cmpuint (now.place, ==, brook);
	g_assert_true (lrg_life_forget (life, doe));
	go_on (life, 1.0);
	g_assert_true (lrg_life_read (life, doe, &now));
	g_assert_cmpuint (now.place, ==, pond);
	/* and it knows where it has drunk */
	go_on (life, 40.0);
	g_assert_cmpuint (recall (life, doe, "water").place, ==, pond);
	g_assert_true (lrg_life_remove_place (life, pond));
	g_assert_cmpfloat (recall (life, doe, "water").strength, ==, 0.0);
	/* a fright by itself is remembered, with who it was */
	{
		const gdouble at[3] = { now.position[0] + 20.0, 0.0, now.position[2] };
		guint         wolf;

		g_assert_true (lrg_life_read (life, doe, &now));
		wolf = lrg_life_set_thing (life, 0, "wolf", (const gdouble[3]) { now.position[0] + 15.0, 0.0, now.position[2] }, 1.5, 0.0, 0.0);
		(void) at;
		go_on (life, 5.0);
		g_assert_cmpfloat (recall (life, doe, "wolf").strength, >, 0.3);
		g_assert_cmpuint (recall (life, doe, "wolf").who, ==, wolf);
	}
}

/* A stranger here has to see a well before it can go there, or to be told of it. */
static void
test_strangers (void)
{
	g_autoptr(LrgLife)    life = make_life (86400.0);
	g_autoptr(LrgSpecies) person = make_species ("person");
	const gdouble         there[3] = { 400.0, 0.0, 0.0 };
	LrgLifePlace          water;
	LrgLifeReading        now;
	guint                 well;
	guint                 tom;
	guint                 ann;

	g_assert_true (lrg_species_set_number (person, "knows", 0.0, NULL));
	g_assert_true (lrg_species_set_number (person, "talks", 3.0, NULL));
	g_assert_true (lrg_species_set_number (person, "sight", 300.0, NULL));
	g_assert_true (lrg_life_add_species (life, person, NULL));
	tom = add (life, "person", 0.0, 0.0);
	lrg_life_place_init (&water, "water", there);
	well = lrg_life_add_place (life, &water, NULL);
	g_assert_true (lrg_life_set_need (life, tom, LRG_LIFE_NEED_WATER, 7500.0));
	go_on (life, 2.0);
	g_assert_true (lrg_life_read (life, tom, &now));
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_WANDER);
	/* somebody who comes from there */
	ann = add (life, "person", 380.0, 0.0);
	go_on (life, 2.0);
	g_assert_cmpuint (recall (life, ann, "water").place, ==, well);
	g_assert_true (lrg_life_read (life, tom, &now));
	g_assert_true (lrg_life_put (life, ann, now.position, NULL, NULL));
	go_on (life, 1.0);
	g_assert_true (recall (life, tom, "water").told);
	g_assert_true (lrg_life_read (life, tom, &now));
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_DRINK);
	g_assert_cmpuint (now.place, ==, well);
}

/* Saved at any step it goes on the same, and a damaged state is refused whole. */
static void
test_saved (void)
{
	g_autoptr(LrgLife)        life = make_life (240.0);
	g_autoptr(LrgLife)        other = make_life (240.0);
	g_autoptr(LrgSpecies)     person = lrg_species_new_named ("person", NULL);
	g_autoptr(LrgStateBuffer) last = lrg_state_buffer_new ();
	g_autoptr(GBytes)         whole = NULL;
	gsize                     size;
	gsize                     cut;
	guint                     i;

	g_assert_true (lrg_life_add_species (life, person, NULL));
	g_assert_true (lrg_life_add_species (other, person, NULL));
	for (i = 0; i < 12; i++)
		(void) add (life, "person", 3.0 * (i % 4), 3.0 * (i / 4));
	g_assert_true (lrg_life_remember (life, 1, "robbery", 5, (const gdouble[3]) { 1.0, 2.0, 3.0 }, 1.0));
	for (i = 0; i < 30; i++)
	{
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) two = lrg_state_buffer_new ();
		g_autoptr(GBytes)         a = NULL;
		g_autoptr(GBytes)         b = NULL;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), state);
		lrg_state_buffer_rewind (state);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), state, NULL));
		go_on (life, 1.0);
		go_on (other, 1.0);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), one);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (other), two);
		a = lrg_state_buffer_to_bytes (one);
		b = lrg_state_buffer_to_bytes (two);
		g_assert_true (g_bytes_equal (a, b));
	}
	g_assert_cmpfloat (recall (life, 2, "robbery").strength, >, 0.0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), last);
	whole = lrg_state_buffer_to_bytes (last);
	size = g_bytes_get_size (whole);
	for (cut = 0; cut < size; cut += 1 + size / 700)
	{
		g_autoptr(LrgStateBuffer) part = lrg_state_buffer_new_from_data (g_bytes_get_data (whole, NULL), cut);
		g_autoptr(LrgStateBuffer) after = lrg_state_buffer_new ();
		g_autoptr(GBytes)         is = NULL;
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (life), part, &error));
		g_assert_nonnull (error);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), after);
		is = lrg_state_buffer_to_bytes (after);
		g_assert_true (g_bytes_equal (is, whole));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/memory/bounds", test_bounds);
	g_test_add_func ("/memory/fades", test_fades);
	g_test_add_func ("/memory/news", test_news);
	g_test_add_func ("/memory/friends", test_friends);
	g_test_add_func ("/memory/fear", test_fear);
	g_test_add_func ("/memory/grudge", test_grudge);
	g_test_add_func ("/memory/places", test_places);
	g_test_add_func ("/memory/strangers", test_strangers);
	g_test_add_func ("/memory/saved", test_saved);
	return g_test_run ();
}
