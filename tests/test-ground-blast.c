/* test-ground-blast.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Craters beside measured ones, where the soil goes, and the state of what flies.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>
#include "lrg-physics-check.h"

#define FOOT  (0.3048)
#define POUND (0.45359237)
#define INCH  (0.0254)

typedef struct
{
	guint   n;
	guint   soils[4];
	gdouble thickness[4];
	gdouble slope;
} Place;

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const Place *place = user_data;
	guint        i;

	out->surface = place->slope * x;
	out->n_layers = place->n;
	for (i = 0; i < place->n; i++)
	{
		out->soils[i] = place->soils[i];
		out->thickness[i] = place->thickness[i];
	}
}

static LrgGround *
make (gdouble  cell,
      Place   *place)
{
	LrgGround *ground = lrg_ground_new (cell);
	guint      i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil soil;

		lrg_ground_soil_init (&soil, i);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
	}
	lrg_ground_set_cover_func (ground, cover, place, NULL);
	return ground;
}

static GBytes *
state_of (gpointer what)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (what), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (gpointer   what,
      GBytes    *bytes,
      GError   **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (what), buffer, error);
}

/* The books of the ground are right, and with what flies and is gone there is as much as by
 * nature: of all together, and of each soil where there is only one: of several, some is mixed
 * into another for want of a layer. */
static void
check_mass (LrgGroundEjecta *ejecta)
{
	LrgGround *ground = lrg_ground_ejecta_get_ground (ejecta);
	gdouble    now = 0.0;
	gdouble    was = 0.0;
	gboolean   mixes = FALSE;
	guint      kinds = 0;
	guint      i;

	g_assert_true (lrg_ground_balances (ground));
	for (i = 0; i < lrg_ground_get_n_soils (ground); i++)
	{
		LrgGroundLedger books;

		g_assert_true (lrg_ground_get_ledger (ground, i, &books));
		kinds += books.natural > 0.0 ? 1u : 0u;
	}
	mixes = kinds > 1u;
	for (i = 0; i < lrg_ground_get_n_soils (ground); i++)
	{
		LrgGroundLedger books;
		gdouble         gone;
		gdouble         flies = lrg_ground_ejecta_get_mass (ejecta, i, &gone);

		g_assert_true (lrg_ground_get_ledger (ground, i, &books));
		now += books.present + flies + gone;
		was += books.natural;
		/* a tenth of a milligram: only the sum of doubles is not whole */
		if (!mixes)
			g_assert_cmpfloat_with_epsilon (books.present + flies + gone, books.natural, 1e-7 + 1e-15 * books.natural);
	}
	g_assert_cmpfloat_with_epsilon (now, was, 1e-7 + 1e-14 * was);
}

static void
land (LrgGroundEjecta *ejecta)
{
	guint i;

	for (i = 0; i < 20000u && lrg_ground_ejecta_step (ejecta, 1.0 / 60.0); i++)
		;
	g_assert_cmpuint (i, <, 20000u);
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (ejecta), ==, 0);
}

/* Dry desert alluvium: cobbles, gravel and sand, 95 lb/ft3 */
static void
make_alluvium (LrgGroundSoil *soil)
{
	lrg_ground_soil_init (soil, LRG_GROUND_SOIL_GRAVEL);
	soil->density = 1520.0;
	soil->loose = 1400.0;
	soil->angle = 37.0 * G_PI / 180.0;
}

static void
test_measured (void)
{
	/* Carlson, OSTI 4595828, table A.5: 256 lb of TNT in desert alluvium; depth of burst,
	 * radius and depth in ft, volume in ft3; means where there are several */
	static const struct { gdouble at; gdouble radius; gdouble volume; } shots[] = {
		{ -0.83, 4.05, 37.0 }, { 0.0, 7.75, 186.0 }, { 0.83, 8.63, 306.0 }, { 1.65, 9.30, 437.0 }, { 3.17, 9.63, 627.0 },
		{ 4.76, 11.05, 961.0 }, { 6.35, 11.96, 1221.0 }, { 9.53, 14.63, 2038.0 }, { 12.8, 14.09, 1661.0 }, { 16.1, 11.56, 599.0 },
		{ 19.2, 8.31, 182.0 },
	};
	/* the same, table A.8: 20 tons */
	static const struct { gdouble at; gdouble radius; gdouble volume; } tons[] = {
		{ 5.13, 39.0, 35000.0 }, { 17.1, 50.5, 83600.0 }, { 34.2, 58.6, 144600.0 }, { 80.0, 57.0, 49100.0 },
	};
	LrgGroundCrater crater;
	LrgGroundSoil   soil;
	guint           i;

	make_alluvium (&soil);
	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		g_assert_true (lrg_ground_soil_expect_crater (&soil, 256.0 * POUND, shots[i].at * FOOT, &crater));
		g_test_message ("256 lb at %5.2f ft: radius %.2f of %.2f m, volume %.2f of %.2f m3", shots[i].at, crater.radius, shots[i].radius * FOOT,
		                crater.volume, shots[i].volume * FOOT * FOOT * FOOT);
		g_assert_cmpfloat (fabs (crater.radius / (shots[i].radius * FOOT) - 1.0), <, 0.2);
		g_assert_cmpfloat (crater.volume / (shots[i].volume * FOOT * FOOT * FOOT), >, 1.0 / 1.6);
		g_assert_cmpfloat (crater.volume / (shots[i].volume * FOOT * FOOT * FOOT), <, 1.6);
		if (i % 2 == 1)
			physics_check ("craters", physics_words ("Radius, 116 kg of TNT %.2f m deep", shots[i].at * FOOT), "Carlson, OSTI 4595828, table A.5, measured", "m",
			               shots[i].radius * FOOT, crater.radius, 0.2 * shots[i].radius * FOOT);
	}
	for (i = 0; i < G_N_ELEMENTS (tons); i++)
	{
		g_assert_true (lrg_ground_soil_expect_crater (&soil, 40000.0 * POUND, tons[i].at * FOOT, &crater));
		g_test_message ("20 tons at %5.2f ft: radius %.2f of %.2f m, volume %.0f of %.0f m3", tons[i].at, crater.radius, tons[i].radius * FOOT,
		                crater.volume, tons[i].volume * FOOT * FOOT * FOOT);
		g_assert_cmpfloat (fabs (crater.radius / (tons[i].radius * FOOT) - 1.0), <, 0.25);
		physics_check ("craters", physics_words ("Radius, 18 t of TNT %.1f m deep", tons[i].at * FOOT), "Carlson, OSTI 4595828, table A.8, measured", "m",
		               tons[i].radius * FOOT, crater.radius, 0.25 * tons[i].radius * FOOT);
		/* the last one lies where the curve falls steeply */
		g_assert_cmpfloat (crater.volume / (tons[i].volume * FOOT * FOOT * FOOT), >, 0.5);
		g_assert_cmpfloat (crater.volume / (tons[i].volume * FOOT * FOOT * FOOT), <, 2.0);
	}
}

static void
test_soils (void)
{
	/* Cooper 1976, OSTI 6696719, figure 7 and table 1: ft3 a short ton at the surface.  Dry
	 * soil goes from 600 to 1800, wet soil from 2000 to 10000 (wet clay) */
	static const struct { LrgGroundSoilKind kind; gdouble low; gdouble high; } known[] = {
		{ LRG_GROUND_SOIL_SAND, 1300.0, 1700.0 }, { LRG_GROUND_SOIL_GRAVEL, 600.0, 1800.0 }, { LRG_GROUND_SOIL_LOAM, 1500.0, 4000.0 },
		{ LRG_GROUND_SOIL_CLAY, 2000.0, 8000.0 }, { LRG_GROUND_SOIL_MUD, 8000.0, 11000.0 },
	};
	/* Fuchs, Effects of Explosives on Snow, SIPRE Special Report 23, 1957, table II: 1 lb of TNT; depth, diameter, depth of
	 * the crater, in inches */
	static const struct { gdouble at; gdouble wide; gdouble deep; } snow[] = {
		{ 0.0, 70.0, 22.0 }, { 21.0, 78.0, 21.0 }, { 25.0, 75.0, 23.0 }, { 40.0, 61.0, 15.0 },
	};
	LrgGroundCrater crater;
	LrgGroundSoil   soil;
	guint           i;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
	{
		gdouble feet;

		lrg_ground_soil_init (&soil, known[i].kind);
		g_assert_true (lrg_ground_soil_expect_crater (&soil, 10.0, 0.0, &crater));
		feet = crater.volume / 10.0 * 907.18474 / (FOOT * FOOT * FOOT);
		g_test_message ("soil %u: %.0f ft3 a ton, %.2f m wide for 1 kg", known[i].kind, feet, 2.0 * crater.radius / cbrt (10.0));
		g_assert_cmpfloat (feet, >, known[i].low);
		g_assert_cmpfloat (feet, <, known[i].high);
		if (known[i].kind <= LRG_GROUND_SOIL_LOAM)
			/* Kinney and Graham: 0.8 m W^(1/3) wide, about 200 accidents, 30 % either way */
			g_assert_cmpfloat (fabs (2.0 * crater.radius / cbrt (10.0) / 0.8 - 1.0), <, 0.3);
		/* a round bowl */
		g_assert_cmpfloat_with_epsilon (crater.volume, 0.5 * G_PI * crater.radius * crater.radius * crater.depth, 1e-9);
	}
	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_SNOW);
	for (i = 0; i < G_N_ELEMENTS (snow); i++)
	{
		g_assert_true (lrg_ground_soil_expect_crater (&soil, POUND, snow[i].at * INCH, &crater));
		g_test_message ("snow, 1 lb at %2.0f in: %.2f of %.2f m wide, %.2f of %.2f m deep", snow[i].at, 2.0 * crater.radius, snow[i].wide * INCH,
		                crater.depth, snow[i].deep * INCH);
		g_assert_cmpfloat (fabs (2.0 * crater.radius / (snow[i].wide * INCH) - 1.0), <, 0.35);
		physics_check ("craters", physics_words ("Width in snow, 0.45 kg of TNT %.2f m deep", snow[i].at * INCH), "Fuchs 1957, table II, measured", "m",
		               snow[i].wide * INCH, 2.0 * crater.radius, 0.35 * snow[i].wide * INCH);
		g_assert_cmpfloat (fabs (crater.depth / (snow[i].deep * INCH) - 1.0), <, 0.5);
	}
	/* frozen ground: what holds together gives less */
	{
		LrgGroundCrater soft;

		lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_CLAY);
		lrg_ground_soil_expect_crater (&soil, 10.0, 0.0, &soft);
		soil.cohesion = 5e6;
		lrg_ground_soil_expect_crater (&soil, 10.0, 0.0, &crater);
		g_assert_cmpfloat (crater.volume, <, 0.2 * soft.volume);
	}
}

static void
test_order (void)
{
	LrgGroundCrater crater;
	LrgGroundSoil   soil;
	gdouble         last = 0.0;
	gdouble         best = 0.0;
	gdouble         where = 0.0;
	gdouble         z;
	guint           i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		lrg_ground_soil_init (&soil, i);
		last = 0.0;
		/* the lower the more, from the air down into the ground, without a jump */
		for (z = -0.5; z <= 0.5; z += 0.002)
		{
			lrg_ground_soil_expect_crater (&soil, 1.0, z, &crater);
			g_assert_cmpfloat (crater.volume, >=, last * (1.0 - 1e-9));
			last = crater.volume;
		}
		g_assert_false (lrg_ground_soil_expect_crater (&soil, 1.0, -0.5, &crater));
		g_assert_cmpfloat (crater.radius, ==, 0.0);
		/* too deep: only a mound, and then nothing */
		g_assert_true (lrg_ground_soil_expect_crater (&soil, 1.0, 1.9, &crater));
		g_assert_cmpfloat (crater.volume, ==, 0.0);
		g_assert_cmpfloat (crater.mound, >, 0.0);
		g_assert_false (lrg_ground_soil_expect_crater (&soil, 1.0, 3.0, &crater));
	}
	/* the best depth, by volume: 0.96 ft/lb^(1/3), 0.38 m/kg^(1/3), in playa and about 0.65 in
	 * alluvium (Carlson) */
	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_SAND);
	for (z = 0.0; z < 2.0; z += 0.01)
	{
		lrg_ground_soil_expect_crater (&soil, 1.0, z, &crater);
		if (crater.volume > best)
		{
			best = crater.volume;
			where = z;
		}
	}
	g_assert_cmpfloat (where, >, 0.35);
	g_assert_cmpfloat (where, <, 0.8);
	/* the cube root: eight times the charge, twice as deep, twice as wide */
	{
		LrgGroundCrater twice;

		lrg_ground_soil_expect_crater (&soil, 1.0, 0.3, &crater);
		lrg_ground_soil_expect_crater (&soil, 8.0, 0.6, &twice);
		g_assert_cmpfloat_with_epsilon (twice.radius, 2.0 * crater.radius, 1e-9);
	}
	/* large ones less: by about the power 0.31 */
	{
		LrgGroundCrater large;

		lrg_ground_soil_expect_crater (&soil, 1000.0, 0.0, &crater);
		lrg_ground_soil_expect_crater (&soil, 100000.0, 0.0, &large);
		g_assert_cmpfloat_with_epsilon (log (large.radius / crater.radius) / log (100.0), 0.94 / 3.0, 1e-6);
	}
}

static void
test_crater (void)
{
	guint kind;

	for (kind = LRG_GROUND_SOIL_SAND; kind <= LRG_GROUND_SOIL_SNOW; kind++)
	{
		Place place = { 1, { kind }, { 8.0 }, 0.0 };
		g_autoptr(LrgGround)       ground = make (0.1, &place);
		g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
		LrgGroundBlast  blast = { { 0.03, -0.3, 0.02 }, 5.0, 11 };
		LrgGroundCrater hope;
		LrgGroundCrater crater;
		gdouble         sum = 0.0;
		gdouble         high = 0.0;
		gdouble         near = 0.0;
		gdouble         all = 0.0;
		guint           i;

		g_assert_true (lrg_ground_expect_crater (ground, &blast, &hope));
		g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
		g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
		g_assert_cmpfloat_with_epsilon (crater.radius, hope.radius, 1e-9);
		g_assert_cmpfloat (fabs (crater.volume / hope.volume - 1.0), <, 0.01);
		g_assert_cmpfloat (fabs (crater.depth / hope.depth - 1.0), <, 0.1);
		g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), -crater.depth, 0.01);
		g_assert_cmpfloat (crater.thrown, >, 0.0);
		g_assert_cmpfloat (crater.thrown, <, 0.75 * crater.volume * 2000.0);
		g_assert_cmpfloat (crater.dust, <, 0.16 * crater.thrown);
		g_assert_cmpfloat_with_epsilon (crater.masses[kind], crater.thrown, 1e-9);
		g_assert_cmpuint (crater.clods, ==, lrg_ground_ejecta_get_n_clods (ejecta));
		g_assert_cmpuint (crater.clods, >, 15);
		check_mass (ejecta);
		for (i = 0; i < crater.clods; i++)
		{
			LrgGroundClod clod;

			g_assert_true (lrg_ground_ejecta_get_clod (ejecta, i, &clod));
			g_assert_cmpuint (clod.soil, ==, kind);
			g_assert_cmpfloat (clod.radius, >, 0.0);
			g_assert_cmpfloat (clod.velocity[1], >, 0.0);
			sum += clod.mass;
		}
		g_assert_cmpfloat_with_epsilon (sum, crater.thrown, 1e-6);
		/* a lip right outside */
		for (i = 0; i < 16u; i++)
			high = MAX (high, lrg_ground_get_height (ground, 1.15 * crater.radius * cos (i * G_PI / 8.0), 1.15 * crater.radius * sin (i * G_PI / 8.0)));
		g_assert_cmpfloat (high, >, 0.01);
		g_assert_cmpfloat (high, <, 0.5 * crater.depth);
		/* half of what flies comes down within two radii, 80 % within 5.5 (Carlson and Jones) */
		while (lrg_ground_ejecta_get_n_clods (ejecta) > 0)
		{
			LrgGroundLedger  before;
			LrgGroundLedger  after;
			g_autofree LrgGroundClod *was = g_new (LrgGroundClod, LRG_GROUND_CLODS);
			const guint      n = lrg_ground_ejecta_get_n_clods (ejecta);

			for (i = 0; i < n; i++)
				(void) lrg_ground_ejecta_get_clod (ejecta, i, &was[i]);
			(void) lrg_ground_get_ledger (ground, kind, &before);
			(void) lrg_ground_ejecta_step (ejecta, 1.0 / 60.0);
			(void) lrg_ground_get_ledger (ground, kind, &after);
			all += after.added - before.added;
			for (i = 0; i < n; i++)
			{
				LrgGroundClod now;
				gdouble       still = 0.0;
				guint         k;

				for (k = 0; k < lrg_ground_ejecta_get_n_clods (ejecta); k++)
				{
					(void) lrg_ground_ejecta_get_clod (ejecta, k, &now);
					if (now.mass == was[i].mass && now.velocity[0] == was[i].velocity[0])
						still = 1.0;
				}
				if (still == 0.0 && hypot (was[i].at[0], was[i].at[2]) < 2.0 * crater.radius)
					near += was[i].mass;
			}
		}
		g_test_message ("soil %u: %.2f m wide, %.2f m deep, lip %.2f m, %.0f kg up in %u, %.0f %% within 2 radii", kind, 2.0 * crater.radius, crater.depth, high,
		                crater.thrown, crater.clods, 100.0 * near / all);
		g_assert_cmpfloat (near / all, >, 0.35);
		g_assert_cmpfloat (near / all, <, 0.7);
		check_mass (ejecta);
		sum = 0.0;
		for (i = 0; i < 16u; i++)
			sum += lrg_ground_get_height (ground, 1.15 * crater.radius * cos (i * G_PI / 8.0), 1.15 * crater.radius * sin (i * G_PI / 8.0)) / 16.0;
		g_test_message ("   lip when all is down: %.2f m, %.2f of the depth; middle at %.2f m", sum, sum / crater.depth, lrg_ground_get_height (ground, 0.0, 0.0));
		/* Glasstone and Dolan, 6.71: a quarter of the depth */
		g_assert_cmpfloat (sum / crater.depth, >, 0.15);
		g_assert_cmpfloat (sum / crater.depth, <, 0.35);
	}
}

static void
test_layers (void)
{
	Place place = { 3, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_SAND, LRG_GROUND_SOIL_SNOW }, { 0.3, 0.2, 0.1 }, 0.0 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	const LrgGroundBlast small = { { 0.0, 0.0, 0.0 }, 0.02, 1 };
	const LrgGroundBlast large = { { 8.0, -0.4, 0.0 }, 20.0, 1 };
	const LrgGroundBlast below = { { -8.0, -30.0, 0.0 }, 5.0, 1 };
	LrgGroundCrater crater;
	LrgGroundLayer  layers[LRG_GROUND_LAYERS];

	/* a small one stays in the snow and the sand */
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &small, &crater));
	g_assert_cmpfloat (crater.masses[LRG_GROUND_SOIL_SNOW], >, 0.0);
	g_assert_cmpfloat (crater.masses[LRG_GROUND_SOIL_CLAY], ==, 0.0);
	/* a large one goes to the floor and no further */
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &large, &crater));
	g_assert_cmpfloat (crater.masses[LRG_GROUND_SOIL_SNOW], >, 0.0);
	g_assert_cmpfloat (crater.masses[LRG_GROUND_SOIL_SAND], >, 0.0);
	g_assert_cmpfloat (crater.masses[LRG_GROUND_SOIL_CLAY], >, 0.0);
	g_assert_cmpfloat_with_epsilon (crater.depth, 0.6, 1e-3);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 8.0, 0.0, layers), ==, 0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 8.0, 0.0), -0.6, 1e-3);
	/* one below the floor counts as lying on it */
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &below, &crater));
	g_assert_cmpfloat_with_epsilon (crater.buried, 0.6, 1e-3);
	check_mass (ejecta);
	land (ejecta);
	check_mass (ejecta);
}

static void
test_again (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_LOAM }, { 1.0 }, 0.05 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	LrgGroundBlast  blast = { { 0.0, 0.0, 0.0 }, 3.0, 5 };
	LrgGroundCrater crater;
	gdouble         last = 0.0;
	guint           i;

	/* in the same hole, each on its bottom: deeper until the floor */
	for (i = 0; i < 12u; i++)
	{
		gdouble now;

		blast.at[1] = lrg_ground_get_height (ground, 0.0, 0.0);
		if (!lrg_ground_ejecta_fire (ejecta, &blast, &crater))
			break;
		now = lrg_ground_get_height (ground, 0.0, 0.0);
		if (i < 2u)
			g_assert_cmpfloat (now, <, last - 0.05);
		g_assert_cmpfloat (now, >=, -1.001);
		last = now;
		check_mass (ejecta);
	}
	/* beside each other */
	for (i = 0; i < 8u; i++)
	{
		blast.at[0] = 6.0 + 0.5 * i;
		blast.at[1] = lrg_ground_get_height (ground, blast.at[0], 0.0);
		(void) lrg_ground_ejecta_fire (ejecta, &blast, NULL);
	}
	check_mass (ejecta);
	land (ejecta);
	for (i = 0; i < 2000u && lrg_ground_step (ground, 1.0 / 60.0); i++)
		;
	check_mass (ejecta);
}

static void
test_mound (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_LOAM }, { 6.0 }, 0.0 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	const LrgGroundBlast blast = { { 0.0, -2.0, 0.0 }, 1.0, 5 };
	const LrgGroundBlast deeper = { { 20.0, -4.0, 0.0 }, 1.0, 5 };
	LrgGroundCrater hope;
	LrgGroundCrater crater;

	g_assert_true (lrg_ground_expect_crater (ground, &blast, &hope));
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
	g_assert_cmpfloat (crater.radius, ==, 0.0);
	g_assert_cmpfloat (crater.thrown, ==, 0.0);
	g_assert_cmpfloat (crater.mound, >, 0.05);
	g_assert_cmpfloat (fabs (crater.mound / hope.mound - 1.0), <, 0.05);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), crater.mound, 1e-3);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, crater.mound_radius + 0.2, 0.0), 0.0, 1e-6);
	/* a second one finds it loose already */
	g_assert_cmpfloat (lrg_ground_get_height (ground, 0.0, 0.0), >, 0.0);
	check_mass (ejecta);
	g_assert_false (lrg_ground_ejecta_fire (ejecta, &deeper, &crater));
}

static void
test_nothing (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_SAND }, { 1.0 }, 0.0 };
	Place hard = { 0, { 0 }, { 0.0 }, 0.0 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGround)       rock = make (0.1, &hard);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	g_autoptr(LrgGroundEjecta) above = lrg_ground_ejecta_new (rock);
	static const gdouble wrong[][4] = {
		{ NAN, 0.0, 0.0, 1.0 }, { 0.0, NAN, 0.0, 1.0 }, { 0.0, 0.0, INFINITY, 1.0 }, { 0.0, 0.0, 0.0, NAN }, { 0.0, 0.0, 0.0, 0.0 },
		{ 0.0, 0.0, 0.0, -1.0 }, { 0.0, 0.0, 0.0, 1e6 }, { 0.0, -INFINITY, 0.0, 1.0 }, { 1e7, 0.0, 0.0, 1.0 }, { 0.0, 2.0, 0.0, 1.0 },
	};
	LrgGroundCrater crater;
	LrgGroundClod   clod;
	LrgGroundSoil   soil;
	gdouble         gone;
	guint           i;

	g_assert_true (lrg_ground_ejecta_get_ground (ejecta) == ground);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		const LrgGroundBlast blast = { { wrong[i][0], wrong[i][1], wrong[i][2] }, wrong[i][3], 0 };

		memset (&crater, 0xff, sizeof crater);
		g_assert_false (lrg_ground_expect_crater (ground, &blast, &crater));
		g_assert_cmpfloat (crater.radius, ==, 0.0);
		g_assert_false (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
		g_assert_cmpfloat (crater.thrown, ==, 0.0);
	}
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	/* hard ground */
	{
		const LrgGroundBlast blast = { { 0.0, 0.0, 0.0 }, 10.0, 0 };

		g_assert_false (lrg_ground_expect_crater (rock, &blast, &crater));
		g_assert_false (lrg_ground_ejecta_fire (above, &blast, &crater));
		g_assert_cmpfloat (crater.volume, ==, 0.0);
		g_assert_cmpuint (lrg_ground_get_n_tiles (rock), ==, 0);
	}
	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_SAND);
	soil.density = NAN;
	g_assert_false (lrg_ground_soil_expect_crater (&soil, 1.0, 0.0, &crater));
	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_SAND);
	g_assert_false (lrg_ground_soil_expect_crater (&soil, 1.0, NAN, &crater));
	g_assert_false (lrg_ground_ejecta_step (ejecta, 1.0));
	g_assert_false (lrg_ground_ejecta_get_clod (ejecta, 0, &clod));
	g_assert_cmpfloat (lrg_ground_ejecta_get_mass (ejecta, 99, &gone), ==, 0.0);
	g_assert_cmpfloat (gone, ==, 0.0);
}

/* Without gravity nothing comes down by itself, and what is taken away is written down. */
static void
test_clear (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_SAND }, { 1.0 }, 0.0 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	const LrgGroundBlast blast = { { 0.0, 0.0, 0.0 }, 1.0, 3 };
	const LrgGroundBlast edge = { { 1e6, 0.0, 0.0 }, 50.0, 3 };
	LrgGroundCrater crater;
	gdouble         gone;

	lrg_ground_set_gravity (ground, 0.0);
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
	g_assert_true (lrg_ground_ejecta_step (ejecta, 1.0));
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (ejecta), ==, crater.clods);
	g_assert_true (lrg_ground_ejecta_step (ejecta, 0.0));
	g_assert_true (lrg_ground_ejecta_step (ejecta, NAN));
	/* but not for ever */
	land (ejecta);
	check_mass (ejecta);
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
	lrg_ground_ejecta_clear (ejecta);
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (ejecta), ==, 0);
	g_assert_cmpfloat (lrg_ground_ejecta_get_mass (ejecta, LRG_GROUND_SOIL_SAND, &gone), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (gone, crater.thrown, 1e-6);
	check_mass (ejecta);
	/* over the edge of the known */
	lrg_ground_set_gravity (ground, 9.80665);
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &edge, &crater));
	land (ejecta);
	(void) lrg_ground_ejecta_get_mass (ejecta, LRG_GROUND_SOIL_SAND, &gone);
	g_assert_cmpfloat (gone, >, 100.0);
	check_mass (ejecta);
}

static void
test_caps (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_MUD }, { 30.0 }, 0.0 };
	g_autoptr(LrgGround)       ground = make (0.05, &place);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	LrgGroundBlast  blast = { { 0.0, 0.0, 0.0 }, 10.0, 3 };
	LrgGroundCrater crater;
	guint           i;

	for (i = 0; i < 6u; i++)
	{
		blast.at[0] = 12.0 * i;
		g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
		g_assert_cmpuint (crater.clods, <=, 192);
		g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (ejecta), <=, LRG_GROUND_CLODS);
		check_mass (ejecta);
	}
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (ejecta), ==, LRG_GROUND_CLODS);
	g_assert_cmpuint (crater.clods, ==, 0);
	/* a crater that would be too large for the cell */
	lrg_ground_ejecta_clear (ejecta);
	blast.at[0] = -100.0;
	blast.at[1] = -10.0;
	blast.charge = 1e5;
	g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
	g_assert_cmpfloat_with_epsilon (crater.radius, 256.0 * 0.05, 1e-9);
	check_mass (ejecta);
}

/* A blast anywhere, and some time */
static void
anything (LrgGroundEjecta *ejecta,
          GRand           *random)
{
	LrgGround      *ground = lrg_ground_ejecta_get_ground (ejecta);
	LrgGroundBlast  blast;
	guint           i;

	blast.at[0] = g_rand_double_range (random, -8.0, 8.0);
	blast.at[2] = g_rand_double_range (random, -8.0, 8.0);
	blast.charge = pow (10.0, g_rand_double_range (random, -2.5, 1.0));
	blast.at[1] = lrg_ground_get_height (ground, blast.at[0], blast.at[2]) + cbrt (blast.charge) * g_rand_double_range (random, -2.0, 0.15);
	blast.seed = g_rand_int (random);
	(void) lrg_ground_ejecta_fire (ejecta, &blast, NULL);
	for (i = g_rand_int_range (random, 0, 12); i > 0; i--)
	{
		(void) lrg_ground_ejecta_step (ejecta, 1.0 / 60.0);
		/* sliding is what takes the time here */
		if (i % 6u == 1u)
			(void) lrg_ground_step (ground, 1.0 / 60.0);
	}
}

static void
test_mass (void)
{
	Place place = { 4, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_MUD, LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SNOW }, { 0.8, 0.5, 0.6, 0.3 }, 0.1 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGround)       twin = make (0.1, &place);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	g_autoptr(LrgGroundEjecta) other = lrg_ground_ejecta_new (twin);
	g_autoptr(GRand)  random = g_rand_new_with_seed (47);
	g_autoptr(GRand)  again = g_rand_new_with_seed (47);
	g_autoptr(GBytes) one = NULL;
	g_autoptr(GBytes) two = NULL;
	/* valgrind is slow */
	const guint n = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 201u : 1000u;
	guint i;

	for (i = 0; i < n; i++)
	{
		anything (ejecta, random);
		if (i < 200u)
			anything (other, again);
		if (i == 199u)
		{
			/* the same again is the same to the last bit */
			one = state_of (ground);
			two = state_of (twin);
			g_assert_true (g_bytes_equal (one, two));
			g_clear_pointer (&one, g_bytes_unref);
			g_clear_pointer (&two, g_bytes_unref);
			one = state_of (ejecta);
			two = state_of (other);
			g_assert_true (g_bytes_equal (one, two));
		}
		if (i % 10u == 0)
			check_mass (ejecta);
	}
	check_mass (ejecta);
	land (ejecta);
	check_mass (ejecta);
}

static void
test_seed (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_LOAM }, { 1.0 }, 0.0 };
	guint8 same;
	GBytes *states[3];
	guint i;

	for (i = 0; i < 3u; i++)
	{
		g_autoptr(LrgGround)       ground = make (0.1, &place);
		g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
		const LrgGroundBlast blast = { { 0.0, 0.0, 0.0 }, 1.0, i == 2u ? 8u : 7u };

		g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, NULL));
		states[i] = state_of (ejecta);
	}
	same = g_bytes_equal (states[0], states[1]);
	g_assert_true (same);
	g_assert_false (g_bytes_equal (states[0], states[2]));
	for (i = 0; i < 3u; i++)
		g_bytes_unref (states[i]);
}

static void
test_state (void)
{
	Place place = { 2, { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SNOW }, { 1.0, 0.3 }, 0.1 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGround)       twin = make (0.1, &place);
	g_autoptr(LrgGround)       bare = lrg_ground_new (0.1);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	g_autoptr(LrgGroundEjecta) copy = lrg_ground_ejecta_new (twin);
	g_autoptr(LrgGroundEjecta) elsewhere = lrg_ground_ejecta_new (bare);
	g_autoptr(GRand)  random = g_rand_new_with_seed (5);
	g_autoptr(GRand)  again = NULL;
	g_autoptr(GBytes) below = NULL;
	g_autoptr(GBytes) above = NULL;
	g_autoptr(GBytes) one = NULL;
	g_autoptr(GBytes) two = NULL;
	g_autoptr(GError) error = NULL;
	guint i;
	guint refused = 0;

	for (i = 0; i < 30u; i++)
		anything (ejecta, random);
	{
		const LrgGroundBlast blast = { { 0.0, 0.0, 0.0 }, 2.0, 1 };

		g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, NULL));
	}
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (ejecta), >, 0);
	below = state_of (ground);
	above = state_of (ejecta);
	again = g_rand_copy (random);
	g_assert_true (load (twin, below, &error));
	g_assert_no_error (error);
	g_assert_true (load (copy, above, &error));
	g_assert_no_error (error);
	for (i = 0; i < 60u; i++)
	{
		anything (ejecta, random);
		anything (copy, again);
	}
	one = state_of (ejecta);
	two = state_of (copy);
	g_assert_true (g_bytes_equal (one, two));
	{
		g_autoptr(GBytes) a = state_of (ground);
		g_autoptr(GBytes) b = state_of (twin);

		g_assert_true (g_bytes_equal (a, b));
	}
	g_assert_false (load (elsewhere, above, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE);
	/* a damaged one changes nothing, or is one that can be flown on */
	for (i = 0; i < 3000u; i++)
	{
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(GBytes) after = NULL;
		gsize   size = g_bytes_get_size (above);
		guint8 *data = g_memdup2 (g_bytes_get_data (above, NULL), size);

		if (i % 3u == 0)
			size = (gsize) g_rand_int_range (random, 0, (gint32) size);
		else
			data[g_rand_int_range (random, 0, (gint32) (i % 3u == 1u ? MIN (size, 200u) : size))] ^= (guint8) (1u << g_rand_int_range (random, 0, 8));
		bad = g_bytes_new_take (data, size);
		if (load (copy, bad, NULL))
		{
			if (i % 50u == 1u)
				(void) lrg_ground_ejecta_step (copy, 1.0 / 60.0);
			g_assert_true (load (copy, two, NULL));
			continue;
		}
		refused++;
		after = state_of (copy);
		g_assert_true (g_bytes_equal (after, two));
	}
	g_assert_cmpuint (refused, >, 1000);
}

static void
test_cost (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_LOAM }, { 3.0 }, 0.0 };
	g_autoptr(LrgGround)       ground = make (0.1, &place);
	g_autoptr(LrgGroundEjecta) ejecta = lrg_ground_ejecta_new (ground);
	const LrgGroundBlast blast = { { 0.0, -1.0, 0.0 }, 20.0, 3 };
	LrgGroundCrater crater;
	gint64          began = g_get_monotonic_time ();
	gint64          fired;
	guint           steps = 0;

	g_assert_true (lrg_ground_ejecta_fire (ejecta, &blast, &crater));
	fired = g_get_monotonic_time ();
	while (lrg_ground_ejecta_step (ejecta, 1.0 / 60.0))
		steps++;
	g_test_message ("%.1f m wide: %.2f ms to fire, %u steps of %.3f ms, %u tiles", 2.0 * crater.radius, (fired - began) / 1000.0, steps,
	                (g_get_monotonic_time () - fired) / 1000.0 / MAX (steps, 1u), lrg_ground_get_n_tiles (ground));
	/* 13 radii each way, and no further */
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), <, 1000);
	g_assert_cmpuint (steps, <, 1200);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ground-blast/measured", test_measured);
	g_test_add_func ("/ground-blast/soils", test_soils);
	g_test_add_func ("/ground-blast/order", test_order);
	g_test_add_func ("/ground-blast/crater", test_crater);
	g_test_add_func ("/ground-blast/layers", test_layers);
	g_test_add_func ("/ground-blast/again", test_again);
	g_test_add_func ("/ground-blast/mound", test_mound);
	g_test_add_func ("/ground-blast/nothing", test_nothing);
	g_test_add_func ("/ground-blast/clear", test_clear);
	g_test_add_func ("/ground-blast/caps", test_caps);
	g_test_add_func ("/ground-blast/mass", test_mass);
	g_test_add_func ("/ground-blast/seed", test_seed);
	g_test_add_func ("/ground-blast/state", test_state);
	g_test_add_func ("/ground-blast/cost", test_cost);
	return g_test_run ();
}
