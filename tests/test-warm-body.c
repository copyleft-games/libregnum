/* test-warm-body.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <math.h>

#include "lrg-physics-check.h"

#define ICE   273.15
#define F(x)  (((x) - 32.0) / 1.8 + ICE)
#define CATTLE "cattle by coat (Ames; Penn State Extension, Cold stress and beef cattle)"

/* A cow that eats, in a coat of so many millimetres. */
static LrgWarmBody
make_cow (gdouble millimetres)
{
	LrgWarmBody cow;

	lrg_warm_body_init (&cow, 500.0);
	cow.burns = 1.7;
	cow.coat = millimetres * 1e-3;
	return cow;
}

static void
test_rest (void)
{
	LrgWarmBody man;

	lrg_warm_body_init (&man, 70.0);
	man.burns = 1.0;
	physics_check ("life", "what a man of 70 kg burns asleep", "Kleiber 1961: 70 kcal/kg^0.75 a day", "W", 82.0, lrg_warm_body_get_resting (&man), 2.0);
	physics_check ("life", "the skin of a man of 70 kg", "Du Bois 1916, 1.75 m tall", "m2", 1.85, lrg_warm_body_get_surface (&man), 0.2);
}

/* From which cold on an animal has to burn more. */
static void
test_critical (void)
{
	LrgConditions there;
	LrgWarmBody   cow;
	LrgWarmBody   man;

	lrg_conditions_init (&there);
	cow = make_cow (4.0);
	physics_check ("life", "critical cold of a cow in its summer coat, 4 mm", CATTLE, "degC", F (59.0) - ICE,
	               lrg_warm_body_get_critical (&cow, &there, 0.0) - ICE, 3.0);
	cow = make_cow (8.0);
	physics_check ("life", "critical cold of a cow in its autumn coat, 8 mm", CATTLE, "degC", F (45.0) - ICE,
	               lrg_warm_body_get_critical (&cow, &there, 0.0) - ICE, 3.0);
	cow = make_cow (12.0);
	physics_check ("life", "critical cold of a cow in its winter coat, 12 mm", CATTLE, "degC", F (32.0) - ICE,
	               lrg_warm_body_get_critical (&cow, &there, 0.0) - ICE, 3.0);
	cow = make_cow (16.0);
	physics_check ("life", "critical cold of a cow in a heavy winter coat, 16 mm", CATTLE, "degC", F (18.0) - ICE,
	               lrg_warm_body_get_critical (&cow, &there, 0.0) - ICE, 3.0);

	lrg_warm_body_init (&man, 70.0);
	man.normal = ICE + 37.0;
	man.burns = 1.0;
	man.coat = 0.0;
	physics_check ("life", "critical cold of a naked man", "Scholander 1950, Heat regulation in some arctic and tropical mammals and birds", "degC", 27.0,
	               lrg_warm_body_get_critical (&man, &there, 0.0) - ICE, 3.0);
}

/* A degree below that costs a dry one a hundredth more, a wet one two. */
static void
test_colder (void)
{
	LrgConditions there;
	LrgWarmBody   cow = make_cow (16.0);
	const gdouble burns = lrg_warm_body_get_resting (&cow);
	gdouble       at;
	guint         wet;

	lrg_conditions_init (&there);
	/* wet, but nothing dries: the table is of what a coat keeps */
	there.humidity = 1.0;
	for (wet = 0; wet < 2; wet++)
	{
		gdouble more;

		at = lrg_warm_body_get_critical (&cow, &there, 0.0);
		there.temperature = at - 10.0;
		more = lrg_warm_body_get_loss (&cow, &there, wet, cow.normal, NULL, NULL);
		there.temperature = at - 20.0;
		more = lrg_warm_body_get_loss (&cow, &there, wet, cow.normal, NULL, NULL) - more;
		physics_check ("life", wet ? "a degree Fahrenheit colder, wet coat" : "a degree Fahrenheit colder, dry coat",
		               "1 % more feed dry, 2 % wet (Penn State Extension, Cold stress and beef cattle)", "%", wet ? 2.0 : 1.0,
		               100.0 * more / burns / 18.0, wet ? 0.8 : 0.4);
	}
}

static void
test_what_counts (void)
{
	LrgConditions there;
	LrgWarmBody   deer;
	gdouble       still;
	gdouble       skin;
	gdouble       dries;

	lrg_conditions_init (&there);
	lrg_warm_body_init (&deer, 60.0);
	still = lrg_warm_body_get_loss (&deer, &there, 0.0, deer.normal, &skin, &dries);
	g_assert_cmpfloat (skin, >, there.temperature);
	g_assert_cmpfloat (skin, <, deer.normal);
	g_assert_cmpfloat (dries, ==, 0.0);
	there.wind[0] = 10.0;
	g_assert_cmpfloat (lrg_warm_body_get_loss (&deer, &there, 0.0, deer.normal, NULL, NULL), >, 1.3 * still);
	there.wind[0] = 0.0;
	/* wet is worse than thin, for it dries */
	g_assert_cmpfloat (lrg_warm_body_get_loss (&deer, &there, 1.0, deer.normal, NULL, &dries), >, 2.0 * still);
	g_assert_cmpfloat (dries, >, 0.0);
	there.sun = 800.0;
	g_assert_cmpfloat (lrg_warm_body_get_loss (&deer, &there, 0.0, deer.normal, NULL, NULL), <, 0.7 * still);
	there.sun = 0.0;
	there.water = 1.0;
	g_assert_cmpfloat (lrg_warm_body_get_loss (&deer, &there, 0.0, deer.normal, NULL, NULL), >, 2.0 * still);
}

static void
test_goes_on (void)
{
	LrgConditions there;
	LrgWarmBody   deer;
	LrgWarmth     warmth;
	LrgWarmth     steps;
	guint         i;

	lrg_warm_body_init (&deer, 60.0);
	lrg_conditions_init (&there);
	lrg_warmth_init (&warmth, &deer);

	/* a mild day costs nothing */
	lrg_warm_body_step (&deer, &warmth, &there, 0.0, 86400.0);
	g_assert_cmpfloat_with_epsilon (warmth.core, deer.normal, 0.1);
	g_assert_cmpfloat_with_epsilon (warmth.effort, 1.0, 0.01);
	g_assert_cmpfloat_with_epsilon (warmth.burned, lrg_warm_body_get_resting (&deer) * 86400.0, 1e5);

	/* a night in rain and wind it shivers through, dearly */
	there.temperature = ICE + 1.0;
	there.wind[0] = 8.0;
	there.rain = 1e-6;
	lrg_warm_body_step (&deer, &warmth, &there, 0.0, 6.0 * 3600.0);
	g_assert_cmpfloat (warmth.wet, >, 0.5);
	g_assert_cmpfloat (warmth.effort, >, 2.0);
	g_assert_cmpfloat (warmth.core, >, deer.normal - 2.0);

	/* ice water it does not */
	there.temperature = ICE;
	there.water = 1.0;
	deer.coat = 0.002;
	lrg_warm_body_step (&deer, &warmth, &there, 0.0, 6.0 * 3600.0);
	g_assert_cmpfloat (warmth.core, <, deer.normal - 8.0);
	g_assert_cmpfloat (warmth.wet, ==, 1.0);

	/* in the sun it dries and gets warm again, by itself if it is not too late */
	lrg_warmth_init (&warmth, &deer);
	warmth.wet = 1.0;
	lrg_conditions_init (&there);
	there.temperature = ICE + 20.0;
	there.humidity = 0.4;
	there.wind[0] = 3.0;
	lrg_warm_body_step (&deer, &warmth, &there, 0.0, 6.0 * 3600.0);
	g_assert_cmpfloat (warmth.wet, <, 0.05);

	/* hot and dry it pants; hot and humid that does not help */
	lrg_warm_body_init (&deer, 60.0);
	lrg_warmth_init (&warmth, &deer);
	there.temperature = ICE + 38.0;
	there.humidity = 0.2;
	there.wind[0] = 0.0;
	lrg_warm_body_step (&deer, &warmth, &there, 0.0, 4.0 * 3600.0);
	g_assert_cmpfloat (warmth.core, <, deer.normal + 0.5);
	g_assert_cmpfloat (warmth.water, >, 0.3);
	there.temperature = ICE + 42.0;
	there.humidity = 1.0;
	lrg_warm_body_step (&deer, &warmth, &there, 0.0, 4.0 * 3600.0);
	g_assert_cmpfloat (warmth.core, >, deer.normal + 1.5);

	/* cut into steps it is nearly the same */
	lrg_warmth_init (&warmth, &deer);
	lrg_warmth_init (&steps, &deer);
	there.temperature = ICE - 20.0;
	there.humidity = 0.6;
	there.wind[2] = 5.0;
	there.rain = 1e-7;
	lrg_warm_body_step (&deer, &warmth, &there, 0.0, 7200.0);
	for (i = 0; i < 7200; i++)
		lrg_warm_body_step (&deer, &steps, &there, 0.0, 1.0);
	g_assert_cmpfloat_with_epsilon (warmth.core, steps.core, 0.05);
	g_assert_cmpfloat_with_epsilon (warmth.wet, steps.wet, 0.01);
	g_assert_cmpfloat_with_epsilon (warmth.burned / steps.burned, 1.0, 0.01);
}

/* A mouse freezes before a moose does, and no body and no weather breaks the sum. */
static void
test_any (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (43);
	guint            round;

	for (round = 0; round < 20000; round++)
	{
		LrgConditions there;
		LrgWarmBody   body;
		LrgWarmth     warmth;
		gdouble       work;
		gdouble       rise;

		lrg_warm_body_init (&body, exp (g_rand_double_range (rand, log (0.002), log (1e5))));
		body.coat = g_rand_double_range (rand, 0.0, 0.08);
		lrg_conditions_init (&there);
		there.temperature = g_rand_double_range (rand, 180.0, 350.0);
		there.humidity = g_rand_double (rand);
		there.wind[0] = g_rand_double_range (rand, -60.0, 60.0);
		there.sun = g_rand_double_range (rand, 0.0, 1200.0);
		there.rain = g_rand_double_range (rand, 0.0, 1e-4);
		there.water = g_rand_boolean (rand) ? 0.0 : g_rand_double (rand);
		lrg_warmth_init (&warmth, &body);
		work = g_rand_double_range (rand, 0.0, 5.0) * lrg_warm_body_get_resting (&body);
		/* no warmer than it takes to let out all it burns and the sun on it: through
		 * flesh, a dry coat and still air */
		rise = (lrg_warm_body_get_resting (&body) + work) / lrg_warm_body_get_surface (&body) * (0.1 + body.coat / body.conductivity + 1.0 / 8.5) +
		       0.175 * there.sun / 8.5;
		lrg_warm_body_step (&body, &warmth, &there, work,
		                    g_rand_double_range (rand, 0.0, 7200.0));
		if (!isfinite (warmth.core) || !isfinite (warmth.wet) || !isfinite (warmth.burned) || !isfinite (warmth.water) || warmth.wet < 0.0 ||
		    warmth.wet > 1.0 || warmth.burned < 0.0 || warmth.water < 0.0 || warmth.core > MAX (there.temperature, body.normal) + rise + 0.5 ||
		    warmth.core < MIN (there.temperature, body.normal) - 25.0)
			g_error ("round %u: %g kg at %g K, wind %g, water %g: core %g wet %g", round, body.mass, there.temperature, there.wind[0], there.water,
			         warmth.core, warmth.wet);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/warm-body/rest", test_rest);
	g_test_add_func ("/warm-body/critical", test_critical);
	g_test_add_func ("/warm-body/colder", test_colder);
	g_test_add_func ("/warm-body/what-counts", test_what_counts);
	g_test_add_func ("/warm-body/goes-on", test_goes_on);
	g_test_add_func ("/warm-body/any", test_any);
	return g_test_run ();
}
