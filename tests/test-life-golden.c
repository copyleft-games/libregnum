/* test-life-golden.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two days of a small valley, by their check sums: the same on every machine and from one
 * version to the next, unless a change means it.  Then LRG_UPDATE_GOLDEN=1 prints the new
 * ones.  And what Life must not have changed: agents of a crowd that ask for nothing new go
 * as they went in 0.42.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define DT 0.05

static gchar *
sum_of (LrgSimStateful *what)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;

	lrg_sim_stateful_save_state (what, buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	return g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, bytes);
}

/* Compares with what it was, or prints what it is. */
static void
hold (const gchar *name,
      const gchar *sum,
      const gchar *was)
{
	if (g_getenv ("LRG_UPDATE_GOLDEN") != NULL)
		g_print ("# %s \"%s\"\n", name, sum);
	else if (strcmp (sum, was) != 0)
		g_error ("%s is %s and was %s", name, sum, was);
}

static void
add_place (LrgLife     *life,
           const gchar *kind,
           const gchar *name,
           gdouble      x,
           gdouble      z,
           guint        seats)
{
	const gdouble at[3] = { x, 0.0, z };
	LrgLifePlace  place;

	lrg_life_place_init (&place, kind, at);
	place.name = name;
	place.radius = 4.0;
	place.seats = seats;
	if (g_str_equal (kind, "grass"))
	{
		place.amount = 200.0;
		place.most = 200.0;
		place.grows = 40.0;
	}
	g_assert_cmpuint (lrg_life_add_place (life, &place, NULL), !=, 0);
}

/* Deer, wolves, dogs and people who keep hours, in weather that changes. */
static LrgLife *
make_valley (void)
{
	static const gchar      *kinds[] = { "deer", "wolf", "dog", "person" };
	static const gchar      *hours[] = { "worker", "baker" };
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   outdoors = NULL;
	g_autoptr(LrgClimate)    climate = lrg_climate_new ("country");
	LrgLife                 *life;
	guint                    i;

	g_assert_true (lrg_world_clock_set_date (clock, 2026, 3, 20, 5.0));
	lrg_world_clock_set_day_length (clock, 400.0);
	outdoors = lrg_outdoors_new (clock);
	lrg_outdoors_set_climate (outdoors, climate);
	lrg_outdoors_set_wind (outdoors, 3.0, 1.0);
	life = lrg_life_new (outdoors);
	lrg_life_set_seed (life, 43);
	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgSpecies) species = lrg_species_new_named (kinds[i], &error);

		g_assert_no_error (error);
		g_assert_true (lrg_life_add_species (life, species, NULL));
	}
	for (i = 0; i < G_N_ELEMENTS (hours); i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgRoutine) routine = lrg_routine_new_named (hours[i], &error);

		g_assert_no_error (error);
		g_assert_true (lrg_life_add_routine (life, routine, NULL));
	}
	add_place (life, "grass", NULL, 60.0, 20.0, 0);
	add_place (life, "water", NULL, -70.0, -10.0, 4);
	add_place (life, "food", NULL, -200.0, 5.0, 4);
	add_place (life, "work", NULL, -220.0, 20.0, 2);
	add_place (life, "oven", NULL, -230.0, 0.0, 1);
	add_place (life, "stall", NULL, -210.0, -20.0, 1);
	add_place (life, "bed", "Tom's bed", -200.0, 30.0, 1);
	add_place (life, "bed", "Ada's bed", -205.0, 30.0, 1);
	add_place (life, "shelter", NULL, -190.0, 0.0, 0);
	for (i = 0; i < 18; i++)
	{
		const gchar  *kind = i < 12 ? "deer" : i < 15 ? "wolf" : i < 16 ? "dog" : "person";
		const gdouble at[3] = { i < 12 ? 7.0 * (i % 4) : i < 15 ? 200.0 + 3.0 * i : -200.0, 0.0, 6.0 * (gdouble) (i / 4) };
		const guint   id = lrg_life_add (life, kind, i == 16 ? "Tom" : i == 17 ? "Ada" : NULL, at, NULL);

		g_assert_cmpuint (id, !=, 0);
		if (i >= 16)
			g_assert_true (lrg_life_set_routine (life, id, i == 16 ? "baker" : "worker"));
	}
	return life;
}

static void
test_days (void)
{
	static const gchar *was[4] = {
		"9a9b85f16a067a570b0c82acf052d2827f3c9e250f1bd24b84b90868fed44d10",
		"1f0ef2f62f489bc628e1207f362fc92df8aaa5f48c076db95d411d3a514a996a",
		"1ae06989f4fae0c63cf504e02179727b2d0aee1338a8b1874f90eb273ada0d7c",
		"b31d221f164de31011efa02d11a7a3343a1811c8ae4e9c754781f26da0cadf18"
	};
	g_autoptr(LrgLife)  life = make_valley ();
	guint               half;
	guint               i;

	for (half = 0; half < G_N_ELEMENTS (was); half++)
	{
		g_autofree gchar *name = g_strdup_printf ("half day %u", half + 1);
		g_autofree gchar *sum = NULL;
		const gdouble     there[3] = { 10.0, 0.0, 30.0 };

		for (i = 0; i < 4000; i++)
		{
			if (i == 2000 && half == 1)
				lrg_life_make_noise (life, "shot", 0, there, 160.0);
			lrg_life_step (life, DT);
		}
		sum = sum_of (LRG_SIM_STATEFUL (life));
		hold (name, sum, was[half]);
	}
}

/* Ten years of three regions that hunt and move. */
static void
test_years (void)
{
	g_autoptr(LrgLife)       life = make_valley ();
	g_autoptr(LrgEcology)    ecology = lrg_ecology_new (life);
	g_autofree gchar        *sum = NULL;
	static const gchar      *lands[] = { "Meadow", "Wood", "Moor" };
	guint                    i;

	for (i = 0; i < G_N_ELEMENTS (lands); i++)
	{
		const gdouble    at[3] = { 3000.0 * (i + 1), 0.0, 0.0 };
		LrgEcologyRegion region;

		lrg_ecology_region_init (&region, lands[i], at, 1200.0);
		g_assert_cmpuint (lrg_ecology_add_region (ecology, &region, NULL), !=, 0);
		g_assert_true (lrg_ecology_set_animals (ecology, lands[i], "deer", i == 2 ? 5 : 60, NULL));
		if (i == 1)
			g_assert_true (lrg_ecology_set_animals (ecology, lands[i], "wolf", 4, NULL));
	}
	for (i = 0; i < 3650; i++)
	{
		lrg_world_clock_skip (lrg_outdoors_get_clock (lrg_life_get_outdoors (life)), 86400.0);
		lrg_ecology_step (ecology);
	}
	sum = sum_of (LRG_SIM_STATEFUL (ecology));
	hold ("ten years", sum, "8b0f7e72fb0fd504a75fee73d890808d4183483af77c6f561383cb241df8f5a3");
}

/* A hundred agents that cross: to the bit as in 0.42.0. */
static void
test_crowd_off (void)
{
	const gfloat              v[18] = { -20.0f, 0.0f, -20.0f, 20.0f, 0.0f, -20.0f, 20.0f, 0.0f, 20.0f, -20.0f, 0.0f, -20.0f, 20.0f, 0.0f, 20.0f, -20.0f, 0.0f, 20.0f };
	g_autoptr(LrgNavBake)     bake = lrg_nav_bake_new ();
	g_autoptr(LrgNavPolyMesh) mesh = NULL;
	g_autoptr(LrgNavCrowd)    crowd = NULL;
	g_autoptr(GChecksum)      sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                     i;
	guint                     k;

	lrg_nav_bake_add_triangles (bake, v, G_N_ELEMENTS (v), TRUE);
	mesh = lrg_nav_bake_bake (bake, NULL, NULL, NULL);
	g_assert_nonnull (mesh);
	crowd = lrg_nav_crowd_new (mesh);
	for (i = 0; i < 100; i++)
	{
		g_autoptr(LrgNavAgent) agent = lrg_nav_agent_new ();
		const gfloat           side = i % 2 == 0 ? -1.0f : 1.0f;
		const gfloat           from[3] = { side * (12.0f + (gfloat) (i / 2 % 5)), 0.0f, -9.0f + 2.0f * (gfloat) (i / 10) };
		const gfloat           to[3] = { -from[0], 0.0f, from[2] };

		g_assert_true (lrg_nav_crowd_add_agent (crowd, agent));
		lrg_nav_agent_warp (agent, from);
		(void) lrg_nav_agent_set_destination (agent, to);
	}
	for (i = 0; i < 900; i++)
	{
		lrg_nav_crowd_step (crowd, 1.0f / 60.0f);
		for (k = 0; k < 100; k++)
		{
			gfloat at[3];

			lrg_nav_agent_get_position (lrg_nav_crowd_get_agent (crowd, k), at);
			g_checksum_update (sum, (const guchar *) at, sizeof at);
		}
	}
	hold ("crowd", g_checksum_get_string (sum), "cadc88cfad3fcb6e1dc05dbbca863c0c95c77e10c91d7412f0124400314a4107");
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/life-golden/days", test_days);
	g_test_add_func ("/life-golden/years", test_years);
	g_test_add_func ("/life-golden/crowd-off", test_crowd_off);
	return g_test_run ();
}
