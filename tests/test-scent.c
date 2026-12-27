/* test-scent.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <math.h>

#include "lrg-physics-check.h"

#define DEER 1u
#define WOLF 2u

static void
blow (const gdouble *point,
      gdouble       *out,
      gpointer       user_data)
{
	const gdouble *wind = user_data;

	(void) point;
	out[0] = wind[0];
	out[1] = 0.0;
	out[2] = wind[1];
}

/* A wall in the plane x = 20 from z = -50 to 50, with a door from -1 to 1. */
typedef struct
{
	gboolean open;
	gboolean freed;
} Wall;

static gdouble
look (const gdouble *from,
      const gdouble *way,
      gdouble        far,
      gpointer       user_data)
{
	const Wall *wall = user_data;
	gdouble     t;
	gdouble     z;

	if (fabs (way[0]) < 1e-12)
		return far;
	t = (20.0 - from[0]) / way[0];
	z = from[2] + t * way[2];
	if (t < 0.0 || t >= far || fabs (z) > 50.0 || (wall->open && fabs (z) < 1.0))
		return far;
	return t;
}

static void
freed (gpointer user_data)
{
	((Wall *) user_data)->freed = TRUE;
}

/* A source that smells on and on, in a steady wind, is the plume of the textbooks. */
static void
test_plume (void)
{
	static const gdouble     places[][2] = { { 100.0, 0.0 }, { 100.0, 8.0 }, { 300.0, 0.0 }, { 300.0, 25.0 }, { 800.0, 0.0 } };
	static gdouble           wind[2] = { 4.0, 0.0 };
	const gdouble            here[3] = { 0.0, 0.0, 0.0 };
	g_autoptr(LrgScentField) field = lrg_scent_field_new ();
	LrgScentTrace            trace;
	guint                    i;

	lrg_scent_field_set_wind_func (field, blow, wind, NULL);
	for (i = 0; i < 300; i++)
	{
		lrg_scent_field_emit (field, DEER, 7, here, 0.0, 1.0);
		lrg_scent_field_step (field, 0.0, 1.0, 1.0);
	}
	for (i = 0; i < G_N_ELEMENTS (places); i++)
	{
		const gdouble x = places[i][0];
		const gdouble y = places[i][1];
		const gdouble at[3] = { x, 0.0, y };
		/* Briggs for open country, stability D */
		const gdouble side = 0.08 * x / sqrt (1.0 + 0.0001 * x);
		const gdouble up = 0.06 * x / sqrt (1.0 + 0.0015 * x);
		const gdouble want = exp (-y * y / (2.0 * side * side)) / (G_PI * side * up * wind[0]);

		g_assert_true (lrg_scent_field_smell (field, DEER, 0, at, 0.0, &trace));
		physics_check ("life", physics_words ("scent %.0f m downwind and %.0f m aside", x, y), "Gaussian plume, widths of Briggs in Gifford 1976", "1e-6/m3",
		               want * 1e6, trace.strength * 1e6, 0.2 * want * 1e6);
		g_assert_cmpuint (trace.source, ==, 7);
		/* against the wind is where it comes from */
		g_assert_cmpfloat (trace.toward[0], <, -0.99);
		g_assert_cmpfloat_with_epsilon (trace.age, x / wind[0], 25.0);
	}
}

static void
test_wind (void)
{
	static gdouble           wind[2] = { 3.0, 0.0 };
	const gdouble            here[3] = { 0.0, 0.0, 0.0 };
	const gdouble            downwind[3] = { 60.0, 0.0, 0.0 };
	const gdouble            upwind[3] = { -60.0, 0.0, 0.0 };
	const gdouble            near[3] = { 2.0, 0.0, 0.0 };
	g_autoptr(LrgScentField) field = lrg_scent_field_new ();
	LrgScentTrace            trace;
	guint                    i;

	lrg_scent_field_set_wind_func (field, blow, wind, NULL);
	for (i = 0; i < 60; i++)
	{
		lrg_scent_field_emit (field, WOLF, 3, here, 0.5, 1.0);
		lrg_scent_field_step (field, 0.0, 1.0, 1.0);
	}
	g_assert_true (lrg_scent_field_smell (field, WOLF, 0, downwind, 1.0, &trace));
	g_assert_false (lrg_scent_field_smell (field, WOLF, 0, upwind, 1.0, &trace));
	g_assert_cmpfloat (trace.strength, ==, 0.0);
	/* another smell, and one's own */
	g_assert_false (lrg_scent_field_smell (field, DEER, 0, downwind, 1.0, &trace));
	g_assert_false (lrg_scent_field_smell (field, WOLF, 3, downwind, 1.0, &trace));
	/* the wind turns */
	wind[0] = -3.0;
	for (i = 0; i < 60; i++)
	{
		lrg_scent_field_emit (field, WOLF, 3, here, 0.5, 1.0);
		lrg_scent_field_step (field, 0.0, 1.0, 1.0);
	}
	g_assert_true (lrg_scent_field_smell (field, WOLF, 0, upwind, 1.0, &trace));
	g_assert_cmpfloat (trace.toward[0], >, 0.9);
	/* in still air it hangs about, thicker toward where it comes from */
	lrg_scent_field_clear (field);
	wind[0] = 0.0;
	for (i = 0; i < 60; i++)
	{
		lrg_scent_field_emit (field, WOLF, 3, here, 0.5, 1.0);
		lrg_scent_field_step (field, 0.0, 1.0, 1.0);
	}
	g_assert_true (lrg_scent_field_smell (field, WOLF, 0, near, 1.0, &trace));
	g_assert_cmpfloat (trace.toward[0], <, -0.9);
}

static void
test_mass (void)
{
	static gdouble           wind[2] = { 2.0, 1.0 };
	const gdouble            here[3] = { 0.0, 0.0, 0.0 };
	const gdouble            nowhere[3] = { NAN, 0.0, 0.0 };
	g_autoptr(LrgScentField) field = lrg_scent_field_new ();
	gdouble                  mass;
	guint                    puffs;
	guint                    marks;
	guint                    i;

	lrg_scent_field_set_wind_func (field, blow, wind, NULL);
	for (i = 0; i < 10; i++)
		lrg_scent_field_emit (field, DEER, 1, here, 1.0, 2.0);
	g_assert_cmpfloat_with_epsilon (lrg_scent_field_get_mass (field, DEER), 20.0, 1e-12);
	g_assert_cmpfloat (lrg_scent_field_get_mass (field, WOLF), ==, 0.0);
	/* half an hour leaves a third of it, however that is cut up, and the wind takes none */
	for (i = 0; i < 1800; i++)
		lrg_scent_field_step (field, 0.0, 1.0, 1.0);
	mass = lrg_scent_field_get_mass (field, DEER);
	g_assert_cmpfloat_with_epsilon (mass, 20.0 * exp (-1.0), 1e-9);
	/* a shower of two millimetres again */
	lrg_scent_field_step (field, 2e-3 / 60.0, 60.0, 60.0);
	g_assert_cmpfloat_with_epsilon (lrg_scent_field_get_mass (field, DEER), mass * exp (-1.0 - 60.0 / 1800.0), 1e-9);
	/* and some time later nothing is left to carry about */
	for (i = 0; i < 10; i++)
		lrg_scent_field_step (field, 0.0, 3600.0, 3600.0);
	lrg_scent_field_get_counts (field, &puffs, NULL);
	g_assert_cmpuint (puffs, ==, 0);
	/* what is none is not taken */
	lrg_scent_field_emit (field, DEER, 1, nowhere, 1.0, 1.0);
	lrg_scent_field_emit (field, DEER, 1, here, 1.0, NAN);
	lrg_scent_field_emit (field, DEER, 1, here, 1.0, -1.0);
	lrg_scent_field_mark (field, DEER, 1, nowhere, 1.0);
	lrg_scent_field_mark (field, DEER, 1, here, 0.0);
	lrg_scent_field_get_counts (field, &puffs, &marks);
	g_assert_cmpuint (puffs + marks, ==, 0);
}

static void
test_door (void)
{
	static gdouble wind[2] = { 2.0, 0.0 };
	const gdouble  here[3] = { 10.0, 0.0, 0.0 };
	const gdouble  before[3] = { 17.0, 0.0, 0.0 };
	const gdouble  beyond[3] = { 30.0, 0.0, 0.0 };
	Wall           wall = { FALSE, FALSE };
	guint          open;

	for (open = 0; open < 2; open++)
	{
		g_autoptr(LrgScentField) field = lrg_scent_field_new ();
		LrgScentTrace            trace;
		guint                    i;

		wall.open = open != 0;
		lrg_scent_field_set_wind_func (field, blow, wind, NULL);
		lrg_scent_field_set_look (field, look, &wall, freed);
		for (i = 0; i < 40; i++)
		{
			lrg_scent_field_emit (field, WOLF, 3, here, 0.5, 1.0);
			lrg_scent_field_step (field, 0.0, 1.0, 1.0);
		}
		g_assert_cmpint (lrg_scent_field_smell (field, WOLF, 0, beyond, 1.0, &trace), ==, wall.open);
		g_assert_true (lrg_scent_field_smell (field, WOLF, 0, before, 1.0, &trace));
	}
	g_assert_true (wall.freed);
}

static void
test_trail (void)
{
	g_autoptr(LrgScentField) field = lrg_scent_field_new ();
	LrgScentTrace            trace;
	gdouble                  at[3] = { 0.0, 0.0, 0.0 };
	guint                    n;
	guint                    i;

	/* a deer walks east and then north, another crossed its way later */
	for (i = 0; i < 50; i++)
	{
		at[0] = MIN (i, 25) * 2.0;
		at[2] = (i > 25 ? i - 25 : 0) * 2.0;
		lrg_scent_field_mark (field, DEER, 1, at, 1.0);
		lrg_scent_field_step (field, 0.0, 1.0, 1.0);
	}
	for (i = 0; i < 10; i++)
	{
		at[0] = 20.0;
		at[2] = -10.0 + i * 2.0;
		lrg_scent_field_mark (field, DEER, 2, at, 1.0);
		lrg_scent_field_step (field, 0.0, 1.0, 1.0);
	}
	/* who follows the one ends up where it is */
	at[0] = 1.0;
	at[2] = 0.5;
	for (i = 0; i < 200; i++)
	{
		if (!lrg_scent_field_track (field, DEER, 1, 0, at, 3.0, &trace))
			g_error ("lost at %g, %g", at[0], at[2]);
		g_assert_cmpuint (trace.source, ==, 1);
		at[0] += trace.toward[0];
		at[2] += trace.toward[2];
	}
	g_assert_cmpfloat_with_epsilon (at[0], 50.0, 3.0);
	g_assert_cmpfloat_with_epsilon (at[2], 48.0, 3.0);
	/* where both went the freshest is smelled, unless it is one's own */
	at[0] = 20.0;
	at[2] = 0.0;
	g_assert_true (lrg_scent_field_track (field, DEER, 0, 0, at, 3.0, &trace));
	g_assert_cmpuint (trace.source, ==, 2);
	g_assert_true (lrg_scent_field_track (field, DEER, 0, 2, at, 3.0, &trace));
	g_assert_cmpuint (trace.source, ==, 1);
	g_assert_false (lrg_scent_field_track (field, WOLF, 0, 0, at, 3.0, &trace));
	/* it is gone when it is forgotten, or in a night's rain */
	lrg_scent_field_forget (field, 2);
	g_assert_false (lrg_scent_field_track (field, DEER, 2, 0, at, 3.0, &trace));
	lrg_scent_field_step (field, 1e-5, 3600.0, 3600.0);
	lrg_scent_field_get_counts (field, NULL, &n);
	g_assert_cmpuint (n, ==, 0);
}

static void
test_most (void)
{
	g_autoptr(LrgScentField) field = lrg_scent_field_new ();
	const gdouble            here[3] = { 5.0, 0.0, 6.0 };
	gdouble                  point[3];
	gdouble                  width;
	gdouble                  mass;
	guint                    puffs, marks, channel, source;
	guint                    i;

	lrg_scent_field_set_most (field, 100, 50);
	for (i = 1; i <= 1000; i++)
	{
		lrg_scent_field_emit (field, DEER, i, here, 0.0, i);
		lrg_scent_field_mark (field, DEER, i, here, i);
		lrg_scent_field_get_counts (field, &puffs, &marks);
		g_assert_cmpuint (puffs, <=, 100);
		g_assert_cmpuint (marks, <=, 50);
	}
	/* the last ones are there */
	g_assert_true (lrg_scent_field_get_puff (field, puffs - 1, &channel, point, &width, &mass));
	g_assert_cmpuint (channel, ==, DEER);
	g_assert_cmpfloat (point[2], ==, 6.0);
	g_assert_cmpfloat (width, >, 0.0);
	g_assert_cmpfloat (mass, ==, 1000.0);
	g_assert_true (lrg_scent_field_get_mark (field, marks - 1, &channel, &source, point, &mass));
	g_assert_cmpuint (source, ==, 1000);
	g_assert_cmpfloat (point[0], ==, 5.0);
	g_assert_cmpfloat (mass, ==, 1000.0);
	g_assert_false (lrg_scent_field_get_puff (field, puffs, NULL, NULL, NULL, NULL));
	g_assert_false (lrg_scent_field_get_mark (field, marks, NULL, NULL, NULL, NULL));
	lrg_scent_field_set_most (field, 10, 5);
	lrg_scent_field_get_counts (field, &puffs, &marks);
	g_assert_cmpuint (puffs, ==, 10);
	g_assert_cmpuint (marks, ==, 5);
}

static void
wander (LrgScentField *field,
        GRand         *rand,
        guint          steps)
{
	guint i;

	for (i = 0; i < steps; i++)
	{
		const gdouble at[3] = { g_rand_double_range (rand, 0.0, 19.0), 0.0, g_rand_double_range (rand, -30.0, 30.0) };

		lrg_scent_field_emit (field, DEER + i % 2, 1 + i % 5, at, g_rand_double (rand), g_rand_double (rand));
		lrg_scent_field_mark (field, DEER + i % 2, 1 + i % 5, at, g_rand_double (rand));
		lrg_scent_field_step (field, i % 7 == 0 ? 1e-6 : 0.0, 0.5, 0.5);
	}
}

/* Saved at any moment and loaded, it goes on as if nothing had been. */
static void
test_saved (void)
{
	static gdouble            wind[2] = { 2.0, 0.7 };
	Wall                      wall = { TRUE, FALSE };
	g_autoptr(LrgScentField)  a = lrg_scent_field_new ();
	g_autoptr(LrgScentField)  b = lrg_scent_field_new ();
	g_autoptr(LrgScentField)  c = lrg_scent_field_new ();
	g_autoptr(LrgSaveContext) save = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) load = NULL;
	g_autoptr(GRand)          first = g_rand_new_with_seed (5);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	const guint8             *bytes;
	gsize                     size;
	guint                     round;
	guint64                   sum;

	lrg_scent_field_set_wind_func (a, blow, wind, NULL);
	lrg_scent_field_set_wind_func (b, blow, wind, NULL);
	lrg_scent_field_set_look (a, look, &wall, NULL);
	lrg_scent_field_set_look (b, look, &wall, NULL);
	for (round = 0; round < 20; round++)
	{
		g_autoptr(LrgStateBuffer) end = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) other = lrg_state_buffer_new ();
		g_autoptr(GRand)          second = NULL;

		wander (a, first, 10);
		second = g_rand_copy (first);
		lrg_state_buffer_reset (buffer);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), buffer);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), buffer, &error));
		g_assert_no_error (error);
		wander (a, first, 10);
		wander (b, second, 10);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), end);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (b), other);
		g_assert_cmpuint (lrg_state_buffer_checksum (end), ==, lrg_state_buffer_checksum (other));
	}
	lrg_state_buffer_reset (buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), buffer);
	sum = lrg_state_buffer_checksum (buffer);

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (a), save, &error));
	text = lrg_save_context_to_string (save, &error);
	g_assert_no_error (error);
	load = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (c), load, &error));
	g_assert_no_error (error);
	{
		g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (c), again);
		g_assert_cmpuint (lrg_state_buffer_checksum (again), ==, sum);
	}

	/* damaged it is refused whole, or what is taken is sane */
	bytes = lrg_state_buffer_get_data (buffer, &size);
	for (round = 0; round < 4000; round++)
	{
		g_autofree guint8        *bad = g_memdup2 (bytes, size);
		g_autoptr(LrgStateBuffer) is = NULL;
		gsize                     n = size;

		if (round % 2 == 0)
			n = (gsize) g_rand_int_range (first, 0, (gint32) size);
		else
			bad[g_rand_int_range (first, 0, round % 4 == 1 ? 12 : (gint32) size)] ^= (guint8) (1u << g_rand_int_range (first, 0, 8));
		is = lrg_state_buffer_new_from_data (bad, n);
		g_clear_error (&error);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), is, &error))
			g_assert_nonnull (error);
		wander (b, first, 1);
		g_assert_true (isfinite (lrg_scent_field_get_mass (b, DEER)));
	}
}

/* A yard: a floor at 0, a wall across x = @at that is @high, and a roof at 3 m from @roof
 * on. */
typedef struct
{
	gdouble at;
	gdouble high;
	gdouble roof;
} Yard;

static gdouble
look_in_yard (const gdouble *from,
              const gdouble *way,
              gdouble        far,
              gpointer       data)
{
	const Yard *yard = data;
	gdouble     found = far;

	/* on the floor is in it, as for a box of the physics */
	if (from[1] <= 0.0)
		return 0.0;
	if (way[1] < 0.0)
		found = MIN (found, -from[1] / way[1]);
	if (way[1] > 0.0 && from[1] < 3.0 && (3.0 - from[1]) / way[1] < found && from[0] + way[0] * (3.0 - from[1]) / way[1] > yard->roof)
		found = (3.0 - from[1]) / way[1];
	if (way[0] != 0.0)
	{
		const gdouble t = (yard->at - from[0]) / way[0];

		if (t >= 0.0 && t < found && from[1] + way[1] * t < yard->high)
			found = t;
	}
	return found;
}

/* Scent from the ground of a level: its floor is no wall.  A cloud goes over a low wall and
 * under no roof. */
static void
test_yard (void)
{
	static const struct { const gchar *what; Yard yard; gboolean smelled; } cases[] = {
		{ "a floor", { 1e6, 0.0, 1e6 }, TRUE },
		{ "a wall of 1.5 m", { 40.0, 1.5, 1e6 }, TRUE },
		{ "a wall of 100 m", { 40.0, 100.0, 1e6 }, FALSE },
		{ "a wall under a roof", { 40.0, 3.0, -1e6 }, FALSE },
		{ "a house behind the wall", { 40.0, 3.0, 40.0 }, FALSE }
	};
	const gdouble source[3] = { 0.0, 0.0, 0.0 };
	const gdouble nose[3] = { 60.0, 0.6, 0.0 };
	guint         i;
	guint         s;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgScentField) field = lrg_scent_field_new ();
		gdouble                  wind[3] = { 3.0, 0.0, 0.0 };
		Yard                     yard = cases[i].yard;
		LrgScentTrace            trace;

		lrg_scent_field_set_wind_func (field, blow, wind, NULL);
		lrg_scent_field_set_look (field, look_in_yard, &yard, NULL);
		for (s = 0; s < 60; s++)
		{
			lrg_scent_field_emit (field, 1, 7, source, 0.6, 1.0);
			lrg_scent_field_step (field, 0.0, 1.0, 1.0);
		}
		g_test_message ("%s", cases[i].what);
		g_assert_true (lrg_scent_field_smell (field, 1, 0, nose, 0.6, &trace) == cases[i].smelled);
		if (cases[i].smelled)
			g_assert_cmpfloat (trace.toward[0], <, -0.99);
		/* and a trail on that floor is found with the feet on it */
		lrg_scent_field_mark (field, 1, 7, (const gdouble[3]) { 60.0, 0.0, 1.0 }, 1.0);
		g_assert_true (lrg_scent_field_track (field, 1, 0, 0, (const gdouble[3]) { 60.0, 0.0, 0.0 }, 3.0, &trace));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/scent/plume", test_plume);
	g_test_add_func ("/scent/wind", test_wind);
	g_test_add_func ("/scent/mass", test_mass);
	g_test_add_func ("/scent/door", test_door);
	g_test_add_func ("/scent/trail", test_trail);
	g_test_add_func ("/scent/yard", test_yard);
	g_test_add_func ("/scent/most", test_most);
	g_test_add_func ("/scent/saved", test_saved);
	return g_test_run ();
}
