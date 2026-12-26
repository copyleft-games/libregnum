/* test-ageing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What years make of things, against standards and measurements; that one look after
 * ten years is ten years of looks; and that nothing breaks it.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"
#include "lrg-substance-numbers.h"

#define UM 1e6
#define DAY 86400.0

static LrgAgeing *
thing (const SubstanceNumber *numbers,
       gdouble                thickness,
       guint                  faces)
{
	return lrg_ageing_new (substance_numbers_ask, (gpointer) numbers, NULL, thickness, faces);
}

/* a place where it is always the same */
static LrgClimate *
steady (const LrgSurroundings *s)
{
	LrgClimate *climate = lrg_climate_new (NULL);

	lrg_climate_set_mean (climate, s, 0.0);
	lrg_climate_set_temperature (climate, s->temperature, 0.0, 0.0);
	return climate;
}

/* ==========================================================================
 * Metals
 * ========================================================================== */

/* The equations of the standard once more, as it prints them. */
static gdouble
iso_9223 (const gdouble *k,
          gdouble        t,
          gdouble        rh,
          gdouble        p,
          gdouble        s)
{
	const gdouble f = t <= 10.0 ? k[6] * (t - 10.0) : -k[7] * (t - 10.0);

	return k[0] * pow (p, k[1]) * exp (k[2] * rh + f) + k[3] * pow (s, k[4]) * exp (k[5] * rh + k[8] * t);
}

static void
test_air (void)
{
	static const struct
	{
		const gchar           *name;
		const SubstanceNumber *numbers;
		gdouble                b;
		gdouble                k[9];
	} metals[] = {
		{ "steel", numbers_steel, 0.523, { 1.77, 0.52, 0.020, 0.102, 0.62, 0.033, 0.150, 0.054, 0.040 } },
		{ "zinc", numbers_zinc, 0.813, { 0.0129, 0.44, 0.046, 0.0175, 0.57, 0.008, 0.038, 0.071, 0.085 } },
		{ "copper", numbers_copper, 0.667, { 0.0053, 0.26, 0.059, 0.01025, 0.27, 0.036, 0.126, 0.080, 0.049 } },
		{ "aluminium", numbers_aluminium, 0.728, { 0.0042, 0.73, 0.025, 0.0018, 0.60, 0.020, 0.009, 0.043, 0.094 } }
	};
	static const gdouble places[][4] = { { 10, 75, 5, 3 }, { 4, 82, 40, 5 }, { 18, 78, 8, 300 } };
	guint                m;
	guint                i;

	for (m = 0; m < G_N_ELEMENTS (metals); m++)
		for (i = 0; i < G_N_ELEMENTS (places); i++)
		{
			const gdouble          *p = places[i];
			const gdouble           r = iso_9223 (metals[m].k, p[0], p[1], p[2], p[3]);
			const gdouble           b = metals[m].b;
			g_autoptr(LrgAgeing)    plate = thing (metals[m].numbers, 0.01, 1);
			g_autoptr(LrgClimate)   climate = NULL;
			LrgSurroundings         s;

			lrg_surroundings_init (&s);
			s.temperature = 273.15 + p[0];
			s.humidity = p[1] / 100.0;
			s.sulphur = p[2];
			s.salt = p[3];
			climate = steady (&s);
			lrg_ageing_set_climate (plate, climate);
			lrg_ageing_look (plate, LRG_YEAR);
			physics_check ("ageing", physics_words ("%s, first year at %g °C, %g %%, SO₂ %g, Cl %g", metals[m].name, p[0], p[1], p[2], p[3]),
			               "ISO 9223:2012", "µm", r, UM * lrg_ageing_get_amount (plate, "corrosion", NULL), 0.003 * r);
			if (i != 2)
				continue;
			lrg_ageing_look (plate, 10.0 * LRG_YEAR);
			physics_check ("ageing", physics_words ("%s, there for 10 years", metals[m].name), "ISO 9224:2012, eq. 1", "µm", r * pow (10.0, b),
			               UM * lrg_ageing_get_amount (plate, "corrosion", NULL), 0.004 * r * pow (10.0, b));
			lrg_ageing_look (plate, 50.0 * LRG_YEAR);
			physics_check ("ageing", physics_words ("%s, there for 50 years", metals[m].name), "ISO 9224:2012, eq. 3", "µm",
			               r * (pow (20.0, b) + b * pow (20.0, b - 1.0) * 30.0), UM * lrg_ageing_get_amount (plate, "corrosion", NULL),
			               0.005 * r * pow (50.0, b));
		}
}

/* EN 1993-5:2007, table 4-2: steel piles, one face, temperate climates.  The formula
 * is a fit to it: within a fifth, as the table rounds what scatters far more. */
static void
test_water (void)
{
	static const struct
	{
		const gchar *climate;
		const gchar *what;
		gdouble      loss[5];
	} rows[] = {
		{ "under-sea", "under the sea", { 0.25, 0.90, 1.75, 2.60, 3.50 } },
		{ "splash", "in the splash", { 0.55, 1.90, 3.75, 5.60, 7.50 } },
		{ "under-water", "in fresh water", { 0.15, 0.55, 0.90, 1.15, 1.40 } }
	};
	static const gdouble years[] = { 5, 25, 50, 75, 100 };
	guint                r;
	guint                i;

	for (r = 0; r < G_N_ELEMENTS (rows); r++)
	{
		g_autoptr(LrgAgeing)  pile = thing (numbers_steel, 0.02, 1);
		g_autoptr(LrgClimate) climate = lrg_climate_new (rows[r].climate);

		if (r == 0)
		{
			LrgSurroundings s;

			lrg_climate_get_mean (climate, &s);
			s.flow = 0.0;
			lrg_climate_set_mean (climate, &s, 0.0);
		}
		lrg_ageing_set_climate (pile, climate);
		for (i = 0; i < 5; i++)
		{
			lrg_ageing_look (pile, years[i] * LRG_YEAR);
			physics_check ("ageing", physics_words ("Steel pile %s, %g years", rows[r].what, years[i]), "EN 1993-5, table 4-2", "mm",
			               rows[r].loss[i], 1e3 * lrg_ageing_get_amount (pile, "corrosion", NULL), 0.20 * rows[r].loss[i]);
		}
	}
}

/* Rooms, wrecks without oxygen, and gold: what does not rust. */
static void
test_spared (void)
{
	static const SubstanceNumber gold[] = { { "density", 19300.0, { { 0 } } }, { "corrosion-rate", 0.0, { { 0 } } }, { NULL, 0.0, { { 0 } } } };
	static const gchar * const   places[] = { "indoors", "desert", "country", "sea" };
	gdouble                      loss[4];
	g_autoptr(LrgAgeing)         ring = thing (gold, 1e-3, 1);
	g_autoptr(LrgClimate)        sea = lrg_climate_new ("sea");
	g_autoptr(LrgClimate)        floor = lrg_climate_new ("sea-floor");
	g_autoptr(LrgAgeing)         wreck = thing (numbers_steel, 0.02, 1);
	guint                        i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgAgeing)  plate = thing (numbers_steel, 0.01, 1);
		g_autoptr(LrgClimate) climate = lrg_climate_new (places[i]);

		lrg_ageing_set_climate (plate, climate);
		lrg_ageing_look (plate, 10.0 * LRG_YEAR);
		loss[i] = UM * lrg_ageing_get_amount (plate, "corrosion", NULL);
		g_test_message ("steel, ten years, %s: %.3g um", places[i], loss[i]);
	}
	/* ISO 11844-1: less than 0.1 um a year in a heated room; ISO 9223: C2 to C3 inland, C4 to C5 at the shore */
	g_assert_cmpfloat (loss[0], <, 1.0);
	g_assert_cmpfloat (loss[1], <, 0.4 * loss[2]);
	g_assert_cmpfloat (loss[2], >, 15.0 * pow (10.0, 0.523) * 0.6);
	g_assert_cmpfloat (loss[2], <, 50.0 * pow (10.0, 0.523));
	g_assert_cmpfloat (loss[3], >, 50.0 * pow (10.0, 0.523));
	g_assert_cmpfloat (loss[3], <, 200.0 * pow (10.0, 0.523));
	lrg_ageing_set_climate (ring, sea);
	lrg_ageing_look (ring, 1000.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_get_thickness (ring), ==, 1e-3);
	/* a wreck in the deep without oxygen is there for long */
	lrg_ageing_set_climate (wreck, floor);
	lrg_ageing_look (wreck, 50.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_get_amount (wreck, "corrosion", NULL), <, 0.1e-3);
}

/* A copper roof is green after some 5 years at the sea, 10 in industry and 18
 * elsewhere (Copper in Architecture, by way of metalroofing.org.nz). */
static void
test_patina (void)
{
	static const struct
	{
		const gchar *place;
		gdouble      years;
	} rows[] = { { "sea", 5 }, { "industry", 10 }, { "country", 18 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgAgeing)  roof = thing (numbers_copper, 0.6e-3, 1);
		g_autoptr(LrgClimate) climate = lrg_climate_new (rows[i].place);
		guint                 month;

		lrg_ageing_set_climate (roof, climate);
		for (month = 1; month < 1200; month++)
		{
			lrg_ageing_look (roof, month * LRG_YEAR / 12.0);
			if (lrg_ageing_ask (roof, "green", 293.15, 0, 0) > lrg_ageing_ask (roof, "red", 293.15, 0, 0) + 0.02)
				break;
		}
		physics_check ("ageing", physics_words ("Copper roof turns green, %s", rows[i].place), "metalroofing.org.nz", "years", rows[i].years,
		               month / 12.0, 0.4 * rows[i].years);
	}
}

/* Two metals in one water: the smaller the baser one, the faster it goes. */
static void
test_pairs (void)
{
	g_autoptr(LrgClimate) sea = lrg_climate_new ("under-sea");
	g_autoptr(LrgAgeing)  alone = thing (numbers_steel, 0.05, 1);
	g_autoptr(LrgAgeing)  screw = thing (numbers_steel, 0.05, 1);
	g_autoptr(LrgAgeing)  copper = thing (numbers_copper, 0.05, 1);
	g_autoptr(LrgAgeing)  spared = thing (numbers_copper, 0.05, 1);
	g_autoptr(LrgAgeing)  hull = thing (numbers_steel, 0.05, 1);
	g_autoptr(LrgAgeing)  anode = thing (numbers_zinc, 0.05, 1);
	LrgSurroundings       s;

	lrg_climate_get_mean (sea, &s);
	lrg_ageing_set_climate (alone, sea);
	lrg_ageing_set_climate (screw, sea);
	lrg_ageing_set_climate (copper, sea);
	lrg_ageing_set_climate (spared, sea);
	lrg_ageing_set_climate (hull, sea);
	lrg_ageing_set_climate (anode, sea);
	lrg_ageing_set_partner (screw, spared, 4.0);
	lrg_ageing_set_partner (spared, screw, 0.25);
	lrg_ageing_set_partner (hull, anode, 0.05);
	lrg_ageing_look (alone, LRG_YEAR);
	lrg_ageing_look (screw, LRG_YEAR);
	lrg_ageing_look (copper, LRG_YEAR);
	lrg_ageing_look (spared, LRG_YEAR);
	lrg_ageing_look (hull, LRG_YEAR);
	physics_check ("ageing", "Steel beside four times as much copper in the sea, by steel alone", "catchment principle, 1 + 4", "", 5.0,
	               lrg_ageing_get_amount (screw, "corrosion", NULL) / lrg_ageing_get_amount (alone, "corrosion", NULL), 0.01);
	g_assert_cmpfloat (lrg_ageing_get_amount (spared, "corrosion", NULL), <, 0.1 * lrg_ageing_get_amount (copper, "corrosion", NULL));
	g_assert_cmpfloat (lrg_ageing_get_amount (hull, "corrosion", NULL), <, 0.1 * lrg_ageing_get_amount (alone, "corrosion", NULL));
}

/* ==========================================================================
 * Wood, plastic, stone
 * ========================================================================== */

/* FPL Wood Handbook, table 4-2: moisture of wood in air. */
static void
test_wood_wetness (void)
{
	static const gdouble rows[][3] = { { 21.1, 30, 6.2 }, { 21.1, 50, 9.2 }, { 21.1, 80, 16.0 }, { 4.4, 65, 12.3 }, { 37.8, 90, 19.5 } };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		LrgSurroundings s;

		lrg_surroundings_init (&s);
		s.temperature = 273.15 + rows[i][0];
		s.humidity = rows[i][1] / 100.0;
		physics_check ("ageing", physics_words ("Water in wood at %g °C and %g %%", rows[i][0], rows[i][1]), "FPL Wood Handbook, table 4-2", "%",
		               rows[i][2], 100.0 * lrg_surroundings_get_wood_wetness (&s), 0.5);
	}
}

static const SubstanceNumber spruce[] = {
	/* Viitanen: 0.0068 % an hour; Isaksson and others: 325 days */
	{ "density", 420.0, { { 0 } } }, { "rot-rate", 1.9e-8 * 20.0 / 30.0, { { 0 } } }, { "rot-delay", 325.0 * DAY, { { 0 } } }, { "bending-strength", 70e6, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

static void
test_rot (void)
{
	g_autoptr(LrgAgeing)  wet = thing (spruce, 0.02, 2);
	g_autoptr(LrgAgeing)  roofed = thing (spruce, 0.02, 2);
	g_autoptr(LrgAgeing)  sunk = thing (spruce, 0.02, 2);
	g_autoptr(LrgAgeing)  frozen = thing (spruce, 0.02, 2);
	g_autoptr(LrgAgeing)  post = thing (spruce, 0.02, 2);
	g_autoptr(LrgClimate) best = NULL;
	g_autoptr(LrgClimate) indoors = lrg_climate_new ("indoors");
	g_autoptr(LrgClimate) deep = lrg_climate_new ("sea-floor");
	g_autoptr(LrgClimate) country = lrg_climate_new ("country");
	LrgSurroundings       s;
	gdouble               lost;
	const gdouble         was = 420.0;

	lrg_surroundings_init (&s);
	s.temperature = 273.15 + 30.0;
	s.wetness = 0.4;
	best = steady (&s);
	lrg_ageing_set_climate (wet, best);
	lrg_ageing_look (wet, 324.0 * DAY);
	g_assert_cmpfloat (lrg_ageing_ask (wet, "density", 293, 0, 0), ==, was);
	lrg_ageing_look (wet, (325.0 + 30.0) * DAY);
	lost = 1.0 - lrg_ageing_ask (wet, "density", 293, 0, 0) / was;
	physics_check ("ageing", "Wet warm spruce, a month after rot has set in, lost of its mass", "Viitanen 2010, 0.0068 %/h", "%",
	               100.0 * 0.0068e-2 * 24.0 * 30.0, 100.0 * lost, 0.15);
	/* ten parts of strength for two and a half of mass: 4 to 1 */
	physics_check ("ageing", "Bending strength lost for each part of mass", "Winandy and others 2000", "", 4.0,
	               (1.0 - lrg_ageing_ask (wet, "bending-strength", 293, 0, 0) / 70e6) / lost, 0.8);

	/* outdoors in the rain it shows after some years; under a roof, under the sea and in the cold never */
	lrg_ageing_set_climate (post, country);
	lrg_ageing_look (post, 2.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_ask (post, "density", 293, 0, 0), ==, was);
	lrg_ageing_look (post, 12.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_ask (post, "bending-strength", 293, 0, 0), <, 0.7 * 70e6);
	lrg_ageing_set_climate (roofed, indoors);
	lrg_ageing_look (roofed, 300.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_ask (roofed, "density", 293, 0, 0), ==, was);
	lrg_ageing_set_climate (sunk, deep);
	lrg_ageing_look (sunk, 300.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_ask (sunk, "density", 293, 0, 0), >, 0.95 * was);
	s.temperature = 268.0;
	{
		g_autoptr(LrgClimate) ice = steady (&s);

		lrg_ageing_set_climate (frozen, ice);
		lrg_ageing_look (frozen, 5000.0 * LRG_YEAR);
		g_assert_cmpfloat (lrg_ageing_ask (frozen, "density", 293, 0, 0), ==, was);
	}
}

static void
test_brittle (void)
{
	/* a rubber that lasts 5 years at 23 degrees; plain polypropylene that lasts a summer */
	static const SubstanceNumber rubber[] = {
		{ "strain-at-break", 4.0, { { 0 } } }, { "ageing-life", 5.0 * 31557600.0, { { 0 } } }, { "ageing-energy", 90e3, { { 0 } } }, { NULL, 0.0, { { 0 } } }
	};
	static const SubstanceNumber plastic[] = {
		{ "strain-at-break", 3.0, { { 0 } } }, { "toughness", 2e6, { { 0 } } }, { "sun-dose", 1.2e9, { { 0 } } }, { NULL, 0.0, { { 0 } } }
	};
	gdouble               years[2];
	guint                 i;
	g_autoptr(LrgAgeing)  chair = thing (plastic, 0.003, 2);
	g_autoptr(LrgAgeing)  inside = thing (plastic, 0.003, 2);
	g_autoptr(LrgClimate) indoors = lrg_climate_new ("indoors");

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgAgeing)  ring = thing (rubber, 0.003, 2);
		g_autoptr(LrgClimate) oven = NULL;
		LrgSurroundings       s;

		lrg_surroundings_init (&s);
		s.temperature = i == 0 ? 296.15 : 343.15;
		oven = steady (&s);
		lrg_ageing_set_climate (ring, oven);
		lrg_ageing_look (ring, 0.05 * LRG_YEAR);
		years[i] = 0.05 / lrg_ageing_get_amount (ring, "warmth", NULL);
	}
	physics_check ("ageing", "Rubber at 23 °C until it stretches half as far", "as its material says", "years", 5.0, years[0], 0.01);
	physics_check ("ageing", "It ages faster at 70 °C by", "Arrhenius, 90 kJ/mol", "times", exp (90e3 / 8.314462618 * (1.0 / 296.15 - 1.0 / 343.15)),
	               years[0] / years[1], 0.5);
	lrg_ageing_look (chair, 3.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_ask (chair, "strain-at-break", 293, 0, 0), <, 0.05);
	lrg_ageing_set_climate (inside, indoors);
	lrg_ageing_look (inside, 3.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_ask (inside, "strain-at-break", 293, 0, 0), >, 2.5);
}

/* Portland concrete: carbonation some 4 mm after a year; chloride 5e-13 m2/s, as is
 * found in old concrete at the sea (young one has ten times that); a weak one that
 * scales by frost. */
static const SubstanceNumber concrete[] = {
	{ "density", 2400.0, { { 0 } } }, { "carbonation-rate", 0.004, { { 0 } } }, { "chloride-diffusivity", 5e-13, { { 0 } } },
	{ "frost-loss", 2e-6, { { 0 } } }, { "water-capacity", 0.06, { { 0 } } },
	{ "red", 0.62, { { 0 } } }, { "green", 0.61, { { 0 } } }, { "blue", 0.58, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

static void
test_stone (void)
{
	static const SubstanceNumber marble[] = { { "density", 2700.0, { { 0 } } }, { "rain-loss", 18.8e-6, { { 0 } } }, { NULL, 0.0, { { 0 } } } };
	g_autoptr(LrgAgeing)         wall = thing (concrete, 0.2, 1);
	g_autoptr(LrgAgeing)         pier = thing (concrete, 0.2, 1);
	g_autoptr(LrgAgeing)         statue = thing (marble, 0.2, 1);
	g_autoptr(LrgClimate)        roofed = NULL;
	g_autoptr(LrgClimate)        spray = NULL;
	g_autoptr(LrgClimate)        rain = NULL;
	LrgSurroundings              s;
	gdouble                      depth, face;

	lrg_surroundings_init (&s);
	s.temperature = 293.15;
	s.humidity = 0.65;
	roofed = steady (&s);
	lrg_ageing_set_climate (wall, roofed);
	lrg_ageing_look (wall, 25.0 * LRG_YEAR);
	physics_check ("ageing", "Concrete under a roof, carbonated after 25 years", "square root of time", "mm", 4.0 * 5.0,
	               1e3 * lrg_ageing_get_amount (wall, "carbonation", NULL), 0.05);

	s.salt = 1500.0;
	spray = steady (&s);
	lrg_ageing_set_climate (pier, spray);
	lrg_ageing_look (pier, 30.0 * LRG_YEAR);
	depth = lrg_ageing_get_amount (pier, "salting", NULL);
	face = 0.8 * 1500.0 / 1700.0;
	physics_check ("ageing", "Chloride where the front is after 30 years in the spray", "Fick, C = Cₛ erfc (x / 2√(D t))", "%", 0.05,
	               face * erfc (depth / (2.0 * sqrt (5e-13 * 30.0 * LRG_YEAR))), 1e-4);
	g_test_message ("salt has come %.0f mm deep in 30 years", 1e3 * depth);

	/* clean rain, a metre a year */
	lrg_surroundings_init (&s);
	s.temperature = 288.15;
	s.rain = 1.0 / LRG_YEAR;
	s.sulphur = 0.0;
	rain = steady (&s);
	lrg_ageing_set_climate (statue, rain);
	lrg_ageing_look (statue, 100.0 * LRG_YEAR);
	physics_check ("ageing", "Marble in a metre of clean rain a year, a century", "Lipfert 1989, 18.8 µm/m", "mm", 1.88 + 100.0 * 0.016 * 2.51e-3,
	               1e3 * lrg_ageing_get_amount (statue, "rain", NULL), 0.01);
}

/* A bar of steel in concrete at the sea: nothing for years, then rust that bursts it. */
static void
test_reinforced (void)
{
	g_autoptr(LrgAgeing)  post = thing (concrete, 0.2, 2);
	g_autoptr(LrgAgeing)  bar = thing (numbers_steel, 0.012, 2);
	g_autoptr(LrgAgeing)  dry = thing (concrete, 0.2, 2);
	g_autoptr(LrgAgeing)  dry_bar = thing (numbers_steel, 0.012, 2);
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	g_autoptr(LrgClimate) indoors = lrg_climate_new ("indoors");
	gdouble               begins = 0.0;
	gdouble               cracks = 0.0;
	guint                 month;

	lrg_ageing_set_climate (post, sea);
	lrg_ageing_set_inside (post, bar, 0.03);
	lrg_ageing_set_climate (dry, indoors);
	lrg_ageing_set_inside (dry, dry_bar, 0.03);
	for (month = 1; month <= 720; month++)
	{
		lrg_ageing_look (post, month * LRG_YEAR / 12.0);
		if (begins == 0.0 && lrg_ageing_get_amount (bar, "corrosion", NULL) > 0.0)
			begins = month / 12.0;
		if (cracks == 0.0 && lrg_ageing_get_crack_width (post) > 0.0)
		{
			cracks = month / 12.0;
			g_assert_cmpfloat (UM * lrg_ageing_get_amount (bar, "corrosion", NULL), >, 7.53 + 9.32 * 30.0 / 12.0);
		}
	}
	g_test_message ("the bar rusts from year %.1f on, cracks from %.1f, %.2f mm wide after 60", begins, cracks, 1e3 * lrg_ageing_get_crack_width (post));
	g_assert_cmpfloat (begins, >, 3.0);
	g_assert_cmpfloat (begins, <, 40.0);
	g_assert_cmpfloat (cracks, >, begins);
	g_assert_cmpfloat (cracks, <, 60.0);
	lrg_ageing_look (dry, 60.0 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_get_crack_width (dry), ==, 0.0);
}

/* ==========================================================================
 * Coats and rubbing
 * ========================================================================== */

static void
test_rubbing (void)
{
	static const SubstanceNumber soft[] = { { "hardness", 1.2e9, { { 0 } } }, { "wear", 1e-3, { { 0 } } }, { NULL, 0.0, { { 0 } } } };
	g_autoptr(LrgAgeing) step = thing (soft, 0.01, 1);
	g_autoptr(LrgAgeing) painted = thing (soft, 0.01, 1);
	g_autoptr(LrgAgeing) paint = thing (numbers_paint, 60e-6, 1);
	gdouble              deep;

	/* a load of 100 N on a square centimetre, slid for a kilometre: k F s / H = 1e-3 * 100 * 1000 / 1.2e9 m3 */
	deep = lrg_ageing_rub (step, 100.0 / 1e-4, 1000.0, NAN);
	physics_check ("ageing", "Steel on steel, 1 MPa for a kilometre, wears", "Archard 1953, K = 10⁻³", "µm", 1e6 * 1e-3 * 100.0 * 1000.0 / 1.2e9 / 1e-4, 1e6 * deep, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_ageing_get_thickness (step), 0.01 - deep, 1e-15);
	/* the paint goes first, and what is left of the way is for the steel */
	g_assert_true (lrg_ageing_add_coat (painted, paint));
	deep = lrg_ageing_rub (painted, 1e6, 500.0, NAN);
	g_assert_cmpfloat_with_epsilon (deep, 1e-5 * 1e6 * 500.0 / 1.5e8, 1e-12);
	g_assert_cmpfloat (lrg_ageing_get_thickness (painted), ==, 0.01);
	deep = lrg_ageing_rub (painted, 1e6, 2000.0, NAN);
	g_assert_cmpfloat (lrg_ageing_get_thickness (paint), ==, 0.0);
	g_assert_cmpfloat (lrg_ageing_get_thickness (painted), <, 0.01);
	g_assert_cmpfloat (lrg_ageing_get_bare_share (painted), >, 0.45);
}

static void
test_coats (void)
{
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	g_autoptr(LrgAgeing)  bare = thing (numbers_steel, 0.01, 1);
	g_autoptr(LrgAgeing)  painted = thing (numbers_steel, 0.01, 1);
	g_autoptr(LrgAgeing)  scratched = thing (numbers_steel, 0.01, 1);
	g_autoptr(LrgAgeing)  galvanised = thing (numbers_steel, 0.01, 1);
	g_autoptr(LrgAgeing)  paint = thing (numbers_paint, 200e-6, 1);
	g_autoptr(LrgAgeing)  paint2 = thing (numbers_paint, 200e-6, 1);
	g_autoptr(LrgAgeing)  zinc = thing (numbers_zinc, 85e-6, 1);
	gdouble               deepest;
	gdouble               gone = 0.0;
	guint                 i;

	g_assert_true (lrg_ageing_add_coat (painted, paint));
	g_assert_true (lrg_ageing_add_coat (scratched, paint2));
	g_assert_true (lrg_ageing_add_coat (galvanised, zinc));
	lrg_ageing_scratch (scratched, 0.5, 0.5e-3);
	lrg_ageing_scratch (galvanised, 0.5, 0.5e-3);
	lrg_ageing_set_climate (bare, sea);
	lrg_ageing_set_climate (painted, sea);
	lrg_ageing_set_climate (scratched, sea);
	lrg_ageing_set_climate (galvanised, sea);
	lrg_ageing_look (bare, 10 * LRG_YEAR);
	lrg_ageing_look (painted, 10 * LRG_YEAR);
	lrg_ageing_look (scratched, 10 * LRG_YEAR);
	lrg_ageing_look (galvanised, 10 * LRG_YEAR);
	/* the paint keeps the steel; at the scratch it goes as deep as bare steel does,
	 * and on under the paint */
	g_assert_cmpfloat (lrg_ageing_get_amount (painted, "corrosion", NULL), ==, 0.0);
	lrg_ageing_get_amount (scratched, "corrosion", &deepest);
	g_assert_cmpfloat_with_epsilon (deepest, lrg_ageing_get_amount (bare, "corrosion", NULL), 1e-9);
	g_assert_cmpfloat (lrg_ageing_get_amount (scratched, "corrosion", NULL), <, 0.05 * deepest);
	g_test_message ("ten years at the sea: rust has crept %.1f mm under the paint", 1e3 * lrg_ageing_get_creep (scratched));
	g_assert_cmpfloat (lrg_ageing_get_creep (scratched), >, 2e-3);
	g_assert_cmpfloat (lrg_ageing_get_creep (scratched), <, 30e-3);
	/* zinc keeps even the scratch, and lasts as long as ISO 14713-1 has it in C4 to C5: 85 um by 2.1 to 8.4 um a year, 10 to 40 years */
	lrg_ageing_get_amount (galvanised, "corrosion", &deepest);
	g_assert_cmpfloat (deepest, <, 0.02 * lrg_ageing_get_amount (bare, "corrosion", NULL));
	for (i = 11; i < 200 && gone == 0.0; i++)
	{
		lrg_ageing_look (galvanised, i * LRG_YEAR);
		if (lrg_ageing_get_bare_share (galvanised) > 0.05)
			gone = i;
	}
	g_test_message ("85 um of zinc last %g years there", gone);
	g_assert_cmpfloat (gone, >, 10.0);
	g_assert_cmpfloat (gone, <, 60.0);
	/* and the paint chalks away in the end */
	lrg_ageing_look (painted, 60 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_get_amount (painted, "corrosion", NULL), >, 0.0);
	/* nothing lies in itself */
	g_assert_false (lrg_ageing_add_coat (paint, painted));
	g_assert_false (lrg_ageing_add_coat (paint, paint));
}

/* ==========================================================================
 * Steps, books, saving
 * ========================================================================== */

/* A game's weather: fronts, a dry spell, a flood. */
static void
wild (gdouble          time,
      LrgSurroundings *s,
      gpointer         user_data)
{
	const gdouble day = time / DAY;

	s->temperature += 6.0 * sin (day / 5.3) + 3.0 * sin (day / 1.7);
	s->humidity += 0.15 * sin (day / 3.1);
	s->rain *= MAX (3.0 * sin (day / 2.3), 0.0);
	s->salt *= 1.0 + 0.8 * sin (day / 11.0);
}

/* what it looks like in the end: loss, dose of rot, coat, creep, crack */
static void
live (guint    kind,
      gdouble  years,
      guint    steps,
      gdouble *out)
{
	g_autoptr(LrgClimate) climate = lrg_climate_new (kind == 0 ? "country" : "sea");
	g_autoptr(LrgAgeing)  a = thing (kind == 2 ? spruce : kind == 3 ? concrete : numbers_steel, 0.02, 1);
	g_autoptr(LrgAgeing)  coat = thing (numbers_paint, 100e-6, 1);
	g_autoptr(LrgAgeing)  bar = thing (numbers_steel, 0.012, 2);
	guint32               seed = 12345;
	gdouble               time = 0.0;
	guint                 i;

	if (kind != 0)
		lrg_climate_set_func (climate, wild, NULL, NULL);
	lrg_ageing_set_climate (a, climate);
	if (kind == 1)
	{
		lrg_ageing_add_coat (a, coat);
		lrg_ageing_scratch (a, 1.0, 1e-3);
	}
	if (kind == 3)
		lrg_ageing_set_inside (a, bar, 0.02);
	for (i = 0; i < steps; i++)
	{
		/* uneven ones */
		seed = seed * 1664525u + 1013904223u;
		time += years * LRG_YEAR / steps * 2.0 * (seed >> 8) / 16777216.0;
		lrg_ageing_look (a, MIN (time, years * LRG_YEAR));
	}
	lrg_ageing_look (a, years * LRG_YEAR);
	out[0] = lrg_ageing_get_thickness (a);
	out[0] = 0.02 - out[0];
	lrg_ageing_get_amount (a, "corrosion", &out[1]);
	out[2] = lrg_ageing_get_amount (a, "rot", NULL);
	out[3] = lrg_ageing_get_bare_share (a);
	out[4] = lrg_ageing_get_creep (a);
	out[5] = lrg_ageing_get_amount (bar, "corrosion", NULL);
}

static void
test_steps (void)
{
	static const gchar * const kinds[] = { "bare steel", "painted steel with a scratch", "wood", "concrete with a bar" };
	guint                      k;
	guint                      i;

	for (k = 0; k < 4; k++)
	{
		gdouble once[6], often[6], years = k == 1 ? 40.0 : k == 3 ? 30.0 : 10.0;
		gdouble worst = 0.0;

		live (k, years, 0, once);
		live (k, years, 20000, often);
		for (i = 0; i < 6; i++)
			if (once[i] > 0.0 || often[i] > 0.0)
				worst = MAX (worst, fabs (once[i] - often[i]) / MAX (once[i], often[i]));
		g_test_message ("%s: one look and 20000 differ by %.2g", kinds[k], worst);
		physics_check ("ageing", physics_words ("%s, %g years in one look by 20 000 uneven ones", kinds[k], years), "the same", "%", 0.0, 100.0 * worst,
		               k == 0 || k == 2 ? 1e-6 : 1.0);
	}
	/* a year of frames of a sixtieth of a second costs a game nothing either way: 0.1 s
	 * of life at a time add up */
	{
		g_autoptr(LrgAgeing) a = thing (numbers_steel, 0.02, 1);
		g_autoptr(LrgAgeing) b = thing (numbers_steel, 0.02, 1);

		for (i = 1; i <= 100000; i++)
			lrg_ageing_look (a, i * 0.001);
		lrg_ageing_look (b, 100.0);
		g_assert_cmpfloat (lrg_ageing_get_amount (a, "corrosion", NULL), >, 0.0);
		g_assert_cmpfloat_with_epsilon (lrg_ageing_get_amount (a, "corrosion", NULL) / lrg_ageing_get_amount (b, "corrosion", NULL), 1.0, 1e-6);
	}
}

static void
test_books (void)
{
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	g_autoptr(LrgAgeing)  plate = thing (numbers_steel, 0.004, 2);
	gdouble               crust, washed, left;
	guint                 year;

	lrg_ageing_set_climate (plate, sea);
	for (year = 1; year <= 120; year += 7)
	{
		lrg_ageing_look (plate, year * LRG_YEAR);
		left = lrg_ageing_get_mass (plate, &crust, &washed);
		g_assert_cmpfloat_with_epsilon (left + washed + crust / 1.59, 0.004 * 7850.0, 1e-9);
		g_assert_cmpfloat (washed, >=, 0.0);
	}
	/* all of it gone: a hole is not less than nothing */
	lrg_ageing_look (plate, 5000 * LRG_YEAR);
	left = lrg_ageing_get_mass (plate, &crust, &washed);
	g_assert_cmpfloat (left, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (washed + crust / 1.59, 0.004 * 7850.0, 1e-9);
}

static void
test_saving (void)
{
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	LrgAgeing            *a[2] = { NULL, NULL };
	g_autoptr(LrgAgeing)  other = thing (numbers_steel, 0.01, 1);
	g_autofree gchar     *text = NULL;
	g_autofree gchar     *text2 = NULL;
	GRand                *rand = g_rand_new_with_seed (7);
	guint                 i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgAgeing) coat = thing (numbers_paint, 100e-6, 1);
		g_autoptr(LrgAgeing) in = thing (numbers_steel, 0.01, 1);

		a[i] = thing (numbers_steel, 0.01, 1);
		lrg_ageing_add_coat (a[i], coat);
		lrg_ageing_set_inside (a[i], in, 0.02);
		lrg_ageing_set_climate (a[i], sea);
	}
	lrg_ageing_scratch (a[0], 2.0, 1e-3);
	lrg_ageing_look (a[0], 7.77 * LRG_YEAR);
	text = lrg_ageing_save (a[0]);
	g_assert_true (lrg_ageing_load (a[1], text));
	/* they go on as one */
	lrg_ageing_look (a[0], 60 * LRG_YEAR);
	lrg_ageing_look (a[1], 60 * LRG_YEAR);
	g_free (text);
	text = lrg_ageing_save (a[0]);
	text2 = lrg_ageing_save (a[1]);
	g_assert_cmpstr (text, ==, text2);
	/* one with other parts does not take it, and stays as it is */
	g_assert_false (lrg_ageing_load (other, text));
	g_assert_cmpfloat (lrg_ageing_get_time (other), ==, 0.0);
	/* texts that are damaged are refused or taken, and break nothing */
	for (i = 0; i < 4000; i++)
	{
		g_autofree gchar *bad = g_strdup (text);
		const gsize       n = strlen (bad);
		guint             j;

		for (j = 0; j < 1u + i % 4u; j++)
			bad[g_rand_int_range (rand, 0, (gint32) n)] = (gchar) g_rand_int_range (rand, 32, 127);
		if (i % 3 == 0)
			bad[g_rand_int_range (rand, 0, (gint32) n)] = '\0';
		if (!lrg_ageing_load (a[1], bad))
		{
			g_autofree gchar *still = lrg_ageing_save (a[1]);

			if (i == 0)
				g_assert_cmpstr (still, ==, text2);
		}
		lrg_ageing_look (a[1], lrg_ageing_get_time (a[1]) + LRG_YEAR);
		g_assert_true (isfinite (lrg_ageing_get_thickness (a[1])));
	}
	g_assert_false (lrg_ageing_load (a[1], ""));
	g_assert_false (lrg_ageing_load (a[1], NULL));
	g_object_unref (a[0]);
	g_object_unref (a[1]);
	g_rand_free (rand);
}

/* ==========================================================================
 * A law of a game
 * ========================================================================== */

#define TEST_TYPE_CURSE (test_curse_get_type ())
G_DECLARE_FINAL_TYPE (TestCurse, test_curse, TEST, CURSE, LrgAgeingLaw)

struct _TestCurse
{
	LrgAgeingLaw parent_instance;
};

G_DEFINE_FINAL_TYPE (TestCurse, test_curse, LRG_TYPE_AGEING_LAW)

/* doubles each year: it goes by what there is */
static void
curse_get_rate (LrgAgeingLaw          *self,
                LrgAgeing             *a,
                const gdouble         *numbers,
                guint                  n_numbers,
                const LrgSurroundings *around,
                gdouble                amount,
                LrgAgeingRate         *out)
{
	out->first = numbers[0] * (0.01 + amount * G_LN2);
}

static gdouble
curse_change (LrgAgeingLaw  *self,
              LrgAgeing     *a,
              const gdouble *numbers,
              guint          n_numbers,
              gdouble        amount,
              const gchar   *property,
              gdouble        value)
{
	return strcmp (property, "toughness") == 0 ? value / (1.0 + amount) : value;
}

static void
test_curse_class_init (TestCurseClass *klass)
{
	LRG_AGEING_LAW_CLASS (klass)->get_rate = curse_get_rate;
	LRG_AGEING_LAW_CLASS (klass)->change = curse_change;
}

static void
test_curse_init (TestCurse *self)
{
}

static void
test_own_law (void)
{
	static const gchar * const   wants[] = { "cursed", NULL };
	static const SubstanceNumber idol[] = { { "cursed", 1.0, { { 0 } } }, { "toughness", 1e6, { { 0 } } }, { NULL, 0.0, { { 0 } } } };
	g_autoptr(TestCurse)         law = g_object_new (TEST_TYPE_CURSE, "name", "curse", "properties", wants, "follows-amount", TRUE, NULL);
	g_autoptr(TestCurse)         nameless = g_object_new (TEST_TYPE_CURSE, NULL);
	g_autoptr(LrgAgeing)         a = thing (idol, 0.1, 1);
	g_autoptr(LrgAgeing)         plate = thing (numbers_steel, 0.1, 1);
	g_autoptr(GPtrArray)         all = NULL;
	gdouble                      amount, expected;

	g_assert_false (lrg_ageing_law_register (LRG_AGEING_LAW (nameless)));
	g_assert_true (lrg_ageing_law_register (LRG_AGEING_LAW (law)));
	all = lrg_ageing_law_list ();
	g_assert_cmpuint (all->len, ==, 13);
	g_assert_true (lrg_ageing_law_find ("curse") == LRG_AGEING_LAW (law));
	/* one that is not wanted here does nothing, while the others go on */
	lrg_ageing_settings_set (lrg_ageing_settings_get_default (), "curse", 0.0);
	lrg_ageing_look (a, 1.0);
	g_assert_cmpfloat (lrg_ageing_get_amount (a, "curse", NULL), ==, 0.0);
	lrg_ageing_settings_unset (lrg_ageing_settings_get_default (), "curse");
	lrg_ageing_look (a, 5 * LRG_YEAR);
	lrg_ageing_look (plate, 5 * LRG_YEAR);
	amount = lrg_ageing_get_amount (a, "curse", NULL);
	expected = 0.01 / G_LN2 * (exp (5.0 * G_LN2) - 1.0);
	g_assert_cmpfloat_with_epsilon (amount / expected, 1.0, 0.03);
	g_assert_cmpfloat_with_epsilon (lrg_ageing_ask (a, "toughness", 293, 0, 0), 1e6 / (1.0 + amount), 1.0);
	g_assert_cmpfloat (lrg_ageing_get_amount (plate, "curse", NULL), ==, 0.0);
	/* a save that knows a law which comes with a mod later */
	{
		g_autoptr(LrgAgeing) later = thing (idol, 0.1, 1);
		g_autofree gchar    *text = lrg_ageing_save (a);
		GString             *renamed = g_string_new (text);
		g_autofree gchar    *kept = NULL;
		g_autoptr(TestCurse) hex = g_object_new (TEST_TYPE_CURSE, "name", "hex", "properties", wants, "follows-amount", TRUE, NULL);

		g_string_replace (renamed, "curse", "hex", 0);
		g_assert_true (lrg_ageing_load (later, renamed->str));
		kept = lrg_ageing_save (later);
		g_assert_nonnull (strstr (kept, "'hex'"));
		g_assert_cmpfloat (lrg_ageing_get_amount (later, "hex", NULL), ==, 0.0);
		g_assert_true (lrg_ageing_law_register (LRG_AGEING_LAW (hex)));
		lrg_ageing_look (later, lrg_ageing_get_time (later) + 1.0);
		g_assert_cmpfloat (lrg_ageing_get_amount (later, "hex", NULL), >=, amount);
		g_assert_true (lrg_ageing_law_unregister ("hex"));
		g_string_free (renamed, TRUE);
	}
	/* taken away: it stops, what it did is kept until it is back */
	g_assert_true (lrg_ageing_law_unregister ("curse"));
	g_assert_false (lrg_ageing_law_unregister ("curse"));
	lrg_ageing_look (a, 50 * LRG_YEAR);
	g_assert_cmpfloat (lrg_ageing_get_amount (a, "curse", NULL), ==, amount);
	g_assert_cmpfloat (lrg_ageing_ask (a, "toughness", 293, 0, 0), ==, 1e6);
}

/* ==========================================================================
 * Nonsense
 * ========================================================================== */

static gdouble
mad_ask (gpointer     rand,
         const gchar *property,
         gdouble      temperature,
         gdouble      wetness,
         gdouble      rate)
{
	static const gdouble odd[] = { NAN, INFINITY, -INFINITY, 0.0, -1.0, 1e300, 1e-300, 1.0, -0.0, 1e9 };

	return odd[g_rand_int_range (rand, 0, G_N_ELEMENTS (odd))];
}

static void
mad_weather (gdouble          time,
             LrgSurroundings *s,
             gpointer         rand)
{
	gdouble *x = (gdouble *) s;
	guint    i;

	for (i = 0; i < sizeof *s / sizeof (gdouble); i++)
		x[i] = mad_ask (rand, NULL, 0, 0, 0);
}

static void
count_weather (gdouble          time,
               LrgSurroundings *s,
               gpointer         count)
{
	(void) time;
	(void) s;
	(*(guint *) count)++;
}

/* A game's own weather over a million years, as in a level with a number too many: it is
 * asked for a year now and then, and what has rusted is what rusts in one.  A save of a time
 * that no life has is refused. */
static void
test_ages (void)
{
	guint way;

	for (way = 0; way < 2; way++)
	{
		g_autoptr(LrgClimate) climate = lrg_climate_new ("country");
		g_autoptr(LrgClimate) same = lrg_climate_new ("country");
		g_autoptr(LrgAgeing)  a = thing (numbers_steel, 50.0, 1);
		g_autoptr(LrgAgeing)  b = thing (numbers_steel, 50.0, 1);
		const gdouble         years = way == 0 ? 1e4 : 1e6;
		guint                 count = 0;

		lrg_climate_set_func (climate, count_weather, &count, NULL);
		lrg_ageing_set_climate (a, climate);
		lrg_ageing_set_climate (b, same);
		lrg_ageing_look (a, years * LRG_YEAR);
		lrg_ageing_look (b, years * LRG_YEAR);
		g_test_message ("%g years: asked %u times; %.4f m are gone, %.4f where it is the same each year", years, count, 50.0 - lrg_ageing_get_thickness (a), 50.0 - lrg_ageing_get_thickness (b));
		/* two thousand years by the month at most */
		g_assert_cmpuint (count, <, 3000000);
		g_assert_cmpfloat (50.0 - lrg_ageing_get_thickness (b), >, 0.0);
		g_assert_cmpfloat (fabs (lrg_ageing_get_thickness (a) - lrg_ageing_get_thickness (b)), <, 0.02 * (50.0 - lrg_ageing_get_thickness (b)));
	}
	{
		g_autoptr(LrgAgeing) a = thing (numbers_steel, 0.01, 1);
		g_autoptr(GVariant)  saved = NULL;
		g_autoptr(GVariant)  values = NULL;
		g_autofree gchar    *text = NULL;
		g_autofree gchar    *number = NULL;
		g_autofree gchar    *wrong = NULL;
		const gchar         *at;
		gchar                digits[G_ASCII_DTOSTR_BUF_SIZE];

		lrg_ageing_look (a, 12345678.0);
		text = lrg_ageing_save (a);
		g_assert_true (lrg_ageing_load (a, text));
		number = g_strdup (g_ascii_dtostr (digits, sizeof digits, 12345678.0));
		at = strstr (text, number);
		g_assert_nonnull (at);
		wrong = g_strdup_printf ("%.*s-1e30%s", (gint) (at - text), text, at + strlen (number) + (g_str_has_prefix (at + strlen (number), ".0") ? 2 : 0));
		g_assert_false (lrg_ageing_load (a, wrong));
	}
}

static void
test_extreme (void)
{
	static const gchar * const asked[] = { "thickness", "red", "crack-width", "bare-share", "density", "pit-depth", "crust", "tensile-strength" };
	static const gdouble       times[] = { NAN, -1e9, 0.0, 1e-9, 0.001, 1.0, 1e5, 1e7, 1e7, 3e8, 1e9, 1e30, INFINITY };
	GRand                     *rand = g_rand_new_with_seed (99);
	guint                      round;
	guint                      i;

	for (round = 0; round < 300; round++)
	{
		g_autoptr(LrgClimate) climate = lrg_climate_new (lrg_climate_list_names ()[round % 13]);
		g_autoptr(LrgAgeing)  a = lrg_ageing_new (mad_ask, rand, NULL, mad_ask (rand, NULL, 0, 0, 0), round);
		g_autoptr(LrgAgeing)  coat = lrg_ageing_new (mad_ask, rand, NULL, 1e-4, 1);
		g_autoptr(LrgAgeing)  in = lrg_ageing_new (mad_ask, rand, NULL, 1e-2, 1);

		if (round % 2 == 0)
			lrg_climate_set_func (climate, mad_weather, rand, NULL);
		if (round % 3 == 0)
			lrg_ageing_add_coat (a, coat);
		if (round % 4 == 0)
			lrg_ageing_set_inside (a, in, mad_ask (rand, NULL, 0, 0, 0));
		if (round % 5 == 0)
			lrg_ageing_set_partner (a, in, mad_ask (rand, NULL, 0, 0, 0));
		lrg_ageing_set_climate (a, climate);
		lrg_ageing_scratch (a, mad_ask (rand, NULL, 0, 0, 0), mad_ask (rand, NULL, 0, 0, 0));
		lrg_ageing_set_speed (a, round % 2 ? NULL : "corrosion", mad_ask (rand, NULL, 0, 0, 0));
		for (i = 0; i < G_N_ELEMENTS (times); i++)
		{
			guint j;

			lrg_ageing_look (a, times[i]);
			lrg_ageing_rub (a, mad_ask (rand, NULL, 0, 0, 0), mad_ask (rand, NULL, 0, 0, 0), mad_ask (rand, NULL, 0, 0, 0));
			lrg_ageing_take (a, mad_ask (rand, NULL, 0, 0, 0) * 1e-300);
			for (j = 0; j < 4; j++)
				g_assert_true (isfinite (lrg_ageing_ask (a, asked[j], mad_ask (rand, NULL, 0, 0, 0), 0, 0)));
			for (; j < G_N_ELEMENTS (asked); j++)
				lrg_ageing_ask (a, asked[j], mad_ask (rand, NULL, 0, 0, 0), 0, 0);
			g_assert_cmpfloat (lrg_ageing_get_thickness (a), >=, 0.0);
		}
	}
	g_rand_free (rand);
}

/* Hundreds of things that nobody saw for ten years. */
static void
test_cost (void)
{
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	GPtrArray            *all = g_ptr_array_new_with_free_func (g_object_unref);
	gint64                begun;
	guint                 i;

	for (i = 0; i < 1000; i++)
	{
		LrgAgeing *a = thing (i % 2 ? numbers_steel : numbers_oak, 0.01, 1);

		lrg_ageing_set_climate (a, sea);
		g_ptr_array_add (all, a);
	}
	begun = g_get_monotonic_time ();
	for (i = 0; i < all->len; i++)
		lrg_ageing_look (all->pdata[i], 10 * LRG_YEAR);
	g_test_message ("ten years for a thing: %.1f us", (g_get_monotonic_time () - begun) / 1000.0);
	begun = g_get_monotonic_time ();
	for (i = 0; i < all->len; i++)
		lrg_ageing_look (all->pdata[i], 10 * LRG_YEAR + 0.016);
	g_test_message ("a frame for a thing: %.2f us", (g_get_monotonic_time () - begun) / 1000.0);
	g_ptr_array_unref (all);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* everything is off until somebody wants it (test-ageing-settings.c) */
	(void) lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "decay, heat", NULL);
	g_test_add_func ("/ageing/air", test_air);
	g_test_add_func ("/ageing/water", test_water);
	g_test_add_func ("/ageing/spared", test_spared);
	g_test_add_func ("/ageing/patina", test_patina);
	g_test_add_func ("/ageing/pairs", test_pairs);
	g_test_add_func ("/ageing/wood-wetness", test_wood_wetness);
	g_test_add_func ("/ageing/rot", test_rot);
	g_test_add_func ("/ageing/brittle", test_brittle);
	g_test_add_func ("/ageing/stone", test_stone);
	g_test_add_func ("/ageing/reinforced", test_reinforced);
	g_test_add_func ("/ageing/rubbing", test_rubbing);
	g_test_add_func ("/ageing/coats", test_coats);
	g_test_add_func ("/ageing/steps", test_steps);
	g_test_add_func ("/ageing/books", test_books);
	g_test_add_func ("/ageing/saving", test_saving);
	g_test_add_func ("/ageing/own-law", test_own_law);
	g_test_add_func ("/ageing/extreme", test_extreme);
	g_test_add_func ("/ageing/ages", test_ages);
	g_test_add_func ("/ageing/cost", test_cost);
	return g_test_run ();
}
