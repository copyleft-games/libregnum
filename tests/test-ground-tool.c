/* test-ground-tool.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blades and buckets: the force beside the earthmoving equation of Reece and McKyes, and
 * that all soil is somewhere.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define G 9.80665

static gdouble depth_of_soil = 2.0;

static void
find_cover (gdouble         x,
            gdouble         z,
            LrgGroundCover *out,
            gpointer        user_data)
{
	out->surface = 0.0;
	out->n_layers = 1;
	out->soils[0] = 0;
	out->thickness[0] = depth_of_soil;
}

static LrgGround *
make_ground (LrgGroundSoilKind kind,
             gdouble           cell)
{
	LrgGround    *ground = lrg_ground_new (cell);
	LrgGroundSoil soil;

	lrg_ground_soil_init (&soil, kind);
	g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
	lrg_ground_set_cover_func (ground, find_cover, NULL, NULL);
	return ground;
}

static LrgGroundEdge
make_edge (gdouble x,
           gdouble y,
           gdouble width,
           gdouble height)
{
	LrgGroundEdge edge = { { x, y, 0.0 }, { 1.0, 0.0 }, 0.0, width, height, 0.5 * G_PI };

	return edge;
}

/* McKyes 1985: F = (weight g d2 N_g + c d N_c) w, for the plane that takes the least */
static gdouble
by_hand (const LrgGroundSoil *soil,
         gdouble              d,
         gdouble              w,
         gdouble              rake,
         gdouble             *up)
{
	const gdouble delta = 2.0 / 3.0 * soil->angle;
	gdouble       least = G_MAXDOUBLE;
	guint         i;

	for (i = 5; i < 85; i++)
	{
		const gdouble b = i * G_PI / 180.0;
		const gdouble both = b + soil->angle;
		gdouble       under, n_g, n_c, p;

		if (both > 0.49 * G_PI)
			break;
		under = cos (rake + delta) + sin (rake + delta) / tan (both);
		if (under <= 0.0)
			continue;
		n_g = 0.5 * (1.0 / tan (rake) + 1.0 / tan (b)) / under;
		n_c = (1.0 + 1.0 / (tan (b) * tan (both))) / under;
		p = soil->density * G * d * d * n_g + soil->cohesion * d * n_c;
		least = MIN (least, p);
	}
	*up = -least * w * cos (rake + delta);
	return least * w * sin (rake + delta);
}

static void
test_force (void)
{
	const LrgGroundSoilKind kinds[] = { LRG_GROUND_SOIL_SAND, LRG_GROUND_SOIL_GRAVEL, LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_CLAY };
	const gdouble           depths[] = { 0.1, 0.3, 0.6 };
	const gdouble           rakes[] = { 0.6, 1.0, 0.5 * G_PI };
	guint                   i, k, r;
	gdouble                 worst = 0.0;

	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
		for (k = 0; k < G_N_ELEMENTS (depths); k++)
			for (r = 0; r < G_N_ELEMENTS (rakes); r++)
			{
				g_autoptr(LrgGround) ground = make_ground (kinds[i], 0.05);
				LrgGroundEdge        edge = make_edge (0.0, -depths[k], 2.0, 1.0);
				LrgGroundSoil        soil;
				LrgGroundHold        hold;
				gdouble              up, back;

				lrg_ground_soil_init (&soil, kinds[i]);
				edge.rake = rakes[r];
				g_assert_true (lrg_ground_feel_edge (ground, &edge, &hold));
				back = by_hand (&soil, depths[k], 2.0, rakes[r], &up);
				worst = MAX (worst, fabs (hold.back / back - 1.0));
				if (k == 1 && r == 1)
					physics_check ("soil", physics_words ("Blade of 2 m, 0.3 m deep in %s", i == 0 ? "sand" : i == 1 ? "gravel" : i == 2 ? "loam" : "clay"),
					               "Reece, McKyes 1985", "kN", back * 1e-3, hold.back * 1e-3, 0.04 * back * 1e-3);
				g_assert_cmpfloat_with_epsilon (hold.back / back, 1.0, 0.04);
				g_assert_cmpfloat_with_epsilon (hold.up / back, up / back, 0.04);
				g_assert_cmpfloat_with_epsilon (hold.depth, depths[k], 1e-5);
				g_assert_cmpfloat (hold.down, >, 0.0);
				/* feeling changes nothing */
				g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
			}
	g_test_message ("at most %.1f %% beside the equation", 100.0 * worst);
}

/* A blade of 3 m pushes for 8 m: soil is ahead of it and beside, none is lost, and the pile
 * makes it heavier until it runs over the ends. */
static void
test_blade (void)
{
	g_autoptr(LrgGround) ground = make_ground (LRG_GROUND_SOIL_LOAM, 0.1);
	LrgGroundEdge        was = make_edge (0.0, 0.02, 3.0, 1.0);
	LrgGroundLedger      ledger;
	LrgGroundHold        first, hold;
	LrgGroundCut         cut;
	gdouble              highest = 0.0, beside = 0.0, moved = 0.0;
	guint                i;

	/* over the ground nothing happens */
	g_assert_false (lrg_ground_feel_edge (ground, &was, &hold));
	g_assert_cmpfloat (lrg_ground_move_edge (ground, &was, &was, 0.0, &cut), ==, 0.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	was.at[1] = -0.1;
	g_assert_true (lrg_ground_feel_edge (ground, &was, &first));
	for (i = 1; i <= 480; i++)
	{
		LrgGroundEdge now = make_edge (i / 60.0, -0.1, 3.0, 1.0);

		moved += lrg_ground_move_edge (ground, &was, &now, 0.0, &cut);
		g_assert_cmpfloat (cut.taken, ==, 0.0);
		(void) lrg_ground_step (ground, 1.0 / 60.0);
		was = now;
		if (i % 120 == 0)
		{
			g_assert_true (lrg_ground_feel_edge (ground, &was, &hold));
			g_test_message ("%.0f m: %.1f kN, %.2f m of soil at the face", i / 60.0, 1e-3 * hold.back, hold.depth);
		}
	}
	/* the pile */
	g_assert_cmpfloat (hold.back, >, 2.5 * first.back);
	g_assert_cmpfloat (hold.depth, >, 0.4);
	for (i = 1; i < 30; i++)
		highest = MAX (highest, lrg_ground_get_height (ground, 8.0 + 0.1 * i, 0.0));
	g_assert_cmpfloat (highest, >, 0.3);
	/* the way it came is cut flat, with a wall of soil on each side */
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 4.0, 0.0), -0.1, 0.02);
	for (i = 0; i < 10; i++)
		beside = MAX (beside, lrg_ground_get_height (ground, 6.0, 1.6 + 0.1 * i));
	g_assert_cmpfloat (beside, >, 0.05);
	g_assert_cmpfloat (moved, >, 1000.0);
	g_assert_true (lrg_ground_balances (ground));
	g_assert_true (lrg_ground_get_ledger (ground, 0, &ledger));
	g_assert_cmpfloat (ledger.taken, ==, 0.0);
	/* back: nothing comes along */
	{
		LrgGroundEdge now = make_edge (7.0, -0.1, 3.0, 1.0);

		g_assert_cmpfloat (lrg_ground_move_edge (ground, &was, &now, 0.0, NULL), ==, 0.0);
	}
}

/* A blade that goes at an angle to the columns leaves a wall that is a line, and going the
 * same way again it cuts no more. */
static void
test_askew (void)
{
	const gdouble turns[] = { 3.0, 7.0, 15.0, 40.0 };
	guint         t;

	for (t = 0; t < G_N_ELEMENTS (turns); t++)
	{
		g_autoptr(LrgGround) ground = make_ground (LRG_GROUND_SOIL_CLAY, 0.1);
		const gdouble        c = cos (turns[t] * G_PI / 180.0);
		const gdouble        s = sin (turns[t] * G_PI / 180.0);
		gdouble              first = 0.0;
		guint                pass;

		for (pass = 0; pass < 3; pass++)
		{
			LrgGroundEdge was = make_edge (0.0, -0.2, 1.17, 1.0);
			gdouble       room = 1e6;
			gdouble       mean = 0.0, worst = 0.0;
			guint         i;

			was.ahead[0] = c;
			was.ahead[1] = s;
			for (i = 1; i <= 250; i++)
			{
				LrgGroundEdge now = was;

				now.at[0] = 0.02 * i * c;
				now.at[2] = 0.02 * i * s;
				/* all of it is carried off */
				(void) lrg_ground_move_edge (ground, &was, &now, room, NULL);
				was = now;
			}
			for (i = 0; i < 600; i++)
			{
				const gdouble along = 1.0 + 0.01 * (i % 300);
				gdouble       off;

				for (off = 0.4; off < 0.8; off += 0.001)
					if (lrg_ground_get_height (ground, along * c - off * s, along * s + off * c) > -0.1)
						break;
				if (i < 300)
					mean += off / 300.0;
				else
					worst = MAX (worst, fabs (off - mean));
			}
			if (pass == 0)
				first = mean;
			g_test_message ("%.0f degrees, time %u: wall at %.3f m, at most %.2f cells off", turns[t], pass + 1, mean, worst / 0.1);
			g_assert_cmpfloat (worst, <, 0.2 * 0.1);
			g_assert_cmpfloat_with_epsilon (mean, 0.585, 0.01);
			g_assert_cmpfloat_with_epsilon (mean, first, 0.002);
		}
		g_assert_true (lrg_ground_balances (ground));
	}
}

/* A bucket fills, and when it is full it pushes. What it has is off the books of the ground. */
static void
test_bucket (void)
{
	g_autoptr(LrgGround) ground = make_ground (LRG_GROUND_SOIL_CLAY, 0.05);
	LrgGroundEdge        was = make_edge (0.0, -0.3, 1.0, 0.8);
	LrgGroundLedger      ledger;
	LrgGroundCut         cut;
	const gdouble        most = 600.0;
	gdouble              has = 0.0, pushed = 0.0;
	guint                i;

	for (i = 1; i <= 200; i++)
	{
		LrgGroundEdge now = make_edge (0.01 * i, -0.3, 1.0, 0.8);

		(void) lrg_ground_move_edge (ground, &was, &now, most - has, &cut);
		has += cut.taken;
		pushed += cut.pushed;
		if (has < most - 1.0)
			g_assert_cmpfloat (pushed, <, 0.01);
		was = now;
	}
	g_assert_cmpfloat_with_epsilon (has, most, 1e-3);
	g_assert_cmpfloat (pushed, >, 100.0);
	g_assert_true (lrg_ground_balances (ground));
	g_assert_true (lrg_ground_get_ledger (ground, 0, &ledger));
	g_assert_cmpfloat_with_epsilon (ledger.taken, has, 1e-3);
	/* emptied beside the hole all of it is back */
	g_assert_cmpfloat_with_epsilon (lrg_ground_pour (ground, 0.0, 3.0, 0.8, 0, has), has, 1e-3);
	g_assert_true (lrg_ground_get_ledger (ground, 0, &ledger));
	g_assert_cmpfloat_with_epsilon (ledger.present, ledger.natural, 2e-3);
}

/* What is higher than the face goes over it; and in one long step as in many short ones. */
static void
test_low (void)
{
	g_autoptr(LrgGround) ground = make_ground (LRG_GROUND_SOIL_SAND, 0.1);
	g_autoptr(LrgGround) other = make_ground (LRG_GROUND_SOIL_SAND, 0.1);
	LrgGroundEdge        a = make_edge (0.0, -0.5, 2.0, 0.2);
	LrgGroundEdge        b = make_edge (1.5, -0.5, 2.0, 0.2);
	LrgGroundCut         cut;
	gdouble              whole, parts = 0.0;
	guint                i;

	whole = lrg_ground_move_edge (ground, &a, &b, 0.0, &cut);
	g_assert_cmpfloat (cut.over, >, cut.pushed);
	g_assert_true (lrg_ground_balances (ground));
	for (i = 0; i < 15; i++)
	{
		a.at[0] = 0.1 * i;
		b.at[0] = 0.1 * (i + 1);
		parts += lrg_ground_move_edge (other, &a, &b, 0.0, NULL);
	}
	g_assert_cmpfloat_with_epsilon (whole / parts, 1.0, 0.02);
}

/* The floor holds without end; and numbers that are none do nothing. */
static void
test_errors (void)
{
	g_autoptr(LrgGround) ground = make_ground (LRG_GROUND_SOIL_SAND, 0.1);
	LrgGroundEdge        edge = make_edge (0.0, -3.0, 2.0, 0.5);
	LrgGroundEdge        bad[6];
	LrgGroundHold        hold;
	LrgGroundCut         cut;
	guint                i;

	g_assert_true (lrg_ground_feel_edge (ground, &edge, &hold));
	g_assert_cmpfloat (hold.back, ==, HUGE_VAL);
	for (i = 0; i < 6; i++)
		bad[i] = make_edge (0.0, -0.5, 2.0, 0.5);
	bad[0].at[1] = NAN;
	bad[1].width = 0.0;
	bad[2].height = -1.0;
	bad[3].ahead[0] = 0.5;
	bad[4].rake = 0.0;
	bad[5].tilt = INFINITY;
	edge = make_edge (0.5, -0.5, 2.0, 0.5);
	for (i = 0; i < 6; i++)
	{
		g_assert_false (lrg_ground_feel_edge (ground, &bad[i], &hold));
		g_assert_cmpfloat (hold.back, ==, 0.0);
		g_assert_cmpfloat (lrg_ground_move_edge (ground, &bad[i], &edge, 0.0, &cut), ==, 0.0);
		g_assert_cmpfloat (lrg_ground_move_edge (ground, &edge, &bad[i], 0.0, &cut), ==, 0.0);
	}
	g_assert_cmpfloat (lrg_ground_move_edge (ground, &edge, &edge, -1.0, &cut), ==, 0.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
}

/* 2000 edges that go anywhere: nothing is lost and nothing becomes no number. */
static void
test_random (void)
{
	g_autoptr(LrgGround) ground = make_ground (LRG_GROUND_SOIL_MUD, 0.1);
	GRand               *rand = g_rand_new_with_seed (77);
	gdouble              has = 0.0;
	guint                i;
	LrgGroundLedger      ledger;

	for (i = 0; i < 2000; i++)
	{
		LrgGroundEdge e[2];
		LrgGroundHold hold;
		LrgGroundCut  cut;
		guint         k;

		for (k = 0; k < 2; k++)
		{
			const gdouble turn = g_rand_double_range (rand, -G_PI, G_PI);

			e[k] = make_edge (g_rand_double_range (rand, -3.0, 3.0), g_rand_double_range (rand, -1.5, 0.8), 0.0, 0.0);
			e[k].at[2] = g_rand_double_range (rand, -3.0, 3.0);
			e[k].ahead[0] = cos (turn);
			e[k].ahead[1] = sin (turn);
			e[k].tilt = g_rand_double_range (rand, -0.3, 0.3);
			e[k].width = g_rand_double_range (rand, 0.01, 4.0);
			e[k].height = g_rand_double_range (rand, 0.05, 1.5);
			e[k].rake = g_rand_double_range (rand, 0.2, 2.4);
		}
		(void) lrg_ground_feel_edge (ground, &e[0], &hold);
		g_assert_true (hold.back >= 0.0 && !isnan (hold.up) && hold.down >= 0.0);
		(void) lrg_ground_move_edge (ground, &e[0], &e[1], i % 2 == 0 ? 0.0 : 50.0, &cut);
		has += cut.taken;
		if (i % 16 == 0)
			(void) lrg_ground_step (ground, 1.0 / 60.0);
		if (i % 100 == 0)
			g_assert_true (lrg_ground_balances (ground));
	}
	g_assert_true (lrg_ground_balances (ground));
	g_assert_true (lrg_ground_get_ledger (ground, 0, &ledger));
	g_assert_cmpfloat_with_epsilon (ledger.taken, has, 1e-2);
	g_rand_free (rand);
}

/* A plough: a blade of 3 m, 1 m high, turned by 35 degrees, 1 cm over a road.  @left: m of
 * snow behind it, @over: kg that ran over its top, @banks: m2 of snow over the old top on
 * the side that it is turned to and on the other. */
static void
plough (gdouble  snow,
        gdouble *left,
        gdouble *over,
        gdouble *banks)
{
	const gdouble        turn = 35.0 * G_PI / 180.0;
	g_autoptr(LrgGround) ground = NULL;
	LrgGroundEdge        was = make_edge (0.0, 0.01 - snow, 3.0, 1.0);
	LrgGroundLedger      ledger;
	guint                i;

	depth_of_soil = snow;
	ground = make_ground (LRG_GROUND_SOIL_SNOW, 0.1);
	was.ahead[0] = cos (turn);
	was.ahead[1] = sin (turn);
	*over = *left = banks[0] = banks[1] = 0.0;
	/* 20 m at 2 m/s */
	for (i = 1; i <= 600; i++)
	{
		LrgGroundEdge now = was;
		LrgGroundCut  cut;

		now.at[0] = i / 30.0;
		(void) lrg_ground_move_edge (ground, &was, &now, 0.0, &cut);
		(void) lrg_ground_step (ground, 1.0 / 60.0);
		*over += cut.over;
		was = now;
	}
	for (i = 0; i <= 16; i++)
		*left += (lrg_ground_get_height (ground, 15.0, -0.8 + 0.1 * i) + snow) / 17.0;
	for (i = 0; i < 25; i++)
	{
		banks[0] += 0.1 * MAX (lrg_ground_get_height (ground, 15.0, 1.0 + 0.1 * i), 0.0);
		banks[1] += 0.1 * MAX (lrg_ground_get_height (ground, 15.0, -1.0 - 0.1 * i), 0.0);
	}
	g_test_message ("%.2f m of snow: %.3f m left, %.0f kg over the top, banks %.3f and %.3f m2", snow, *left, *over, banks[0], banks[1]);
	g_assert_true (lrg_ground_balances (ground));
	g_assert_true (lrg_ground_get_ledger (ground, 0, &ledger));
	g_assert_cmpfloat (ledger.taken, ==, 0.0);
	depth_of_soil = 2.0;
}

static void
test_plough (void)
{
	gdouble left, over, banks[2];

	/* the road is free but for the gap, and the snow lies on one side */
	plough (0.10, &left, &over, banks);
	g_assert_cmpfloat (left, <, 0.02);
	g_assert_cmpfloat (banks[0], >, 0.05);
	g_assert_cmpfloat (banks[1], <, 0.02 * banks[0]);
	/* too much for this blade: it is full, and the rest runs over its top */
	plough (0.25, &left, &over, banks);
	g_assert_cmpfloat (over, >, 100.0);
	g_assert_cmpfloat (left, >, 0.05);
	g_assert_cmpfloat (left, <, 0.2);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ground-tool/force", test_force);
	g_test_add_func ("/ground-tool/blade", test_blade);
	g_test_add_func ("/ground-tool/askew", test_askew);
	g_test_add_func ("/ground-tool/plough", test_plough);
	g_test_add_func ("/ground-tool/bucket", test_bucket);
	g_test_add_func ("/ground-tool/low", test_low);
	g_test_add_func ("/ground-tool/errors", test_errors);
	g_test_add_func ("/ground-tool/random", test_random);
	return g_test_run ();
}
