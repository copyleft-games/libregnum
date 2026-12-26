/* test-substance-joints.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What nails, screws, bolts, rivets, welds, glue, mortar, seams, knots and ice
 * hold, and how joints of many of them give way: LrgFastening, LrgFastened.
 */

#include "lrg-physics-check.h"
#include "substance-numbers.h"

#include <glib/gstdio.h>

static const gdouble none[3] = { 0.0, 0.0, 0.0 };

static LrgFasteningHold *
hold_of (LrgFastening *fastening,
         const gchar  *near,
         gdouble       near_thickness,
         const gchar  *far,
         gdouble       far_thickness,
         gdouble       line_angle,
         gdouble       size)
{
	g_autoptr(LrgStuff) a = test_stuff (near, NULL);
	g_autoptr(LrgStuff) b = test_stuff (far, NULL);
	LrgFasteningCase    what = { 0 };

	what.near = a;
	what.far = b;
	what.near_thickness = near_thickness;
	what.far_thickness = far_thickness;
	what.axis_angle = 0.5 * G_PI;
	what.line_angle = line_angle;
	what.area = size;
	what.length = size;
	return lrg_fastening_get_hold (fastening, &what);
}

static void
test_bars (void)
{
	g_autoptr(LrgFastening)     nail = lrg_fastening_new ("nail");
	g_autoptr(LrgFastening)     screw = lrg_fastening_new ("screw");
	g_autoptr(LrgFastening)     bolt = lrg_fastening_new ("bolt");
	g_autoptr(LrgFastening)     rivet = lrg_fastening_new ("rivet");
	g_autoptr(LrgStuff)         steel = lrg_stuff_copy (lrg_fastening_get_stuff (bolt));
	g_autoptr(LrgFasteningHold) hold = NULL;
	g_autoptr(LrgFasteningHold) other = NULL;
	gdouble                     bare;

	/* Wood Handbook 2010, eq. 8-1: 54.12 G^2.5 D L */
	hold = hold_of (nail, "pine", 0.03, "pine", 0.1, 0.0, 0.0);
	physics_check ("joints", "a nail of 3.1 mm pulled out of 50 mm of pine", "Wood Handbook (2010), eq. 8-1", "N", 54.12 * pow (0.42, 2.5) * 3.1 * 50.0, hold->pull, 1.0);
	g_assert_cmpstr (hold->pull_way, ==, "pulls out");
	g_assert_cmpstr (hold->shear_way, ==, "bends and draws");
	g_assert_cmpfloat (hold->shear, >, 700.0);
	g_assert_cmpfloat (hold->shear, <, 1800.0);
	/* a nail driven into a board of 4 mm splits it (Eurocode 5, 8.18: 7 d without a
	 * hole); through a hole it holds until the wood tears */
	other = hold_of (nail, "pine", 0.004, "pine", 0.1, 0.0, 0.0);
	g_assert_cmpstr (other->shear_way, ==, "splits along the grain");
	g_assert_cmpfloat (other->shear, <, 0.2 * hold->shear);
	g_clear_pointer (&other, lrg_fastening_hold_free);
	lrg_fastening_set_number (nail, "drilled", 1.0);
	other = hold_of (nail, "pine", 0.004, "pine", 0.1, 0.0, 0.0);
	g_assert_cmpstr (other->shear_way, ==, "tears through");
	lrg_fastening_set_number (nail, "drilled", NAN);
	g_clear_pointer (&other, lrg_fastening_hold_free);
	/* a screw is not pulled out so easily, and holds as well sideways */
	other = hold_of (screw, "pine", 0.03, "pine", 0.1, 0.0, 0.0);
	g_assert_cmpfloat (other->pull, >, 2.0 * hold->pull);
	g_assert_cmpfloat (other->shear, >, hold->shear);
	g_clear_pointer (&other, lrg_fastening_hold_free);

	/* Swedish Wood, Design of Timber Structures 3 (2022), example 4.3: bolt M16 of
	 * 360 MPa, plate of 8 mm on glulam of 390 kg/m3: 12.9 kN a shear plane,
	 * and a quarter of what holds it along its axis */
	lrg_fastening_set_number (bolt, "diameter", 0.016);
	lrg_stuff_set_number (steel, "tensile-strength", 360e6 / pow (0.863, 2.6));     /* they count the whole bolt */
	lrg_fastening_set_stuff (bolt, "bolt-steel", steel);
	{
		g_autoptr(LrgStuff) glulam = test_stuff ("pine", NULL);
		g_autoptr(LrgStuff) plate = test_stuff ("steel", NULL);
		LrgFasteningCase    what = { 0 };

		lrg_stuff_set_number (glulam, "density", 390.0);
		what.near = plate;
		what.near_thickness = 0.008;
		what.far = glulam;
		what.far_thickness = 0.115;
		what.axis_angle = 0.5 * G_PI;
		other = lrg_fastening_get_hold (bolt, &what);
	}
	/* the pull along the bolt may add a quarter of the bare number (EC5 8.2.2) */
	bare = other->shear / 1.25;
	physics_check ("joints", "a bolt M16 between a steel plate and glulam", "Swedish Wood (2022), example 4.3", "kN", 12.9, bare / 1e3, 0.1);
	g_clear_pointer (&other, lrg_fastening_hold_free);
	g_clear_pointer (&hold, lrg_fastening_hold_free);

	/* EN 1993-1-8, table 3.4: M12 of 8.8, 84.3 mm2 in its thread */
	lrg_fastening_set_number (bolt, "diameter", 0.012);
	lrg_fastening_set_stuff (bolt, NULL, NULL);
	hold = hold_of (bolt, "steel", 0.02, "steel", 0.02, 0.0, 0.0);
	physics_check ("joints", "a bolt M12 of 8.8 is cut", "Eurocode 3, table 3.4: 0.6 fub As", "kN", 0.6 * 800e6 * 84.3e-6 / 1e3, hold->shear / 1e3, 0.3);
	physics_check ("joints", "and is torn", "Eurocode 3, table 3.4: 0.9 fub As", "kN", 0.9 * 800e6 * 84.3e-6 / 1e3, hold->pull / 1e3, 0.5);
	g_assert_cmpstr (hold->shear_way, ==, "is cut through");
	g_assert_cmpstr (hold->pull_way, ==, "tears");
	g_clear_pointer (&hold, lrg_fastening_hold_free);
	/* a thin sheet tears before the bolt does */
	hold = hold_of (bolt, "steel", 0.002, "steel", 0.02, 0.0, 0.0);
	physics_check ("joints", "and tears a sheet of 2 mm", "Eurocode 3, table 3.4: 2.5 fu d t", "kN", 2.5 * 360e6 * 0.012 * 0.002 / 1e3, hold->shear / 1e3, 1e-6);
	g_assert_cmpstr (hold->shear_way, ==, "tears through");
	g_clear_pointer (&hold, lrg_fastening_hold_free);
	hold = hold_of (rivet, "steel", 0.01, "steel", 0.01, 0.0, 0.0);
	physics_check ("joints", "a rivet of 10 mm is cut", "Eurocode 3, table 3.4: 0.6 fur A0", "kN", 0.6 * 400e6 * 0.25 * G_PI * 1e-4 / 1e3, hold->shear / 1e3, 0.05);
	/* bearing of wood: Eurocode 5 by density and diameter, the Wood Handbook by
	 * density alone (114.5 G^1.84); 0.4 f t d is what a thin plate gets */
	g_clear_pointer (&hold, lrg_fastening_hold_free);
	hold = hold_of (nail, "steel", 0.0001, "pine", 0.004, 0.0, 0.0);
	g_assert_cmpfloat (hold->shear, <=, 23.4e6 * 0.0039 * 0.0031 * 1.2);
}

static void
test_weld (void)
{
	g_autoptr(LrgFastening)     weld = lrg_fastening_new ("weld");
	g_autoptr(LrgFasteningHold) along = NULL;
	g_autoptr(LrgFasteningHold) across = NULL;

	along = hold_of (weld, "steel", 0.01, "steel", 0.01, 0.0, 0.1);
	across = hold_of (weld, "steel", 0.01, "steel", 0.01, 0.5 * G_PI, 0.1);
	physics_check ("joints", "a fillet weld a 4 of 100 mm, S235, along", "Eurocode 3-1-8, 4.5.3.3: fu / (root 3 beta)", "kN", 360e6 / (sqrt (3.0) * 0.8) * 0.004 * 0.1 / 1e3,
	               along->shear / 1e3, 1e-6);
	physics_check ("joints", "across by along", "4.5.3.2: root (3/2)", "", sqrt (1.5), across->shear / along->shear, 1e-6);
	/* across it holds more and gives less, as Lesik and Kennedy found */
	g_assert_cmpfloat (across->shear_slip, <, 0.5 * along->shear_slip);
	g_clear_pointer (&along, lrg_fastening_hold_free);
	lrg_fastening_set_number (weld, "throat", 0.02);
	along = hold_of (weld, "steel", 0.003, "steel", 0.01, 0.0, 0.1);
	g_assert_cmpstr (along->shear_way, ==, "tears beside the weld");
	lrg_fastening_set_number (weld, "quality", 0.5);
	g_clear_pointer (&across, lrg_fastening_hold_free);
	across = hold_of (weld, "steel", 0.003, "steel", 0.01, 0.0, 0.1);
	g_assert_cmpfloat_with_epsilon (across->shear, 0.5 * along->shear, 1.0);
}

static void
test_bonds (void)
{
	g_autoptr(LrgFastening)     glue = lrg_fastening_new ("glue");
	g_autoptr(LrgFastening)     mortar = lrg_fastening_new ("mortar");
	g_autoptr(LrgFastening)     ice = lrg_fastening_new ("ice");
	g_autoptr(LrgFastening)     seam = lrg_fastening_new ("seam");
	g_autoptr(LrgFastening)     knot = lrg_fastening_new ("knot");
	g_autoptr(LrgStuff)         brittle = lrg_stuff_new ();
	g_autoptr(LrgStuff)         concrete = test_stuff ("concrete", NULL);
	g_autoptr(LrgFasteningHold) hold = NULL;
	LrgFasteningCase            what = { 0 };
	gdouble                     half;

	/* Volkersen (1938): two steel sheets of 1.6 mm, 25 mm of brittle epoxy, 0.2 mm
	 * thick: w = root (G / t (2 / E t)) l = 2.03, mean by peak tanh (w/2) / (w/2) */
	lrg_stuff_set_number (brittle, "stiffness", 3e9);
	lrg_stuff_set_number (brittle, "poisson-ratio", 0.36);
	lrg_stuff_set_number (brittle, "tensile-strength", 60e6);
	lrg_stuff_set_number (brittle, "shear-strength", 40e6);
	lrg_stuff_set_number (brittle, "strain-at-break", 0.005);
	lrg_fastening_set_stuff (glue, "epoxy", brittle);
	lrg_fastening_set_number (glue, "overlap", 0.025);
	lrg_fastening_set_number (glue, "layer", 0.0002);
	hold = hold_of (glue, "steel", 0.0016, "steel", 0.0016, 0.0, 0.025 * 0.025);
	half = 0.5 * 0.025 * sqrt (3e9 / 2.72 / 0.0002 * 2.0 / (210e9 * 0.0016));
	physics_check ("joints", "a glued lap of 25 mm: mean by peak stress", "Volkersen (1938)", "", tanh (half) / half, hold->shear / (40e6 * 0.025 * 0.025), 1e-6);
	g_assert_cmpstr (hold->shear_way, ==, "glue tears");
	g_clear_pointer (&hold, lrg_fastening_hold_free);
	/* wood tears before such glue does */
	lrg_fastening_set_number (glue, "overlap", NAN);
	hold = hold_of (glue, "pine", 0.02, "pine", 0.02, 0.0, 0.01);
	g_assert_cmpfloat_with_epsilon (hold->shear, 6e6 * 0.01, 1.0);
	g_assert_cmpstr (hold->shear_way, ==, "the face tears");
	g_clear_pointer (&hold, lrg_fastening_hold_free);

	what.near = concrete;
	what.far = concrete;
	what.near_thickness = what.far_thickness = 0.1;
	what.area = 1.0;
	what.pressure = 0.5e6;
	hold = lrg_fastening_get_hold (mortar, &what);
	physics_check ("joints", "a bed joint under 0.5 MPa slides at", "Eurocode 6, 3.6.2: 0.2 + 0.4 x 0.5", "MPa", 0.4, hold->shear / 1e6, 1e-9);
	g_clear_pointer (&hold, lrg_fastening_hold_free);

	{
		/* Meuler et al. (2010): 340 kPa (1 + cos) at -10 C; a surface water comes
		 * off at 118.2 degrees holds ice with 179 kPa */
		g_autoptr(LrgStuff) slick = lrg_stuff_copy (concrete);

		lrg_stuff_set_number (slick, "water-angle", 120.0);
		lrg_stuff_set_number (slick, "water-angle-spread", 3.6);
		what.near = slick;
		what.pressure = 0.0;
		hold = lrg_fastening_get_hold (ice, &what);
		physics_check ("joints", "ice on something slick at -10 C", "Meuler et al. (2010)", "kPa", 340.0 * (1.0 + cos (118.2 * G_PI / 180.0)), hold->shear / 1e3, 0.01);
		g_assert_cmpstr (hold->shear_way, ==, "comes off the surface");
		what.near = concrete;
	}
	{
		g_autoptr(LrgStuff) warm = lrg_stuff_copy (lrg_fastening_get_stuff (ice));

		g_clear_pointer (&hold, lrg_fastening_hold_free);
		lrg_stuff_set_state (warm, 274.0, 0.0, 0.0);
		what.own = warm;
		hold = lrg_fastening_get_hold (ice, &what);
		g_assert_cmpfloat (hold->shear, ==, 0.0);
	}
	g_clear_pointer (&hold, lrg_fastening_hold_free);
	hold = hold_of (seam, "polyester", 0.0005, "polyester", 0.0005, 0.0, 0.1);
	physics_check ("joints", "a seam of 400 stitches a metre, 0.1 m", "Coats, lockstitch: stitches x thread x 1.5", "N", 1.5 * 400.0 * 0.1 * lrg_stuff_ask (lrg_fastening_get_stuff (seam), "tensile-strength") * 0.25 * G_PI * 9e-8, hold->shear, 0.01);
	g_assert_cmpstr (hold->shear_way, ==, "thread tears");
	g_clear_pointer (&hold, lrg_fastening_hold_free);
	hold = hold_of (knot, "polyester", 1.0, "polyester", 1.0, 0.0, 0.0);
	g_assert_cmpfloat_with_epsilon (hold->pull, 0.65 * 0.6 * 1.1e9 * 0.25 * G_PI * 1e-4, 1.0);
}

/* ==== joints of many ==== */

static LrgFastened *
make_joint (const gchar *law,
            const gchar *near,
            const gchar *far,
            guint        columns,
            guint        rows)
{
	g_autoptr(LrgFastening) fastening = lrg_fastening_new (law);
	g_autoptr(LrgStuff)     a = test_stuff (near, NULL);
	g_autoptr(LrgStuff)     b = test_stuff (far, NULL);
	LrgFastened            *joint = lrg_fastened_new (fastening, a, 0.02, b, 0.06);

	lrg_fastened_set_layout (joint, columns, rows, 0.1 * columns, 0.1 * rows);
	return joint;
}

static void
test_shares (void)
{
	g_autoptr(LrgFastened) four = make_joint ("bolt", "steel", "steel", 2, 2);
	g_autoptr(LrgFastened) wide = make_joint ("nail", "pine", "pine", 4, 1);
	const gdouble          strength = lrg_fastened_get_strength (four, FALSE);
	gdouble                force[3] = { 0.0, 0.0, 0.0 };
	gdouble                torque[3] = { 0.0, 0.0, 0.0 };
	gdouble                at[2];
	gdouble                load;
	gdouble                sum = 0.0;
	guint                  i;

	g_assert_cmpuint (lrg_fastened_get_count (four), ==, 4);
	force[0] = 0.4 * strength;
	g_assert_cmpuint (lrg_fastened_load (four, force, none, 0.01), ==, 0);
	for (i = 0; i < 4; i++)
	{
		g_assert_true (lrg_fastened_get_part (four, i, at, &load, NULL));
		g_assert_cmpfloat_with_epsilon (load, 0.4, 1e-6);
		g_assert_cmpfloat_with_epsilon (fabs (at[0]), 0.05, 1e-12);
	}
	/* off its middle: four bolts at 0.0707 m, the elastic method: V / 4 and T r /
	 * (4 r2) at 45 degrees to each other */
	torque[2] = 0.2 * strength * 0.0707107;
	force[0] = 0.2 * strength;
	lrg_fastened_load (four, force, torque, 0.01);
	physics_check ("joints", "the worst of four bolts, loaded off their middle", "elastic method, by hand", "",
	               hypot (0.2 + 0.2 * 0.7071068, 0.2 * 0.7071068), lrg_fastened_get_load (four), 0.01);
	/* more than all of them bear: they all go, one after the other */
	force[0] = 1.1 * strength;
	g_assert_cmpuint (lrg_fastened_load (four, force, none, 0.01), ==, 4);
	g_assert_cmpuint (lrg_fastened_get_left (four), ==, 0);
	g_assert_cmpfloat (lrg_fastened_get_strength (four, TRUE), ==, 0.0);
	g_assert_cmpstr (lrg_fastened_get_way (four), ==, "is cut through");
	g_assert_cmpuint (lrg_fastened_load (four, force, none, 0.01), ==, 0);
	lrg_fastened_repair (four);
	g_assert_cmpuint (lrg_fastened_get_left (four), ==, 4);

	/* a board that is pried off: the nails at its edge go first and the rest may
	 * follow; what is left bears it all */
	force[0] = 0.0;
	torque[2] = 0.0;
	force[2] = 0.6 * lrg_fastened_get_strength (wide, TRUE);
	lrg_fastened_load (wide, force, torque, 0.01);
	for (i = 0; i < 4; i++)
	{
		lrg_fastened_get_part (wide, i, NULL, &load, NULL);
		sum += load / 4.0;
	}
	g_assert_cmpfloat_with_epsilon (sum, 0.6, 1e-6);
	torque[1] = 0.15 * force[2];
	i = lrg_fastened_load (wide, force, torque, 0.01);
	g_assert_cmpuint (i, >, 0);
	/* pressed together nothing pulls at the nails */
	lrg_fastened_repair (wide);
	force[2] = -1e6;
	g_assert_cmpuint (lrg_fastened_load (wide, force, none, 0.01), ==, 0);
	g_assert_cmpfloat (lrg_fastened_get_load (wide), ==, 0.0);
}

/* Loads that stay break wood that bore them for a while. */
static void
test_time (void)
{
	g_autoptr(LrgFastened) heavy = make_joint ("nail", "pine", "pine", 2, 2);
	g_autoptr(LrgFastened) light = make_joint ("nail", "pine", "pine", 2, 2);
	g_autoptr(LrgFastened) bolts = make_joint ("bolt", "steel", "steel", 2, 2);
	const gdouble          day = 86400.0;
	gdouble                force[3] = { 0.0, 0.0, 0.0 };
	gdouble                lasted = 0.0;
	gdouble                slip;

	force[0] = 0.75 * lrg_fastened_get_strength (heavy, FALSE);
	while (lrg_fastened_get_left (heavy) == 4 && lasted < 1000.0 * day)
	{
		lrg_fastened_load (heavy, force, none, 600.0);
		lasted += 600.0;
	}
	g_assert_cmpuint (lrg_fastened_get_left (heavy), ==, 0);
	/* Gerhards (1977): 90.4 - 6.3 log10 of the hours, in percent; ours counts from
	 * tests of five minutes, where his line has 97 % */
	physics_check ("joints", "a nailed joint at three quarters of its strength", "Gerhards (1977): 6.3 % a decade", "log10 s", log10 (300.0) + 0.25 / 0.063, log10 (lasted), 0.02);
	force[0] = 0.4 * lrg_fastened_get_strength (light, FALSE);
	g_assert_cmpuint (lrg_fastened_load (light, force, none, 50.0 * 365.0 * day), ==, 0);
	slip = lrg_fastened_get_slip (light);
	g_assert_cmpfloat (slip, >, 0.0);
	g_assert_cmpfloat (slip, <, 0.001);
	force[0] = 0.9 * lrg_fastened_get_strength (bolts, FALSE);
	g_assert_cmpuint (lrg_fastened_load (bolts, force, none, 1000.0 * 365.0 * day), ==, 0);
}

static void
test_wears (void)
{
	g_autoptr(LrgFastened) nails = make_joint ("nail", "pine", "pine", 2, 2);
	g_autoptr(LrgFastened) weld = make_joint ("weld", "steel", "steel", 8, 1);
	const gdouble          pull = lrg_fastened_get_strength (nails, TRUE);
	const gdouble          shear = lrg_fastened_get_strength (nails, FALSE);
	const gdouble          new_weld = lrg_fastened_get_strength (weld, FALSE);
	gdouble                force[3] = { 0.0, 0.0, 0.0 };
	guint                  i;

	/* back and forth: they work loose, and come out easier */
	for (i = 0; i < 100; i++)
	{
		force[0] = (i % 2 == 0 ? 0.6 : -0.6) * shear;
		lrg_fastened_load (nails, force, none, 0.1);
	}
	g_assert_cmpfloat (lrg_fastened_get_looseness (nails), >, 0.5);
	g_assert_cmpfloat (lrg_fastened_get_strength (nails, TRUE), <, 0.5 * pull);
	/* rust takes a millimetre of a throat of four */
	lrg_fastened_set_state (weld, NAN, NAN, 0.0, 0.0, 0.001);
	g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (weld, FALSE), 0.75 * new_weld, 1.0);
	lrg_fastened_set_state (weld, 293.15, 0.0, 0.0, 0.0, 0.005);
	g_assert_cmpfloat (lrg_fastened_get_strength (weld, FALSE), ==, 0.0);
	force[0] = 1.0;
	g_assert_cmpuint (lrg_fastened_load (weld, force, none, 0.1), ==, 8);
}

/* A weld that is torn open from one end. */
static void
test_tears (void)
{
	g_autoptr(LrgFastened) seam = make_joint ("seam", "polyester", "polyester", 32, 1);
	g_autoptr(LrgAirPulse) sound = NULL;
	LrgSoundingPlate       plate;
	const gfloat           at[3] = { 0.0f, 0.0f, 0.0f };
	gdouble                force[3] = { 0.0, 0.0, 0.0 };
	gdouble                torque[3] = { 0.0, 0.0, 0.0 };
	gdouble                pull = 0.0;
	guint                  first;
	guint                  i;

	g_assert_null (lrg_fastened_make_sound (seam, NULL, at, 0.0));
	/* pulled at its end: far less than the whole seam bears opens it */
	do
	{
		pull += 0.002 * lrg_fastened_get_strength (seam, TRUE);
		force[2] = pull;
		torque[1] = 1.55 * pull;
		first = lrg_fastened_load (seam, force, torque, 0.01);
	} while (first == 0);
	g_assert_cmpfloat (pull, <, 0.45 * lrg_fastened_get_strength (seam, TRUE) * 32.0 / MAX (lrg_fastened_get_left (seam), 1u));
	/* it began at that end */
	if (lrg_fastened_get_left (seam) > 0)
	{
		guint ends[2] = { 0, 0 };

		for (i = 0; i < 8; i++)
		{
			ends[0] += lrg_fastened_get_part (seam, i, NULL, NULL, NULL);
			ends[1] += lrg_fastened_get_part (seam, 31u - i, NULL, NULL, NULL);
		}
		g_assert_cmpuint (ends[0], !=, ends[1]);
	}
	lrg_sounding_plate_init (&plate, NULL, 1.0, 0.5, 0.02);
	sound = lrg_fastened_make_sound (seam, &plate, at, 1.0);
	g_assert_nonnull (sound);
	g_assert_null (lrg_fastened_make_sound (seam, &plate, at, 1.0));
}

/* A short shelf on three brackets: when one goes, its load goes to the others. */
static void
test_structure (void)
{
	g_autoptr(LrgStressSolver) solver = lrg_stress_solver_new ();
	LrgFastened               *joints[3];
	const gdouble              up[3] = { 0.0, 1.0, 0.0 };
	const gdouble              gravity[3] = { 0.0, -9.81, 0.0 };
	guint                      nodes[3];
	guint                      bonds[3];
	guint                      ceiling;
	guint                      i;
	guint                      gone = 0;
	guint                      round;
	const gdouble              top[3] = { 0.0, 1.0, 0.0 };
	gdouble                    mass;

	lrg_stress_solver_set_gravity (solver, gravity);
	ceiling = lrg_stress_solver_add_node (solver, top, 1.0, 1.0, TRUE);
	for (i = 0; i < 3; i++)
	{
		joints[i] = make_joint ("nail", "pine", "pine", 2, 2);
		if (i == 1)
			lrg_fastened_set_state (joints[i], NAN, NAN, NAN, NAN, 0.0008);        /* rusty nails */
	}
	mass = 0.6 * lrg_fastened_get_strength (joints[0], TRUE) / 9.81;
	for (i = 0; i < 3; i++)
	{
		const gdouble at[3] = { 0.05 * i - 0.05, 0.0, 0.0 };
		const gdouble centroid[3] = { 0.05 * i - 0.05, 0.5, 0.0 };

		nodes[i] = lrg_stress_solver_add_node (solver, at, mass, 0.1 * mass, FALSE);
		bonds[i] = lrg_stress_solver_add_bond (solver, ceiling, nodes[i], centroid, up, 0.01, 1e12, 1e12, 1e12);
		if (i > 0)
		{
			const gdouble along[3] = { 1.0, 0.0, 0.0 };
			const gdouble middle[3] = { 0.05 * i - 0.075, 0.0, 0.0 };

			lrg_stress_solver_add_bond (solver, nodes[i - 1], nodes[i], middle, along, 0.01, 1e12, 1e12, 1e12);
		}
	}
	for (round = 0; round < 10; round++)
	{
		guint now = 0;

		lrg_stress_solver_solve (solver);
		for (i = 0; i < 3; i++)
			now += lrg_fastened_load_bond (joints[i], solver, bonds[i], 120.0);
		gone += now;
		for (i = 0; i < 3; i++)
			g_test_message ("round %u: %u of joint %u left, load %.3f", round, lrg_fastened_get_left (joints[i]), i, lrg_fastened_get_load (joints[i]));
		if (now == 0)
			break;
	}
	g_assert_true (lrg_stress_solver_is_bond_broken (solver, bonds[1]));
	/* half as much again for the other two, and some prying; they hold */
	g_assert_cmpuint (gone, ==, 4);
	g_assert_cmpfloat (lrg_fastened_get_load (joints[0]), >=, 0.9);
	g_assert_cmpfloat (lrg_fastened_get_load (joints[0]), <, 1.05);
	for (i = 0; i < 3; i++)
		g_object_unref (joints[i]);
}

/* ==== planks ==== */

static LrgJoinedBeam *
make_beam (const gchar *law,
           guint        columns)
{
	LrgJoinedBeam          *beam = lrg_joined_beam_new (2.4, 0.145);
	g_autoptr(LrgStuff)     pine = test_stuff ("pine", NULL);
	g_autoptr(LrgFastening) fastening = law != NULL ? lrg_fastening_new (law) : NULL;
	guint                   i;

	if (g_strcmp0 (law, "nail") == 0)
		lrg_fastening_set_number (fastening, "length", 0.08);
	for (i = 0; i < 3; i++)
		lrg_joined_beam_add_plank (beam, pine, 0.028);
	lrg_joined_beam_set_fastening (beam, fastening, columns, 2);
	return beam;
}

static LrgFasteningHold *
hold_spring (const LrgFasteningCase *what,
             gpointer                user_data)
{
	LrgFasteningHold *hold = lrg_fastening_hold_new ();

	hold->shear = 4e4;
	hold->shear_stiffness = 5e5;
	return hold;
}

static void
test_planks (void)
{
	const gdouble            ei = 11e9 * 0.145 * pow (0.028, 3.0) / 12.0;
	const gdouble            ea = 11e9 * 0.145 * 0.028;
	const gdouble            l = 2.4;
	const gdouble            q = 200.0;
	g_autoptr(LrgJoinedBeam) loose = make_beam (NULL, 0);
	g_autoptr(LrgJoinedBeam) glued = make_beam ("glue", 48);
	g_autoptr(LrgJoinedBeam) sprung = NULL;
	gdouble                  gamma;
	gdouble                  most[3];
	guint                    b;

	lrg_joined_beam_set_load (loose, 0.0, 0.5, 0.0, q);
	lrg_joined_beam_set_load (glued, 0.0, 0.5, 0.0, q);
	g_assert_cmpuint (lrg_joined_beam_step (loose, 0.0), ==, 0);
	g_assert_cmpuint (lrg_joined_beam_step (glued, 0.0), ==, 0);
	physics_check ("joints", "three loose planks of 28 mm over 2.4 m sag by", "5 q l4 / 384 (3 E I)", "mm", 1e3 * 5.0 * q * pow (l, 4.0) / (384.0 * 3.0 * ei),
	               1e3 * lrg_joined_beam_get_deflection (loose, 0.5), 0.01);
	physics_check ("joints", "glued", "a ninth of that", "mm", 1e3 * 5.0 * q * pow (l, 4.0) / (384.0 * 27.0 * ei), 1e3 * lrg_joined_beam_get_deflection (glued, 0.5), 0.02);
	/* an edge load: P l3 / 48 E I */
	lrg_joined_beam_set_load (loose, 300.0, 0.5, 0.0, 0.0);
	lrg_joined_beam_step (loose, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_joined_beam_get_deflection (loose, 0.5), 300.0 * pow (l, 3.0) / (48.0 * 3.0 * ei), 1e-5);
	/* the ends of a loose stack are stepped: each plank turns for itself */
	g_assert_cmpfloat (fabs (lrg_joined_beam_get_shift (loose, 2, 0.0)), <, 1e-6);

	/* Eurocode 5, annex B, three layers with springs of 1 kN/mm each 5 cm: gamma =
	 * 1 / (1 + pi2 E A s / (K l2)), E I = 3 E I0 + 2 gamma E A a2 */
	lrg_fastening_register_law ("spring", hold_spring, NULL, NULL);
	sprung = make_beam ("spring", 48);
	lrg_joined_beam_set_load (sprung, 0.0, 0.5, 0.0, q);
	lrg_joined_beam_step (sprung, 0.0);
	gamma = 1.0 / (1.0 + G_PI * G_PI * ea * 0.05 / (1e6 * l * l));
	physics_check ("joints", "planks held by springs", "Eurocode 5, annex B (Moehler)", "mm", 1e3 * 5.0 * q * pow (l, 4.0) / (384.0 * (3.0 * ei + 2.0 * gamma * ea * 0.028 * 0.028)),
	               1e3 * lrg_joined_beam_get_deflection (sprung, 0.5), 0.02 * 1e3 * lrg_joined_beam_get_deflection (sprung, 0.5));

	/* what slides most does so at the ends, and the outer planks work hardest in
	 * the middle */
	{
		gdouble load[2];
		gdouble slip;
		gdouble at;

		g_assert_true (lrg_joined_beam_get_fastened (sprung, 0, 0, &at, &load[0], &slip));
		g_assert_cmpfloat (at, <, 0.02);
		g_assert_cmpfloat (slip, ==, 0.0);
		lrg_joined_beam_get_fastened (sprung, 0, 23, NULL, &load[1], NULL);
		g_assert_cmpfloat (load[0], >, 5.0 * load[1]);
		g_assert_cmpfloat (lrg_joined_beam_get_stress (sprung, 0, 0.5), >, lrg_joined_beam_get_stress (sprung, 1, 0.5));
		g_assert_cmpfloat (lrg_joined_beam_get_stress (sprung, 0, 0.5), >, 2.0 * lrg_joined_beam_get_stress (sprung, 0, 0.05));
	}
	/* ever more on it, ten kilos a second */
	for (b = 0; b < 3; b++)
	{
		g_autoptr(LrgJoinedBeam) beam = make_beam (b == 0 ? NULL : b == 1 ? "nail" : "glue", b == 2 ? 48 : 12);
		const gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
		gdouble                  load = 0.0;
		gdouble                  sag = 0.0;
		guint                    sounds = 0;

		while (lrg_joined_beam_get_broken (beam, NULL) < 3 && load < 5e4)
		{
			g_autoptr(LrgAirPulse) sound = NULL;

			load += 9.81;
			lrg_joined_beam_set_load (beam, load, 0.5, 0.1, 0.0);
			lrg_joined_beam_step (beam, 0.1);
			if (lrg_joined_beam_get_broken (beam, NULL) == 0)
				sag = lrg_joined_beam_get_deflection (beam, 0.5);
			sound = lrg_joined_beam_make_sound (beam, at, 0.0);
			sounds += sound != NULL;
		}
		most[b] = load;
		g_test_message ("%s: down at %.0f kg, bent by %.0f mm, %.0f %% of the joints left, %u sounds", b == 0 ? "loose" : b == 1 ? "nailed" : "glued", load / 9.81, 1e3 * sag,
		                100.0 * lrg_joined_beam_get_left (beam), sounds);
		g_assert_cmpuint (sounds, >, 0);
		g_assert_true (lrg_joined_beam_plank_is_broken (beam, 0));
		g_assert_cmpuint (lrg_joined_beam_get_n_planks (beam), ==, 3);
	}
	/* 50 MPa and somewhat more for a load of a second: 3 b h2 / 6 loose, b (3h)2 / 6
	 * glued */
	physics_check ("joints", "three loose planks break under", "4 x 3 s b h2 / 6 l", "kg", 1.1 * 4.0 * 3.0 * 50e6 * 0.145 * 0.028 * 0.028 / (6.0 * 2.35) / 9.81, most[0] / 9.81, 45.0);
	g_assert_cmpfloat (most[1], >, 1.1 * most[0]);
	g_assert_cmpfloat (most[2], >, 2.0 * most[0]);
	g_assert_cmpfloat (most[2], >, 1.2 * most[1]);
}

/* ==== laws and files ==== */

static LrgFasteningHold *
hold_magnet (const LrgFasteningCase *what,
             gpointer                user_data)
{
	LrgFasteningHold *hold = lrg_fastening_hold_new ();

	(*(guint *) user_data)++;
	/* only what is heavy enough to be iron, says this game */
	hold->pull = lrg_stuff_ask_or (what->far, "density", 0.0) > 7000.0 ? lrg_fastening_get_number (what->fastening, "force", 50.0) : 0.0;
	hold->shear = 0.2 * hold->pull;
	lrg_fastening_hold_set_ways (hold, "lets go", "slides off");
	return hold;
}

static LrgFasteningHold *
hold_nothing (const LrgFasteningCase *what,
              gpointer                user_data)
{
	return NULL;
}

static void
count_free (gpointer data)
{
	(*(guint *) data) += 1000;
}

static void
test_laws (void)
{
	static const gchar *const bad[] = { "type: material\nlaw: nail\n", "type: fastening\nlaw: prayer\n", "type: fastening\n", "type: fastening\nlaw: nail\ndiameter: thick\n",
	                                    "type: fastening\nlaw: nail\nof: unobtainium\n", "[]" };
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgFastened)  joint = NULL;
	g_autoptr(LrgFastening) magnet = NULL;
	g_autoptr(LrgFastening) nail = NULL;
	g_autoptr(LrgFastening) again = NULL;
	g_auto(GStrv)           laws = NULL;
	g_autofree gchar       *text = NULL;
	g_autofree gchar       *folder = NULL;
	g_autofree gchar       *path = NULL;
	g_autoptr(LrgFasteningHold) copy = NULL;
	g_autoptr(LrgFasteningHold) hold = NULL;
	guint                   calls = 0;
	guint                   i;

	lrg_fastening_register_law ("magnet", hold_magnet, &calls, count_free);
	laws = lrg_fastening_list_laws ();
	g_assert_cmpuint (g_strv_length (laws), ==, 11);
	g_assert_true (g_strv_contains ((const gchar *const *) laws, "magnet"));
	joint = make_joint ("magnet", "steel", "steel", 1, 1);
	g_assert_cmpfloat (lrg_fastened_get_strength (joint, TRUE), ==, 50.0);
	g_assert_cmpuint (calls, >, 0);
	{
		const gdouble force[3] = { 0.0, 0.0, 60.0 };

		g_assert_cmpuint (lrg_fastened_load (joint, force, none, 0.1), ==, 1);
		g_assert_cmpstr (lrg_fastened_get_way (joint), ==, "lets go");
	}
	magnet = lrg_fastening_new_from_data ("type: fastening\nlaw: magnet\nforce: 80\n", -1, NULL, NULL, &error);
	g_assert_no_error (error);
	hold = hold_of (magnet, "pine", 0.01, "steel", 0.01, 0.0, 0.0);
	g_assert_cmpfloat (hold->pull, ==, 80.0);
	copy = lrg_fastening_hold_copy (hold);
	g_assert_cmpstr (copy->shear_way, ==, "slides off");
	/* a law may be put in the place of another; the old one is freed */
	lrg_fastening_register_law ("magnet", hold_nothing, NULL, NULL);
	g_assert_cmpuint (calls, >=, 1000);
	g_clear_pointer (&hold, lrg_fastening_hold_free);
	hold = hold_of (magnet, "pine", 0.01, "steel", 0.01, 0.0, 0.0);
	g_assert_cmpfloat (hold->pull, ==, 0.0);

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_assert_null (lrg_fastening_new_from_data (bad[i], -1, test_stuff, NULL, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	nail = lrg_fastening_new_from_data ("type: fastening\nname: rail spike\nlaw: nail\nof: steel\ndiameter: 0.016\nlength: 0.16\n", -1, test_stuff, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_fastening_get_law (nail), ==, "nail");
	g_assert_cmpfloat (lrg_fastening_get_number (nail, "diameter", 0.0), ==, 0.016);
	g_assert_cmpfloat (lrg_stuff_ask (lrg_fastening_get_stuff (nail), "tensile-strength"), ==, 360e6);
	i = lrg_fastening_get_revision (nail);
	lrg_fastening_set_number (nail, "head", 0.03);
	lrg_fastening_set_number (nail, "gone", 1.0);
	lrg_fastening_set_number (nail, "gone", NAN);
	g_assert_cmpuint (lrg_fastening_get_revision (nail), >, i);
	text = lrg_fastening_to_data (nail);
	folder = g_dir_make_tmp ("lrg-spike-XXXXXX", &error);
	g_assert_no_error (error);
	path = g_build_filename (folder, "lrg-spike.fastening.yaml", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	again = lrg_fastening_new_from_file (path, test_stuff, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_fastening_get_number (again, "head", 0.0), ==, 0.03);
	g_assert_cmpfloat (lrg_fastening_get_number (again, "gone", 7.0), ==, 7.0);
	g_assert_cmpint (g_unlink (path), ==, 0);
	g_assert_cmpint (g_rmdir (folder), ==, 0);
	g_assert_null (lrg_fastening_new_from_file ("/nowhere/at/all", NULL, NULL, &error));
	g_assert_cmpuint (lrg_fastening_error_quark (), !=, 0);
}

static void
test_saved (void)
{
	g_autoptr(LrgFastened)    joint = make_joint ("nail", "pine", "pine", 3, 2);
	g_autoptr(LrgFastened)    again = make_joint ("nail", "pine", "pine", 3, 2);
	g_autoptr(LrgFastened)    other = make_joint ("nail", "pine", "pine", 3, 1);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) empty = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	gdouble                   force[3] = { 0.0, 0.0, 0.0 };
	guint                     i;

	force[0] = 0.8 * lrg_fastened_get_strength (joint, FALSE);
	for (i = 0; i < 1000; i++)
		lrg_fastened_load (joint, force, none, 60.0);
	lrg_fastened_save_state (joint, buffer);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_fastened_load_state (again, buffer, &error));
	g_assert_no_error (error);
	/* both go on alike to the end */
	for (i = 0; i < 100000 && lrg_fastened_get_left (joint) > 0; i++)
	{
		g_assert_cmpuint (lrg_fastened_load (joint, force, none, 60.0), ==, lrg_fastened_load (again, force, none, 60.0));
		g_assert_cmpfloat (lrg_fastened_get_slip (joint), ==, lrg_fastened_get_slip (again));
	}
	g_assert_cmpuint (lrg_fastened_get_left (again), ==, 0);
	lrg_state_buffer_rewind (buffer);
	g_assert_false (lrg_fastened_load_state (other, buffer, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_false (lrg_fastened_load_state (other, empty, &error));
	g_assert_nonnull (error);
	g_assert_cmpuint (lrg_fastened_get_left (other), ==, 3);
}

/* Whatever goes in, numbers come out. */
static void
test_extremes (void)
{
	g_auto(GStrv) laws = lrg_fastening_list_laws ();
	guint64       seed = 7;
	guint         l;
	guint         i;

	for (l = 0; laws[l] != NULL; l++)
		for (i = 0; i < 300; i++)
		{
			g_autoptr(LrgFastening) fastening = lrg_fastening_new (laws[l]);
			g_autoptr(LrgStuff)     stuff = lrg_stuff_new ();
			g_autoptr(LrgFastened)  joint = NULL;
			gdouble                 force[3];
			gdouble                 torque[3];
			guint                   k;
			lrg_stuff_set_number (stuff, "density", test_pick (&seed));
			lrg_stuff_set_number (stuff, "stiffness", test_pick (&seed));
			lrg_stuff_set_number (stuff, "tensile-strength", test_pick (&seed));
			lrg_stuff_set_number (stuff, "shear-strength", test_pick (&seed));
			lrg_stuff_set_number (stuff, "strain-at-break", test_pick (&seed));
			lrg_stuff_set_number (stuff, "grain-ratio", test_pick (&seed));
			lrg_fastening_set_number (fastening, "diameter", test_pick (&seed));
			lrg_fastening_set_number (fastening, "length", test_pick (&seed));
			lrg_fastening_set_number (fastening, "layer", test_pick (&seed));
			if (i % 2 == 0)
				lrg_fastening_set_stuff (fastening, NULL, stuff);
			joint = lrg_fastened_new (fastening, stuff, test_pick (&seed), stuff, test_pick (&seed));
			lrg_fastened_set_layout (joint, i % 5, i % 3, test_pick (&seed), test_pick (&seed));
			lrg_fastened_set_grain (joint, test_pick (&seed), test_pick (&seed), test_pick (&seed));
			lrg_fastened_set_state (joint, test_pick (&seed), test_pick (&seed), test_pick (&seed), test_pick (&seed), test_pick (&seed));
			for (k = 0; k < 3; k++)
			{
				force[k] = test_pick (&seed);
				torque[k] = test_pick (&seed);
			}
			lrg_fastened_load (joint, force, torque, test_pick (&seed));
			lrg_fastened_load (joint, force, torque, test_pick (&seed));
			g_assert_cmpuint (lrg_fastened_get_left (joint), <=, lrg_fastened_get_count (joint));
			g_assert_true (isfinite (lrg_fastened_get_strength (joint, i % 2 == 0)));
			g_assert_true (isfinite (lrg_fastened_get_slip (joint)));
			g_assert_true (isfinite (lrg_fastened_get_load (joint)));
			g_assert_true (isfinite (lrg_fastened_get_looseness (joint)));
		}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/substance/joints/bars", test_bars);
	g_test_add_func ("/substance/joints/weld", test_weld);
	g_test_add_func ("/substance/joints/bonds", test_bonds);
	g_test_add_func ("/substance/joints/shares", test_shares);
	g_test_add_func ("/substance/joints/time", test_time);
	g_test_add_func ("/substance/joints/wears", test_wears);
	g_test_add_func ("/substance/joints/tears", test_tears);
	g_test_add_func ("/substance/joints/structure", test_structure);
	g_test_add_func ("/substance/joints/laws", test_laws);
	g_test_add_func ("/substance/joints/planks", test_planks);
	g_test_add_func ("/substance/joints/saved", test_saved);
	g_test_add_func ("/substance/joints/extremes", test_extremes);
	return g_test_run ();
}
