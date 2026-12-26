/* test-heating.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Heat through things, and what it makes of them: against exact solutions, the
 * Eurocodes and measurements; and the books of all that goes off.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"
#include "lrg-substance-numbers.h"

#define STEFAN 5.670374e-8

static LrgHeating *
thing (const SubstanceNumber *numbers,
       LrgHeatShape           shape,
       gdouble                thickness,
       gdouble                wetness,
       gdouble                temperature,
       guint                  cells)
{
	return lrg_heating_new (substance_numbers_ask, (gpointer) numbers, NULL, shape, thickness, wetness, temperature, cells);
}

static void
both_faces (LrgHeating        *self,
            const LrgHeatFace *face)
{
	lrg_heating_set_face (self, 0, face);
	lrg_heating_set_face (self, 1, face);
}

/* ISO 834, the fire of furnaces, in kelvin */
static gdouble
standard_fire (gdouble seconds)
{
	return 293.15 + 345.0 * log10 (8.0 * seconds / 60.0 + 1.0);
}

/* what must be true at any time */
static void
check_books (LrgHeating *self,
             gdouble     mass,
             gdouble     heat)
{
	LrgHeatBooks b;
	gdouble      there, scale;

	lrg_heating_get_books (self, &b);
	there = b.solid + b.char_left + b.ash + b.water + b.melt + b.slag + b.steam + b.smoke + b.burnt + b.char_burnt;
	g_assert_cmpfloat_with_epsilon (there / mass, 1.0, 1e-9);
	g_assert_cmpfloat (fabs (b.burnt + b.char_burnt + b.oxygen - b.carbon_dioxide - b.carbon_monoxide - b.vapour - b.soot), <=, 1e-9 * mass);
	scale = fabs (b.heat_in) + fabs (b.heat_glow) + fabs (b.heat_off) + fabs (heat) + mass * 100.0;
	g_assert_cmpfloat (fabs (heat + b.heat_in + b.heat_glow - b.heat_split - b.heat_off - b.heat_stored) / scale, <, 1e-9);
	g_assert_cmpfloat (b.oxygen, >=, -1e-12 * mass);
}

static void
begun (LrgHeating *self,
       gdouble    *mass,
       gdouble    *heat)
{
	LrgHeatBooks b;

	lrg_heating_get_books (self, &b);
	*mass = b.solid + b.water;
	*heat = b.heat_stored;
}

/* ==========================================================================
 * Exact solutions
 * ========================================================================== */

/* a material whose numbers are easy: 1e-5 m2/s */
static const SubstanceNumber plain[] = {
	{ "density", 1000.0, { { 0 } } }, { "heat-capacity", 1000.0, { { 0 } } }, { "conductivity", 10.0, { { 0 } } }, { "emissivity", 0.0, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Bodies that are cooled in air: one term of the series (Incropera, table 5.1). */
static void
test_cooling (void)
{
	static const struct
	{
		LrgHeatShape shape;
		const gchar *name;
		gdouble      c, z;
	} rows[] = { { LRG_HEAT_PLATE, "plate", 1.1191, 0.8603 }, { LRG_HEAT_BAR, "bar", 1.2071, 1.2558 }, { LRG_HEAT_BALL, "ball", 1.2732, 1.5708 } };
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgHeating) body = thing (plain, rows[i].shape, 0.02, 0, 400.0, 60);
		LrgHeatFace           f;
		guint                 s;

		/* Biot number 1, Fourier number 1 */
		lrg_heat_face_init (&f, 300.0, 1000.0);
		both_faces (body, &f);
		for (s = 0; s < 1000; s++)
			lrg_heating_advance (body, 0.01);
		physics_check ("heating", physics_words ("Middle of a %s cooled in air, Bi 1, Fo 1", rows[i].name), "Incropera, table 5.1", "K",
		               300.0 + 100.0 * rows[i].c * exp (-rows[i].z * rows[i].z), lrg_heating_get_temperature (body, 0.01), 0.3);
	}
}

/* Ice that melts from a warm face, and two bodies that touch. */
static void
test_exact (void)
{
	static const SubstanceNumber ice[] = {
		{ "density", 1000.0, { { 0 } } }, { "heat-capacity", 2000.0, { { 0 } } }, { "conductivity", 2.0, { { 0 } } }, { "emissivity", 0.0, { { 0 } } },
		{ "melting-point", 300.0, { { 0 } } }, { "melting-heat", 100e3, { { 0 } } }, { NULL, 0.0, { { 0 } } }
	};
	static const SubstanceNumber cork[] = {
		{ "density", 200.0, { { 0 } } }, { "heat-capacity", 1000.0, { { 0 } } }, { "conductivity", 0.05, { { 0 } } }, { "emissivity", 0.0, { { 0 } } }, { NULL, 0.0, { { 0 } } }
	};
	g_autoptr(LrgHeating) block = thing (ice, LRG_HEAT_PLATE, 0.05, 0, 299.999, 200);
	g_autoptr(LrgHeating) hot = thing (plain, LRG_HEAT_PLATE, 0.2, 0, 400.0, 256);
	g_autoptr(LrgHeating) cold = thing (cork, LRG_HEAT_PLATE, 0.05, 0, 300.0, 256);
	LrgHeatFace           f;
	gdouble               l = 0.5;
	gdouble               a, b, mass, heat;
	guint                 i;

	/* Stefan 1891: 20 K over the melting point at the face; l e^(l l) erf l = St / sqrt pi */
	for (i = 0; i < 100; i++)
		l = 0.5 * (l + 0.4 / (sqrt (G_PI) * exp (l * l) * erf (l)));
	lrg_heat_face_init (&f, 299.999, 0.0);
	f.touching = 320.0;
	f.touch = 1e7;
	lrg_heating_set_face (block, 0, &f);
	begun (block, &mass, &heat);
	for (i = 0; i < 1000; i++)
		lrg_heating_advance (block, 0.2);
	physics_check ("heating", "Melted from a face 20 K over the melting point, 200 s", "Stefan 1891", "mm", 1e3 * 2.0 * l * sqrt (1e-6 * 200.0),
	               1e3 * 0.05 * lrg_heating_get_molten_share (block), 0.15);
	check_books (block, mass, heat);

	/* a hot metal and cork: the skin between them has the mean of both by sqrt (k rho c) */
	lrg_heat_face_init (&f, 300.0, 0.0);
	both_faces (cold, &f);
	both_faces (hot, &f);
	for (i = 0; i < 400; i++)
	{
		lrg_heating_touch (hot, 0, cold, 0, 1e7, 0.05);
		lrg_heating_advance (hot, 0.05);
		lrg_heating_advance (cold, 0.05);
	}
	a = sqrt (10.0 * 1e6);
	b = sqrt (0.05 * 200.0 * 1000.0);
	physics_check ("heating", "Skin of cork that touches hot metal", "both by √(k ρ c), Carslaw and Jaeger", "K", (400.0 * a + 300.0 * b) / (a + b),
	               lrg_heating_get_face_temperature (cold, 0), 1.5);
	{
		LrgHeatBooks x, y;

		lrg_heating_get_books (hot, &x);
		lrg_heating_get_books (cold, &y);
		g_assert_cmpfloat_with_epsilon (x.heat_in / y.heat_in, -1.0, 1e-9);
	}
}

/* ==========================================================================
 * Glass and stone
 * ========================================================================== */

/* Malou, Hamidouche, Bouaouadja, Chevalier and Fantozzi, Ceramics-Silikaty 57 (2013):
 * 3 mm of glass at 290 degrees C between two jets of air at 20, 600 W/(m2 K). */
static void
test_glass (void)
{
	/* their numbers: 1.576 + 9e-4 T - 3e-6 T2 W/(m K), T in degrees C; 217.7 + 1.01 T - 8e-4 T2
	 * J/(kg K), T in kelvin; 600 W/(m2 K) are all that cools it */
	static const SubstanceNumber theirs[] = {
		{ "density", 2500.0, { { 0 } } }, { "conductivity", 1.576, { { 293.15, 1.0107 }, { 373.15, 1.0381 }, { 473.15, 1.0381 }, { 573.15, 1.0 } } },
		{ "heat-capacity", 445.0, { { 293.15, 1.0 }, { 373.15, 1.086 }, { 473.15, 1.161 }, { 573.15, 1.200 } } },
		{ "stiffness", 72e9, { { 0 } } }, { "poisson-ratio", 0.22, { { 0 } } }, { "expansion", 9e-6, { { 0 } } }, { "emissivity", 0.0, { { 0 } } },
		{ NULL, 0.0, { { 0 } } }
	};
	g_autoptr(LrgHeating) pane = thing (theirs, LRG_HEAT_PLATE, 0.003, 0, 563.15, 40);
	g_autoptr(LrgHeating) warm = thing (numbers_glass, LRG_HEAT_PLATE, 0.003, 0, 340.0, 40);
	g_autoptr(LrgHeating) splashed = thing (numbers_glass, LRG_HEAT_PLATE, 0.003, 0, 470.0, 40);
	g_autoptr(LrgHeating) steel = thing (numbers_steel, LRG_HEAT_PLATE, 0.003, 0, 470.0, 12);
	LrgHeatFace           f;
	gdouble               most = 0.0, when = 0.0, pull = 0.0;
	guint                 i;

	lrg_heat_face_init (&f, 293.15, 600.0);
	both_faces (pane, &f);
	for (i = 1; i <= 6000; i++)
	{
		const gdouble apart = lrg_heating_get_temperature (pane, 0.0015) - lrg_heating_get_face_temperature (pane, 0);

		if (apart > most)
		{
			most = apart;
			when = i * 1e-3;
		}
		pull = MAX (pull, lrg_heating_get_stress (pane, NULL));
		lrg_heating_advance (pane, 1e-3);
	}
	physics_check ("heating", "Glass of 290 °C in cold air jets, middle over skin", "Malou and others 2013", "K", 56.8, most, 6.0);
	/* they saw it after 1.44 s; by their own numbers the heat to be taken off until then is a
	 * third of what the air takes, so their jet may have needed a while to come */
	g_test_message ("the most of it after %.2f s", when);
	physics_check ("heating", "Pull at its skin, which broke it", "Malou and others 2013", "MPa", 34.0, 1e-6 * pull, 5.0);

	/* a cold splash on one side: water takes 5000 W/(m2 K) */
	lrg_heat_face_init (&f, 288.0, 5000.0);
	lrg_heating_set_face (warm, 0, &f);
	lrg_heating_set_face (splashed, 0, &f);
	lrg_heating_set_face (steel, 0, &f);
	lrg_heating_advance (warm, 3.0);
	lrg_heating_advance (splashed, 3.0);
	lrg_heating_advance (steel, 3.0);
	g_assert_false (lrg_heating_is_cracked (warm));
	g_assert_true (lrg_heating_is_cracked (splashed));
	g_assert_false (lrg_heating_is_cracked (steel));
}

/* ==========================================================================
 * Steel
 * ========================================================================== */

static void
test_steel (void)
{
	g_autoptr(LrgHeating) section = thing (numbers_steel, LRG_HEAT_PLATE, 0.010, 0, 293.15, 8);
	gdouble               t = 293.15;
	guint                 i;
	guint                 k;

	/* EN 1993-1-2, 4.2.5.1: a bare section of 10 mm between two fires, 200 1/m */
	for (i = 0; i < 1200; i++)
	{
		const gdouble gas = standard_fire (i + 0.5);
		const gdouble c = substance_numbers_ask ((gpointer) numbers_steel, "heat-capacity", t, 0, 0);
		LrgHeatFace   f;

		t += 200.0 / (c * 7850.0) * (25.0 * (gas - t) + 0.7 * STEFAN * (pow (gas, 4) - pow (t, 4)));
		lrg_heat_face_init (&f, gas, 25.0);
		both_faces (section, &f);
		lrg_heating_advance (section, 1.0);
		if (i == 599 || i == 1199)
			physics_check ("heating", physics_words ("Bare steel of 10 mm after %u min of the standard fire", (i + 1) / 60), "EN 1993-1-2, eq. 4.25", "°C",
			               t - 273.15, lrg_heating_get_temperature (section, NAN) - 273.15, 6.0);
	}

	/* when it gives way under some share of what it bears cold */
	for (k = 0; k < 3; k++)
	{
		const gdouble mu = 0.3 + 0.2 * k;
		const gdouble says = 39.19 * log (1.0 / (0.9674 * pow (mu, 3.833)) - 1.0) + 482.0;
		gdouble       low = 20.0, high = 1200.0;
		gdouble       cold;

		{
			g_autoptr(LrgHeating) plate = thing (numbers_steel, LRG_HEAT_PLATE, 0.02, 0, 293.15, 24);

			cold = lrg_heating_get_moment (plate);
			if (k == 0)
				physics_check ("heating", "Steel plate of 20 mm yields through at", "f b h² / 4", "kNm/m", 235e6 * 4e-4 / 4.0 * 1e-3, 1e-3 * cold, 0.1);
		}
		for (i = 0; i < 30; i++)
		{
			const gdouble         at = 0.5 * (low + high);
			g_autoptr(LrgHeating) plate = thing (numbers_steel, LRG_HEAT_PLATE, 0.02, 0, 273.15 + at, 24);

			if (lrg_heating_get_bow (plate, mu * cold) < 1e6)
				low = at;
			else
				high = at;
		}
		physics_check ("heating", physics_words ("Steel under %.0f %% of what it bears gives way at", 100.0 * mu), "EN 1993-1-2, eq. 4.22", "°C", says, low, 12.0);
	}
	/* while it is cold it bends as a plate does: M / (E I), and springs back */
	{
		g_autoptr(LrgHeating) plate = thing (numbers_steel, LRG_HEAT_PLATE, 0.02, 0, 293.15, 24);

		g_assert_cmpfloat_with_epsilon (lrg_heating_get_bow (plate, 1000.0) * 210e9 * 8e-6 / 12.0 / 1000.0, 1.0, 1e-3);
	}
}

/* NBS Letter Circular 630 (1941): steel is blue after 3 or 4 hours at 260 degrees C and
 * after a minute at 370; before that straw, then brown and purple. */
static void
test_tint (void)
{
	g_autoptr(LrgHeating) slow = thing (numbers_steel, LRG_HEAT_PLATE, 0.002, 0, 533.15, 4);
	g_autoptr(LrgHeating) quick = thing (numbers_steel, LRG_HEAT_PLATE, 0.002, 0, 643.15, 4);
	g_autoptr(LrgHeating) scaled = thing (numbers_steel, LRG_HEAT_PLATE, 0.02, 0, 1273.15, 4);
	LrgHeatFace           f;
	gdouble               c[3];
	gboolean              straw = FALSE;
	gboolean              purple = FALSE;
	gdouble               blue = 0.0;
	guint                 i;

	lrg_heat_face_init (&f, 533.15, 50.0);
	both_faces (slow, &f);
	for (i = 1; i <= 600 && blue == 0.0; i++)
	{
		lrg_heating_advance (slow, 60.0);
		lrg_heating_get_tint (slow, 0, c);
		/* yellow: the blue is gone first */
		if (c[0] > c[1] && c[1] > c[2] + 0.1 && c[0] > 0.7)
			straw = TRUE;
		if (straw && c[0] > c[1] + 0.05 && c[2] > c[1] + 0.02)
			purple = TRUE;
		if (purple && c[2] > c[1] + 0.03 && c[2] > c[0] + 0.15)
			blue = i / 60.0;
	}
	g_assert_true (straw);
	g_assert_true (purple);
	physics_check ("heating", "Steel at 260 °C is blue after", "NBS Letter Circular 630, 3 or 4 h", "h", 3.5, blue, 1.0);
	lrg_heat_face_init (&f, 643.15, 50.0);
	both_faces (quick, &f);
	for (i = 1; i <= 300; i++)
	{
		lrg_heating_advance (quick, 1.0);
		lrg_heating_get_tint (quick, 0, c);
		if (c[2] > c[1] + 0.03 && c[2] > c[0] + 0.15)
			break;
	}
	physics_check ("heating", "Steel at 370 °C is blue after", "NBS Letter Circular 630, a minute", "s", 60.0, i, 20.0);
	/* red hot for an hour: scale */
	lrg_heat_face_init (&f, 1273.15, 50.0);
	both_faces (scaled, &f);
	for (i = 0; i < 60; i++)
		lrg_heating_advance (scaled, 60.0);
	physics_check ("heating", "Scale on iron after an hour at 1000 °C", "Paidassi 1957 in Mi and others 2021", "µm",
	               1e6 * sqrt (2.0 * 2.67e-4 * exp (-20319.0 / 1273.15) * 3600.0), 1e6 * lrg_heating_get_tint (scaled, 0, NULL), 5.0);
}

/* ==========================================================================
 * Fire
 * ========================================================================== */

/* EN 1995-1-2: 0.65 mm a minute for timber from one side in the standard fire. */
static void
test_charring (void)
{
	g_autoptr(LrgHeating) wall = thing (numbers_timber, LRG_HEAT_PLATE, 0.10, 0.12, 293.15, 100);
	gdouble               mass, heat, deep[3];
	guint                 i;

	begun (wall, &mass, &heat);
	for (i = 0; i < 3600; i++)
	{
		LrgHeatFace f;

		lrg_heat_face_init (&f, standard_fire (i + 0.5), 25.0);
		/* a furnace has some 5 % of oxygen, and the flames are in its temperature */
		f.oxygen = 0.25;
		lrg_heating_set_face (wall, 0, &f);
		lrg_heating_advance (wall, 1.0);
		if (i % 1200 == 1199)
			deep[i / 1200] = 1e3 * lrg_heating_get_char_depth (wall, 0);
		if (i == 1799)
		{
			/* the hot wood behind the char is weak: EN 1995-1-2 takes 7 mm off for it, tests
			 * have found 5 to 15 */
			const gdouble there = lrg_heating_get_sound_thickness (wall);
			const gdouble weak = 1e3 * (there - lrg_heating_ask (wall, "tensile-strength", 293, 0, 0) / 24e6 * there);

			g_test_message ("timber after half an hour of it bears as if %.1f mm more were gone", weak);
			g_assert_cmpfloat (weak, >, 5.0);
			g_assert_cmpfloat (weak, <, 15.0);
		}
	}
	physics_check ("heating", "Timber charred after 20 min of the standard fire", "EN 1995-1-2, 0.65 mm/min", "mm", 13.0, deep[0], 2.6);
	physics_check ("heating", "after 40 min", "EN 1995-1-2, 0.65 mm/min", "mm", 26.0, deep[1], 4.0);
	physics_check ("heating", "after 60 min", "EN 1995-1-2, 0.65 mm/min", "mm", 39.0, deep[2], 6.0);
	/* a hand's breadth behind it is cool */
	g_assert_cmpfloat (lrg_heating_get_face_temperature (wall, 1), <, 330.0);
	check_books (wall, mass, heat);
}

static void
test_burning (void)
{
	g_autoptr(LrgHeating) slab = thing (numbers_acrylic, LRG_HEAT_PLATE, 0.05, 0, 293.15, 60);
	g_autoptr(LrgHeating) shone = thing (numbers_acrylic, LRG_HEAT_PLATE, 0.05, 0, 293.15, 60);
	LrgHeatFace           f;
	LrgHeatBooks          was, now;
	gdouble               mass, heat;
	guint                 i;

	/* no air, 40 kW/m2: what it takes by what goes off, once it is steady */
	lrg_heat_face_init (&f, 293.15, 0.0);
	f.radiant = 0.0;
	f.flux = 40e3;
	f.oxygen = 0.0;
	lrg_heating_set_face (shone, 0, &f);
	begun (shone, &mass, &heat);
	lrg_heating_advance (shone, 700.0);
	lrg_heating_get_books (shone, &was);
	lrg_heating_advance (shone, 200.0);
	lrg_heating_get_books (shone, &now);
	physics_check ("heating", "Acrylic under 40 kW/m² without air: heat for a gram of gas", "NISTIR 88-3809, by the slope", "kJ/g", 1.89,
	               1e-6 * (now.heat_in - was.heat_in) / (now.smoke - was.smoke), 0.15);
	check_books (shone, mass, heat);

	/* lit and left alone it burns on: some 5 to 10 g/(m2 s) for a small slab */
	lrg_heat_face_init (&f, 293.15, 10.0);
	f.flame = TRUE;
	f.flux = 40e3;
	lrg_heating_set_face (slab, 0, &f);
	begun (slab, &mass, &heat);
	for (i = 0; i < 600 && !lrg_heating_is_burning (slab, 0, NULL); i++)
		lrg_heating_advance (slab, 0.5);
	g_assert_true (lrg_heating_is_burning (slab, 0, NULL));
	g_test_message ("acrylic lights after %.0f s under 40 kW/m2", i * 0.5);
	/* the heater fades in ten minutes: cut off at once it leaves a thin hot skin over cold
	 * acrylic, and that goes out */
	f.flame = FALSE;
	for (i = 0; i < 600; i++)
	{
		f.flux = 40e3 * (599 - i) / 600.0;
		lrg_heating_set_face (slab, 0, &f);
		lrg_heating_advance (slab, 1.0);
	}
	lrg_heating_advance (slab, 400.0);
	lrg_heating_get_books (slab, &was);
	lrg_heating_advance (slab, 100.0);
	lrg_heating_get_books (slab, &now);
	g_assert_true (lrg_heating_is_burning (slab, 0, NULL));
	g_test_message ("a small slab of acrylic burns by itself with %.2f g/(m2 s)", 10.0 * (now.burnt - was.burnt));
	g_assert_cmpfloat (10.0 * (now.burnt - was.burnt), >, 2.5);
	g_assert_cmpfloat (10.0 * (now.burnt - was.burnt), <, 15.0);
	/* 24.9 less what soot (0.022 by 32.8) and carbon monoxide (0.005 by 10.1) have kept */
	physics_check ("heating", "Heat of its flames by the gas that burns", "24.9 MJ/kg less soot; Tewarson, NIST", "MJ/kg", 24.13,
	               1e-6 * (now.heat_flame - was.heat_flame) / (now.burnt - was.burnt), 0.6);
	check_books (slab, mass, heat);
	/* too little air puts it out */
	f.oxygen = 0.55;
	lrg_heating_set_face (slab, 0, &f);
	lrg_heating_advance (slab, 1.0);
	g_assert_false (lrg_heating_is_burning (slab, 0, NULL));
}

/* A sheet of paper turns to ash, a log alone goes out and glows, a chair drips. */
static void
test_kinds (void)
{
	g_autoptr(LrgHeating) sheet = thing (numbers_paper, LRG_HEAT_PLATE, 0.0001, 0.07, 293.15, 0);
	g_autoptr(LrgHeating) log = thing (numbers_oak, LRG_HEAT_BAR, 0.06, 0.12, 293.15, 0);
	g_autoptr(LrgHeating) blown = thing (numbers_oak, LRG_HEAT_BAR, 0.06, 0.12, 293.15, 0);
	g_autofree gchar     *saved = NULL;
	g_autoptr(LrgHeating) chair = thing (numbers_polypropylene, LRG_HEAT_PLATE, 0.003, 0, 293.15, 24);
	LrgHeatFace           f;
	LrgHeatBooks          b;
	gdouble               mass, heat;
	guint                 i;

	begun (sheet, &mass, &heat);
	lrg_heat_face_init (&f, 293.15, 15.0);
	f.temperature = f.radiant = 1000.0;
	f.flame = TRUE;
	both_faces (sheet, &f);
	for (i = 0; i < 500 && !lrg_heating_is_burning (sheet, 0, NULL); i++)
		lrg_heating_advance (sheet, 0.01);
	g_test_message ("paper lights after %.2f s", i * 0.01);
	g_assert_cmpuint (i, <, 500);
	for (i = 0; i < 60; i++)
		lrg_heating_advance (sheet, 1.0);
	lrg_heating_get_books (sheet, &b);
	physics_check ("heating", "Ash of 75 g of paper in a fire", "a tenth of it is chalk", "g", 7.5, 1e3 * b.ash, 0.05);
	g_assert_cmpfloat (b.char_left, <, 0.05 * mass);
	check_books (sheet, mass, heat);

	begun (log, &mass, &heat);
	lrg_heat_face_init (&f, 1100.0, 25.0);
	f.flame = TRUE;
	lrg_heating_set_face (log, 0, &f);
	lrg_heating_advance (log, 600.0);
	g_assert_true (lrg_heating_is_burning (log, 0, NULL));
	g_test_message ("oak of 60 mm after 10 minutes in a fire: %.1f mm charred", 1e3 * lrg_heating_get_char_depth (log, 0));
	/* out of the fire a single log stops burning and goes dark in still air; blown at, its
	 * embers glow on */
	saved = lrg_heating_save (log);
	g_assert_true (lrg_heating_load (blown, saved));
	lrg_heat_face_init (&f, 293.15, 8.0);
	lrg_heating_set_face (log, 0, &f);
	f.transfer = 80.0;
	lrg_heating_set_face (blown, 0, &f);
	lrg_heating_advance (log, 600.0);
	lrg_heating_advance (blown, 600.0);
	g_assert_false (lrg_heating_is_burning (log, 0, NULL));
	g_test_message ("embers after ten minutes: %.0f K in still air, %.0f K in a draught", lrg_heating_get_face_temperature (log, 0),
	                lrg_heating_get_face_temperature (blown, 0));
	g_assert_cmpfloat (lrg_heating_get_face_temperature (log, 0), <, 600.0);
	g_assert_cmpfloat (lrg_heating_get_face_temperature (blown, 0), >, 800.0);
	g_assert_cmpfloat (lrg_heating_get_face_temperature (blown, 0), <, 1500.0);
	check_books (blown, mass, heat);
	check_books (log, mass, heat);

	begun (chair, &mass, &heat);
	lrg_heat_face_init (&f, 1000.0, 20.0);
	f.flame = TRUE;
	f.fall = 0.4;
	both_faces (chair, &f);
	lrg_heating_advance (chair, 400.0);
	lrg_heating_get_books (chair, &b);
	g_test_message ("a chair: %.0f %% dripped off, %.0f %% burnt, %.2g kg of soot", 100.0 * b.melt / mass, 100.0 * b.burnt / mass, b.soot);
	g_assert_cmpfloat (b.melt, >, 0.1 * mass);
	g_assert_cmpfloat (b.burnt, >, 0.1 * mass);
	check_books (chair, mass, heat);
}

/* Aluminium melts at its point, runs off and leaves nothing; dirty metal gives slag. */
static void
test_melting (void)
{
	SubstanceNumber       dirty[24];
	g_autoptr(LrgHeating) plate = NULL;
	g_autoptr(LrgHeating) pan = thing (numbers_aluminium, LRG_HEAT_PLATE, 0.005, 0, 293.15, 0);
	LrgHeatFace           f;
	LrgHeatBooks          b;
	gdouble               mass, heat, stood = 0.0, last = 0.0, taken = 0.0, slag = 0.0;
	guint                 i;

	memset (dirty, 0, sizeof dirty);
	for (i = 0; numbers_aluminium[i].name != NULL && i < 22; i++)
		dirty[i] = numbers_aluminium[i];
	dirty[i].name = "slag-share";
	dirty[i].value = 0.08;
	plate = thing (dirty, LRG_HEAT_PLATE, 0.005, 0, 293.15, 0);
	lrg_heat_face_init (&f, 1200.0, 30.0);
	f.flux = 30e3;
	both_faces (pan, &f);
	f.fall = 0.5;
	both_faces (plate, &f);
	begun (plate, &mass, &heat);
	for (i = 0; i < 1500; i++)
	{
		gdouble with, t;

		lrg_heating_advance (plate, 0.5);
		lrg_heating_advance (pan, 0.5);
		taken += lrg_heating_take_melt (plate, &with, &t);
		slag += with;
		if (fabs (lrg_heating_get_temperature (pan, NAN) - 933.5) < 0.5)
			stood += 0.5;
		last = lrg_heating_get_temperature (pan, NAN);
	}
	lrg_heating_get_books (plate, &b);
	g_assert_cmpfloat_with_epsilon (b.melt, taken, 1e-9);
	g_assert_cmpfloat_with_epsilon (slag / (slag + taken), 0.08, 1e-9);
	g_assert_cmpfloat (slag + taken, >, 0.95 * mass);
	check_books (plate, mass, heat);
	/* in the pan it stood at 660 degrees C for as long as 397 kJ/kg need at what comes in there */
	physics_check ("heating", "5 mm of aluminium stand at 660 °C for", "13.5 kg/m² x 397 kJ/kg by the heat that comes in", "s",
	               13.5 * 397e3 / (2.0 * (30.0 * (1200.0 - 933.5) + 0.3 * STEFAN * (pow (1200.0, 4) - pow (933.5, 4)) + 0.3 * 30e3)), stood, 8.0);
	g_assert_cmpfloat (last, >, 950.0);
	/* it sets again and gives the same heat back */
	lrg_heating_get_books (pan, &b);
	lrg_heat_face_init (&f, 293.15, 200.0);
	both_faces (pan, &f);
	lrg_heating_advance (pan, 3000.0);
	lrg_heating_get_books (pan, &b);
	g_assert_cmpfloat (lrg_heating_get_molten_share (pan), ==, 0.0);
	g_assert_cmpfloat (fabs (b.heat_in), <, 13.5 * 900.0 * 0.5);
}

/* ==========================================================================
 * Steps, saving, nonsense, cost
 * ========================================================================== */

static void
through (const SubstanceNumber *numbers,
         gdouble                dt,
         gdouble                lasts,
         gdouble               *out)
{
	g_autoptr(LrgHeating) a = thing (numbers, LRG_HEAT_PLATE, 0.012, 0.0, 293.15, 0);
	LrgHeatBooks          b;
	LrgHeatFace           f;
	gdouble               t = 0.0;

	lrg_heat_face_init (&f, 1100.0, 25.0);
	f.flame = TRUE;
	f.fall = 0.5;
	lrg_heating_set_face (a, 0, &f);
	while (t < lasts - 1e-6)
	{
		lrg_heating_advance (a, MIN (dt, lasts - t));
		t += dt;
	}
	lrg_heating_get_books (a, &b);
	out[0] = lrg_heating_get_face_temperature (a, 0);
	out[1] = b.solid;
	out[2] = b.heat_in;
	out[3] = b.burnt + b.melt;
}

static void
test_steps (void)
{
	static const struct
	{
		const gchar           *name;
		const SubstanceNumber *numbers;
		gdouble                lasts;       /* all of the plastic is gone after four minutes */
	} rows[] = { { "steel", numbers_steel, 240 }, { "aluminium", numbers_aluminium, 240 }, { "oak", numbers_oak, 240 },
	             { "polypropylene", numbers_polypropylene, 120 } };
	static const gdouble steps[] = { 1.0 / 60.0, 0.5, 240.0 };
	guint                m;
	guint                s;
	guint                i;

	for (m = 0; m < G_N_ELEMENTS (rows); m++)
	{
		gdouble fine[4], worst = 0.0;

		through (rows[m].numbers, 0.005, rows[m].lasts, fine);
		for (s = 0; s < G_N_ELEMENTS (steps); s++)
		{
			gdouble out[4];

			through (rows[m].numbers, steps[s], rows[m].lasts, out);
			g_test_message ("%s, %g s: skin %.1f K, solid %.4f, heat %.0f, gone %.4f kg", rows[m].name, steps[s], out[0], out[1], out[2], out[3]);
			for (i = 0; i < 4; i++)
				/* masses by that of the whole piece */
				worst = MAX (worst, fabs (out[i] - fine[i]) / (i == 1 || i == 3 ? fine[1] + fine[3] : fabs (fine[i])));
		}
		physics_check ("heating", physics_words ("%s for %g min in a fire, in one step or in those of 5 ms", rows[m].name, rows[m].lasts / 60.0), "the same", "%", 0.0, 100.0 * worst, m < 2 ? 0.1 : 4.0);
	}
}

static void
test_saving (void)
{
	g_autoptr(LrgHeating) a = thing (numbers_oak, LRG_HEAT_PLATE, 0.02, 0.1, 293.15, 0);
	g_autoptr(LrgHeating) b = thing (numbers_oak, LRG_HEAT_PLATE, 0.02, 0.1, 293.15, 0);
	g_autofree gchar     *text = NULL;
	g_autofree gchar     *text_a = NULL;
	g_autofree gchar     *text_b = NULL;
	GRand                *rand = g_rand_new_with_seed (3);
	LrgHeatFace           f;
	guint                 i;

	lrg_heat_face_init (&f, 1200.0, 25.0);
	f.flame = TRUE;
	both_faces (a, &f);
	both_faces (b, &f);
	lrg_heating_advance (a, 333.3);
	text = lrg_heating_save (a);
	g_assert_true (lrg_heating_load (b, text));
	for (i = 0; i < 200; i++)
	{
		lrg_heating_advance (a, 0.7);
		lrg_heating_advance (b, 0.7);
	}
	text_a = lrg_heating_save (a);
	text_b = lrg_heating_save (b);
	g_assert_cmpstr (text_a, ==, text_b);
	for (i = 0; i < 1500; i++)
	{
		g_autofree gchar *bad = g_strdup (text);
		const gsize       n = strlen (bad);
		guint             j;

		for (j = 0; j < 1 + i % 3; j++)
			bad[g_rand_int_range (rand, 0, (gint32) n)] = (gchar) g_rand_int_range (rand, 32, 127);
		if (lrg_heating_load (b, bad))
		{
			lrg_heating_advance (b, 0.5);
			g_assert_true (isfinite (lrg_heating_get_face_temperature (b, 0)));
		}
	}
	g_assert_false (lrg_heating_load (b, NULL));
	g_assert_false (lrg_heating_load (b, "('heating-2', 0.02, 1, 1, [1.0], [2.0])"));
	g_rand_free (rand);
}

/* What was heated when it had rusted thin: a new one of the old thickness, which has other
 * layers, takes what was saved and goes on as the first.  Layers with next to nothing in
 * them, of which nobody can say how hot they are, are refused. */
static void
test_saving_thinner (void)
{
	g_autoptr(LrgHeating) a = thing (numbers_oak, LRG_HEAT_PLATE, 0.011, 0.1, 293.15, 0);
	g_autoptr(LrgHeating) b = thing (numbers_oak, LRG_HEAT_PLATE, 0.04, 0.1, 293.15, 0);
	g_autoptr(GVariant)   saved = NULL;
	g_autofree gchar     *text = NULL;
	g_autofree gchar     *text_a = NULL;
	g_autofree gchar     *text_b = NULL;
	LrgHeatFace           f;
	guint                 i;

	lrg_heat_face_init (&f, 1200.0, 25.0);
	f.flame = TRUE;
	both_faces (a, &f);
	both_faces (b, &f);
	lrg_heating_advance (a, 100.0);
	text = lrg_heating_save (a);
	g_assert_true (lrg_heating_load (b, text));
	g_assert_cmpfloat (lrg_heating_get_thickness (b), ==, lrg_heating_get_thickness (a));
	for (i = 0; i < 400; i++)
	{
		lrg_heating_advance (a, 0.7);
		lrg_heating_advance (b, 0.7);
	}
	text_a = lrg_heating_save (a);
	text_b = lrg_heating_save (b);
	g_assert_cmpstr (text_a, ==, text_b);

	saved = g_variant_ref_sink (g_variant_parse (G_VARIANT_TYPE ("(sduuadad)"), text, NULL, NULL, NULL));
	for (i = 0; i < 2; i++)
	{
		const gchar         *kind;
		gdouble              thickness;
		guint                begun, flags;
		g_autoptr(GVariant)  values = NULL;
		g_autoptr(GVariant)  cells = NULL;
		g_autoptr(GVariant)  other = NULL;
		g_autofree gdouble  *copy = NULL;
		g_autofree gchar    *changed = NULL;
		gsize                n;

		g_variant_get (saved, "(&sduu@ad@ad)", &kind, &thickness, &begun, &flags, &values, &cells);
		copy = g_memdup2 (g_variant_get_fixed_array (cells, &n, sizeof (gdouble)), g_variant_n_children (cells) * sizeof (gdouble));
		/* of each layer: heat, dry, coal, ash, water, temperature; this is the second one */
		if (i == 1)
			copy[7] = copy[8] = copy[9] = copy[10] = 1e-200;
		other = g_variant_ref_sink (g_variant_new ("(sduu@ad@ad)", kind, thickness, begun, flags, values, g_variant_new_fixed_array (G_VARIANT_TYPE_DOUBLE, copy, n, sizeof (gdouble))));
		changed = g_variant_print (other, FALSE);
		g_assert_cmpint (lrg_heating_load (b, changed), ==, i == 0);
	}
}

static gdouble
mad_ask (gpointer     rand,
         const gchar *property,
         gdouble      temperature,
         gdouble      wetness,
         gdouble      rate)
{
	static const gdouble odd[] = { NAN, INFINITY, -INFINITY, 0.0, -1.0, 1e300, 1e-300, 1.0, 400.0, 1e9, 1e6, 0.2 };

	return odd[g_rand_int_range (rand, 0, G_N_ELEMENTS (odd))];
}

static void
test_extreme (void)
{
	static const gchar * const asked[] = { "thickness", "temperature", "red", "yield-strength", "stiffness", "density" };
	static const gdouble       steps[] = { NAN, -1.0, 0.0, 1e-6, 0.001, 0.5, 10.0, 600.0, INFINITY };
	GRand                     *rand = g_rand_new_with_seed (5);
	guint                      round;

	for (round = 0; round < 70; round++)
	{
		/* a mad material, or an honest one in mad places */
		const gboolean        mad = round % 2 == 0;
		g_autoptr(LrgHeating) a = lrg_heating_new (mad ? mad_ask : substance_numbers_ask, mad ? (gpointer) rand : (gpointer) (round % 4 == 1 ? numbers_oak : numbers_polypropylene),
		                                           NULL, round % 3, mad_ask (rand, NULL, 0, 0, 0), mad_ask (rand, NULL, 0, 0, 0), mad_ask (rand, NULL, 0, 0, 0), round % 20);
		guint                 i;

		for (i = 0; i < 12; i++)
		{
			LrgHeatFace f;

			f.temperature = mad_ask (rand, NULL, 0, 0, 0);
			f.transfer = mad_ask (rand, NULL, 0, 0, 0);
			f.radiant = mad_ask (rand, NULL, 0, 0, 0);
			f.flux = mad_ask (rand, NULL, 0, 0, 0);
			f.touching = mad_ask (rand, NULL, 0, 0, 0);
			f.touch = mad_ask (rand, NULL, 0, 0, 0);
			f.oxygen = mad_ask (rand, NULL, 0, 0, 0);
			f.fall = mad_ask (rand, NULL, 0, 0, 0);
			f.flame = i % 2;
			lrg_heating_set_face (a, i % 3, &f);
			lrg_heating_give_heat (a, i % 2, i % 5 == 0 ? mad_ask (rand, NULL, 0, 0, 0) : 0.0);
			if (i == 7)
				lrg_heating_wet (a, mad_ask (rand, NULL, 0, 0, 0));
			lrg_heating_advance (a, steps[g_rand_int_range (rand, 0, G_N_ELEMENTS (steps))]);
			g_assert_true (isfinite (lrg_heating_get_face_temperature (a, 0)));
			g_assert_true (isfinite (lrg_heating_get_thickness (a)));
			g_assert_cmpfloat (lrg_heating_get_thickness (a), >=, 0.0);
			g_assert_true (isfinite (lrg_heating_get_temperature (a, NAN)));
			g_assert_true (!isnan (lrg_heating_get_bow (a, 10.0)));
			lrg_heating_ask (a, asked[i % 6], 0, 0, 0);
		}
	}
	g_rand_free (rand);
}

static void
test_cost (void)
{
	g_autoptr(LrgHeating) steel = thing (numbers_steel, LRG_HEAT_PLATE, 0.01, 0, 293.15, 0);
	g_autoptr(LrgHeating) oak = thing (numbers_oak, LRG_HEAT_PLATE, 0.05, 0.12, 293.15, 0);
	g_autoptr(LrgHeating) idle = thing (numbers_oak, LRG_HEAT_PLATE, 0.05, 0.12, 293.15, 0);
	LrgHeatFace           f;
	gint64                begin;
	guint                 i;

	lrg_heat_face_init (&f, 1200.0, 25.0);
	f.flame = TRUE;
	both_faces (steel, &f);
	both_faces (oak, &f);
	begin = g_get_monotonic_time ();
	for (i = 0; i < 1200; i++)
		lrg_heating_advance (steel, 1.0 / 60.0);
	g_test_message ("a frame of steel in a fire: %.1f us", (g_get_monotonic_time () - begin) / 1200.0);
	begin = g_get_monotonic_time ();
	for (i = 0; i < 1200; i++)
		lrg_heating_advance (oak, 1.0 / 60.0);
	g_test_message ("a frame of burning oak: %.1f us", (g_get_monotonic_time () - begin) / 1200.0);
	begin = g_get_monotonic_time ();
	for (i = 0; i < 12000; i++)
		lrg_heating_advance (idle, 1.0 / 60.0);
	g_test_message ("a frame of oak at rest: %.3f us", (g_get_monotonic_time () - begin) / 12000.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* everything is off until somebody wants it (test-ageing-settings.c) */
	(void) lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "decay, heat", NULL);
	g_test_add_func ("/heating/cooling", test_cooling);
	g_test_add_func ("/heating/exact", test_exact);
	g_test_add_func ("/heating/glass", test_glass);
	g_test_add_func ("/heating/steel", test_steel);
	g_test_add_func ("/heating/tint", test_tint);
	g_test_add_func ("/heating/charring", test_charring);
	g_test_add_func ("/heating/burning", test_burning);
	g_test_add_func ("/heating/kinds", test_kinds);
	g_test_add_func ("/heating/melting", test_melting);
	g_test_add_func ("/heating/steps", test_steps);
	g_test_add_func ("/heating/saving", test_saving);
	g_test_add_func ("/heating/saving-thinner", test_saving_thinner);
	g_test_add_func ("/heating/extreme", test_extreme);
	g_test_add_func ("/heating/cost", test_cost);
	return g_test_run ();
}
