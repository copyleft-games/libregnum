/* test-coat-law.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws of water and coats against what was measured or worked out by others.  What is
 * allowed was set in docs/modules/groom/research.org before any of this ran.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define AREA "coats"

static LrgCoatTraits
coat (const gchar *name)
{
	LrgCoatTraits t;

	g_assert_true (lrg_coat_traits_init (&t, NULL, (gpointer) name));
	return t;
}

/* water in hair by the damp of the air */
static void
test_regain (void)
{
	static const gdouble humidity[] = { 0.12, 0.44, 0.65, 0.75, 0.85 }, regain[] = { 3.09, 7.29, 12.55, 15.82, 18.07 };
	const LrgCoatTraits  hair = coat ("human-hair");
	guint                i;

	/* three numbers do not bend a line through all five */
	physics_off (AREA, "Water in hair at 44 % humidity (the curve is fitted to these)", "J. Soc. Cosmet. Chem. 33 (1982) 89, table IV", "%", regain[1],
	             100.0 * lrg_coat_law_get_regain (&hair, humidity[1]), 0.8, 0.85);
	for (i = 0; i < 5; i += i == 0 ? 2 : 1)
		physics_check (AREA, physics_words ("Water in hair at %.0f %% humidity (the curve is fitted to these)", 100.0 * humidity[i]),
		               "J. Soc. Cosmet. Chem. 33 (1982) 89, table IV", "%", regain[i], 100.0 * lrg_coat_law_get_regain (&hair, humidity[i]), 0.8);
	physics_check (AREA, "at 95 %, which it was not fitted to", "Cosmetics 12 (2025) 193: about 25", "%", 25.0, 100.0 * lrg_coat_law_get_regain (&hair, 0.95), 2.5);
	physics_off (AREA, "at 100 %: the last damp condenses between its parts, and the law has no such place", "J. Soc. Cosmet. Chem. 3 (1952) 110", "%",
	             31.2, 100.0 * lrg_coat_law_get_regain (&hair, 1.0), 4.0, 7.0);
	physics_check (AREA, "Water in hair that lies in water", "= the same; put in", "%", 31.2, 100.0 * hair.soaks, 0.1);
	/* nonsense does no harm */
	g_assert_cmpfloat (lrg_coat_law_get_regain (&hair, NAN), >, 0.0);
	g_assert_cmpfloat (lrg_coat_law_get_regain (&hair, -5.0), ==, 0.0);
}

/* sum over the waves of Crank, The mathematics of diffusion, eq. 5.23 */
static gdouble
crank (gdouble x)
{
	static const gdouble zeros[] = { 2.404826, 5.520078, 8.653728, 11.791534, 14.930918, 18.071064, 21.211637, 24.352472, 27.493479, 30.634606 };
	gdouble              left = 0.0;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (zeros); i++)
		left += 4.0 / (zeros[i] * zeros[i]) * exp (-zeros[i] * zeros[i] * x);
	return 1.0 - left;
}

static void
test_time (void)
{
	LrgCoatTraits hair = coat ("human-hair");
	gdouble       x;

	hair.radius = 40e-6;
	physics_check (AREA, "Share of the way a hair of 80 um goes in 3 h", "J. Soc. Cosmet. Chem. 32 (1981) 29: even within 3 hours", "", 1.0, lrg_coat_law_get_soaked (&hair, 10800.0), 0.05);
	for (x = 0.02; x < 0.7; x *= 1.5)
		g_assert_cmpfloat_with_epsilon (lrg_coat_law_get_soaked (&hair, x * hair.radius * hair.radius / hair.diffusivity), crank (x), 0.04);
	physics_check (AREA, "Diameter a hair gains in water", "J. Soc. Cosmet. Chem. 38 (1987) 264: 16; from 14 on", "%", 15.0, 100.0 * (sqrt (1.0 + hair.swelling) - 1.0), 2.0);
	/* dry two to three times as stiff as wet */
	x = lrg_coat_law_get_stiffness (&hair, lrg_coat_law_get_regain (&hair, 0.5)) / lrg_coat_law_get_stiffness (&hair, hair.soaks);
	g_assert_cmpfloat (x, >=, 2.0);
	g_assert_cmpfloat (x, <=, 3.0);
	g_assert_cmpfloat (lrg_coat_law_get_soaked (&hair, -1.0), ==, 0.0);
}

static void
test_feathers (void)
{
	static const struct
	{
		const gchar *bird;
		gdouble      spacing, angle, pressure, critical;
	} birds[] = {
		{ "African darter", 1.28, 112, 28, 96 }, { "reed cormorant", 1.24, 118, 40, 95 }, { "great cormorant", 1.57, 117, 19, 100 },
		{ "mallard", 1.84, 105, 13, 104 }, { "European shag", 1.91, 106, 12, 105 }, { "common shelduck", 1.89, 116, 13, 104 }
	};
	LrgCoatTraits  t = coat ("duck-feathers");
	LrgCoatWetting w;
	guint          i;

	for (i = 0; i < G_N_ELEMENTS (birds); i++)
	{
		t.spacing = birds[i].spacing;
		t.angle = birds[i].angle;
		lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
		physics_check (AREA, physics_words ("Pressure through barbules of 5 um: %s", birds[i].bird), "Srinivasan and others 2014, table 2 (worked out there, too)",
		               "kPa", birds[i].pressure, w.fibre_pressure / 1000.0, 0.2 * birds[i].pressure);
		physics_check (AREA, physics_words ("Angle from which on it sheds water: %s", birds[i].bird), "Srinivasan and others 2014, table 3", "deg", birds[i].critical, w.critical, 2.0);
	}
	t = coat ("duck-feathers");
	lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
	physics_check (AREA, "Angle of a drop on a mallard's wing", "Cassie and Baxter 1944, by hand", "deg", 131.0, w.apparent, 1.0);
	physics_check (AREA, "Pressure that wets a goose's feather (the weak places are set by it)", "Stephenson and Andrews 1997, measured", "Pa", 2096.0, w.pressure, 0.15 * 2096.0);
	physics_check (AREA, "a canvasback's, with the same number", "Stephenson and Andrews 1997, measured", "Pa", 2199.0, w.pressure, 0.15 * 2199.0);
	physics_off (AREA, "a lesser scaup's, with the same number: each bird has its own", "Stephenson and Andrews 1997, measured", "Pa", 1690.0, w.pressure, 0.15 * 1690.0, 500.0);
	g_assert_true (w.returns);

	/* less and less tension until a feather is wet at once */
	{
		gdouble low = 0.0, high = 1.0;

		for (i = 0; i < 40; i++)
		{
			const gdouble soap = 0.5 * (low + high);

			lrg_coat_law_get_wetting (&t, 1.0, soap, 0.0, &w);
			if (w.pressure > 0.0)
				low = soap;
			else
				high = soap;
		}
		physics_check (AREA, "Surface tension below which a feather is wet at once", "Stephenson and Andrews 1997: 38 to 50", "mN/m", 44.0, 1000.0 * w.tension, 6.0);
	}
}

static void
test_air (void)
{
	const LrgCoatTraits otter = coat ("otter-fur");
	const gdouble       air = lrg_coat_law_get_room (&otter) * 9.81;

	physics_check (AREA, "Buoyancy of the air in the fur of a sea otter (its depth is set by it)", "Fish and others 2002 (abstract)", "N/m2", 83.1, air, 20.0);
	physics_check (AREA, "How well that keeps warm in water", "Care and Handling of Oiled Sea Otters: about 0.3", "m2 K/W", 0.3, lrg_coat_law_get_insulation (&otter, 1.0, 0.0), 0.09);
	/* full of water it is no better than water */
	g_assert_cmpfloat (lrg_coat_law_get_insulation (&otter, 1.0, 1.0), <, 0.03);
	g_assert_cmpfloat (lrg_coat_law_get_insulation (&otter, NAN, NAN), >, 0.0);
}

static void
test_locks (void)
{
	LrgCoatTraits  t = coat ("human-hair");
	LrgCoatWetting w;
	gdouble        radius, apart, one, two;

	/* pillars of epoxy that dry (Wei and Mahadevan 2014): a round lock of them is packed as
	 * four are that touch */
	memset (&t, 0, sizeof t);
	t.radius = 150e-9;
	t.count = 1.0 / (2e-6 * 2e-6);
	t.length = 4.5e-6;
	t.wet_stiffness = 0.2e9;
	t.packing = 0.6;
	lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
	w.tension = 0.022;
	w.receding = 0.0;
	physics_check (AREA, "Pillars in a cluster: 4.5 um long, 0.3 thick, 2 apart, 0.2 GPa", "Wei and Mahadevan 2014, fig. 1", "", 4.0, lrg_coat_law_get_lock (&t, &w, NULL, NULL), 2.0);

	/* four times as many for a hair 1.68 times as long */
	t = coat ("dog-coat");
	one = lrg_coat_law_get_lock (&t, NULL, &radius, &apart);
	g_assert_cmpfloat (one, >, 10.0);
	g_assert_cmpfloat (apart, >, 2.0 * radius);
	t.length *= pow (4.0, 3.0 / 8.0);
	two = lrg_coat_law_get_lock (&t, NULL, NULL, NULL);
	/* less than that, for its weight holds it apart */
	g_assert_cmpfloat (two / one, >, 3.0);
	g_assert_cmpfloat (two / one, <, 4.0);
	/* feathers do not gather */
	t = coat ("duck-feathers");
	g_assert_cmpfloat (lrg_coat_law_get_lock (&t, NULL, NULL, NULL), ==, 1.0);
}

static void
test_shake (void)
{
	static const struct
	{
		const gchar *animal;
		gdouble      mass, frequency;
	} animals[] = { { "mouse, 27 g", 0.0272, 29.0 }, { "rat, 308 g", 0.3077, 17.9 }, { "cat, 3.3 kg", 3.3, 9.4 }, { "Labrador, 27 kg", 26.8, 4.6 }, { "brown bear, 260 kg", 260.0, 4.0 } };
	const LrgCoatTraits dog = coat ("dog-coat");
	LrgCoatWetting      w;
	gdouble             acceleration;
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (animals); i++)
		physics_check (AREA, physics_words ("Shakes a second: %s (the factor is fitted to 25 animals)", animals[i].animal), "Dickerson and others 2012, table 1", "Hz",
		               animals[i].frequency, lrg_coat_law_get_shake (animals[i].mass, NULL), 0.3 * animals[i].frequency);
	lrg_coat_law_get_shake (0.3077, &acceleration);
	lrg_coat_law_get_wetting (&dog, 1.0, 0.0, 0.0, &w);
	physics_check (AREA, "Water left on a rat that has shaken itself", "Dickerson and others 2012, live rats: 0.31 +- 0.12", "", 0.31, lrg_coat_law_get_shaken (&w, acceleration), 0.12);
	/* a dog of 30 kg has 0.1 M^2/3 square metres of skin */
	physics_off (AREA, "Water on a dog of 30 kg that has dripped: how closely wet hairs lie is a guess", "0.047 M^0.97, Dickerson and others 2012", "kg", 0.047 * pow (30.0, 0.97),
	               0.1 * pow (30.0, 2.0 / 3.0) * (lrg_coat_law_get_held (&dog) + dog.mass / (1.0 + lrg_coat_law_get_regain (&dog, 0.5)) * (dog.soaks - lrg_coat_law_get_regain (&dog, 0.5))), 0.5, 0.6);
	g_assert_cmpfloat (lrg_coat_law_get_shaken (NULL, 0.0), ==, 1.0);
	g_assert_cmpfloat (lrg_coat_law_get_shaken (NULL, 1e6), >, 0.29);
}

/* the same drop on each coat: nobody says "waterproof" anywhere */
static void
test_manners (void)
{
	const gdouble  drop = 30e-9;
	LrgCoatTraits  t;
	LrgCoatWetting w;
	guint          i;
	const gchar *const all[] = { "duck-feathers", "cormorant-feathers", "duck-down", "otter-fur", "dog-coat", "sheep-fleece", "human-hair", "damaged-hair" };

	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		gdouble radius, apart, hairs;

		t = coat (all[i]);
		lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
		hairs = lrg_coat_law_get_lock (&t, &w, &radius, &apart);
		g_test_message ("%s: %.0f degrees on a fibre, %.0f on the coat, sheds from %.0f, bears %.0f Pa, tilt %.0f, manner %d, room %.1f held %.2f kg/m2, mass %.2f, locks of %.0f, %.1f mm, %.1f apart, warm %.2f",
		                all[i], w.angle, w.apparent, w.critical, w.pressure, lrg_coat_law_get_tilt (&w, drop), (gint) lrg_coat_law_get_manner (&w, drop),
		                lrg_coat_law_get_room (&t), lrg_coat_law_get_held (&t), t.mass, hairs, 1000.0 * radius, 1000.0 * apart, lrg_coat_law_get_insulation (&t, 1.0, 0.0));
	}
	t = coat ("duck-feathers");
	lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
	g_assert_cmpint (lrg_coat_law_get_manner (&w, drop), ==, LRG_COAT_ROLLS);
	lrg_coat_law_get_wetting (&t, 0.0, 1.0, 0.0, &w);
	g_assert_cmpint (lrg_coat_law_get_manner (&w, drop), ==, LRG_COAT_DRINKS);
	/* rinsed, but without its grease */
	lrg_coat_law_get_wetting (&t, 0.0, 0.0, 0.0, &w);
	g_assert_cmpint (lrg_coat_law_get_manner (&w, drop), ==, LRG_COAT_DRINKS);
	lrg_coat_law_get_wetting (&t, 1.0, 0.0, 1.0, &w);
	g_assert_false (w.returns);
	t = coat ("otter-fur");
	lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
	g_assert_true (w.returns);
	t = coat ("dog-coat");
	lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
	g_assert_cmpint (lrg_coat_law_get_manner (&w, drop), ==, LRG_COAT_HANGS);
	t = coat ("damaged-hair");
	lrg_coat_law_get_wetting (&t, 1.0, 0.0, 0.0, &w);
	g_assert_cmpint (lrg_coat_law_get_manner (&w, drop), ==, LRG_COAT_DRINKS);
	g_assert_cmpstr (g_type_name (LRG_TYPE_COAT_MANNER), ==, "LrgCoatManner");
	/* oak is no coat, and nobody is a dog */
	g_assert_false (lrg_coat_traits_init (&t, NULL, (gpointer) "oak"));
	g_assert_false (lrg_coat_traits_init (&t, NULL, NULL));
	g_assert_cmpfloat (t.mass, >, 0.0);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/coat-law/regain", test_regain);
	g_test_add_func ("/coat-law/time", test_time);
	g_test_add_func ("/coat-law/feathers", test_feathers);
	g_test_add_func ("/coat-law/air", test_air);
	g_test_add_func ("/coat-law/locks", test_locks);
	g_test_add_func ("/coat-law/shake", test_shake);
	g_test_add_func ("/coat-law/manners", test_manners);
	return g_test_run ();
}
