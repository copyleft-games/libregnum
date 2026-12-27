/* test-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Creatures as they are apart from any picture.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define DT (1.0 / 30.0)

/* Deer that eat grass and wolves that eat deer. */
static LrgLife *
make_life (gdouble hours)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   outdoors = NULL;
	g_autoptr(LrgSpecies)    deer = lrg_species_new ("deer");
	g_autoptr(LrgSpecies)    wolf = lrg_species_new ("wolf");
	const gchar *const       grass[] = { "grass", NULL };
	const gchar *const       meat[] = { "deer", NULL };
	LrgLife                 *life;

	g_assert_true (lrg_world_clock_set_date (clock, 2026, 6, 15, hours));
	outdoors = lrg_outdoors_new (clock);
	life = lrg_life_new (outdoors);
	lrg_species_set_food (deer, grass);
	lrg_species_set_food (wolf, meat);
	g_assert_true (lrg_species_set_number (wolf, "bite", 240.0, NULL));
	g_assert_true (lrg_species_set_number (wolf, "mass", 40.0, NULL));
	g_assert_true (lrg_species_set_number (wolf, "run", 16.0, NULL));
	g_assert_true (lrg_species_set_number (wolf, "endurance", 600.0, NULL));
	g_assert_true (lrg_life_add_species (life, deer, NULL));
	g_assert_true (lrg_life_add_species (life, wolf, NULL));
	return life;
}

static guint
add (LrgLife     *life,
     const gchar *species,
     gdouble      x,
     gdouble      z)
{
	const gdouble at[3] = { x, 0.0, z };
	GError       *error = NULL;
	const guint   id = lrg_life_add (life, species, NULL, at, &error);

	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static LrgLifeReading
look_at (LrgLife *life,
         guint    id)
{
	LrgLifeReading reading;

	g_assert_true (lrg_life_read (life, id, &reading));
	return reading;
}

static void
go_on (LrgLife *life,
       gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / DT + 0.5); i++)
		lrg_life_step (life, DT);
}

/* It gets hungry, goes to the grass, eats, and is not hungry any more. */
static void
test_eats (void)
{
	g_autoptr(LrgLife) life = make_life (6.0);
	const gdouble      there[3] = { 40.0, 0.0, 0.0 };
	const guint        id = add (life, "deer", 0.0, 0.0);
	LrgLifePlace       grass;
	LrgLifeReading     now;
	guint              place;
	guint              i;
	gdouble            most = 0.0;

	lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 1200.0);
	lrg_life_place_init (&grass, "grass", there);
	grass.radius = 5.0;
	grass.amount = 10.0;
	grass.most = 10.0;
	place = lrg_life_add_place (life, &grass, NULL);
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_WATER, 0.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_SLEEP, 0.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_FOOD, 9.0));
	go_on (life, 1.0);
	now = look_at (life, id);
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_EAT);
	g_assert_cmpint (now.need, ==, LRG_LIFE_NEED_FOOD);
	g_assert_cmpuint (now.place, ==, place);
	g_assert_cmpuint (lrg_life_count_users (life, place), ==, 1);
	g_assert_false (now.busy);
	for (i = 0; i < 60 && !now.busy; i++)
	{
		go_on (life, 1.0);
		now = look_at (life, id);
	}
	g_assert_true (now.busy);
	most = now.unfed;
	go_on (life, 60.0);
	now = look_at (life, id);
	g_assert_cmpfloat (now.unfed, <, most);
	g_assert_cmpfloat (now.unfed, <, 3.0);
	/* and what it ate is gone: about a twenty-fourth of 4 kg for each hour */
	g_assert_true (lrg_life_get_place (life, place, &grass));
	g_assert_cmpfloat (grass.amount, <, 9.0);
	g_assert_cmpfloat (grass.amount, >, 7.5);
}

/* The hours that the species says are the hours that it lives. */
static void
on_died (LrgLife     *life,
         guint        id,
         guint        who,
         const gchar *cause,
         gpointer     user_data)
{
	GString *out = user_data;

	(void) life;
	g_string_append_printf (out, "%u by %u of %s;", id, who, cause);
}

static void
test_starves (void)
{
	static const struct { const gchar *cause; const gchar *key; LrgLifeNeed other; } ways[] = {
		{ "hunger", "starves-after", LRG_LIFE_NEED_WATER }, { "thirst", "dies-of-thirst-after", LRG_LIFE_NEED_FOOD }
	};
	guint w;

	for (w = 0; w < G_N_ELEMENTS (ways); w++)
	{
		g_autoptr(LrgLife)  life = make_life (0.0);
		g_autoptr(GString)  told = g_string_new (NULL);
		g_autofree gchar   *expected = NULL;
		const guint         id = add (life, "deer", 0.0, 0.0);
		LrgLifePlace        carcass;
		g_autoptr(GArray)   places = NULL;
		const gdouble       lives = 30.0;
		gdouble             hours = 0.0;

		g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), ways[w].key, lives, NULL));
		lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 240.0);
		g_signal_connect (life, "died", G_CALLBACK (on_died), told);
		g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_FOOD, 0.0));
		g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_WATER, 0.0));
		while (lrg_life_count (life, "deer") > 0 && hours < 100.0)
		{
			g_assert_true (lrg_life_set_need (life, id, ways[w].other, 0.0));
			go_on (life, 1.0);
			hours += 0.1;
		}
		g_assert_cmpfloat_with_epsilon (hours, lives, 0.3);
		expected = g_strdup_printf ("%u by 0 of %s;", id, ways[w].cause);
		g_assert_cmpstr (told->str, ==, expected);
		g_assert_false (look_at (life, id).alive);
		/* it stays, and is meat for a while */
		places = lrg_life_list_places (life);
		g_assert_cmpuint (places->len, ==, 1);
		g_assert_true (lrg_life_get_place (life, g_array_index (places, guint, 0), &carcass));
		g_assert_cmpstr (carcass.kind, ==, "deer");
		go_on (life, 11.0 * 240.0);
		g_array_unref (g_steal_pointer (&places));
		places = lrg_life_list_places (life);
		g_assert_cmpuint (places->len, ==, 0);
	}
}

static void
test_cold (void)
{
	g_autoptr(LrgLife)  life = make_life (0.0);
	g_autoptr(LrgClimate) winter = lrg_climate_new ("arctic");
	g_autoptr(GString)  told = g_string_new (NULL);
	const guint         id = add (life, "deer", 0.0, 0.0);
	guint               i;

	g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "coat", 0.0, NULL));
	lrg_climate_set_temperature (winter, 233.15, 0.0, 0.0);
	lrg_outdoors_set_climate (lrg_life_get_outdoors (life), winter);
	lrg_outdoors_set_wind (lrg_life_get_outdoors (life), 15.0, 0.0);
	lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 240.0);
	g_signal_connect (life, "died", G_CALLBACK (on_died), told);
	go_on (life, 1.0);
	g_assert_cmpfloat (look_at (life, id).needs[LRG_LIFE_NEED_WARMTH], >, 0.5);
	for (i = 0; i < 240 && told->len == 0; i++)
		go_on (life, 1.0);
	g_assert_nonnull (strstr (told->str, "of cold"));
}

/* A wolf that comes is seen, and the deer runs the other way. */
static void
test_flees (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	const guint        deer = add (life, "deer", 0.0, 0.0);
	const gdouble      by[3] = { 30.0, 0.0, 0.0 };
	const gdouble      east[3] = { 1.0, 0.0, 0.0 };
	const gdouble      there[3] = { 0.0, 0.0, 0.0 };
	LrgLifePercept     percepts[16];
	LrgLifeReading     now;
	guint              wolf;

	/* it looks that way */
	g_assert_true (lrg_life_put (life, deer, there, NULL, east));
	go_on (life, 1.0);
	g_assert_cmpint (look_at (life, deer).action, !=, LRG_LIFE_ACTION_FLEE);
	g_assert_cmpuint (lrg_life_get_percepts (life, deer, percepts, 16), ==, 0);
	wolf = lrg_life_set_thing (life, 0, "wolf", by, 1.4, 0.0, 0.0);
	g_assert_cmpuint (wolf, !=, 0);
	go_on (life, 0.5);
	now = look_at (life, deer);
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_FLEE);
	g_assert_cmpint (now.need, ==, LRG_LIFE_NEED_SAFETY);
	g_assert_cmpfloat (now.goal[0], <, -50.0);
	g_assert_cmpfloat (now.pace, >, 12.0);
	g_assert_cmpuint (lrg_life_get_percepts (life, deer, percepts, 16), ==, 1);
	g_assert_cmpstr (percepts[0].kind, ==, "wolf");
	g_assert_cmpuint (percepts[0].who, ==, wolf);
	g_assert_cmpuint (percepts[0].how, ==, LRG_LIFE_SENSE_SIGHT);
	g_assert_cmpfloat (percepts[0].position[0], ==, 30.0);
	g_assert_cmpfloat (percepts[0].fear, >, 0.5);
	/* hurt it limps: at half its health it goes half as fast */
	g_assert_true (lrg_life_hurt (life, deer, 0.5, NULL, 0, NULL));
	go_on (life, 0.5);
	g_assert_cmpfloat_with_epsilon (look_at (life, deer).pace, 6.5, 0.1);
	/* gone and out of sight it is forgotten */
	g_assert_true (lrg_life_remove_thing (life, wolf));
	g_assert_false (lrg_life_remove_thing (life, wolf));
	go_on (life, 80.0);
	g_assert_cmpuint (lrg_life_get_percepts (life, deer, percepts, 16), ==, 0);
	g_assert_cmpint (look_at (life, deer).action, !=, LRG_LIFE_ACTION_FLEE);
}

static void
on_bit (LrgLife  *life,
        guint     id,
        guint     whom,
        gdouble   share,
        gpointer  user_data)
{
	guint *bites = user_data;

	(void) life;
	g_assert_cmpuint (id, !=, whom);
	/* 240 J on 60 kg */
	g_assert_cmpfloat_with_epsilon (share, 0.4, 1e-9);
	(*bites)++;
}

/* A hungry wolf finds a deer that cannot run, kills it and eats. */
static void
test_hunts (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	g_autoptr(GString) told = g_string_new (NULL);
	g_autofree gchar  *expected = NULL;
	const guint        deer = add (life, "deer", 0.0, 0.0);
	const guint        wolf = add (life, "wolf", 60.0, 0.0);
	guint              bites = 0;
	guint              i;
	gdouble            unfed;

	g_signal_connect (life, "died", G_CALLBACK (on_died), told);
	g_signal_connect (life, "bit", G_CALLBACK (on_bit), &bites);
	g_assert_true (lrg_life_set_need (life, wolf, LRG_LIFE_NEED_FOOD, 12.0));
	g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "wolf"), "field", 360.0, NULL));
	g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "run", 3.0, NULL));
	g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "trot", 2.0, NULL));
	for (i = 0; i < 240 && told->len == 0; i++)
		go_on (life, 0.5);
	expected = g_strdup_printf ("%u by %u of wolf;", deer, wolf);
	g_assert_cmpstr (told->str, ==, expected);
	g_assert_cmpuint (bites, ==, 3);
	g_assert_cmpuint (lrg_life_count (life, "deer"), ==, 0);
	g_assert_cmpuint (lrg_life_count (life, NULL), ==, 1);
	unfed = look_at (life, wolf).unfed;
	lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 1200.0);
	go_on (life, 20.0);
	g_assert_cmpint (look_at (life, wolf).action, ==, LRG_LIFE_ACTION_EAT);
	g_assert_true (look_at (life, wolf).busy);
	g_assert_cmpfloat (look_at (life, wolf).unfed, <, unfed);
}

/* Between two needs that are nearly alike it does not run to and fro. */
static void
on_action (LrgLife       *life,
           guint          id,
           LrgLifeAction  action,
           gpointer       user_data)
{
	guint *changes = user_data;

	(void) life;
	(void) id;
	(void) action;
	(*changes)++;
}

static void
test_does_not_flutter (void)
{
	g_autoptr(LrgLife) life = make_life (6.0);
	const gdouble      east[3] = { 60.0, 0.0, 0.0 };
	const gdouble      west[3] = { -60.0, 0.0, 0.0 };
	const guint        id = add (life, "deer", 0.0, 0.0);
	LrgLifePlace       place;
	guint              changes = 0;

	lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 1200.0);
	lrg_life_place_init (&place, "grass", east);
	g_assert_cmpuint (lrg_life_add_place (life, &place, NULL), !=, 0);
	lrg_life_place_init (&place, "water", west);
	g_assert_cmpuint (lrg_life_add_place (life, &place, NULL), !=, 0);
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_FOOD, 8.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_WATER, 14.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_SLEEP, 0.0));
	g_signal_connect (life, "action-changed", G_CALLBACK (on_action), &changes);
	/* ten hours: both are seen to */
	go_on (life, 500.0);
	g_assert_cmpfloat (look_at (life, id).unfed, <, 9.0);
	g_assert_cmpfloat (look_at (life, id).undrunk, <, 14.0);
	g_assert_cmpuint (changes, >, 2);
	g_assert_cmpuint (changes, <, 60);
}

static void
test_sent (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	const guint        id = add (life, "deer", 0.0, 0.0);
	const gdouble      there[3] = { 20.0, 0.0, 20.0 };
	const gdouble      nowhere[3] = { NAN, 0.0, 0.0 };
	LrgLifeReading     now;

	g_assert_true (lrg_life_send (life, id, there, 0.0));
	go_on (life, 40.0);
	now = look_at (life, id);
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_GO);
	g_assert_cmpint (now.need, ==, LRG_LIFE_NEED_DUTY);
	g_assert_true (now.busy);
	g_assert_cmpfloat_with_epsilon (now.position[0], 20.0, 1.5);
	g_assert_cmpfloat_with_epsilon (now.position[2], 20.0, 1.5);
	g_assert_true (lrg_life_send (life, id, NULL, 0.0));
	go_on (life, 1.0);
	g_assert_cmpint (look_at (life, id).action, !=, LRG_LIFE_ACTION_GO);
	g_assert_false (lrg_life_send (life, id, nowhere, 0.0));
	g_assert_false (lrg_life_send (life, id, there, -1.0));
	g_assert_false (lrg_life_send (life, 999, there, 0.0));
}

static void
test_places (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	g_autoptr(GError)  error = NULL;
	const gdouble      at[3] = { 5.0, 0.0, 0.0 };
	const guint        first = add (life, "deer", 0.0, 0.0);
	const guint        second = add (life, "deer", 1.0, 0.0);
	LrgLifePlace       place;
	LrgLifePlace       bad;
	guint              id;

	/* one can lie there, the other one lies down where it is */
	lrg_life_place_init (&place, "bed", at);
	place.seats = 1;
	id = lrg_life_add_place (life, &place, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_life_set_need (life, first, LRG_LIFE_NEED_FOOD, 0.0));
	g_assert_true (lrg_life_set_need (life, first, LRG_LIFE_NEED_WATER, 0.0));
	g_assert_true (lrg_life_set_need (life, second, LRG_LIFE_NEED_FOOD, 0.0));
	g_assert_true (lrg_life_set_need (life, second, LRG_LIFE_NEED_WATER, 0.0));
	g_assert_true (lrg_life_set_need (life, first, LRG_LIFE_NEED_SLEEP, 5.0));
	g_assert_true (lrg_life_set_need (life, second, LRG_LIFE_NEED_SLEEP, 5.0));
	go_on (life, 10.0);
	g_assert_cmpint (look_at (life, first).action, ==, LRG_LIFE_ACTION_SLEEP);
	g_assert_cmpint (look_at (life, second).action, ==, LRG_LIFE_ACTION_SLEEP);
	g_assert_true (look_at (life, first).busy && look_at (life, second).busy);
	g_assert_cmpuint (lrg_life_count_users (life, id), ==, 1);
	g_assert_cmpuint ((look_at (life, first).place == id) + (look_at (life, second).place == id), ==, 1);
	/* the bed is gone: nobody has it */
	g_assert_true (lrg_life_remove_place (life, id));
	g_assert_false (lrg_life_remove_place (life, id));
	g_assert_false (lrg_life_get_place (life, id, &place));
	g_assert_cmpuint (look_at (life, first).place + look_at (life, second).place, ==, 0);
	/* one that belongs to wolves is none for deer */
	lrg_life_place_init (&place, "bed", at);
	place.owner = "wolf";
	id = lrg_life_add_place (life, &place, &error);
	go_on (life, 1.0);
	g_assert_cmpuint (lrg_life_count_users (life, id), ==, 0);

	lrg_life_place_init (&bad, "", at);
	g_assert_cmpuint (lrg_life_add_place (life, &bad, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE);
	g_clear_error (&error);
	lrg_life_place_init (&bad, "grass", at);
	bad.amount = 3.0;
	bad.most = 2.0;
	g_assert_cmpuint (lrg_life_add_place (life, &bad, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE);
	g_clear_error (&error);
	lrg_life_place_init (&bad, "grass", at);
	bad.radius = NAN;
	g_assert_cmpuint (lrg_life_add_place (life, &bad, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE);
}

/* Every way to be refused, after which all is as it was. */
static void
test_refused (void)
{
	g_autoptr(LrgLife)    life = make_life (12.0);
	g_autoptr(LrgSpecies) other = lrg_species_new ("deer");
	g_autoptr(LrgSpecies) water = lrg_species_new ("water");
	g_autoptr(GError)     error = NULL;
	const gdouble         at[3] = { 0.0, 0.0, 0.0 };
	const gdouble         nowhere[3] = { 0.0, INFINITY, 0.0 };
	const guint64         before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (life));
	guint                 i;

	g_assert_false (lrg_life_add_species (life, other, &error));
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME);
	g_clear_error (&error);
	g_assert_false (lrg_life_add_species (life, water, &error));
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME);
	g_clear_error (&error);
	g_assert_true (lrg_life_add_species (life, lrg_life_get_species (life, "deer"), &error));
	g_assert_cmpuint (lrg_life_add (life, "bear", NULL, at, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_SPECIES);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_life_add (life, "deer", NULL, nowhere, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_life_add (life, "deer", "", at, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_life_set_thing (life, 0, "fire", at, 0.0, 0.0, 0.0), ==, 0);
	g_assert_cmpuint (lrg_life_set_thing (life, 0, "fire", nowhere, 1.0, 0.0, 0.0), ==, 0);
	g_assert_cmpuint (lrg_life_set_thing (life, 77, "fire", at, 1.0, 0.0, 0.0), ==, 0);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (life)), ==, before);

	i = lrg_life_add (life, "deer", "Bella", at, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_life_find (life, "Bella"), ==, i);
	g_assert_cmpuint (lrg_life_find (life, "Bruno"), ==, 0);
	g_assert_cmpuint (lrg_life_add (life, "deer", "Bella", at, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME);
	g_clear_error (&error);
	g_assert_false (lrg_life_put (life, i, nowhere, NULL, NULL));
	g_assert_false (lrg_life_put (life, 999, at, NULL, NULL));
	g_assert_false (lrg_life_set_need (life, i, LRG_LIFE_NEED_SAFETY, 1.0));
	g_assert_false (lrg_life_set_need (life, i, LRG_LIFE_NEED_FOOD, -1.0));
	g_assert_false (lrg_life_set_need (life, 999, LRG_LIFE_NEED_FOOD, 1.0));
	g_assert_false (lrg_life_hurt (life, 999, 1.0, NULL, 0, NULL));
	g_assert_true (lrg_life_remove (life, i));
	g_assert_false (lrg_life_remove (life, i));
	/* full is full */
	while (lrg_life_count (life, NULL) < LRG_LIFE_MOST)
		add (life, "deer", 0.0, 0.0);
	g_assert_cmpuint (lrg_life_add (life, "deer", NULL, at, &error), ==, 0);
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_FULL);
}

/* A small valley in which everything happens. */
static LrgLife *
make_valley (guint seed)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	const gdouble    grass[3] = { 60.0, 0.0, 20.0 };
	const gdouble    water[3] = { -70.0, 0.0, -10.0 };
	LrgLife         *life = make_life (5.0);
	LrgLifePlace     place;
	guint            i;

	lrg_life_set_seed (life, seed);
	lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 600.0);
	lrg_outdoors_set_wind (lrg_life_get_outdoors (life), 2.0, 1.0);
	lrg_life_place_init (&place, "grass", grass);
	place.radius = 20.0;
	place.amount = 300.0;
	place.most = 300.0;
	place.grows = 50.0;
	g_assert_cmpuint (lrg_life_add_place (life, &place, NULL), !=, 0);
	lrg_life_place_init (&place, "water", water);
	place.seats = 4;
	place.radius = 6.0;
	g_assert_cmpuint (lrg_life_add_place (life, &place, NULL), !=, 0);
	for (i = 0; i < 12; i++)
		add (life, "deer", g_rand_double_range (rand, -40.0, 40.0), g_rand_double_range (rand, -40.0, 40.0));
	for (i = 0; i < 3; i++)
		add (life, "wolf", 150.0 + 3.0 * i, 100.0);
	return life;
}

static GBytes *
save (LrgLife *life)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* Saved, loaded into another one and gone on, it is as if it had never stopped. */
static void
test_goes_on (void)
{
	g_autoptr(LrgLife) life = make_valley (43);
	guint              i;

	for (i = 0; i < 40; i++)
	{
		g_autoptr(LrgLife)        other = make_life (0.0);
		g_autoptr(GBytes)         bytes = NULL;
		g_autoptr(GBytes)         a = NULL;
		g_autoptr(GBytes)         b = NULL;
		g_autoptr(LrgStateBuffer) buffer = NULL;
		g_autoptr(GError)         error = NULL;
		const gdouble             bang[3] = { 10.0, 0.0, 10.0 };

		/* the settings of a level are not part of a state */
		lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (other)), 600.0);
		lrg_outdoors_set_wind (lrg_life_get_outdoors (other), 2.0, 1.0);
		if (i == 20)
			lrg_life_make_noise (life, "shot", 0, bang, 150.0);
		bytes = save (life);
		buffer = lrg_state_buffer_new_from_bytes (bytes);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), buffer, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_state_buffer_get_remaining (buffer), ==, 0);
		go_on (life, 5.0);
		go_on (other, 5.0);
		a = save (life);
		b = save (other);
		g_assert_true (g_bytes_equal (a, b));
	}
	/* it was no still life */
	{
		g_autoptr(GBytes) bytes = save (life);

		g_assert_cmpuint (g_bytes_get_size (bytes), >, 2000);
	}
}

/* Cut off anywhere or with bits turned over, a state is refused or taken, and one that is
 * refused leaves all as it was. */
static void
test_damaged (void)
{
	g_autoptr(LrgLife) life = make_valley (44);
	g_autoptr(LrgLife) other = make_life (0.0);
	g_autoptr(GRand)   rand = g_rand_new_with_seed (43);
	g_autoptr(GBytes)  bytes = NULL;
	const guint8      *data;
	gsize              size;
	guint              i;
	guint              refused = 0;

	go_on (life, 30.0);
	bytes = save (life);
	data = g_bytes_get_data (bytes, &size);
	for (i = 0; i < 4000; i++)
	{
		g_autofree guint8        *copy = g_memdup2 (data, size);
		g_autoptr(LrgStateBuffer) buffer = NULL;
		g_autoptr(GError)         error = NULL;
		const guint64             before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (other));
		const gsize               at = (gsize) g_rand_double_range (rand, 0.0, (gdouble) size);

		if (i % 2 == 0)
			buffer = lrg_state_buffer_new_from_data (copy, at);
		else
		{
			copy[at] ^= (guint8) (1u << g_rand_int_range (rand, 0, 8));
			buffer = lrg_state_buffer_new_from_data (copy, size);
		}
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), buffer, &error))
		{
			g_assert_nonnull (error);
			g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (other)), ==, before);
			refused++;
		}
		else
		{
			g_assert_cmpuint (i % 2, ==, 1);
			/* whatever it is, it can go on */
			lrg_life_step (other, DT);
		}
	}
	g_assert_cmpuint (refused, >=, 2000);
	/* one of a level with other species */
	{
		g_autoptr(LrgLife)        none = lrg_life_new (NULL);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (none), buffer, &error));
		g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE);
	}
}

/* Removed in the middle of its own signal. */
static void
on_action_remove (LrgLife       *life,
                  guint          id,
                  LrgLifeAction  action,
                  gpointer       user_data)
{
	(void) action;
	(void) user_data;
	(void) lrg_life_remove (life, id);
}

static void
test_removed (void)
{
	g_autoptr(LrgLife) life = make_valley (45);

	g_signal_connect (life, "action-changed", G_CALLBACK (on_action_remove), NULL);
	go_on (life, 60.0);
	g_assert_cmpuint (lrg_life_count (life, NULL), ==, 0);
}

/* Far from all eyes it thinks seldom, and lives as long all the same. */
static void
test_far (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	const guint        near = add (life, "deer", 0.0, 0.0);
	const guint        far = add (life, "deer", 3000.0, 0.0);
	const gdouble      eyes[3] = { 0.0, 0.0, 0.0 };

	lrg_life_set_eyes (life, eyes, 3);
	g_assert_true (lrg_life_set_need (life, near, LRG_LIFE_NEED_FOOD, 1.0));
	g_assert_true (lrg_life_set_need (life, far, LRG_LIFE_NEED_FOOD, 1.0));
	lrg_world_clock_set_day_length (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 1200.0);
	go_on (life, 100.0);
	/* two hours, as far as each has thought */
	g_assert_cmpfloat_with_epsilon (look_at (life, near).unfed, 3.0, 0.01);
	g_assert_cmpfloat_with_epsilon (look_at (life, far).unfed, 3.0, 0.09);
}

/* A wall that stands along x = 5. */
static gdouble
look_at_wall (const gdouble *from,
              const gdouble *way,
              gdouble        far,
              gpointer       user_data)
{
	const gdouble hit = way[0] != 0.0 ? (5.0 - from[0]) / way[0] : far;

	(void) user_data;
	return hit > 0.0 && hit < far ? hit : far;
}

static gdouble
one_lamp (const gdouble *point,
          gpointer       user_data)
{
	const gdouble *lamp = user_data;

	return hypot (point[0] - lamp[0], point[2] - lamp[1]) < 6.0 ? lamp[2] : 0.0;
}

static void
count_free (gpointer data)
{
	(*(guint *) data)++;
}

/* At night a wolf that stands 100 m away is not seen, unless it stands below a lamp. */
static void
test_lamp (void)
{
	static const struct { gdouble hour; gdouble x; gdouble bright; gboolean seen; } cases[] = {
		{ 0.0, 100.0, 0.0, FALSE },
		{ 0.0, 100.0, 1.0, TRUE },
		{ 0.0, 80.0, 1.0, FALSE },       /* the lamp is somewhere else */
		{ 0.0, 0.0, 1.0, FALSE },        /* to stand in the light oneself is no help */
		{ 0.0, 100.0, G_MAXDOUBLE, TRUE },
		{ 0.0, 100.0, -5.0, FALSE },
		{ 12.0, 100.0, 0.0, TRUE }
	};
	static const gdouble here[3] = { 0.0, 0.0, 0.0 };
	static const gdouble there[3] = { 100.0, 0.0, 0.0 };
	guint                i;
	guint                freed = 0;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgLife) life = make_life (cases[i].hour);
		const guint        deer = add (life, "deer", 0.0, 0.0);
		const guint        wolf = add (life, "wolf", 100.0, 0.0);
		gdouble            lamp[3] = { cases[i].x, 0.0, cases[i].bright };
		LrgLifePercept     seen[4];

		g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "field", 360.0, NULL));
		g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "nose", 1000.0, NULL));
		lrg_life_set_light (life, one_lamp, lamp, NULL);
		(void) lrg_life_send (life, wolf, there, 0.0);
		(void) lrg_life_send (life, deer, here, 0.0);
		go_on (life, 2.0);
		g_test_message ("%u", i);
		g_assert_cmpint (lrg_life_get_percepts (life, deer, seen, 4) > 0, ==, cases[i].seen);
		lrg_life_set_light (life, NULL, &freed, count_free);
	}
	g_assert_cmpuint (freed, ==, G_N_ELEMENTS (cases));
}

/* A flash is seen for a moment in the open, and not behind a wall. */
static void
test_shown (void)
{
	guint round;

	for (round = 0; round < 2; round++)
	{
		g_autoptr(LrgLife) life = make_life (12.0);
		const guint        id = add (life, "deer", 0.0, 0.0);
		const gdouble      still[3] = { 0.0, 0.0, 0.0 };
		const gdouble      ahead[3] = { 1.0, 0.0, 0.0 };
		const gdouble      there[3] = { 20.0, 1.0, 0.0 };
		LrgLifePercept     noticed[4];

		if (round == 1)
			lrg_life_set_look (life, look_at_wall, NULL, NULL);
		g_assert_true (lrg_life_put (life, id, still, NULL, ahead));
		lrg_life_show (life, "flash", there, 1.0);
		go_on (life, 0.5);
		if (round == 1)
			g_assert_cmpuint (lrg_life_get_percepts (life, id, noticed, 4), ==, 0);
		else
		{
			g_assert_cmpuint (lrg_life_get_percepts (life, id, noticed, 4), ==, 1);
			g_assert_cmpstr (noticed[0].kind, ==, "flash");
			g_assert_true ((noticed[0].how & LRG_LIFE_SENSE_SIGHT) != 0 || noticed[0].age > 0.0);
			g_assert_cmpfloat_with_epsilon (noticed[0].position[0], 20.0, 1e-9);
			/* it was for a moment only, and is forgotten */
			go_on (life, 120.0);
			g_assert_cmpuint (lrg_life_get_percepts (life, id, noticed, 4), ==, 0);
		}
	}
}

/* Standing in water costs more warmth than standing beside it. */
static void
test_water (void)
{
	g_autoptr(LrgLife) life = make_life (3.0);
	const guint        dry = add (life, "deer", 0.0, 0.0);
	const guint        wet = add (life, "deer", 2.0, 0.0);

	lrg_life_set_water (life, wet, 0.8);
	go_on (life, 30.0);
	g_assert_cmpfloat (look_at (life, wet).there.water, ==, 0.8);
	g_assert_cmpfloat (look_at (life, wet).warmth.burned, >, 1.05 * look_at (life, dry).warmth.burned);
}

/* All are listed in the order in which they came, and each kind smells for itself. */
static void
test_listed (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	const guint        first = add (life, "wolf", 500.0, 0.0);
	const guint        second = add (life, "deer", 0.0, 0.0);
	const guint        deer = lrg_life_find_kind (life, "deer");
	const guint        fresh = lrg_life_find_kind (life, "cheese");
	g_autoptr(GArray)  all = NULL;

	g_assert_cmpuint (deer, !=, 0);
	g_assert_cmpuint (fresh, !=, deer);
	g_assert_cmpuint (lrg_life_find_kind (life, "cheese"), ==, fresh);
	go_on (life, 5.0);
	g_assert_cmpfloat (lrg_scent_field_get_mass (lrg_life_get_scent (life), deer), >, 0.0);
	g_assert_cmpfloat (lrg_scent_field_get_mass (lrg_life_get_scent (life), fresh), ==, 0.0);
	all = lrg_life_list (life);
	g_assert_cmpuint (all->len, ==, 2);
	g_assert_cmpuint (g_array_index (all, guint, 0), ==, first);
	g_assert_cmpuint (g_array_index (all, guint, 1), ==, second);
}

/* What a species is told to fear while the game runs, it runs from. */
static void
test_told (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	const guint        id = add (life, "deer", 0.0, 0.0);
	const gdouble      there[3] = { 6.0, 0.0, 0.0 };

	g_assert_cmpuint (lrg_life_set_thing (life, 0, "scarecrow", there, 1.7, 60.0, 0.0), !=, 0);
	go_on (life, 2.0);
	g_assert_cmpint (look_at (life, id).action, !=, LRG_LIFE_ACTION_FLEE);
	lrg_species_set_fear (lrg_life_get_species (life, "deer"), "scarecrow", 1.0);
	go_on (life, 2.0);
	g_assert_cmpint (look_at (life, id).action, ==, LRG_LIFE_ACTION_FLEE);
}

/* What it says must hold the word that matters; the rest of the sentence may change. */
static void
expect_words (LrgLife     *life,
              guint        id,
              const gchar *first,
              const gchar *second)
{
	g_autofree gchar *said = lrg_life_explain (life, id);

	g_test_message ("%u %s", id, said);
	g_assert_nonnull (said);
	g_assert_true (g_utf8_validate (said, -1, NULL));
	g_assert_nonnull (strstr (said, first));
	g_assert_nonnull (strstr (said, second));
}

/* It can say in words what it does and why. */
static void
test_explained (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	const guint        deer = add (life, "deer", 0.0, 0.0);
	const gdouble      there[3] = { 0.0, 0.0, 0.0 };
	const gdouble      east[3] = { 1.0, 0.0, 0.0 };
	const gdouble      by[3] = { 30.0, 0.0, 0.0 };
	const gdouble      away[3] = { 0.0, 0.0, 90.0 };
	const gdouble      near[3] = { 12.0, 0.0, 0.0 };
	LrgLifePlace       grass;
	guint              place;
	guint              wolf;

	g_assert_null (lrg_life_explain (life, 999));
	go_on (life, 0.5);
	expect_words (life, deer, "stands about", "nothing is urgent");
	/* hungry, and no grass anywhere */
	g_assert_true (lrg_life_set_need (life, deer, LRG_LIFE_NEED_FOOD, 9.0));
	go_on (life, 0.5);
	expect_words (life, deer, "looks for food", "hungry");
	lrg_life_place_init (&grass, "grass", near);
	grass.radius = 2.0;
	grass.amount = 10.0;
	grass.most = 10.0;
	place = lrg_life_add_place (life, &grass, NULL);
	g_assert_cmpuint (place, !=, 0);
	go_on (life, 0.5);
	expect_words (life, deer, "soon eats", "on its way to grass");
	go_on (life, 15.0);
	expect_words (life, deer, "eats", "at grass");
	g_assert_true (lrg_life_put (life, deer, there, NULL, east));
	wolf = lrg_life_set_thing (life, 0, "wolf", by, 1.4, 0.0, 0.0);
	go_on (life, 0.5);
	expect_words (life, deer, "runs away from a wolf, seen", "(fear ");
	g_assert_true (lrg_life_remove_thing (life, wolf));
	g_assert_true (lrg_life_forget (life, deer));
	g_assert_true (lrg_life_send (life, deer, away, 0.0));
	go_on (life, 60.0);
	/* one that was put somewhere is moved by the game: it only wants to go */
	expect_words (life, deer, "goes where it was sent", " 90 m");
	g_assert_false (lrg_life_hurt (life, deer, 2.0, NULL, 0, NULL));
	expect_words (life, deer, "dead", "is");
}

/* A wolf after a deer names it, and an individual by its own name. */
static void
test_explained_hunt (void)
{
	g_autoptr(LrgLife) life = make_life (12.0);
	const gdouble      at[3] = { 0.0, 0.0, 0.0 };
	const guint        wolf = add (life, "wolf", 60.0, 0.0);
	const guint        deer = lrg_life_add (life, "deer", "Bella", at, NULL);
	guint              i;

	g_assert_cmpuint (deer, !=, 0);
	g_assert_true (lrg_life_set_need (life, wolf, LRG_LIFE_NEED_FOOD, 12.0));
	for (i = 0; i < 60 && look_at (life, wolf).action != LRG_LIFE_ACTION_HUNT; i++)
		go_on (life, 0.5);
	expect_words (life, wolf, "goes after Bella", "hungry");
}

/* A handler that loads an older state, as a game does when its player dies. */
typedef struct
{
	GBytes *state;
	guint   told;
} Reload;

static void
on_died_reload (LrgLife     *life,
                guint        id,
                guint        who,
                const gchar *cause,
                gpointer     user_data)
{
	Reload                    *reload = user_data;
	g_autoptr(LrgStateBuffer)  buffer = NULL;

	(void) id;
	(void) who;
	(void) cause;
	reload->told++;
	if (reload->state == NULL)
		return;
	buffer = lrg_state_buffer_new_from_bytes (reload->state);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (life), buffer, NULL));
}

/* What was not told yet is of the state, and of no other world than that. */
static void
test_news (void)
{
	g_autoptr(LrgLife)        life = make_life (10.0);
	const guint               one = add (life, "deer", 0.0, 0.0);
	const guint               two = add (life, "deer", 5.0, 0.0);
	g_autoptr(GBytes)         alive = save (life);
	g_autoptr(GBytes)         dead = NULL;
	g_autoptr(LrgStateBuffer) buffer = NULL;
	Reload                    reload = { NULL, 0 };

	g_signal_connect (life, "died", G_CALLBACK (on_died_reload), &reload);
	/* saved between the shot and the step */
	(void) lrg_life_hurt (life, one, 1.0, "a kind nobody knew", 0, NULL);
	dead = save (life);
	go_on (life, DT);
	g_assert_cmpuint (reload.told, ==, 1);
	buffer = lrg_state_buffer_new_from_bytes (dead);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (life), buffer, NULL));
	go_on (life, DT);
	g_assert_cmpuint (reload.told, ==, 2);
	/* two die, the first of them takes all back */
	reload.state = alive;
	reload.told = 0;
	{
		g_autoptr(LrgStateBuffer) begin = lrg_state_buffer_new_from_bytes (alive);

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (life), begin, NULL));
	}
	(void) lrg_life_hurt (life, one, 1.0, "a kind nobody knew", 0, NULL);
	(void) lrg_life_hurt (life, two, 1.0, "another", 0, NULL);
	go_on (life, DT);
	g_assert_cmpuint (reload.told, ==, 1);
	g_assert_true (look_at (life, one).alive);
	g_assert_true (look_at (life, two).alive);
	go_on (life, 1.0);
	g_assert_cmpuint (reload.told, ==, 1);
}

static const gchar lost_text[] =
	"type: routine\n"
	"name: lost\n"
	"plans:\n"
	"- hours:\n"
	"  - {at: \"00:00\", do: dig, place: Nowhere}\n";

/* It has something to do and no place for it, and then nothing to do any more. */
static void
test_routine_taken (void)
{
	g_autoptr(LrgLife)    life = make_life (10.0);
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgRoutine) routine = lrg_routine_new_from_data (lost_text, &error);
	const guint           id = add (life, "deer", 0.0, 0.0);
	guint                 seen = 0;
	guint                 i;

	g_assert_no_error (error);
	g_assert_true (lrg_life_add_routine (life, routine, NULL));
	for (i = 0; i < 200; i++)
	{
		g_autofree gchar *text = NULL;

		g_assert_true (lrg_life_set_routine (life, id, "lost"));
		go_on (life, 0.5);
		seen += look_at (life, id).action == LRG_LIFE_ACTION_WANDER ? 1 : 0;
		g_assert_true (lrg_life_set_routine (life, id, NULL));
		text = lrg_life_explain (life, id);
		g_assert_nonnull (text);
	}
	g_assert_cmpuint (seen, >, 0);
}

/* What is taken in can be saved, and what is saved can be loaded. */
static void
test_border (void)
{
	g_autoptr(LrgLife)        life = make_life (10.0);
	const guint               id = add (life, "deer", 1e7, -1e7);
	const gdouble             beyond[3] = { 2e7, 0.0, 0.0 };
	const gdouble             here[3] = { 0.0, 0.0, 0.0 };
	g_autoptr(LrgScentField)  scent = g_object_ref (lrg_life_get_scent (life));
	LrgScentTrace             trace;
	guint                     i;

	g_assert_false (lrg_life_remember (life, id, "robbery", 0, beyond, 1.0));
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*loudness*");
	lrg_life_make_noise (life, "bang", 0, here, 1e16);
	g_test_assert_expected_messages ();
	for (i = 0; i < 20; i++)
	{
		g_autoptr(GBytes)         state = NULL;
		g_autoptr(LrgStateBuffer) buffer = NULL;
		g_autoptr(GError)         error = NULL;
		const gdouble             bang[3] = { 1e7 - 5.0, 0.0, 5.0 - 1e7 };

		lrg_life_make_noise (life, "shot", 0, bang, 150.0);
		go_on (life, 2.0);
		state = save (life);
		buffer = lrg_state_buffer_new_from_bytes (state);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (life), buffer, &error));
		g_assert_no_error (error);
	}
	/* a script may hold the scent longer than the life is there */
	g_clear_object (&life);
	(void) lrg_scent_field_smell (scent, 1, 0, here, 0.0, &trace);
	lrg_scent_field_step (scent, 0.0, 1.0, 1.0);
}

/* A night slept through beside a wolf: at dawn it runs from nobody. */
static void
test_slept (void)
{
	g_autoptr(LrgLife) life = make_life (20.0);
	const guint        deer = add (life, "deer", 0.0, 0.0);
	LrgLifePercept     seen[8];

	(void) add (life, "wolf", 12.0, 0.0);
	go_on (life, 1.0);
	g_assert_cmpuint (lrg_life_get_percepts (life, deer, seen, 8), >, 0);
	lrg_world_clock_skip (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 10.0 * 3600.0);
	g_assert_cmpuint (lrg_life_get_percepts (life, deer, seen, 8), ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/life/eats", test_eats);
	g_test_add_func ("/life/starves", test_starves);
	g_test_add_func ("/life/cold", test_cold);
	g_test_add_func ("/life/flees", test_flees);
	g_test_add_func ("/life/hunts", test_hunts);
	g_test_add_func ("/life/does-not-flutter", test_does_not_flutter);
	g_test_add_func ("/life/sent", test_sent);
	g_test_add_func ("/life/places", test_places);
	g_test_add_func ("/life/refused", test_refused);
	g_test_add_func ("/life/goes-on", test_goes_on);
	g_test_add_func ("/life/damaged", test_damaged);
	g_test_add_func ("/life/removed", test_removed);
	g_test_add_func ("/life/far", test_far);
	g_test_add_func ("/life/shown", test_shown);
	g_test_add_func ("/life/lamp", test_lamp);
	g_test_add_func ("/life/water", test_water);
	g_test_add_func ("/life/listed", test_listed);
	g_test_add_func ("/life/told", test_told);
	g_test_add_func ("/life/explained", test_explained);
	g_test_add_func ("/life/explained-hunt", test_explained_hunt);
	g_test_add_func ("/life/news", test_news);
	g_test_add_func ("/life/routine-taken", test_routine_taken);
	g_test_add_func ("/life/border", test_border);
	g_test_add_func ("/life/slept", test_slept);
	return g_test_run ();
}
