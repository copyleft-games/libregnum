/* test-failure.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What happens to things under a load, against published tests and formulas.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "failure-fixture.h"
#include "lrg-physics-check.h"

static gdouble
limit_of (const Stuff   *stuff,
          gdouble        thickness,
          const LrgLoad *load)
{
	return strike_one (stuff, thickness, load).limit;
}

/* Borvik et al. 2001, 2002: rods of hard steel, 197 g and 20 mm across, on 12 mm of
 * Weldox 460 E, as printed in arXiv:1205.1428, table 4. */
static void
test_steel_rods (void)
{
	LrgLoad        rod;
	LrgFailureMark mark;

	lrg_load_init_projectile (&rod, LRG_LOAD_NOSE_POINTED, 0.197, 0.02, 350.0, 1.9e9);
	mark = strike_one (&stuff_weldox, 0.012, &rod);
	g_assert_cmpstr (mark.name, ==, "hole");
	physics_check ("bullets", "Limit of a pointed rod of 197 g, 20 mm, on 12 mm of Weldox 460 E", "Børvik et al. 2002, measured", "m/s",
	               290.6, mark.limit, 15.0);
	/* Recht and Ipson without a plug */
	g_assert_cmpfloat (fabs (mark.speed_out - sqrt (350.0 * 350.0 - mark.limit * mark.limit)), <, 0.5);

	rod.nose = LRG_LOAD_NOSE_FLAT;
	mark = strike_one (&stuff_weldox, 0.012, &rod);
	g_assert_cmpstr (mark.name, ==, "plug");
	physics_check ("bullets", "Limit of the same rod with a flat nose", "Børvik et al. 2001, measured", "m/s", 184.5, mark.limit, 10.0);
	/* the plug has the size of the rod and its speed */
	g_assert_cmpfloat (fabs (mark.back_mass - 7850.0 * G_PI * 1e-4 * 0.012), <, 1e-4);
	g_assert_cmpfloat (fabs (mark.back_speed - mark.speed_out), <, 1e-6);
	{
		const gdouble share = 0.197 / (0.197 + mark.back_mass);

		physics_check ("bullets", "Speed of rod and plug after 350 m/s", "the rule itself: Recht and Ipson 1963", "m/s",
		               share * sqrt (350.0 * 350.0 - mark.limit * mark.limit), mark.speed_out, 1.0);
	}
	/* just below: a dent and no hole */
	rod.speed = 0.95 * mark.limit;
	mark = strike_one (&stuff_weldox, 0.012, &rod);
	g_assert_false (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_DENT);
}

static void
test_steel_bullets (void)
{
	LrgLoad        load;
	LrgFailureMark mark;

	load_9mm (&load, 370.0);
	mark = strike_one (&stuff_mild_steel, 0.002, &load);
	g_assert_true (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_HOLE);
	g_assert_cmpuint (mark.petals, >=, 4);
	/* the steel of that paper is stronger: 466 + 338 e^0.71 MPa, which necks at 482, and
	 * 1 + 0.031 ln of the rate, 1.21 at a thousand a second.  The rule of UFC 4-023-07 says 300 m/s for mild
	 * steel, so what was measured there and that rule do not agree with each other either */
	{
		Stuff paper = stuff_mild_steel;
		guint i;

		for (i = 0; paper.numbers[i].property != NULL; i++)
			if (g_str_equal (paper.numbers[i].property, "yield-strength"))
				paper.numbers[i].value = 1.21 * 466e6;
			else if (g_str_equal (paper.numbers[i].property, "tensile-strength"))
				paper.numbers[i].value = 1.21 * 482e6;
			else if (g_str_equal (paper.numbers[i].property, "rate-constant"))
				paper.numbers[i].value = 1e30;
		load.mass = 0.0085;
		mark = strike_one (&paper, 0.002, &load);
		physics_check ("bullets", "9 mm at 370 m/s behind 2 mm of their steel", "J. Eng. Sust. Dev. 29 (2025), one measured", "m/s", 253.0, mark.speed_out, 45.0);
		load.mass = 0.008;
	}
	/* a pistol bullet flattens on 5 mm and dents it by some millimetres */
	mark = strike_one (&stuff_mild_steel, 0.005, &load);
	g_assert_false (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_DENT);
	g_assert_cmpfloat (mark.dent_depth, >, 0.0005);
	g_assert_cmpfloat (mark.dent_depth, <, 0.008);
	g_assert_cmpfloat (mark.diameter_out, >, 0.012);
	/* and leaves a thick one as good as whole */
	mark = strike_one (&stuff_mild_steel, 0.03, &load);
	g_assert_false (mark.through);
	g_assert_cmpfloat (mark.dent_depth, <, 0.0003);
	/* Hub, Komenda and Novak, Advances in Military Technology 7 (2012): 7.5 g of
	 * 9 mm Luger on 1.2 mm of 2024-T3, by a high-speed camera; the bullet hardly
	 * deforms.  Below 95 m/s (worked out there) it sticks. */
	load.mass = 0.0075;
	load.speed = 390.0;
	mark = strike_one (&stuff_2024, 0.0012, &load);
	physics_check ("bullets", "9 mm at 390 m/s behind 1.2 mm of 2024-T3", "Hub et al. 2012, measured", "m/s", 375.0, mark.speed_out, 10.0);
	g_assert_cmpfloat (mark.diameter_out, <, 0.0095);
	physics_check ("bullets", "Limit of the same", "Hub et al. 2012, worked out there", "m/s", 95.0, mark.limit, 15.0);
	load.speed = 159.0;
	mark = strike_one (&stuff_2024, 0.0012, &load);
	physics_check ("bullets", "The same at 159 m/s", "Hub et al. 2012, measured", "m/s", 117.0, mark.speed_out, 20.0);
	load.speed = 101.0;
	mark = strike_one (&stuff_2024, 0.0012, &load);
	physics_check ("bullets", "The same at 101 m/s", "Hub et al. 2012, measured", "m/s", 40.0, mark.speed_out, 20.0);
	/* UFC 4-023-07, table 5-3: 14 mm of mild steel stop .308 ball of UL 752 level 5 */
	load_308 (&load, 838.0);
	{
		gdouble low = 0.0;
		gdouble high = 0.1;

		while (high - low > 1e-5)
		{
			const gdouble h = 0.5 * (low + high);

			if (strike_one (&stuff_mild_steel, h, &load).through)
				low = h;
			else
				high = h;
		}
		physics_check ("bullets", "Mild steel that stops .308 ball at 838 m/s", "UFC 4-023-07, table 5-3: 14 mm", "mm", 14.0, 1e3 * high, 2.5);
	}
	/* and 8 mm the .44 of level 3 */
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.0156, 0.0109, 411.0, 60e6);
	g_assert_false (strike_one (&stuff_mild_steel, 0.008, &load).through);
}

/* Layer-resolved ballistic outcomes in CLT (BioResources 2026): spruce of 480 kg/m3.
 * 9 mm at 312 m/s: 6 of 10 through 120 mm, none of 7 through 160 mm; .308 at 828 m/s
 * stops at 387 +- 45 mm, .223 at 971 m/s at 317 +- 59 mm. */
static void
test_wood (void)
{
	LrgLoad        load;
	LrgFailureMark mark;

	load_9mm (&load, 312.0);
	mark = strike_one (&stuff_pine, 0.52, &load);
	g_assert_true (mark.stuck);
	physics_check ("bullets", "9 mm at 312 m/s into spruce", "cross-laminated panels, 120 to 160 mm, BioResources", "mm", 140.0, 1e3 * mark.depth, 20.0);
	load_308 (&load, 827.7);
	mark = strike_one (&stuff_pine, 1.0, &load);
	physics_check ("bullets", ".308 at 828 m/s into spruce", "387 ± 45 mm, BioResources", "mm", 387.0, 1e3 * mark.depth, 45.0);
	load_223 (&load, 970.8);
	mark = strike_one (&stuff_pine, 1.0, &load);
	physics_check ("bullets", ".223 at 971 m/s into spruce", "317 ± 59 mm, BioResources", "mm", 317.0, 1e3 * mark.depth, 59.0);
	/* Balls of steel, 12.7 mm and 8.36 g, into cross-laminated spruce, pine and fir of 455
	 * kg/m3 and 2690 N (Janka), and southern pine of 548 kg/m3 and 2920 N: Sanborn et al.
	 * 2019, read off their figure 6.  How hard wood resists was fitted to these; bullets
	 * and other woods were not looked at for it. */
	{
		static const struct { gdouble density; gdouble hardness; gdouble speed; gdouble depth; gdouble spread; const gchar *name; } balls[] = {
			{ 455.0, 26.9e6, 427.0, 117.0, 25.0, "spruce, pine and fir" }, { 455.0, 26.9e6, 762.0, 262.0, 25.0, "spruce, pine and fir" },
			{ 548.0, 29.2e6, 762.0, 218.0, 35.0, "southern pine" }, { 548.0, 29.2e6, 1040.0, 298.0, 35.0, "southern pine" }
		};
		guint i;
		guint k;

		for (i = 0; i < G_N_ELEMENTS (balls); i++)
		{
			Stuff wood = stuff_pine;

			for (k = 0; wood.numbers[k].property != NULL; k++)
				if (g_str_equal (wood.numbers[k].property, "density"))
					wood.numbers[k].value = balls[i].density;
				else if (g_str_equal (wood.numbers[k].property, "hardness"))
					wood.numbers[k].value = balls[i].hardness;
			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.00836, 0.0127, balls[i].speed, 0.0);
			physics_check ("bullets", physics_words ("Ball of steel, 12.7 mm, at %.0f m/s into %s", balls[i].speed, balls[i].name), "Sanborn et al. 2019, measured (fitted to it)",
			               "mm", balls[i].depth, 1e3 * strike_one (&wood, 1.0, &load).depth, balls[i].spread);
		}
	}
	/* a board: a small hole in front, long splinters behind */
	load_9mm (&load, 370.0);
	mark = strike_one (&stuff_pine, 0.02, &load);
	g_assert_true (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SPLINTER);
	g_assert_cmpfloat (mark.split_length, >, 3.0 * mark.split_width);
	g_assert_cmpfloat (mark.scab_radius, >, 1.5 * mark.radius);
}

static void
test_concrete (void)
{
	LrgLoad        load;
	LrgFailureMark mark;
	gdouble        last = 0.0;
	gdouble        h;

	/* the rule itself: a hard projectile, NDRC 1946 in the units of Kennedy 1976 */
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_FLAT, 100.0, 0.2, 100.0, 0.0);
	{
		g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (6.0, 6.0, TRUE);
		g_autoptr(GArray)          marks = NULL;
		const gdouble              g = 3.8e-5 * 0.72 * 100.0 * pow (100.0, 1.8) / (pow (0.2, 2.8) * sqrt (34.5e6));

		(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) &stuff_concrete, 1.0, 0.0);
		marks = lrg_failure_panel_strike (panel, &load);
		physics_check ("bullets", "100 kg of steel, 20 cm across, at 100 m/s into 1 m of concrete", "the rule itself: NDRC 1946", "mm", 2.0 * sqrt (g) * 200.0,
		               1e3 * g_array_index (marks, LrgFailureMark, 0).depth, 1.0);
	}
	/* UFC 4-023-07, table 5-3: 100 mm of concrete stop .308 ball, 64 mm the .44 */
	load_308 (&load, 838.0);
	mark = strike_one (&stuff_concrete, 0.1, &load);
	g_assert_false (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_CRATER);
	g_assert_cmpfloat (mark.crater_radius, >, 0.02);
	g_assert_cmpfloat (mark.crater_radius, <, 0.06);
	g_assert_true (strike_one (&stuff_concrete, 0.04, &load).through);
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.0156, 0.0109, 411.0, 60e6);
	g_assert_false (strike_one (&stuff_concrete, 0.064, &load).through);
	/* with the ground behind it, it holds all the more */
	{
		g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.5, 0.5, TRUE);
		g_autoptr(GArray)          marks = NULL;

		load_9mm (&load, 370.0);
		lrg_failure_panel_set_backed (panel, TRUE);
		(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) &stuff_concrete, 0.05, 0.0);
		marks = lrg_failure_panel_strike (panel, &load);
		g_assert_false (g_array_index (marks, LrgFailureMark, 0).through);
		g_assert_cmpfloat (g_array_index (marks, LrgFailureMark, 0).scab_depth, ==, 0.0);
	}
	/* a cone out of the back comes before the hole does */
	load_9mm (&load, 370.0);
	mark = strike_one (&stuff_concrete, 0.03, &load);
	g_test_message ("9 mm on 30 mm: depth %g scab %g through %d limit %g", mark.depth, mark.scab_depth, mark.through, mark.limit);
	for (h = 0.01; h < 0.2; h += 0.005)
	{
		mark = strike_one (&stuff_concrete, h, &load);
		g_assert_cmpfloat (mark.limit, >=, last);
		last = mark.limit;
		if (!mark.through && mark.scab_depth > 0.0)
			break;
	}
	g_assert_cmpfloat (h, <, 0.1);
}

static void
test_glass (void)
{
	static const struct { gdouble thickness; gdouble hole; } waghmare[] = {
		/* mean of three shots each, but for those of 2.6 mm that differ by half */
		{ 0.0038, 19.5 }, { 0.0052, 18.9 }
	};
	LrgLoad        load;
	LrgFailureMark mark;
	guint          i;

	/* Osnes et al. 2021: 10.5 g with a core of 6.1 mm of hard steel through 3 x 3.8 mm
	 * of float glass on plastic: 232 m/s just get through, 519.6 leave 412.8 */
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_POINTED, 0.0105, 0.0076, 519.6, 1.9e9);
	mark = strike_one (&stuff_glass, 0.0114, &load);
	physics_check ("bullets", "7.62 mm AP at 520 m/s behind 11.4 mm of glass", "Osnes et al. 2021, laminated, measured", "m/s", 412.8, mark.speed_out, 60.0);
	physics_check ("bullets", "Limit of the same", "Osnes et al. 2021, estimated there", "m/s", 232.2, mark.limit, 35.0);
	/* Waghmare et al. 2004: holes of 8 mm soft points at 540 m/s in window panes */
	for (i = 0; i < G_N_ELEMENTS (waghmare); i++)
	{
		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.0158, 0.008, 540.0, 100e6);
		mark = strike_one (&stuff_glass, waghmare[i].thickness, &load);
		physics_check ("bullets", physics_words ("Hole of an 8 mm bullet in %.1f mm of glass", 1e3 * waghmare[i].thickness),
		               "Waghmare et al. 2004, measured", "mm", waghmare[i].hole, 2e3 * mark.radius, 3.0);
	}
	/* Vandenberghe et al. 2013: 3 to 11 cracks from 15 to 120 m/s in 1 mm of acrylic */
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.0003, 0.004, 120.0, 0.0);
	mark = strike_one (&stuff_acrylic, 0.001, &load);
	physics_check ("bullets", "Cracks in 1 mm of acrylic at 120 m/s", "Vandenberghe et al. 2013, measured", "", 11.0, mark.cracks, 2.0);
	load.speed = 56.7;
	physics_check ("bullets", "The same at 204 km/h", "Vandenberghe et al. 2013, measured", "", 8.0, strike_one (&stuff_acrylic, 0.001, &load).cracks, 1.0);
	/* 4 cm of glass stop it, and are marked: a lead bullet splashes and does not
	 * bounce, its ring of tension cracks a cone */
	load_9mm (&load, 370.0);
	mark = strike_one (&stuff_glass, 0.04, &load);
	g_assert_false (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_CRACK);
	g_assert_cmpfloat (mark.speed_out, <, 0.1 * load.speed);
	/* a marble that falls half a metre leaves it whole and does */
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.005, 0.016, 1.0, 0.0);
	mark = strike_one (&stuff_glass, 0.04, &load);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_NOTHING);
	g_assert_cmpfloat (mark.speed_out, >, 0.3 * load.speed);
	/* a bullet leaves a large pane of annealed glass standing, a tempered one never */
	load_9mm (&load, 370.0);
	g_assert_cmpint (strike_one (&stuff_glass, 0.01, &load).way, ==, LRG_FAILURE_WAY_CRACK);
	mark = strike_one (&stuff_tempered, 0.006, &load);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SHATTER);
	/* EN 12150-1: at least 40 pieces in 50 x 50 mm */
	physics_check ("bullets", "Side of a crumb of tempered glass", "set by it: EN 12150-1, 40 in 5 x 5 cm", "mm", 7.9, 1e3 * mark.fragment_size, 0.5);
}

static void
test_soft (void)
{
	LrgLoad        load;
	LrgFailureMark mark;

	load_9mm (&load, 370.0);
	mark = strike_one (&stuff_rubber, 0.02, &load);
	g_assert_true (mark.through);
	/* the hole closes behind it */
	g_assert_cmpfloat (mark.open_radius, <, 0.25 * 0.0045);
	g_assert_cmpfloat (mark.speed_out, >, 250.0);
	g_assert_cmpfloat (mark.speed_out, <, 350.0);
	mark = strike_one (&stuff_rubber, 0.6, &load);
	g_assert_true (mark.stuck);
	/* a rubber ball's worth of speed comes back from rubber */
	load.speed = 5.0;
	mark = strike_one (&stuff_rubber, 0.02, &load);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_NOTHING);
	g_assert_cmpfloat (mark.speed_out, >, 1.0);
	g_assert_cmpfloat (mark.turn, >, 3.0);
}

/* US patent 7968475: 9 mm FMJ of 124 grain on aramid cloth, V50 of 483 m/s at 4.88
 * kg/m2 and 488 m/s at 5.23 kg/m2; the fragment of 17 grain, 558 and 577.  The curve was
 * fitted to these.  US patent 8443706 was not looked at for it: Kevlar KM2, which is 1.091
 * times as good by Cunniff's own number (682 for 625 m/s), .44 Magnum and the fragment. */
static void
test_cloth (void)
{
	static const struct { const gchar *what; gdouble weight; gdouble mass; gdouble wide; LrgLoadNose nose; gdouble strength; gboolean km2; gdouble measured; gdouble allowed; } shots[] = {
		{ "9 mm on 4.88 kg/m² of aramid, half get through", 4.88, 0.00804, 0.009, LRG_LOAD_NOSE_ROUND, 1e8, FALSE, 483.0, 25.0 },
		{ "The same, 5.23 kg/m²", 5.23, 0.00804, 0.009, LRG_LOAD_NOSE_ROUND, 1e8, FALSE, 488.0, 25.0 },
		{ "A fragment of 1.1 g on 4.88 kg/m²", 4.88, 0.0011, 0.00546, LRG_LOAD_NOSE_FLAT, 1e9, FALSE, 558.0, 25.0 },
		{ "The same, 5.23 kg/m²", 5.23, 0.0011, 0.00546, LRG_LOAD_NOSE_FLAT, 1e9, FALSE, 577.0, 25.0 },
		{ ".44 Magnum on 5.0 kg/m² of KM2", 5.0, 0.01555, 0.0109, LRG_LOAD_NOSE_ROUND, 6e7, TRUE, 478.0, 40.0 },
		{ "A fragment of 1.1 g on 5.17 kg/m² of KM2", 5.17, 0.0011, 0.00546, LRG_LOAD_NOSE_FLAT, 1e9, TRUE, 620.0, 25.0 }
	};
	LrgLoad        load;
	LrgFailureMark mark;
	guint          i;
	guint          k;

	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		Stuff cloth = stuff_aramid;

		for (k = 0; shots[i].km2 && cloth.numbers[k].property != NULL; k++)
			if (g_str_equal (cloth.numbers[k].property, "tensile-strength"))
				cloth.numbers[k].value *= pow (682.0 / 625.0, 3.0);
		lrg_load_init_projectile (&load, shots[i].nose, shots[i].mass, shots[i].wide, 436.0, shots[i].strength);
		physics_check ("bullets", shots[i].what, shots[i].km2 ? "US patent 8443706, measured" : "US patent 7968475, measured (fitted to it)", "m/s",
		               shots[i].measured, limit_of (&cloth, shots[i].weight / 800.0, &load), shots[i].allowed);
	}
	load_9mm (&load, 436.0);
	mark = strike_one (&stuff_aramid, 4.88 / 800.0, &load);
	g_assert_false (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_DENT);
	/* Cunniff: with the cube root of what the thread takes times the speed of sound */
	{
		Stuff strong = stuff_aramid;
		guint i;

		for (i = 0; strong.numbers[i].property != NULL; i++)
			if (g_str_equal (strong.numbers[i].property, "tensile-strength"))
				strong.numbers[i].value *= 2.0;
		physics_check ("bullets", "Limit with thread twice as strong, times", "the rule itself: Cunniff 1999", "", cbrt (2.0),
		               strike_one (&strong, 4.88 / 800.0, &load).limit / mark.limit, 0.001);
	}
}

/* ------------------------------------------------------------------ */

static void
test_blow (void)
{
	LrgLoad        ball;
	LrgFailureMark mark;
	gdouble        speed;

	/* Timoshenko: a square plate that lies on its edges, w = 0.0116 P b^2 / D; the
	 * force of a mass on that spring, and Roark's stress under it.  A ball of 1 kg on
	 * 50 x 50 cm of 4 mm glass, held: the energy at which it goes */
	lrg_load_init (&ball, LRG_LOAD_BLOW);
	ball.mass = 1.0;
	ball.diameter = 0.06;
	for (speed = 0.1; speed < 10.0; speed *= 1.02)
	{
		ball.speed = speed;
		mark = strike_one (&stuff_glass, 0.004, &ball);
		if (mark.way != LRG_FAILURE_WAY_NOTHING)
			break;
	}
	{
		const gdouble d = 70e9 * 6.4e-8 / (12.0 * (1.0 - 0.22 * 0.22));
		const gdouble r = 0.006;
		const gdouble stress = 3.0 / (2.0 * G_PI * 1.6e-5) * (1.22 * log (1.0 / (G_PI * r)) - 0.238);
		const gdouble force = 45e6 / stress;
		const gdouble energy = 0.5 * force * force * 0.0056 * 0.25 / d;
		const gdouble moved = 0.25 * 2500.0 * 0.25 * 0.004;

		physics_check ("blows", "Ball of 1 kg that breaks 0.5 x 0.5 m of 4 mm glass", "the rule itself: Timoshenko and Roark, plates", "m/s",
		               sqrt (2.0 * energy * (1.0 + moved)), speed, 0.03 * speed + 0.02);
	}
	/* a heavy ball that tears a plate of steel: the rule of the Ballistic Research
	 * Laboratory for missiles, 1.44e9 (h d)^1.5, itself good to some 30 % */
	{
		static const gdouble thick[] = { 0.001, 0.002, 0.004, 0.008 };
		guint                i;

		for (i = 0; i < G_N_ELEMENTS (thick); i++)
		{
			LrgLoad       heavy;
			gdouble       low = 0.0;
			gdouble       high = 100.0;
			const gdouble rule = 1.4402e9 * pow (thick[i] * 0.05, 1.5);

			lrg_load_init (&heavy, LRG_LOAD_BLOW);
			heavy.mass = 50.0;
			heavy.diameter = 0.05;
			heavy.nose = LRG_LOAD_NOSE_ROUND;
			while (high - low > 1e-4)
			{
				heavy.speed = 0.5 * (low + high);
				if (strike_one (&stuff_mild_steel, thick[i], &heavy).through)
					high = heavy.speed;
				else
					low = heavy.speed;
			}
			physics_check ("blows", physics_words ("Ball of 50 kg, 5 cm across, that tears %.0f mm of steel", 1e3 * thick[i]), "Ballistic Research Laboratory's rule for missiles", "J",
			               rule, 25.0 * high * high, 0.5 * rule);
		}
	}
	/* harder: it goes through and pieces fall */
	ball.speed = 10.0;
	mark = strike_one (&stuff_glass, 0.004, &ball);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SHATTER);
	g_assert_true (mark.through);
	/* a hammer dents a sheet and chips concrete */
	ball.diameter = 0.03;
	ball.speed = 8.0;
	ball.nose = LRG_LOAD_NOSE_FLAT;
	mark = strike_one (&stuff_mild_steel, 0.001, &ball);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_DENT);
	g_assert_cmpfloat (mark.dent_depth, >, 0.001);
	g_assert_cmpfloat (mark.dent_depth, <, 0.03);
	mark = strike_one (&stuff_concrete, 0.15, &ball);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_CRATER);
	g_assert_cmpfloat (mark.crater_depth, >, 0.0005);
	g_assert_cmpfloat (mark.crater_depth, <, 0.01);
}

static void
test_pressure (void)
{
	LrgLoad        load;
	LrgFailureMark mark;
	const gdouble  breaks = 45e6 * 1.6e-5 / (0.3078 * 0.25);

	lrg_load_init (&load, LRG_LOAD_PRESSURE);
	{
		gdouble low = 0.0;
		gdouble high = 1e6;
		guint   i;

		for (i = 0; i < 40; i++)
		{
			load.pressure = 0.5 * (low + high);
			if (strike_one (&stuff_glass, 0.004, &load).through)
				high = load.pressure;
			else
				low = load.pressure;
		}
		physics_check ("blows", "Pressure that breaks 0.5 x 0.5 m of 4 mm glass, held", "the rule itself: Timoshenko, table 35", "kPa", 1e-3 * breaks, 1e-3 * high,
		               0.01e-3 * breaks);
		load.pressure = 1.02 * high;
		mark = strike_one (&stuff_glass, 0.004, &load);
		g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SHATTER);
	}
	load.pressure = 2e5;
	mark = strike_one (&stuff_mild_steel, 0.002, &load);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_DENT);
	load.pressure = 1e8;
	mark = strike_one (&stuff_mild_steel, 0.002, &load);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_TEAR);
	/* Johns and Clubley 2013 (eprints.soton.ac.uk/359821): sixteen panes of 4 mm behind
	 * walls, 38.8 kPa and 724 kPa ms as it was thrown back; every one broke within 4 ms.
	 * How large they were is not in what was read: any size of a window does. */
	{
		g_autoptr(LrgFailurePanel) window = lrg_failure_panel_new (1.2, 1.2, TRUE);
		g_autoptr(GArray)          marks = NULL;

		(void) lrg_failure_panel_add_layer (window, ask_stuff, (gpointer) &stuff_glass, 0.004, 0.0);
		lrg_load_init (&load, LRG_LOAD_BLAST);
		load.pressure = 38.8e3;
		load.duration = 2.0 * 724.0 / 38.8e3;
		marks = lrg_failure_panel_strike (window, &load);
		g_assert_cmpint (g_array_index (marks, LrgFailureMark, 0).way, ==, LRG_FAILURE_WAY_SHATTER);
	}
	/* a blast: Nurick and Martin 1989 */
	lrg_load_init (&load, LRG_LOAD_BLAST);
	load.pressure = 2e7;
	load.duration = 1e-4;
	mark = strike_one (&stuff_mild_steel, 0.003, &load);
	{
		const gdouble number = 0.5 * 2e7 * 1e-4 * 0.25 / (2.0 * 9e-6 * sqrt (0.25 * 7850.0 * 250e6));

		physics_check ("blows", "Dent of a blast of 1 kPa s in 0.5 x 0.5 m of 3 mm steel", "the rule itself: Nurick and Martin 1989, fit to tests", "mm",
		               3.0 * (0.480 * number + 0.277), 1e3 * mark.dent_depth, 0.1);
	}
}

static void
test_heat (void)
{
	LrgLoad        load;
	LrgFailureMark mark;
	const gdouble  flux = 5e4;

	lrg_load_init (&load, LRG_LOAD_HEAT);
	load.flux = flux;
	/* a pane between a warm middle and a cold edge goes at sigma / (E a) */
	{
		gdouble low = 0.0;
		gdouble high = 1000.0;
		guint   i;

		for (i = 0; i < 40; i++)
		{
			load.duration = 0.5 * (low + high);
			if (strike_one (&stuff_glass, 0.004, &load).way == LRG_FAILURE_WAY_CRACK)
				high = load.duration;
			else
				low = load.duration;
		}
		physics_check ("blows", "Middle over edge at which a pane of 45 MPa cracks", "E a dT = strength", "K", 45e6 / (70e9 * 9e-6),
		               flux * high / (2500.0 * 720.0 * 0.004), 2.0);
	}
	load.duration = 600.0;
	mark = strike_one (&stuff_pine, 0.05, &load);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_CHAR);
	physics_check ("blows", "Char on pine after 10 minutes of 50 kW/m²", "EN 1995-1-2: 0.65 mm a minute at 450 kg/m³", "mm", 6.5, 1e3 * mark.depth, 0.5);
	load.duration = 30.0;
	g_assert_cmpint (strike_one (&stuff_mild_steel, 0.002, &load).way, ==, LRG_FAILURE_WAY_BUCKLE);
	load.flux = 1e7;
	load.duration = 60.0;
	g_assert_cmpint (strike_one (&stuff_mild_steel, 0.002, &load).way, ==, LRG_FAILURE_WAY_MELT);
	/* Bryan 1891 */
	lrg_load_init (&load, LRG_LOAD_SQUEEZE);
	{
		const gdouble holds = 6.97 * G_PI * G_PI * 206e9 / (12.0 * 0.91) * pow (0.001 / 0.5, 2.0) * 0.001;

		load.force = 0.99 * holds;
		g_assert_cmpint (strike_one (&stuff_mild_steel, 0.001, &load).way, ==, LRG_FAILURE_WAY_NOTHING);
		load.force = 1.01 * holds;
		g_assert_cmpint (strike_one (&stuff_mild_steel, 0.001, &load).way, ==, LRG_FAILURE_WAY_BUCKLE);
	}
}

/* ------------------------------------------------------------------ */

/* The energies add up, and pieces have the mass and motion that was said, for
 * anything at all. */
static void
check_mark (const LrgFailureMark  *mark,
            const LrgFailureLayer *layer,
            guint                  seed)
{
	const gdouble     sum = mark->energy_layer + mark->energy_projectile + mark->energy_pieces + mark->energy_out;
	g_autoptr(GArray) pieces = lrg_failure_mark_make_pieces (mark, layer, seed, 40);
	gdouble           mass = 0.0;
	gdouble           energy = 0.0;
	guint             i;

	g_assert_true (isfinite (sum) && isfinite (mark->push) && isfinite (mark->turn) && isfinite (mark->dent_depth + mark->radius + mark->crater_radius));
	g_assert_cmpfloat (fabs (sum - mark->energy_in), <=, 1e-6 * mark->energy_in);
	g_assert_cmpfloat (MIN (MIN (mark->energy_layer, mark->energy_projectile), MIN (mark->energy_pieces, mark->energy_out)), >=, 0.0);
	for (i = 0; i < pieces->len; i++)
	{
		const LrgFailurePiece *piece = &g_array_index (pieces, LrgFailurePiece, i);

		mass += piece->mass;
		energy += 0.5 * piece->mass * (piece->velocity[0] * piece->velocity[0] + piece->velocity[1] * piece->velocity[1] + piece->velocity[2] * piece->velocity[2]);
	}
	g_assert_cmpfloat (fabs (mass - mark->front_mass - mark->back_mass), <=, 1e-6 * mass);
	g_assert_cmpfloat (fabs (energy - mark->energy_pieces), <=, 1e-5 * mark->energy_pieces);
}

static gdouble
any_number (GRand *rand)
{
	static const gdouble odd[] = { 0.0, -1.0, NAN, INFINITY, -INFINITY, 1e-300, 1e300, 1e-6, 1e6 };

	if (g_rand_int_range (rand, 0, 8) == 0)
		return odd[g_rand_int_range (rand, 0, G_N_ELEMENTS (odd))];
	return pow (10.0, g_rand_double_range (rand, -6.0, 6.0));
}

static void
test_balance (void)
{
	GRand *rand = g_rand_new_with_seed (7);
	guint  i;

	for (i = 0; i < 20000; i++)
	{
		g_autoptr(LrgFailurePanel) panel = NULL;
		g_autoptr(GArray)          marks = NULL;
		const gboolean             wild = i % 2 == 1;
		const guint                n = g_rand_int_range (rand, 1, 4);
		LrgLoad                    load;
		guint                      k;

		lrg_load_init (&load, wild ? g_rand_int_range (rand, 0, 6) : LRG_LOAD_PROJECTILE);
		load.nose = g_rand_int_range (rand, 0, 3);
		load.seed = i;
		if (wild)
		{
			load.mass = any_number (rand);
			load.diameter = any_number (rand);
			load.speed = any_number (rand);
			load.length = any_number (rand);
			load.angle = any_number (rand);
			load.strength = any_number (rand);
			load.pressure = any_number (rand);
			load.duration = any_number (rand);
			load.flux = any_number (rand);
			load.force = any_number (rand);
			panel = lrg_failure_panel_new (any_number (rand), any_number (rand), i & 2);
		}
		else
		{
			load.mass = pow (10.0, g_rand_double_range (rand, -4.0, 1.0));
			load.diameter = 0.05 * cbrt (load.mass);
			load.speed = pow (10.0, g_rand_double_range (rand, 0.0, 3.5));
			load.angle = g_rand_double_range (rand, 0.0, 1.5);
			load.strength = g_rand_int_range (rand, 0, 3) * 1e8;
			panel = lrg_failure_panel_new (0.6, 0.4, i & 2);
		}
		lrg_failure_panel_set_backed (panel, g_rand_int_range (rand, 0, 5) == 0);
		for (k = 0; k < n; k++)
		{
			const guint at = lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) all_stuff[g_rand_int_range (rand, 0, G_N_ELEMENTS (all_stuff))],
			                                              wild ? any_number (rand) : pow (10.0, g_rand_double_range (rand, -4.0, 0.0)), 0.01);

			if (wild)
				lrg_failure_panel_set_state (panel, at, any_number (rand), any_number (rand), any_number (rand));
		}
		marks = lrg_failure_panel_strike (panel, &load);
		g_assert_cmpuint (marks->len, >=, 1);
		g_assert_cmpuint (marks->len, <=, n);
		for (k = 0; k < marks->len; k++)
		{
			const LrgFailureMark *mark = &g_array_index (marks, LrgFailureMark, k);

			check_mark (mark, lrg_failure_panel_get_layer (panel, k), i);
			/* each gets what the one before let through */
			if (k > 0 && load.kind == LRG_LOAD_PROJECTILE)
				g_assert_cmpfloat (fabs (mark->energy_in - g_array_index (marks, LrgFailureMark, k - 1).energy_out), <=, 1e-6 * mark->energy_in);
		}
	}
	g_rand_free (rand);
}

/* More speed gets further, more thickness stops more. */
static void
test_order (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (all_stuff); i++)
	{
		gdouble h;
		gdouble v;
		gdouble before = 1e9;

		for (h = 1e-4; h < 0.6; h *= 1.15)
		{
			LrgLoad load;
			gdouble out;

			load_9mm (&load, 370.0);
			out = strike_one (all_stuff[i], h, &load).through ? strike_one (all_stuff[i], h, &load).speed_out : 0.0;
			g_assert_cmpfloat (out, <=, before + 1e-6);
			before = out;
		}
		/* aramid of 0.6 m has long stopped it, and so has all else */
		g_assert_cmpfloat (before, ==, 0.0);
		before = 0.0;
		for (v = 1.0; v < 2000.0; v *= 1.1)
		{
			LrgLoad        load;
			LrgFailureMark mark;

			load_9mm (&load, v);
			mark = strike_one (all_stuff[i], 0.01, &load);
			if (!mark.through)
				g_assert_cmpfloat (before, ==, 0.0);
			else
			{
				g_assert_cmpfloat (mark.speed_out, >=, before * 0.98);
				before = mark.speed_out;
			}
		}
	}
}

/* ------------------------------------------------------------------ */

static guint n_destroyed;

static void
count_destroyed (gpointer data)
{
	n_destroyed++;
}

/* a crystal of a game: what glows drinks the bullet */
static gboolean
way_drink (const LrgFailureCase *about,
           LrgFailureMark       *mark,
           gpointer              user_data)
{
	if (!(lrg_failure_case_ask (about, "magic", 0.0, 0.0) > 0.5))
		return FALSE;
	/* the same constants as the built-in ones, and none of a name nobody knows */
	g_assert_cmpfloat (lrg_failure_case_get_constant (about, "glass-hole"), ==, 2.4);
	g_assert_true (isnan (lrg_failure_case_get_constant (about, "no-such-thing")));
	mark->way = LRG_FAILURE_WAY_OTHER;
	mark->cost = 0.0;
	mark->mass_out = about->load.mass;
	/* it says more than there is: that is put right */
	mark->speed_out = 2.0 * about->load.speed;
	mark->front_mass = 1e9;
	mark->front_speed = 1e9;
	return TRUE;
}

static void
test_door (void)
{
	Stuff            crystal = { "crystal", { { "density", 3000 }, { "magic", 1 }, { "strain-at-break", 0.001 } } };
	LrgLoad          load;
	LrgFailureMark   mark;
	LrgFailureMark   before;
	g_auto(GStrv)    names = NULL;
	guint            n;

	load_9mm (&load, 370.0);
	before = strike_one (&stuff_glass, 0.004, &load);
	lrg_failure_register ("drink", way_drink, NULL, count_destroyed);
	mark = strike_one (&crystal, 0.02, &load);
	g_assert_cmpstr (mark.name, ==, "drink");
	g_assert_cmpfloat (mark.energy_out + mark.energy_pieces, <=, mark.energy_in * (1.0 + 1e-9));
	g_assert_cmpfloat (mark.front_mass, <=, 3000.0 * 0.25 * 0.02 + 1e-9);
	/* others do not notice */
	mark = strike_one (&stuff_glass, 0.004, &load);
	g_assert_cmpmem (&mark, sizeof mark, &before, sizeof before);
	lrg_failure_register ("drink", way_drink, NULL, NULL);
	g_assert_cmpuint (n_destroyed, ==, 1);
	g_assert_true (lrg_failure_unregister ("drink"));
	g_assert_false (lrg_failure_unregister ("drink"));
	/* the built-in ones can go too, and come back */
	names = lrg_failure_list ();
	n = g_strv_length (names);
	g_assert_true (lrg_failure_unregister ("star"));
	mark = strike_one (&stuff_glass, 0.004, &load);
	g_assert_cmpstr (mark.name, !=, "star");
	lrg_failure_restore ();
	g_strfreev (names);
	names = lrg_failure_list ();
	g_assert_cmpuint (g_strv_length (names), ==, n);
	mark = strike_one (&stuff_glass, 0.004, &load);
	g_assert_cmpmem (&mark, sizeof mark, &before, sizeof before);
}

/* A door of two sheets, plaster board and brick in a row. */
static void
test_walls (void)
{
	g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (1.0, 2.0, TRUE);
	g_autoptr(LrgFailurePanel) copy = NULL;
	g_autoptr(GArray)          marks = NULL;
	LrgLoad                    load;
	guint                      i;

	(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) &stuff_mild_steel, 0.0008, 0.05);
	(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) &stuff_mild_steel, 0.0008, 0.5);
	(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) &stuff_pine, 0.02, 0.5);
	(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) &stuff_concrete, 0.2, 0.0);
	copy = lrg_failure_panel_copy (panel);
	g_assert_cmpuint (lrg_failure_panel_get_n_layers (copy), ==, 4);
	load_9mm (&load, 370.0);
	marks = lrg_failure_panel_strike (copy, &load);
	g_assert_cmpuint (marks->len, ==, 4);
	for (i = 0; i < 3; i++)
	{
		g_assert_true (g_array_index (marks, LrgFailureMark, i).through);
		g_assert_cmpfloat (g_array_index (marks, LrgFailureMark, i + 1).energy_in, <, g_array_index (marks, LrgFailureMark, i).energy_in);
	}
	g_assert_false (g_array_index (marks, LrgFailureMark, 3).through);
	/* rusted through: as if it were not there */
	lrg_failure_panel_set_state (panel, 0, 0.0, 293.0, 0.0);
	g_array_unref (marks);
	marks = lrg_failure_panel_strike (panel, &load);
	g_assert_cmpfloat (g_array_index (marks, LrgFailureMark, 1).energy_in, ==, lrg_load_get_energy (&load));
}

/* copies are the same and their own; nothing is a copy of nothing */
static void
test_copies (void)
{
	LrgLoad         load;
	LrgFailureMark  mark;
	LrgLoad        *load_too;
	LrgFailureMark *mark_too;

	load_9mm (&load, 370.0);
	mark = strike_one (&stuff_glass, 0.004, &load);
	load_too = lrg_load_copy (&load);
	mark_too = lrg_failure_mark_copy (&mark);
	g_assert_cmpmem (load_too, sizeof *load_too, &load, sizeof load);
	g_assert_cmpmem (mark_too, sizeof *mark_too, &mark, sizeof mark);
	load_too->speed = 1.0;
	mark_too->radius = -1.0;
	g_assert_cmpfloat (load.speed, ==, 370.0);
	g_assert_cmpfloat (mark.radius, >=, 0.0);
	lrg_load_free (load_too);
	lrg_failure_mark_free (mark_too);
	g_assert_null (lrg_load_copy (NULL));
	g_assert_null (lrg_failure_mark_copy (NULL));
	g_assert_null (lrg_failure_panel_copy (NULL));
	lrg_load_free (NULL);
	lrg_failure_mark_free (NULL);
	lrg_failure_panel_free (NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/failure/steel-rods", test_steel_rods);
	g_test_add_func ("/failure/steel-bullets", test_steel_bullets);
	g_test_add_func ("/failure/wood", test_wood);
	g_test_add_func ("/failure/concrete", test_concrete);
	g_test_add_func ("/failure/glass", test_glass);
	g_test_add_func ("/failure/soft", test_soft);
	g_test_add_func ("/failure/cloth", test_cloth);
	g_test_add_func ("/failure/blow", test_blow);
	g_test_add_func ("/failure/pressure", test_pressure);
	g_test_add_func ("/failure/heat", test_heat);
	g_test_add_func ("/failure/balance", test_balance);
	g_test_add_func ("/failure/order", test_order);
	g_test_add_func ("/failure/door", test_door);
	g_test_add_func ("/failure/walls", test_walls);
	g_test_add_func ("/failure/copies", test_copies);
	return g_test_run ();
}
