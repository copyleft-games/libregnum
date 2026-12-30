/* test-drive-line.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lines to drive along: their shape, places on them, racing lines and planned speeds.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* a circle of @n points; it turns to the right when it is seen from above with x ahead */
static LrgDriveLine *
make_circle (gdouble  radius,
             guint    n,
             gdouble  width)
{
	g_autoptr(GError)   error = NULL;
	g_autofree gfloat  *points = g_new0 (gfloat, 3u * n);
	LrgDriveLine       *line;
	guint               i;

	for (i = 0; i < n; i++)
	{
		points[3u * i] = (gfloat) (radius * sin (2.0 * G_PI * i / n));
		points[3u * i + 2u] = (gfloat) (-radius * cos (2.0 * G_PI * i / n));
	}
	line = lrg_drive_line_new (points, 3u * n, TRUE, width, &error);
	g_assert_no_error (error);
	return line;
}

/* two straights of 100 m and two half circles of 25 m */
static LrgDriveLine *
make_oval (gdouble width)
{
	g_autoptr(GError) error = NULL;
	gfloat            points[3 * 32];
	LrgDriveLine     *line;
	guint             i, n = 0;

	for (i = 0; i < 5; i++, n++)
	{
		points[3 * n] = 20.0f * (gfloat) i;
		points[3 * n + 1] = 0.0f;
		points[3 * n + 2] = 0.0f;
	}
	for (i = 0; i < 9; i++, n++)
	{
		points[3 * n] = (gfloat) (100.0 + 25.0 * sin (G_PI * i / 8.0));
		points[3 * n + 1] = 0.0f;
		points[3 * n + 2] = (gfloat) (25.0 - 25.0 * cos (G_PI * i / 8.0));
	}
	for (i = 1; i < 5; i++, n++)
	{
		points[3 * n] = 100.0f - 20.0f * (gfloat) i;
		points[3 * n + 1] = 0.0f;
		points[3 * n + 2] = 50.0f;
	}
	for (i = 0; i < 8; i++, n++)
	{
		points[3 * n] = (gfloat) (-25.0 * sin (G_PI * i / 8.0));
		points[3 * n + 1] = 0.0f;
		points[3 * n + 2] = (gfloat) (25.0 + 25.0 * cos (G_PI * i / 8.0));
	}
	line = lrg_drive_line_new (points, 3u * n, TRUE, width, &error);
	g_assert_no_error (error);
	return line;
}

static void
test_circle (void)
{
	g_autoptr(LrgDriveLine) line = make_circle (40.0, 24u, 8.0);
	LrgDriveLinePoint       place;
	gdouble                 at, right;
	guint                   i;

	g_assert_true (lrg_drive_line_get_closed (line));
	g_assert_cmpfloat_with_epsilon (lrg_drive_line_get_length (line), 2.0 * G_PI * 40.0, 0.5);
	for (i = 0; i < 100; i++)
	{
		lrg_drive_line_sample (line, 2.5 * i, &place);
		g_assert_cmpfloat_with_epsilon (place.bend, 1.0 / 40.0, 0.0025);
		g_assert_cmpfloat_with_epsilon (hypot (place.position[0], place.position[2]), 40.0, 0.05);
		/* at a right angle to the middle */
		g_assert_cmpfloat (fabs (place.way[0] * place.position[0] + place.way[2] * place.position[2]) / 40.0, <, 0.02);
		g_assert_cmpfloat (place.width, ==, 8.0);
		g_assert_cmpfloat (place.speed, ==, 0.0);
		/* the middle of a bend to the right is on the right */
		at = lrg_drive_line_find (line, 0.9 * place.position[0], 0.9 * place.position[2], place.distance, &right);
		g_assert_cmpfloat_with_epsilon (right, 4.0, 0.06);
		g_assert_cmpfloat (fabs (remainder (at - place.distance, lrg_drive_line_get_length (line))), <, 0.2);
	}
	/* round and round */
	lrg_drive_line_sample (line, -1.0, &place);
	g_assert_cmpfloat_with_epsilon (place.distance, lrg_drive_line_get_length (line) - 1.0, 1e-9);
	lrg_drive_line_sample (line, 3.0 * lrg_drive_line_get_length (line) + 5.0, &place);
	g_assert_cmpfloat_with_epsilon (place.distance, 5.0, 1e-6);
}

/* finding from the last place is what looking everywhere finds, unless the line is crossed */
static void
test_find (void)
{
	static const gfloat     eight[] = { 0, 0, 0, 30, 0, 30, 60, 0, 0, 30, 0, -30, 0, 0, 0.5f, -30, 0, 30, -60, 0, 0, -30, 0, -30 };
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgDriveLine) line = lrg_drive_line_new (eight, G_N_ELEMENTS (eight), TRUE, 6.0, &error);
	LrgDriveLinePoint       place;
	gdouble                 at = 0.0, length, right;
	guint                   i;

	g_assert_no_error (error);
	length = lrg_drive_line_get_length (line);
	for (i = 0; i < 600; i++)
	{
		const gdouble want = length * i / 600.0;

		lrg_drive_line_sample (line, want, &place);
		at = lrg_drive_line_find (line, place.position[0], place.position[2], at, &right);
		g_assert_cmpfloat (fabs (remainder (at - want, length)), <, 0.02);
		g_assert_cmpfloat (fabs (right), <, 0.01);
	}
	/* from anywhere */
	lrg_drive_line_sample (line, 0.3 * length, &place);
	g_assert_cmpfloat_with_epsilon (lrg_drive_line_find (line, place.position[0], place.position[2], -1.0, NULL), 0.3 * length, 0.02);
}

static void
test_open (void)
{
	static const gfloat     points[] = { 0, 1, 0, 50, 3, 0 };
	g_autoptr(LrgDriveLine) line = lrg_drive_line_new (points, 6, FALSE, 4.0, NULL);
	g_autoptr(LrgDriveLine) lane = NULL;
	LrgDriveLinePoint       place;
	gdouble                 right;

	g_assert_nonnull (line);
	g_assert_false (lrg_drive_line_get_closed (line));
	g_assert_cmpfloat_with_epsilon (lrg_drive_line_get_length (line), 50.0, 1e-6);
	lrg_drive_line_sample (line, 25.0, &place);
	g_assert_cmpfloat_with_epsilon (place.position[1], 2.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (place.bend, 0.0, 1e-9);
	lrg_drive_line_sample (line, 99.0, &place);
	g_assert_cmpfloat_with_epsilon (place.position[0], 50.0, 1e-6);
	lrg_drive_line_sample (line, -9.0, &place);
	g_assert_cmpfloat (place.distance, ==, 0.0);
	(void) lrg_drive_line_find (line, 10.0, 2.0, -1.0, &right);
	g_assert_cmpfloat_with_epsilon (right, 2.0, 1e-6);

	lane = lrg_drive_line_new_beside (line, -1.5);
	lrg_drive_line_sample (lane, 10.0, &place);
	g_assert_cmpfloat_with_epsilon (place.position[2], -1.5, 1e-6);
}

static void
test_road (void)
{
	LrgRoad                *road = lrg_road_new ("main");
	g_autoptr(LrgDriveLine) line = NULL;
	g_autoptr(GError)       error = NULL;
	LrgDriveLinePoint       place;

	line = lrg_drive_line_new_from_road (road, &error);
	g_assert_null (line);
	g_assert_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_POINTS);
	g_clear_error (&error);
	lrg_road_add_waypoint (road, 0.0f, 0.0f, 0.0f, 6.0f, 20.0f);
	lrg_road_add_waypoint (road, 100.0f, 0.0f, 0.0f, 10.0f, 10.0f);
	lrg_road_add_waypoint (road, 200.0f, 0.0f, 0.0f, 10.0f, 10.0f);
	line = lrg_drive_line_new_from_road (road, &error);
	g_assert_no_error (error);
	lrg_drive_line_plan (line, 5.0, 100.0, 4.0, 50.0);
	lrg_drive_line_sample (line, 50.0, &place);
	g_assert_cmpfloat_with_epsilon (place.width, 8.0, 0.1);
	g_assert_cmpfloat_with_epsilon (place.speed, 20.0, 1e-6);
	lrg_drive_line_sample (line, 150.0, &place);
	g_assert_cmpfloat_with_epsilon (place.speed, 10.0, 1e-6);
	lrg_road_free (road);
}

static gdouble
get_sum (LrgDriveLine *line)
{
	const gdouble length = lrg_drive_line_get_length (line);
	gdouble       sum = 0.0;
	guint         i;

	for (i = 0; i < 2000; i++)
	{
		LrgDriveLinePoint place;

		lrg_drive_line_sample (line, length * i / 2000.0, &place);
		sum += place.bend * place.bend;
	}
	return sum;
}

/* the racing line stays between the edges, bends less and takes less time */
static void
test_racing (void)
{
	g_autoptr(LrgDriveLine) oval = make_oval (12.0);
	g_autoptr(LrgDriveLine) race = lrg_drive_line_new_racing (oval, 1.5);
	g_autoptr(LrgDriveLine) same = lrg_drive_line_new_racing (oval, 9.0);
	gdouble                 at = 0.0, right, out = 0.0, in = 0.0;
	guint                   i;

	for (i = 0; i < 1000; i++)
	{
		LrgDriveLinePoint place;

		lrg_drive_line_sample (race, lrg_drive_line_get_length (race) * i / 1000.0, &place);
		at = lrg_drive_line_find (oval, place.position[0], place.position[2], i == 0 ? -1.0 : at, &right);
		out = MIN (out, right);
		in = MAX (in, right);
	}
	g_assert_cmpfloat (out, >, -4.6);
	g_assert_cmpfloat (in, <, 4.6);
	/* and it uses them */
	g_assert_cmpfloat (out, <, -3.0);
	g_assert_cmpfloat (in, >, 4.0);
	g_test_message ("bends %.3f instead of %.3f, from %.2f to %.2f m", get_sum (race), get_sum (oval), out, in);
	g_assert_cmpfloat (get_sum (race), <, 0.95 * get_sum (oval));
	g_assert_cmpfloat_with_epsilon (get_sum (same), get_sum (oval), 0.01 * get_sum (oval));

	g_assert_cmpfloat (lrg_drive_line_get_time (oval), ==, 0.0);
	lrg_drive_line_plan (oval, 8.0, 4.0, 8.0, 60.0);
	lrg_drive_line_plan (race, 8.0, 4.0, 8.0, 60.0);
	g_assert_cmpfloat (lrg_drive_line_get_time (race), <, 0.95 * lrg_drive_line_get_time (oval));
}

/* the plan against the sums of a ball on a string: nowhere more than the circle of both */
static void
test_plan (void)
{
	static const gfloat     points[] = { 0, 0, 0, 400, 0, 0 };
	static const gfloat     hill[] = { 0, 0, 0, 200, 20, 0 };
	g_autoptr(LrgDriveLine) circle = make_circle (30.0, 24u, 8.0);
	g_autoptr(LrgDriveLine) oval = make_oval (10.0);
	g_autoptr(LrgDriveLine) line = lrg_drive_line_new (points, 6, FALSE, 4.0, NULL);
	g_autoptr(LrgDriveLine) up = lrg_drive_line_new (hill, 6, FALSE, 4.0, NULL);
	LrgDriveLinePoint       a, b;
	guint                   i;

	lrg_drive_line_plan (circle, 6.0, 3.0, 5.0, 50.0);
	lrg_drive_line_sample (circle, 10.0, &a);
	g_assert_cmpfloat_with_epsilon (a.speed, sqrt (6.0 * 30.0), 0.7);
	g_assert_cmpfloat_with_epsilon (lrg_drive_line_get_time (circle), lrg_drive_line_get_length (circle) / sqrt (180.0), 0.7);

	/* a straight one: v2 = 2 a s at its end */
	lrg_drive_line_plan (line, 6.0, 3.0, 5.0, 30.0);
	lrg_drive_line_sample (line, 200.0, &a);
	g_assert_cmpfloat_with_epsilon (a.speed, 30.0, 1e-9);
	lrg_drive_line_sample (line, 360.0, &a);
	g_assert_cmpfloat_with_epsilon (a.speed, 20.0, 0.05);
	lrg_drive_line_sample (line, 400.0, &a);
	g_assert_cmpfloat (a.speed, ==, 0.0);
	/* and uphill it brakes later */
	lrg_drive_line_plan (up, 6.0, 3.0, 5.0, 30.0);
	lrg_drive_line_sample (up, 160.0, &a);
	g_assert_cmpfloat_with_epsilon (a.speed, sqrt (2.0 * 40.0 * (5.0 + 0.980665)), 0.05);

	lrg_drive_line_plan (oval, 8.0, 3.0, 6.0, 60.0);
	for (i = 0; i < 1500; i++)
	{
		const gdouble step = lrg_drive_line_get_length (oval) / 1500.0;
		gdouble       along, aside;

		lrg_drive_line_sample (oval, step * i, &a);
		lrg_drive_line_sample (oval, step * (i + 1), &b);
		along = (b.speed * b.speed - a.speed * a.speed) / (2.0 * step);
		aside = a.speed * a.speed * fabs (a.bend);
		g_assert_cmpfloat (aside, <, 8.05);
		g_assert_cmpfloat (along, <, 3.05);
		g_assert_cmpfloat (along, >, -6.05);
		/* both at once are within their ellipse, but for the last tenth that is always there */
		if (along < 0.0)
			g_assert_cmpfloat (hypot (aside / 8.0, (fabs (along) - 0.6) / 6.0), <, 1.12);
	}
}

static void
test_limit (void)
{
	g_autoptr(LrgDriveLine) circle = make_circle (100.0, 32u, 8.0);
	g_autoptr(LrgDriveLine) copy = NULL;
	LrgDriveLinePoint       place;

	lrg_drive_line_limit (circle, 600.0, 20.0, 5.0);
	lrg_drive_line_plan (circle, 8.0, 4.0, 4.0, 20.0);
	copy = lrg_drive_line_copy (circle);
	lrg_drive_line_sample (copy, 5.0, &place);
	g_assert_cmpfloat_with_epsilon (place.speed, 5.0, 1e-9);
	lrg_drive_line_sample (copy, 610.0, &place);
	g_assert_cmpfloat_with_epsilon (place.speed, 5.0, 1e-9);
	lrg_drive_line_sample (copy, 300.0, &place);
	g_assert_cmpfloat_with_epsilon (place.speed, 20.0, 0.5);
	/* a plan of its own */
	lrg_drive_line_plan (copy, 8.0, 4.0, 4.0, 3.0);
	lrg_drive_line_sample (circle, 300.0, &place);
	g_assert_cmpfloat (place.speed, >, 10.0);
}

static void
test_wrong (void)
{
	static const gfloat good[] = { 0, 0, 0, 10, 0, 0, 20, 0, 5 };
	static const gfloat twice[] = { 0, 0, 0, 0, 3, 0, 20, 0, 5 };
	static const gfloat small[] = { 0, 0, 0, 0.5f, 0, 0 };
	gfloat              none[] = { 0, 0, 0, NAN, 0, 0 };
	const struct { const gfloat *points; gsize n; gboolean closed; gdouble width; LrgDriveLineError code; } cases[] = {
		{ good, 0, FALSE, 4.0, LRG_DRIVE_LINE_ERROR_POINTS },
		{ good, 3, FALSE, 4.0, LRG_DRIVE_LINE_ERROR_POINTS },
		{ good, 8, FALSE, 4.0, LRG_DRIVE_LINE_ERROR_POINTS },
		{ good, 6, TRUE, 4.0, LRG_DRIVE_LINE_ERROR_POINTS },
		{ twice, 9, FALSE, 4.0, LRG_DRIVE_LINE_ERROR_POINTS },
		{ none, 6, FALSE, 4.0, LRG_DRIVE_LINE_ERROR_POINTS },
		{ good, 9, FALSE, 0.0, LRG_DRIVE_LINE_ERROR_BOUNDS },
		{ good, 9, FALSE, NAN, LRG_DRIVE_LINE_ERROR_BOUNDS },
		{ small, 6, FALSE, 4.0, LRG_DRIVE_LINE_ERROR_BOUNDS }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_drive_line_new (cases[i].points, cases[i].n, cases[i].closed, cases[i].width, &error));
		g_assert_error (error, LRG_DRIVE_LINE_ERROR, (gint) cases[i].code);
	}
}

/* any points make a line that is sound, or are refused */
static void
test_any (void)
{
	guint seed;

	for (seed = 0; seed < 300; seed++)
	{
		g_autoptr(LrgRandomStream) dice = lrg_random_stream_new (seed, 1u);
		const guint                n = 3u + lrg_random_stream_bounded (dice, 9u);
		const gboolean             closed = lrg_random_stream_bounded (dice, 2u) == 1u;
		gfloat                     points[36];
		g_autoptr(LrgDriveLine)    line = NULL;
		g_autoptr(LrgDriveLine)    race = NULL;
		guint                      i;

		for (i = 0; i < 3u * n; i++)
			points[i] = (gfloat) (160.0 * lrg_random_stream_next_double (dice) - 80.0);
		line = lrg_drive_line_new (points, 3u * n, closed, 7.0, NULL);
		if (line == NULL)
			continue;
		race = lrg_drive_line_new_racing (line, 1.0);
		lrg_drive_line_plan (race, 7.0, 4.0, 7.0, 40.0);
		g_assert_true (isfinite (lrg_drive_line_get_time (race)));
		for (i = 0; i < 300; i++)
		{
			LrgDriveLinePoint place;

			lrg_drive_line_sample (race, lrg_drive_line_get_length (race) * i / 300.0, &place);
			g_assert_true (isfinite (place.position[0] + place.position[1] + place.position[2] + place.bend + place.speed));
			g_assert_cmpfloat_with_epsilon (hypot (place.way[0], place.way[2]), 1.0, 1e-6);
			g_assert_cmpfloat (place.speed, <=, 40.0);
		}
	}
}

/* ==== across country ==== */

typedef struct
{
	gdouble  gate;          /* m, where the wall at x = 50 has its hole of 10 m */
	gdouble  mud;           /* what a metre of the mud at 20 < x < 40, z < 15 costs */
	gdouble  slope;
	gboolean shut;
} Country;

static gdouble
ask (gdouble   x,
     gdouble   z,
     gdouble  *height,
     gpointer  user_data)
{
	const Country *country = (const Country *) user_data;

	*height = country->slope * z;
	if (fabs (x - 50.0) < 1.5 && (country->shut || fabs (z - country->gate) > 5.0))
		return -1.0;
	return x > 20.0 && x < 40.0 && z < 15.0 ? country->mud : 1.0;
}

/* the way that is found against Dijkstra without a sense of direction, on a coarse grid */
static gdouble
walk_all (const Country *country)
{
	static gdouble far_along[120][120];
	gboolean       better = TRUE;
	gint           i, j, a, b;

	for (i = 0; i < 120; i++)
		for (j = 0; j < 120; j++)
			far_along[i][j] = G_MAXDOUBLE;
	far_along[10][60] = 0.0;
	while (better)
	{
		better = FALSE;
		for (i = 1; i < 119; i++)
			for (j = 1; j < 119; j++)
				for (a = -1; a <= 1; a++)
					for (b = -1; b <= 1; b++)
					{
						gdouble       high[2], is[2], step, slope;

						if ((a == 0 && b == 0) || far_along[i + a][j + b] == G_MAXDOUBLE)
							continue;
						is[0] = ask (i - 10.0, j - 60.0, &high[0], (gpointer) country);
						is[1] = ask (i + a - 10.0, j + b - 60.0, &high[1], (gpointer) country);
						step = hypot (a, b);
						slope = (high[0] - high[1]) / step;
						if (is[0] < 0.0 || is[1] < 0.0)
							continue;
						step *= 0.5 * (is[0] + is[1]) + 4.0 * MAX (slope, 0.0);
						if (far_along[i + a][j + b] + step < far_along[i][j] - 1e-9)
						{
							far_along[i][j] = far_along[i + a][j + b] + step;
							better = TRUE;
						}
					}
	}
	return far_along[90][60];
}

static void
test_route (void)
{
	static const Country countries[] = { { 0.0, 1.0, 0.0, FALSE }, { 30.0, 1.0, 0.0, FALSE }, { 0.0, 6.0, 0.0, FALSE }, { -20.0, 6.0, 0.1, FALSE } };
	const gdouble        from[3] = { 0.0, 0.0, 0.0 }, to[3] = { 80.0, 0.0, 0.0 };
	guint                k, i;

	for (k = 0; k < G_N_ELEMENTS (countries); k++)
	{
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgDriveLine) line = lrg_drive_line_new_route (from, to, 1.0, 45.0, 1.0, ask, (gpointer) &countries[k], &error);
		g_autoptr(LrgDriveLine) wide = NULL;
		gdouble                 costs = 0.0, length, nearest = 1e9;
		LrgDriveLinePoint       a, b;

		g_assert_no_error (error);
		length = lrg_drive_line_get_length (line);
		for (i = 0; i < 2000; i++)
		{
			gdouble high[2], is;

			lrg_drive_line_sample (line, length * i / 2000.0, &a);
			lrg_drive_line_sample (line, length * (i + 1) / 2000.0, &b);
			is = ask (a.position[0], a.position[2], &high[0], (gpointer) &countries[k]);
			(void) ask (b.position[0], b.position[2], &high[1], (gpointer) &countries[k]);
			g_assert_cmpfloat (is, >, 0.0);
			costs += is * length / 2000.0 + 4.0 * MAX (high[1] - high[0], 0.0);
		}
		g_test_message ("country %u: %.1f m that cost %.1f, %.1f by all ways of the grid", k, length, costs, walk_all (&countries[k]));
		/* pulled straight it is no dearer than along the grid, though that keeps no metre from the wall */
		g_assert_cmpfloat (costs, <, 1.05 * walk_all (&countries[k]));
		lrg_drive_line_sample (line, 0.0, &a);
		g_assert_cmpfloat (fabs (a.position[0]) + fabs (a.position[2]), <, 1e-3);
		lrg_drive_line_sample (line, length, &a);
		g_assert_cmpfloat (fabs (a.position[0] - 80.0) + fabs (a.position[2]), <, 1e-3);

		/* 3 m to each side: through the middle of the hole */
		wide = lrg_drive_line_new_route (from, to, 1.0, 45.0, 3.0, ask, (gpointer) &countries[k], &error);
		g_assert_no_error (error);
		for (i = 0; i <= 1000; i++)
		{
			lrg_drive_line_sample (wide, lrg_drive_line_get_length (wide) * i / 1000.0, &a);
			if (fabs (a.position[0] - 50.0) < 1.5)
				nearest = MIN (nearest, 5.0 - fabs (a.position[2] - countries[k].gate));
		}
		g_assert_cmpfloat (nearest, >, 2.4);
		g_assert_cmpfloat (a.width, ==, 6.0);
	}
}

static void
test_route_wrong (void)
{
	Country       country = { 0.0, 1.0, 0.0, TRUE };
	const gdouble from[3] = { 0.0, 0.0, 0.0 }, to[3] = { 80.0, 0.0, 0.0 }, wall[3] = { 50.0, 0.0, 0.0 }, none[3] = { NAN, 0.0, 0.0 };
	const struct { const gdouble *to; gdouble cell, around, clearance; LrgDriveRouteError code; } cases[] = {
		{ to, 1.0, 10.0, 0.0, LRG_DRIVE_ROUTE_ERROR_NO_WAY },
		{ wall, 1.0, 10.0, 0.0, LRG_DRIVE_ROUTE_ERROR_BLOCKED },
		{ none, 1.0, 10.0, 0.0, LRG_DRIVE_ROUTE_ERROR_BOUNDS },
		{ to, 0.0, 10.0, 0.0, LRG_DRIVE_ROUTE_ERROR_BOUNDS },
		{ to, 1.0, -1.0, 0.0, LRG_DRIVE_ROUTE_ERROR_BOUNDS },
		{ to, 1.0, 10.0, NAN, LRG_DRIVE_ROUTE_ERROR_BOUNDS },
		{ to, 0.25, 9000.0, 0.0, LRG_DRIVE_ROUTE_ERROR_BOUNDS }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_drive_line_new_route (from, cases[i].to, cases[i].cell, cases[i].around, cases[i].clearance, ask, &country, &error));
		g_assert_error (error, LRG_DRIVE_ROUTE_ERROR, (gint) cases[i].code);
	}
	/* too steep everywhere */
	country.shut = FALSE;
	country.slope = 0.9;
	{
		const gdouble     up[3] = { 0.0, 0.0, 30.0 };
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_drive_line_new_route (from, up, 1.0, 10.0, 0.0, ask, &country, &error));
		g_assert_error (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BLOCKED);
	}
}

/* mud half a metre deep for x > 10, sand in between, and firm ground before */
static void
lay (gdouble         x,
     gdouble         z,
     LrgGroundCover *cover,
     gpointer        user_data)
{
	(void) z;
	(void) user_data;
	if (x < 0.0)
		return;
	cover->n_layers = 1u;
	cover->soils[0] = x > 10.0 ? 1u : 0u;
	cover->thickness[0] = 0.5;
}

/* the softer the tire the cheaper; a firm rut costs little */
static void
test_ground (void)
{
	g_autoptr(LrgGround) ground = lrg_ground_new (0.1);
	LrgGroundSoil        soil;
	guint                id;
	gdouble              hard, soft, mud, deep;

	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_SAND);
	g_assert_true (lrg_ground_add_soil (ground, &soil, &id, NULL));
	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_MUD);
	g_assert_true (lrg_ground_add_soil (ground, &soil, &id, NULL));
	lrg_ground_set_cover_func (ground, lay, NULL, NULL);
	g_assert_cmpfloat (lrg_ground_get_drive_cost (ground, -5.0, 0.0, 2e5, 0.25), ==, 1.0);
	hard = lrg_ground_get_drive_cost (ground, 5.0, 0.0, 2.4e5, 0.25);
	soft = lrg_ground_get_drive_cost (ground, 5.0, 0.0, 1.0e5, 0.30);
	mud = lrg_ground_get_drive_cost (ground, 15.0, 0.0, 1.0e5, 0.30);
	deep = lrg_ground_get_drive_cost (ground, 15.0, 0.0, 2.4e5, 0.25);
	g_test_message ("sand %.2f with hard tires, %.2f with soft ones; mud %.2f with soft ones, %.2f with hard ones", hard, soft, mud, deep);
	g_assert_cmpfloat (soft, >, 1.0);
	g_assert_true (hard < 0.0 || hard > soft);
	g_assert_true (mud < 0.0 || mud > soft);
	g_assert_cmpfloat (deep, <, 0.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/drive-line/circle", test_circle);
	g_test_add_func ("/drive-line/find", test_find);
	g_test_add_func ("/drive-line/open", test_open);
	g_test_add_func ("/drive-line/road", test_road);
	g_test_add_func ("/drive-line/racing", test_racing);
	g_test_add_func ("/drive-line/plan", test_plan);
	g_test_add_func ("/drive-line/limit", test_limit);
	g_test_add_func ("/drive-line/wrong", test_wrong);
	g_test_add_func ("/drive-line/any", test_any);
	g_test_add_func ("/drive-route/country", test_route);
	g_test_add_func ("/drive-route/wrong", test_route_wrong);
	g_test_add_func ("/drive-route/ground", test_ground);
	return g_test_run ();
}
