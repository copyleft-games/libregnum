/* test-liquid-flow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquid on floors, against Ritter, Stoker, Thacker, Nusselt, weirs and the
 * books: nothing is lost.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define G (9.81)

static guint
add_box (LrgAirGrid *grid,
         gfloat      x0,
         gfloat      y0,
         gfloat      z0,
         gfloat      x1,
         gfloat      y1,
         gfloat      z1)
{
	gfloat half[3];
	gfloat m[16];

	half[0] = 0.5f * (x1 - x0);
	half[1] = 0.5f * (y1 - y0);
	half[2] = 0.5f * (z1 - z0);
	lrg_math3d_identity (m);
	m[12] = x0 + half[0];
	m[13] = y0 + half[1];
	m[14] = z0 + half[2];
	return lrg_air_grid_add_box (grid, half, m, 1);
}

static LrgAirGrid *
new_grid (gfloat x,
          gfloat y,
          gfloat z,
          gfloat cell)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { x, y, z };
	LrgAirGrid  *grid = lrg_air_grid_new (min, size, cell);

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	return grid;
}

static LrgLiquidFlow *
new_flow (LrgAirGrid *grid,
          guint       level)
{
	g_autoptr(LrgAirSnapshot) snapshot = NULL;

	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	return lrg_liquid_flow_new (NULL, snapshot, level, NULL, NULL);
}

static gdouble
depth_at (LrgLiquidFlow *flow,
          gfloat         x,
          gfloat         y,
          gfloat         z,
          gfloat        *velocity)
{
	const gfloat    p[3] = { x, y, z };
	LrgLiquidSample s;

	if (!lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s))
		return 0.0;
	if (velocity != NULL)
		memcpy (velocity, s.velocity, 3 * sizeof (gfloat));
	return s.surface - s.floor;
}

static void
run (LrgLiquidFlow *flow,
     gdouble        seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
}

static void
check_books (LrgLiquidFlow *flow)
{
	gdouble in;
	gdouble out;
	gdouble spilled;

	lrg_liquid_flow_get_passed_volume (flow, &in, &out, &spilled);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), in - out - spilled, 1e-9 + 1e-9 * in);
}

/* A dam breaks onto dry ground (Ritter 1892) and onto water (Stoker 1957).
 * Channel along x of 64 m, dam in the middle, cells of 0.25 m. */
static void
test_dam (gconstpointer data)
{
	const gboolean           wet = GPOINTER_TO_INT (data);
	g_autoptr(LrgAirGrid)    grid = new_grid (64.0f, 4.0f, 4.0f, 0.25f);
	g_autoptr(LrgLiquidFlow) flow = NULL;
	const gdouble            c = sqrt (G);
	const gdouble            t = 4.0;
	gdouble                  sum = 0.0;
	gdouble                  worst = 0.0;
	guint                    n = 0;
	guint                    dam = add_box (grid, 32.0f, 0.0f, 0.0f, 32.25f, 4.0f, 4.0f);
	gfloat                   x;

	flow = new_flow (grid, 0);
	lrg_liquid_flow_set_roughness (flow, 0.0f);
	/* one metre behind the dam */
	lrg_liquid_flow_fill (flow, (const gfloat[3]) { 2.0f, 0.5f, 2.0f }, 1.0f);
	if (wet)
		lrg_liquid_flow_fill (flow, (const gfloat[3]) { 62.0f, 0.5f, 2.0f }, 0.1f);
	lrg_air_grid_set_shape_enabled (grid, dam, FALSE);
	lrg_air_grid_update (grid);
	{
		g_autoptr(LrgAirSnapshot) open = lrg_air_grid_ref_snapshot (grid);

		lrg_liquid_flow_set_snapshot (flow, open);
	}
	run (flow, t);
	for (x = 16.125f; x < 56.0f; x += 0.25f)
	{
		gdouble xi = (x - 32.0) / (c * t);
		gdouble h;
		gdouble have = depth_at (flow, x, 0.2f, 2.0f, NULL);

		if (!wet)
			h = xi < -1.0 ? 1.0 : xi > 2.0 ? 0.0 : pow (2.0 - xi, 2.0) / 9.0;
		else
		{
			/* Stoker's middle depth for 1 and 0.1 m: 0.39618, from the shock and the fan */
			const gdouble hm = 0.39618;
			const gdouble cm = sqrt (hm);
			const gdouble um = 2.0 * (1.0 - cm);
			const gdouble s = um * hm / (hm - 0.1);

			if (xi < -1.0)
				h = 1.0;
			else if (xi < um - cm)
				h = pow (2.0 - xi, 2.0) / 9.0;
			else
				h = xi < s ? hm : 0.1;
		}
		sum += fabs (have - h);
		worst = MAX (worst, fabs (have - h));
		n++;
	}
	g_test_message ("mean error %.4f m of a dam of 1 m, worst %.3f; at the dam %.4f, true %.4f", sum / n, worst,
	                depth_at (flow, 32.0f, 0.2f, 2.0f, NULL), 4.0 / 9.0);
	if (wet)
		physics_check ("water", "Dam of 1 m onto 0.1 m of water, 4 s, off on average", "Stoker 1957", "mm", 0.0,
		               1e3 * sum / n, 10.0);
	else
		physics_check ("water", "Dam of 1 m onto dry ground, 4 s, off on average", "Ritter 1892", "mm", 0.0,
		               1e3 * sum / n, 10.0);
	g_assert_cmpfloat (sum / n, <, 0.01);
	/* the even stretch behind the bore, from 0.11 to 0.99 c t */
	if (wet)
		g_assert_cmpfloat_with_epsilon (depth_at (flow, (gfloat) (32.0 + 0.6 * c * t), 0.2f, 2.0f, NULL), 0.3962, 0.004);
	g_assert_cmpfloat_with_epsilon (depth_at (flow, 32.0f, 0.2f, 2.0f, NULL), 4.0 / 9.0, 0.015);
	check_books (flow);
}

/* A tap gives what it says whatever the frames are, in a dry, a wet and a full
 * room, and the volume of a room below a ceiling is what fits. */
static void
test_tap (void)
{
	static const gfloat fill[3] = { 0.0f, 0.5f, 1.9f };
	guint               i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgAirGrid)    grid = new_grid (8.0f, 4.0f, 8.0f, 0.125f);
		g_autoptr(LrgLiquidFlow) flow = NULL;
		const gfloat             p[3] = { 4.0f, 0.5f, 4.0f };
		const gfloat             there[3] = { 2.0f, 0.5f, 2.0f };
		guint                    tap;
		gdouble                  before;
		gdouble                  after;
		guint                    k;

		add_box (grid, 0.0f, 2.0f, 0.0f, 8.0f, 4.0f, 8.0f);
		flow = new_flow (grid, 0);
		if (fill[i] > 0.0f)
			lrg_liquid_flow_fill (flow, p, fill[i]);
		lrg_liquid_flow_get_passed_volume (flow, &before, NULL, NULL);
		tap = lrg_liquid_flow_add_source (flow, p, 0.5f, 0.3f, NULL);
		for (k = 0; k < 70; k++)
		{
			if (k == 35)
				lrg_liquid_flow_set_source_point (flow, tap, there);
			lrg_liquid_flow_advance (flow, 1.0f / 7.0f);
		}
		lrg_liquid_flow_get_passed_volume (flow, &after, NULL, NULL);
		g_test_message ("%.4f m3 in 10 s, true 3", after - before);
		g_assert_cmpfloat_with_epsilon (after - before, 3.0, 1e-4);
		check_books (flow);
	}
	{
		/* a box that ends at the ceiling knows that it is full */
		g_autoptr(LrgAirGrid)     grid = new_grid (4.0f, 4.0f, 4.0f, 0.125f);
		g_autoptr(LrgAirSnapshot) snapshot = NULL;
		g_autoptr(LrgLiquidFlow)  flow = NULL;
		const gfloat              low[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat              high[3] = { 4.0f, 2.0f, 4.0f };

		add_box (grid, 0.0f, 2.0f, 0.0f, 4.0f, 2.25f, 4.0f);
		lrg_air_grid_update (grid);
		snapshot = lrg_air_grid_ref_snapshot (grid);
		flow = lrg_liquid_flow_new (NULL, snapshot, 0, low, high);
		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_fill (flow, (const gfloat[3]) { 2.0f, 0.5f, 2.0f }, 3.0f), 32.0, 0.1);
	}
}

/* The slowest wave of a basin: T = 2 L / sqrt (g h), and how long it lasts. */
static void
test_seiche (void)
{
	g_autoptr(LrgAirGrid)    grid = new_grid (16.0f, 4.0f, 4.0f, 0.25f);
	g_autoptr(LrgLiquidFlow) flow = new_flow (grid, 0);
	const gdouble            period = 2.0 * 16.0 / sqrt (G * 1.0);
	gdouble                  last = 0.0;
	gdouble                  first_zero = -1.0;
	gdouble                  last_zero = 0.0;
	gdouble                  top[2] = { 0.0, 0.0 };
	guint                    zeros = 0;
	guint                    i;

	lrg_liquid_flow_set_roughness (flow, 0.0f);
	for (i = 0; i < 64; i++)
	{
		const gfloat p[3] = { 0.125f + 0.25f * (gfloat) i, 0.1f, 2.0f };
		gdouble      h = 1.0 + 0.02 * cos (G_PI * p[0] / 16.0);
		guint        k;

		for (k = 0; k < 16; k++)
			lrg_liquid_flow_add_volume (flow, (const gfloat[3]) { p[0], 0.1f, 0.125f + 0.25f * (gfloat) k }, 0.01f,
			                            (gfloat) (h * 0.0625), NULL);
	}
	for (i = 1; i <= 60 * 60; i++)
	{
		gdouble e;

		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		e = depth_at (flow, 0.2f, 0.1f, 2.0f, NULL) - 1.0;
		if (last < 0.0 && e >= 0.0)
		{
			gdouble at = (i - e / (e - last)) / 60.0;

			if (first_zero < 0.0)
				first_zero = at;
			else
				zeros++;
			last_zero = at;
		}
		if (i / 60.0 < period)
			top[0] = MAX (top[0], e);
		if (i / 60.0 > 60.0 - period)
			top[1] = MAX (top[1], e);
		last = e;
	}
	g_test_message ("period %.3f s, true %.3f; after %.1f periods %.0f %% of the height", (last_zero - first_zero) / zeros,
	                period, 60.0 / period, 100.0 * top[1] / top[0]);
	physics_check ("water", "Longest wave of a basin of 16 m", "2 L / sqrt (g h)", "s", period,
	               (last_zero - first_zero) / zeros, 0.01 * period);
	g_assert_cmpfloat_with_epsilon ((last_zero - first_zero) / zeros, period, 0.01 * period);
	g_assert_cmpfloat (top[1] / top[0], >, 0.8);
	check_books (flow);
}

/* Still water stays still over steps, in corners, behind sills and with walls
 * off the lattice; and the volume is that of the room. */
static void
test_rest (void)
{
	g_autoptr(LrgAirGrid)    grid = new_grid (8.0f, 4.0f, 8.0f, 0.125f);
	g_autoptr(LrgLiquidFlow) flow = NULL;
	const gfloat             p[3] = { 4.0f, 0.9f, 4.0f };
	gdouble                  volume;
	gfloat                   v[3] = { 0.0f, 0.0f, 0.0f };
	guint                    i;
	gfloat                   worst = 0.0f;

	add_box (grid, 0.0f, 0.0f, 0.0f, 0.3f, 4.0f, 8.0f);        /* a wall 0.3 m thick */
	add_box (grid, 2.0f, 0.0f, 2.0f, 3.07f, 0.41f, 3.0f);      /* a step */
	add_box (grid, 5.0f, 0.0f, 5.0f, 6.0f, 2.0f, 6.03f);       /* a pillar */
	add_box (grid, 5.0f, 0.0f, 1.0f, 5.2f, 0.7f, 5.0f);        /* a sill */
	flow = new_flow (grid, 1);
	volume = lrg_liquid_flow_fill (flow, p, 1.0f);
	g_test_message ("filled %.3f m3, true %.3f", volume, 7.7 * 8.0 - 1.07 * 0.41 - 1.03 - 0.2 * 0.7 * 4.0);
	g_assert_cmpfloat_with_epsilon (volume, 7.7 * 8.0 - 1.07 * 0.41 - 1.03 - 0.2 * 0.7 * 4.0, 0.3);
	for (i = 0; i < 300; i++)
	{
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		depth_at (flow, 4.9f, 0.9f, 4.0f, v);
		worst = MAX (worst, fabsf (v[0]) + fabsf (v[2]));
	}
	g_test_message ("fastest %g m/s", worst);
	g_assert_cmpfloat (worst, <, 1e-6f);
	g_assert_true (lrg_liquid_flow_is_still (flow));
	g_assert_cmpuint (lrg_liquid_flow_advance (flow, 1.0f), ==, 0);
	check_books (flow);
}

/* A weir: 4 m wide, water let in until as much goes over as comes.  Critical
 * flow q = (2/3)^1.5 sqrt (g) H^1.5; and a hole under water, Q = 0.61 A
 * sqrt (2 g h). */
static void
test_weir (void)
{
	g_autoptr(LrgAirGrid)    grid = new_grid (16.0f, 4.0f, 4.0f, 0.25f);
	g_autoptr(LrgLiquidFlow) flow = NULL;
	gdouble                  head;

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MAX);
	add_box (grid, 10.0f, 0.0f, 0.0f, 10.25f, 1.0f, 4.0f);
	flow = new_flow (grid, 0);
	lrg_liquid_flow_fill (flow, (const gfloat[3]) { 2.0f, 0.1f, 2.0f }, 1.0f);
	lrg_liquid_flow_add_source (flow, (const gfloat[3]) { 2.0f, 0.1f, 2.0f }, 2.0f, 1.0f, NULL);
	run (flow, 120.0);
	head = depth_at (flow, 6.0f, 0.5f, 2.0f, NULL) - 1.0;
	g_test_message ("1 m3/s over 4 m: head %.4f m, true %.4f", head, pow (0.25 / (0.5443 * sqrt (G)), 2.0 / 3.0));
	physics_check ("water", "Weir of 4 m, 1 m³/s, head", "critical flow", "m", pow (0.25 / (0.5443 * sqrt (G)), 2.0 / 3.0),
	               head, 0.02);
	g_assert_cmpfloat_with_epsilon (head, pow (0.25 / (0.5443 * sqrt (G)), 2.0 / 3.0), 0.02);
	check_books (flow);
	{
		GArray *falls = lrg_liquid_flow_get_falls (flow);
		gdouble rate = 0.0;
		guint   i;

		for (i = 0; i < falls->len; i++)
			rate += g_array_index (falls, LrgLiquidFall, i).rate;
		g_test_message ("%u falls with %.3f m3/s", falls->len, rate);
		g_assert_cmpfloat_with_epsilon (rate, 1.0, 0.03);
	}
}

static void
test_orifice (void)
{
	g_autoptr(LrgAirGrid)    grid = new_grid (16.0f, 4.0f, 8.0f, 0.25f);
	g_autoptr(LrgLiquidFlow) flow = NULL;
	gdouble                  before;
	gdouble                  after;
	gdouble                  h0;
	gdouble                  h1;
	gdouble                  want;
	gdouble                  t = 0.0;

	/* a wall with a hole of 0.5 x 0.5 m at the floor */
	add_box (grid, 8.0f, 0.0f, 0.0f, 8.25f, 4.0f, 3.75f);
	add_box (grid, 8.0f, 0.0f, 4.25f, 8.25f, 4.0f, 8.0f);
	add_box (grid, 8.0f, 0.5f, 3.75f, 8.25f, 4.0f, 4.25f);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MAX);
	flow = new_flow (grid, 0);
	/* the wall is one cell thick, so the hole is a short pipe */
	lrg_liquid_flow_fill (flow, (const gfloat[3]) { 2.0f, 0.1f, 2.0f }, 2.0f);
	run (flow, 2.0);
	h0 = depth_at (flow, 2.0f, 0.5f, 2.0f, NULL);
	before = lrg_liquid_flow_get_volume (flow);
	(void) before;
	while (depth_at (flow, 2.0f, 0.5f, 2.0f, NULL) > 1.2 && t < 300.0)
	{
		run (flow, 0.5);
		t += 0.5;
	}
	h1 = depth_at (flow, 2.0f, 0.5f, 2.0f, NULL);
	after = lrg_liquid_flow_get_volume (flow);
	(void) after;
	/* the head counts from the middle of the hole */
	want = 64.0 / (0.61 * 0.25 * sqrt (2.0 * G)) * 2.0 * (sqrt (h0 - 0.25) - sqrt (h1 - 0.25));
	g_test_message ("from %.2f to %.2f m in %.1f s, true %.1f", h0, h1, t, want);
	physics_check ("water", "Tank empties through 0.25 m² in", "0.61 A sqrt (2 g h)", "s", want,
	               t, 0.12 * want);
	g_assert_cmpfloat_with_epsilon (t, want, 0.12 * want);
	check_books (flow);
}

/* Honey down a slope of one in ten: a film moves by q = g S h3 / (3 nu)
 * (Nusselt). */
static void
test_film (void)
{
	g_autoptr(LrgAirGrid)     grid = new_grid (32.0f, 4.0f, 4.0f, 0.25f);
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	g_autoptr(LrgLiquid)      honey = lrg_liquid_new_preset ("honey");
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	gfloat                    half[3] = { 20.0f, 1.0f, 3.0f };
	gfloat                    m[16];
	gfloat                    q[4];
	const gfloat              one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat                    at[3];
	const gdouble             angle = atan (0.1);
	const gdouble             rate = 0.01;
	gdouble                   h;
	gdouble                   want;

	lrg_math3d_quat_from_axis_angle ((const gfloat[3]) { 0, 0, 1 }, (gfloat) -angle, q);
	at[0] = 16.0f;
	at[1] = 1.0f;
	at[2] = 2.0f;
	lrg_math3d_compose_quat (at, q, one, m);
	lrg_air_grid_add_box (grid, half, m, 1);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MAX);
	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	flow = lrg_liquid_flow_new (honey, snapshot, 0, NULL, NULL);
	g_assert_cmpfloat (lrg_liquid_flow_get_liquid (flow)->viscosity, >, 1.0f);
	lrg_liquid_flow_add_source (flow, (const gfloat[3]) { 1.0f, 3.9f, 2.0f }, 2.0f, (gfloat) rate, NULL);
	run (flow, 400.0);
	h = depth_at (flow, 14.0f, 3.0f, 2.0f, NULL);
	want = cbrt (3.0 * (honey->viscosity / honey->density) * (rate / 4.0) / (G * 0.1));
	g_test_message ("film of honey %.4f m, true %.4f", h, want);
	physics_check ("water", "Honey on a slope of 1 in 10, depth", "Nusselt's film", "mm", want * 1e3,
	               h * 1e3, 100.0 * want);
	g_assert_cmpfloat_with_epsilon (h, want, 0.1 * want);
	check_books (flow);
}

/* Two storeys: water comes out upstairs, runs through a door, down through a
 * hole in the floor, fills the room below, whose door is shut, up to the
 * ceiling, and then stands upstairs.  Then the door below breaks. */
static void
test_building (void)
{
	g_autoptr(LrgAirGrid)     grid = new_grid (12.0f, 6.0f, 8.0f, 0.125f);
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	guint                     door;
	guint                     tap;
	guint                     cells;
	guint                     n_wet;
	gdouble                   below;
	gdouble                   all;
	gdouble                   seconds;
	gint64                    start;

	/* outer walls, the floor between with a hole of 1 x 1 m, a wall upstairs
	 * with a door */
	add_box (grid, 0.0f, 0.0f, 0.0f, 0.25f, 6.0f, 8.0f);
	add_box (grid, 0.0f, 0.0f, 0.0f, 8.0f, 6.0f, 0.25f);
	add_box (grid, 0.0f, 0.0f, 7.75f, 8.0f, 6.0f, 8.0f);
	add_box (grid, 7.75f, 0.0f, 0.0f, 8.0f, 6.0f, 3.0f);
	add_box (grid, 7.75f, 0.0f, 4.0f, 8.0f, 6.0f, 8.0f);
	add_box (grid, 7.75f, 2.0f, 3.0f, 8.0f, 6.0f, 4.0f);
	door = add_box (grid, 7.75f, 0.0f, 3.0f, 8.0f, 2.0f, 4.0f);
	add_box (grid, 0.0f, 2.5f, 0.0f, 8.0f, 2.75f, 5.0f);
	add_box (grid, 0.0f, 2.5f, 6.0f, 8.0f, 2.75f, 8.0f);
	add_box (grid, 0.0f, 2.5f, 5.0f, 5.0f, 2.75f, 6.0f);
	add_box (grid, 6.0f, 2.5f, 5.0f, 8.0f, 2.75f, 6.0f);
	add_box (grid, 4.0f, 2.75f, 0.0f, 4.125f, 6.0f, 3.0f);
	add_box (grid, 4.0f, 2.75f, 4.0f, 4.125f, 6.0f, 8.0f);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MAX);
	flow = new_flow (grid, 1);
	tap = lrg_liquid_flow_add_source (flow, (const gfloat[3]) { 1.5f, 3.0f, 1.5f }, 0.5f, 0.5f, NULL);
	run (flow, 40.0);
	check_books (flow);
	g_test_message ("after 40 s %.3f m upstairs, %.3f m below", depth_at (flow, 2.0f, 3.0f, 2.0f, NULL),
	                depth_at (flow, 2.0f, 0.5f, 2.0f, NULL));
	g_assert_cmpfloat (depth_at (flow, 2.0f, 3.0f, 2.0f, NULL), >, 0.02);
	g_assert_cmpfloat (depth_at (flow, 2.0f, 0.5f, 2.0f, NULL), >, 0.02);
	/* nothing went through the closed door */
	g_assert_cmpfloat (depth_at (flow, 10.0f, 0.5f, 3.5f, NULL), ==, 0.0);

	/* on with the cellar nearly full */
	lrg_liquid_flow_fill (flow, (const gfloat[3]) { 2.0f, 0.5f, 2.0f }, 2.0f);
	start = g_get_monotonic_time ();
	run (flow, 60.0);
	seconds = (g_get_monotonic_time () - start) / 1e6;
	lrg_liquid_flow_set_source_rate (flow, tap, 0.0f);
	run (flow, 60.0);
	check_books (flow);
	below = 7.5 * 7.5 * 2.5;
	lrg_liquid_flow_get_passed_volume (flow, &all, NULL, NULL);
	n_wet = lrg_liquid_flow_get_n_wet (flow, &cells);
	g_test_message ("60 s of flooding took %.2f ms a frame, %u of %u cells wet", seconds * 1000.0 / 3600.0,
	                n_wet, cells);
	g_test_message ("%.1f m3: %.3f m upstairs, true about %.3f", all, depth_at (flow, 2.0f, 3.0f, 6.0f, NULL),
	                (all - below - 0.25) / (7.5 * 7.5 - 0.125 * 6.5));
	/* 2.4 of 2.5 m fills like a full room, with a little pressed in above */
	g_assert_cmpfloat_with_epsilon (depth_at (flow, 2.0f, 3.0f, 6.0f, NULL), (all - below - 0.25) / 55.4, 0.06);

	lrg_air_grid_set_shape_enabled (grid, door, FALSE);
	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	{
		gdouble before = lrg_liquid_flow_get_volume (flow);

		lrg_liquid_flow_set_snapshot (flow, snapshot);
		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), before, 1e-6);
	}
	run (flow, 2.0);
	g_assert_cmpfloat (depth_at (flow, 9.0f, 0.5f, 3.5f, NULL), >, 0.1);
	run (flow, 150.0);
	check_books (flow);
	g_test_message ("after the door broke %.2f m3 are left", lrg_liquid_flow_get_volume (flow));
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow), <, 15.0);
}

/* A wall comes down where water stands, and a floor breaks under it. */
static void
test_changes (void)
{
	g_autoptr(LrgAirGrid)     grid = new_grid (8.0f, 6.0f, 8.0f, 0.125f);
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	guint                     slab = add_box (grid, 0.0f, 2.5f, 0.0f, 8.0f, 2.75f, 8.0f);
	guint                     block = add_box (grid, 3.0f, 2.75f, 3.0f, 5.0f, 5.0f, 5.0f);
	gdouble                   volume;

	lrg_air_grid_set_shape_enabled (grid, block, FALSE);
	flow = new_flow (grid, 1);
	volume = lrg_liquid_flow_fill (flow, (const gfloat[3]) { 1.0f, 3.0f, 1.0f }, 3.05f);
	g_assert_cmpfloat_with_epsilon (volume, 64.0 * 0.3, 0.05);
	lrg_air_grid_set_shape_enabled (grid, block, TRUE);
	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	lrg_liquid_flow_set_snapshot (flow, snapshot);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), volume, 1e-4);
	run (flow, 60.0);
	g_test_message ("beside the block %.3f m, true %.3f", depth_at (flow, 1.0f, 3.0f, 1.0f, NULL), 64.0 * 0.3 / 60.0);
	g_assert_cmpfloat_with_epsilon (depth_at (flow, 1.0f, 3.0f, 1.0f, NULL), 64.0 * 0.3 / 60.0, 0.004);

	lrg_air_grid_set_shape_enabled (grid, slab, FALSE);
	lrg_air_grid_update (grid);
	g_clear_pointer (&snapshot, lrg_air_snapshot_unref);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	lrg_liquid_flow_set_snapshot (flow, snapshot);
	run (flow, 60.0);
	g_test_message ("on the ground %.3f m", depth_at (flow, 1.0f, 0.5f, 1.0f, NULL));
	g_assert_cmpfloat_with_epsilon (depth_at (flow, 1.0f, 0.5f, 1.0f, NULL), 0.3, 0.007);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), volume, 1e-4);
}

/* Forty walls, floors and holes come and go at random: what the flow made of
 * the changes is what it makes of the place seen for the first time. */
static void
test_patches (void)
{
	g_autoptr(LrgAirGrid)    grid = new_grid (16.0f, 6.0f, 16.0f, 0.25f);
	g_autoptr(GRand)         rand = g_rand_new_with_seed (5);
	g_autoptr(LrgLiquidFlow) flow = NULL;
	guint                    shapes[40];
	gboolean                 on[40];
	guint                    i;
	guint                    round;

	for (i = 0; i < 40; i++)
	{
		const gfloat x = (gfloat) g_rand_double_range (rand, 0.0, 12.0);
		const gfloat y = (gfloat) g_rand_double_range (rand, 0.0, 4.0);
		const gfloat z = (gfloat) g_rand_double_range (rand, 0.0, 12.0);

		shapes[i] = add_box (grid, x, y, z, x + (gfloat) g_rand_double_range (rand, 0.25, 4.0),
		                     y + (gfloat) g_rand_double_range (rand, 0.25, 2.0), z + (gfloat) g_rand_double_range (rand, 0.25, 4.0));
		on[i] = TRUE;
	}
	flow = new_flow (grid, 0);
	for (round = 1; round <= 60; round++)
	{
		g_autoptr(LrgAirSnapshot) snapshot = NULL;
		g_autoptr(LrgLiquidFlow)  fresh = NULL;
		guint                     cells[2];

		i = (guint) g_rand_int_range (rand, 0, 40);
		on[i] = !on[i];
		lrg_air_grid_set_shape_enabled (grid, shapes[i], on[i]);
		lrg_air_grid_update (grid);
		snapshot = lrg_air_grid_ref_snapshot (grid);
		lrg_liquid_flow_set_snapshot (flow, snapshot);
		fresh = lrg_liquid_flow_new (NULL, snapshot, 0, NULL, NULL);
		(void) lrg_liquid_flow_get_n_wet (flow, &cells[0]);
		(void) lrg_liquid_flow_get_n_wet (fresh, &cells[1]);
		g_assert_cmpuint (cells[0], ==, cells[1]);
		if (round < 60)
			continue;

		/* the same flood in both */
		for (i = 0; i < 20; i++)
		{
			const gfloat p[3] = { (gfloat) g_rand_double_range (rand, 0.5, 15.5), 5.9f,
				                  (gfloat) g_rand_double_range (rand, 0.5, 15.5) };

			g_assert_cmpfloat (lrg_liquid_flow_add_volume (flow, p, 0.6f, 3.0f, NULL), ==,
			                   lrg_liquid_flow_add_volume (fresh, p, 0.6f, 3.0f, NULL));
		}
		run (flow, 5.0);
		run (fresh, 5.0);
		for (i = 0; i < 4000; i++)
		{
			const gfloat x = (gfloat) g_rand_double_range (rand, 0.1, 15.9);
			const gfloat y = (gfloat) g_rand_double_range (rand, 0.0, 5.9);
			const gfloat z = (gfloat) g_rand_double_range (rand, 0.1, 15.9);

			g_assert_cmpfloat_with_epsilon (depth_at (flow, x, y, z, NULL), depth_at (fresh, x, y, z, NULL), 1e-4);
		}
		check_books (flow);
	}
}

static gboolean
take (const LrgLiquidFall *fall,
      gfloat               volume,
      gpointer             user_data)
{
	gdouble *sum = user_data;

	g_assert_cmpfloat (fall->height, >, 0.5f);
	*sum += volume;
	return TRUE;
}

static void
gale (const gfloat *point,
      gfloat       *out,
      gpointer      user_data)
{
	out[0] = 20.0f;
	out[1] = out[2] = 0.0f;
}

/* Bodies: a crate raises the level by what it displaces, floats at its draft,
 * is carried along; wind piles water up; falls can be taken; rain; a river
 * outside comes in. */
static void
test_both_ways (void)
{
	g_autoptr(LrgAirGrid)       grid = new_grid (8.0f, 4.0f, 8.0f, 0.25f);
	g_autoptr(LrgLiquidFlow)    pool = new_flow (grid, 0);
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgBuoyancy)      buoyancy = lrg_buoyancy_new (world);
	g_autoptr(LrgPhysicsShape)  crate = lrg_physics_shape_new_box (0.5f, 0.4f, 0.5f);
	const gfloat                down[3] = { 0.0f, (gfloat) -G, 0.0f };
	const gfloat                at[3] = { 4.0f, 3.0f, 4.0f };
	guint                       body;
	guint                       i;
	gdouble                     volume;
	gdouble                     high = 0.0;
	gfloat                      p[3];

	volume = lrg_liquid_flow_fill (pool, at, 1.5f);
	lrg_dynamics_world_set_gravity (world, down, NULL);
	lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (pool));
	lrg_dynamics_world_add_body (world, crate, LRG_DYNAMICS_BODY_DYNAMIC, 400.0f, at, NULL, &body, NULL);
	for (i = 0; i < 60 * 90; i++)
	{
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		lrg_liquid_flow_advance (pool, 1.0f / 60.0f);
		high = MAX (high, depth_at (pool, 1.0f, 1.0f, 1.0f, NULL));
	}
	lrg_dynamics_world_get_position (world, body, p, NULL);
	g_test_message ("level %.4f m, true %.4f; wave to %.3f; crate %.4f under it, true %.4f",
	                depth_at (pool, 1.0f, 1.0f, 1.0f, NULL), 1.5 + 0.4 / 0.9982 / 64.0, high,
	                depth_at (pool, 1.0f, 1.0f, 1.0f, NULL) - p[1] + 0.4, 0.4 / 0.9982);
	g_assert_cmpfloat_with_epsilon (depth_at (pool, 1.0f, 1.0f, 1.0f, NULL), 1.5 + 0.4 / 0.9982 / 64.0, 0.002);
	physics_check ("water", "Crate in a closed pool, draft", "Archimedes", "m", 0.4 / 0.9982,
	               depth_at (pool, 1.0f, 1.0f, 1.0f, NULL) - p[1] + 0.4, 0.01);
	g_assert_cmpfloat_with_epsilon (depth_at (pool, 1.0f, 1.0f, 1.0f, NULL) - p[1] + 0.4, 0.4 / 0.9982, 0.01);
	g_assert_cmpfloat (high, >, 1.52);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (pool), volume, 0.001 * volume);
	lrg_dynamics_world_remove_body (world, body, NULL);
	for (i = 0; i < 60 * 60; i++)
	{
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		lrg_liquid_flow_advance (pool, 1.0f / 60.0f);
	}
	g_assert_cmpfloat_with_epsilon (depth_at (pool, 1.0f, 1.0f, 1.0f, NULL), 1.5, 0.002);

	/* set-up by wind: slope = stress / (rho g h) */
	{
		gdouble slope = 0.0;
		gdouble want = 1.2 * 0.0013 * 400.0 / (998.2 * G * 1.5);

		lrg_liquid_flow_set_wind (pool, gale, NULL, NULL);
		/* it swings about its new rest: the mean of ten periods */
		for (i = 0; i < 2502; i++)
		{
			lrg_liquid_flow_advance (pool, 1.0f / 60.0f);
			slope += (depth_at (pool, 7.5f, 1.0f, 4.0f, NULL) - depth_at (pool, 0.5f, 1.0f, 4.0f, NULL)) / 7.0 / 2502.0;
		}
		g_test_message ("wind of 20 m/s tilts it by %.3g, true %.3g", slope, want);
		physics_check ("water", "Wind of 20 m/s tilts a pool by", "stress / (rho g h)", "mm/m", want * 1e3,
		               slope * 1e3, 100.0 * want);
		g_assert_cmpfloat_with_epsilon (slope, want, 0.1 * want);
		lrg_liquid_flow_set_wind (pool, NULL, NULL, NULL);
	}

	/* falls taken by another, rain, the sea outside */
	{
		g_autoptr(LrgAirGrid)    yard = new_grid (8.0f, 4.0f, 8.0f, 0.25f);
		g_autoptr(LrgLiquidFlow) flow = NULL;
		gdouble                  taken = 0.0;
		gdouble                  spilled;

		add_box (yard, 0.0f, 0.0f, 0.0f, 4.0f, 2.0f, 8.0f);
		lrg_air_grid_set_open_sides (yard, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MAX);
		flow = new_flow (yard, 0);
		lrg_liquid_flow_set_spill (flow, take, 1.0f, &taken, NULL);
		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_add_volume (flow, (const gfloat[3]) { 2, 2.5f, 4 }, 1.0f, 1.0f, NULL), 1.0, 1e-6);
		run (flow, 20.0);
		lrg_liquid_flow_get_passed_volume (flow, NULL, NULL, &spilled);
		g_test_message ("%.3f of 1 m3 fell", taken);
		g_assert_cmpfloat (taken, >, 0.6);
		g_assert_cmpfloat_with_epsilon (spilled, taken, 1e-4);
		check_books (flow);
		lrg_liquid_flow_set_spill (flow, NULL, 1.0f, NULL, NULL);
		lrg_liquid_flow_set_rain (flow, 36.0f);
		run (flow, 10.0);
		check_books (flow);
		lrg_liquid_flow_set_rain (flow, 0.0f);
		lrg_liquid_flow_set_outer_level (flow, TRUE, 1.0f);
		run (flow, 60.0);
		g_test_message ("the sea stands at %.3f m inside", depth_at (flow, 6.0f, 0.5f, 4.0f, NULL));
		g_assert_cmpfloat_with_epsilon (depth_at (flow, 6.0f, 0.5f, 4.0f, NULL), 1.0, 0.05);
		check_books (flow);
	}
}

/* Water that fell on a floor with a hole of a cell, seen as a mesh. */
static void
test_mesh (void)
{
	g_autoptr(LrgAirGrid)      grid = new_grid (4.0f, 4.0f, 4.0f, 0.25f);
	g_autoptr(LrgLiquidFlow)   flow = new_flow (grid, 0);
	g_autoptr(LrgWaterSurface) surface = lrg_water_surface_new ();
	g_autoptr(LrgMeshData)     mesh = NULL;
	g_autoptr(LrgLiquid)       water = lrg_liquid_new_preset ("water");
	const gfloat               wind[3] = { 10.0f, 0.0f, 0.0f };

	lrg_liquid_flow_set_gravity (flow, 9.81f);
	lrg_liquid_setup_surface (water, surface);
	g_assert_null (lrg_liquid_flow_create_mesh (flow));
	lrg_liquid_flow_fill (flow, (const gfloat[3]) { 2, 0.2f, 2 }, 0.5f);
	lrg_liquid_flow_advance (flow, 0.01f);
	g_assert_true (lrg_liquid_flow_update_surface (flow, surface));
	g_assert_false (lrg_liquid_flow_update_surface (flow, surface));
	mesh = lrg_liquid_flow_create_mesh (flow);
	g_assert_nonnull (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >, 100);
	/* JONSWAP: 10 m/s over 10 km make 0.51 m */
	g_assert_cmpfloat_with_epsilon (lrg_liquid_wind_waves (surface, wind, 10000.0f, 3), 0.511, 0.01);
	{
		/* and the drawn sea is as high: four times its standard deviation */
		gdouble sum = 0.0;
		guint   i;

		for (i = 0; i < 20000; i++)
		{
			gfloat o[3];

			lrg_water_surface_evaluate (surface, (gfloat) (i % 200) * 3.7f, (gfloat) (i / 200) * 7.3f, 0.0f, o, NULL);
			sum += o[1] * o[1];
		}
		g_test_message ("drawn waves %.3f m", 4.0 * sqrt (sum / 20000.0));
		g_assert_cmpfloat_with_epsilon (4.0 * sqrt (sum / 20000.0), 0.511, 0.08);
	}
	lrg_water_surface_set_moving_mesh (surface, NULL, 0, NULL, NULL, NULL, 0);
}

/* A slit in a wall, a third of a cell wide, passes what a weir of its width
 * does, at any step: critical flow, q = (2/3)^1.5 sqrt(g) h^1.5. */
static void
test_slit (void)
{
	const gdouble times[] = { 1.0 / 30.0, 1.0 / 60.0, 1.0 / 400.0 };
	const gfloat  left[3] = { 1.0f, 0.2f, 2.0f };
	guint         t;

	for (t = 0; t < G_N_ELEMENTS (times); t++)
	{
		g_autoptr(LrgAirGrid)    grid = new_grid (8.0f, 2.0f, 4.0f, 0.125f);
		g_autoptr(LrgLiquidFlow) flow = NULL;
		const gdouble            width = 0.09;
		gdouble                  h = 0.5;
		gdouble                  out = 0.0;
		gdouble                  here = 0.0;
		g_autoptr(LrgAirSnapshot) open = NULL;
		guint                    plug;
		guint                    i;

		add_box (grid, 4.0f, 0.0f, 0.0f, 4.25f, 2.0f, 2.05f);
		add_box (grid, 4.0f, 0.0f, (gfloat) (2.05 + width), 4.25f, 2.0f, 4.0f);
		plug = add_box (grid, 4.0f, 0.0f, 2.0f, 4.25f, 2.0f, 2.2f);
		flow = new_flow (grid, 1);
		lrg_liquid_flow_fill (flow, left, 0.5f);
		lrg_air_grid_set_shape_enabled (grid, plug, FALSE);
		lrg_air_grid_update (grid);
		open = lrg_air_grid_ref_snapshot (grid);
		lrg_liquid_flow_set_snapshot (flow, open);
		for (i = 0; i < (guint) (10.0 / times[t]); i++)
		{
			const gdouble q = pow (2.0 / 3.0, 1.5) * sqrt (G) * h * sqrt (h) * width;

			lrg_liquid_flow_advance (flow, (gfloat) times[t]);
			out += q * times[t];
			h = 0.5 - out / 16.0;
		}
		for (i = 0; i < 16 * 16; i++)
		{
			const gfloat    p[3] = { 4.5f + 0.25f * (gfloat) (i % 14), 0.05f, 0.125f + 0.25f * (gfloat) (i / 16) };
			LrgLiquidSample s;

			if (i % 16 < 14 && lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s))
				here += (s.surface - s.floor) * 0.0625;
		}
		g_test_message ("steps of %.2f ms: %.3f m3 went through, %.3f by the weir's law", 1000.0 * times[t], here, out);
		g_assert_cmpfloat_with_epsilon (here, out, 0.12 * out);
	}
}

/* A block that hangs in the water: it stood at 5.5 m over it for ever instead of 8, for
 * the openings over and under it each brought the pressure of the whole side. */
static void
test_hanging (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 8.0f, 12.0f, 8.0f };
	const gfloat              half[3] = { 2.25f, 1.5f, 2.25f };
	const gfloat              start[3] = { 0.5f, 0.5f, 0.5f };
	const gfloat              over[3] = { 4.1f, 7.0f, 4.1f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	LrgLiquidSample           s;
	gfloat                    m[16];
	guint                     i;

	lrg_air_grid_set_open_sides (grid, (LrgAirSides) (LRG_AIR_SIDE_ALL & ~LRG_AIR_SIDE_Y_MIN));
	lrg_math3d_identity (m);
	m[12] = m[14] = 4.0f;
	m[13] = 3.25f;
	lrg_air_grid_add_box (grid, half, m, 1);
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	flow = lrg_liquid_flow_new (NULL, snap, 1, NULL, NULL);
	lrg_liquid_flow_set_outer_level (flow, TRUE, 8.0f);
	(void) lrg_liquid_flow_fill (flow, start, 1.7f);
	for (i = 0; i < 60 * 30; i++)
		(void) lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), over, &s));
	g_assert_cmpfloat_with_epsilon (s.surface, 8.0f, 0.02f);
	g_assert_cmpfloat (hypotf (s.velocity[0], s.velocity[2]), <, 0.02f);
}

/* The sea stands before a wall; a hole in it is made afterwards. */
static void
test_breach (void)
{
	g_autoptr(LrgAirGrid)     grid = new_grid (8.0f, 4.0f, 8.0f, 0.25f);
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	g_autoptr(LrgAirSnapshot) open = NULL;
	guint                     wall;

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_X_MIN);
	wall = add_box (grid, 0.0f, 0.0f, 0.0f, 0.25f, 4.0f, 8.0f);
	flow = new_flow (grid, 0);
	lrg_liquid_flow_set_outer_level (flow, TRUE, 1.0f);
	run (flow, 1.0);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow), ==, 0.0);
	lrg_air_grid_set_shape_enabled (grid, wall, FALSE);
	lrg_air_grid_update (grid);
	open = lrg_air_grid_ref_snapshot (grid);
	lrg_liquid_flow_set_snapshot (flow, open);
	run (flow, 60.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), 64.0, 1.0);
	check_books (flow);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_data_func ("/liquid/flow/dam-dry", GINT_TO_POINTER (0), test_dam);
	g_test_add_data_func ("/liquid/flow/dam-wet", GINT_TO_POINTER (1), test_dam);
	g_test_add_func ("/liquid/flow/tap", test_tap);
	g_test_add_func ("/liquid/flow/breach", test_breach);
	g_test_add_func ("/liquid/flow/seiche", test_seiche);
	g_test_add_func ("/liquid/flow/rest", test_rest);
	g_test_add_func ("/liquid/flow/weir", test_weir);
	g_test_add_func ("/liquid/flow/orifice", test_orifice);
	g_test_add_func ("/liquid/flow/film", test_film);
	g_test_add_func ("/liquid/flow/building", test_building);
	g_test_add_func ("/liquid/flow/changes", test_changes);
	g_test_add_func ("/liquid/flow/patches", test_patches);
	g_test_add_func ("/liquid/flow/both-ways", test_both_ways);
	g_test_add_func ("/liquid/flow/mesh", test_mesh);
	g_test_add_func ("/liquid/flow/slit", test_slit);
	g_test_add_func ("/liquid/flow/hanging", test_hanging);
	return g_test_run ();
}
