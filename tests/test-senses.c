/* test-senses.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a creature notices, held against the laws that docs/modules/life/senses.org states,
 * written down here a second time and in the plainest way.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define DT      (1.0 / 60.0)
#define ANIMALS 1000

/* A watcher that stands at the middle and looks along -Z, and minds all that it is shown. */
typedef struct
{
	LrgLife    *life;
	LrgSpecies *species;
	guint       id;
	gdouble     wall;      /* how far along X a wall is, 0 for none */
} Watcher;

static gdouble
look_at_wall (const gdouble *from,
              const gdouble *way,
              gdouble        far,
              gpointer       user_data)
{
	const Watcher *w = user_data;
	gdouble        there;

	if (w->wall == 0.0 || way[0] == 0.0)
		return far;
	there = (w->wall - from[0]) / way[0];
	return there > 0.0 && there < far ? there : far;
}

static void
stand (Watcher *w,
       guint    steps)
{
	static const gdouble middle[3] = { 0.0, 0.0, 0.0 };
	static const gdouble ahead[3] = { 0.0, 0.0, -1.0 };
	guint                i;

	for (i = 0; i < steps; i++)
	{
		lrg_life_put (w->life, w->id, middle, NULL, ahead);
		lrg_life_step (w->life, DT);
	}
}

static void
watcher_init (Watcher *w,
              gdouble  hour,
              gdouble  wind,
              gdouble  field)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   outdoors = NULL;
	static const gdouble     middle[3] = { 0.0, 0.0, 0.0 };

	memset (w, 0, sizeof *w);
	g_assert_true (lrg_world_clock_set_date (clock, 2026, 6, 15, hour));
	lrg_world_clock_set_day_length (clock, 86400.0);
	outdoors = lrg_outdoors_new (clock);
	lrg_outdoors_set_wind (outdoors, 0.0, wind);
	w->life = lrg_life_new (outdoors);
	lrg_life_set_look (w->life, look_at_wall, w, NULL);
	w->species = lrg_species_new ("deer");
	g_assert_true (lrg_species_set_number (w->species, "field", field, NULL));
	/* not so much that it thinks at once, which is when what it noticed begins to fade */
	lrg_species_set_fear (w->species, "thing", 0.1);
	lrg_species_set_fear (w->species, "wolf", 1.0);
	g_assert_true (lrg_life_add_species (w->life, w->species, NULL));
	w->id = lrg_life_add (w->life, "deer", NULL, middle, NULL);
	g_assert_cmpuint (w->id, !=, 0);
	/* it knows what the weather is like only after its first thought */
	stand (w, 2);
}

static void
watcher_clear (Watcher *w)
{
	g_clear_object (&w->life);
	g_clear_object (&w->species);
}

/* How sure it is of the "thing", 0 when it did not notice it; and by which sense. */
static gdouble
notices (Watcher      *w,
         LrgLifeSense *out_how)
{
	LrgLifePercept what[16];
	const guint    n = lrg_life_get_percepts (w->life, w->id, what, G_N_ELEMENTS (what));
	guint          i;

	for (i = 0; i < n; i++)
		if (g_str_equal (what[i].kind, "thing"))
		{
			if (out_how != NULL)
				*out_how = what[i].how;
			return what[i].certainty;
		}
	return 0.0;
}

static gdouble
measure (const gdouble *a,
         const gdouble *b)
{
	return sqrt ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* ==========================================================================
 * A second opinion
 * ========================================================================== */

/* Sight, as the page has it: a flash of @size by day or at night. */
static gdouble
expect_sight (const gdouble *at,
              gdouble        size,
              gdouble        field,
              gboolean       night,
              gdouble        wall)
{
	const gdouble eyes[3] = { 0.0, 1.2, 0.0 };
	const gdouble far = measure (at, eyes);
	const gdouble reach = 400.0 * MIN (size / 1.6, 10.0) * (night ? 0.4 : 1.0);
	const gdouble off = acos (CLAMP (-at[2] / far, -1.0, 1.0)) * 180.0 / G_PI;

	if (far >= reach || (far > 2.0 && off > field / 2.0) || (wall > 0.0 && at[0] > wall))
		return 0.0;
	return CLAMP (2.0 * (1.0 - far / reach), 0.05, 1.0);
}

static void
test_sight_random (void)
{
	const guint32    seed = (guint32) g_test_rand_int ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	guint            seen = 0;
	guint            i;

	g_test_message ("seed %u", seed);
	for (i = 0; i < ANIMALS; i++)
	{
		const gboolean night = g_rand_boolean (rand);
		const gdouble  field = g_rand_double_range (rand, 60.0, 359.0);
		const gdouble  size = g_rand_double_range (rand, 0.1, 6.0);
		const gdouble  far = g_rand_double_range (rand, 0.5, 900.0);
		const gdouble  round = g_rand_double_range (rand, 0.0, 2.0 * G_PI);
		const gdouble  at[3] = { far * sin (round), 1.0, far * cos (round) };
		gdouble        expected;
		gdouble        found;
		Watcher        w;

		watcher_init (&w, night ? 0.0 : 12.0, 0.0, field);
		w.wall = g_rand_boolean (rand) ? g_rand_double_range (rand, 1.0, 300.0) : 0.0;
		lrg_life_show (w.life, "thing", at, size);
		stand (&w, 1);
		found = notices (&w, NULL);
		expected = expect_sight (at, size, field, night, w.wall);
		if (fabs (found - expected) > 1e-6)
			g_error ("%s, field %.1f, size %.2f at %.2f %.2f, wall %.1f: %.6f and not %.6f", night ? "night" : "day", field, size, at[0], at[2], w.wall, found, expected);
		seen += found > 0.0;
		watcher_clear (&w);
	}
	g_test_message ("%u of %u seen", seen, ANIMALS);
	g_assert_cmpuint (seen, >, ANIMALS / 10);
	g_assert_cmpuint (seen, <, ANIMALS * 9 / 10);
}

/* Hearing: 6 dB for each doubling and 0.005 dB/m, a wall 25 dB, and what is 10 dB below the
 * din is not heard. */
static void
test_hearing_random (void)
{
	const guint32    seed = (guint32) g_test_rand_int ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	guint            heard = 0;
	guint            i;

	g_test_message ("seed %u", seed);
	for (i = 0; i < ANIMALS; i++)
	{
		const gdouble eyes[3] = { 0.0, 1.2, 0.0 };
		const gdouble wind = g_rand_double_range (rand, 0.0, 15.0);
		const gdouble loud = g_rand_double_range (rand, 20.0, 110.0);
		const gdouble far = g_rand_double_range (rand, 1.5, 1500.0);
		const gdouble round = g_rand_double_range (rand, 0.0, 2.0 * G_PI);
		const gdouble at[3] = { far * sin (round), 1.0, far * cos (round) };
		const gdouble d = measure (at, eyes);
		LrgConditions there;
		gdouble       needs;
		gdouble       level;
		gdouble       expected;
		gdouble       found;
		Watcher       w;

		watcher_init (&w, 12.0, wind, 300.0);
		w.wall = g_rand_boolean (rand) ? g_rand_double_range (rand, 1.0, 300.0) : 0.0;
		/* what the wind is where its body is; that it is right is for test-outdoors */
		lrg_outdoors_sample (lrg_life_get_outdoors (w.life), (const gdouble[3]) { 0.0, 0.7 * 1.2, 0.0 }, 0.7 * 1.2, &there);
		needs = MAX (5.0, 20.0 + 45.0 * log10 (1.0 + hypot (there.wind[0], there.wind[2]) / 3.0) - 10.0);
		level = loud - 20.0 * log10 (d) - 0.005 * d - (w.wall > 0.0 && at[0] > w.wall ? 25.0 : 0.0);
		expected = level > needs ? CLAMP ((level - needs) / 20.0, 0.05, 0.9) : 0.0;
		lrg_life_make_noise (w.life, "thing", 0, at, loud);
		stand (&w, 1);
		found = notices (&w, NULL);
		if (fabs (found - expected) > 1e-6)
			g_error ("wind %.2f, %.1f dB at %.2f %.2f, wall %.1f: %.6f and not %.6f", wind, loud, at[0], at[2], w.wall, found, expected);
		heard += found > 0.0;
		watcher_clear (&w);
	}
	g_test_message ("%u of %u heard", heard, ANIMALS);
	g_assert_cmpuint (heard, >, ANIMALS / 10);
	g_assert_cmpuint (heard, <, ANIMALS * 9 / 10);
}

/* ==========================================================================
 * One at a time
 * ========================================================================== */

/* Just inside of the edge it is seen and just outside not, on both sides; and what is
 * beside it is noticed all the same. */
static void
test_field (void)
{
	static const struct { gdouble degrees; gdouble far; gboolean seen; } cases[] = {
		{ 59.5, 30.0, TRUE }, { 60.5, 30.0, FALSE }, { -59.5, 30.0, TRUE }, { -60.5, 30.0, FALSE },
		{ 180.0, 30.0, FALSE }, { 180.0, 1.5, TRUE }, { 0.0, 390.0, TRUE }, { 0.0, 401.0, FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		const gdouble a = cases[i].degrees * G_PI / 180.0;
		const gdouble at[3] = { cases[i].far * sin (a), 1.2, -cases[i].far * cos (a) };
		Watcher       w;

		watcher_init (&w, 12.0, 0.0, 120.0);
		lrg_life_show (w.life, "thing", at, 1.6);
		stand (&w, 1);
		g_assert_cmpint (notices (&w, NULL) > 0.0, ==, cases[i].seen);
		watcher_clear (&w);
	}
}

static gdouble
shine (const gdouble *at,
       gpointer       user_data)
{
	(void) user_data;
	return at[0] > 0.0 ? 1.0 : 0.0;
}

/* At night it is lost at 200 m, and in the light of a lamp it is not. */
static void
test_light (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		const gdouble at[3] = { i == 0 ? -10.0 : 10.0, 1.2, -200.0 };
		Watcher       w;

		watcher_init (&w, 0.0, 0.0, 300.0);
		lrg_life_set_light (w.life, shine, NULL, NULL);
		lrg_life_show (w.life, "thing", at, 1.6);
		stand (&w, 1);
		g_assert_cmpint (notices (&w, NULL) > 0.0, ==, i == 1);
		watcher_clear (&w);
	}
}

/* A closed door hides from eyes and muffles steps; open, it does neither. */
static void
test_door (void)
{
	static const gdouble at[3] = { 10.0, 1.2, -10.0 };
	LrgLifeSense         how = LRG_LIFE_SENSE_NONE;
	gdouble              shut;
	Watcher              w;

	watcher_init (&w, 12.0, 0.0, 300.0);
	w.wall = 5.0;
	lrg_life_show (w.life, "thing", at, 1.6);
	lrg_life_make_noise (w.life, "thing", 0, at, 65.0);
	stand (&w, 1);
	shut = notices (&w, &how);
	g_assert_cmpfloat (shut, >, 0.0);
	g_assert_cmpint (how, ==, LRG_LIFE_SENSE_HEARING);
	watcher_clear (&w);
	watcher_init (&w, 12.0, 0.0, 300.0);
	lrg_life_show (w.life, "thing", at, 1.6);
	lrg_life_make_noise (w.life, "thing", 0, at, 65.0);
	stand (&w, 1);
	g_assert_cmpfloat (notices (&w, &how), >, shut);
	g_assert_cmpint (how, ==, LRG_LIFE_SENSE_SIGHT | LRG_LIFE_SENSE_HEARING);
	watcher_clear (&w);
}

/* A step that is heard in still air is lost in a storm. */
static void
test_storm (void)
{
	static const gdouble at[3] = { 0.0, 0.5, 20.0 };
	guint                i;

	for (i = 0; i < 2; i++)
	{
		Watcher w;

		watcher_init (&w, 12.0, i == 0 ? 0.0 : 20.0, 200.0);
		lrg_life_make_noise (w.life, "thing", 0, at, 45.0);
		stand (&w, 1);
		g_assert_cmpint (notices (&w, NULL) > 0.0, ==, i == 0);
		watcher_clear (&w);
	}
}

/* What it noticed is half gone after 12 s, and forgotten in the end. */
static void
test_fades (void)
{
	static const gdouble at[3] = { 0.0, 1.2, -50.0 };
	gdouble              first;
	Watcher              w;

	watcher_init (&w, 12.0, 0.0, 300.0);
	lrg_life_show (w.life, "thing", at, 1.6);
	stand (&w, 1);
	first = notices (&w, NULL);
	stand (&w, 12 * 60);
	g_assert_cmpfloat_with_epsilon (notices (&w, NULL), 0.5 * first, 0.02);
	stand (&w, 80 * 60);
	g_assert_cmpfloat (notices (&w, NULL), ==, 0.0);
	watcher_clear (&w);
}

/* Something that is taken away while it is being heard is remembered where it was, and what
 * it was is still a word. */
static void
test_removed (void)
{
	static const gdouble at[3] = { 0.0, 0.5, 30.0 };
	LrgLifeSense         how = LRG_LIFE_SENSE_NONE;
	guint                thing;
	Watcher              w;

	watcher_init (&w, 12.0, 0.0, 120.0);
	thing = lrg_life_set_thing (w.life, 0, "thing", at, 1.0, 80.0, 0.0);
	stand (&w, 30);
	g_assert_cmpfloat (notices (&w, &how), >, 0.0);
	g_assert_true ((how & LRG_LIFE_SENSE_HEARING) != 0);
	lrg_life_remove_thing (w.life, thing);
	stand (&w, 60);
	g_assert_cmpfloat (notices (&w, &how), >, 0.0);
	g_assert_cmpint (how, ==, LRG_LIFE_SENSE_NONE);
	watcher_clear (&w);
}

/* It has room for sixteen things.  In whatever order they come, those that it fears are
 * the ones that stay. */
static void
test_order (void)
{
	guint turn;

	for (turn = 0; turn < 24; turn++)
	{
		LrgLifePercept what[32];
		gdouble        wolves = 0;
		guint          n;
		guint          i;
		Watcher        w;

		watcher_init (&w, 12.0, 0.0, 359.0);
		g_clear_object (&w.life);
		{
			static const gdouble     middle[3] = { 0.0, 0.0, 0.0 };
			g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
			g_autoptr(LrgOutdoors)   outdoors = lrg_outdoors_new (clock);

			g_assert_true (lrg_world_clock_set_date (clock, 2026, 6, 15, 12.0));
			w.life = lrg_life_new (outdoors);
			g_assert_true (lrg_life_add_species (w.life, w.species, NULL));
			w.id = lrg_life_add (w.life, "deer", NULL, middle, NULL);
			stand (&w, 2);
		}
		/* 20 things and 4 wolves, begun with another one each time */
		for (i = 0; i < 24; i++)
		{
			const guint   which = (i + turn) % 24;
			const gdouble a = 2.0 * G_PI * (which + 0.5) / 24.0;
			const gdouble at[3] = { 40.0 * sin (a), 1.0, 40.0 * cos (a) };

			(void) lrg_life_set_thing (w.life, 0, which % 6 == 0 ? "wolf" : "thing", at, 1.6, 0.0, 0.0);
		}
		stand (&w, 30);
		n = lrg_life_get_percepts (w.life, w.id, what, G_N_ELEMENTS (what));
		g_assert_cmpuint (n, ==, 16);
		for (i = 0; i < n; i++)
			wolves += g_str_equal (what[i].kind, "wolf");
		g_assert_cmpfloat (wolves, ==, 4.0);
		watcher_clear (&w);
	}
}

/* The wind takes the scent of a wolf to it or away from it. */
static void
test_smell (void)
{
	static const gdouble at[3] = { 0.0, 0.5, 60.0 };
	guint                i;

	for (i = 0; i < 2; i++)
	{
		LrgLifeSense how = LRG_LIFE_SENSE_NONE;
		Watcher      w;

		/* the thing is behind it, and the wind blows along Z */
		watcher_init (&w, 12.0, i == 0 ? -3.0 : 3.0, 120.0);
		(void) lrg_life_set_thing (w.life, 0, "thing", at, 1.6, 0.0, 1.0);
		stand (&w, 90 * 60);
		g_assert_cmpint (notices (&w, &how) > 0.0, ==, i == 0);
		if (i == 0)
			g_assert_cmpint (how & (LRG_LIFE_SENSE_SIGHT | LRG_LIFE_SENSE_HEARING), ==, 0);
		watcher_clear (&w);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/senses/sight/random", test_sight_random);
	g_test_add_func ("/senses/hearing/random", test_hearing_random);
	g_test_add_func ("/senses/field", test_field);
	g_test_add_func ("/senses/light", test_light);
	g_test_add_func ("/senses/door", test_door);
	g_test_add_func ("/senses/storm", test_storm);
	g_test_add_func ("/senses/fades", test_fades);
	g_test_add_func ("/senses/removed", test_removed);
	g_test_add_func ("/senses/order", test_order);
	g_test_add_func ("/senses/smell", test_smell);
	return g_test_run ();
}
