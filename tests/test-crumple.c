/* test-crumple.c - a frame that yields: how deep, how hard, and where the energy goes
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define STEP (1.0 / 60.0)

/* The front and the tail of a car of the middle class.  The forces are a guess that the
 * first test holds beside crash tests. */
static LrgCrumple *
make_car (void)
{
	static const LrgCrumpleZone zones[] = {
		{ { 1.05, 0.55, 0.0 }, { 1.0, 0.0, 0.0 }, 0.95, { 0.6, 1.5 }, 4, { 2, 4 }, 260.0, 420000.0, 170000.0 },
		{ { -1.25, 0.6, 0.0 }, { -1.0, 0.0, 0.0 }, 0.80, { 0.6, 1.5 }, 4, { 2, 4 }, 150.0, 380000.0, 160000.0 }
	};
	g_autoptr(GError) error = NULL;
	LrgCrumple       *car = lrg_crumple_new ();

	g_assert_cmpint (lrg_crumple_add_zone (car, &zones[0], &error), ==, 0);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_crumple_add_zone (car, &zones[1], &error), ==, 1);
	g_assert_no_error (error);
	return car;
}

/* As a vehicle has it: with sides, that are thin. */
static LrgCrumple *
make_whole_car (void)
{
	static const LrgCrumpleZone sides[] = {
		{ { -0.1, 0.55, -0.57 }, { 0.0, 0.0, -1.0 }, 0.18, { 2.3, 0.6 }, 1, { 5, 2 }, 60.0, 195000.0, 135000.0 },
		{ { -0.1, 0.55, 0.57 }, { 0.0, 0.0, 1.0 }, 0.18, { 2.3, 0.6 }, 1, { 5, 2 }, 60.0, 195000.0, 135000.0 }
	};
	LrgCrumple *car = make_car ();
	guint       i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpint (lrg_crumple_add_zone (car, &sides[i], &error), ==, 2 + (gint) i);
		g_assert_no_error (error);
	}
	return car;
}

static void
make_cell (LrgCrumpleBody *cell,
           gdouble         x,
           gdouble         speed,
           gboolean        turned)
{
	const gdouble mass = 1500.0, inertia[3] = { 500.0, 2400.0, 2300.0 };
	guint         k;

	memset (cell, 0, sizeof *cell);
	cell->position[0] = x;
	cell->position[1] = 0.55;
	cell->center[1] = 0.55;
	cell->velocity[0] = speed;
	cell->axes[0] = cell->axes[8] = turned ? -1.0 : 1.0;
	cell->axes[4] = 1.0;
	cell->inv_mass = 1.0 / mass;
	for (k = 0; k < 3; k++)
		cell->inv_inertia[4 * k] = 1.0 / inertia[k];
}

/* A wall at x = 0 that looks back at the car; only nodes with Z above @from meet it. */
static LrgCrumpleTouch *
make_wall (LrgCrumple           *car,
           const LrgCrumpleBody *cell,
           gdouble               from)
{
	const guint      n = lrg_crumple_get_n_nodes (car);
	LrgCrumpleTouch *touches = g_new0 (LrgCrumpleTouch, n);
	guint            i;

	for (i = 0; i < n; i++)
	{
		gdouble at[3];

		g_assert_true (lrg_crumple_get_node (car, i, at, NULL, NULL));
		touches[i].body = cell->position[2] + at[2] > from ? 0 : -1;
		touches[i].normal[0] = -1.0;
		touches[i].friction = 0.3;
	}
	return touches;
}

typedef struct
{
	gdouble deepest;            /* m that the cell came nearer than the car is long */
	gdouble hardest;            /* m/s2, over a step */
	gdouble time;               /* s until it goes back */
	gdouble spin;
} Crash;

/* The front of the car stands 1.999 m before its middle. */
static void
hit (LrgCrumple     *car,
     LrgCrumpleBody *cell,
     gdouble         from,
     Crash          *out)
{
	LrgCrumpleBody wall;
	guint          i;

	memset (&wall, 0, sizeof wall);
	wall.axes[0] = wall.axes[4] = wall.axes[8] = 1.0;
	memset (out, 0, sizeof *out);
	for (i = 0; i < 30; i++)
	{
		g_autofree LrgCrumpleTouch *touches = make_wall (car, cell, from);
		const gdouble               before = cell->velocity[0];

		lrg_crumple_step (car, cell, touches, &wall, 1, STEP);
		out->hardest = MAX (out->hardest, (before - cell->velocity[0]) / STEP);
		out->deepest = MAX (out->deepest, cell->position[0] + 2.02);
		if (cell->velocity[0] > 0.0)
			out->time += STEP;
	}
	out->spin = cell->spin[1];
	/* a wall is a wall */
	g_assert_cmpfloat (wall.position[0], ==, 0.0);
}

static gdouble
find_energy (const LrgCrumpleBody *body,
             gdouble               spinning)
{
	return 0.5 / body->inv_mass * (body->velocity[0] * body->velocity[0] + body->velocity[1] * body->velocity[1] + body->velocity[2] * body->velocity[2])
	       + 0.5 * spinning * body->spin[1] * body->spin[1];
}

/* 56 km/h into a stiff wall, as in the US NCAP: cars of the middle class are crushed by
 * 0.45 to 0.75 m, are at rest after 60 to 100 ms, and feel 20 to 45 g at the worst. */
static void
test_wall (void)
{
	g_autoptr(LrgCrumple) car = make_car ();
	LrgCrumpleBody        cell;
	LrgCrumpleLedger      ledger;
	Crash                 crash;
	gdouble               before, after;
	gint64                begun;

	make_cell (&cell, -2.02, 56.0 / 3.6, FALSE);
	before = find_energy (&cell, 2400.0);
	begun = g_get_monotonic_time ();
	hit (car, &cell, -10.0, &crash);
	g_test_message ("%.2f ms a step", (g_get_monotonic_time () - begun) / 30e3);
	after = find_energy (&cell, 2400.0);
	lrg_crumple_get_ledger (car, &ledger);
	g_test_message ("crushed %.2f m, %.0f ms, %.1f g, back at %.2f m/s; %.0f of %.0f kJ bent, %.0f rubbed", crash.deepest, crash.time * 1e3, crash.hardest / 9.81, -cell.velocity[0], ledger.bent / 1e3, before / 1e3, ledger.rubbed / 1e3);
	g_assert_cmpfloat (crash.deepest, >, 0.45);
	g_assert_cmpfloat (crash.deepest, <, 0.75);
	g_assert_cmpfloat (crash.time, >, 0.055);
	g_assert_cmpfloat (crash.time, <, 0.105);
	g_assert_cmpfloat (crash.hardest / 9.81, >, 20.0);
	g_assert_cmpfloat (crash.hardest / 9.81, <, 45.0);
	/* it hardly springs back: 5 to 15 % of the speed */
	/* the middle of what such cars do, and how far they lie from it */
	physics_check ("crash", "56 km/h into a wall: the front gives", "US NCAP, cars of the middle class", "m", 0.60, crash.deepest, 0.15);
	physics_check ("crash", "Until it stands", "US NCAP, cars of the middle class", "ms", 80.0, crash.time * 1e3, 25.0);
	physics_check ("crash", "The hardest moment", "US NCAP, cars of the middle class", "g", 32.5, crash.hardest / 9.81, 12.5);
	g_assert_cmpfloat (cell.velocity[0], <=, 0.0);
	g_assert_cmpfloat (cell.velocity[0], >, -0.15 * 56.0 / 3.6);
	/* the energy is all there */
	g_assert_cmpfloat (fabs (ledger.bent + ledger.rubbed + after - before), <, 0.05 * before);
	g_assert_cmpfloat (ledger.bent, >, 0.6 * before);
	/* the nose went, the tail did not */
	g_assert_cmpfloat (lrg_crumple_get_crush (car, 0), >, 0.35);
	g_assert_cmpfloat (fabs (lrg_crumple_get_crush (car, 1)), <, 0.05);
}

/* Faster is deeper, and a walk's pace leaves nothing. */
static void
test_speeds (void)
{
	const gdouble speeds[] = { 0.5, 15.0, 30.0, 56.0, 80.0 };
	gdouble       last = 0.0;
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
	{
		g_autoptr(LrgCrumple) car = make_car ();
		LrgCrumpleBody        cell;
		Crash                 crash;
		gdouble               left;

		make_cell (&cell, -2.02, speeds[i] / 3.6, FALSE);
		hit (car, &cell, -10.0, &crash);
		left = lrg_crumple_get_crush (car, 0);
		g_test_message ("%.0f km/h: %.3f m deep, %.3f m stay, %.0f g", speeds[i], crash.deepest, left, crash.hardest / 9.81);
		if (i == 0)
			g_assert_cmpfloat (left, <, 0.003);
		else
			g_assert_cmpfloat (left, >, last + 0.02);
		last = left;
		/* never through the cell */
		g_assert_cmpfloat (crash.deepest, <, 0.95);
	}
}

/* Half of its front: deeper, and it turns towards the side that was hit. */
static void
test_offset (void)
{
	g_autoptr(LrgCrumple) whole = make_car ();
	g_autoptr(LrgCrumple) half = make_car ();
	LrgCrumpleBody        cell;
	Crash                 full, part;
	const gdouble         left[3] = { 1.9, 0.6, -0.7 }, right[3] = { 1.9, 0.6, 0.7 };
	gdouble               moved[2][3];

	make_cell (&cell, -2.02, 50.0 / 3.6, FALSE);
	hit (whole, &cell, -10.0, &full);
	g_assert_cmpfloat (fabs (full.spin), <, 0.02);
	make_cell (&cell, -2.02, 50.0 / 3.6, FALSE);
	hit (half, &cell, 0.05, &part);
	g_test_message ("whole %.2f m, half %.2f m, spin %.2f", full.deepest, part.deepest, part.spin);
	g_assert_cmpfloat (part.deepest, >, full.deepest + 0.05);
	/* and takes all of the zone there is: the cell feels that */
	g_assert_cmpfloat (part.deepest, <, 0.95);
	/* the wall at +Z pushes back there: the nose goes to +Z */
	g_assert_cmpfloat (part.spin, <, -0.3);
	lrg_crumple_follow (half, left, moved[0]);
	lrg_crumple_follow (half, right, moved[1]);
	g_assert_cmpfloat (moved[1][0], <, moved[0][0] - 0.15);
}

/* Two of the same meet as each would meet a wall, and none of the momentum is lost. */
static void
test_pair (void)
{
	g_autoptr(LrgCrumple) a = make_car ();
	g_autoptr(LrgCrumple) b = make_car ();
	LrgCrumpleBody        one, two;
	guint                 i;

	make_cell (&one, -2.2, 15.0, FALSE);
	make_cell (&two, 2.2, -10.0, TRUE);
	for (i = 0; i < 40; i++)
		lrg_crumple_step_pair (a, &one, b, &two, STEP);
	lrg_crumple_rest (a);
	lrg_crumple_rest (b);
	g_test_message ("%.3f and %.3f m/s, %.2f and %.2f m", one.velocity[0], two.velocity[0], lrg_crumple_get_crush (a, 0), lrg_crumple_get_crush (b, 0));
	g_assert_cmpfloat_with_epsilon (one.velocity[0] + two.velocity[0], 5.0, 0.15);
	g_assert_cmpfloat (one.velocity[0], <=, two.velocity[0] + 0.05);
	g_assert_cmpfloat (lrg_crumple_get_crush (a, 0), >, 0.2);
	/* the same cars share it */
	g_assert_cmpfloat_with_epsilon (lrg_crumple_get_crush (a, 0), lrg_crumple_get_crush (b, 0), 0.03);
}

/* It turns with the body; the engine does this with each of its steps. */
static void
turn_inertia (LrgCrumpleBody *body)
{
	static const gdouble inertia[3] = { 500.0, 2400.0, 2300.0 };
	guint                i, k, m;

	memset (body->inv_inertia, 0, sizeof body->inv_inertia);
	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++)
			for (m = 0; m < 3; m++)
				body->inv_inertia[3 * k + m] += body->axes[3 * i + k] * body->axes[3 * i + m] / inertia[i];
}

static gdouble
find_all_energy (const LrgCrumpleBody *body)
{
	gdouble own[3];
	guint   k;

	for (k = 0; k < 3; k++)
		own[k] = body->spin[0] * body->axes[3 * k] + body->spin[1] * body->axes[3 * k + 1] + body->spin[2] * body->axes[3 * k + 2];
	return 0.5 * 1500.0 * (body->velocity[0] * body->velocity[0] + body->velocity[1] * body->velocity[1] + body->velocity[2] * body->velocity[2])
	       + 0.5 * (500.0 * own[0] * own[0] + 2400.0 * own[1] * own[1] + 2300.0 * own[2] * own[2]);
}

/* What the loose nodes of a car have beside the momentum of its cell (kg m/s): by where they
 * are now and where they were a step ago. */
static void
add_loose (LrgCrumple           *car,
           const LrgCrumpleBody *cell,
           const gdouble        *was,
           gdouble               seconds,
           gdouble              *sum)
{
	/* 4 layers of 15 in each zone of make_car() */
	/* and one of 18 in the sides */
	static const gdouble mass[2] = { 260.0 / 60.0, 150.0 / 60.0 };
	guint                i, k;

	for (i = 0; i < lrg_crumple_get_n_nodes (car); i++)
	{
		gdouble at[3];

		g_assert_true (lrg_crumple_get_node (car, i, at, NULL, NULL));
		for (k = 0; k < 3; k++)
			sum[k] += (i < 150 ? mass[i / 75] : 60.0 / 18.0) * (cell->axes[k] * (at[0] - was[3 * i]) + cell->axes[3 + k] * (at[1] - was[3 * i + 1]) + cell->axes[6 + k] * (at[2] - was[3 * i + 2])) / seconds;
	}
}

/* However two meet: nothing runs away, no energy comes from nowhere, no momentum is lost. */
static void
test_any_pair (void)
{
	const guint rounds = g_test_thorough () ? 1000 : 40;
	guint       round, i, k;
	gdouble     most = 0.0;

	for (round = 0; round < rounds; round++)
	{
		g_autoptr(LrgCrumple) a = make_whole_car ();
		g_autoptr(LrgCrumple) b = make_whole_car ();
		LrgCrumpleBody        one, two;
		const gdouble         angle = g_test_rand_double_range (-G_PI, G_PI);
		const gdouble         step = round % 3 == 0 ? STEP : round % 3 == 1 ? 1.0 / 480.0 : 1.0 / 1440.0;
		const gdouble         fast[2] = { g_test_rand_double_range (2.0, 30.0), g_test_rand_double_range (0.0, 30.0) };
		gdouble               before, moves[3], loose[3];

		make_cell (&one, -2.7, fast[0], FALSE);
		make_cell (&two, 0.0, 0.0, FALSE);
		one.position[2] = g_test_rand_double_range (-1.2, 1.2);
		two.position[0] = 2.7;
		two.axes[0] = two.axes[8] = cos (angle);
		two.axes[2] = -sin (angle);
		two.axes[6] = sin (angle);
		two.velocity[0] = -fast[1];
		before = find_all_energy (&one) + find_all_energy (&two);
		for (i = 0; i * step < 0.25; i++)
		{
			gdouble was[2][3 * 222];
			guint   m;

			g_assert_cmpuint (lrg_crumple_get_n_nodes (a), ==, 222);
			for (m = 0; m < 222; m++)
			{
				g_assert_true (lrg_crumple_get_node (a, m, was[0] + 3 * m, NULL, NULL));
				g_assert_true (lrg_crumple_get_node (b, m, was[1] + 3 * m, NULL, NULL));
			}
			turn_inertia (&one);
			turn_inertia (&two);
			lrg_crumple_step_pair (a, &one, b, &two, step);
			memset (loose, 0, sizeof loose);
			add_loose (a, &one, was[0], step, loose);
			add_loose (b, &two, was[1], step, loose);
			for (k = 0; k < 3; k++)
				g_assert_true (isfinite (one.velocity[k]) && isfinite (two.velocity[k]) && isfinite (one.spin[k]) && isfinite (two.spin[k]));
			most = MAX (most, (find_all_energy (&one) + find_all_energy (&two)) / before);
			g_assert_cmpfloat (find_all_energy (&one) + find_all_energy (&two), <, 1.1 * before);
		}
		lrg_crumple_rest (a);
		lrg_crumple_rest (b);
		if (g_test_verbose ())
			g_test_message ("%u: %.2f rad, %.2f m aside, %.1f and %.1f m/s: lost %.2f %.2f %.2f, loose %.2f %.2f %.2f, crush %.2f %.2f", round, angle, one.position[2], fast[0], fast[1],
			                one.velocity[0] + two.velocity[0] - fast[0] + fast[1], one.velocity[1] + two.velocity[1], one.velocity[2] + two.velocity[2], loose[0] / 1500.0, loose[1] / 1500.0, loose[2] / 1500.0,
			                lrg_crumple_get_crush (a, 0), lrg_crumple_get_crush (b, round % 2));
		for (k = 0; k < 3; k++)
		{
			/* torn parts still have some of it */
			moves[k] = one.velocity[k] + two.velocity[k] + loose[k] / 1500.0 - (k == 0 ? fast[0] - fast[1] : 0.0);
			g_assert_cmpfloat (fabs (moves[k]), <, 0.04 * (fast[0] + fast[1]) + 0.1);
		}
	}
	g_test_message ("%u pairs, the most energy ever %.3f of what they had", rounds, most);
}

/* What it runs into is pushed. */
static void
test_pushes (void)
{
	g_autoptr(LrgCrumple) car = make_car ();
	LrgCrumpleBody        cell, block;
	guint                 i;

	make_cell (&cell, -2.02, 12.0, FALSE);
	memset (&block, 0, sizeof block);
	block.axes[0] = block.axes[4] = block.axes[8] = 1.0;
	block.position[0] = 0.5;
	block.position[1] = 0.55;
	block.inv_mass = 1.0 / 1500.0;
	for (i = 0; i < 3; i++)
		block.inv_inertia[4 * i] = 1.0 / 1000.0;
	for (i = 0; i < 40; i++)
	{
		g_autofree LrgCrumpleTouch *touches = make_wall (car, &cell, -10.0);
		guint                       k;

		for (k = 0; k < lrg_crumple_get_n_nodes (car); k++)
			touches[k].point[0] = block.position[0] - 0.5;
		lrg_crumple_step (car, &cell, touches, &block, 1, STEP);
	}
	g_assert_cmpfloat_with_epsilon (cell.velocity[0] + block.velocity[0], 12.0, 0.3);
	g_assert_cmpfloat (block.velocity[0], >, 5.8);
}

/* A car that only flies changes nothing, turning too. */
static void
test_quiet (void)
{
	g_autoptr(LrgCrumple) car = make_car ();
	LrgCrumpleBody        cell;
	LrgCrumpleLedger      ledger;
	guint                 i;

	make_cell (&cell, 0.0, 30.0, FALSE);
	for (i = 0; i < 60; i++)
		lrg_crumple_step (car, &cell, NULL, NULL, 0, STEP);
	lrg_crumple_get_ledger (car, &ledger);
	g_assert_cmpfloat (ledger.bent, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (cell.velocity[0], 30.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (cell.position[0], 30.0, 1e-9);
	g_assert_cmpfloat (lrg_crumple_get_speed (car), <, 1e-6);
	for (i = 0; i < lrg_crumple_get_n_nodes (car); i++)
	{
		gdouble at[3], first[3];
		guint   k;

		g_assert_true (lrg_crumple_get_node (car, i, at, first, NULL));
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (at[k], first[k], 1e-9);
	}
	g_assert_false (lrg_crumple_get_node (car, i, NULL, NULL, NULL));
	cell.spin[1] = 3.0;
	for (i = 0; i < 60; i++)
		lrg_crumple_step (car, &cell, NULL, NULL, 0, STEP);
	lrg_crumple_get_ledger (car, &ledger);
	g_assert_cmpfloat (ledger.bent, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (cell.spin[1], 3.0, 0.15);
}

static GBytes *
save (LrgCrumple *car)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (car), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* In the middle of a crash: saved, loaded and gone on is the same to the bit. */
static void
test_state (void)
{
	g_autoptr(LrgCrumple) car = make_car ();
	g_autoptr(LrgCrumple) other = make_car ();
	g_autoptr(GBytes)     fresh = save (car);
	g_autoptr(GBytes)     middle = NULL, end = NULL, again = NULL, reset = NULL;
	LrgCrumpleBody        cell, kept, wall;
	const guint8         *data;
	gsize                 size, cut;
	guint                 i;

	memset (&wall, 0, sizeof wall);
	wall.axes[0] = wall.axes[4] = wall.axes[8] = 1.0;
	make_cell (&cell, -2.02, 14.0, FALSE);
	for (i = 0; i < 10; i++)
	{
		g_autofree LrgCrumpleTouch *touches = NULL;

		if (i == 3)
		{
			g_autoptr(LrgStateBuffer) buffer = NULL;
			g_autoptr(GError)         error = NULL;

			middle = save (car);
			kept = cell;
			buffer = lrg_state_buffer_new_from_bytes (middle);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), buffer, &error));
			g_assert_no_error (error);
		}
		touches = make_wall (car, &cell, -10.0);
		lrg_crumple_step (car, &cell, touches, &wall, 1, STEP);
		if (i >= 3)
			lrg_crumple_step (other, &kept, touches, &wall, 1, STEP);
	}
	g_assert_true (memcmp (&cell, &kept, sizeof cell) == 0);
	end = save (car);
	again = save (other);
	g_assert_true (g_bytes_equal (end, again));
	/* cut short or of another frame: refused, and nothing has changed */
	data = g_bytes_get_data (middle, &size);
	for (cut = 0; cut < size; cut += 97)
	{
		g_autoptr(GBytes)         part = g_bytes_new (data, cut);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (part);
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), buffer, &error));
		g_assert_nonnull (error);
	}
	{
		g_autoptr(LrgCrumple)     empty = lrg_crumple_new ();
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (middle);
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (empty), buffer, &error));
		g_assert_nonnull (error);
	}
	g_clear_pointer (&again, g_bytes_unref);
	again = save (other);
	g_assert_true (g_bytes_equal (end, again));
	/* as new */
	lrg_crumple_reset (car);
	reset = save (car);
	g_assert_true (g_bytes_equal (fresh, reset));
}

static void
test_wrong (void)
{
	const LrgCrumpleZone  good = { { 1.0, 0.5, 0.0 }, { 1.0, 0.0, 0.0 }, 0.9, { 0.6, 1.5 }, 4, { 2, 4 }, 200.0, 4e5, 2e5 };
	g_autoptr(LrgCrumple) car = lrg_crumple_new ();
	g_autoptr(GError)     full = NULL;
	guint                 i;

	for (i = 0; i < 12; i++)
	{
		g_autoptr(GError) error = NULL;
		LrgCrumpleZone    zone = good;

		switch (i)
		{
		case 0: zone.base[1] = NAN; break;
		case 1: zone.out[1] = 1.0; break;
		case 2: zone.out[0] = 0.5; break;
		case 3: zone.out[0] = 0.0; break;
		case 4: zone.depth = 0.0; break;
		case 5: zone.across[1] = -1.0; break;
		case 6: zone.layers = 0; break;
		case 7: zone.cells[0] = 13; break;
		case 8: zone.mass = 0.0; break;
		case 9: zone.force = INFINITY; break;
		case 10: zone.force_out = 0.0; break;
		default: zone.depth = NAN; break;
		}
		g_assert_false (lrg_crumple_zone_check (&zone, NULL));
		g_assert_cmpint (lrg_crumple_add_zone (car, &zone, &error), ==, -1);
		g_assert_error (error, LRG_CRUMPLE_ERROR, LRG_CRUMPLE_ERROR_ZONE);
	}
	g_assert_cmpuint (lrg_crumple_get_n_zones (car), ==, 0);
	g_assert_cmpuint (lrg_crumple_get_n_nodes (car), ==, 0);
	g_assert_true (lrg_crumple_zone_check (&good, &full));
	g_assert_no_error (full);
	while (lrg_crumple_add_zone (car, &good, &full) >= 0)
		;
	g_assert_error (full, LRG_CRUMPLE_ERROR, LRG_CRUMPLE_ERROR_FULL);
	g_assert_cmpuint (lrg_crumple_get_n_nodes (car), <=, LRG_CRUMPLE_MOST_NODES);
}

/* A point goes with the nodes around it, and one in the cell with none. */
static void
test_follow (void)
{
	g_autoptr(LrgCrumple) car = make_car ();
	const gdouble         inside[3] = { 0.0, 0.8, 0.2 };
	LrgCrumpleBody        cell;
	Crash                 crash;
	gdouble               out[3];
	guint                 i, k;

	make_cell (&cell, -2.02, 13.0, FALSE);
	hit (car, &cell, -10.0, &crash);
	lrg_crumple_follow (car, inside, out);
	g_assert_cmpfloat (out[0], ==, 0.0);
	for (i = 0; i < lrg_crumple_get_n_nodes (car); i++)
	{
		gdouble at[3], first[3];

		g_assert_true (lrg_crumple_get_node (car, i, at, first, NULL));
		lrg_crumple_follow (car, first, out);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (out[k], at[k] - first[k], 1e-9);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/crumple/wall", test_wall);
	g_test_add_func ("/crumple/speeds", test_speeds);
	g_test_add_func ("/crumple/offset", test_offset);
	g_test_add_func ("/crumple/pair", test_pair);
	g_test_add_func ("/crumple/any-pair", test_any_pair);
	g_test_add_func ("/crumple/pushes", test_pushes);
	g_test_add_func ("/crumple/quiet", test_quiet);
	g_test_add_func ("/crumple/state", test_state);
	g_test_add_func ("/crumple/wrong", test_wrong);
	g_test_add_func ("/crumple/follow", test_follow);
	return g_test_run ();
}
