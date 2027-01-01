/* test-ground.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGround: soils, layers, sinking, sliding, the books, reset and state.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>
#include "lrg-physics-check.h"

/* what lies where: numbers of soils, thickness, a slope */
typedef struct
{
	guint   n;
	guint   soils[4];
	gdouble thickness[4];
	gdouble slope;
	guint   freed;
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

/* Ground that knows all kinds, by their numbers */
static LrgGround *
make (gdouble  cell,
      Place   *place)
{
	LrgGround *ground = lrg_ground_new (cell);
	guint      i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		g_autoptr(GError) error = NULL;
		LrgGroundSoil     soil;
		guint             index;

		lrg_ground_soil_init (&soil, i);
		g_assert_true (lrg_ground_add_soil (ground, &soil, &index, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (index, ==, i);
	}
	lrg_ground_set_cover_func (ground, cover, place, NULL);
	return ground;
}

static void
settle (LrgGround *ground)
{
	guint i;

	for (i = 0; i < 20000u && lrg_ground_step (ground, 1.0 / 60.0); i++)
		;
	g_assert_cmpuint (i, <, 20000u);
}

static GBytes *
state_of (LrgGround *ground)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (ground), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgGround  *ground,
      GBytes     *bytes,
      GError    **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (ground), buffer, error);
}

static void
test_soils (void)
{
	g_autoptr(LrgGround) ground = lrg_ground_new (0.1);
	LrgGroundSoil soil;
	LrgGroundSoil back;
	gdouble      *numbers[10];
	guint         i;

	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_GROUND_SOIL_KIND));
	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		lrg_ground_soil_init (&soil, i);
		g_assert_true (lrg_ground_soil_check (&soil, NULL));
	}
	/* by hand from the published numbers: loam under 100 kPa, 0.2 m wide */
	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_LOAM);
	g_assert_cmpfloat_with_epsilon (lrg_ground_soil_get_sinkage (&soil, 0.2, 1e5), pow (1e5 / (5300.0 / 0.2 + 1515e3), 1.0 / 0.7), 1e-9);
	physics_check ("soil", "Loam under 100 kPa, 0.2 m wide, gives", "Bekker, numbers of arXiv 1908.00130", "mm", 1e3 * pow (1e5 / (5300.0 / 0.2 + 1515e3), 1.0 / 0.7),
	               1e3 * lrg_ground_soil_get_sinkage (&soil, 0.2, 1e5), 1e-3);
	physics_check ("soil", "It holds after 25 mm of slip", "Janosi and Hanamoto", "kPa", 1e-3 * (1700.0 + 1e5 * tan (0.5061)) * (1.0 - exp (-1.0)),
	               1e-3 * lrg_ground_soil_get_shear (&soil, 1e5, 0.025), 1e-3);
	g_assert_cmpfloat (lrg_ground_soil_get_sinkage (&soil, 0.2, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_ground_soil_get_sinkage (&soil, 0.2, NAN), ==, 0.0);
	/* Janosi and Hanamoto: 63 % after one shear length, all of it after many */
	g_assert_cmpfloat_with_epsilon (lrg_ground_soil_get_shear (&soil, 1e5, 10.0), 1700.0 + 1e5 * tan (0.5061), 1e-3);
	g_assert_cmpfloat_with_epsilon (lrg_ground_soil_get_shear (&soil, 1e5, 0.025), (1700.0 + 1e5 * tan (0.5061)) * (1.0 - exp (-1.0)), 1e-3);
	g_assert_cmpfloat (lrg_ground_soil_get_shear (&soil, 1e5, 0.0), ==, 0.0);
	/* every number is checked */
	back = soil;
	numbers[0] = &back.density; numbers[1] = &back.loose; numbers[2] = &back.tightest; numbers[3] = &back.packs;
	numbers[4] = &back.angle; numbers[5] = &back.cohesion; numbers[6] = &back.k_c; numbers[7] = &back.k_phi;
	numbers[8] = &back.n; numbers[9] = &back.shear;
	for (i = 0; i < 10u; i++)
	{
		const gdouble was = *numbers[i];
		const gdouble bad[2] = { -1.0, NAN };
		guint         k;

		for (k = 0; k < 2u; k++)
		{
			g_autoptr(GError) error = NULL;

			*numbers[i] = bad[k];
			g_assert_false (lrg_ground_add_soil (ground, &back, NULL, &error));
			g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
		}
		*numbers[i] = was;
	}
	back.loose = back.density + 1.0;
	{
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_ground_soil_check (&back, &error));
		g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
	}
	g_assert_cmpuint (lrg_ground_get_n_soils (ground), ==, 0);
	for (i = 0; i < LRG_GROUND_SOILS; i++)
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
	{
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_ground_add_soil (ground, &soil, NULL, &error));
		g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_FULL);
	}
	g_assert_true (lrg_ground_get_soil (ground, 3, &back));
	g_assert_cmpmem (&back, sizeof back, &soil, sizeof soil);
	g_assert_false (lrg_ground_get_soil (ground, LRG_GROUND_SOILS, &back));
}

static void
forget_place (gpointer data)
{
	((Place *) data)->freed++;
}

static void
test_natural (void)
{
	Place place = { 2, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_SNOW }, { 1.0, 0.3 }, 0.5, 0 };
	Place other = { 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundLayer layers[LRG_GROUND_LAYERS];

	g_assert_cmpfloat (lrg_ground_get_cell (ground), ==, 0.1);
	/* asking makes nothing */
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 3.27, -8.0), 1.635, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, -3.27, 8.0), -1.635, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_floor (ground, 2.0, 0.0), 1.0 - 1.3, 1e-5);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 0.0, 0.0, layers), ==, 2);
	g_assert_cmpuint (layers[1].soil, ==, LRG_GROUND_SOIL_SNOW);
	g_assert_cmpfloat_with_epsilon (layers[1].density, 150.0, 0.01);
	g_assert_cmpfloat_with_epsilon (layers[1].mass, 45.0, 0.001);
	g_assert_cmpfloat (layers[1].borne, ==, 0.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	g_assert_false (lrg_ground_step (ground, 1.0));
	/* a slope that was there stays: 27 degrees are more than clay's 13 */
	lrg_ground_pour (ground, 0.0, 0.0, 0.2, LRG_GROUND_SOIL_SNOW, 0.05);
	settle (ground);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 1.0, 1.0), 0.5, 0.001);
	/* what was given with a function is let go once */
	lrg_ground_set_cover_func (ground, cover, &place, forget_place);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	lrg_ground_set_cover_func (ground, cover, &other, forget_place);
	g_assert_cmpuint (place.freed, ==, 1);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 1.0, 1.0), ==, 0.0);
	g_clear_object (&ground);
	g_assert_cmpuint (other.freed, ==, 1);
}

static void
test_press (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_LOAM }, { 50.0 }, 0.0, 0 };
	g_autoptr(LrgGround) ground = make (0.05, &place);
	LrgGroundSoil loam;
	gdouble       deep;
	gdouble       in;
	gdouble       soft;

	lrg_ground_soil_init (&loam, LRG_GROUND_SOIL_LOAM);
	/* in deep soil it is Bekker's law: 0.2 by 0.3 m with 6 kN, 100 kPa */
	in = lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.1, 0.0, 6000.0);
	deep = lrg_ground_soil_get_sinkage (&loam, 0.2, 1e5);
	g_test_message ("loam: %.4f m, Bekker %.4f m", in, deep);
	g_assert_cmpfloat_with_epsilon (in, deep, 0.01 * deep);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), -in, 1e-4);
	/* the same again does nothing, less neither, more does the rest */
	g_assert_cmpfloat (lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.1, 0.0, 6000.0), <, 1e-6);
	g_assert_cmpfloat (lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.1, 0.0, 3000.0), ==, 0.0);
	in += lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.1, 0.0, 12000.0);
	deep = lrg_ground_soil_get_sinkage (&loam, 0.2, 2e5);
	g_assert_cmpfloat_with_epsilon (in, deep, 0.01 * deep);
	/* what went out stands beside it, and none is lost */
	g_assert_cmpfloat (lrg_ground_get_height (ground, 0.0, 0.2), >, 0.005);
	g_assert_true (lrg_ground_balances (ground));
	/* the same force on twice the area sinks less */
	soft = lrg_ground_press (ground, 20.0, 0.0, 0.3, 0.1, 0.0, 12000.0);
	g_assert_cmpfloat (soft, <, 0.5 * in);
	/* nothing comes of what is not there */
	g_assert_cmpfloat (lrg_ground_press (ground, 0.0, 0.0, 0.1, 0.1, 0.0, -5.0), ==, 0.0);
	g_assert_cmpfloat (lrg_ground_press (ground, NAN, 0.0, 0.1, 0.1, 0.0, 5.0), ==, 0.0);
	g_assert_cmpfloat (lrg_ground_press (ground, 0.0, 0.0, 0.0, 0.1, 0.0, 5.0), ==, 0.0);
}

/* What lies below bears, and soil never gives more than there is. */
static void
test_layers (void)
{
	Place deep = { 2, { LRG_GROUND_SOIL_MUD, LRG_GROUND_SOIL_SNOW }, { 0.4, 0.2 }, 0.0, 0 };
	Place firm = { 1, { LRG_GROUND_SOIL_SNOW }, { 0.2 }, 0.0, 0 };
	g_autoptr(LrgGround) mud = make (0.1, &deep);
	g_autoptr(LrgGround) hard = make (0.1, &firm);
	LrgGroundLayer layers[LRG_GROUND_LAYERS];
	gdouble        on_mud;
	gdouble        on_rock;
	guint          i;

	on_mud = lrg_ground_press (mud, 0.0, 0.0, 0.2, 0.2, 0.3, 40000.0);
	on_rock = lrg_ground_press (hard, 0.0, 0.0, 0.2, 0.2, 0.3, 40000.0);
	g_test_message ("snow on rock %.3f m, on mud %.3f m", on_rock, on_mud);
	g_assert_cmpfloat (on_rock, >, 0.1);
	g_assert_cmpfloat (on_rock, <, 0.2);
	g_assert_cmpfloat (on_mud, >, on_rock + 0.05);
	g_assert_cmpfloat (on_mud, <, 0.6);
	/* it is packed snow now, but no denser than snow can be */
	g_assert_cmpuint (lrg_ground_get_layers (hard, 0.0, 0.0, layers), ==, 1);
	g_assert_cmpfloat (layers[0].density, >, 300.0);
	g_assert_cmpfloat (layers[0].density, <, 551.0);
	g_assert_cmpfloat (layers[0].borne, >, 2e5);
	for (i = 0; i < 40u; i++)
		lrg_ground_press (mud, 0.0, 0.0, 0.2, 0.2, 0.3, 1e7);
	g_assert_cmpfloat (lrg_ground_get_height (mud, 0.0, 0.0), >=, -0.6 - 1e-5);
	g_assert_true (lrg_ground_balances (mud));
	g_assert_true (lrg_ground_balances (hard));
}

/* A ridge is what is stood on, not the ruts beside it. */
static void
test_ridge (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_SAND }, { 1.0 }, 0.0, 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	gdouble beside;
	gdouble ridge;

	lrg_ground_dig (ground, 0.0, -0.2, 0.05, -0.15, NULL);
	lrg_ground_dig (ground, 0.0, 0.2, 0.05, -0.15, NULL);
	beside = lrg_ground_get_height (ground, 0.0, 0.2);
	g_assert_cmpfloat_with_epsilon (beside, -0.15, 1e-4);
	ridge = lrg_ground_press (ground, 0.0, 0.0, 0.05, 0.25, 0.0, 500.0);
	g_assert_cmpfloat (ridge, >, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.2), beside, 1e-6);
}

static void
test_slides (void)
{
	const LrgGroundSoilKind kinds[] = { LRG_GROUND_SOIL_SAND, LRG_GROUND_SOIL_GRAVEL };
	guint k;

	for (k = 0; k < G_N_ELEMENTS (kinds); k++)
	{
		Place place = { 0 };
		g_autoptr(LrgGround) ground = make (0.1, &place);
		LrgGroundSoil soil;
		LrgGroundLedger ledger;
		gdouble steepest = 0.0;
		guint64 work;
		gint    i;

		lrg_ground_soil_init (&soil, kinds[k]);
		/* Right on the corner of four tiles.  Without weight it stays where it falls: with it
		 * soil comes down as a heap already, and nothing would slide. */
		lrg_ground_set_gravity (ground, 0.0);
		g_assert_cmpfloat_with_epsilon (lrg_ground_pour (ground, 0.0, 0.0, 0.3, kinds[k], 1500.0), 1500.0, 1e-3);
		g_assert_cmpfloat (lrg_ground_get_height (ground, 0.0, 0.0), >, 2.0);
		lrg_ground_set_gravity (ground, 9.80665);
		settle (ground);
		for (i = 2; i < 12; i++)
		{
			steepest = MAX (steepest, (lrg_ground_get_height (ground, 0.1 * i, 0.0) - lrg_ground_get_height (ground, 0.1 * (i + 1), 0.0)) / 0.1);
			/* it is the same to all sides, also over the edges of tiles */
			g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.1 * i, 0.0), lrg_ground_get_height (ground, -0.1 * i, 0.0), 2e-4);
			g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.1 * i, 0.0), lrg_ground_get_height (ground, 0.0, -0.1 * i), 2e-4);
		}
		g_test_message ("%u: %.1f degrees, friction %.1f", kinds[k], atan (steepest) * 180.0 / G_PI, soil.angle * 180.0 / G_PI);
		g_assert_cmpfloat_with_epsilon (atan (steepest), soil.angle, 0.1);
		g_assert_true (lrg_ground_balances (ground));
		g_assert_true (lrg_ground_get_ledger (ground, kinds[k], &ledger));
		g_assert_cmpfloat_with_epsilon (ledger.present, 1500.0, 1e-3);
		g_assert_cmpfloat (ledger.natural, ==, 0.0);
		/* at rest nothing is looked at */
		work = lrg_ground_get_work (ground);
		for (i = 0; i < 100; i++)
			g_assert_false (lrg_ground_step (ground, 1.0 / 60.0));
		g_assert_cmpuint (lrg_ground_get_work (ground), ==, work);
	}
}

/* What is poured lies as a heap at once, on whatever soils there are below it; and beside a
 * hole in firm soil, whose wall stands. */
static void
test_heaps (void)
{
	const guint   kinds[] = { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_CLAY };
	const gdouble masses[] = { 60.0, 300.0, 1200.0 };
	guint         k;
	guint         m;
	guint         many;

	for (many = 0; many < 2u; many++)
		for (k = 0; k < G_N_ELEMENTS (kinds); k++)
			for (m = 0; m < G_N_ELEMENTS (masses); m++)
			{
				/* with as many layers as there can be it was mixed into the firm one, and stood
				 * more than a metre high */
				Place place = { many != 0 ? 4u : 1u, { kinds[k], kinds[1u - k], kinds[1u - k], kinds[k] }, { 0.5, 0.2, 0.2, 0.8 }, 0.0, 0 };
				g_autoptr(LrgGround) ground = make (0.05, &place);
				const gdouble   deep = many != 0 ? 0.0 : 0.4;
				LrgGroundLedger ledger;
				gdouble         most = 0.0;
				gdouble         high;
				gdouble         foot;
				gdouble         steepest = 0.0;
				guint           i;

				/* a hole at 3 m, as deep as its walls can stand */
				if (many == 0)
					lrg_ground_dig (ground, 3.0, 0.0, 0.6, -deep, NULL);
				/* a bucket that empties in a second */
				for (i = 0; i < 60u; i++)
				{
					lrg_ground_pour (ground, 0.0, 0.0, 0.3, kinds[k], masses[m] / 60.0);
					(void) lrg_ground_step (ground, 1.0 / 60.0);
					most = MAX (most, lrg_ground_get_height (ground, 0.0, 0.0));
				}
				settle (ground);
				high = lrg_ground_get_height (ground, 0.0, 0.0);
				for (foot = 0.0; lrg_ground_get_height (ground, foot, 0.0) > 0.02; foot += 0.01)
					steepest = MAX (steepest, (lrg_ground_get_height (ground, foot, 0.0) - lrg_ground_get_height (ground, foot + 0.1, 0.0)) / 0.1);
				g_test_message ("%.0f kg of %u on %u layers: %.2f m high, %.1f degrees, at most %.1f", masses[m], kinds[k], place.n, high,
				                atan2 (high, foot) * 180.0 / G_PI, atan (steepest) * 180.0 / G_PI);
				g_assert_cmpfloat (most, <, 1.1 * high);
				g_assert_cmpfloat (high, >, tan (30.0 * G_PI / 180.0) * foot);
				g_assert_cmpfloat (steepest, <, tan (45.0 * G_PI / 180.0));
				if (many == 0)
				{
					/* upright from one column to the next */
					g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 3.55, 0.0), -deep, 1e-4);
					g_assert_cmpfloat (fabs (lrg_ground_get_height (ground, 3.65, 0.0)), <, 1e-4);
				}
				g_assert_true (lrg_ground_balances (ground));
				g_assert_true (lrg_ground_get_ledger (ground, kinds[k], &ledger));
				g_assert_cmpfloat_with_epsilon (ledger.added, masses[m], 1e-3);
			}
}

/* Pressed as tight as it was, poured soil stands again. */
static void
test_pressed (void)
{
	Place place = { 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	gdouble high;
	guint   i;
	gint    x;
	gint    z;

	for (i = 0; i < 3u; i++)
		for (x = -10; x <= 10; x++)
			for (z = -10; z <= 10; z++)
				lrg_ground_pour (ground, 0.1 * x, 0.1 * z, 0.0, LRG_GROUND_SOIL_CLAY, 2.5);
	settle (ground);
	lrg_ground_press (ground, 0.0, 0.0, 0.75, 0.75, 0.0, 2e6);
	settle (ground);
	high = lrg_ground_get_height (ground, 0.3, 0.0);
	g_assert_cmpfloat (high, >, 0.1);
	lrg_ground_dig (ground, 0.0, 0.0, 0.25, 0.0, NULL);
	settle (ground);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 0.0, 0.0), <, 1e-3);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.3, 0.0), high, 1e-4);
}

/* A plate that lies askew presses as much soil as one that lies along the columns, and the
 * second time nothing. */
static void
test_askew (void)
{
	Place         place = { 1, { LRG_GROUND_SOIL_LOAM }, { 20.0 }, 0.0, 0 };
	const gdouble turns[] = { 0.0, 3.0, 7.0, 15.0, 40.0 };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (turns); i++)
	{
		g_autoptr(LrgGround) ground = make (0.1, &place);
		const gdouble turn = turns[i] * G_PI / 180.0;
		gdouble in;
		gdouble gone = 0.0;
		gint    x;
		gint    z;

		in = lrg_ground_press (ground, 0.03, 0.02, 0.45, 0.25, turn, 60000.0);
		for (x = -20; x <= 20; x++)
			for (z = -20; z <= 20; z++)
			{
				LrgGroundLayer layers[LRG_GROUND_LAYERS];

				/* the ground without what was laid on it */
				lrg_ground_get_layers (ground, 0.1 * x, 0.1 * z, layers);
				gone += 0.01 * (20.0 - layers[0].thickness);
			}
		g_test_message ("%.0f degrees: %.1f mm, %.5f m3", turns[i], 1e3 * in, gone);
		g_assert_cmpfloat_with_epsilon (gone, 0.45 * in, 0.03 * 0.45 * in);
		g_assert_cmpfloat (lrg_ground_press (ground, 0.03, 0.02, 0.45, 0.25, turn, 60000.0), <, 0.03 * in);
		g_assert_true (lrg_ground_balances (ground));
	}
}

/* A trench in clay stands as deep as Rankine says; without weight everything stands. */
static void
test_stands (void)
{
	Place clay = { 1, { LRG_GROUND_SOIL_CLAY }, { 4.0 }, 0.0, 0 };
	Place sand = { 1, { LRG_GROUND_SOIL_SAND }, { 4.0 }, 0.0, 0 };
	g_autoptr(LrgGround) stands = make (0.1, &clay);
	g_autoptr(LrgGround) falls = make (0.1, &clay);
	g_autoptr(LrgGround) floats = make (0.1, &sand);
	/* 4 c / (rho g) tan (45 + phi / 2) = 1.21 m */
	const gdouble upright = 4.0 * 4140.0 / (1750.0 * 9.80665) * tan (0.25 * G_PI + 0.5 * 0.2269);

	lrg_ground_dig (stands, 0.0, 0.0, 1.0, -0.95 * upright, NULL);
	lrg_ground_dig (falls, 0.0, 0.0, 1.0, -1.1 * upright, NULL);
	g_assert_false (lrg_ground_step (stands, 0.1));
	g_assert_true (lrg_ground_step (falls, 0.1));
	settle (falls);
	g_assert_true (lrg_ground_balances (falls));
	lrg_ground_set_gravity (floats, 0.0);
	lrg_ground_dig (floats, 0.0, 0.0, 1.0, -2.0, NULL);
	g_assert_false (lrg_ground_step (floats, 0.1));
	lrg_ground_set_gravity (floats, 1.62);
	g_assert_true (lrg_ground_step (floats, 0.1));
}

static void
test_dig (void)
{
	Place place = { 2, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_LOAM }, { 0.5, 0.2 }, 0.0, 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundLedger ledger;
	gdouble masses[LRG_GROUND_SOILS];
	gdouble all;

	/* one column: 0.2 m of loam and 0.1 m of clay on 0.01 m2 */
	all = lrg_ground_dig (ground, 0.0, 0.0, 0.05, -0.3, masses);
	g_assert_cmpfloat_with_epsilon (masses[LRG_GROUND_SOIL_LOAM], 3.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (masses[LRG_GROUND_SOIL_CLAY], 1.75, 1e-3);
	g_assert_cmpfloat_with_epsilon (all, 4.75, 1e-3);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), -0.3, 1e-4);
	/* not below the firm floor, and not where it is lower already */
	lrg_ground_dig (ground, 0.0, 0.0, 0.05, -99.0, masses);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), -0.7, 1e-4);
	g_assert_cmpfloat (lrg_ground_dig (ground, 0.0, 0.0, 0.05, -99.0, masses), ==, 0.0);
	g_assert_cmpfloat (lrg_ground_dig (ground, 50.0, 0.0, 0.05, 1.0, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_ground_dig (ground, 0.0, 0.0, NAN, 0.0, NULL), ==, 0.0);
	g_assert_true (lrg_ground_get_ledger (ground, LRG_GROUND_SOIL_LOAM, &ledger));
	g_assert_cmpfloat_with_epsilon (ledger.taken, 3.0, 1e-3);
	g_assert_false (lrg_ground_get_ledger (ground, 99, &ledger));
	g_assert_cmpfloat (lrg_ground_pour (ground, 0.0, 0.0, 0.1, 99, 1.0), ==, 0.0);
	g_assert_cmpfloat (lrg_ground_pour (ground, 0.0, 0.0, 0.1, 0, -1.0), ==, 0.0);
	g_assert_true (lrg_ground_balances (ground));
}

/* More layers than there is room for: the same soil comes together, a fifth is mixed in. */
static void
test_mixed (void)
{
	Place place = { 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundLayer layers[LRG_GROUND_LAYERS];
	guint          i;

	lrg_ground_set_gravity (ground, 0.0);
	for (i = 0; i < 9u; i++)
		lrg_ground_pour (ground, 0.0, 0.0, 0.0, i % 3u, 1.0);
	g_assert_true (lrg_ground_balances (ground));
	for (i = 0; i < 6u; i++)
		lrg_ground_pour (ground, 0.0, 0.0, 0.0, i, 1.0);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 0.0, 0.0, layers), ==, 4);
	g_assert_true (lrg_ground_balances (ground));
	g_assert_cmpfloat_with_epsilon (layers[0].mass + layers[1].mass + layers[2].mass + layers[3].mass, 1500.0, 1e-3);
}

/* Dug soil of two kinds on top of each other runs out as a heap: a film of one does not hold
 * up a wall of the other, and what comes on top does not get below the firm soil. */
static void
test_spoil (void)
{
	Place place = { 2, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_LOAM }, { 0.6, 0.5 }, 0.0, 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundLayer layers[LRG_GROUND_LAYERS];
	guint          i;
	gint           x;

	for (i = 0; i < 40u; i++)
	{
		lrg_ground_pour (ground, 0.0, 0.0, 0.3, i % 2u != 0 ? LRG_GROUND_SOIL_CLAY : LRG_GROUND_SOIL_LOAM, i % 2u != 0 ? 1e-4 : 40.0);
		lrg_ground_pour (ground, 0.1, 0.0, 0.3, i % 3u != 0 ? LRG_GROUND_SOIL_CLAY : LRG_GROUND_SOIL_LOAM, 20.0);
		lrg_ground_step (ground, 1.0 / 60.0);
	}
	for (i = 0; i < 2000u && lrg_ground_step (ground, 1.0 / 60.0); i++)
		;
	g_assert_cmpuint (i, <, 2000);
	g_assert_true (lrg_ground_balances (ground));
	g_assert_cmpfloat (lrg_ground_get_height (ground, 0.0, 0.0), >, 0.4);
	for (x = -25; x < 25; x++)
	{
		const gdouble step = lrg_ground_get_height (ground, 0.1 * x, 0.0) - lrg_ground_get_height (ground, 0.1 * (x + 1), 0.0);

		g_assert_cmpfloat (fabs (step), <, 0.16);
		g_assert_cmpuint (lrg_ground_get_layers (ground, 0.1 * x, 0.0, layers), >=, 2);
		/* the firm ones lie as they did */
		g_assert_cmpfloat_with_epsilon (layers[0].thickness, 0.6, 1e-3);
		g_assert_cmpfloat_with_epsilon (layers[1].thickness, 0.5, 1e-3);
	}
}

/* One thing after another, anywhere near the middle */
static void
anything (LrgGround *ground,
          GRand     *random)
{
	const gdouble x = g_rand_double_range (random, -3.0, 3.0);
	const gdouble z = g_rand_double_range (random, -3.0, 3.0);

	switch (g_rand_int_range (random, 0, 5))
	{
		case 0:
			lrg_ground_press (ground, x, z, g_rand_double_range (random, 0.01, 0.4), g_rand_double_range (random, 0.01, 0.4),
			                  g_rand_double_range (random, -4.0, 4.0), exp (g_rand_double_range (random, 2.0, 13.0)));
			break;
		case 1:
			lrg_ground_pour (ground, x, z, g_rand_double_range (random, 0.0, 0.6), (guint) g_rand_int_range (random, 0, 6),
			                 exp (g_rand_double_range (random, -12.0, 5.0)));
			break;
		case 2:
			lrg_ground_dig (ground, x, z, g_rand_double_range (random, 0.01, 0.5), g_rand_double_range (random, -1.0, 0.3), NULL);
			break;
		case 3:
			if (g_rand_int_range (random, 0, 20) == 0)
				lrg_ground_reset (ground, x, z, g_rand_double_range (random, 0.0, 2.0), g_rand_double_range (random, 0.0, 2.0));
			break;
		default:
			lrg_ground_step (ground, 1.0 / 60.0);
			break;
	}
}

static void
test_books (void)
{
	/* 100,000 by hand with LRG_TEST_FUZZ_ROUNDS; under valgrind less */
	const gchar *asked = g_getenv ("LRG_TEST_FUZZ_ROUNDS");
	const guint  rounds = asked != NULL ? (guint) g_ascii_strtoull (asked, NULL, 10) : g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 300u : 20000u;
	Place place = { 3, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_MUD, LRG_GROUND_SOIL_SNOW }, { 0.5, 0.2, 0.2 }, 0.1, 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	g_autoptr(GRand)     random = g_rand_new_with_seed (47);
	guint i;

	for (i = 0; i < rounds; i++)
	{
		anything (ground, random);
		if (i % 50u == 0)
			g_assert_true (lrg_ground_balances (ground));
	}
	g_assert_true (lrg_ground_balances (ground));
	for (i = 0; i < 400u; i++)
	{
		const gdouble x = g_rand_double_range (random, -4.0, 4.0);
		const gdouble z = g_rand_double_range (random, -4.0, 4.0);

		/* by nature it is 0.9 m deep; between columns it is a mean of them */
		g_assert_true (isfinite (lrg_ground_get_height (ground, x, z)));
		g_assert_cmpfloat (lrg_ground_get_height (ground, x, z), >=, 0.1 * x - 0.9 - 1e-3);
	}
}

/* The same work half a tile further gives the same ground: where tiles end shows nowhere. */
static void
test_edges (void)
{
	Place place = { 2, { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SNOW }, { 0.6, 0.2 }, 0.0, 0 };
	/* a cell of 1/8 m: the places of columns are exact */
	g_autoptr(LrgGround) here = make (0.125, &place);
	g_autoptr(LrgGround) there = make (0.125, &place);
	const gdouble by = 0.125 * 16.0;
	gint i;
	gint k;

	for (i = 0; i < 2; i++)
	{
		LrgGround    *ground = i == 0 ? here : there;
		const gdouble at = i * by;

		lrg_ground_press (ground, at, at + 0.125, 0.25, 0.125, 0.5, 9000.0);
		lrg_ground_dig (ground, at + 0.5, at, 0.4, -0.6, NULL);
		lrg_ground_pour (ground, at - 0.5, at, 0.4, LRG_GROUND_SOIL_SAND, 400.0);
		settle (ground);
	}
	for (i = -20; i <= 20; i++)
		for (k = -20; k <= 20; k++)
			g_assert_cmpfloat (lrg_ground_get_height (here, 0.125 * i, 0.125 * k), ==, lrg_ground_get_height (there, 0.125 * i + by, 0.125 * k + by));
}

static void
test_reset (void)
{
	Place place = { 2, { LRG_GROUND_SOIL_MUD, LRG_GROUND_SOIL_SNOW }, { 0.4, 0.2 }, 0.05, 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	g_autoptr(LrgGround) fresh = make (0.1, &place);
	g_autoptr(GRand)     random = g_rand_new_with_seed (3);
	gdouble rut;
	guint   i;
	gint    k;

	for (i = 0; i < 500u; i++)
		anything (ground, random);
	settle (ground);
	rut = lrg_ground_get_height (ground, -1.0, 0.3);
	/* half of it */
	lrg_ground_reset (ground, 10.05, 0.0, 10.0, 20.0);
	for (k = 1; k < 60; k++)
		g_assert_cmpfloat (lrg_ground_get_height (ground, 0.1 * k, 0.1 * (k % 30)), ==, lrg_ground_get_height (fresh, 0.1 * k, 0.1 * (k % 30)));
	g_assert_cmpfloat (lrg_ground_get_height (ground, -1.0, 0.3), ==, rut);
	g_assert_true (lrg_ground_balances (ground));
	/* all of it: nothing is left, not even a tile */
	lrg_ground_reset (ground, 0.0, 0.0, 50.0, 50.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	g_assert_true (lrg_ground_balances (ground));
	lrg_ground_pour (ground, 0.0, 0.0, 0.1, 0, 1.0);
	lrg_ground_clear (ground);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	{
		g_autoptr(GBytes) a = state_of (ground);
		g_autoptr(GBytes) b = state_of (fresh);

		g_assert_true (g_bytes_equal (a, b));
	}
}

static void
test_tiles (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_CLAY }, { 1.0 }, 0.0, 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	gint  column;
	gint  row;
	guint before;
	guint after;

	g_assert_false (lrg_ground_get_tile (ground, 0, NULL, NULL, NULL));
	lrg_ground_dig (ground, 1.6, 1.6, 0.05, -0.1, NULL);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 1);
	g_assert_true (lrg_ground_get_tile (ground, 0, &column, &row, &before));
	g_assert_cmpint (column, ==, 0);
	g_assert_cmpint (row, ==, 0);
	/* one before it comes before it */
	lrg_ground_dig (ground, 1.6, -1.6, 0.05, -0.1, NULL);
	g_assert_true (lrg_ground_get_tile (ground, 0, &column, &row, NULL));
	g_assert_cmpint (row, ==, -LRG_GROUND_TILE);
	g_assert_true (lrg_ground_get_tile (ground, 1, NULL, NULL, &after));
	g_assert_cmpuint (after, ==, before);
	lrg_ground_dig (ground, 1.6, 1.6, 0.05, -0.2, NULL);
	g_assert_true (lrg_ground_get_tile (ground, 1, NULL, NULL, &after));
	g_assert_cmpuint (after, !=, before);
}

static void
test_state (void)
{
	Place place = { 2, { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SNOW }, { 0.4, 0.2 }, 0.1, 0 };
	Place other = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.4 }, 0.1, 0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	g_autoptr(LrgGround) copy = make (0.1, &place);
	g_autoptr(LrgGround) coarse = make (0.2, &place);
	g_autoptr(LrgGround) elsewhere = make (0.1, &other);
	g_autoptr(GRand)     random = g_rand_new_with_seed (9);
	g_autoptr(GRand)     again = NULL;
	g_autoptr(GBytes)    middle = NULL;
	g_autoptr(GBytes)    one = NULL;
	g_autoptr(GBytes)    two = NULL;
	g_autoptr(GError)    error = NULL;
	guint i;

	for (i = 0; i < 300u; i++)
		anything (ground, random);
	/* while something slides */
	lrg_ground_pour (ground, 0.0, 0.0, 0.2, LRG_GROUND_SOIL_SAND, 300.0);
	lrg_ground_step (ground, 1.0 / 60.0);
	middle = state_of (ground);
	again = g_rand_copy (random);
	g_assert_true (load (copy, middle, &error));
	g_assert_no_error (error);
	for (i = 0; i < 300u; i++)
	{
		anything (ground, random);
		anything (copy, again);
	}
	one = state_of (ground);
	two = state_of (copy);
	g_assert_true (g_bytes_equal (one, two));
	/* another cell, another cover */
	g_assert_false (load (coarse, middle, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE);
	g_clear_error (&error);
	g_assert_false (load (elsewhere, middle, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE);
	/* a damaged one changes nothing, or gives ground whose books are right */
	for (i = 0; i < 300u; i++)
	{
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(GBytes) after = NULL;
		gsize   size;
		guint8 *data;

		data = g_memdup2 (g_bytes_get_data (middle, NULL), g_bytes_get_size (middle));
		size = g_bytes_get_size (middle);
		if (i % 3u == 0)
			size = (gsize) g_rand_int_range (random, 0, (gint32) size);
		else
			data[g_rand_int_range (random, 0, (gint32) (i % 3u == 1u ? MIN (size, 400u) : size))] ^= (guint8) (1u << g_rand_int_range (random, 0, 8));
		bad = g_bytes_new_take (data, size);
		if (load (copy, bad, NULL))
		{
			g_assert_true (lrg_ground_balances (copy));
			g_assert_true (load (copy, two, NULL));
			continue;
		}
		after = state_of (copy);
		g_assert_true (g_bytes_equal (after, two));
	}
}

static void
cover_deep (gdouble         x,
            gdouble         z,
            LrgGroundCover *out,
            gpointer        user_data)
{
	(void) x;
	(void) z;
	(void) user_data;
	out->surface = 0.0;
	out->n_layers = 1;
	out->soils[0] = 0;
	out->thickness[0] = 1.0;
}

/* A stamp of 20 x 10 cm with a groove of 1 cm along its middle, 2 cm wide */
static gboolean
find_stamp (gdouble   along,
            gdouble   aside,
            gdouble  *out_height,
            gpointer  user_data)
{
	(*(guint *) user_data)++;
	if (fabs (along) > 0.1 || fabs (aside) > 0.05)
		return FALSE;
	*out_height = fabs (aside) < 0.01 ? 0.01 : 0.0;
	return TRUE;
}

/* What is pressed has the shape of what pressed it, bears the force, and loses nothing. */
/* Prints over and beside each other, as somebody leaves who turns round: what a change of how it
 * is worked out must not change.  The numbers are those of a search that goes on until it has each depth to
 * 0.02 mm, without a guess to begin with. */
static void
test_shape_walk (void)
{
	static const struct { LrgGroundSoilKind kind; gdouble first; gdouble deep; gdouble height; } was[] = {
		{ LRG_GROUND_SOIL_SAND, 0.0166738, 0.2344167, 0.0193381 },
		{ LRG_GROUND_SOIL_LOAM, 0.0019792, 0.1008311, 0.0093006 },
		{ LRG_GROUND_SOIL_SNOW, 0.1572112, 2.4283623, 0.1586901 },
	};
	guint k;

	for (k = 0; k < G_N_ELEMENTS (was); k++)
	{
		g_autoptr(LrgGround) ground = lrg_ground_new (0.005);
		LrgGroundSoil        soil;
		gdouble              deep = 0.0, height = 0.0;
		guint                asked = 0, i;
		gint                 x, z;

		lrg_ground_soil_init (&soil, was[k].kind);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
		lrg_ground_set_cover_func (ground, cover_deep, NULL, NULL);
		for (i = 0; i < 12u; i++)
		{
			const gdouble one = lrg_ground_press_shape (ground, 0.13 * (i % 4u), 0.04 * (i / 4u), 0.11, 0.06, 0.4 * i, 0.02 * (i % 3u), find_stamp, &asked, 300.0 + 40.0 * i);

			if (i == 0)
				g_assert_cmpfloat_with_epsilon (one, was[k].first, 2e-5);
			deep += one;
		}
		for (z = -20; z < 40; z++)
			for (x = -20; x < 100; x++)
				height += fabs (lrg_ground_get_height (ground, 0.005 * x, 0.005 * z));
		height /= 60.0 * 120.0;
		g_assert_true (lrg_ground_balances (ground));
		g_test_message ("soil %u: %.9f m down in all, %.9f m from flat in the mean", was[k].kind, deep, height);
		/* Each is found to 0.02 mm, but it lies on those before it: where they gave a little
		 * more or less it goes some tenths of a millimetre further or not so far, in deep snow
		 * one or two whole ones. */
		g_assert_cmpfloat_with_epsilon (deep, was[k].deep, 12.0 * 1e-4 + 1e-2 * was[k].deep);
		g_assert_cmpfloat_with_epsilon (height, was[k].height, 1e-4 + 5e-3 * was[k].height);
	}
}

static void
test_shape (void)
{
	guint kind;

	for (kind = LRG_GROUND_SOIL_SAND; kind <= LRG_GROUND_SOIL_SNOW; kind++)
	{
		g_autoptr(LrgGround) ground = lrg_ground_new (0.005);
		LrgGroundSoil        soil;
		guint                asked = 0;
		gdouble              deep, by_hand, middle, floor_at, rim;

		g_assert_cmpfloat (lrg_ground_get_cell (ground), ==, 0.005);
		lrg_ground_soil_init (&soil, (LrgGroundSoilKind) kind);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
		lrg_ground_set_cover_func (ground, cover_deep, NULL, NULL);
		deep = lrg_ground_press_shape (ground, 0.0, 0.0, 0.11, 0.06, 0.0, 0.0, find_stamp, &asked, 600.0);
		g_assert_cmpuint (asked, >, 1000);
		g_assert_true (lrg_ground_balances (ground));
		floor_at = -lrg_ground_get_height (ground, 0.05, 0.03);
		middle = -lrg_ground_get_height (ground, 0.05, 0.0);
		rim = lrg_ground_get_height (ground, 0.0, 0.056);
		/* a flat plate of the area that is in; the groove comes in later or not at all */
		by_hand = lrg_ground_soil_get_sinkage (&soil, 0.12, 600.0 / (0.2 * 0.08));
		g_test_message ("soil %u: %.1f mm, by hand at most %.1f, groove at %.1f, rim %.1f", kind, 1e3 * deep, 1e3 * by_hand, 1e3 * middle, 1e3 * rim);
		g_assert_cmpfloat_with_epsilon (floor_at, deep, 0.05 * deep + 1e-4);
		if (deep < 0.05)
		{
			/* columns at its edge bear a part, and the groove takes some: a tenth more pressure or
			 * a fifth less, which in mud is a lot of way */
			g_assert_cmpfloat (deep, <, lrg_ground_soil_get_sinkage (&soil, 0.12, 1.1 * 600.0 / (0.2 * 0.08)) + 1e-5);
			g_assert_cmpfloat (deep, >, lrg_ground_soil_get_sinkage (&soil, 0.12, 0.8 * 600.0 / (0.2 * 0.08)));
		}
		if (soil.cohesion > 0.0)
			g_assert_cmpfloat_with_epsilon (middle, MAX (deep - 0.01, 0.0), 0.1 * deep + 1e-3);
		if (deep > 0.003 && soil.packs < 0.9)
			g_assert_cmpfloat (rim, >, 0.0);
		/* it has borne that already; dry sand has run back into the print */
		if (soil.cohesion > 0.0)
			g_assert_cmpfloat (lrg_ground_press_shape (ground, 0.0, 0.0, 0.11, 0.06, 0.0, 0.0, find_stamp, &asked, 500.0), <, 0.4 * deep + 2e-4);
		g_assert_true (lrg_ground_balances (ground));
		/* nonsense presses nothing */
		g_assert_cmpfloat (lrg_ground_press_shape (ground, NAN, 0.0, 0.1, 0.1, 0.0, 0.0, find_stamp, &asked, 1.0), ==, 0.0);
		g_assert_cmpfloat (lrg_ground_press_shape (ground, 0.0, 0.0, 0.1, 0.1, 0.0, 2.0, find_stamp, &asked, 1.0), ==, 0.0);
		g_assert_cmpfloat (lrg_ground_press_shape (ground, 0.0, 0.0, 0.1, 0.1, 0.0, 0.0, find_stamp, &asked, 0.0), ==, 0.0);
	}
}

/* With its far end higher only the near one goes in, whichever way it is turned. */
static void
test_tilted (void)
{
	const gdouble turns[] = { 0.0, 0.5 * G_PI, 2.0 };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (turns); i++)
	{
		g_autoptr(LrgGround) ground = lrg_ground_new (0.005);
		const gdouble        c = cos (turns[i]), s = sin (turns[i]);
		LrgGroundSoil        soil;
		guint                asked = 0;

		lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_LOAM);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
		lrg_ground_set_cover_func (ground, cover_deep, NULL, NULL);
		(void) lrg_ground_press_shape (ground, 1.0, 2.0, 0.11, 0.06, turns[i], 0.15, find_stamp, &asked, 500.0);
		g_assert_cmpfloat (lrg_ground_get_height (ground, 1.0 - 0.08 * c - 0.03 * s, 2.0 - 0.08 * s + 0.03 * c), <, -0.002);
		g_assert_cmpfloat (lrg_ground_get_height (ground, 1.0 + 0.09 * c - 0.03 * s, 2.0 + 0.09 * s + 0.03 * c), >=, 0.0);
		g_assert_true (lrg_ground_balances (ground));
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ground/soils", test_soils);
	g_test_add_func ("/ground/shape", test_shape);
	g_test_add_func ("/ground/shape-walk", test_shape_walk);
	g_test_add_func ("/ground/tilted", test_tilted);
	g_test_add_func ("/ground/natural", test_natural);
	g_test_add_func ("/ground/press", test_press);
	g_test_add_func ("/ground/layers", test_layers);
	g_test_add_func ("/ground/ridge", test_ridge);
	g_test_add_func ("/ground/slides", test_slides);
	g_test_add_func ("/ground/heaps", test_heaps);
	g_test_add_func ("/ground/pressed", test_pressed);
	g_test_add_func ("/ground/askew", test_askew);
	g_test_add_func ("/ground/stands", test_stands);
	g_test_add_func ("/ground/dig", test_dig);
	g_test_add_func ("/ground/mixed", test_mixed);
	g_test_add_func ("/ground/spoil", test_spoil);
	g_test_add_func ("/ground/books", test_books);
	g_test_add_func ("/ground/edges", test_edges);
	g_test_add_func ("/ground/reset", test_reset);
	g_test_add_func ("/ground/tiles", test_tiles);
	g_test_add_func ("/ground/state", test_state);
	return g_test_run ();
}
