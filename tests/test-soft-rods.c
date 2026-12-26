/* test-soft-rods.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftRods against beams, columns, twisted bars and coils that somebody worked out.
 * What is allowed was written down before the first result.
 */

#include "lrg-soft-test.h"

#define AREA(r)   (G_PI * (r) * (r))
#define MOMENT(r) (0.25 * G_PI * (r) * (r) * (r) * (r))

static void
get_point (LrgSoftRods *rods,
           guint        point,
           gdouble     *out)
{
	const gfloat *x = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), NULL);
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = x[3 * point + k];
}

/* a load of @force N on the last node */
static void
load_end (LrgSoftRods *rods,
          guint        n,
          gdouble      half_piece,
          gdouble      force)
{
	g_autofree gfloat *f = g_new0 (gfloat, 3 * n);

	f[3 * n - 2] = (gfloat) (-force / half_piece);
	g_assert_true (lrg_soft_rods_set_force (rods, f, 3 * n));
}

/* a bar held at x = 0; how far its end is down after it came to rest */
static gdouble
find_sag (gdouble  radius,
          guint    n,
          guint    substeps,
          gdouble  gravity,
          gdouble  force,
          gdouble *out_x)
{
	g_autoptr(LrgStuff)     steel = soft_stuff (7850, 2.1e11, 0.29, 1.0);
	g_autoptr(LrgSoftWorld) world = soft_world (gravity, substeps);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (steel);
	gdouble                 end[3];

	soft_bar (rods, 1.0, radius, n);
	g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0));
	if (force > 0.0)
		load_end (rods, n, 0.5 / (n - 1.0), force);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	soft_run (world, NULL, 10.0);
	get_point (rods, n - 1, end);
	if (out_x != NULL)
		*out_x = end[0];
	return -end[1];
}

static void
test_cantilever (void)
{
	const gdouble r = 0.004, stiff = 2.1e11 * MOMENT (r), weight = 7850 * AREA (r) * 9.81;

	physics_check ("soft", "steel bar of 8 mm held at one end, its own weight", "w L^4 / 8 E I", "mm", 1e3 * weight / (8 * stiff), 1e3 * find_sag (r, 21, 4, 9.81, 0, NULL), 0.01 * 1e3 * weight / (8 * stiff));
	physics_check ("soft", "the same with 0.5 N at its end alone", "F L^3 / 3 E I", "mm", 1e3 * 0.5 / (3 * stiff), 1e3 * find_sag (r, 21, 4, 0, 0.5, NULL), 0.01 * 1e3 * 0.5 / (3 * stiff));
}

/* A bar of length 1 and stiffness 1 bent by a load @p across its end: turn'' = -p cos turn,
 * turn (0) = 0, turn' (1) = 0.  Shooting with Runge and Kutta. */
static void
bend_elastica (gdouble  p,
               gdouble *out_x,
               gdouble *out_y)
{
	gdouble low = 0.0, high = p, x = 0.0, y = 0.0;
	guint   i, j, s;

	for (i = 0; i < 60; i++)
	{
		gdouble turn = 0.0, bend = 0.5 * (low + high);

		x = y = 0.0;
		for (j = 0; j < 2000; j++)
		{
			const gdouble h = 1.0 / 2000;
			gdouble       k[4][4];

			for (s = 0; s < 4; s++)
			{
				const gdouble at = s == 0 ? 0.0 : s < 3 ? 0.5 * h : h;
				const gdouble t = turn + (s > 0 ? at * k[s - 1][0] : 0.0);

				k[s][0] = bend + (s > 0 ? at * k[s - 1][1] : 0.0);
				k[s][1] = -p * cos (t);
				k[s][2] = cos (t);
				k[s][3] = sin (t);
			}
			turn += h / 6 * (k[0][0] + 2 * k[1][0] + 2 * k[2][0] + k[3][0]);
			bend += h / 6 * (k[0][1] + 2 * k[1][1] + 2 * k[2][1] + k[3][1]);
			x += h / 6 * (k[0][2] + 2 * k[1][2] + 2 * k[2][2] + k[3][2]);
			y += h / 6 * (k[0][3] + 2 * k[1][3] + 2 * k[2][3] + k[3][3]);
		}
		if (bend > 0.0)
			high = 0.5 * (low + high);
		else
			low = 0.5 * (low + high);
	}
	*out_x = x;
	*out_y = y;
}

static void
test_elastica (void)
{
	const gdouble r = 0.001, stiff = 2.1e11 * MOMENT (r);
	const gdouble loads[2] = { 2.0, 10.0 };
	guint         i;

	for (i = 0; i < 2; i++)
	{
		gdouble x, y, end = 0.0, down = find_sag (r, 41, 4, 0, loads[i] * stiff, &end);

		bend_elastica (loads[i], &x, &y);
		physics_check ("soft", physics_words ("wire of 1 m bent far by F L^2 / E I = %g: down", loads[i]), "elastica, integrated in the test", "m", y, down, 0.01);
		physics_check ("soft", physics_words ("the same, %g: how far its end comes in", loads[i]), "elastica, integrated in the test", "m", 1.0 - x, 1.0 - end, 0.01);
	}
}

/* Hz of the end after it was let go in a certain shape */
static gdouble
find_note (guint    substeps,
           gdouble  low,
           gdouble *out_kept)
{
	g_autoptr(LrgStuff)     steel = soft_stuff (7850, 2.1e11, 0.29, 0.0);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, substeps);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (steel);
	gfloat                  points[3 * 31] = { 0.0f };
	gdouble                 before = 0.0, first = 0.0, last = 0.0, now, most = 0.0, late = 0.0;
	guint                   i, times = 0;
	const gdouble           part = cosh (low) + cos (low);
	const gdouble           s = part / (sinh (low) + sin (low));

	soft_bar (rods, 1.0, 0.002, 31);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	for (i = 0; i < 31; i++)
	{
		const gdouble x = i / 30.0;

		points[3 * i] = (gfloat) x;
		points[3 * i + 1] = (gfloat) (0.005 * (cosh (low * x) - cos (low * x) - s * (sinh (low * x) - sin (low * x))));
	}
	g_assert_true (lrg_soft_rods_place (rods, 0, points, 31));
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	for (i = 1; i <= 300; i++)
	{
		gdouble end[3];

		lrg_soft_world_step (world, FRAME);
		get_point (rods, 30, end);
		now = end[1];
		if (i <= 60)
			most = MAX (most, fabs (now));
		if (i > 240)
			late = MAX (late, fabs (now));
		if (before < 0.0 && now >= 0.0)
		{
			last = (i - now / (now - before)) * FRAME;
			if (times++ == 0)
				first = last;
		}
		before = now;
	}
	if (out_kept != NULL)
		*out_kept = late / most;
	return (times - 1) / (last - first);
}

static void
test_notes (void)
{
	const gdouble r = 0.002, unit = sqrt (2.1e11 * MOMENT (r) / (7850 * AREA (r))) / (2 * G_PI);
	gdouble       kept = 0.0;

	physics_check ("soft", "first note of a steel wire of 4 mm, 1 m, held at one end", "1.8751^2 sqrt (E I / m L^4) / 2 pi", "Hz", 1.8751 * 1.8751 * unit, find_note (4, 1.8751, &kept), 0.02 * 1.8751 * 1.8751 * unit);
	physics_check ("soft", "how much of that swing is there after 4 s, without damping", "all of it", "1", 1.0, kept, 0.2);
	physics_check ("soft", "its second note, 16 substeps", "4.6941^2 sqrt (E I / m L^4) / 2 pi", "Hz", 4.6941 * 4.6941 * unit, find_note (16, 4.6941, NULL), 0.05 * 4.6941 * 4.6941 * unit);
}

static void
test_twist (void)
{
	g_autoptr(LrgStuff)     steel = soft_stuff (7850, 2.1e11, 0.29, 1.0);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, 4);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (steel);
	const gdouble           r = 0.005, stiff = 2.1e11 / 2.58 * 2.0 * MOMENT (r);
	gfloat                  matrix[16];
	gdouble                 moment[3];
	guint                   i;

	soft_bar (rods, 1.0, r, 21);
	soft_matrix (0, 0, 0, matrix);
	lrg_soft_rods_set_frame (rods, 1, matrix);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, 1);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	/* half a turn in a second, about x */
	for (i = 1; i <= 60; i++)
	{
		const gfloat a = (gfloat) (G_PI * i / 60.0);

		matrix[5] = matrix[10] = cosf (a);
		matrix[6] = sinf (a);
		matrix[9] = -sinf (a);
		lrg_soft_rods_set_frame (rods, 1, matrix);
		lrg_soft_world_step (world, FRAME);
	}
	soft_run (world, NULL, 3.0);
	lrg_soft_rods_get_load (rods, 0, 0.5, NULL, moment);
	physics_check ("soft", "steel bar of 10 mm, 1 m, turned by half a turn", "G J t / L", "N m", stiff * G_PI, moment[0], 0.01 * stiff * G_PI);
}

/* a weight on the end of a bar that is a body, and a bar that stands under one */
static void
test_pull_and_push (void)
{
	const gdouble r = 0.001, section = 2.1e11 * AREA (r), critical = G_PI * G_PI * 2.1e11 * MOMENT (r) / 4.0;
	gdouble       side[2];
	guint         i;

	{
		g_autoptr(LrgStuff)         steel = soft_stuff (7850, 2.1e11, 0.29, 0.5);
		g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
		g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
		g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (steel);
		const guint                 body = soft_box (physics, 100, 0.1, 0.1, 0.1, 0, -1.1, 0);
		gfloat                      points[3 * 11] = { 0.0f }, thick = (gfloat) r, at[3];

		for (i = 0; i < 11; i++)
			points[3 * i + 1] = -0.1f * (gfloat) i;
		lrg_soft_rods_add (rods, points, 11, &thick, 1);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
		g_assert_true (lrg_soft_rods_hold_body (rods, 0, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, body));
		soft_run (world, physics, 5.0);
		soft_place (physics, body, at);
		physics_check ("soft", "100 kg on a wire of 2 mm that weighs 25 g: how much longer it is", "m g L / E A", "mm", 1e3 * 981 / section, 1e3 * (-1.1 - at[1]), 0.02 * 1e3 * 981 / section);
	}
	/* a column a little off the straight, with 0.95 and 1.05 of what it bears */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgStuff)     steel = soft_stuff (7850, 2.1e11, 0.29, 1.0);
		g_autoptr(LrgSoftWorld) world = soft_world (0.0, 4);
		g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (steel);
		gfloat                  points[3 * 21] = { 0.0f }, thick = (gfloat) r;
		gdouble                 end[3];
		guint                   j;

		for (j = 0; j < 21; j++)
		{
			points[3 * j + 1] = 0.05f * (gfloat) j;
			points[3 * j] = 0.001f * points[3 * j + 1] * points[3 * j + 1];
		}
		lrg_soft_rods_add (rods, points, 21, &thick, 1);
		lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
		load_end (rods, 21, 0.025, critical * (i == 0 ? 0.95 : 1.05));
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		soft_run (world, NULL, 20.0);
		get_point (rods, 20, end);
		side[i] = fabs (end[0]);
	}
	g_test_message ("a column goes %.4f m aside under 0.95 and %.4f m under 1.05 of Euler's load", side[0], side[1]);
	g_assert_cmpfloat (side[0], <, 0.05);
	g_assert_cmpfloat (side[1], >, 0.25);
}

/* what a test in the table says must not hang on how finely one looks */
static void
test_fineness (void)
{
	const gdouble r = 0.002, exact = 7850 * AREA (r) * 9.81 / (8 * 2.1e11 * MOMENT (r));

	physics_check ("soft", "a bar of 5 pieces instead of 20: its sag", "w L^4 / 8 E I", "mm", 1e3 * exact, 1e3 * find_sag (r, 6, 4, 9.81, 0, NULL), 0.05 * 1e3 * exact);
	physics_check ("soft", "of 40 pieces with 1 substep", "w L^4 / 8 E I", "mm", 1e3 * exact, 1e3 * find_sag (r, 41, 1, 9.81, 0, NULL), 0.01 * 1e3 * exact);
	physics_check ("soft", "of 40 pieces with 16 substeps", "w L^4 / 8 E I", "mm", 1e3 * exact, 1e3 * find_sag (r, 41, 16, 9.81, 0, NULL), 0.01 * 1e3 * exact);
}

/* a coil that is nothing but a wire, pressed and pulled along its axis */
static LrgSoftRods *
make_coil (const LrgStuff *stuff,
           gdouble         wire,
           gdouble         width,
           gdouble         turns,
           gdouble         height)
{
	LrgSoftRods       *rods = lrg_soft_rods_new (stuff);
	const guint        n = (guint) (turns * 20) + 1;
	g_autofree gfloat *points = g_new (gfloat, 3 * n);
	const gfloat       r = (gfloat) (0.5 * wire);
	guint              i;

	for (i = 0; i < n; i++)
	{
		const gdouble a = 2 * G_PI * turns * i / (n - 1.0);

		points[3 * i] = (gfloat) (0.5 * width * cos (a));
		points[3 * i + 1] = (gfloat) (height * i / (n - 1.0));
		points[3 * i + 2] = (gfloat) (0.5 * width * sin (a));
	}
	g_assert_cmpuint (lrg_soft_rods_add (rods, points, n, &r, 1), ==, 0);
	return rods;
}

/* how much it presses back when its upper end is @down lower, and how far its middle is off
 * the axis */
static gdouble
press_coil (LrgSoftRods *rods,
            gdouble      height,
            gdouble      width,
            gdouble      down,
            gdouble      seconds,
            gdouble     *out_aside)
{
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, 4);
	gfloat                  matrix[16];
	const gfloat           *x;
	gdouble                 force[3], middle[2] = { 0.0, 0.0 };
	const gdouble           length = lrg_soft_rods_get_length (rods, 0);
	guint                   i, n, k;

	soft_matrix (0, height, 0, matrix);
	lrg_soft_rods_set_frame (rods, 1, matrix);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, 1);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	for (i = 1; i <= 60; i++)
	{
		/* and a breath aside, so that it need not stand on its head */
		soft_matrix (1e-4 * width, height - down * i / 60.0, 0, matrix);
		lrg_soft_rods_set_frame (rods, 1, matrix);
		lrg_soft_world_step (world, FRAME);
	}
	soft_run (world, NULL, seconds);
	lrg_soft_rods_get_load (rods, 0, 0.5 * length, force, NULL);
	x = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), &n);
	n /= 3;
	/* the mean of the turn in the middle */
	for (i = 0; i < 20; i++)
		for (k = 0; k < 2; k++)
			middle[k] += x[3 * (n / 2 - 10 + i) + 2 * k] / 20.0;
	if (out_aside != NULL)
		*out_aside = hypot (middle[0], middle[1]);
	lrg_soft_world_remove (world, LRG_SOFT_THING (rods));
	return fabs (force[1]);
}

static void
test_coil (void)
{
	g_autoptr(LrgStuff)    steel = soft_stuff (7850, 2.1e11, 0.29, 0.5);
	g_autoptr(LrgSoftRods) coil = make_coil (steel, 0.002, 0.02, 6, 0.04);
	const gdouble          shear = 2.1e11 / 2.58, rate = shear * pow (0.002, 4) / (8 * pow (0.02, 3) * 6);

	physics_check ("soft", "a wire of 2 mm wound to a coil of 20 mm, 6 turns, pressed by 5 mm", "G d^4 / 8 D^3 n", "N", rate * 0.005, press_coil (coil, 0.04, 0.02, 0.005, 1.0, NULL), 0.05 * rate * 0.005);
}

/* Haringx: a coil is a column that is soft in bending and in shear, and gets shorter.  With
 * both ends held level it goes aside at a deflection of
 *     L0 c1 (1 - sqrt (1 - c2 / s^2)),  s = L0 / (2 D),
 *     c1 = E / (2 (E - G)),  c2 = 2 pi^2 (E - G) / (2 G + E) */
static void
test_coil_buckles (void)
{
	g_autoptr(LrgStuff) steel = soft_stuff (7850, 2.1e11, 0.29, 1.0);
	const gdouble       stiff = 2.1e11, shear = stiff / 2.58, width = 0.02, height = 0.16;
	const gdouble       c1 = stiff / (2 * (stiff - shear)), c2 = 2 * G_PI * G_PI * (stiff - shear) / (2 * shear + stiff);
	const gdouble       slender = 0.5 * height / width, critical = height * c1 * (1 - sqrt (1 - c2 / (slender * slender)));
	gdouble             low = 0.4 * critical, high = 1.8 * critical;
	guint               i;

	for (i = 0; i < 5; i++)
	{
		g_autoptr(LrgSoftRods) coil = make_coil (steel, 0.002, width, 16, height);
		gdouble                aside = 0.0;

		press_coil (coil, height, width, 0.5 * (low + high), 4.0, &aside);
		if (aside > 0.1 * width)
			high = 0.5 * (low + high);
		else
			low = 0.5 * (low + high);
	}
	physics_check ("soft", "a coil 8 times as long as wide goes aside when it is pressed by", "Haringx 1948", "mm", 1e3 * critical, 1e3 * 0.5 * (low + high), 0.15 * 1e3 * critical);
}

/* ==== what one can do with them ==== */

static void
test_add (void)
{
	g_autoptr(LrgStuff)    stuff = soft_stuff (1000, 1e7, 0.3, 0.1);
	g_autoptr(LrgSoftRods) rods = lrg_soft_rods_new (stuff);
	const gfloat           bad[6] = { 0, 0, 0, 0, 0, 0 }, lost[6] = { 0, 0, 0, NAN, 0, 0 }, r = 0.01f, none = 0.0f;
	const gfloat           radii[5] = { 0.02f, 0.015f, 0.01f, 0.005f, 0.002f };
	gfloat                 points[15] = { 0.0f };
	guint                  first, n, i, layout;

	g_assert_null (lrg_soft_thing_get_points (LRG_SOFT_THING (rods), &n));
	g_assert_cmpuint (n, ==, 0);
	g_assert_cmpuint (lrg_soft_rods_add (rods, bad, 2, &r, 1), ==, LRG_SOFT_NO_STRAND);
	g_assert_cmpuint (lrg_soft_rods_add (rods, lost, 2, &r, 1), ==, LRG_SOFT_NO_STRAND);
	g_assert_cmpuint (lrg_soft_rods_add (rods, bad, 1, &r, 1), ==, LRG_SOFT_NO_STRAND);
	for (i = 0; i < 5; i++)
		points[3 * i + 1] = 0.1f * (gfloat) i;
	g_assert_cmpuint (lrg_soft_rods_add (rods, points, 5, &none, 1), ==, LRG_SOFT_NO_STRAND);
	g_assert_cmpuint (lrg_soft_rods_add (rods, points, 5, radii, 4), ==, LRG_SOFT_NO_STRAND);
	layout = lrg_soft_rods_get_layout (rods);
	g_assert_cmpuint (lrg_soft_rods_add (rods, points, 5, radii, 5), ==, 0);
	g_assert_cmpuint (lrg_soft_rods_add (rods, points, 3, &r, 1), ==, 1);
	g_assert_cmpuint (lrg_soft_rods_get_layout (rods), !=, layout);
	g_assert_cmpuint (lrg_soft_rods_get_n_strands (rods), ==, 2);
	g_assert_true (lrg_soft_rods_get_strand (rods, 1, &first, &n));
	g_assert_cmpuint (first, ==, 5);
	g_assert_cmpuint (n, ==, 3);
	g_assert_cmpfloat_with_epsilon (lrg_soft_rods_get_length (rods, 0), 0.4, 1e-6);
	g_assert_cmpfloat (lrg_soft_rods_get_radii (rods, &n)[4], ==, 0.002f);
	g_assert_cmpuint (n, ==, 8);
	/* z of the frames is along them */
	{
		const gfloat *q = lrg_soft_rods_get_frames (rods, &n);
		const gfloat  z[3] = { 0, 0, 1 };
		gfloat        way[3];

		g_assert_cmpuint (n, ==, 32);
		lrg_math3d_quat_rotate_vector (q + 8, z, way);
		g_assert_cmpfloat_with_epsilon (way[1], 1.0f, 1e-5f);
	}
	/* the first strand goes, the number of the other stays */
	g_assert_true (lrg_soft_rods_remove (rods, 0));
	g_assert_false (lrg_soft_rods_remove (rods, 0));
	g_assert_false (lrg_soft_rods_get_strand (rods, 0, NULL, NULL));
	g_assert_true (lrg_soft_rods_get_strand (rods, 1, &first, &n));
	g_assert_cmpuint (first, ==, 0);
	g_assert_cmpfloat (lrg_soft_rods_get_length (rods, 0), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_soft_thing_get_mass (LRG_SOFT_THING (rods)), 1000 * AREA (0.01) * 0.2, 1e-6);
	g_assert_true (lrg_stuff_ask (lrg_soft_thing_get_stuff (LRG_SOFT_THING (rods)), "density") == 1000.0);
}

/* a curl hangs down in the shape it was made with when nothing pulls at it, and straighter
 * the heavier and wetter it is */
static void
test_curl (void)
{
	g_autoptr(LrgStuff)     hair = soft_stuff (1320, 4e9, 0.35, 0.3);
	g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (hair);
	gfloat                  points[3 * 41], r = 1e-4f, water = 4e-4f, off = -1.0f;
	gdouble                 end[3], dry, wet, smooth;
	guint                   i;

	for (i = 0; i < 41; i++)
	{
		points[3 * i] = 0.01f * (cosf (0.5f * (gfloat) i) - 1.0f);
		points[3 * i + 1] = -0.004f * (gfloat) i;
		points[3 * i + 2] = 0.01f * sinf (0.5f * (gfloat) i);
	}
	lrg_soft_rods_add (rods, points, 41, &r, 1);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	soft_run (world, NULL, 4.0);
	get_point (rods, 40, end);
	dry = -end[1];
	g_assert_false (lrg_soft_rods_set_extra_mass (rods, 0, &off, 1));
	g_assert_false (lrg_soft_rods_set_extra_mass (rods, 1, &water, 1));
	g_assert_true (lrg_soft_rods_set_extra_mass (rods, 0, &water, 1));
	soft_run (world, NULL, 4.0);
	get_point (rods, 40, end);
	wet = -end[1];
	g_assert_false (lrg_soft_rods_set_softness (rods, 0, -1.0, 1.0));
	g_assert_true (lrg_soft_rods_set_softness (rods, 0, 0.4, 0.1));
	soft_run (world, NULL, 4.0);
	get_point (rods, 40, end);
	smooth = -end[1];
	g_test_message ("a curl of %.3f m along its axis hangs down %.3f m, wet %.3f m, wet and limp %.3f m; it is %.3f m long", 0.16, dry, wet, smooth, lrg_soft_rods_get_length (rods, 0));
	g_assert_cmpfloat (dry, >, 0.16);
	g_assert_cmpfloat (wet, >, dry + 0.005);
	g_assert_cmpfloat (smooth, >, wet);
	/* and it does not get longer than it is */
	g_assert_cmpfloat (smooth, <, lrg_soft_rods_get_length (rods, 0) * 1.001);
}

static void
test_frames (void)
{
	g_autoptr(LrgStuff)     stuff = soft_stuff (1000, 1e8, 0.3, 0.2);
	g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
	gfloat                  matrix[16];
	gdouble                 before[3], after[3], root[3];
	guint                   i;

	soft_bar (rods, 0.5, 0.003, 11);
	soft_matrix (0, 0, 0, matrix);
	lrg_soft_rods_set_frame (rods, 3, matrix);
	g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 3));
	g_assert_false (lrg_soft_rods_hold (rods, 1, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 3));
	g_assert_false (lrg_soft_rods_hold_body (rods, 0, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, 5));
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	for (i = 1; i <= 30; i++)
	{
		soft_matrix (0.02 * i, 0, 0, matrix);
		lrg_soft_rods_set_frame (rods, 3, matrix);
		lrg_soft_world_step (world, FRAME);
		get_point (rods, 0, root);
		g_assert_cmpfloat_with_epsilon (root[0], 0.02 * i, 1e-6);
	}
	/* somebody is put elsewhere: it goes along as it is */
	get_point (rods, 10, before);
	soft_matrix (100, 50, 0, matrix);
	lrg_soft_rods_jump_frame (rods, 3, matrix);
	get_point (rods, 10, after);
	g_assert_cmpfloat_with_epsilon (after[0] - before[0], 99.4, 1e-4);
	g_assert_cmpfloat_with_epsilon (after[1] - before[1], 50.0, 1e-4);
	soft_run (world, NULL, 0.2);
	get_point (rods, 10, after);
	g_assert_cmpfloat (fabs (after[0] - 100.0), <, 0.6);
}

static void
test_cut (void)
{
	const gdouble places[4] = { 0.5, 0.31, 0.04, 0.985 };
	guint         i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgStuff)     stuff = soft_stuff (1000, 1e8, 0.3, 0.2);
		g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
		g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
		gdouble                 mass, a[3], b[3], length;
		guint                   piece, first, n;

		soft_bar (rods, 1.0, 0.005, 11);
		soft_bar (rods, 1.0, 0.005, 11);
		lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
		lrg_soft_rods_hold (rods, 1, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		soft_run (world, NULL, 0.2);
		mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods));
		g_assert_cmpuint (lrg_soft_rods_cut (rods, 0, 0.0), ==, LRG_SOFT_NO_STRAND);
		g_assert_cmpuint (lrg_soft_rods_cut (rods, 0, 1.5), ==, LRG_SOFT_NO_STRAND);
		g_assert_cmpuint (lrg_soft_rods_cut (rods, 9, 0.5), ==, LRG_SOFT_NO_STRAND);
		piece = lrg_soft_rods_cut (rods, 0, places[i]);
		g_assert_cmpuint (piece, ==, 2);
		length = lrg_soft_rods_get_length (rods, 0);
		g_assert_cmpfloat_with_epsilon (length, places[i], 1e-3);
		g_assert_cmpfloat_with_epsilon (length + lrg_soft_rods_get_length (rods, piece), 1.0, 1e-6);
		g_assert_cmpfloat_with_epsilon (lrg_soft_thing_get_mass (LRG_SOFT_THING (rods)), mass, 1e-6);
		/* the two ends are at one place */
		lrg_soft_rods_get_strand (rods, 0, &first, &n);
		get_point (rods, first + n - 1, a);
		lrg_soft_rods_get_strand (rods, piece, &first, NULL);
		get_point (rods, first, b);
		g_assert_cmpfloat (fabs (a[0] - b[0]) + fabs (a[1] - b[1]), <, 1e-6);
		soft_run (world, NULL, 0.5);
		lrg_soft_rods_get_strand (rods, piece, &first, NULL);
		get_point (rods, first, b);
		g_assert_cmpfloat (b[1], <, -1.0);         /* it falls */
		lrg_soft_rods_get_strand (rods, 0, &first, &n);
		get_point (rods, first, a);
		g_assert_cmpfloat (fabs (a[1]), <, 1e-6);  /* and that is held */
	}
}

/* what is cut and joined again bends as one */
static void
test_join (void)
{
	g_autoptr(LrgStuff)     steel = soft_stuff (7850, 2.1e11, 0.29, 1.0);
	g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (steel);
	const gdouble           r = 0.004, exact = 7850 * AREA (r) * 9.81 / (8 * 2.1e11 * MOMENT (r));
	guint                   piece, first, n;
	gdouble                 end[3];

	soft_bar (rods, 1.0, r, 21);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	piece = lrg_soft_rods_cut (rods, 0, 0.42);
	g_assert_false (lrg_soft_rods_join (rods, 0, 0));
	g_assert_false (lrg_soft_rods_join (rods, 0, 7));
	g_assert_true (lrg_soft_rods_join (rods, 0, piece));
	g_assert_false (lrg_soft_rods_get_strand (rods, piece, NULL, NULL));
	g_assert_cmpfloat_with_epsilon (lrg_soft_rods_get_length (rods, 0), 1.0, 1e-4);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	soft_run (world, NULL, 10.0);
	lrg_soft_rods_get_strand (rods, 0, &first, &n);
	get_point (rods, first + n - 1, end);
	g_assert_cmpfloat_with_epsilon (-end[1], exact, 0.02 * exact);
}

static void
test_flat (void)
{
	g_autoptr(LrgStuff) wood = soft_stuff (600, 1e10, 0.3, 1.0);
	const gfloat        up[3] = { 0, 1, 0 }, level[3] = { 0, 0, 1 }, along[3] = { 1, 0, 0 };
	gdouble             sag[2];
	guint               i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
		g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (wood);
		gdouble                 end[3];

		soft_bar (rods, 1.0, 0.0025, 21);
		g_assert_false (lrg_soft_rods_set_flat (rods, 0, 4.0, along, TRUE));
		g_assert_false (lrg_soft_rods_set_flat (rods, 0, 0.5, up, TRUE));
		g_assert_true (lrg_soft_rods_set_flat (rods, 0, 4.0, i == 0 ? level : up, TRUE));
		lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		soft_run (world, NULL, 10.0);
		get_point (rods, 20, end);
		sag[i] = -end[1];
	}
	/* w L^4 / 8 E I with I = b t^3 / 12: 600 b t g 12 / (8 E b t^3) */
	physics_check ("soft", "a slat of 20 x 5 mm, 1 m, lying flat", "w L^4 / 8 E I", "mm", 1e3 * 600 * 9.81 * 12 / (8 * 1e10 * 2.5e-5), 1e3 * sag[0], 0.02 * 1e3 * 600 * 9.81 * 12 / (8 * 1e10 * 2.5e-5));
	g_assert_cmpfloat_with_epsilon (sag[1] * 16.0, sag[0], 0.03 * sag[0]);
}

static void
count_snaps (LrgSoftRods *rods,
             guint        strand,
             guint        piece,
             guint       *n)
{
	(*n)++;
	g_assert_cmpuint (strand, !=, piece);
}

/* mild steel stays bent, glass snaps */
static void
test_yield (void)
{
	g_autoptr(LrgStuff)     steel = soft_stuff (7850, 2.1e11, 0.29, 1.0);
	g_autoptr(LrgStuff)     glass = soft_stuff (2500, 7e10, 0.22, 0.1);
	const gdouble           r = 0.001, full = 2.5e8 * 4.0 / 3.0 * r * r * r;
	gdouble                 end[3], bent;
	guint                   i, snaps = 0;

	lrg_stuff_set_number (steel, "yield-strength", 2.5e8);
	lrg_stuff_set_number (steel, "tensile-strength", 4e8);
	lrg_stuff_set_number (steel, "strain-at-break", 0.25);
	lrg_stuff_set_number (glass, "tensile-strength", 5e7);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgSoftWorld) world = soft_world (0.0, 4);
		g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (i == 2 ? glass : steel);

		g_signal_connect (rods, "snapped", G_CALLBACK (count_snaps), &snaps);
		soft_bar (rods, 0.2, r, 21);
		lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		/* by moment: what a round bar bears when it yields all through is 4/3 r^3 times
		 * the yield strength */
		load_end (rods, 21, 0.005, (i == 0 ? 0.55 : 1.05) * full / 0.2);
		soft_run (world, NULL, 0.5);
		if (i == 2)
		{
			g_assert_cmpuint (snaps, >=, 1);
			continue;
		}
		lrg_soft_rods_set_force (rods, NULL, 0);
		soft_run (world, NULL, 4.0);
		g_assert_cmpuint (snaps, ==, 0);
		get_point (rods, 20, end);
		bent = -end[1];
		if (i == 0)
			g_assert_cmpfloat (fabs (bent), <, 1e-4);
		else
			g_assert_cmpfloat (bent, >, 0.002);
	}
}

static void
test_detail (void)
{
	g_autoptr(LrgStuff)     stuff = soft_stuff (1000, 1e8, 0.3, 0.2);
	g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
	LrgSoftReport           near, far;
	guint                   rounds = 0;

	soft_bar (rods, 1.0, 0.01, 11);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	lrg_soft_world_step (world, FRAME);
	lrg_soft_world_get_report (world, &near);
	g_assert_cmpfloat (lrg_soft_thing_get_detail (LRG_SOFT_THING (rods)), ==, 1.0);
	lrg_soft_thing_set_detail (LRG_SOFT_THING (rods), 0.0);
	lrg_soft_world_step (world, FRAME);
	lrg_soft_world_get_report (world, &far);
	/* one look, and more only while it is not settled: here one more */
	g_assert_cmpuint (far.n_solves, <=, 2);
	g_assert_cmpuint (near.n_solves, >=, 4);
	g_assert_cmpuint (near.n_awake, ==, 1);
	g_assert_cmpuint (near.n_points, ==, 11);
	/* a strand needs no rounds */
	g_assert_cmpuint (near.n_rounds, ==, rounds);
	/* at rest it costs nothing, and a push wakes it */
	soft_run (world, NULL, 25.0);
	g_assert_true (lrg_soft_thing_is_asleep (LRG_SOFT_THING (rods)));
	lrg_soft_world_get_report (world, &far);
	g_assert_cmpuint (far.n_solves, ==, 0);
	{
		const gfloat push[3] = { 0, 0.1f, 0 };

		g_assert_false (lrg_soft_thing_push (LRG_SOFT_THING (rods), 11, push));
		g_assert_true (lrg_soft_thing_push (LRG_SOFT_THING (rods), 10, push));
	}
	g_assert_false (lrg_soft_thing_is_asleep (LRG_SOFT_THING (rods)));
	lrg_soft_world_step (world, FRAME);
	g_assert_cmpfloat (lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), NULL)[31], >, 0.0f);
}

/* One clamped strand of hair that is blown at and shaken by what holds it for a second and a
 * half, and then left alone in still air: the most energy it ever has from then on, and what
 * is left at the end, by what it had.  Height counts from where it hangs straight down. */
static void
leave_alone (gdouble   radius,
             gdouble   length,
             guint     n,
             gdouble   damping,
             guint     substeps,
             gboolean  shaken,
             gboolean  head,
             gdouble  *out_most,
             gdouble  *out_end)
{
	g_autoptr(LrgStuff)        hair = soft_stuff (1320.0, 4e9, 0.35, 0.1);
	g_autoptr(LrgSoftWorld)    world = soft_world (9.81, substeps);
	g_autoptr(LrgSoftRods)     rods = lrg_soft_rods_new (hair);
	g_autoptr(LrgPhysicsShape) round = lrg_physics_shape_new_sphere (0.05f);
	g_autofree gfloat         *points = g_new (gfloat, 3 * n);
	const gfloat               wind[3] = { -8.0f, 0.0f, 15.0f };
	const gfloat               r = (gfloat) radius;
	gfloat                     m[16];
	gdouble                    first = 0.0, mass;
	guint                      i, k, id = 0;

	for (i = 0; i < n; i++)
	{
		const gdouble t = (gdouble) i / (n - 1);

		points[3 * i] = (gfloat) (0.0502 + 0.8 * length * t);
		points[3 * i + 1] = (gfloat) (0.5 * length * t * (1.0 - t));
		points[3 * i + 2] = 0.0f;
	}
	(void) lrg_soft_rods_add (rods, points, n, &r, 1);
	soft_matrix (0.0, 0.0, 0.0, m);
	lrg_soft_rods_jump_frame (rods, 0, m);
	g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0));
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	if (head)
		id = lrg_soft_world_add_collider (world, round, m);
	lrg_soft_world_set_laws (world, damping, 0.0, 0.0);
	lrg_soft_world_set_air (world, 1.2, wind);
	mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods));
	*out_most = *out_end = 0.0;
	for (i = 0; i < 480; i++)
	{
		const gfloat *x;
		gdouble       moving, bent, all = 0.0;

		if (shaken && i < 90)
		{
			const gdouble turn = 0.8 * sin (0.2 * i);

			soft_matrix (0.08 * sin (0.25 * i), 0.0, 0.0, m);
			m[0] = m[10] = (gfloat) cos (turn);
			m[8] = (gfloat) sin (turn);
			m[2] = -m[8];
			lrg_soft_rods_set_frame (rods, 0, m);
			if (head)
				g_assert_true (lrg_soft_world_move_collider (world, id, m));
		}
		if (i == 90)
			lrg_soft_rods_set_drag (rods, 0.0);
		lrg_soft_world_step (world, FRAME);
		if (i < 92)
			continue;
		lrg_soft_thing_get_energy (LRG_SOFT_THING (rods), &moving, &bent);
		x = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), NULL);
		for (k = 0; k < n; k++)
			all += (k == 0 || k == n - 1 ? 0.5 : 1.0) * mass / (n - 1) * 9.81 * (x[3 * k + 1] - x[1]);
		all += moving + bent + 0.5 * mass * 9.81 * lrg_soft_rods_get_length (rods, 0);
		if (i == 92)
			first = all;
		*out_most = MAX (*out_most, all / first);
		*out_end = all / first;
	}
}

static void
test_alone (void)
{
	static const gdouble radii[4] = { 1e-5, 2e-5, 5e-5, 1e-3 }, lengths[3] = { 0.03, 0.12, 0.5 };
	static const guint   parts[2] = { 5, 17 }, steps[3] = { 1, 4, 16 };
	gdouble              most, end, worst[2] = { 0.0, 0.0 };
	guint                i;

	/* where it was found: it went on at 30 m/s */
	leave_alone (2e-5, 0.12, 5, 1.0, 4, FALSE, FALSE, &most, &end);
	g_test_message ("a hair of 12 cm in still air: %.3g of its energy at most, %.3g after 6 s", most, end);
	g_assert_cmpfloat (most, <, 1.15);
	g_assert_cmpfloat (end, <, 0.5);
	/* thin to thick, short to long, coarse to fine, damped or not, one to many substeps, held
	 * still or shaken, with and without a head that it falls on */
	for (i = 0; i < 72; i++)
	{
		const guint case_of = i * 29u;

		leave_alone (radii[i % 4u], lengths[i / 4u % 3u], parts[case_of / 7u % 2u], i / 12u % 2u, steps[i / 24u], case_of / 3u % 2u, i % 5u == 0, &most, &end);
		if (most > 1.15 || end > 1.0)
			g_test_message ("%.0f um, %.2f m, %u nodes, %u substeps: %.3g at most, %.3g at the end", 1e6 * radii[i % 4u], lengths[i / 4u % 3u], parts[case_of / 7u % 2u], steps[i / 24u], most, end);
		worst[i / 24u > 0] = MAX (worst[i / 24u > 0], MAX (most, end));
		g_assert_cmpfloat (end, <=, 1.02);
	}
	physics_check ("soft", "48 strands of hair, blown and shaken, then left alone, 4 and 16 substeps: the most they ever have, by what they had", "no more than at first", "1", 1.0, worst[1], 0.15);
	/* with one substep of a sixtieth of a second as well: that was a fifth too much, while what braked it
	 * was carried on into the next step */
	physics_check ("soft", "24 more with 1 substep", "no more than at first", "1", 1.0, worst[0], 0.15);
}

/* Strands on a body that is thrown about and then lies still come to rest with it. */
static void
test_on_body (void)
{
	g_autoptr(LrgStuff)         hair = soft_stuff (1320.0, 4e9, 0.35, 0.1);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (hair);
	const gfloat                r = 3e-5f;
	gdouble                     fastest = 0.0;
	guint                       box, i, k, n;

	(void) soft_box (physics, 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
	box = soft_box (physics, 5.0, 0.1, 0.1, 0.1, 0.0, 0.1005, 0.0);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	for (k = 0; k < 6; k++)
	{
		gfloat points[15];

		for (i = 0; i < 5; i++)
		{
			points[3 * i] = 0.004f * (gfloat) k + 0.04f * (gfloat) i;
			points[3 * i + 1] = 0.2005f + 0.06f * (gfloat) i;
			points[3 * i + 2] = 0.0f;
		}
		(void) lrg_soft_rods_add (rods, points, 5, &r, 1);
		g_assert_true (lrg_soft_rods_hold_body (rods, k, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, box));
	}
	for (i = 0; i < 480; i++)
	{
		const gfloat *v;

		if (i < 60)
		{
			const gfloat go[3] = { (gfloat) (1.5 * sin (0.33 * i)), 0.0f, (gfloat) (1.5 * cos (0.22 * i)) };

			g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, box, go, NULL));
		}
		soft_run (world, physics, FRAME);
		v = lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), &n);
		for (k = 0; i >= 360 && k < n; k += 3)
			fastest = MAX (fastest, sqrt (v[k] * v[k] + v[k + 1] * v[k + 1] + v[k + 2] * v[k + 2]));
	}
	g_test_message ("6 strands on a box: %.3f m/s at most from 5 s after it stopped", fastest);
	g_assert_cmpfloat (fastest, <, 0.5);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-rods/cantilever", test_cantilever);
	g_test_add_func ("/soft-rods/elastica", test_elastica);
	g_test_add_func ("/soft-rods/notes", test_notes);
	g_test_add_func ("/soft-rods/twist", test_twist);
	g_test_add_func ("/soft-rods/loads", test_pull_and_push);
	g_test_add_func ("/soft-rods/fineness", test_fineness);
	g_test_add_func ("/soft-rods/coil", test_coil);
	g_test_add_func ("/soft-rods/coil-buckles", test_coil_buckles);
	g_test_add_func ("/soft-rods/flat", test_flat);
	g_test_add_func ("/soft-rods/add", test_add);
	g_test_add_func ("/soft-rods/curl", test_curl);
	g_test_add_func ("/soft-rods/frames", test_frames);
	g_test_add_func ("/soft-rods/cut", test_cut);
	g_test_add_func ("/soft-rods/join", test_join);
	g_test_add_func ("/soft-rods/yield", test_yield);
	g_test_add_func ("/soft-rods/detail", test_detail);
	g_test_add_func ("/soft-rods/left-alone", test_alone);
	g_test_add_func ("/soft-rods/on-body", test_on_body);
	return g_test_run ();
}
