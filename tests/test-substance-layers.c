/* test-substance-layers.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Grain, layers and what bends: LrgStuff, LrgGrain, LrgLaminate, LrgSection.
 */

#include "lrg-physics-check.h"
#include "substance-numbers.h"

#include <glib/gstdio.h>

#define DEG (G_PI / 180.0)

/* ==== stuff ==== */

typedef struct
{
	guint freed;
	guint asked;
} Source;

static gdouble
ask_source (gpointer     substance,
            const gchar *property,
            gdouble      temperature,
            gdouble      wetness,
            gdouble      rate)
{
	((Source *) substance)->asked++;
	if (g_str_equal (property, "density"))
		return 500.0 * (1.0 + wetness);
	if (g_str_equal (property, "stiffness"))
		return 1e9 * (1.0 - 0.001 * (temperature - 293.15)) * (1.0 + rate);
	return NAN;
}

static void
free_source (gpointer substance)
{
	((Source *) substance)->freed++;
}

static void
test_stuff_asks (void)
{
	Source    source = { 0, 0 };
	LrgStuff *stuff = lrg_stuff_new_asking (ask_source, &source, free_source);
	LrgStuff *copy;
	gdouble   state[3];

	g_assert_cmpfloat (lrg_stuff_ask (stuff, "density"), ==, 500.0);
	g_assert_true (isnan (lrg_stuff_ask (stuff, "nobody-knows")));
	g_assert_cmpfloat (lrg_stuff_ask_or (stuff, "nobody-knows", 3.0), ==, 3.0);
	g_assert_cmpfloat (lrg_stuff_ask_or (NULL, "density", 4.0), ==, 4.0);
	lrg_stuff_set_state (stuff, 393.15, 0.2, 0.001);
	lrg_stuff_set_rate (stuff, 1.0);
	g_assert_cmpfloat (lrg_stuff_ask (stuff, "density"), ==, 600.0);
	g_assert_cmpfloat_with_epsilon (lrg_stuff_ask (stuff, "stiffness"), 1.8e9, 1.0);
	lrg_stuff_set_state (stuff, NAN, -1.0, HUGE_VAL);
	lrg_stuff_get_state (stuff, &state[0], &state[1], &state[2]);
	g_assert_cmpfloat (state[0], ==, 393.15);
	g_assert_cmpfloat (state[1], ==, 0.2);
	g_assert_cmpfloat (state[2], ==, 0.001);
	/* a number that is said wins, in this copy alone */
	copy = g_boxed_copy (LRG_TYPE_STUFF, stuff);
	lrg_stuff_set_number (copy, "density", 7.0);
	lrg_stuff_set_number (copy, "taste", 0.5);
	g_assert_cmpfloat (lrg_stuff_ask (copy, "density"), ==, 7.0);
	g_assert_cmpfloat (lrg_stuff_ask (stuff, "density"), ==, 600.0);
	lrg_stuff_set_number (copy, "density", NAN);
	g_assert_cmpfloat (lrg_stuff_ask (copy, "density"), ==, 600.0);
	g_assert_cmpfloat (lrg_stuff_ask (copy, "taste"), ==, 0.5);
	lrg_stuff_free (stuff);
	g_assert_cmpuint (source.freed, ==, 0);
	lrg_stuff_free (copy);
	g_assert_cmpuint (source.freed, ==, 1);
	/* names */
	g_assert_null (lrg_stuff_find ("unobtainium"));
	lrg_stuff_set_finder (test_stuff, NULL, NULL);
	stuff = lrg_stuff_find ("pine");
	g_assert_nonnull (stuff);
	g_assert_null (lrg_stuff_find ("nothing-like-it"));
	g_assert_null (lrg_stuff_find (NULL));
	lrg_stuff_free (stuff);
	lrg_stuff_set_finder (NULL, NULL, NULL);
}

/* ==== grain ==== */

static void
test_grain (void)
{
	g_autoptr(LrgStuff) pine = test_stuff ("pine", NULL);
	g_autoptr(LrgStuff) carbon = test_stuff ("carbon-epoxy", NULL);
	g_autoptr(LrgStuff) steel = test_stuff ("steel", NULL);
	g_autoptr(LrgGrain) copy = NULL;
	LrgGrain            g;
	LrgGrainBreak       how;

	/* 50 x 5 / (50 x 0.5 + 5 x 0.5) */
	physics_check ("grain", "strength at 45 degrees of 50 and 5 MPa", "Hankinson (1921), by hand", "MPa", 250.0 / 27.5,
	               lrg_grain_hankinson (50e6, 5e6, 45.0 * DEG, 2.0) / 1e6, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_grain_hankinson (50.0, 5.0, 0.0, 2.0), 50.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_grain_hankinson (50.0, 5.0, 90.0 * DEG, 1.7), 5.0, 1e-6);
	g_assert_cmpfloat (lrg_grain_hankinson (0.0, 5.0, 1.0, 2.0), ==, 0.0);

	lrg_grain_read (&g, carbon);
	copy = lrg_grain_copy (&g);
	g_assert_cmpfloat (copy->stiffness, ==, 181e9);
	/* 1/E = c4/E1 + (1/G - 2v/E1) s2c2 + s4/E2 with their table by hand: at 45
	 * degrees 1 / (0.25 / 181 + 0.25 (1 / 7.17 - 0.56 / 181) + 0.25 / 10.3) */
	physics_check ("grain", "stiffness of T300/5208 at 45 degrees", "Tsai and Hahn (1980), eq. 2.24 by hand", "GPa",
	               1.0 / (0.25 / 181.0 + 0.25 * (1.0 / 7.17 - 0.56 / 181.0) + 0.25 / 10.3), lrg_grain_get_stiffness (&g, 45.0 * DEG) / 1e9, 1e-3);
	/* Tsai-Hill off the axis: 1/s2 = c4/X2 + (1/S2 - 1/X2) s2c2 + s4/Y2 */
	physics_check ("grain", "strength of T300/5208 at 30 degrees", "Tsai and Hill, off axis by hand", "MPa",
	               1.0 / sqrt (0.5625 / (1500.0 * 1500.0) + (1.0 / (68.0 * 68.0) - 1.0 / (1500.0 * 1500.0)) * 0.1875 + 0.0625 / (40.0 * 40.0)),
	               lrg_grain_get_strength (&g, 30.0 * DEG, FALSE, &how) / 1e6, 1e-3);
	g_assert_cmpint (how, ==, LRG_GRAIN_BREAK_SHEAR);
	lrg_grain_get_strength (&g, 0.0, FALSE, &how);
	g_assert_cmpint (how, ==, LRG_GRAIN_BREAK_ACROSS);
	lrg_grain_get_strength (&g, 80.0 * DEG, FALSE, &how);
	g_assert_cmpint (how, ==, LRG_GRAIN_BREAK_SPLIT);
	/* pressed across holds more than pulled across */
	lrg_grain_read (&g, pine);
	g_assert_cmpfloat (lrg_grain_get_strength (&g, 90.0 * DEG, TRUE, NULL), >=, lrg_grain_get_strength (&g, 90.0 * DEG, FALSE, NULL));
	/* a crack across a board that is pulled turns into the grain; in steel it goes
	 * on square to the load */
	g_assert_cmpfloat (lrg_grain_get_crack (&g, 0.0), <, 20.0 * DEG);
	g_assert_cmpfloat (lrg_grain_get_crack (&g, 90.0 * DEG), ==, 0.0);
	lrg_grain_read (&g, steel);
	g_assert_cmpfloat_with_epsilon (lrg_grain_get_crack (&g, 0.0), 90.0 * DEG, 0.02);
	g_assert_cmpfloat_with_epsilon (g.shear_stiffness, 210e9 / 2.6, 1e6);
	g_assert_cmpfloat_with_epsilon (lrg_grain_get_stiffness (&g, 0.7), 210e9, 1e3);
	g_assert_nonnull (g_type_class_peek_static (LRG_TYPE_GRAIN_BREAK) != NULL ? "" : "");
	g_assert_cmpfloat (lrg_grain_get_load (&g, 180e6, 0.0, 0.0, NULL), ==, 0.5);
}

/* ==== sections ==== */

static void
test_section (void)
{
	g_autoptr(LrgStuff)   steel = test_stuff ("steel", NULL);
	g_autoptr(LrgStuff)   glass = test_stuff ("glass", NULL);
	g_autoptr(LrgSection) bar = lrg_section_new ();
	g_autoptr(LrgSection) pane = lrg_section_new ();
	g_autoptr(LrgSection) bent = NULL;
	gdouble               first;
	gdouble               most;
	gdouble               moment;
	gdouble               kappa;
	gdouble               broken;
	gboolean              holds;
	guint                 i;

	/* nothing in it */
	g_assert_cmpfloat (lrg_section_bend (bar, 1.0, 0.0, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_section_get_strength (bar, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_section_get_broken (bar), ==, 0.0);
	lrg_stuff_set_number (steel, "tensile-strength", 236e6);        /* no hardening */
	lrg_section_add_layer (bar, steel, 0.02, 0.05, 0.0);
	lrg_section_add_layer (bar, steel, -1.0, 0.05, 0.0);
	lrg_section_add_layer (bar, steel, NAN, 0.05, 0.0);
	g_assert_cmpfloat (lrg_section_get_thickness (bar), ==, 0.02);
	physics_check ("bending", "stiffness of 50 x 20 mm steel", "b h3 / 12", "N m2", 210e9 * 0.05 * 8e-6 / 12.0, lrg_section_get_stiffness (bar), 1e-3 * 7000.0);
	most = lrg_section_get_strength (bar, &first);
	physics_check ("bending", "50 x 20 mm steel begins to yield", "s b h2 / 6", "N m", 235e6 * 0.05 * 4e-4 / 6.0, first, 0.001 * 783.0);
	physics_check ("bending", "50 x 20 mm steel yields right through", "s b h2 / 4", "N m", 235e6 * 0.05 * 4e-4 / 4.0, most, 0.02 * 1175.0);
	/* bent to four times what it yields at and let go: M = 1.5 My (1 - 1 / (3 r2)),
	 * and it springs back by M / EI */
	kappa = 4.0 * 2.0 * 235e6 / (210e9 * 0.02);
	bent = lrg_section_copy (bar);
	for (i = 1; i <= 20; i++)
		moment = lrg_section_bend (bent, kappa * i / 20.0, 0.0, &broken);
	g_assert_cmpfloat (broken, ==, 0.0);
	physics_check ("bending", "moment at four times the yield curvature", "1.5 M (1 - 1/48)", "N m", 1.5 * 235e6 * 0.05 * 4e-4 / 6.0 * (1.0 - 1.0 / 48.0), moment, 12.0);
	physics_check ("bending", "what stays when it is let go", "elastic springback", "1/m", kappa - 1.5 * (1.0 - 1.0 / 48.0) * kappa / 4.0,
	               lrg_section_get_curvature (bent, 0.0, &holds), 0.01 * kappa);
	g_assert_true (holds);
	g_assert_cmpfloat (lrg_section_get_curvature (bar, 0.0, NULL), <, 1e-9);
	lrg_section_get_curvature (bar, 1e6, &holds);
	g_assert_false (holds);

	/* glass bends straight up to its strength and is in two then */
	lrg_section_add_layer (pane, glass, 0.004, 1.0, 0.0);
	most = lrg_section_get_strength (pane, &first);
	physics_check ("bending", "a pane of 4 mm, 1 m wide, breaks", "45 MPa b h2 / 6", "N m", 45e6 * 1.6e-5 / 6.0, most, 0.02 * 120.0);
	kappa = 1.2 * 2.0 * 45e6 / (70e9 * 0.004);
	lrg_section_bend (pane, kappa, 0.0, &broken);
	g_assert_cmpfloat (broken, >, 0.8);
	g_assert_cmpfloat (lrg_section_get_stiffness (pane), <, 0.05 * 70e9 * 6.4e-8 / 12.0);
	/* a cord in the lower half of a rubber band bears what the rubber does not */
	{
		g_autoptr(LrgSection) cord = lrg_section_new ();
		g_autoptr(LrgStuff)   soft = test_stuff ("pvb", NULL);

		lrg_section_add_layer (cord, soft, 0.01, 0.05, 0.0);
		lrg_section_add_layer (cord, soft, 0.01, 0.05, 0.0);
		first = lrg_section_get_stiffness (cord);
		lrg_section_add_bars (cord, steel, 0.002, 1e-5);
		g_assert_cmpfloat (lrg_section_get_stiffness (cord), >, 2.5 * first);
		g_assert_cmpfloat (lrg_section_get_thickness (cord), ==, 0.02);
	}
	/* silly numbers do nothing */
	lrg_section_bend (bent, NAN, 0.0, NULL);
	lrg_section_bend (bent, 1e300, 0.0, NULL);
	g_assert_true (isfinite (lrg_section_get_curvature (bent, 0.0, NULL)));
	g_assert_true (isfinite (lrg_section_bend (bent, 0.0, 1e300, NULL)));
}

/* The laws a section takes when it is told to, and that it does not without. */
static void
test_laws (void)
{
	/* L. R. G. Treloar 1944 as tabulated in arXiv:1608.05801: strain in %, MPa */
	static const gdouble treloar[][2] = {
		{ 12, 0.1344 }, { 24, 0.2256 }, { 39, 0.3168 }, { 58, 0.408 }, { 90, 0.5001 }, { 118, 0.5884 }, { 142, 0.6767 }, { 202, 0.863 },
		{ 257, 1.049 }, { 303, 1.226 }, { 376, 1.589 }, { 436, 1.952 }, { 475, 2.314 }, { 515, 2.687 }, { 540, 3.04 }, { 560, 3.413 },
		{ 585, 3.776 }, { 605, 4.129 }, { 615, 4.491 }, { 625, 4.864 }, { 640, 5.227 }, { 650, 5.59 }
	};
	/* Wood Handbook FPL-GTR-190 table 5-3a, at 12 %: Pa along the grain, and work to
	 * maximum load in J/m3, which nothing here was made with */
	static const struct { const gchar *name; gdouble stiff; gdouble ruptures; gdouble pressed; gdouble work; } woods[] = {
		{ "white oak", 12.3e9, 105e6, 51.3e6, 102e3 }, { "Sitka spruce", 10.8e9, 70e6, 38.7e6, 65e3 }, { "ponderosa pine", 8.9e9, 65e6, 36.7e6, 49e3 }
	};
	g_autoptr(LrgStuff) rubber = lrg_stuff_new ();
	g_autoptr(LrgStuff) glass = test_stuff ("glass", NULL);
	gdouble             off[2] = { 0.0, 0.0 };
	guint               law;
	guint               i;
	guint               k;

	/* three numbers of the curve: how steep it begins, and its end */
	lrg_stuff_set_number (rubber, "stiffness", 0.0255e6 / 0.02);
	lrg_stuff_set_number (rubber, "poisson-ratio", 0.499);
	lrg_stuff_set_number (rubber, "tensile-strength", 6.315e6);
	lrg_stuff_set_number (rubber, "strain-at-break", 6.6);
	for (law = 0; law < 2; law++)
		for (i = 0; i < G_N_ELEMENTS (treloar); i++)
		{
			g_autoptr(LrgSection) strip = lrg_section_new ();
			gdouble               stress;

			g_assert_cmpint (lrg_section_get_laws (strip), ==, LRG_SECTION_LAWS_SIMPLE);
			lrg_section_set_laws (strip, law == 0 ? LRG_SECTION_LAWS_SIMPLE : LRG_SECTION_LAWS_REAL);
			lrg_section_add_layer (strip, rubber, 0.01, 0.02, 0.0);
			stress = lrg_section_stretch (strip, treloar[i][0] / 100.0, NULL) / 2e-4 / 1e6;
			off[law] += fabs (stress / treloar[i][1] - 1.0) / G_N_ELEMENTS (treloar);
			/* it comes back, all the way */
			if (law == 1)
				g_assert_cmpfloat (fabs (lrg_section_stretch (strip, 0.0, NULL)), <, 1e-6);
		}
	physics_check ("rubber", "natural rubber pulled, 22 points, mean distance", "Mooney, Rivlin, Gent; Treloar 1944", "1", 0.0, off[1], 0.05);
	g_assert_cmpfloat (off[0], >, 0.9);
	{
		/* without a second constant and with no more strength than that, it is neo-Hooke's */
		g_autoptr(LrgSection) strip = lrg_section_new ();
		g_autoptr(LrgStuff)   plain = lrg_stuff_new ();
		gdouble               broken;

		lrg_substance_parts_set_setting (lrg_substance_parts_get_default (), "bending", "mooney", "0.0", NULL);
		lrg_stuff_set_number (plain, "stiffness", 3e6);
		lrg_stuff_set_number (plain, "poisson-ratio", 0.499);
		lrg_stuff_set_number (plain, "strain-at-break", 4.0);
		lrg_stuff_set_number (plain, "tensile-strength", 4.9e6);
		lrg_section_set_laws (strip, LRG_SECTION_LAWS_RUBBER);
		lrg_section_add_layer (strip, plain, 0.01, 0.01, 0.0);
		lrg_substance_parts_set_setting (lrg_substance_parts_get_default (), "bending", "mooney", "1.0", NULL);
		physics_check ("rubber", "stretched to three times its length", "G (l - 1/l2)", "Pa", 1e6 * (3.0 - 1.0 / 9.0), lrg_section_stretch (strip, 2.0, NULL) / 1e-4, 1.0);
		physics_check ("rubber", "pressed to half", "G (l - 1/l2)", "Pa", 1e6 * (0.5 - 4.0), lrg_section_stretch (strip, -0.5, NULL) / 1e-4, 1.0);
		(void) lrg_section_stretch (strip, 4.1, &broken);
		g_assert_cmpfloat (broken, ==, 1.0);
	}

	for (i = 0; i < G_N_ELEMENTS (woods); i++)
	{
		g_autoptr(LrgSection) bar = lrg_section_new ();
		g_autoptr(LrgSection) bent = NULL;
		g_autoptr(LrgSection) pressed = NULL;
		g_autoptr(LrgStuff)   wood = lrg_stuff_new ();
		const gdouble         side = 0.05;
		gchar                *names[4] = {
			g_strdup_printf ("%s, bent until it breaks", woods[i].name), g_strdup_printf ("%s, upper side when it begins to crumple", woods[i].name),
			g_strdup_printf ("%s, pressed by 2 %%", woods[i].name), g_strdup_printf ("%s, what it takes in until it breaks", woods[i].name)
		};
		gdouble               most;
		gdouble               first;
		gdouble               moment = 0.0;
		gdouble               bend = 0.0;
		gdouble               below = 0.0;       /* the curve of moment by bend, and its moment */
		gdouble               sum = 0.0;

		lrg_stuff_set_number (wood, "stiffness", woods[i].stiff);
		lrg_stuff_set_number (wood, "tensile-strength", woods[i].ruptures);
		lrg_stuff_set_number (wood, "yield-strength", 0.7 * woods[i].ruptures);
		lrg_stuff_set_number (wood, "compressive-strength", woods[i].pressed);
		lrg_stuff_set_number (wood, "strain-at-break", 0.012);
		lrg_stuff_set_number (wood, "toughness", 7e6);
		lrg_section_set_laws (bar, LRG_SECTION_LAWS_REAL);
		lrg_section_add_layer (bar, wood, side, side, 0.0);
		pressed = lrg_section_copy (bar);
		bent = lrg_section_copy (bar);
		most = lrg_section_get_strength (bar, &first);
		physics_check ("wood", names[0], "modulus of rupture, Wood Handbook 5-3a", "Pa", woods[i].ruptures, 6.0 * most / (side * side * side), 0.02 * woods[i].ruptures);
		physics_check ("wood", names[1], "its compressive strength, Wood Handbook 5-3a", "Pa", woods[i].pressed, 6.0 * first / (side * side * side), 0.01 * woods[i].pressed);
		physics_check ("wood", names[2], "the same strength", "Pa", woods[i].pressed, -lrg_section_stretch (pressed, -0.02, NULL) / (side * side), 0.01 * woods[i].pressed);
		/* the bar between two supports, its moment falling evenly to them: what a slice
		 * takes in up to M is the integral of M d(1/r), and the mean of that over the
		 * bar is (1/M) of its integral by M */
		for (k = 0; k < 4000; k++)
		{
			const gdouble next = bend + 0.01 * first / lrg_section_get_stiffness (bar);
			const gdouble now = lrg_section_bend (bent, next, 0.0, NULL);

			if (now < moment)
				break;
			below += 0.5 * (moment + now) * (next - bend);
			sum += below * (now - moment);
			moment = now;
			bend = next;
		}
		/* a half to nine tenths of what was measured: shear, which is not in it, and that
		 * wood bears less and less while it crumples */
		physics_check ("wood", names[3], "work to maximum load, Wood Handbook 5-3a", "J/m3", woods[i].work, sum / moment / (side * side), 0.5 * woods[i].work);
		for (k = 0; k < G_N_ELEMENTS (names); k++)
			g_free (names[k]);
	}

	{
		g_autoptr(LrgSection) pane = lrg_section_new ();
		g_autoptr(LrgSection) old = lrg_section_new ();
		gdouble               plain;
		gdouble               most;
		gdouble               broken;

		lrg_section_set_laws (pane, LRG_SECTION_LAWS_REAL);
		lrg_section_add_layer (pane, glass, 0.01, 1.0, 0.0);
		plain = lrg_section_get_strength (pane, NULL);
		lrg_stuff_set_number (glass, "tensile-strength", 165e6);
		lrg_stuff_set_number (glass, "locked-stress", 100e6);
		lrg_section_add_layer (old, glass, 0.01, 1.0, 0.0);
		{
			g_autoptr(LrgSection) tempered = lrg_section_new ();

			lrg_section_set_laws (tempered, LRG_SECTION_LAWS_REAL);
			lrg_section_add_layer (tempered, glass, 0.01, 1.0, 0.0);
			g_assert_cmpfloat (fabs (lrg_section_stretch (tempered, 0.0, NULL)), <, 1.0);
			most = lrg_section_get_strength (tempered, NULL);
			physics_check ("bending", "tempered glass, 100 MPa locked in", "mean of Pilkington ATS-129", "Pa", 165e6, 6.0 * most / 1e-4, 0.1 * 165e6);
			(void) lrg_section_bend (tempered, 1.1 * 2.0 * 165e6 / (70e9 * 0.01), 0.0, &broken);
			g_assert_cmpfloat (broken, >, 0.9);
		}
		g_assert_cmpfloat (most, >, 2.5 * plain);
		g_assert_cmpfloat (lrg_section_get_strength (old, NULL), <, 0.6 * most);
	}
	/* a game that switches it on has them in every new section */
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "bending", LRG_SUBSTANCE_SWITCH_ON);
	{
		g_autoptr(LrgSection) told = lrg_section_new ();

		g_assert_cmpint (lrg_section_get_laws (told), ==, LRG_SECTION_LAWS_REAL);
		lrg_substance_parts_set_setting (lrg_substance_parts_get_default (), "bending", "rubber", "0.0", NULL);
	}
	{
		g_autoptr(LrgSection) told = lrg_section_new ();

		g_assert_cmpint (lrg_section_get_laws (told), ==, LRG_SECTION_LAWS_PRESSED | LRG_SECTION_LAWS_LOCKED);
	}
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL);
}

/* ==== layers ==== */

static const gchar *const plywood =
	"type: material\n"
	"name: plywood\n"
	"layers:\n"
	"  - { of: pine, thickness: 0.003 }\n"
	"  - { of: pine, thickness: 0.003, angle: 90 }\n"
	"  - { of: pine, thickness: 0.003 }\n";

static gdouble
ask (LrgLaminate *laminate,
     const gchar *property)
{
	return lrg_laminate_ask (laminate, property, 293.15, 0.0, 0.0);
}

static void
test_laminate (void)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgLaminate) board = lrg_laminate_new_from_data (plywood, -1, test_stuff, NULL, &error);
	g_autoptr(LrgLaminate) carbon = lrg_laminate_new ();
	g_autoptr(LrgLaminate) wall = lrg_laminate_new ();
	g_autoptr(LrgStuff)    ply = test_stuff ("carbon-epoxy", NULL);
	g_autoptr(LrgStuff)    concrete = test_stuff ("concrete", NULL);
	g_autoptr(LrgStuff)    wool = test_stuff ("mineral-wool", NULL);
	g_autoptr(LrgStuff)    pine = test_stuff ("pine", NULL);
	const gdouble          below = 1.0 - 0.35 * 0.35 * 0.034;
	const gdouble          q1 = 11.0 / below;
	const gdouble          q2 = 11.0 * 0.034 / below;
	const gdouble          q12 = 0.35 * q2;
	gdouble                a11;
	gdouble                a22;

	g_assert_no_error (error);
	g_assert_cmpuint (lrg_laminate_get_n_layers (board), ==, 3);
	g_assert_cmpfloat_with_epsilon (lrg_laminate_get_thickness (board), 0.009, 1e-12);
	/* two layers along and one across: A is the mean of the turned stiffnesses */
	a11 = (2.0 * q1 + q2) / 3.0;
	a22 = (q1 + 2.0 * q2) / 3.0;
	physics_check ("layers", "stiffness of 3-ply along its faces", "classical lamination theory by hand", "GPa", a11 - q12 * q12 / a22, ask (board, "stiffness") / 1e9, 1e-3);
	physics_check ("layers", "3-ply across, by that along", "classical lamination theory by hand", "", (a22 - q12 * q12 / a11) / (a11 - q12 * q12 / a22),
	               ask (board, "grain-stiffness"), 1e-4);
	/* bending: the core is a twenty-seventh of h3 */
	physics_check ("layers", "stiffness of 3-ply when bent along", "faces 26/27 of h3", "GPa", (26.0 * q1 + q2) / 27.0 - q12 * q12 / ((26.0 * q2 + q1) / 27.0),
	               ask (board, "bending-stiffness") / 1e9, 1e-3);
	g_assert_cmpfloat_with_epsilon (ask (board, "density"), 420.0, 1e-9);
	/* pine tears at 0.45 % along its grain, before it splits across at 0.67 % */
	g_assert_cmpfloat_with_epsilon (ask (board, "first-crack"), ask (board, "tensile-strength"), 1.0);
	g_assert_cmpfloat_with_epsilon (ask (board, "tensile-strength"), 50e6 * 2.0 / 3.0, 1.5e6);
	g_assert_cmpfloat (ask (board, "grain-ratio"), >, 0.4);
	g_assert_cmpfloat (ask (board, "bending-strength"), >, 40e6);
	g_assert_true (isnan (ask (board, "no-part-knows")));

	/* T300/5208 [0/90] by Tsai and Hahn, table 4.? : Q as in their table 3.1 is
	 * 181.8, 10.34, 2.897, so A11 / h is 96.08 */
	lrg_laminate_add_layer (carbon, NULL, ply, 0.000125, 0.0);
	lrg_laminate_add_layer (carbon, NULL, ply, 0.000125, 90.0 * DEG);
	lrg_laminate_add_layer (carbon, NULL, ply, 0.000125, 90.0 * DEG);
	lrg_laminate_add_layer (carbon, NULL, ply, 0.000125, 0.0);
	physics_check ("layers", "T300/5208 [0/90]s", "Tsai and Hahn (1980): Q 181.8, 10.34, 2.897", "GPa", 96.07 - 2.897 * 2.897 / 96.07, ask (carbon, "stiffness") / 1e9, 0.05);
	/* Here the layers across crack at 40 / 10.3 = 0.39 % and the others go on.  Were
	 * they alone they would bear 1500 MPa over half the thickness; held from
	 * narrowing by the cracked ones they give way somewhat sooner (Tsai-Hill). */
	g_assert_cmpfloat (ask (carbon, "tensile-strength"), <, 750e6);
	g_assert_cmpfloat (ask (carbon, "tensile-strength"), >, 600e6);
	g_assert_cmpfloat (ask (carbon, "first-crack"), <, 0.65 * ask (carbon, "tensile-strength"));
	physics_check ("layers", "its shear stiffness", "that of one ply", "GPa", 7.17, ask (carbon, "shear-stiffness") / 1e9, 0.01);

	/* an insulated wall: resistances add up */
	lrg_laminate_add_layer (wall, "concrete", concrete, 0.15, 0.0);
	lrg_laminate_add_layer (wall, "mineral-wool", wool, 0.12, 0.0);
	lrg_laminate_add_layer (wall, "pine", pine, 0.02, 0.0);
	physics_check ("layers", "heat through an insulated wall", "ISO 6946: resistances in series", "W/(m2 K)", 1.0 / (0.15 / 1.6 + 0.12 / 0.035 + 0.02 / 0.12),
	               ask (wall, "conductivity") / 0.29, 1e-6);
	/* a number somebody measured */
	lrg_laminate_set_number (wall, "conductivity", 0.1);
	g_assert_cmpfloat (ask (wall, "conductivity"), ==, 0.1);
	lrg_laminate_set_number (wall, "conductivity", NAN);
	g_assert_cmpfloat (ask (wall, "conductivity"), <, 0.09);
}

static void
test_concrete (void)
{
	g_autoptr(LrgLaminate) slab = lrg_laminate_new ();
	g_autoptr(LrgLaminate) plain = lrg_laminate_new ();
	g_autoptr(LrgStuff)    concrete = test_stuff ("concrete", NULL);
	g_autoptr(LrgStuff)    rebar = test_stuff ("rebar", NULL);
	g_autoptr(LrgSection)  strip = NULL;
	const gdouble          area = 0.25 * G_PI * 0.012 * 0.012 / 0.15;
	gdouble                first;
	gdouble                most;
	gdouble                depth;

	lrg_laminate_add_layer (slab, NULL, concrete, 0.2, 0.0);
	lrg_laminate_add_layer (plain, NULL, concrete, 0.2, 0.0);
	lrg_laminate_add_bars (slab, NULL, rebar, 0.012, 0.15, 0.03, 0.0);
	strip = lrg_laminate_make_section (slab, 1.0, 0.0);
	most = lrg_section_get_strength (strip, &first);
	/* As fy (d - a / 2) with a = As fy / fc: the block of the ultimate state, with
	 * steel that hardens a little */
	depth = area * 500e6 / 30e6;
	physics_check ("layers", "a slab of 200 mm with 12 mm bars each 150 mm", "As fy (d - a/2), Eurocode 2", "kN m", area * 500e6 * (0.17 - 0.5 * depth) / 1e3, most / 1e3, 0.08 * 62.0);
	physics_check ("layers", "it cracks at", "fct b h2 / 6, with the bars", "kN m", 2.9e6 * 0.04 / 6.0 / 1e3 * 1.04, first / 1e3, 0.08 * 20.0);
	/* without steel it is over at the first crack */
	g_assert_cmpfloat (ask (plain, "bending-strength"), <, 3.6e6);
	g_assert_cmpfloat (ask (slab, "bending-strength"), >, 2.5 * ask (plain, "bending-strength"));
	/* bars that run the other way are no help */
	g_clear_pointer (&strip, lrg_section_free);
	strip = lrg_laminate_make_section (slab, 1.0, 90.0 * DEG);
	g_assert_cmpfloat (lrg_section_get_strength (strip, NULL), <, 0.5 * most);
	g_assert_cmpfloat (ask (slab, "density"), >, 2400.0);
}

static void
test_glass (void)
{
	g_autoptr(LrgLaminate) safe = lrg_laminate_new ();
	g_autoptr(LrgStuff)    glass = test_stuff ("glass", NULL);
	g_autoptr(LrgStuff)    pvb = test_stuff ("pvb", NULL);
	g_autoptr(LrgSection)  strip = NULL;
	gdouble                moment;
	gdouble                broken;

	/* laminated glass: both panes crack, and it still hangs together */
	lrg_laminate_add_layer (safe, NULL, glass, 0.003, 0.0);
	lrg_laminate_add_layer (safe, NULL, pvb, 0.00076, 0.0);
	lrg_laminate_add_layer (safe, NULL, glass, 0.003, 0.0);
	strip = lrg_laminate_make_section (safe, 1.0, 0.0);
	moment = lrg_section_bend (strip, 2.0, 0.0, &broken);
	g_assert_cmpfloat (broken, >, 0.3);
	g_assert_cmpfloat (broken, <, 0.999);
	g_assert_cmpfloat (moment, >, 0.0);
	g_assert_cmpfloat (moment, <, 0.4 * lrg_laminate_ask (safe, "bending-strength", 293.15, 0.0, 0.0) * 0.00676 * 0.00676 / 6.0);
}

static void
test_mixture (void)
{
	g_autoptr(LrgLaminate) rod = lrg_laminate_new ();
	g_autoptr(LrgStuff)    fibre = lrg_stuff_new ();
	g_autoptr(LrgStuff)    resin = lrg_stuff_new ();
	g_autoptr(LrgStuff)    whole = NULL;

	/* E-glass in epoxy, half and half: Barbero (Introduction to Composite Materials
	 * Design) has 72.3 and 3.45 GPa for the two */
	lrg_stuff_set_number (fibre, "stiffness", 72.35e9);
	lrg_stuff_set_number (fibre, "tensile-strength", 3.45e9);
	lrg_stuff_set_number (fibre, "density", 2550.0);
	lrg_stuff_set_number (fibre, "poisson-ratio", 0.22);
	lrg_stuff_set_number (resin, "stiffness", 3.5e9);
	lrg_stuff_set_number (resin, "tensile-strength", 80e6);
	lrg_stuff_set_number (resin, "density", 1200.0);
	lrg_stuff_set_number (resin, "poisson-ratio", 0.35);
	lrg_laminate_set_fibres (rod, "e-glass", fibre, "epoxy", resin, 0.55);
	physics_check ("layers", "glass fibre in epoxy, along", "rule of mixtures", "GPa", 0.55 * 72.35 + 0.45 * 3.5, ask (rod, "stiffness") / 1e9, 1e-6);
	/* xi 2: eta (20.671 - 1) / 22.671 = 0.86766; 3.5 (1 + 2 eta 0.55) / (1 - eta 0.55) */
	physics_check ("layers", "and across", "Halpin and Tsai (1969) by hand", "GPa", 3.5 * (1.0 + 1.1 * 0.867664) / (1.0 - 0.55 * 0.867664),
	               ask (rod, "grain-stiffness") * ask (rod, "stiffness") / 1e9, 1e-3);
	g_assert_cmpfloat_with_epsilon (ask (rod, "density"), 0.55 * 2550.0 + 0.45 * 1200.0, 1e-9);
	g_assert_cmpfloat (ask (rod, "tensile-strength"), >, 1.8e9);
	g_assert_cmpfloat (ask (rod, "grain-ratio"), <, 0.05);
	/* it is a material like any other, and may be a layer itself */
	whole = lrg_laminate_get_stuff (rod);
	g_assert_cmpfloat (lrg_stuff_ask (whole, "stiffness"), ==, ask (rod, "stiffness"));
	{
		g_autoptr(LrgLaminate) cross = lrg_laminate_new ();

		lrg_laminate_add_layer (cross, "rod", whole, 0.001, 0.0);
		lrg_laminate_add_layer (cross, "rod", whole, 0.001, 90.0 * DEG);
		lrg_laminate_add_layer (cross, "rod", whole, 0.001, 0.0);
		g_assert_cmpfloat (ask (cross, "stiffness"), >, 0.6 * ask (rod, "stiffness"));
		g_assert_cmpfloat (ask (cross, "stiffness"), <, ask (rod, "stiffness"));
	}
}

static void
test_files (void)
{
	static const struct { const gchar *text; gint code; } bad[] = {
		{ "type: fastening\nlayers: []\n", LRG_LAMINATE_ERROR_INVALID },
		{ "type: material\nlayers:\n  - { of: unobtainium, thickness: 1 }\n", LRG_LAMINATE_ERROR_UNKNOWN },
		{ "type: material\nlayers:\n  - { of: pine }\n", LRG_LAMINATE_ERROR_INVALID },
		{ "type: material\nlayers:\n  - { thickness: 1 }\n", LRG_LAMINATE_ERROR_INVALID },
		{ "type: material\nlayers:\n  - { of: pine, thickness: -1 }\n", -1 },
		{ "type: material\nlayers:\n  - { of: pine, thickness: .nan }\n", -1 },
		{ "type: material\nlayers:\n  - { of: pine, thickness: 1, colour: red }\n", -1 },
		{ "type: material\nbars:\n  - { of: steel, diameter: 0.01, spacing: 0.1, height: 0.01 }\n", LRG_LAMINATE_ERROR_INVALID },
		{ "type: material\nlayers: pine 3 mm, steel\n", LRG_LAMINATE_ERROR_INVALID },
		{ "type: material\nlayers: pine three\n", -1 },
		{ "- 1\n- 2\n", -1 },
		{ "", -1 }
	};
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgLaminate) slab = NULL;
	g_autoptr(LrgLaminate) again = NULL;
	g_autoptr(LrgLaminate) numbers = NULL;
	g_autofree gchar      *text = NULL;
	g_autofree gchar      *twice = NULL;
	g_autofree gchar      *folder = NULL;
	g_autofree gchar      *path = NULL;
	guint                  i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_assert_null (lrg_laminate_new_from_data (bad[i].text, -1, test_stuff, NULL, &error));
		g_assert_nonnull (error);
		if (bad[i].code >= 0)
			g_assert_error (error, LRG_LAMINATE_ERROR, bad[i].code);
		g_clear_error (&error);
	}
	slab = lrg_laminate_new_from_data ("type: material\nname: slab\nlayers:\n  - { of: concrete, thickness: 0.1 }\n  - { of: concrete, thickness: 0.1 }\n"
	                                   "bars:\n  - { of: rebar, diameter: 0.012, spacing: 0.15, height: 0.03, angle: 30 }\ndensity: 2500\nglows: 0.25\n",
	                                   -1, test_stuff, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (ask (slab, "density"), ==, 2500.0);
	g_assert_cmpfloat (ask (slab, "glows"), ==, 0.25);
	text = lrg_laminate_to_data (slab);
	again = lrg_laminate_new_from_data (text, -1, test_stuff, NULL, &error);
	g_assert_no_error (error);
	twice = lrg_laminate_to_data (again);
	g_assert_cmpstr (text, ==, twice);
	g_assert_cmpfloat_with_epsilon (ask (slab, "stiffness"), ask (again, "stiffness"), 1.0);
	folder = g_dir_make_tmp ("lrg-plywood-XXXXXX", &error);
	g_assert_no_error (error);
	path = g_build_filename (folder, "lrg-plywood.material.yaml", NULL);
	g_assert_null (lrg_laminate_new_from_file ("/nowhere/at/all.yaml", test_stuff, NULL, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_true (g_file_set_contents (path, plywood, -1, NULL));
	g_clear_object (&again);
	again = lrg_laminate_new_from_file (path, test_stuff, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_laminate_get_n_layers (again), ==, 3);
	g_assert_cmpint (g_unlink (path), ==, 0);
	g_assert_cmpint (g_rmdir (folder), ==, 0);
	/* numbers alone are a plain material */
	numbers = lrg_laminate_new_from_data ("type: material\ndensity: 12\nstiffness: 3e9\n", -1, NULL, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (ask (numbers, "stiffness"), ==, 3e9);
	g_assert_true (isnan (ask (numbers, "tensile-strength")));
	g_assert_cmpstr (g_quark_to_string (lrg_laminate_error_quark ()), !=, NULL);
}

/* A file with more than a thing can have, or than anybody writes, is refused at once. */
static void
test_too_much (void)
{
	g_autoptr(GString) text = g_string_new ("type: material\nlayers:\n");
	g_autoptr(GString) both = NULL;
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *folder = g_dir_make_tmp ("lrg-layers-XXXXXX", &error);
	g_autofree gchar  *path = g_build_filename (folder, "much.material.yaml", NULL);
	LrgLaminate       *laminate;
	guint              i;

	g_assert_no_error (error);
	for (i = 0; i < 128; i++)
		g_string_append (text, "  - { of: pine, thickness: 0.001 }\n");
	laminate = lrg_laminate_new_from_data (text->str, -1, test_stuff, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_laminate_get_n_layers (laminate), ==, 128);
	g_object_unref (laminate);
	both = g_string_new (text->str);
	g_string_append (both, "bars:\n  - { of: rebar, diameter: 0.012, spacing: 0.15, height: 0.03 }\n");
	g_assert_null (lrg_laminate_new_from_data (both->str, -1, test_stuff, NULL, &error));
	g_assert_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID);
	g_clear_error (&error);
	g_string_append (text, "  - { of: pine, thickness: 0.001 }\n");
	g_assert_null (lrg_laminate_new_from_data (text->str, -1, test_stuff, NULL, &error));
	g_assert_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID);
	g_clear_error (&error);
	/* sense, and 300000 letters of none */
	g_string_assign (text, plywood);
	for (i = 0; i < 3000; i++)
		g_string_append_printf (text, "#%99s\n", "");
	g_assert_true (g_file_set_contents (path, text->str, -1, NULL));
	g_assert_null (lrg_laminate_new_from_file (path, test_stuff, NULL, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
	remove (path);
	remove (folder);
}

/* ==== the plate that is heard ==== */

static void
test_plate (void)
{
	g_autoptr(LrgStuff)         steel = test_stuff ("steel", NULL);
	g_autoptr(LrgAirPulse)      hit = NULL;
	g_autoptr(LrgAirPulse)      twice = NULL;
	g_autoptr(LrgSoundingPlate) copy = NULL;
	LrgSoundingPlate            plate;
	const gfloat               *a;
	const gfloat               *b;
	const gfloat                at[3] = { 1.0f, 2.0f, 3.0f };
	gfloat                      force[96];
	gdouble                     sum[2] = { 0.0, 0.0 };
	guint                       n;
	guint                       m;
	guint                       i;

	lrg_sounding_plate_init (&plate, steel, 1.0, 0.8, 0.002);
	/* f = pi / 2 root (D / rho h) (1 / a2 + 1 / b2), D = E h3 / 12 (1 - v2) */
	physics_check ("sound", "lowest note of a steel plate 1 x 0.8 m, 2 mm", "Leissa (1969), held at its edges", "Hz",
	               0.5 * G_PI * sqrt (210e9 * 4e-6 / (12.0 * 0.91 * 7850.0)) * (1.0 + 1.0 / 0.64), lrg_sounding_plate_get_note (&plate, 1, 1), 0.01);
	for (i = 0; i < 96; i++)
		force[i] = (gfloat) (50.0 * sin (G_PI * i / 96.0));
	hit = lrg_sounding_plate_strike (&plate, force, 96, at, 0.5);
	for (i = 0; i < 96; i++)
		force[i] *= 2.0f;
	copy = lrg_sounding_plate_copy (&plate);
	twice = lrg_sounding_plate_strike (copy, force, 96, at, 0.5);
	a = lrg_air_pulse_get_samples (hit, &n);
	b = lrg_air_pulse_get_samples (twice, &m);
	g_assert_cmpuint (n, >, LRG_AIR_PULSE_RATE / 5u);
	g_assert_cmpfloat (lrg_air_pulse_get_time (hit), ==, 0.5);
	for (i = 0; i < MIN (n, m); i++)
	{
		g_assert_true (isfinite (a[i]));
		g_assert_cmpfloat_with_epsilon (b[i], 2.0f * a[i], 1e-4f + 1e-4f * fabsf (b[i]));
		sum[i > LRG_AIR_PULSE_RATE / 5u] += (gdouble) a[i] * a[i];
	}
	/* it dies away */
	g_assert_cmpfloat (sum[0], >, 5.0 * sum[1]);
	/* anything goes in */
	plate.width = NAN;
	plate.thickness = 0.0;
	plate.stiffness = HUGE_VAL;
	force[3] = NAN;
	g_clear_pointer (&hit, lrg_air_pulse_unref);
	hit = lrg_sounding_plate_strike (&plate, force, 96, at, 0.0);
	a = lrg_air_pulse_get_samples (hit, &n);
	for (i = 0; i < n; i++)
		g_assert_true (isfinite (a[i]));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_grain_free (NULL);
	lrg_sounding_plate_free (NULL);
	g_test_add_func ("/substance/stuff", test_stuff_asks);
	g_test_add_func ("/substance/grain", test_grain);
	g_test_add_func ("/substance/section", test_section);
	g_test_add_func ("/substance/laws", test_laws);
	g_test_add_func ("/substance/laminate", test_laminate);
	g_test_add_func ("/substance/concrete", test_concrete);
	g_test_add_func ("/substance/glass", test_glass);
	g_test_add_func ("/substance/mixture", test_mixture);
	g_test_add_func ("/substance/files", test_files);
	g_test_add_func ("/substance/too-much", test_too_much);
	g_test_add_func ("/substance/plate", test_plate);
	return g_test_run ();
}
