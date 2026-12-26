/* test-ballistics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How things fly, lose their balance and glance off, against what others measured.  How
 * far each may be off was written down before the first run, from the scatter of the
 * tests: two who shot the same bullet at the same board are 3 degrees apart (MDF 11 to 14
 * and 14; particle board 14 to 18), so a critical angle may be 3 degrees off, or 15 %
 * where that is more.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "lrg-physics-check.h"

#define DEGREES (180.0 / G_PI)

/* The bullets of the papers.  Lengths are the usual ones of the cartridge where a paper
 * has none; a steel core flows at what mild steel does. */
typedef enum { B9, B32, B45, AK, B308, B556 } Which;

static void
bullet (LrgLoad *load,
        Which    which,
        gdouble  speed)
{
	static const struct { LrgLoadNose nose; gdouble mass, diameter, length, strength; } is[] = {
		{ LRG_LOAD_NOSE_ROUND, 8.04e-3, 9.01e-3, 15.0e-3, 100e6 },
		{ LRG_LOAD_NOSE_ROUND, 4.73e-3, 7.94e-3, 11.4e-3, 100e6 },
		{ LRG_LOAD_NOSE_ROUND, 14.9e-3, 11.5e-3, 17.0e-3, 100e6 },
		{ LRG_LOAD_NOSE_POINTED, 7.97e-3, 7.9e-3, 26.6e-3, 235e6 },
		{ LRG_LOAD_NOSE_POINTED, 9.5e-3, 7.82e-3, 28.5e-3, 235e6 },
		{ LRG_LOAD_NOSE_POINTED, 4.0e-3, 5.7e-3, 23.0e-3, 100e6 }
	};

	lrg_load_init_projectile (load, is[which].nose, is[which].mass, is[which].diameter, speed, is[which].strength);
	load->length = is[which].length;
}

/* A board of which a paper has the hardness and we the rest. */
typedef struct
{
	const gchar *like;
	gdouble      hardness;      /* Pa; Janka's force by 1 cm2 */
	gdouble      density;
} Board;

static gdouble
ask_board (gpointer     substance,
           const gchar *property,
           gdouble      temperature,
           gdouble      wetness,
           gdouble      rate)
{
	const Board *board = substance;

	if (strcmp (property, "hardness") == 0 && board->hardness > 0.0)
		return board->hardness;
	if (strcmp (property, "density") == 0 && board->density > 0.0)
		return board->density;
	return lrg_substance_ask (lrg_substance_library_get (lrg_substance_library_get_default (), board->like, NULL), property, temperature, wetness, rate);
}

static gdouble
critical (Which        which,
          gdouble      speed,
          const Board *board,
          gdouble      thickness,
          gdouble      limit)
{
	LrgGlanceCase about;
	LrgLoad       load;

	bullet (&load, which, speed);
	g_assert_true (lrg_glance_case_init (&about, &load, NULL, board->like, thickness));
	if (strcmp (board->like, "water") != 0)
	{
		about.ask = ask_board;
		about.substance = (gpointer) board;
		about.struck.density = board->density > 0.0 ? board->density : about.struck.density;
		about.struck.hardness = board->hardness > 0.0 ? board->hardness : about.struck.hardness;
	}
	about.limit = limit;
	return DEGREES * lrg_glance_case_find_critical (&about);
}

/* what a panel needs straight on */
static gdouble
limit_of (Which        which,
          gdouble      speed,
          const gchar *made,
          gdouble      thickness)
{
	g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.45, 0.45, TRUE);
	g_autoptr(GArray)          marks = NULL;
	LrgLoad                    load;

	bullet (&load, which, speed);
	/* at a slant it is not its point that meets the sheet */
	load.nose = LRG_LOAD_NOSE_ROUND;
	lrg_failure_panel_add_layer (panel, (LrgSubstanceAskFunc) lrg_substance_ask, lrg_substance_library_get (lrg_substance_library_get_default (), made, NULL), thickness, 0.0);
	marks = lrg_failure_panel_strike (panel, &load);
	return g_array_index (marks, LrgFailureMark, 0).limit;
}

static const Board abachi = { "pine", 19.1e6, 380.0 };        /* Wood Database: 1913 N, 380 kg/m3 */
static const Board ipe = { "oak", 156.0e6, 1050.0 };          /* 15620 N, 1050 kg/m3 */
static const Board plywood = { "plywood", 54.5e6, 0.0 };
static const Board mdf = { "mdf", 44.0e6, 0.0 };
static const Board teak = { "oak", 45.4e6, 655.0 };
static const Board jackwood = { "oak", 36.7e6, 0.0 };
static const Board mahogany = { "oak", 34.7e6, 590.0 };
static const Board water = { "water", 0.0, 0.0 };
static const Board sand = { "sand", 0.0, 0.0 };
static const Board gypsum = { "gypsum-board", 0.0, 0.0 };
static const Board tile = { "tile", 0.0, 0.0 };
static const Board concrete = { "concrete", 0.0, 0.0 };
static const Board steel = { "mild-steel", 0.0, 0.0 };
static const Board glass = { "window-glass", 0.0, 0.0 };


#define KENT_SHEET "Nishshanka et al. 2023, Science & Justice 63, 651"
#define KENT_TILES "Nishshanka et al. 2023, J. Forensic Sci. 68, 101"
#define KENT_WOOD  "Gamage, Nishshanka et al. 2025, J. Forensic Sci. 70, 1433"
#define KENT_AK    "Nishshanka et al. 2022, Science & Justice 62, 569"
#define NFI_WOOD   "Mattijssen et al. 2015, J. Forensic Sci. 60, 605 (abstract)"
#define NFI_GLASS  "Mattijssen et al. 2016, J. Forensic Sci. 61, 1456 (abstract)"
#define DIACZUK    "Diaczuk and Kubic, AAFS 2015, B120"

/* 3 degrees, or 15 % */
static gdouble
within (gdouble angle)
{
	return MAX (3.0, 0.15 * angle);
}

static void
test_wood (void)
{
	/* the two of our one constant for wood: asserts, no proof */
	g_assert_cmpfloat_with_epsilon (critical (B9, 360.0, &abachi, 0.0, 0.0), 10.3, 1.5);
	g_assert_cmpfloat_with_epsilon (critical (B9, 360.0, &ipe, 0.0, 0.0), 33.4, 3.5);

	physics_check ("ricochet", ".32 on abachi: from how steep on it goes in", NFI_WOOD, "deg", 10.4, critical (B32, 290.0, &abachi, 0.0, 0.0), within (10.4));
	physics_off ("ricochet", ".32 on ipe", NFI_WOOD, "deg", 45.0, critical (B32, 290.0, &ipe, 0.0, 0.0), within (45.0), 16.5);
	physics_check ("ricochet", "7.62x39 M43 on teak", KENT_AK, "deg", 13.0, critical (AK, 712.0, &teak, 0.0, 0.0), within (13.0));
	physics_check ("ricochet", "7.62x39 M43 on mahogany", KENT_AK, "deg", 12.7, critical (AK, 712.0, &mahogany, 0.0, 0.0), within (12.7));
	physics_off ("ricochet", "7.62x39 M43 on jackwood, harder than mahogany", KENT_AK, "deg", 9.9, critical (AK, 712.0, &jackwood, 0.0, 0.0), within (9.9), 4.6);
	physics_off ("ricochet", "9 mm at 330 m/s on plywood", KENT_WOOD, "deg", 17.0, critical (B9, 330.0, &plywood, 0.0, 0.0), within (17.0), 4.6);
	physics_off ("ricochet", "9 mm at 291 m/s on plywood", KENT_WOOD, "deg", 17.0, critical (B9, 291.0, &plywood, 0.0, 0.0), within (17.0), 7.5);
	physics_off ("ricochet", "9 mm at 330 m/s on MDF", KENT_WOOD, "deg", 14.0, critical (B9, 330.0, &mdf, 0.0, 0.0), within (14.0), 6.0);
	physics_off ("ricochet", "9 mm at 291 m/s on MDF", KENT_WOOD, "deg", 14.0, critical (B9, 291.0, &mdf, 0.0, 0.0), within (14.0), 8.5);
}

static void
test_hard (void)
{
	/* fitted to it */
	g_assert_cmpfloat_with_epsilon (critical (B9, 296.0, &tile, 0.0, 0.0), 14.8, 0.3);

	physics_check ("ricochet", "7.62x39 M43 on floor tiles: from how steep on it breaks up", KENT_AK, "deg", 9.99, critical (AK, 712.0, &tile, 0.0, 0.0), within (9.99));
	physics_check ("ricochet", "7.62x39 M43 on concrete", KENT_AK, "deg", 10.8, critical (AK, 712.0, &concrete, 0.0, 0.0), within (10.8));
	physics_check ("ricochet", "9 mm on a heavy plate of steel (usual speed)", DIACZUK, "deg", 15.0, critical (B9, 360.0, &steel, 0.0, 0.0), within (15.0));
	physics_check ("ricochet", "9 mm on concrete (usual speed)", DIACZUK, "deg", 15.0, critical (B9, 360.0, &concrete, 0.0, 0.0), within (15.0));
	physics_check ("ricochet", ".45 on float glass (usual speed)", NFI_GLASS, "deg", 17.6, critical (B45, 253.0, &glass, 0.0, 0.0), within (17.6));
	physics_off ("ricochet", "9 mm on float glass (usual speed)", NFI_GLASS, "deg", 15.8, critical (B9, 360.0, &glass, 0.0, 0.0), within (15.8), 4.2);
	physics_off ("ricochet", ".32 on float glass (usual speed)", NFI_GLASS, "deg", 21.0, critical (B32, 290.0, &glass, 0.0, 0.0), within (21.0), 6.5);
}

static void
test_sheet (void)
{
	physics_check ("ricochet", "9 mm at 250 m/s on 1 mm of steel", KENT_SHEET, "deg", 15.9, critical (B9, 250.0, &steel, 1e-3, limit_of (B9, 250.0, "mild-steel", 1e-3)), within (15.9));
	physics_off ("ricochet", "9 mm at 375 m/s on it", KENT_SHEET, "deg", 15.0, critical (B9, 375.0, &steel, 1e-3, limit_of (B9, 375.0, "mild-steel", 1e-3)), within (15.0), 4.0);
	physics_off ("ricochet", "7.62x51 at 823 m/s on it", KENT_SHEET, "deg", 11.4, critical (B308, 823.0, &steel, 1e-3, limit_of (B308, 823.0, "mild-steel", 1e-3)), within (11.4), 7.5);
	/* it broke up from the flattest angle on that they tried, 5 degrees */
	g_assert_cmpfloat (critical (B556, 960.0, &steel, 1e-3, limit_of (B556, 960.0, "mild-steel", 1e-3)), <, 5.5);
	physics_check ("ricochet", "9 mm on 12.7 mm of gypsum board (usual speed)", DIACZUK, "deg", 7.5, critical (B9, 360.0, &gypsum, 0.0127, limit_of (B9, 360.0, "gypsum-board", 0.0127)), 1.5);
}

static void
test_soft (void)
{
	guint                i;
	static const gdouble heavier[] = { 2.7, 7.8, 11.3 };

	for (i = 0; i < G_N_ELEMENTS (heavier); i++)
	{
		LrgGlanceCase about;
		LrgLoad       ball;
		const gdouble d = 0.0127;

		lrg_load_init_projectile (&ball, LRG_LOAD_NOSE_ROUND, 998.0 * heavier[i] * G_PI / 6.0 * d * d * d, d, 300.0, 0.0);
		ball.length = d;
		g_assert_true (lrg_glance_case_init (&about, &ball, "mild-steel", "water", 0.0));
		/* which its share of the ram pressure was chosen by, but all three by one number */
		physics_check ("ricochet", physics_words ("A ball %.1f times as heavy as water skips from it", heavier[i]), "Johnson and Reid 1975 by Hutchings 1976: 18 deg by its root (chosen by it)", "deg",
		               18.0 / sqrt (heavier[i]), DEGREES * lrg_glance_case_find_critical (&about), 1.0);
	}
	/* they went up in steps of a degree or two */
	physics_check ("ricochet", "9 mm on water (usual speed)", "Diaczuk and Bongiovi, AAFS 2012, A102", "deg", 8.0, critical (B9, 360.0, &water, 0.0, 0.0), 1.5);
	physics_off ("ricochet", "7.62x39 on water", "Wyant, AAFS 2018, B99", "deg", 7.0, critical (AK, 715.0, &water, 0.0, 0.0), 1.5, 3.6);
	physics_off ("ricochet", "9 mm on sand, 11 to 15", DIACZUK, "deg", 13.0, critical (B9, 360.0, &sand, 0.0, 0.0), 2.0, 3.6);
}

/* how steep it leaves, and how much of its speed */
static gdouble
rise_of (Which        which,
         gdouble      speed,
         const Board *board,
         gdouble      angle,
         gdouble     *left)
{
	LrgGlanceCase about;
	LrgGlance     glance;
	LrgLoad       load;

	bullet (&load, which, speed);
	load.angle = 0.5 * G_PI - angle / DEGREES;
	g_assert_true (lrg_glance_case_init (&about, &load, NULL, board->like, 0.0));
	about.ask = strcmp (board->like, "water") != 0 ? ask_board : about.ask;
	about.substance = (gpointer) board;
	g_assert_true (lrg_glance_case_strike (&about, &glance));
	if (left != NULL)
		*left = glance.speed / speed;
	/* nothing from nowhere */
	g_assert_cmpfloat_with_epsilon (glance.energy_face + glance.energy_self + glance.energy_broken + glance.energy_out, glance.energy_in, 1e-9 * glance.energy_in);
	g_assert_cmpfloat (glance.energy_face, >=, 0.0);
	g_assert_cmpfloat (glance.energy_self, >=, 0.0);
	return DEGREES * glance.rise;
}

static void
test_rise (void)
{
	gdouble angle;
	gdouble left;

	/* their straight line through fifty shots, and twice its standard error */
	for (angle = 5.0; angle < 15.0; angle += 3.0)
		physics_check ("ricochet", physics_words ("9 mm at 330 m/s comes to plywood at %.0f deg and leaves at", angle), KENT_WOOD ", their line", "deg", 1.5479 * angle - 4.1528,
		               rise_of (B9, 330.0, &plywood, angle, NULL), 3.6);
	physics_off ("ricochet", "9 mm at 330 m/s comes to plywood at 17 deg and leaves at", KENT_WOOD ", their line", "deg", 1.5479 * 17.0 - 4.1528, rise_of (B9, 330.0, &plywood, 17.0, NULL), 3.6, 5.0);
	/* twice their spread */
	physics_check ("ricochet", "9 mm at 296 m/s comes to floor tiles at 5 deg and leaves at", KENT_TILES, "deg", 1.96, rise_of (B9, 296.0, &tile, 5.0, NULL), 1.4);
	physics_check ("ricochet", "the same at 7 deg", KENT_TILES, "deg", 2.34, rise_of (B9, 296.0, &tile, 7.0, NULL), 1.4);
	/* a floor and a wall tile were a degree apart */
	physics_off ("ricochet", "the same at 11 deg", KENT_TILES, "deg", 0.8, rise_of (B9, 296.0, &tile, 11.0, NULL), 1.0, 1.4);
	physics_check ("ricochet", "7.62x39 comes to floor tiles at 5 deg and leaves at", KENT_TILES ", 1.0 to 1.4", "deg", 1.2, rise_of (AK, 727.0, &tile, 5.0, NULL), 1.0);
	/* a sheet bends into a ramp, which nothing here does */
	physics_off ("ricochet", "9 mm at 250 m/s comes to 1 mm of steel at 9 deg and leaves at", KENT_SHEET, "deg", 6.2, rise_of (B9, 250.0, &steel, 9.0, NULL), 3.0, 5.3);
	(void) rise_of (B9, 330.0, &plywood, 14.0, &left);
	g_test_message ("9 mm keeps %.2f of its speed on plywood at 14 degrees", left);
	g_assert_cmpfloat (left, <, 0.95);
	(void) rise_of (B9, 360.0, &water, 4.0, &left);
	g_assert_cmpfloat (left, <, 1.0);
}

static int
by_size (gconstpointer a,
         gconstpointer b)
{
	const gdouble d = *(const gdouble *) a - *(const gdouble *) b;

	return d < 0.0 ? -1 : d > 0.0;
}

/* yaw 17 cm behind the face, the middle one of 41 */
static gdouble
yaw_behind (Which        which,
            gdouble      speed,
            gdouble      twist,
            const Board *board,
            gdouble      angle)
{
	gdouble       yaws[41];
	const gdouble way[3] = { 0.0, -sin (angle / DEGREES), -cos (angle / DEGREES) };
	const gdouble up[3] = { 0.0, 1.0, 0.0 };
	guint         i;

	for (i = 0; i < 41; i++)
	{
		LrgGlanceCase about;
		LrgGlance     glance;
		LrgFlight     flight;
		LrgLoad       load;

		bullet (&load, which, speed);
		g_assert_true (lrg_glance_case_init (&about, &load, NULL, board->like, 0.0));
		about.ask = ask_board;
		about.substance = (gpointer) board;
		lrg_flight_init (&flight, &load, way, twist, 0.0, NULL, i);
		(void) lrg_flight_advance (&flight, 10.0, 500.0, LRG_FLIGHT_AIR, NULL);
		g_assert_cmpfloat (lrg_flight_get_yaw (&flight), <, 0.1);
		g_assert_true (lrg_flight_glance (&flight, &about, up, &glance, NULL));
		(void) lrg_flight_advance (&flight, 0.167, 0.0, LRG_FLIGHT_AIR, NULL);
		yaws[i] = DEGREES * lrg_flight_get_yaw (&flight);
	}
	qsort (yaws, 41, sizeof yaws[0], by_size);
	return yaws[20];
}

static void
test_turned (void)
{
	/* Their marks on paper 17 cm behind were as long as the bullet, 23 +- 3 mm: it was
	 * turned by 50 degrees or more; or round, which 15 degrees still are. */
	/* our arm is fitted to this one */
	g_assert_cmpfloat (yaw_behind (AK, 712.0, 0.24, &mahogany, 7.0), >, 50.0);
	physics_check ("ricochet", "7.62x39 off teak at 11 deg: across after 17 cm", KENT_AK ", marks as long as the bullet", "deg", 90.0, yaw_behind (AK, 712.0, 0.24, &teak, 11.0), 40.0);
	physics_check ("ricochet", "9 mm off plywood at 11 deg: across at the screen", KENT_WOOD, "deg", 90.0, yaw_behind (B9, 330.0, 0.25, &plywood, 11.0), 40.0);
	physics_off ("ricochet", "9 mm off plywood at 5 deg: still nose first", KENT_WOOD ", round holes", "deg", 0.0, yaw_behind (B9, 330.0, 0.25, &plywood, 5.0), 15.0, 35.0);
	physics_off ("ricochet", "7.62x39 off concrete at 5 deg: still nose first", KENT_AK ", round holes", "deg", 0.0, yaw_behind (AK, 712.0, 0.24, &concrete, 5.0), 15.0, 40.0);
}

/* ---- balance ---- */

static void
test_stability (void)
{
	/* 53 grain VMAX, 0.224 by 0.829 inches, one turn in 12: they print what the rule says,
	 * and that every one of five went through the paper sideways at 100 m at 1303 feet a
	 * second, and none that was faster */
	static const struct { gdouble feet, says; } rows[] = { { 1303.0, 0.734 }, { 2123.0, 0.863 }, { 2831.0, 0.950 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		const gdouble ahead[3] = { 0.0, 0.0, -1.0 };
		LrgFlight     flight;
		LrgLoad       load;

		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_POINTED, 53.0 * 6.479891e-5, 0.224 * 0.0254, rows[i].feet * 0.3048, 100e6);
		load.length = 0.829 * 0.0254;
		lrg_flight_init (&flight, &load, ahead, 12.0 * 0.0254, 0.0, NULL, 1);
		/* their air was not that of the rule by up to some 5 % */
		physics_check ("flight", physics_words ("Stability of 53 grains at %.0f m/s, 1 in 12", load.speed), "Courtney and Miller, arXiv 1410.5737, table 1 (the rule itself)", "", rows[i].says,
		               lrg_flight_get_stability (&flight, LRG_FLIGHT_AIR, NULL), 0.05 * rows[i].says);
	}
}

/* how many of 40 are across at 100 m; the air slows them as their coefficient of 0.246 says */
static guint
keyholes (gdouble stability)
{
	const gdouble ahead[3] = { 0.0, 0.0, -1.0 };
	guint         n = 0;
	guint         i;

	for (i = 0; i < 40; i++)
	{
		LrgFlight flight;
		LrgLoad   load;
		gdouble   has;
		guint     k;

		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_POINTED, 53.0 * 6.479891e-5, 0.224 * 0.0254, 600.0, 100e6);
		load.length = 0.829 * 0.0254;
		lrg_flight_init (&flight, &load, ahead, 0.3, 0.0, NULL, i);
		has = lrg_flight_get_stability (&flight, LRG_FLIGHT_AIR, NULL);
		for (k = 0; k < 3; k++)
			flight.momentum[k] *= sqrt (stability / has);
		(void) lrg_flight_advance (&flight, 100.6, 711.0, LRG_FLIGHT_AIR, NULL);
		n += lrg_flight_is_tumbling (&flight, LRG_FLIGHT_AIR, NULL) ? 1u : 0u;
	}
	return n;
}

static void
test_keyholes (void)
{
	const guint falls = keyholes (0.95);
	const guint stands = keyholes (1.094);

	physics_check ("flight", "Of ten at stability 0.95 so many go through paper sideways at 100 m", "Courtney and Miller, arXiv 1410.5737 and 1309.5039: from 0.95 to 1.05 on", "", 10.0, falls / 4.0, 1.0);
	/* 4 of 5, of another bullet; two of ten is one of five */
	physics_check ("flight", "Of ten at 0.99", "Courtney and Miller, arXiv 1410.5737: 4 of 5 of 60 grains", "", 8.0, keyholes (0.99) / 4.0, 2.0);
	physics_check ("flight", "Of ten at 1.094", "Courtney and Miller, arXiv 1410.5737, table 1", "", 0.0, stands / 4.0, 1.0);
	/* they saw 5 of 5 there: the rule is good to 5 %, they say, and we take it at its word */
	physics_off ("flight", "Of ten at 1.034", "Courtney and Miller, arXiv 1410.5737, table 1", "", 10.0, keyholes (1.034) / 4.0, 1.0, 10.0);
}

static void
test_worn (void)
{
	const gdouble ahead[3] = { 0.0, 0.0, -1.0 };
	guint         i;
	guint         across[2] = { 0, 0 };
	gdouble       slower[2] = { 0.0, 0.0 };

	/* a pistol with a good barrel, and with one that hardly turns its bullets: at 10 m */
	for (i = 0; i < 20; i++)
	{
		guint w;

		for (w = 0; w < 2; w++)
		{
			LrgFlight flight;
			LrgLoad   load;

			bullet (&load, B9, 360.0);
			lrg_flight_init (&flight, &load, ahead, 0.25, w * 0.9, NULL, i);
			g_assert_cmpfloat (lrg_flight_get_yaw (&flight), <, 1e-6);
			(void) lrg_flight_advance (&flight, 10.0, 480.0, LRG_FLIGHT_AIR, NULL);
			across[w] += lrg_flight_is_tumbling (&flight, LRG_FLIGHT_AIR, NULL) ? 1u : 0u;
			slower[w] += (360.0 - flight.load.speed) / 20.0;
		}
	}
	g_test_message ("%u and %u of 20 tumble at 10 m; they lost %.1f and %.1f m/s", across[0], across[1], slower[0], slower[1]);
	g_assert_cmpuint (across[0], ==, 0);
	g_assert_cmpuint (across[1], >=, 18);
	g_assert_cmpfloat (slower[1], >, 1.5 * slower[0]);
}

/* What flies nose first is slowed as ever, to the last bits; the top keeps its spin and,
 * without air, its angular momentum. */
static void
test_top (void)
{
	const gdouble ahead[3] = { 0.6, 0.0, -0.8 };
	LrgFlight     flight;
	LrgFlight     before;
	LrgLoad       load;
	gdouble       time;
	guint         i;
	gdouble       most = 0.0;

	bullet (&load, B308, 800.0);
	lrg_flight_init (&flight, &load, ahead, 0.305, 0.0, NULL, 5);
	time = lrg_flight_advance (&flight, 300.0, 1300.0, LRG_FLIGHT_AIR, NULL);
	g_assert_cmpfloat_with_epsilon (flight.load.speed, 800.0 * exp (-300.0 / 1300.0), 0.3);
	g_assert_cmpfloat_with_epsilon (time, 1300.0 / 800.0 * expm1 (300.0 / 1300.0), 1e-3);
	g_assert_cmpfloat (lrg_flight_get_stability (&flight, LRG_FLIGHT_AIR, NULL), >, 1.5);

	/* turned a lot, in empty space */
	{
		const gdouble push[3] = { 0.0, 0.5, 0.0 };
		gdouble       arm[3];

		for (i = 0; i < 3; i++)
			arm[i] = 0.01 * flight.axis[i];
		lrg_flight_push (&flight, push, arm);
	}
	before = flight;
	for (i = 0; i < 200; i++)
	{
		(void) lrg_flight_advance (&flight, 0.05, 0.0, 0.0, NULL);
		most = MAX (most, lrg_flight_get_yaw (&flight));
	}
	g_assert_cmpfloat_with_epsilon (lrg_flight_get_spin (&flight), lrg_flight_get_spin (&before), 1e-6 * lrg_flight_get_spin (&before));
	g_assert_cmpfloat_with_epsilon (lrg_flight_get_turning (&flight), lrg_flight_get_turning (&before), 1e-6 * lrg_flight_get_turning (&before));
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat_with_epsilon (flight.momentum[i], before.momentum[i], 1e-9);
	g_assert_cmpfloat (most, >, 0.3);
	g_assert_cmpfloat (lrg_flight_get_shown (&flight), >=, 0.99 * 0.25 * G_PI * load.diameter * load.diameter);
	{
		/* in steps or at once: the small swing is worked out exactly */
		LrgFlight a;
		LrgFlight b;

		lrg_flight_init (&a, &load, ahead, 0.305, 0.0, NULL, 9);
		b = a;
		(void) lrg_flight_advance (&a, 2.0, 0.0, LRG_FLIGHT_AIR, NULL);
		for (i = 0; i < 8; i++)
			(void) lrg_flight_advance (&b, 0.25, 0.0, LRG_FLIGHT_AIR, NULL);
		for (i = 0; i < 3; i++)
			g_assert_cmpfloat_with_epsilon (a.axis[i], b.axis[i], 1e-5);
	}
	{
		LrgLoad seen;

		lrg_flight_make_load (&flight, &seen);
		g_assert_cmpfloat (seen.yaw, ==, lrg_flight_get_yaw (&flight));
		g_assert_cmpfloat (seen.axis[1], ==, flight.axis[1]);
	}
}

/* ---- through things ---- */

/* degrees its way is turned by, in the mean of 200, and what it is turned by afterwards */
static gdouble
deflection (Which        which,
            gdouble      speed,
            gdouble      twist,
            const gchar *made,
            gdouble      thickness,
            gdouble      density,
            gdouble     *yaw)
{
	const gdouble ahead[3] = { 0.0, 0.0, -1.0 };
	const gdouble back[3] = { 0.0, 0.0, 1.0 };
	gdouble       sum = 0.0;
	gdouble       turned = 0.0;
	guint         i;

	for (i = 0; i < 200; i++)
	{
		LrgFlightMeeting meeting;
		LrgFlight        flight;
		LrgLoad          load;

		bullet (&load, which, speed);
		lrg_flight_init (&flight, &load, ahead, twist, 0.0, NULL, i);
		(void) lrg_flight_advance (&flight, 1.0, 400.0, LRG_FLIGHT_AIR, NULL);
		memset (&meeting, 0, sizeof meeting);
		memcpy (meeting.normal, back, sizeof back);
		meeting.path = thickness;
		meeting.density = density;
		meeting.speed_in = flight.load.speed;
		if (made != NULL)
		{
			g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (1.0, 1.0, TRUE);
			g_autoptr(GArray)          marks = NULL;

			lrg_failure_panel_add_layer (panel, (LrgSubstanceAskFunc) lrg_substance_ask, lrg_substance_library_get (lrg_substance_library_get_default (), made, NULL), thickness, 0.0);
			marks = lrg_failure_panel_strike (panel, &flight.load);
			g_assert_true (g_array_index (marks, LrgFailureMark, 0).through);
			meeting.speed_out = g_array_index (marks, LrgFailureMark, 0).speed_out;
		}
		else
		{
			LrgLoad through = flight.load;

			(void) lrg_load_go_through_tissue (&through, NULL, LRG_TISSUE_MUSCLE, thickness, NULL);
			meeting.speed_out = through.speed;
		}
		lrg_flight_disturb (&flight, &meeting, NULL);
		sum += acos (CLAMP (-flight.way[2], -1.0, 1.0)) / 200.0;
		(void) lrg_flight_advance (&flight, 5.0, 400.0, LRG_FLIGHT_AIR, NULL);
		turned += lrg_flight_get_yaw (&flight) / 200.0;
	}
	if (yaw != NULL)
		*yaw = DEGREES * turned;
	return DEGREES * sum;
}

static void
test_through (void)
{
	gdouble yaw;
	gdouble one;

	/* the two the constants "scatter" and "lift" are fitted to */
	one = deflection (B32, 290.0, 0.25, "chipboard", 0.018, 680.0, &yaw);
	g_test_message (".32 behind 18 mm of particle board: %.2f degrees off its way, turned by %.0f after 5 m", one, yaw);
	g_assert_cmpfloat_with_epsilon (one, 0.90, 0.15);
	one = deflection (B9, 360.0, 0.25, NULL, 0.23, 1060.0, &yaw);
	g_test_message ("9 mm behind 23 cm of gelatine: %.2f degrees, turned by %.0f after 5 m", one, yaw);
	g_assert_cmpfloat_with_epsilon (one, 6.5, 1.0);
	/* "less than 1 degree" */
	physics_check ("flight", "7.62x39 behind 7.5 cm of gelatine: off its way", "Kerkhoff et al. 2018, Forensic Sci. Int. 291, 199 (abstract): less than 1", "deg", 0.5,
	               deflection (AK, 715.0, 0.24, NULL, 0.075, 1060.0, NULL), 0.5);
	physics_check ("flight", "5.56 behind 7.5 cm of gelatine", "the same", "deg", 0.5, deflection (B556, 930.0, 0.178, NULL, 0.075, 1060.0, NULL), 0.5);
	/* longer ways: "much larger" */
	g_assert_cmpfloat (deflection (AK, 715.0, 0.24, NULL, 0.225, 1060.0, NULL), >, 3.0);
	one = deflection (B9, 360.0, 0.25, "mild-steel", 0.001, 7850.0, &yaw);
	g_test_message ("9 mm behind 1 mm of steel: %.2f degrees, turned by %.0f after 5 m", one, yaw);
	one = deflection (B556, 930.0, 0.178, "pine", 0.01, 450.0, &yaw);
	g_test_message ("5.56 behind a twig of 1 cm: %.2f degrees, turned by %.0f after 5 m", one, yaw);
}

/* Without a flight one is told so, once, and of the function that was called. */
static void
test_no_flight (void)
{
	if (g_test_subprocess ())
	{
		g_log_set_always_fatal (G_LOG_FATAL_MASK);
		g_assert_false (lrg_flight_is_tumbling (NULL, 1.2, NULL));
		return;
	}
	g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed ();
	g_test_trap_assert_stderr ("*lrg_flight_is_tumbling*self != NULL*");
	g_test_trap_assert_stderr_unmatched ("*lrg_flight_get_yaw*");
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ballistics/wood", test_wood);
	g_test_add_func ("/ballistics/hard", test_hard);
	g_test_add_func ("/ballistics/sheet", test_sheet);
	g_test_add_func ("/ballistics/soft", test_soft);
	g_test_add_func ("/ballistics/no-flight", test_no_flight);
	g_test_add_func ("/ballistics/rise", test_rise);
	g_test_add_func ("/ballistics/turned", test_turned);
	g_test_add_func ("/ballistics/stability", test_stability);
	g_test_add_func ("/ballistics/keyholes", test_keyholes);
	g_test_add_func ("/ballistics/worn", test_worn);
	g_test_add_func ("/ballistics/top", test_top);
	g_test_add_func ("/ballistics/through", test_through);
	return g_test_run ();
}
