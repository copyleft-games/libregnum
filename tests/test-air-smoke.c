/* test-air-smoke.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSmoke: smoke that is neither lost nor made, cold air that runs under
 * warm air at Benjamin's speed, the plume over a fire against McCaffrey's
 * measurements, a draft through a window, a box that moves, and the graphics
 * card against the processor.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>
#include "lrg-physics-check.h"

static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, 1);
}

static void
near_to (gdouble got,
         gdouble want,
         gdouble share)
{
	g_assert_cmpfloat (fabs (got / want - 1.0), <, share);
}

/* A closed hall of the inner size @x, @y, @z from 0, walls of 0.25 m. */
static LrgAirFlow *
hall (gfloat       x,
      gfloat       y,
      gfloat       z,
      gfloat       cell,
      LrgAirGrid **out_grid)
{
	const gfloat min[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat size[3] = { x + 2.0f, y + 2.0f, z + 2.0f };
	LrgAirGrid  *grid = lrg_air_grid_new (min, size, cell);

	box (grid, -0.25f, -0.25f, -0.25f, x + 0.25f, 0.0f, z + 0.25f);
	box (grid, -0.25f, y, -0.25f, x + 0.25f, y + 0.25f, z + 0.25f);
	box (grid, -0.25f, 0.0f, -0.25f, 0.0f, y, z + 0.25f);
	box (grid, x, 0.0f, -0.25f, x + 0.25f, y, z + 0.25f);
	box (grid, 0.0f, 0.0f, -0.25f, x, y, 0.0f);
	box (grid, 0.0f, 0.0f, z, x, y, z + 0.25f);
	while (lrg_air_grid_update (grid))
		;
	*out_grid = grid;
	return lrg_air_flow_new (grid);
}

/* kg of soot and mean kelvin over 293.15 in the box. */
static gdouble
total (LrgAirSmoke *smoke,
       gdouble     *out_heat)
{
	guint              n[3];
	g_autofree gfloat *f = lrg_air_smoke_read (smoke, n);
	gfloat             lo[3];
	gfloat             hi[3];
	gfloat             h;
	gdouble            sum = 0.0;
	gdouble            heat = 0.0;
	gsize              i;

	lrg_air_smoke_get_box (smoke, lo, hi, &h);
	for (i = 0; i < (gsize) n[0] * n[1] * n[2]; i++)
		if (f[5u * i + 3u] > 0.0f)
		{
			sum += f[5u * i + 4u];
			heat += f[5u * i + 3u] - 293.15f;
		}
	if (out_heat != NULL)
		*out_heat = heat * h * h * h;
	return sum * h * h * h;
}

/* A hot puff in a closed room, and a source: what went in is there. */
static void
test_kept (void)
{
	g_autoptr(LrgAirGrid)  grid = NULL;
	g_autoptr(LrgAirFlow)  flow = hall (4.0f, 3.0f, 4.0f, 0.125f, &grid);
	g_autoptr(LrgAirSmoke) smoke = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat           center[3] = { 2.0f, 1.5f, 2.0f };
	const gfloat           size[3] = { 5.0f, 4.0f, 5.0f };
	const gfloat           at[3] = { 1.2f, 0.6f, 2.0f };
	const gfloat           away[3] = { 5.0f, 0.0f, 0.0f };
	gdouble                heat;
	gdouble                kg;
	guint                  i;

	smoke = lrg_air_smoke_new (flow, center, size, 0, LRG_AIR_BACKEND_CPU, NULL, &error);
	g_assert_no_error (error);
	g_object_set (smoke, "cooling", 0.0f, NULL);
	lrg_air_smoke_puff (smoke, at, 0.4f, away, 0.01f, 60000.0f);
	(void) lrg_air_smoke_add_source (smoke, at, 0.3f, NULL, 0.001f, 2000.0f);
	for (i = 0; i < 240; i++)
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
	kg = total (smoke, &heat);
	g_test_message ("%.6f kg of 0.014, %.1f K m3 of %.1f", kg, heat, (60000.0 + 8000.0) / (1.2 * 1005.0));
	physics_check ("smoke", "Smoke in a closed room after 4 s", "mass is kept", "g", 14.0,
	               kg * 1e3, 0.014);
	physics_check ("smoke", "Heat in it", "energy is kept", "K m³", 68000.0 / (1.2 * 1005.0),
	               heat, 0.0564);
	g_assert_cmpfloat (fabs (kg / 0.014 - 1.0), <, 1e-3);
	g_assert_cmpfloat (fabs (heat * 1.2 * 1005.0 / 68000.0 - 1.0), <, 1e-3);
	{
		/* it answers for the flow */
		LrgAirSample air;
		gdouble      sum = 0.0;

		lrg_air_flow_step (flow, 1.0 / 60.0);
		for (i = 0; i < 8; i++)
		{
			const gfloat p[3] = { 0.5f + 0.4f * (gfloat) i, 2.6f, 2.0f };

			g_assert_true (lrg_air_flow_sample (flow, p, &air));
			sum += air.content[LRG_AIR_SOOT];
		}
		g_test_message ("under the ceiling: %.2f mg/m3 where the room has %.2f", sum / 8.0 * 1e6, 0.014 / 48.0 * 1e6);
		g_assert_cmpfloat (sum / 8.0, >, 0.5 * 0.014 / 48.0);
	}
}

/* Cold air behind a wall that goes away: it runs along the floor at
 * U = 0.5 sqrt (g' H) (Benjamin 1968; experiments: 0.45 to 0.5). */
static void
test_front (void)
{
	g_autoptr(LrgAirGrid)  grid = NULL;
	g_autoptr(LrgAirFlow)  flow = hall (8.0f, 1.0f, 0.5f, 0.0625f, &grid);
	g_autoptr(LrgAirSmoke) smoke = NULL;
	const gfloat           center[3] = { 4.0f, 0.5f, 0.25f };
	const gfloat           size[3] = { 8.5f, 1.5f, 1.0f };
	gfloat                 lo[3];
	gfloat                 hi[3];
	gfloat                 h;
	gfloat                 front[2] = { 0.0f, 0.0f };
	gdouble                want;
	guint                  i;

	/* the right half is a warm room, until the wall between them goes */
	{
		const guint     wall = box (grid, 3.9375f, 0.0f, 0.0f, 4.0f, 1.0f, 0.5f);
		const gfloat    right[3] = { 6.0f, 0.5f, 0.25f };
		g_autoptr(LrgAirSnapshot) snap = NULL;
		LrgAirSample    warm;

		while (lrg_air_grid_update (grid))
			;
		snap = lrg_air_grid_ref_snapshot (grid);
		lrg_air_flow_step (flow, 0.0);
		lrg_air_sample_init_standard (&warm, 101325.0, 313.15, 0.5);
		g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), lrg_air_snapshot_get_room_at (snap, right), &warm));
		g_object_set (lrg_air_flow_get_gas (flow), "wall-heat", FALSE, NULL);
		lrg_air_flow_step (flow, 0.0);
		smoke = lrg_air_smoke_new (flow, center, size, 0, LRG_AIR_BACKEND_CPU, NULL, NULL);
		g_object_set (smoke, "cooling", 0.0f, "swirl", 0.0f, NULL);
		lrg_air_grid_remove_shape (grid, wall);
		while (lrg_air_grid_update (grid))
			;
	}
	for (i = 1; i <= 360; i++)
	{
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
		if (i == 180 || i == 360)
		{
			guint              n[3];
			g_autofree gfloat *f = lrg_air_smoke_read (smoke, n);
			gfloat             furthest = 4.0f;
			guint              x;

			lrg_air_smoke_get_box (smoke, lo, hi, &h);
			for (x = 0; x < n[0]; x++)
			{
				/* a cell above the floor, in the middle */
				gsize at = x + (gsize) n[0] * ((guint) ((0.09f - lo[1]) / h) + (gsize) n[1] * (guint) ((0.25f - lo[2]) / h));

				if (f[5u * at + 3u] > 0.0f && f[5u * at + 3u] < 303.15f)
					furthest = MAX (furthest, lo[0] + h * ((gfloat) x + 0.5f));
			}
			front[i / 180u - 1u] = furthest;
		}
	}
	/* g' = g dT / T, with the lift of this model, T of the warm side */
	want = 0.5 * sqrt (9.81 * 20.0 / 313.15 * 1.0);
	g_test_message ("the front went from %.2f to %.2f m: %.3f m/s, Benjamin %.3f", (gdouble) front[0], (gdouble) front[1],
	                (gdouble) (front[1] - front[0]) / 3.0, want);
	physics_check ("smoke", "Cold air runs under warm air, 1 m deep", "Benjamin 1968", "m/s", want,
	               (front[1] - front[0]) / 3.0, 0.15 * want);
	g_assert_cmpfloat (fabs ((front[1] - front[0]) / 3.0 / want - 1.0), <, 0.15);
}

/* The slowest and the fastest, the coldest and the warmest in the box. */
static void
extremes (LrgAirSmoke *smoke,
          gdouble     *out_speed,
          gdouble     *out_cold,
          gdouble     *out_warm)
{
	guint              n[3];
	g_autofree gfloat *f = lrg_air_smoke_read (smoke, n);
	gsize              i;

	*out_speed = 0.0;
	*out_cold = G_MAXDOUBLE;
	*out_warm = 0.0;
	for (i = 0; i < (gsize) n[0] * n[1] * n[2]; i++)
		if (f[5u * i + 3u] != 0.0f)
		{
			const gfloat *c = f + 5u * i;

			g_assert_true (isfinite (c[0]) && isfinite (c[1]) && isfinite (c[2]) && isfinite (c[3]) && isfinite (c[4]));
			g_assert_cmpfloat (c[4], >=, 0.0f);
			*out_speed = MAX (*out_speed, sqrt ((gdouble) c[0] * c[0] + (gdouble) c[1] * c[1] + (gdouble) c[2] * c[2]));
			*out_cold = MIN (*out_cold, c[3]);
			*out_warm = MAX (*out_warm, c[3]);
		}
}

/* Blasts at 300 m/s and steps of all lengths, on the processor and the card:
 * far more than one cell in a step.  Nothing may be lost or made, and nothing
 * may get colder than the room was. */
static void
test_blasts (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgAirGrid)    grid = NULL;
		g_autoptr(LrgAirFlow)    flow = hall (4.0f, 3.0f, 4.0f, 0.25f, &grid);
		g_autoptr(LrgAirSmoke)   smoke = NULL;
		g_autoptr(LrgGpuCompute) compute = NULL;
		g_autoptr(GRand)         rand = g_rand_new_with_seed (3);
		g_autoptr(GError)        error = NULL;
		const gfloat             center[3] = { 2.0f, 1.5f, 2.0f };
		const gfloat             size[3] = { 5.0f, 4.0f, 5.0f };
		const gfloat             at[3] = { 1.2f, 1.0f, 2.0f };
		gdouble                  kg = 0.0;
		gdouble                  speed;
		gdouble                  cold;
		gdouble                  warm;
		guint                    i;

		if (k == 1 && (compute = lrg_gpu_compute_new_windowless (&error)) == NULL)
		{
			g_test_message ("no card: %s", error->message);
			return;
		}
		smoke = lrg_air_smoke_new (flow, center, size, 0, k == 0 ? LRG_AIR_BACKEND_CPU : LRG_AIR_BACKEND_GPU, compute, &error);
		g_assert_no_error (error);
		for (i = 0; i < 400; i++)
		{
			if (i % 10 == 0 && i < 300)
			{
				const gfloat away[3] = { (gfloat) g_rand_double_range (rand, -300.0, 300.0),
					                     (gfloat) g_rand_double_range (rand, -100.0, 100.0), 0.0f };

				lrg_air_smoke_puff (smoke, at, 0.4f, away, 0.001f, 20000.0f);
				kg += 0.001;
			}
			lrg_air_smoke_step (smoke, (gfloat) pow (10.0, g_rand_double_range (rand, -4.0, -1.0)));
		}
		extremes (smoke, &speed, &cold, &warm);
		g_test_message ("%s: %.5f kg of %.5f, %.1f m/s, %.1f to %.1f K", k == 0 ? "processor" : "card", total (smoke, NULL), kg,
		                speed, cold, warm);
		near_to (total (smoke, NULL), kg, 5e-3);
		g_assert_cmpfloat (cold, >, 293.0);
		/* 600 kJ in 48 m3 of air: 10 K, were it even and nothing shone away */
		g_assert_cmpfloat (warm, <, 293.15 + 60.0);
		g_assert_cmpfloat (speed, <, 100.0);
	}
}

/* A gale of 20 m/s at -10 C along a wall that the side of the box lies near,
 * for 15 s.  Air that comes in through the side brings no more than the
 * pressure of the wind (Bernoulli): at the height of the wall it blows with
 * 16 m/s, a gust of 3.5 sigma (EN 1991-1-4: 3.8 m/s) with 29, and half as much
 * again round an edge.  And nothing is colder than outside. */
static void
test_gale (void)
{
	const gfloat           min[3] = { -8.0f, -1.0f, -8.0f };
	const gfloat           size[3] = { 24.0f, 8.0f, 20.0f };
	g_autoptr(LrgAirGrid)  grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirFlow)  flow = NULL;
	g_autoptr(LrgAirSmoke) smoke = NULL;
	const gfloat           center[3] = { 4.0f, 1.5f, 3.0f };
	const gfloat           extent[3] = { 8.0f, 4.0f, 6.0f };
	const gfloat           fire[3] = { 2.0f, 0.5f, 5.0f };
	LrgAirSample           cold;
	gdouble                most = 0.0;
	gdouble                least = G_MAXDOUBLE;
	guint                  i;

	box (grid, -9.0f, -1.0f, -9.0f, 20.0f, 0.0f, 20.0f);
	box (grid, -0.25f, 0.0f, -0.25f, 4.25f, 2.75f, 4.25f);
	while (lrg_air_grid_update (grid))
		;
	flow = lrg_air_flow_new (grid);
	lrg_air_sample_init_standard (&cold, 101325.0, 263.15, 0.5);
	lrg_air_gas_set_outside (lrg_air_flow_get_gas (flow), &cold);
	lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 20.0f, 3.0f);
	lrg_air_flow_finish (flow);
	lrg_air_flow_step (flow, 0.0);
	smoke = lrg_air_smoke_new (flow, center, extent, 0, LRG_AIR_BACKEND_CPU, NULL, NULL);
	(void) lrg_air_smoke_add_source (smoke, fire, 0.5f, NULL, 0.0005f, 50000.0f);
	for (i = 1; i <= 900; i++)
	{
		if (i % 300 == 0)
		{
			/* the box goes to and fro */
			const gfloat next[3] = { i % 600 == 0 ? 4.0f : 7.0f, 1.5f, i % 600 == 0 ? 3.0f : 5.5f };

			lrg_air_smoke_set_center (smoke, next);
		}
		lrg_air_flow_step (flow, 1.0 / 60.0);
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
		if (i % 20 == 1)
		{
			gdouble speed;
			gdouble low;
			gdouble warm;

			extremes (smoke, &speed, &low, &warm);
			most = MAX (most, speed);
			least = MIN (least, low);
		}
	}
	g_test_message ("fastest %.1f m/s, coldest %.2f K", most, least);
	g_assert_cmpfloat (most, <, 43.0);
	g_assert_cmpfloat (most, >, 15.0);
	g_assert_cmpfloat (least, >, 263.15 - 0.5);
}

/* The plume over 20 kW, of which 70 % go into the air: McCaffrey 1979, for
 * z / Q^(2/5) over 0.2: v = 1.1 Q^(1/5) (z / Q^(2/5))^(-1/3) and
 * dT = 21.6 K ... (z / Q^(2/5))^(-5/3), with Q in kW and z in m. */
static void
test_plume (void)
{
	g_autoptr(LrgAirGrid)  grid = NULL;
	g_autoptr(LrgAirFlow)  flow = hall (4.0f, 5.0f, 4.0f, 0.125f, &grid);
	g_autoptr(LrgAirSmoke) smoke = NULL;
	const gfloat           center[3] = { 2.0f, 2.5f, 2.0f };
	const gfloat           size[3] = { 5.0f, 6.0f, 5.0f };
	const gfloat           fire[3] = { 2.0f, 0.2f, 2.0f };
	const gdouble          q = 20.0;
	gdouble                speed = 0.0;
	gdouble                warm = 0.0;
	gdouble                scaled;
	gdouble                mean[9][9][2];
	guint                  count = 0;
	guint                  i;

	memset (mean, 0, sizeof mean);
	smoke = lrg_air_smoke_new (flow, center, size, 0, LRG_AIR_BACKEND_CPU, NULL, NULL);
	g_object_set (smoke, "cooling", 0.0f, "swirl", 0.0f, NULL);
	(void) lrg_air_smoke_add_source (smoke, fire, 0.3f, NULL, 0.0002f, (gfloat) (0.7 * q * 1000.0));
	for (i = 1; i <= 420; i++)
	{
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
		if (i > 180 && i % 6 == 0)
		{
			guint              n[3];
			g_autofree gfloat *f = lrg_air_smoke_read (smoke, n);
			gfloat             lo[3];
			gfloat             hi[3];
			gfloat             h;
			gint               x;
			gint               z;

			lrg_air_smoke_get_box (smoke, lo, hi, &h);
			for (z = 0; z < 9; z++)
				for (x = 0; x < 9; x++)
				{
					gsize at = (gsize) ((gint) ((2.0f - lo[0]) / h) + x - 4)
					           + (gsize) n[0] * ((gsize) ((2.7f - lo[1]) / h) + (gsize) n[1] * (gsize) ((gint) ((2.0f - lo[2]) / h) + z - 4));

					mean[z][x][0] += f[5u * at + 1u];
					mean[z][x][1] += f[5u * at + 3u] - 293.15f;
				}
			count++;
		}
	}
	/* the middle of the plume in the mean: it sways */
	for (i = 0; i < 81; i++)
	{
		speed = MAX (speed, mean[i / 9u][i % 9u][0]);
		warm = MAX (warm, mean[i / 9u][i % 9u][1]);
	}
	speed /= count;
	warm /= count;
	scaled = 2.5 / pow (q, 0.4);
	g_test_message ("2.5 m over 20 kW: %.2f m/s, McCaffrey %.2f; %.0f K, McCaffrey %.0f", speed, 1.1 * pow (q, 0.2) * pow (scaled, -1.0 / 3.0),
	                warm, 293.0 / (2.0 * 9.81) * pow (1.1 / 0.9, 2.0) * pow (scaled, -5.0 / 3.0));
	physics_check ("smoke", "2.5 m over a fire of 20 kW, upwards", "McCaffrey 1979", "m/s", 1.1 * pow (q, 0.2) * pow (scaled, -1.0 / 3.0),
	               speed, 0.3 * 1.1 * pow (q, 0.2) * pow (scaled, -1.0 / 3.0));
	physics_check ("smoke", "The same, warmer by", "McCaffrey 1979", "K", 293.0 / (2.0 * 9.81) * pow (1.1 / 0.9, 2.0) * pow (scaled, -5.0 / 3.0),
	               warm, 0.45 * 293.0 / (2.0 * 9.81) * pow (1.1 / 0.9, 2.0) * pow (scaled, -5.0 / 3.0));
	g_assert_cmpfloat (fabs (speed / (1.1 * pow (q, 0.2) * pow (scaled, -1.0 / 3.0)) - 1.0), <, 0.3);
	g_assert_cmpfloat (fabs (warm / (293.0 / (2.0 * 9.81) * pow (1.1 / 0.9, 2.0) * pow (scaled, -5.0 / 3.0)) - 1.0), <, 0.45);
}

/* A room with two windows in the wind: the smoke in it is drawn out by the
 * one in the lee.  The box follows, and what is in it goes along. */
static void
test_draft (void)
{
	const gfloat           min[3] = { -6.0f, -1.0f, -6.0f };
	const gfloat           size[3] = { 20.0f, 8.0f, 16.0f };
	g_autoptr(LrgAirGrid)  grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirFlow)  flow = NULL;
	g_autoptr(LrgAirSmoke) smoke = NULL;
	const gfloat           center[3] = { 2.0f, 1.5f, 2.0f };
	const gfloat           extent[3] = { 8.0f, 4.0f, 6.0f };
	const gfloat           at[3] = { 2.0f, 1.2f, 2.0f };
	guint                  pane[2];
	gdouble                kg[3];
	guint                  i;

	box (grid, -7.0f, -1.0f, -7.0f, 20.0f, 0.0f, 20.0f);
	box (grid, -0.25f, 2.5f, -0.25f, 4.25f, 2.75f, 4.25f);
	box (grid, -0.25f, 0.0f, -0.25f, 4.25f, 2.5f, 0.0f);
	box (grid, -0.25f, 0.0f, 4.0f, 4.25f, 2.5f, 4.25f);
	for (i = 0; i < 2; i++)
	{
		gfloat x = i == 0 ? -0.25f : 4.0f;

		box (grid, x, 0.0f, 0.0f, x + 0.25f, 0.75f, 4.0f);
		box (grid, x, 2.0f, 0.0f, x + 0.25f, 2.5f, 4.0f);
		box (grid, x, 0.75f, 0.0f, x + 0.25f, 2.0f, 1.25f);
		box (grid, x, 0.75f, 2.75f, x + 0.25f, 2.0f, 4.0f);
		pane[i] = box (grid, x, 0.75f, 1.25f, x + 0.25f, 2.0f, 2.75f);
	}
	while (lrg_air_grid_update (grid))
		;
	flow = lrg_air_flow_new (grid);
	lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 10.0f, 0.0f);
	lrg_air_flow_finish (flow);
	smoke = lrg_air_smoke_new (flow, center, extent, 0, LRG_AIR_BACKEND_CPU, NULL, NULL);
	lrg_air_smoke_puff (smoke, at, 1.2f, NULL, 0.01f, 0.0f);
	for (i = 0; i < 480; i++)
	{
		if (i == 180)
		{
			lrg_air_grid_set_shape_enabled (grid, pane[0], FALSE);
			lrg_air_grid_set_shape_enabled (grid, pane[1], FALSE);
		}
		lrg_air_grid_update (grid);
		lrg_air_flow_step (flow, 1.0 / 60.0);
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
		if (i == 0 || i == 179)
			kg[i == 0 ? 0 : 1] = total (smoke, NULL);
	}
	kg[2] = total (smoke, NULL);
	g_test_message ("smoke in the box: %.4f kg, %.4f after 3 s closed, %.4f after 5 s with a draft", kg[0], kg[1], kg[2]);
	g_assert_cmpfloat (fabs (kg[1] / kg[0] - 1.0), <, 0.01);
	g_assert_cmpfloat (kg[2], <, 0.6 * kg[1]);

	{
		const gfloat next[3] = { 3.4f, 1.5f, 2.0f };
		gfloat       lo[3];
		gfloat       hi[3];
		gfloat       was;

		lrg_air_smoke_get_box (smoke, lo, hi, NULL);
		was = lo[0];
		lrg_air_smoke_puff (smoke, at, 0.8f, NULL, 0.01f, 0.0f);
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
		kg[0] = total (smoke, NULL);
		lrg_air_smoke_set_center (smoke, next);
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
		lrg_air_smoke_get_box (smoke, lo, hi, NULL);
		kg[1] = total (smoke, NULL);
		g_test_message ("the box went %.2f m, %.5f kg before, %.5f after", (gdouble) (lo[0] - was), kg[0], kg[1]);
		g_assert_cmpfloat (lo[0] - was, >, 0.9f);
		g_assert_cmpfloat (fabs (kg[1] / kg[0] - 1.0), <, 0.12);
	}
}

/* The graphics card has to say the same as the processor. */
static void
test_card (void)
{
	g_autoptr(LrgAirGrid)    grid = NULL;
	g_autoptr(LrgAirFlow)    flow = hall (4.0f, 3.0f, 4.0f, 0.125f, &grid);
	LrgAirSmoke             *smoke[2] = { NULL, NULL };
	g_autoptr(LrgGpuCompute) compute = NULL;
	g_autoptr(GError)        error = NULL;
	const gfloat             center[3] = { 2.0f, 1.5f, 2.0f };
	const gfloat             size[3] = { 5.0f, 4.0f, 5.0f };
	const gfloat             at[3] = { 1.2f, 0.6f, 2.0f };
	const gfloat             away[3] = { 3.0f, 0.0f, 0.0f };
	gfloat                  *f[2];
	guint                    n[3];
	gdouble                  same = 0.0;
	gdouble                  all = 0.0;
	gdouble                  kg[2];
	gsize                    i;
	guint                    k;

	compute = lrg_gpu_compute_new_windowless (&error);
	if (compute == NULL)
	{
		g_test_skip (error->message);
		return;
	}
	for (k = 0; k < 2; k++)
	{
		smoke[k] = lrg_air_smoke_new (flow, center, size, 0, k == 0 ? LRG_AIR_BACKEND_CPU : LRG_AIR_BACKEND_GPU,
		                              k == 0 ? NULL : compute, &error);
		g_assert_no_error (error);
		g_object_set (smoke[k], "cycles", 2, NULL);
		lrg_air_smoke_puff (smoke[k], at, 0.4f, away, 0.01f, 60000.0f);
		for (i = 0; i < 90; i++)
			lrg_air_smoke_step (smoke[k], 1.0f / 60.0f);
		kg[k] = total (smoke[k], NULL);
		f[k] = lrg_air_smoke_read (smoke[k], n);
	}
	g_assert_cmpint (lrg_air_smoke_get_backend (smoke[1]), ==, LRG_AIR_BACKEND_GPU);
	for (i = 0; i < (gsize) n[0] * n[1] * n[2]; i++)
	{
		same += pow (f[0][5u * i + 4u] - f[1][5u * i + 4u], 2.0);
		all += pow (f[0][5u * i + 4u], 2.0);
	}
	g_test_message ("%s: %.5f and %.5f kg; the smoke lies %.1f %% elsewhere after 1.5 s", lrg_gpu_compute_get_renderer (compute),
	                kg[0], kg[1], 100.0 * sqrt (same / all));
	g_assert_cmpfloat (fabs (kg[1] / kg[0] - 1.0), <, 2e-3);
	g_assert_cmpfloat (sqrt (same / all), <, 0.15);
	for (k = 0; k < 2; k++)
	{
		g_free (f[k]);
		g_object_unref (smoke[k]);
	}
}

/* A burst throws smoke aside, on both backends alike; in a closed room, where nothing can go
 * anywhere, nothing blows up.  And a bullet leaves a thread that is gone after a while. */
static void
test_burst (void)
{
	g_autoptr(LrgGpuCompute) compute = lrg_gpu_compute_new_windowless (NULL);
	guint                    k, closed;

	for (closed = 0; closed < 2u; closed++)
		for (k = 0; k < (compute != NULL ? 2u : 1u); k++)
		{
			const gfloat           min[3] = { -4.0f, 0.0f, -4.0f }, extent[3] = { 8.0f, 6.0f, 8.0f };
			g_autoptr(LrgAirGrid)  grid = NULL;
			g_autoptr(LrgAirFlow)  flow = NULL;
			g_autoptr(LrgAirSmoke) smoke = NULL;
			g_autoptr(GError)      error = NULL;
			const gfloat           center[3] = { closed != 0 ? 2.0f : 0.0f, 1.5f, closed != 0 ? 2.0f : 0.0f }, size[3] = { 5.0f, 4.0f, 5.0f };
			const gfloat           at[3] = { center[0], 1.0f, center[2] }, from[3] = { center[0] - 9.0f, 1.0f, center[2] }, to[3] = { center[0] + 9.0f, 1.0f, center[2] };
			gdouble                wide[2] = { 0.0, 0.0 }, kg[2];
			guint                  when, n[3], i;

			if (closed != 0)
				flow = hall (4.0f, 3.0f, 4.0f, 0.25f, &grid);
			else
			{
				grid = lrg_air_grid_new (min, extent, 0.25f);
				flow = lrg_air_flow_new (grid);
			}
			smoke = lrg_air_smoke_new (flow, center, size, 0, k == 0 ? LRG_AIR_BACKEND_CPU : LRG_AIR_BACKEND_GPU, k == 0 ? NULL : compute, &error);
			g_assert_no_error (error);
			lrg_air_smoke_puff (smoke, at, 0.6f, NULL, 0.01f, 0.0f);
			lrg_air_smoke_step (smoke, 1.0f / 60.0f);
			for (when = 0; when < 2u; when++)
			{
				g_autofree gfloat *f = lrg_air_smoke_read (smoke, n);
				gdouble            sum = 0.0;

				kg[when] = total (smoke, NULL);
				for (i = 0; i < n[0] * n[1] * n[2]; i++)
				{
					const gdouble x = (gdouble) (i % n[0]) - 0.5 * n[0], z = (gdouble) (i / (n[0] * n[1])) - 0.5 * n[2];

					g_assert_true (isfinite (f[5u * i]) && isfinite (f[5u * i + 4u]));
					g_assert_cmpfloat (fabsf (f[5u * i]) + fabsf (f[5u * i + 1u]) + fabsf (f[5u * i + 2u]), <, 400.0f);
					sum += (gdouble) f[5u * i + 4u];
					wide[when] += (gdouble) f[5u * i + 4u] * sqrt (x * x + z * z);
				}
				wide[when] *= 0.25 / MAX (sum, 1e-12);
				if (when == 1u)
					break;
				lrg_air_smoke_burst (smoke, at, 0.7f, 5.0f, 0.1f);
				lrg_air_smoke_burst (smoke, at, 0.7f, NAN, 0.1f);
				lrg_air_smoke_wake (smoke, from, to, 0.004f);
				lrg_air_smoke_wake (smoke, from, from, 0.004f);
				g_assert_cmpuint (lrg_air_smoke_get_n_wakes (smoke), ==, 1);
				for (i = 0; i < 12u; i++)
					lrg_air_smoke_step (smoke, 1.0f / 60.0f);
			}
			g_test_message ("%s, %s: the smoke is %.2f m wide, after the burst %.2f; %.2f g of %.2f", closed != 0 ? "closed" : "open", k == 0 ? "processor" : "card", wide[0], wide[1], 1e3 * kg[1], 1e3 * kg[0]);
			/* 5 m3 move the edge of a ball of 0.6 m to 1.1 m */
			if (closed == 0)
				g_assert_cmpfloat (wide[1], >, 1.5 * wide[0]);
			else
				g_assert_cmpfloat (fabs (kg[1] / kg[0] - 1.0), <, 0.02);
			for (i = 0; i < 150u; i++)
				lrg_air_smoke_step (smoke, 1.0f / 60.0f);
			g_assert_cmpuint (lrg_air_smoke_get_n_wakes (smoke), ==, 0);
		}
}

/* A box so large that its ring is more than the card is told at once: the wind is in
 * all of it after the first step. */
static void
test_large_ring (void)
{
	const gfloat             min[3] = { -4.0f, 0.0f, -4.0f };
	const gfloat             extent[3] = { 8.0f, 8.0f, 8.0f };
	const gfloat             center[3] = { 0.0f, 8.0f, 0.0f };
	const gfloat             size[3] = { 32.0f, 16.0f, 32.0f };
	g_autoptr(LrgAirGrid)    grid = lrg_air_grid_new (min, extent, 0.25f);
	g_autoptr(LrgAirFlow)    flow = lrg_air_flow_new (grid);
	g_autoptr(LrgGpuCompute) compute = NULL;
	g_autoptr(LrgAirSmoke)   smoke = NULL;
	g_autoptr(GError)        error = NULL;
	g_autofree gfloat       *air = NULL;
	guint                    n[3];
	guint                    ring = 0;
	guint                    still = 0;
	guint                    c[3];

	compute = lrg_gpu_compute_new_windowless (&error);
	if (compute == NULL)
	{
		g_test_skip (error->message);
		return;
	}
	while (lrg_air_grid_update (grid))
		;
	lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 10.0f, 0.0f);
	lrg_air_flow_finish (flow);
	lrg_air_flow_step (flow, 0.0);
	smoke = lrg_air_smoke_new (flow, center, size, 0, LRG_AIR_BACKEND_GPU, compute, &error);
	g_assert_no_error (error);
	lrg_air_smoke_step (smoke, 1.0f / 60.0f);
	air = lrg_air_smoke_read (smoke, n);
	for (c[2] = 1; c[2] < n[2]; c[2]++)
		for (c[1] = 1; c[1] < n[1]; c[1]++)
			for (c[0] = 1; c[0] + 2 < n[0]; c[0]++)
			{
				const gfloat *v = air + 5u * (c[0] + n[0] * (c[1] + (gsize) n[1] * c[2]));

				if (c[1] < n[1] - 1 && c[2] < n[2] - 1)
					continue;
				ring++;
				if (fabsf (v[0]) + fabsf (v[2]) < 1e-6f)
					still++;
			}
	g_assert_cmpuint (ring, >, 10000);
	g_assert_cmpuint (still, ==, 0);
}

static gboolean
one_cell (LrgFireSystem *self,
          const gdouble *min,
          const gdouble *max,
          const gchar  **material,
          gdouble       *fraction,
          const gchar  **owner_id,
          gpointer       user_data)
{
	if (min[0] < 0.9 || max[0] > 2.1 || min[2] < 0.9 || max[2] > 2.1 || min[1] < -0.01 || max[1] > 1.01)
		return FALSE;
	*material = "wood";
	*fraction = 1.0;
	*owner_id = NULL;
	return TRUE;
}

/* Black smoke before a white image, drawn by hand: up to a surface behind it, and
 * without a depth to say where that is it is refused. */
static void
draw_by_hand (LrgAirSmoke *smoke)
{
	const gfloat      ambient[3] = { 0.0f, 0.0f, 0.0f };
	const gint        w = 320;
	const gint        h = 200;
	/* from 0, 1.2, 5 along -Z, 45 degrees high */
	const gfloat      view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1.2f, -5.0f, 1 };
	const gfloat      lens[16] = { 1.5089f, 0, 0, 0, 0, 2.4142f, 0, 0, 0, 0, -1.002f, -1, 0, 0, -0.2002f, 0 };
	RenderTexture2D   image = LoadRenderTexture (w, h);
	guint             fbo = rlLoadFramebuffer ();
	guint             color = rlLoadTexture (NULL, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
	guint             depth = rlLoadTextureDepth (w, h, false);
	g_autoptr(GError) error = NULL;
	Image             shot;
	gint              middle;
	gint              corner;

	rlTextureParameters (depth, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (depth, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlFramebufferAttach (fbo, color, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	rlFramebufferAttach (fbo, depth, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
	/* nothing in the way */
	rlEnableFramebuffer (fbo);
	rlEnableDepthMask ();
	rlClearScreenBuffers ();
	rlDisableFramebuffer ();

	BeginTextureMode (image);
	ClearBackground (WHITE);
	g_assert_false (lrg_air_smoke_render (smoke, 0, w, h, view, lens, NULL, ambient, &error));
	g_assert_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU);
	g_clear_error (&error);
	g_assert_true (lrg_air_smoke_render (smoke, depth, w, h, view, lens, NULL, ambient, &error));
	g_assert_no_error (error);
	EndTextureMode ();
	shot = LoadImageFromTexture (image.texture);
	middle = GetImageColor (shot, w / 2, h / 2).r;
	corner = GetImageColor (shot, 2, 2).r;
	g_test_message ("by hand: %d behind the smoke, %d beside it", middle, corner);
	g_assert_cmpint (corner, >, 240);
	g_assert_cmpint (middle, <, 0.9 * corner);
	UnloadImage (shot);
	UnloadRenderTexture (image);
	/* takes the depth along */
	rlUnloadFramebuffer (fbo);
	rlUnloadTexture (color);
}

/* Smoke of a level, from its component, from a fire, and in the picture. */
static void
test_level (void)
{
	g_autoptr(LrgWorld3D)           world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)          entity = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)          chimney = lrg_entity3d_new ();
	g_autoptr(LrgAirFlowComponent)  air = lrg_air_flow_component_new ();
	g_autoptr(LrgAirSmokeComponent) source = lrg_air_smoke_component_new ();
	g_autoptr(LrgDestructionWorld)  destruction = lrg_destruction_world_new ();
	g_autoptr(LrgFireSystem)        fire = lrg_fire_system_new (destruction);
	const gfloat                    at[3] = { 0.5f, 1.0f, 0.5f };
	const gdouble                   spark[3] = { 1.5, 0.5, 1.5 };
	LrgAirSmoke                    *smoke;
	gdouble                         kg;
	guint                           id;
	guint                           i;

	g_object_set (air, "size-x", 12.0f, "size-y", 8.0f, "size-z", 12.0f, "cell", 0.25f, "smoke", TRUE, "smoke-size-x", 4.0f,
	              "smoke-size-y", 4.0f, "smoke-size-z", 4.0f, NULL);
	g_object_set (source, "soot", 2.0f, "watts", 3000.0f, "radius", 0.4f, "speed", 2.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (air));
	lrg_entity3d_add_component (chimney, LRG_COMPONENT (source));
	lrg_entity3d_set_position_xyz (entity, 0.0f, -1.0f, 0.0f);
	lrg_entity3d_set_position_xyz (chimney, 0.0f, 0.2f, 0.0f);
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_add_entity (world, chimney);
	for (i = 0; i < 40; i++)
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	smoke = lrg_air_flow_component_get_smoke (air);
	g_assert_nonnull (smoke);
	kg = total (smoke, NULL);
	g_test_message ("%.5f kg after 0.67 s of 2 g/s", kg);
	g_assert_cmpfloat (kg, >, 0.0010);
	g_assert_cmpfloat (kg, <, 0.00135);
	g_assert_cmpfloat (lrg_air_smoke_get_time (smoke), >=, 0.0);

	if (g_getenv ("DISPLAY") != NULL)
	{
		g_autoptr(GrlWindow)          window = grl_window_new (320, 200, "smoke");
		g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
		gdouble                       seen[2] = { 0.0, 0.0 };
		LrgWorld3DView                view;
		guint                         k;

		if (IsWindowReady ())
		{
			lrg_world3d_view_init (&view, 320.0f, 200.0f);
			view.position[0] = 0.0f;
			view.position[1] = 1.2f;
			view.position[2] = 5.0f;
			view.target[0] = view.target[2] = 0.0f;
			view.target[1] = 1.2f;
			lrg_air_smoke_set_look (smoke, 0.0f, 0.0f, 0.0f, 48);
			for (k = 0; k < 2; k++)
			{
				Image shot;

				if (k == 1)
					g_object_set_data (G_OBJECT (world), "lrg-air-smoke", NULL);
				BeginDrawing ();
				ClearBackground (WHITE);
				lrg_world3d_renderer_render_view (renderer, world, &view);
				rlDrawRenderBatchActive ();
				shot = LoadImageFromScreen ();
				for (i = 0; i < 400; i++)
				{
					Color c = GetImageColor (shot, shot.width / 2 - 10 + (gint) (i % 20u), shot.height / 2 - 10 + (gint) (i / 20u));

					seen[k] += (c.r + c.g + c.b) / 1200.0;
				}
				UnloadImage (shot);
				EndDrawing ();
			}
			g_test_message ("black smoke before the sky: %.1f, without it %.1f", seen[0], seen[1]);
			g_assert_cmpfloat (seen[0], <, 0.8 * seen[1]);
			draw_by_hand (smoke);
			lrg_world3d_renderer_release (renderer);
		}
	}

	/* no more of it */
	lrg_component_set_enabled (LRG_COMPONENT (source), FALSE);
	lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	kg = total (smoke, NULL);
	id = lrg_air_smoke_add_source (smoke, at, 0.4f, NULL, 0.0f, 0.0f);
	lrg_air_smoke_step (smoke, 0.1f);
	g_assert_cmpfloat (total (smoke, NULL), <, kg + 1e-6);
	lrg_air_smoke_set_source (smoke, id, at, 0.01f, 0.0f);
	lrg_air_smoke_step (smoke, 0.1f);
	g_assert_cmpfloat (total (smoke, NULL), >, kg + 0.0005);
	lrg_air_smoke_remove_source (smoke, id);
	lrg_air_smoke_finish (smoke);

	/* fire makes some */
	kg = total (smoke, NULL);
	lrg_fire_system_set_fuel_func (fire, one_cell, NULL, NULL);
	lrg_fire_system_set_air_func (fire, NULL, NULL, NULL);
	g_assert_cmpuint (lrg_fire_system_ignite (fire, spark, 0.6, 1100.0), >, 0);
	lrg_fire_system_step (fire, 1.0 / 60.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (fire), >, 0);
	lrg_air_smoke_set_fire (smoke, fire, 1000.0f, 0.01f);
	lrg_air_smoke_step (smoke, 0.05f);
	g_assert_cmpfloat (total (smoke, NULL), >, kg);
	lrg_air_smoke_set_fire (smoke, NULL, 0.0f, 0.0f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-smoke/kept", test_kept);
	g_test_add_func ("/air-smoke/front", test_front);
	g_test_add_func ("/air-smoke/blasts", test_blasts);
	g_test_add_func ("/air-smoke/burst", test_burst);
	g_test_add_func ("/air-smoke/gale", test_gale);
	g_test_add_func ("/air-smoke/plume", test_plume);
	g_test_add_func ("/air-smoke/draft", test_draft);
	g_test_add_func ("/air-smoke/level", test_level);
	g_test_add_func ("/air-smoke/card", test_card);
	g_test_add_func ("/air-smoke/large-ring", test_large_ring);
	return g_test_run ();
}
