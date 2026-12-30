/* test-liquid-laws.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What liquids are, against the tables their numbers come from: viscosity,
 * density and tension by temperature, blends, tension between liquids, what
 * settles in them.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

/* Viscosity by temperature, as published. */
static void
test_viscosity (void)
{
	static const struct
	{
		const gchar *liquid;
		const gchar *source;
		gdouble      celsius;
		gdouble      viscosity;
		gdouble      allowed;      /* a part of it */
	} rows[] = {
		{ "honey", "Munro 1943, FAO bulletin 124", 13.7, 60.0, 0.05 },
		{ "honey", "Munro 1943, FAO bulletin 124", 20.6, 18.96, 0.05 },
		{ "honey", "Munro 1943, FAO bulletin 124", 29.0, 6.84, 0.05 },
		{ "honey", "Munro 1943, FAO bulletin 124", 39.4, 2.14, 0.05 },
		{ "honey", "Munro 1943, FAO bulletin 124", 48.1, 1.07, 0.05 },
		{ "honey", "Munro 1943, FAO bulletin 124", 71.1, 0.26, 0.05 },
		{ "water", "Cheng 2008", 5.0, 1.518e-3, 0.02 },
		{ "water", "Cheng 2008", 50.0, 0.5475e-3, 0.02 },
		{ "water", "Cheng 2008", 95.0, 0.2972e-3, 0.02 },
		{ "glycerol", "Cheng 2008", 0.0, 12.1, 0.04 },
		{ "glycerol", "Cheng 2008", 40.0, 0.2827, 0.04 },
		{ "glycerol", "Cheng 2008", 100.0, 0.01462, 0.04 },
		{ "ethanol", "CRC handbook", 0.0, 1.786e-3, 0.02 },
		{ "ethanol", "CRC handbook", 75.0, 0.476e-3, 0.02 },
		{ "mercury", "CRC handbook", 25.0, 1.526e-3, 0.02 },
		{ "mercury", "CRC handbook", 100.0, 1.245e-3, 0.02 },
		{ "oil", "olive oil, 25 to 55 degrees", 25.0, 63.28e-3, 0.02 },
		{ "oil", "olive oil, 25 to 55 degrees", 55.0, 21.03e-3, 0.02 },
		{ "tar", "bitumen 70/100, EN 12596", 135.0, 0.33, 0.02 },
		{ "tar", "softening point, Heukelom", 47.0, 1300.0, 0.02 },
		{ "coolant", "ASHRAE, 50 % ethylene glycol", -20.0, 22.07e-3, 0.06 },
		{ "coolant", "ASHRAE, 50 % ethylene glycol", 40.0, 2.26e-3, 0.06 },
		{ "coolant", "ASHRAE, 50 % ethylene glycol", 90.0, 0.83e-3, 0.06 },
		{ "engine-oil", "SAE 5W-30, 11 mm2/s", 100.0, 8.8e-3, 0.03 },
		{ "engine-oil", "SAE 5W-30, 61.7 mm2/s", 40.0, 51.7e-3, 0.03 },
		{ "diesel", "EN 590, 2.7 mm2/s", 40.0, 2.21e-3, 0.03 },
		{ "brake-fluid", "FMVSS 116, 2.2 mm2/s", 100.0, 2.17e-3, 0.03 },
		{ "lava", "Giordano, Russell and Dingwell 2008", 1176.85, 147.0, 0.02 },
		{ "lava", "Giordano, Russell and Dingwell 2008", 1126.85, 395.6, 0.02 },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgLiquid) what = lrg_liquid_new_preset (rows[i].liquid);
		g_autoptr(LrgLiquid) warm = lrg_liquid_at_temperature (what, (gfloat) (rows[i].celsius + 273.15));

		physics_check ("liquids", physics_words ("Viscosity of %s at %.1f °C", rows[i].liquid, rows[i].celsius), rows[i].source, "mPa s",
		               rows[i].viscosity * 1e3, warm->viscosity * 1e3, rows[i].allowed * rows[i].viscosity * 1e3);
	}
}

/* Density and tension by temperature. */
static void
test_heat (void)
{
	g_autoptr(LrgLiquid) water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquid) hot = lrg_liquid_at_temperature (water, 363.15f);
	g_autoptr(LrgLiquid) cold = lrg_liquid_at_temperature (water, 277.15f);
	g_autoptr(LrgLiquid) ice = lrg_liquid_at_temperature (water, 260.0f);
	g_autoptr(LrgLiquid) lava = lrg_liquid_new_preset ("lava");
	g_autoptr(LrgLiquid) crust = lrg_liquid_at_temperature (lava, 1200.0f);
	g_autoptr(LrgLiquid) same = lrg_liquid_at_temperature (water, NAN);

	physics_check ("liquids", "Density of water at 90 °C", "Cheng 2008", "kg/m³", 965.3, hot->density, 1.0);
	physics_check ("liquids", "Density of water at 4 °C", "Cheng 2008", "kg/m³", 1000.0, cold->density, 0.5);
	physics_check ("liquids", "Tension of water at 90 °C", "IAPWS", "mN/m", 60.8, hot->surface_tension * 1e3, 0.6);
	g_assert_cmpfloat (ice->viscosity, >, 9e5f);
	g_assert_cmpfloat (crust->viscosity, >, 9e5f);
	g_assert_cmpfloat (lrg_liquid_get_solid_share (water, 280.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_liquid_get_solid_share (water, 260.0f), ==, 1.0f);
	g_assert_cmpfloat (same->viscosity, ==, water->viscosity);
}

static void
test_between (void)
{
	static const struct { const gchar *a; const gchar *b; const gchar *source; gdouble want; gdouble allowed; } rows[] = {
		{ "water", "petrol", "alkanes, 50 to 53", 51.0, 2.0 },
		{ "water", "oil", "vegetable oil, 25.4 ± 0.2", 25.4, 1.5 },
		{ "water", "mercury", "Fowkes 1964", 426.0, 8.0 },
		{ "petrol", "mercury", "Fowkes 1964, octane", 375.0, 8.0 },
	};
	const gchar * const *names;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgLiquid) a = lrg_liquid_new_preset (rows[i].a);
		g_autoptr(LrgLiquid) b = lrg_liquid_new_preset (rows[i].b);

		g_assert_false (lrg_liquid_mixes_with (a, b));
		physics_check ("liquids", physics_words ("Tension between %s and %s", rows[i].a, rows[i].b), rows[i].source, "mN/m", rows[i].want,
		               lrg_liquid_get_interfacial_tension (a, b) * 1e3, rows[i].allowed);
		g_assert_cmpfloat (lrg_liquid_get_interfacial_tension (a, b), ==, lrg_liquid_get_interfacial_tension (b, a));
	}
	/* any two give a number that can be worked with */
	for (names = lrg_liquid_list_presets (); *names != NULL; names++)
	{
		const gchar * const *others;
		g_autoptr(LrgLiquid) a = lrg_liquid_new_preset (*names);

		for (others = lrg_liquid_list_presets (); *others != NULL; others++)
		{
			g_autoptr(LrgLiquid) b = lrg_liquid_new_preset (*others);
			const gfloat         s = lrg_liquid_get_interfacial_tension (a, b);

			g_assert_true (s >= 0.0f && s < 1.0f);
			g_assert_true (lrg_liquid_mixes_with (a, b) == (s == 0.0f && lrg_liquid_mixes_with (b, a)));
		}
	}
}

static void
test_blend (void)
{
	static const struct { const gchar *a; const gchar *b; const gchar *source; gdouble mass; gdouble want; gdouble allowed; } rows[] = {
		{ "water", "ethanol", "published table, 45 %", 0.45, 2.89, 0.15 },
		{ "water", "ethanol", "published table, 25 %", 0.25, 2.44, 0.30 },
		{ "water", "glycerol", "Segur and Oberstar 1951, 50 %", 0.50, 6.0, 0.5 },
		{ "water", "glycerol", "Segur and Oberstar 1951, 80 %", 0.80, 60.1, 4.0 },
	};
	g_autoptr(LrgLiquid) honey = lrg_liquid_new_preset ("honey");
	g_autoptr(LrgLiquid) water = lrg_liquid_new_preset (NULL);
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgLiquid) a = lrg_liquid_new_preset (rows[i].a);
		g_autoptr(LrgLiquid) b = lrg_liquid_new_preset (rows[i].b);
		const gdouble        s = rows[i].mass / b->density / (rows[i].mass / b->density + (1.0 - rows[i].mass) / a->density);
		g_autoptr(LrgLiquid) both = lrg_liquid_blend (a, b, (gfloat) s);
		g_autoptr(LrgLiquid) turned = lrg_liquid_blend (b, a, (gfloat) (1.0 - s));

		physics_check ("liquids", physics_words ("%s in %s, %.0f %% by mass", rows[i].b, rows[i].a, rows[i].mass * 100.0), rows[i].source,
		               "mPa s", rows[i].want, both->viscosity * 1e3, rows[i].allowed);
		g_assert_cmpfloat_with_epsilon (turned->viscosity / both->viscosity, 1.0f, 1e-3f);
	}
	{
		/* Munro's honey at 25 degrees: 9.4 Pa s with 16.5 % of water, 2.0
		 * with 20.2: ours has 16.1 */
		g_autoptr(LrgLiquid) warm = lrg_liquid_at_temperature (honey, 298.15f);
		const gdouble        added = (0.202 - 0.161) / (1.0 - 0.161);
		const gdouble        s = added / 998.0 / (added / 998.0 + (1.0 - added) / 1427.0);
		g_autoptr(LrgLiquid) thin = lrg_liquid_blend (warm, water, (gfloat) s);

		physics_check ("liquids", "Honey thinned to 20.2 % of water, 25 °C", "Munro 1943, FAO bulletin 124", "Pa s", 2.0, thin->viscosity, 0.5);
		physics_check ("liquids", "Density of it", "White 1975, 1.4012", "kg/m³", 1398.7, thin->density, 6.0);
	}
}

static void
test_matter (void)
{
	g_autoptr(LrgLiquid)       water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquidMatter) salt = lrg_liquid_matter_new_preset ("salt");
	g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("mud");
	g_autoptr(LrgLiquidMatter) sand = lrg_liquid_matter_new_preset ("sand");
	const gchar * const       *names;

	physics_check ("liquids", "35.9 kg/m³ of salt make water heavier by", "UNESCO 1981", "kg/m³", 26.6,
	               35.9 * lrg_liquid_matter_get_excess (salt, water), 0.8);
	physics_check ("liquids", "Silt of 20 µm sinks", "Stokes 1851", "mm/s", (2650.0 - 998.2) * 9.81 * 4e-10 / (18.0 * 1.002e-3) * 1e3,
	               lrg_liquid_matter_get_settling_speed (mud, water, 0.0f, 9.81f) * 1e3, 0.01);
	{
		/* smooth balls: 18 and 0.4 in their formula; it was fitted to measured
		 * speeds, and knows nothing of the engine's drag curve */
		const gdouble pull = (2650.0 - 998.2) / 998.2 * 9.81;
		const gdouble d = 2e-4;

		physics_check ("liquids", "Sand of 0.2 mm sinks", "Ferguson and Church 2004, smooth balls", "mm/s",
		               1e3 * pull * d * d / (18.0 * 1.002e-3 / 998.2 + sqrt (0.75 * 0.4 * pull * d * d * d)),
		               lrg_liquid_matter_get_settling_speed (sand, water, 0.0f, 9.81f) * 1e3, 1.5);
	}
	physics_check ("liquids", "Silt, a tenth of the volume, sinks slower by", "Richardson and Zaki 1954", "", pow (0.9, 4.65),
	               lrg_liquid_matter_get_settling_speed (mud, water, 265.0f, 9.81f) / lrg_liquid_matter_get_settling_speed (mud, water, 0.0f, 9.81f), 0.01);
	g_assert_cmpfloat (lrg_liquid_matter_get_settling_speed (salt, water, 10.0f, 9.81f), ==, 0.0f);
	g_assert_cmpfloat (lrg_liquid_matter_get_settling_speed (sand, water, 2000.0f, 9.81f), ==, 0.0f);
	g_assert_cmpfloat (lrg_liquid_matter_get_settling_speed (sand, water, NAN, 9.81f), ==, 0.0f);
	g_assert_null (lrg_liquid_matter_new_preset ("custard"));
	for (names = lrg_liquid_matter_list_presets (); *names != NULL; names++)
	{
		g_autoptr(LrgLiquidMatter) one = lrg_liquid_matter_new_preset (*names);

		g_assert_nonnull (one);
		g_assert_cmpfloat (one->density, >, 0.0f);
	}
}

/* Hot things shine: a coal at 1000 K dark red, at 1500 K orange. */
static void
test_glow (void)
{
	gfloat cold[3];
	gfloat red[3];
	gfloat orange[3];

	lrg_liquid_get_glow (293.15f, cold);
	lrg_liquid_get_glow (1000.0f, red);
	lrg_liquid_get_glow (1500.0f, orange);
	g_assert_cmpfloat (cold[0], ==, 0.0f);
	g_assert_cmpfloat_with_epsilon (orange[0], 1.0f, 0.01f);
	g_assert_cmpfloat (red[0], >, 0.0f);
	g_assert_cmpfloat (red[0], <, 0.01f);
	g_assert_cmpfloat (red[1] / red[0], <, orange[1] / orange[0]);
	lrg_liquid_get_glow (NAN, cold);
	g_assert_cmpfloat (cold[0], ==, 0.0f);
	lrg_liquid_get_glow (INFINITY, cold);
	g_assert_true (isfinite (cold[2]));
}

/* Numbers that no liquid has. */
static void
test_nonsense (void)
{
	const gfloat bad[] = { 0.0f, -1.0f, 1e30f, NAN, INFINITY, -INFINITY };
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 0.04f, 0.04f, 0.04f };
	guint        field;
	guint        i;

	for (field = 0; field < 13; field++)
		for (i = 0; i < G_N_ELEMENTS (bad); i++)
		{
			g_autoptr(LrgLiquid)          odd = lrg_liquid_new_preset ("chocolate");
			g_autoptr(LrgLiquid)          warm = NULL;
			g_autoptr(LrgLiquid)          both = NULL;
			g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset (NULL);
			g_autoptr(LrgLiquidParticles) p = NULL;
			gfloat                       *values[] = { &odd->viscosity_b, &odd->viscosity_c, &odd->expansion[0], &odd->expansion[2], &odd->mixing[0],
				                                       &odd->mixing[2], &odd->tension_slope, &odd->dispersion_tension, &odd->yield_stress,
				                                       &odd->freezing_point, &odd->freezing_range, &odd->fusion_heat, &odd->emissivity };
			const gfloat                 *q;
			guint                         n;
			guint                         k;

			*values[field] = bad[i];
			warm = lrg_liquid_at_temperature (odd, 320.0f);
			both = lrg_liquid_blend (water, odd, bad[i]);
			(void) lrg_liquid_get_interfacial_tension (water, odd);
			p = lrg_liquid_particles_new (odd, min, size, 0.01f, 1000, LRG_AIR_BACKEND_CPU, NULL, NULL);
			g_assert_nonnull (p);
			lrg_liquid_particles_set_added (p, bad[i], NULL);
			lrg_liquid_particles_add_box (p, 0, min, (const gfloat[3]) { 0.04f, 0.02f, 0.04f }, NULL);
			lrg_liquid_particles_set_surroundings (p, bad[i], bad[i], 300.0f, 100.0f);
			lrg_liquid_particles_give_heat (p, size, bad[i], 10.0);
			lrg_liquid_particles_give_heat (p, min, 0.02f, bad[i]);
			for (k = 0; k < 5; k++)
				lrg_liquid_particles_advance (p, 1.0f / 60.0f);
			q = lrg_liquid_particles_read (p, &n);
			for (k = 0; k < n; k++)
				g_assert_true (isfinite (q[k]));
			q = lrg_liquid_particles_read_loads (p, &n);
			for (k = 0; k < n; k++)
				g_assert_true (isfinite (q[k]));
		}
}

/* Honey is graded by what light of 560 nm loses on 3.15 cm of it: light amber
 * from 0.595 to 1.389 in tens, amber to 3.008 (USDA 1985, table I). */
static void
test_amber (void)
{
	g_autoptr(LrgLiquid) honey = lrg_liquid_new_preset ("honey");
	const gdouble        at_560 = honey->absorption[1] * pow (honey->absorption[0] / honey->absorption[1], 0.1);
	const gdouble        thread[3] = { exp (-0.005 * honey->absorption[0]), exp (-0.005 * honey->absorption[1]), exp (-0.005 * honey->absorption[2]) };

	physics_check ("laws", "Light of 560 nm through 3.15 cm of honey", "USDA 1985, light amber to amber", "", 1.389, at_560 * 0.0315 / G_LN10, 0.1);
	/* a thread of 5 mm before a white wall is golden, not lemon */
	g_assert_cmpfloat (thread[0], >, 0.9);
	g_assert_cmpfloat (thread[1], <, 0.65);
	g_assert_cmpfloat (thread[2], <, 0.05);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/liquid/laws/viscosity", test_viscosity);
	g_test_add_func ("/liquid/laws/heat", test_heat);
	g_test_add_func ("/liquid/laws/between", test_between);
	g_test_add_func ("/liquid/laws/blend", test_blend);
	g_test_add_func ("/liquid/laws/matter", test_matter);
	g_test_add_func ("/liquid/laws/glow", test_glow);
	g_test_add_func ("/liquid/laws/amber", test_amber);
	g_test_add_func ("/liquid/laws/nonsense", test_nonsense);
	return g_test_run ();
}
