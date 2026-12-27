/* test-ecology.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Animals that are only counted: that none come from nothing, that the counts and those
 * with a name survive the way to a player and back, and that a land stays alive.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

typedef struct
{
	LrgWorldClock *clock;
	LrgLife       *life;
	LrgEcology    *land;
	gint           by[2];          /* deer and wolves, as the signal tells it */
	guint          appeared;
	guint          vanished;
	guint          born;
} World;

static void
on_changed (LrgEcology  *land,
            const gchar *region,
            const gchar *species,
            gint         by,
            const gchar *why,
            gpointer     user_data)
{
	World *w = user_data;

	(void) land;
	g_assert_nonnull (region);
	g_assert_cmpint (by, !=, 0);
	w->by[strcmp (species, "deer") == 0 ? 0 : 1] += by;
	if (strcmp (why, "born") == 0)
		w->born++;
}

static void
on_appeared (LrgEcology *land,
             guint       id,
             gpointer    user_data)
{
	World         *w = user_data;
	LrgLifeReading now;

	(void) land;
	g_assert_true (lrg_life_read (w->life, id, &now));
	w->appeared++;
}

static void
on_vanished (LrgEcology *land,
             guint       id,
             gpointer    user_data)
{
	World         *w = user_data;
	LrgLifeReading now;

	(void) land;
	g_assert_false (lrg_life_read (w->life, id, &now));
	w->vanished++;
}

/* @side by @side meadows, 2 km from the middle to the edge */
static void
make (World  *w,
      guint   side,
      gdouble radius,
      guint32 seed)
{
	g_autoptr(LrgOutdoors) outdoors = NULL;
	g_autoptr(LrgSpecies)  deer = lrg_species_new_named ("deer", NULL);
	g_autoptr(LrgSpecies)  wolf = lrg_species_new_named ("wolf", NULL);
	guint                  i;

	memset (w, 0, sizeof *w);
	w->clock = lrg_world_clock_new ();
	g_assert_true (lrg_world_clock_set_date (w->clock, 2026, 1, 1, 0.0));
	outdoors = lrg_outdoors_new (w->clock);
	w->life = lrg_life_new (outdoors);
	lrg_life_set_seed (w->life, seed);
	g_assert_true (lrg_life_add_species (w->life, deer, NULL));
	g_assert_true (lrg_life_add_species (w->life, wolf, NULL));
	w->land = lrg_ecology_new (w->life);
	g_assert_true (lrg_ecology_get_life (w->land) == w->life);
	for (i = 0; i < side * side; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("meadow-%u", i);
		const gdouble     at[3] = { 2.0 * radius * (i % side), 0.0, 2.0 * radius * (i / side) };
		LrgEcologyRegion  region;

		lrg_ecology_region_init (&region, name, at, radius);
		g_assert_true (lrg_ecology_add_region (w->land, &region, NULL));
	}
	g_signal_connect (w->land, "changed", G_CALLBACK (on_changed), w);
	g_signal_connect (w->land, "appeared", G_CALLBACK (on_appeared), w);
	g_signal_connect (w->land, "vanished", G_CALLBACK (on_vanished), w);
}

static void
drop (World *w)
{
	g_clear_object (&w->land);
	g_clear_object (&w->life);
	g_clear_object (&w->clock);
}

static void
wait_days (World  *w,
           gdouble days)
{
	lrg_world_clock_skip (w->clock, days * 86400.0);
	lrg_ecology_step (w->land);
}

/* A hundred years of nine meadows, five times: nobody dies out, nobody takes over, and the
 * books are right in every year. */
static void
test_century (void)
{
	guint seed;

	for (seed = 1; seed <= 5; seed++)
	{
		World w;
		guint i;
		guint year;

		make (&w, 3, 2000.0, seed);
		for (i = 0; i < 9; i++)
		{
			g_autofree gchar *name = g_strdup_printf ("meadow-%u", i);

			g_assert_true (lrg_ecology_set_animals (w.land, name, "deer", 100, NULL));
			g_assert_true (lrg_ecology_set_animals (w.land, name, "wolf", i % 3 == 0 ? 4 : 0, NULL));
		}
		for (year = 0; year < 100; year++)
		{
			const guint had = lrg_ecology_count (w.land, NULL, NULL);
			guint       deer;
			guint       wolves;
			gint        by;

			w.by[0] = 0;
			w.by[1] = 0;
			wait_days (&w, 365.0);
			deer = lrg_ecology_count (w.land, NULL, "deer");
			wolves = lrg_ecology_count (w.land, NULL, "wolf");
			by = w.by[0] + w.by[1];
			g_assert_cmpint ((gint) (deer + wolves), ==, (gint) had + by);
			/* room for 2827 deer and 11 wolves */
			g_assert_cmpuint (deer, >, 400);
			g_assert_cmpuint (deer, <, 2900);
			g_assert_cmpuint (wolves, >, 1);
			g_assert_cmpuint (wolves, <, 25);
		}
		g_test_message ("seed %u: %u deer, %u wolves", seed, lrg_ecology_count (w.land, NULL, "deer"), lrg_ecology_count (w.land, NULL, "wolf"));
		drop (&w);
	}
}

/* One alone has no young, and where there is none none comes from. */
static void
test_nothing (void)
{
	World w;
	guint i;

	make (&w, 2, 2000.0, 3);
	for (i = 0; i < 60; i++)
		wait_days (&w, 365.0);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, NULL), ==, 0);
	for (i = 0; i < 100; i++)
	{
		wait_days (&w, 365.0);
		g_assert_cmpuint (lrg_ecology_count (w.land, NULL, "deer"), <=, 1);
	}
	g_assert_cmpuint (w.born, ==, 0);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, "deer"), ==, 0);
	drop (&w);
}

/* Years at once are the same as day by day. */
static void
test_jump (void)
{
	World                     a;
	World                     b;
	g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) two = lrg_state_buffer_new ();
	g_autoptr(GBytes)         x = NULL;
	g_autoptr(GBytes)         y = NULL;
	guint                     i;

	make (&a, 2, 2000.0, 7);
	make (&b, 2, 2000.0, 7);
	g_assert_true (lrg_ecology_set_animals (a.land, "meadow-1", "deer", 300, NULL));
	g_assert_true (lrg_ecology_set_animals (b.land, "meadow-1", "deer", 300, NULL));
	g_assert_true (lrg_ecology_set_animals (a.land, "meadow-1", "wolf", 5, NULL));
	g_assert_true (lrg_ecology_set_animals (b.land, "meadow-1", "wolf", 5, NULL));
	wait_days (&a, 900.0);
	for (i = 0; i < 1800; i++)
		wait_days (&b, 0.5);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.land), one);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (b.land), two);
	x = lrg_state_buffer_to_bytes (one);
	y = lrg_state_buffer_to_bytes (two);
	g_assert_true (g_bytes_equal (x, y));
	/* a clock that is put back does no harm */
	g_assert_true (lrg_world_clock_set_date (a.clock, 2026, 1, 1, 0.0));
	i = lrg_ecology_count (a.land, NULL, NULL);
	lrg_ecology_step (a.land);
	g_assert_cmpuint (lrg_ecology_count (a.land, NULL, NULL), ==, i);
	drop (&a);
	drop (&b);
}

/* Ten thousand times to a player and back: as many as before, and those with a name are
 * who they were. */
static void
test_near_and_far (void)
{
	const gdouble    here[3] = { 0.0, 1.7, 0.0 };
	const gdouble    there[3] = { 90000.0, 1.7, 0.0 };
	const gdouble    fire[3] = { 10.0, 0.0, 10.0 };
	g_autoptr(GArray) all = NULL;
	LrgLifeMemory    what;
	LrgLifeReading   now;
	World            w;
	guint            bambi;
	guint            i;

	make (&w, 1, 300.0, 11);
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 23, NULL));
	bambi = lrg_ecology_name_animal (w.land, "meadow-0", "deer", "Bambi", NULL);
	g_assert_cmpuint (bambi, !=, 0);
	g_assert_true (lrg_life_is_away (w.life, bambi));
	g_assert_cmpuint (lrg_life_find (w.life, "Bambi"), ==, bambi);
	g_assert_cmpstr (lrg_ecology_find_region_of (w.land, bambi), ==, "meadow-0");
	g_assert_cmpuint (lrg_ecology_count (w.land, "meadow-0", "deer"), ==, 24);
	for (i = 0; i < 417; i++)
	{
		lrg_life_set_eyes (w.life, here, 3);
		lrg_ecology_step (w.land);
		g_assert_true (lrg_ecology_is_near (w.land, "meadow-0"));
		g_assert_cmpuint (lrg_life_count (w.life, "deer"), ==, 24);
		g_assert_cmpuint (lrg_ecology_count (w.land, NULL, NULL), ==, 24);
		g_assert_true (lrg_life_read (w.life, bambi, &now));
		if (i == 0)
		{
			lrg_life_hurt (w.life, bambi, 0.25, "fire", 0, fire);
			g_assert_true (lrg_life_remember (w.life, bambi, "fire", 0, fire, 1.0));
		}
		else
			g_assert_cmpfloat (now.health, <, 1.0);
		lrg_life_set_eyes (w.life, there, 3);
		lrg_ecology_step (w.land);
		g_assert_false (lrg_ecology_is_near (w.land, "meadow-0"));
		g_assert_cmpuint (lrg_life_count (w.life, "deer"), ==, 0);
		g_assert_cmpuint (lrg_ecology_count (w.land, NULL, NULL), ==, 24);
		g_assert_true (lrg_life_is_away (w.life, bambi));
	}
	g_assert_cmpuint (w.appeared, ==, 417 * 24);
	g_assert_cmpuint (w.vanished, ==, 417 * 24);
	all = lrg_life_list (w.life);
	g_assert_cmpuint (all->len, ==, 0);
	/* it has not forgotten the fire, though ninety days went by */
	wait_days (&w, 60.0);
	lrg_life_set_eyes (w.life, here, 3);
	lrg_ecology_step (w.land);
	g_assert_cmpuint (lrg_life_get_memories (w.life, bambi, &what, 1), >=, 1);
	g_assert_cmpstr (what.kind, ==, "fire");
	g_assert_cmpfloat_with_epsilon (what.strength, 0.25, 1e-3);
	drop (&w);
}

/* The way there: what is between near and far stays as it is, no more than fit appear, and
 * nobody appears before one's eyes. */
static void
test_reach (void)
{
	World             w;
	LrgLifeReading    now;
	gdouble           at[3] = { 2000.0, 1.7, 0.0 };
	g_autoptr(GArray) all = NULL;
	guint             i;

	make (&w, 1, 1000.0, 13);
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 90, NULL));
	lrg_ecology_set_reach (w.land, 500.0, 2000.0);
	lrg_ecology_set_most_near (w.land, 60);
	/* no player at all */
	lrg_ecology_step (w.land);
	g_assert_false (lrg_ecology_is_near (w.land, "meadow-0"));
	lrg_life_set_eyes (w.life, at, 3);
	lrg_ecology_step (w.land);
	g_assert_false (lrg_ecology_is_near (w.land, "meadow-0"));
	at[0] = 1400.0;
	lrg_life_set_eyes (w.life, at, 3);
	lrg_ecology_step (w.land);
	g_assert_true (lrg_ecology_is_near (w.land, "meadow-0"));
	g_assert_cmpuint (lrg_life_count (w.life, "deer"), ==, 60);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, "deer"), ==, 90);
	at[0] = 2900.0;
	lrg_life_set_eyes (w.life, at, 3);
	lrg_ecology_step (w.land);
	g_assert_true (lrg_ecology_is_near (w.land, "meadow-0"));
	at[0] = 4500.0;
	lrg_life_set_eyes (w.life, at, 3);
	lrg_ecology_step (w.land);
	g_assert_false (lrg_ecology_is_near (w.land, "meadow-0"));
	at[0] = 0.0;
	lrg_life_set_eyes (w.life, at, 3);
	lrg_ecology_step (w.land);
	all = lrg_life_list (w.life);
	g_assert_cmpuint (all->len, ==, 60);
	for (i = 0; i < all->len; i++)
	{
		g_assert_true (lrg_life_read (w.life, g_array_index (all, guint, i), &now));
		g_assert_cmpfloat (hypot (now.position[0], now.position[2]), >, 100.0);
	}
	/* fewer: the counted go first, then creatures */
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 10, NULL));
	g_assert_cmpuint (lrg_life_count (w.life, "deer"), ==, 10);
	/* one that is shot, and one that the game takes out */
	g_array_unref (all);
	all = lrg_life_list (w.life);
	w.by[0] = 0;
	lrg_life_hurt (w.life, g_array_index (all, guint, 0), 1.0, "shot", 0, NULL);
	g_assert_true (lrg_life_remove (w.life, g_array_index (all, guint, 1)));
	lrg_ecology_step (w.land);
	g_assert_cmpint (w.by[0], ==, -2);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, "deer"), ==, 8);
	/* the dead one lies there still, for ten days */
	g_assert_true (lrg_life_read (w.life, g_array_index (all, guint, 0), &now));
	wait_days (&w, 11.0);
	g_assert_false (lrg_life_read (w.life, g_array_index (all, guint, 0), &now));
	drop (&w);
}

/* h that all of them together have not eaten for */
static gdouble
find_hunger (LrgLife *life)
{
	g_autoptr(GArray) all = lrg_life_list (life);
	LrgLifeReading    now;
	gdouble           hours = 0.0;
	guint             i;

	for (i = 0; i < all->len; i++)
	{
		g_assert_true (lrg_life_read (life, g_array_index (all, guint, i), &now));
		hours += now.unfed;
	}
	return hours;
}

/* The same herd as numbers and as creatures: they eat as much, and without food they last
 * about as long. */
static void
test_same_as_creatures (void)
{
	const gdouble    here[3] = { 0.0, 1.7, 0.0 };
	LrgEcologyRegion was;
	LrgEcologyRegion is;
	gdouble          eaten[2];
	gdouble          hunger = 0.0;
	guint            k;

	for (k = 0; k < 2; k++)
	{
		World w;
		guint i;

		make (&w, 0, 1.0, 17);
		/* nothing grows back, so that what is gone was eaten */
		lrg_ecology_region_init (&was, "meadow-0", here, 300.0);
		was.grows = 0.0;
		g_assert_true (lrg_ecology_add_region (w.land, &was, NULL));
		lrg_world_clock_set_day_length (w.clock, 240.0);
		lrg_ecology_set_reach (w.land, 5000.0, 6000.0);
		g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 20, NULL));
		if (k == 1)
		{
			LrgLifePlace pond;

			lrg_life_place_init (&pond, "water", here);
			pond.radius = 20.0;
			g_assert_cmpuint (lrg_life_add_place (w.life, &pond, NULL), !=, 0);
			lrg_life_set_eyes (w.life, here, 3);
		}
		/* the first day they arrive as hungry as they please */
		for (i = 0; i < 240 * 10; i++)
		{
			lrg_life_step (w.life, 0.1);
			lrg_ecology_step (w.land);
		}
		g_assert_true (lrg_ecology_read_region (w.land, 0, &was));
		if (k == 1)
			hunger = find_hunger (w.life);
		for (i = 0; i < 4 * 240 * 10; i++)
		{
			lrg_life_step (w.life, 0.1);
			lrg_ecology_step (w.land);
		}
		g_assert_true (lrg_ecology_read_region (w.land, 0, &is));
		g_assert_cmpuint (lrg_life_count (w.life, "deer"), ==, k == 1 ? 20 : 0);
		if (k == 1)
			hunger -= find_hunger (w.life);
		eaten[k] = was.amount - is.amount;
		drop (&w);
	}
	g_test_message ("20 deer eat %.0f kg in four days as numbers, %.0f kg as creatures", eaten[0], eaten[1]);
	/* 4 kg a day each when they have enough; counted ones find 0.9 of it */
	g_assert_cmpfloat_with_epsilon (eaten[0], 320.0 * 0.905, 6.0);
	/* the creatures were hungrier at the start than at the end, each hour a 24th of 4 kg */
	g_assert_cmpfloat_with_epsilon (eaten[1] - hunger * 4.0 / 24.0, 320.0, 3.2);
}

static void
test_starve (void)
{
	LrgEcologyRegion region;
	const gdouble    at[3] = { 0.0, 0.0, 0.0 };
	World            w;
	guint            day;
	guint            half = 0;
	guint            last = 0;

	make (&w, 0, 1.0, 19);
	lrg_ecology_region_init (&region, "desert", at, 2000.0);
	region.amount = 0.0;
	region.grows = 0.0;
	g_assert_true (lrg_ecology_add_region (w.land, &region, NULL));
	g_assert_true (lrg_ecology_set_animals (w.land, "desert", "deer", 200, NULL));
	for (day = 1; day < 60 && last == 0; day++)
	{
		guint n;

		wait_days (&w, 1.0);
		n = lrg_ecology_count (w.land, NULL, "deer");
		if (half == 0 && n <= 100)
			half = day;
		if (n == 0)
			last = day;
	}
	/* a creature without food dies after 500 h, 20.8 days: the last of the counted then
	 * too, the weak before */
	g_test_message ("half are dead after %u days, all after %u", half, last);
	g_assert_cmpuint (half, >=, 13);
	g_assert_cmpuint (half, <=, 21);
	g_assert_cmpuint (last, <=, 22);
	g_assert_cmpuint (last, >=, 17);
	g_assert_cmpfloat (lrg_ecology_get_fed (w.land, "desert", "deer"), ==, 0.0);
	drop (&w);
}

/* They come into an empty meadow next to theirs, and not over the mountains. */
static void
test_moves (void)
{
	const gdouble    far[3] = { 30000.0, 0.0, 0.0 };
	LrgEcologyRegion region;
	World            w;
	guint            year;

	make (&w, 2, 2000.0, 23);
	lrg_ecology_region_init (&region, "beyond", far, 2000.0);
	g_assert_true (lrg_ecology_add_region (w.land, &region, NULL));
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 250, NULL));
	for (year = 0; year < 15; year++)
		wait_days (&w, 365.0);
	g_assert_cmpuint (lrg_ecology_count (w.land, "meadow-1", "deer"), >, 50);
	g_assert_cmpuint (lrg_ecology_count (w.land, "meadow-3", "deer"), >, 50);
	g_assert_cmpuint (lrg_ecology_count (w.land, "beyond", NULL), ==, 0);
	/* a creature that walks over the edge belongs there */
	{
		const gdouble     here[3] = { 0.0, 1.7, 0.0 };
		const gdouble     over[3] = { 4000.0, 0.0, 0.0 };
		const guint       had = lrg_ecology_count (w.land, NULL, "deer");
		g_autoptr(GArray) all = NULL;
		guint             id;

		lrg_life_set_eyes (w.life, here, 3);
		lrg_ecology_step (w.land);
		all = lrg_life_list (w.life);
		g_assert_cmpuint (all->len, >, 0);
		id = g_array_index (all, guint, 0);
		g_assert_cmpstr (lrg_ecology_find_region_of (w.land, id), ==, "meadow-0");
		g_assert_true (lrg_life_put (w.life, id, over, NULL, NULL));
		w.by[0] = 0;
		wait_days (&w, 1.0);
		g_assert_cmpuint (lrg_ecology_count (w.land, NULL, "deer"), ==, (guint) ((gint) had + w.by[0]));
		/* and is a number there, since nobody is near that */
		g_assert_true (lrg_life_read (w.life, id, &(LrgLifeReading) { 0 }) ? lrg_ecology_find_region_of (w.land, id) != NULL : TRUE);
	}
	drop (&w);
}

/* The more of its food a hunter takes from the counted, the fewer are left. */
static void
test_hunters (void)
{
	guint left[2];
	guint k;

	for (k = 0; k < 2; k++)
	{
		World w;

		make (&w, 1, 4000.0, 29);
		lrg_ecology_set_hunted_share (w.land, k == 0 ? 0.0 : 1.0);
		g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 800, NULL));
		g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "wolf", 8, NULL));
		wait_days (&w, 365.0);
		left[k] = lrg_ecology_count (w.land, NULL, "deer");
		if (k == 0)
			g_assert_cmpfloat (lrg_ecology_get_fed (w.land, "meadow-0", "wolf"), ==, 1.0);
		drop (&w);
	}
	/* a wolf eats 1095 kg in a year, and there are 36 kg on a deer: 8 wolves, some 200 */
	g_test_message ("%u deer without wolves, %u with", left[0], left[1]);
	g_assert_cmpuint (left[0] - left[1], >, 120);
	g_assert_cmpuint (left[0] - left[1], <, 260);
}

static void
expect (gboolean  done,
        GError  **error,
        gint      code)
{
	g_assert_false (done);
	g_assert_error (*error, LRG_LIFE_ERROR, code);
	g_clear_error (error);
}

static void
test_refused (void)
{
	const gdouble     at[3] = { 0.0, 0.0, 0.0 };
	g_autoptr(GError) error = NULL;
	LrgEcologyRegion  region;
	LrgEcologyRegion  good;
	World             w;

	make (&w, 1, 1000.0, 31);
	lrg_ecology_region_init (&good, "wood", at, 500.0);
	g_assert_cmpfloat (good.most, >, 0.0);
	region = good;
	region.name = "meadow-0";
	expect (lrg_ecology_add_region (w.land, &region, &error), &error, LRG_LIFE_ERROR_NAME);
	region.name = "";
	expect (lrg_ecology_add_region (w.land, &region, &error), &error, LRG_LIFE_ERROR_NAME);
	region = good;
	region.radius = 0.0;
	expect (lrg_ecology_add_region (w.land, &region, &error), &error, LRG_LIFE_ERROR_VALUE);
	region = good;
	region.amount = 2.0 * region.most;
	expect (lrg_ecology_add_region (w.land, &region, &error), &error, LRG_LIFE_ERROR_VALUE);
	region = good;
	region.grows = NAN;
	expect (lrg_ecology_add_region (w.land, &region, &error), &error, LRG_LIFE_ERROR_VALUE);
	region = good;
	region.position[0] = INFINITY;
	expect (lrg_ecology_add_region (w.land, &region, &error), &error, LRG_LIFE_ERROR_VALUE);
	g_assert_cmpuint (lrg_ecology_get_n_regions (w.land), ==, 1);
	expect (lrg_ecology_set_animals (w.land, "nowhere", "deer", 1, &error), &error, LRG_LIFE_ERROR_NAME);
	expect (lrg_ecology_set_animals (w.land, "meadow-0", "unicorn", 1, &error), &error, LRG_LIFE_ERROR_SPECIES);
	expect (lrg_ecology_set_animals (w.land, "meadow-0", "deer", LRG_ECOLOGY_MOST + 1, &error), &error, LRG_LIFE_ERROR_VALUE);
	g_assert_cmpuint (lrg_ecology_name_animal (w.land, "meadow-0", "wolf", "Akela", NULL), !=, 0);
	expect (lrg_ecology_set_animals (w.land, "meadow-0", "wolf", 0, &error), &error, LRG_LIFE_ERROR_VALUE);
	expect (lrg_ecology_name_animal (w.land, "meadow-0", "wolf", "Akela", &error) != 0, &error, LRG_LIFE_ERROR_NAME);
	expect (lrg_ecology_name_animal (w.land, "meadow-0", "unicorn", "Akela", &error) != 0, &error, LRG_LIFE_ERROR_SPECIES);
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", LRG_ECOLOGY_MOST, NULL));
	expect (lrg_ecology_name_animal (w.land, "meadow-0", "deer", "Bambi", &error) != 0, &error, LRG_LIFE_ERROR_FULL);
	g_assert_cmpuint (lrg_life_find (w.life, "Bambi"), ==, 0);
	g_assert_false (lrg_ecology_read_region (w.land, 1, &region));
	g_assert_false (lrg_ecology_is_near (w.land, "nowhere"));
	g_assert_null (lrg_ecology_find_region_of (w.land, 12345));
	drop (&w);
}

/* Who is away: takes no time, keeps its name, and can be taken out for good. */
static void
test_away (void)
{
	const gdouble  at[3] = { 5.0, 0.0, 5.0 };
	const gdouble  nowhere[3] = { NAN, 0.0, 0.0 };
	LrgLifeReading now;
	World          w;
	guint          tom;
	guint          ann;

	make (&w, 1, 1000.0, 37);
	tom = lrg_life_add (w.life, "deer", "Tom", at, NULL);
	ann = lrg_life_add (w.life, "deer", "Ann", at, NULL);
	g_assert_true (lrg_life_change_opinion (w.life, ann, tom, 0.8));
	g_assert_true (lrg_life_send_away (w.life, tom));
	g_assert_false (lrg_life_send_away (w.life, tom));
	g_assert_false (lrg_life_read (w.life, tom, &now));
	/* others think of it still, and its name is taken */
	g_assert_cmpfloat (lrg_life_get_opinion (w.life, ann, tom), ==, 0.8);
	g_assert_cmpuint (lrg_life_add (w.life, "deer", "Tom", at, NULL), ==, 0);
	g_assert_false (lrg_life_call_back (w.life, tom, nowhere));
	g_assert_false (lrg_life_call_back (w.life, ann, at));
	lrg_world_clock_skip (w.clock, 400.0 * 86400.0);
	g_assert_true (lrg_life_call_back (w.life, tom, at));
	g_assert_false (lrg_life_is_away (w.life, tom));
	g_assert_true (lrg_life_read (w.life, tom, &now));
	g_assert_true (now.alive);
	g_assert_cmpfloat (now.unfed, <, 8.0);
	g_assert_cmpfloat (now.position[0], ==, 5.0);
	lrg_life_step (w.life, 0.05);
	/* a dead one goes nowhere */
	lrg_life_hurt (w.life, ann, 1.0, "shot", 0, NULL);
	g_assert_false (lrg_life_send_away (w.life, ann));
	g_assert_true (lrg_life_send_away (w.life, tom));
	g_assert_true (lrg_life_remove (w.life, tom));
	g_assert_false (lrg_life_is_away (w.life, tom));
	g_assert_cmpuint (lrg_life_find (w.life, "Tom"), ==, 0);
	drop (&w);
}

static GBytes *
save (World *w)
{
	g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w->life), state);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w->land), state);
	return lrg_state_buffer_to_bytes (state);
}

static void
test_saved (void)
{
	World             a;
	World             b;
	World             other;
	g_autoptr(GBytes) whole = NULL;
	gdouble           at[3] = { 0.0, 1.7, 0.0 };
	gsize             size;
	gsize             cut;
	guint             i;

	make (&a, 2, 800.0, 41);
	make (&b, 2, 800.0, 41);
	lrg_world_clock_set_day_length (a.clock, 20.0);
	lrg_world_clock_set_day_length (b.clock, 20.0);
	g_assert_true (lrg_ecology_set_animals (a.land, "meadow-0", "deer", 40, NULL));
	g_assert_true (lrg_ecology_set_animals (a.land, "meadow-3", "deer", 60, NULL));
	g_assert_true (lrg_ecology_set_animals (a.land, "meadow-2", "wolf", 3, NULL));
	g_assert_cmpuint (lrg_ecology_name_animal (a.land, "meadow-2", "wolf", "Akela", NULL), !=, 0);
	for (i = 0; i < 30; i++)
	{
		g_autoptr(GBytes)         had = save (&a);
		g_autoptr(GBytes)         one = NULL;
		g_autoptr(GBytes)         two = NULL;
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new_from_data (g_bytes_get_data (had, NULL), g_bytes_get_size (had));
		guint                     k;

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.life), state, NULL));
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.land), state, NULL));
		/* a player who comes and goes */
		at[0] = i % 10 < 5 ? 0.0 : 9000.0;
		lrg_life_set_eyes (a.life, at, 3);
		lrg_life_set_eyes (b.life, at, 3);
		for (k = 0; k < 40; k++)
		{
			lrg_life_step (a.life, 0.1);
			lrg_ecology_step (a.land);
			lrg_life_step (b.life, 0.1);
			lrg_ecology_step (b.land);
		}
		one = save (&a);
		two = save (&b);
		g_assert_true (g_bytes_equal (one, two));
	}
	{
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.land), state);
		whole = lrg_state_buffer_to_bytes (state);
	}
	size = g_bytes_get_size (whole);
	for (cut = 0; cut < size; cut++)
	{
		g_autoptr(LrgStateBuffer) part = lrg_state_buffer_new_from_data (g_bytes_get_data (whole, NULL), cut);
		g_autoptr(LrgStateBuffer) after = lrg_state_buffer_new ();
		g_autoptr(GBytes)         is = NULL;
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (a.land), part, &error));
		g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.land), after);
		is = lrg_state_buffer_to_bytes (after);
		g_assert_true (g_bytes_equal (is, whole));
	}
	/* another land */
	make (&other, 3, 800.0, 41);
	{
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new_from_data (g_bytes_get_data (whole, NULL), size);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.land), state, NULL));
	}
	drop (&other);
	drop (&a);
	drop (&b);
}

/* A region goes with all in it, those near a player, asleep and only counted; the others
 * go on. */
static void
test_remove (void)
{
	static const gdouble player[3] = { 0.0, 0.0, 0.0 };
	World                w;

	make (&w, 2, 1000.0, 4);
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 30, NULL));
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-3", "deer", 20, NULL));
	g_assert_cmpuint (lrg_ecology_name_animal (w.land, "meadow-0", "deer", "Bambi", NULL), !=, 0);
	lrg_ecology_set_most_near (w.land, 10);
	lrg_life_set_eyes (w.life, player, 3);
	lrg_ecology_step (w.land);
	g_assert_cmpuint (lrg_life_count (w.life, NULL), ==, 10);
	g_assert_false (lrg_ecology_remove_region (w.land, "nowhere"));
	g_assert_true (lrg_ecology_remove_region (w.land, "meadow-0"));
	g_assert_false (lrg_ecology_remove_region (w.land, "meadow-0"));
	lrg_ecology_step (w.land);
	g_assert_cmpuint (lrg_ecology_get_n_regions (w.land), ==, 3);
	g_assert_cmpuint (w.vanished, >=, 10);
	g_assert_cmpuint (lrg_life_find (w.life, "Bambi"), ==, 0);
	g_assert_cmpuint (lrg_life_find_place (w.life, "meadow-0"), ==, 0);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, NULL), ==, 20);
	wait_days (&w, 400.0);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, NULL), >, 0);
	drop (&w);
}

/* One that the game sends off from beside a player: whatever the counted ones do meanwhile,
 * the books stay right, and it is of its region when it comes back. */
static void
test_sent_off (void)
{
	const gdouble player[3] = { 0.0, 0.0, 0.0 };
	const gdouble far[3] = { 90000.0, 0.0, 0.0 };
	World         w;
	guint         id;
	guint         i;

	make (&w, 2, 500.0, 5);
	g_assert_cmpuint (lrg_ecology_name_animal (w.land, "meadow-0", "deer", "Bambi", NULL), !=, 0);
	lrg_life_set_eyes (w.life, player, 3);
	lrg_ecology_step (w.land);
	id = lrg_life_find (w.life, "Bambi");
	g_assert_cmpuint (id, !=, 0);
	g_assert_true (lrg_life_send_away (w.life, id));
	lrg_life_set_eyes (w.life, far, 3);
	for (i = 0; i < 400; i++)
	{
		g_autoptr(GBytes)         state = NULL;
		g_autoptr(LrgStateBuffer) buffer = NULL;
		g_autoptr(GError)         error = NULL;

		wait_days (&w, 1.0);
		g_assert_cmpuint (lrg_ecology_count (w.land, "meadow-0", "deer"), ==, 1);
		state = save (&w);
		buffer = lrg_state_buffer_new_from_bytes (state);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w.life), buffer, &error));
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w.land), buffer, &error));
		g_assert_no_error (error);
	}
	g_assert_true (lrg_life_remove (w.life, id));
	lrg_ecology_step (w.land);
	lrg_ecology_step (w.land);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, "deer"), ==, 0);
	drop (&w);
}

/* Years that pass at once beside a herd take as many as years do. */
static void
test_old_beside (void)
{
	const gdouble player[3] = { 0.0, 0.0, 0.0 };
	World         w;
	guint         i;
	guint         died = 0;

	make (&w, 1, 1000.0, 9);
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "deer", 40, NULL));
	lrg_life_set_eyes (w.life, player, 3);
	lrg_ecology_step (w.land);
	g_assert_cmpuint (lrg_life_count (w.life, "deer"), ==, 40);
	lrg_world_clock_skip (w.clock, 600.0 * 86400.0);
	lrg_ecology_step (w.land);
	{
		g_autoptr(GArray) ids = lrg_life_list (w.life);

		for (i = 0; i < ids->len; i++)
		{
			LrgLifeReading now;

			g_assert_true (lrg_life_read (w.life, g_array_index (ids, guint, i), &now));
			died += now.alive ? 0 : 1;
		}
	}
	/* a deer lives for some twelve years: with 40 that is five in 600 days */
	g_assert_cmpuint (died, >, 2);
	drop (&w);
}

/* A herd that is starving when it is counted is starving when it is met, and the other way
 * round. */
static void
test_hunger_along (void)
{
	const gdouble  player[3] = { 0.0, 0.0, 0.0 };
	const gdouble  far[3] = { 90000.0, 0.0, 0.0 };
	LrgLifeReading now;
	World          w;
	guint          i;

	make (&w, 1, 1000.0, 11);
	g_assert_true (lrg_ecology_set_animals (w.land, "meadow-0", "wolf", 4, NULL));
	/* nothing to hunt; small game keeps half of it off */
	lrg_ecology_set_hunted_share (w.land, 1.0);
	lrg_life_set_eyes (w.life, far, 3);
	wait_days (&w, 6.0);
	lrg_life_set_eyes (w.life, player, 3);
	lrg_ecology_step (w.land);
	{
		g_autoptr(GArray) ids = lrg_life_list (w.life);

		g_assert_cmpuint (ids->len, >, 0);
		for (i = 0; i < ids->len; i++)
		{
			g_assert_true (lrg_life_read (w.life, g_array_index (ids, guint, i), &now));
			g_assert_cmpfloat (now.unfed, >, 72.0);
			g_assert_true (lrg_life_set_need (w.life, g_array_index (ids, guint, i), LRG_LIFE_NEED_FOOD, 0.0));
		}
	}
	/* fed they go, and are counted as fed: another six days harm nobody */
	wait_days (&w, 1.0);
	lrg_life_set_eyes (w.life, far, 3);
	lrg_ecology_step (w.land);
	i = lrg_ecology_count (w.land, NULL, "wolf");
	g_assert_cmpuint (i, >, 0);
	wait_days (&w, 5.0);
	g_assert_cmpuint (lrg_ecology_count (w.land, NULL, "wolf"), ==, i);
	drop (&w);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ecology/century", test_century);
	g_test_add_func ("/ecology/nothing", test_nothing);
	g_test_add_func ("/ecology/jump", test_jump);
	g_test_add_func ("/ecology/near-and-far", test_near_and_far);
	g_test_add_func ("/ecology/reach", test_reach);
	g_test_add_func ("/ecology/same-as-creatures", test_same_as_creatures);
	g_test_add_func ("/ecology/starve", test_starve);
	g_test_add_func ("/ecology/moves", test_moves);
	g_test_add_func ("/ecology/hunters", test_hunters);
	g_test_add_func ("/ecology/refused", test_refused);
	g_test_add_func ("/ecology/remove", test_remove);
	g_test_add_func ("/ecology/away", test_away);
	g_test_add_func ("/ecology/saved", test_saved);
	g_test_add_func ("/ecology/sent-off", test_sent_off);
	g_test_add_func ("/ecology/old-beside", test_old_beside);
	g_test_add_func ("/ecology/hunger-along", test_hunger_along);
	return g_test_run ();
}
