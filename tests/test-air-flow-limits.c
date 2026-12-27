/* test-air-flow-limits.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Room gas, wind, panes, smoke and what follows the air with numbers that make
 * no sense, in places nobody meant them for, for hours, and through the life of
 * levels.  What could hang or take all memory runs in a child process with
 * limits.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>
#ifdef G_OS_UNIX
#include <sys/resource.h>
#endif

#define STEP    (1.0f / 60.0f)
/* for what hangs, not for what is slow beside other programs; tools that look at
 * memory make it all some twenty times slower.  GLib takes 2^31 microseconds at
 * most: more is over at once */
#define TIMEOUT ((g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 2000 : 900) * G_USEC_PER_SEC)

/* TRUE in the child, which goes on with the test: with 3 GB at most, and with
 * complaints that do not end it. */
static gboolean
in_child (void)
{
	if (!g_test_subprocess ())
	{
		g_test_trap_subprocess (NULL, TIMEOUT, G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed ();
		return FALSE;
	}
#if defined(G_OS_UNIX) && !defined(__SANITIZE_ADDRESS__)
	{
		struct rlimit limit = { (rlim_t) 3 << 30, (rlim_t) 3 << 30 };

		g_assert_cmpint (setrlimit (RLIMIT_DATA, &limit), ==, 0);
	}
#endif
	g_log_set_always_fatal (G_LOG_FATAL_MASK);
	return TRUE;
}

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

/* Two rooms of 4 x 3 x 4 m, a door of 1 x 2 m between them and a window of 1 x
 * 1 m in each outer wall: 0 and 1 the windows, 2 the door. */
typedef struct
{
	LrgAirGrid *grid;
	guint       leaf[3];
	gboolean    open[3];
} House;

static const gfloat in_room[2][3] = { { 2.0f, 1.5f, 0.6f }, { 6.25f, 1.5f, 0.6f } };

static guint
close_leaf (House *h,
            guint  which)
{
	const gfloat x = which == 0 ? -0.25f : 8.25f;

	return which < 2 ? box (h->grid, x, 1.0f, 1.5f, x + 0.25f, 2.0f, 2.5f) : box (h->grid, 4.0f, 0.0f, 1.5f, 4.25f, 2.0f, 2.5f);
}

static void
turn_leaf (House *h,
           guint  which)
{
	if (h->open[which])
		h->leaf[which] = close_leaf (h, which);
	else
		lrg_air_grid_remove_shape (h->grid, h->leaf[which]);
	h->open[which] = !h->open[which];
	while (lrg_air_grid_update (h->grid))
		;
}

static void
make_house (House *h)
{
	const gfloat min[3] = { -4.0f, -2.0f, -4.0f };
	const gfloat size[3] = { 16.0f, 8.0f, 12.0f };
	guint        i;

	memset (h, 0, sizeof *h);
	h->grid = lrg_air_grid_new (min, size, 0.125f);
	box (h->grid, -0.25f, -0.25f, -0.25f, 8.5f, 0.0f, 4.25f);
	box (h->grid, -0.25f, 3.0f, -0.25f, 8.5f, 3.25f, 4.25f);
	box (h->grid, -0.25f, 0.0f, -0.25f, 8.5f, 3.0f, 0.0f);
	box (h->grid, -0.25f, 0.0f, 4.0f, 8.5f, 3.0f, 4.25f);
	for (i = 0; i < 2; i++)
	{
		const gfloat x = i == 0 ? -0.25f : 8.25f;

		box (h->grid, x, 0.0f, 0.0f, x + 0.25f, 1.0f, 4.0f);
		box (h->grid, x, 2.0f, 0.0f, x + 0.25f, 3.0f, 4.0f);
		box (h->grid, x, 1.0f, 0.0f, x + 0.25f, 2.0f, 1.5f);
		box (h->grid, x, 1.0f, 2.5f, x + 0.25f, 2.0f, 4.0f);
	}
	box (h->grid, 4.0f, 2.0f, 0.0f, 4.25f, 3.0f, 4.0f);
	box (h->grid, 4.0f, 0.0f, 0.0f, 4.25f, 2.0f, 1.5f);
	box (h->grid, 4.0f, 0.0f, 2.5f, 4.25f, 2.0f, 4.0f);
	for (i = 0; i < 3; i++)
		h->leaf[i] = close_leaf (h, i);
	while (lrg_air_grid_update (h->grid))
		;
}

static gboolean
is_sound (const LrgAirSample *air)
{
	guint i;

	for (i = 0; i < 3; i++)
		if (!isfinite (air->velocity[i]) || fabsf (air->velocity[i]) > 1e5f)
			return FALSE;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		if (!isfinite (air->content[i]) || air->content[i] < 0.0f)
			return FALSE;
	return isfinite (air->pressure) && air->pressure >= 0.0 && isfinite (air->temperature) && air->temperature > 0.0f
	       && isfinite (air->density) && air->density >= 0.0f;
}

static guint
room_of (LrgAirFlow *flow,
         guint       which)
{
	LrgAirSample air;

	g_assert_true (lrg_air_flow_sample (flow, in_room[which], &air));
	return air.room;
}

/* The other room has ordinary air and there is wind outside, whatever was put
 * in; and the first one has something that is air. */
static void
expect_sound (LrgAirFlow *flow,
              const char *what,
              gdouble     x)
{
	const gfloat west[3] = { -2.0f, 1.5f, 1.0f };
	LrgAirSample air;
	guint        i;

	for (i = 0; i < 6; i++)
		lrg_air_flow_step (flow, STEP);
	for (i = 0; i < 2; i++)
	{
		(void) lrg_air_flow_sample (flow, in_room[i], &air);
		if (!is_sound (&air))
			g_error ("%s with %g: room %u has %g Pa, %g K, %g kg/m3", what, x, i, air.pressure, (gdouble) air.temperature,
			         (gdouble) air.density);
	}
	(void) lrg_air_flow_sample (flow, west, &air);
	if (!is_sound (&air))
		g_error ("%s with %g: outside %g %g %g m/s", what, x, (gdouble) air.velocity[0], (gdouble) air.velocity[1], (gdouble) air.velocity[2]);
}

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static const gdouble bad[] = { NAN, INFINITY, -INFINITY, -1.0, 0.0, 1e30, -1e30, 1e-30, 1e300, -1e300, 1e9 };

static void
test_gas_numbers (void)
{
	House h;
	guint i;
	guint what;

	if (!in_child ())
		return;
	make_house (&h);
	turn_leaf (&h, 0);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (what = 0; what < 14; what++)
		{
			g_autoptr(LrgAirFlow) flow = lrg_air_flow_new (h.grid);
			LrgAirGas            *gas = lrg_air_flow_get_gas (flow);
			const guint           room = room_of (flow, 0);
			const gdouble         x = bad[i];
			LrgAirSample          air;
			LrgAirSample          other;
			guint                 tank;

			lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.5);
			switch (what)
			{
			case 0: (void) lrg_air_gas_release (gas, room, LRG_AIR_HELIUM, x, 300.0); break;
			case 1: (void) lrg_air_gas_release (gas, room, LRG_AIR_HELIUM, 1.0, x); break;
			case 2: lrg_air_gas_heat (gas, room, x); break;
			case 3: (void) lrg_air_gas_burn (gas, room, x, 0.02); break;
			case 4: (void) lrg_air_gas_burn (gas, room, 1000.0, x); break;
			case 5: (void) lrg_air_gas_add_source (gas, in_room[0], LRG_AIR_METHANE, x, 300.0, 0.0); break;
			case 6: (void) lrg_air_gas_add_source (gas, in_room[0], LRG_AIR_METHANE, 0.001, x, 0.0); break;
			case 7: (void) lrg_air_gas_add_source (gas, in_room[0], LRG_AIR_METHANE, 0.001, 300.0, x); break;
			case 8: (void) lrg_air_gas_add_fan (gas, in_room[0], in_room[1], x, 100.0); break;
			case 9: (void) lrg_air_gas_add_fan (gas, in_room[0], in_room[1], 1.0, x); break;
			case 10:
				tank = lrg_air_gas_add_tank (gas, in_room[0], x, &air);
				if (tank != 0)
					lrg_air_gas_set_hole (gas, tank, 0.01);
				break;
			case 11:
				tank = lrg_air_gas_add_tank (gas, in_room[0], 1.0, &air);
				lrg_air_gas_set_hole (gas, tank, x);
				break;
			case 12:
				/* what cannot be is no air at all, not whatever was there */
				memset (&other, 0x55, sizeof other);
				lrg_air_sample_init_standard (&other, x, 293.15, 0.5);
				if (!(x >= 0.0) || !isfinite (x))
					g_assert_cmpfloat (other.pressure, ==, 0.0);
				air.content[LRG_AIR_HELIUM] = (gfloat) x;
				(void) lrg_air_gas_fill (gas, room, &air);
				lrg_air_gas_set_outside (gas, &air);
				break;
			default:
				lrg_air_sample_init_standard (&other, 101325.0, x, 0.5);
				air.temperature = (gfloat) x;
				(void) lrg_air_gas_fill (gas, room, &air);
				break;
			}
			expect_sound (flow, "gas", x);
		}
	/* there is no steam at the temperature of space: Magnus' formula has its
	 * pole at 30 K */
	for (i = 1; i < 60; i++)
	{
		LrgAirSample cold;

		lrg_air_sample_init_standard (&cold, 101325.0, (gdouble) i, 1.0);
		g_assert_cmpfloat (lrg_air_sample_get_fraction (&cold, LRG_AIR_WATER_VAPOUR), <, 1e-6);
	}
	g_object_unref (h.grid);
}

#define WIND_NUMBERS (13)

static void
test_wind_numbers (gconstpointer data)
{
	const guint what = GPOINTER_TO_UINT (data);
	House       h;
	guint       i;

	if (!in_child ())
		return;
	make_house (&h);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgAirFlow) flow = lrg_air_flow_new (h.grid);
		LrgAirWind           *wind = lrg_air_flow_get_wind (flow);
		const gfloat          x = (gfloat) bad[i];
		const gfloat          all[3] = { x, x, x };
		const gfloat          one[3] = { x, 1.5f, 1.0f };
		const gfloat          east[3] = { 1.0f, 0.0f, 0.0f };
		const gfloat          west[3] = { -2.0f, 1.5f, 1.0f };
		LrgAirSample          air;
		gdouble               drop;

		lrg_air_wind_set_velocity (wind, 10.0f, 3.0f);
		lrg_air_flow_step (flow, STEP);
		switch (what)
		{
		case 0:
			(void) lrg_air_flow_sample (flow, all, &air);
			(void) lrg_air_flow_sample (flow, one, &air);
			break;
		case 1: lrg_air_wind_set_velocity (wind, x, 1.0f); break;
		case 2: g_object_set (wind, "speed", x, "heading", x, NULL); break;
		case 3: g_object_set (wind, "roughness", x, "turbulence", x, "density", x, NULL); break;
		case 4: (void) lrg_air_flow_add_jet (flow, all, east, 1.0f, 5.0f); break;
		case 5: (void) lrg_air_flow_add_jet (flow, west, all, 1.0f, 5.0f); break;
		case 6:
			(void) lrg_air_flow_add_jet (flow, west, east, x, 5.0f);
			(void) lrg_air_flow_add_jet (flow, west, east, 1.0f, x);
			break;
		case 7:
			lrg_air_flow_puff (flow, in_room[0], x, 10.0f, 1.0f);
			lrg_air_flow_puff (flow, in_room[0], 1.0f, x, 1.0f);
			lrg_air_flow_puff (flow, in_room[0], 1.0f, 10.0f, x);
			lrg_air_flow_puff (flow, all, 1.0f, 10.0f, 1.0f);
			break;
		case 8:
			lrg_air_flow_set_mover (flow, 1, west, x, east);
			lrg_air_flow_set_mover (flow, 2, all, 1.0f, east);
			lrg_air_flow_set_mover (flow, 3, west, 1.0f, all);
			break;
		case 9:
			(void) lrg_air_flow_get_pressure_drop (flow, all, east, 0.1f, &drop);
			(void) lrg_air_flow_get_pressure_drop (flow, west, all, 0.1f, &drop);
			(void) lrg_air_flow_get_pressure_drop (flow, west, east, x, &drop);
			break;
		case 10: lrg_air_flow_step (flow, x); break;       /* 1e30 s: goes on, and ends */
		case 11: lrg_air_wind_step (wind, x); break;
		default:
			(void) lrg_air_wind_get_pressure (wind, all, east);
			(void) lrg_air_wind_get_pressure (wind, west, all);
			break;
		}
		expect_sound (flow, "wind", (gdouble) x);
	}
	g_object_unref (h.grid);
}

static LrgAirSmoke *
smoke_in (LrgAirFlow *flow,
          guint       level)
{
	const gfloat  center[3] = { 2.0f, 1.5f, 2.0f };
	const gfloat  size[3] = { 6.0f, 4.0f, 6.0f };
	LrgAirSmoke  *smoke = lrg_air_smoke_new (flow, center, size, level, LRG_AIR_BACKEND_CPU, NULL, NULL);

	g_assert_nonnull (smoke);
	return smoke;
}

/* kg of soot in the box; every number in it is one. */
static gdouble
soot_of (LrgAirSmoke *smoke)
{
	guint              n[3];
	g_autofree gfloat *cells = lrg_air_smoke_read (smoke, n);
	gfloat             lo[3];
	gfloat             hi[3];
	gfloat             h;
	gdouble            sum = 0.0;
	gsize              i;

	lrg_air_smoke_get_box (smoke, lo, hi, &h);
	g_assert_cmpfloat (fabsf (lo[0]) + fabsf (lo[1]) + fabsf (lo[2]), <, 1e7f);
	for (i = 0; i < 5u * (gsize) n[0] * n[1] * n[2]; i++)
	{
		if (!isfinite (cells[i]))
			g_error ("smoke: number %" G_GSIZE_FORMAT " of cell %" G_GSIZE_FORMAT " is %g", i % 5u, i / 5u, (gdouble) cells[i]);
		sum += i % 5u == 4u ? cells[i] : 0.0;
	}
	return sum * h * h * h;
}

static void
test_smoke_numbers (void)
{
	House h;
	guint i;
	guint what;

	if (!in_child ())
		return;
	make_house (&h);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (what = 0; what < 10; what++)
		{
			g_autoptr(LrgAirFlow)  flow = lrg_air_flow_new (h.grid);
			g_autoptr(LrgAirSmoke) smoke = smoke_in (flow, 1);
			g_autoptr(LrgAirSmoke) more = NULL;
			const gfloat           x = (gfloat) bad[i];
			const gfloat           all[3] = { x, x, x };
			const gfloat           up[3] = { 0.0f, 1.0f, 0.0f };
			const gfloat           size[3] = { 2.0f, 2.0f, 2.0f };
			guint                  id;
			guint                  k;

			switch (what)
			{
			case 0: lrg_air_smoke_puff (smoke, all, 0.3f, up, 0.01f, 100.0f); break;
			case 1: lrg_air_smoke_puff (smoke, in_room[0], x, up, 0.01f, 100.0f); break;
			case 2: lrg_air_smoke_puff (smoke, in_room[0], 0.3f, all, 0.01f, 100.0f); break;
			case 3: lrg_air_smoke_puff (smoke, in_room[0], 0.3f, up, x, 100.0f); break;
			case 4: lrg_air_smoke_puff (smoke, in_room[0], 0.3f, up, 0.01f, x); break;
			case 5: lrg_air_smoke_set_center (smoke, all); break;
			case 6: lrg_air_smoke_step (smoke, x); break;
			case 7:
				id = lrg_air_smoke_add_source (smoke, in_room[0], 0.3f, NULL, 0.001f, 100.0f);
				lrg_air_smoke_set_source (smoke, id, all, 0.001f, 100.0f);
				lrg_air_smoke_set_source (smoke, id, in_room[0], x, 100.0f);
				lrg_air_smoke_set_source (smoke, id, in_room[0], 0.001f, x);
				break;
			case 8: more = lrg_air_smoke_new (flow, all, size, 1, LRG_AIR_BACKEND_CPU, NULL, NULL); break;
			default: more = lrg_air_smoke_new (flow, in_room[0], all, 2, LRG_AIR_BACKEND_CPU, NULL, NULL); break;
			}
			for (k = 0; k < 3; k++)
			{
				lrg_air_flow_step (flow, STEP);
				lrg_air_smoke_step (smoke, STEP);
				if (more != NULL)
					lrg_air_smoke_step (more, STEP);
			}
			(void) soot_of (smoke);
			if (more != NULL)
				(void) soot_of (more);
			expect_sound (flow, "smoke", (gdouble) x);
		}
	g_object_unref (h.grid);
}

/* ==========================================================================
 * Rooms
 * ========================================================================== */

/* Nothing moves in the calm: whatever opens, no room gets more than a tenth of
 * a pascal from anywhere.  (Newton's method went from one side of the root of a
 * flow to the other and back, and left 45 Pa that swung doors.) */
static void
test_calm (void)
{
	House                 h;
	g_autoptr(LrgAirFlow) flow = NULL;
	g_autoptr(GRand)      rand = g_rand_new_with_seed (7);
	gdouble               worst = 0.0;
	guint                 i;

	make_house (&h);
	flow = lrg_air_flow_new (h.grid);
	for (i = 0; i < 1500; i++)
	{
		LrgAirSample air[2];

		if (i % 50 == 0)
			turn_leaf (&h, (guint) g_rand_int_range (rand, 0, 3));
		/* a breath, a candle: thousandths of a pascal */
		lrg_air_gas_heat (lrg_air_flow_get_gas (flow), room_of (flow, i & 1u), g_rand_double_range (rand, -0.3, 0.3));
		lrg_air_flow_step (flow, STEP);
		(void) lrg_air_flow_sample (flow, in_room[0], &air[0]);
		(void) lrg_air_flow_sample (flow, in_room[1], &air[1]);
		worst = MAX (worst, fabs (air[0].pressure - air[1].pressure));
	}
	g_test_message ("at most %.4f Pa between the rooms", worst);
	g_assert_cmpfloat (worst, <, 0.1);
	g_object_unref (h.grid);
}

/* Three hours with frames of 1 ms to 0.5 s and doors and windows that open and
 * close: nothing is lost or made, and the rooms end with the air of outside.
 * A thing that lets a tracer go gives what it was asked for. */
static void
test_hours (void)
{
	const gdouble         hours = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 0.5 : 3.0;
	House                 h;
	g_autoptr(LrgAirFlow) flow = NULL;
	LrgAirGas            *gas;
	g_autoptr(GRand)      rand = g_rand_new_with_seed (3);
	gdouble               before[LRG_AIR_N_SPECIES];
	gdouble               after[LRG_AIR_N_SPECIES];
	gdouble               energy[2];
	gdouble               t = 0.0;
	gdouble               next = 0.0;
	gdouble               leaked = 0.0;
	LrgAirSample          air;
	guint                 source = 0;
	guint                 n = 0;
	guint                 i;

	make_house (&h);
	flow = lrg_air_flow_new (h.grid);
	gas = lrg_air_flow_get_gas (flow);
	lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 6.0f, 0.0f);
	lrg_air_gas_get_total (gas, before, &energy[0]);
	source = lrg_air_gas_add_source (gas, in_room[0], LRG_AIR_TRACER, 1e-6, 293.15, 0.0);
	while (t < hours * 3600.0)
	{
		/* evenly in the logarithm: as many short frames as long ones */
		const gdouble dt = exp (g_rand_double_range (rand, log (0.001), log (0.5)));

		if (t >= next)
		{
			turn_leaf (&h, (guint) g_rand_int_range (rand, 0, 3));
			next = t + 60.0;
		}
		lrg_air_flow_step (flow, dt);
		leaked += 1e-6 * dt;
		t += dt;
		n++;
	}
	lrg_air_gas_remove (gas, source);
	lrg_air_gas_get_total (gas, after, &energy[1]);
	g_test_message ("%u steps: tracer %.9g kg of %.9g, oxygen %.12g of %.12g", n, after[LRG_AIR_TRACER], leaked, after[LRG_AIR_OXYGEN],
	                before[LRG_AIR_OXYGEN]);
	g_assert_cmpfloat (fabs (after[LRG_AIR_TRACER] / leaked - 1.0), <, 1e-9);
	for (i = LRG_AIR_NITROGEN; i <= LRG_AIR_WATER_VAPOUR; i++)
		g_assert_cmpfloat (fabs (after[i] / before[i] - 1.0), <, 1e-9);
	for (i = 0; i < 2; i++)
	{
		(void) lrg_air_flow_sample (flow, in_room[i], &air);
		g_assert_cmpfloat (fabsf (air.temperature - 293.15f), <, 1.0f);
		g_assert_cmpfloat (fabs (air.pressure - 101300.0), <, 100.0);
	}
	g_object_unref (h.grid);
}

/* Space gets all of the air, and then nothing goes wrong with none. */
static void
test_vacuum (void)
{
	const gdouble steps[3] = { 0.002, 1.0 / 60.0, 0.5 };
	guint         turn;

	for (turn = 0; turn < 3; turn++)
	{
		House                 h;
		g_autoptr(LrgAirFlow) flow = NULL;
		LrgAirSample          air;
		guint                 i;

		make_house (&h);
		flow = lrg_air_flow_new (h.grid);
		memset (&air, 0, sizeof air);
		lrg_air_gas_set_outside (lrg_air_flow_get_gas (flow), &air);
		turn_leaf (&h, 0);
		turn_leaf (&h, 2);
		(void) lrg_air_gas_add_source (lrg_air_flow_get_gas (flow), in_room[1], LRG_AIR_SOOT, 1e-6, 293.15, 0.0);
		(void) lrg_air_gas_add_fan (lrg_air_flow_get_gas (flow), in_room[1], in_room[0], 5.0, 100.0);
		for (i = 0; i < 20000; i++)
			lrg_air_flow_step (flow, steps[turn]);
		for (i = 0; i < 2; i++)
		{
			(void) lrg_air_flow_sample (flow, in_room[i], &air);
			g_assert_true (is_sound (&air));
			g_assert_cmpfloat (air.pressure, <, 10.0);
		}
		g_object_unref (h.grid);
	}
}

/* A heater that stands on the floor with its middle in the cells of the floor
 * warms the room, and a vent that ends in the wall blows out of it. */
static void
test_in_walls (void)
{
	House        h;
	const gfloat on_floor[3] = { 2.0f, -0.05f, 2.0f };
	const gfloat vent[3] = { 2.0f, 1.5f, 3.7f };
	const gfloat wall[3] = { 2.0f, 1.5f, 4.12f };
	guint        turn;

	make_house (&h);
	for (turn = 0; turn < 3; turn++)
	{
		g_autoptr(LrgAirFlow) flow = lrg_air_flow_new (h.grid);
		LrgAirGas            *gas = lrg_air_flow_get_gas (flow);
		LrgAirSample          before;
		LrgAirSample          air;
		guint                 i;

		g_object_set (gas, "wall-heat", FALSE, NULL);
		(void) lrg_air_flow_sample (flow, in_room[0], &before);
		if (turn == 0)
			(void) lrg_air_gas_add_source (gas, on_floor, LRG_AIR_TRACER, 1e-3, 293.15, 1000.0);
		else if (turn == 1)
			(void) lrg_air_gas_add_fan (gas, vent, wall, 0.1, 200.0);
		else
		{
			lrg_air_gas_set_hole (gas, lrg_air_gas_add_tank (gas, on_floor, 0.05, &before), 1e-4);
			lrg_air_gas_heat (gas, before.room, -200000.0);
		}
		for (i = 0; i < 600; i++)
			lrg_air_flow_step (flow, STEP);
		(void) lrg_air_flow_sample (flow, in_room[0], &air);
		g_test_message ("%u: %.1f Pa, %.2f K, tracer %.3g", turn, air.pressure - before.pressure, (gdouble) air.temperature,
		                (gdouble) air.content[LRG_AIR_TRACER]);
		if (turn == 0)
		{
			/* 10 s of a gram a second in 48 m3; 10 kJ in 57.8 kg of air at 718 J/(kg K) */
			g_assert_cmpfloat (fabsf (air.content[LRG_AIR_TRACER] * 48.0f - 0.01f), <, 1e-3f);
			g_assert_cmpfloat (fabsf (air.temperature - 293.15f - 10000.0f / (57.8f * 718.0f)), <, 0.05f);
		}
		else if (turn == 1)
			g_assert_cmpfloat (air.pressure - before.pressure, <, -100.0);
		else
		{
			LrgAirSample left;
			gdouble      rate;

			/* the bottle has emptied itself into the room, not outside */
			g_assert_true (lrg_air_gas_get_tank (gas, 1, &left, &rate));
			g_assert_cmpfloat (fabs (left.pressure - air.pressure), <, 200.0);
		}
	}
	g_object_unref (h.grid);
}

/* ==========================================================================
 * Wind
 * ========================================================================== */

/* Another roughness while the wind blows does not stop a frame (it took over
 * 100 ms), the gusts go on, and in the end it is as if it had always been so. */
static void
test_roughness (void)
{
	g_autoptr(LrgAirWind) wind = lrg_air_wind_new ();
	g_autoptr(LrgAirWind) other = lrg_air_wind_new ();
	const gfloat          at[3] = { 3.0f, 12.0f, 5.0f };
	gfloat                v[3];
	gfloat                w[3];
	gint64                best = G_MAXINT64;
	gint64                longest = 0;
	guint                 i;

	lrg_air_wind_set_velocity (wind, 10.0f, 0.0f);
	lrg_air_wind_sample (wind, at, v);
	for (i = 0; i < 8; i++)
	{
		gint64 start = g_get_monotonic_time ();

		g_object_set (wind, "roughness", 0.1f + 0.1f * (gfloat) i, NULL);
		lrg_air_wind_step (wind, 0.0);
		lrg_air_wind_sample (wind, at, v);
		best = MIN (best, g_get_monotonic_time () - start);
		/* the mean wind at 12 m is some 10 m/s */
		g_assert_cmpfloat (fabsf (v[0] - 10.0f), >, 1e-3f);
		start = g_get_monotonic_time ();
		lrg_air_wind_finish (wind);
		longest = MAX (longest, g_get_monotonic_time () - start);
	}
	/* what takes long is left to another thread */
	g_test_message ("%" G_GINT64_FORMAT " us, and %" G_GINT64_FORMAT " beside it", best, longest);
	g_assert_cmpint (4 * best, <, longest);
	g_object_set (other, "roughness", 0.8f, NULL);
	lrg_air_wind_set_velocity (other, 10.0f, 0.0f);
	lrg_air_wind_sample (wind, at, v);
	lrg_air_wind_sample (other, at, w);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat (v[i], ==, w[i]);
}

/* A tree in a wind that changes a little sways on from where it is, also after
 * ten minutes: the phase of what sways is the time by its frequency. */
static void
test_sway (void)
{
	g_autoptr(LrgAirFlow)        flow = lrg_air_flow_new (NULL);
	g_autoptr(LrgBillboardBatch) trees = lrg_billboard_batch_new ();
	g_autoptr(GrlVector3)        root = grl_vector3_new (0.0f, 0.0f, 0.0f);
	g_autoptr(GrlVector3)        eye = grl_vector3_new (0.0f, 2.0f, 20.0f);
	g_autoptr(GrlVector3)        right = grl_vector3_new (1.0f, 0.0f, 0.0f);
	g_autoptr(GrlVector3)        up = grl_vector3_new (0.0f, 1.0f, 0.0f);
	GrlVector3                   corner[4];
	gfloat                       last = 0.0f;
	gfloat                       most = 0.0f;
	gfloat                       reach = 0.0f;
	guint                        i;

	(void) lrg_billboard_batch_add (trees, 0, root, 4.0f, 8.0f);
	lrg_billboard_batch_set_sway (trees, 0, 1.0f);
	lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 8.0f, 0.0f);
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (trees), NULL, 1.0f));
	for (i = 0; i < 60 * 30; i++)
	{
		lrg_air_flow_step (flow, STEP);
		lrg_billboard_batch_set_wind_time (trees, 600.0 + i / 60.0);
		g_assert_true (lrg_billboard_batch_get_corners (trees, 0, eye, right, up, corner));
		/* the wind is there after some seconds */
		if (i > 300)
		{
			most = MAX (most, fabsf (corner[2].x - last));
			reach = MAX (reach, fabsf (corner[2].x - 2.0f));
		}
		last = corner[2].x;
	}
	g_test_message ("8 m high: bends by %.2f m, %.3f m from one frame to the next at most", (gdouble) reach, (gdouble) most);
	g_assert_cmpfloat (reach, >, 0.1f);
	/* a swing of 1.6 rad/s goes through 0.027 of its size in a frame; as much
	 * again for the wind itself */
	g_assert_cmpfloat (most, <, 0.06f * reach);
	lrg_air_flow_release (flow, G_OBJECT (trees));
}

/* ==========================================================================
 * Smoke
 * ========================================================================== */

/* More sources than the box takes in one step, and puffs that wait because it
 * takes longer steps: all of the smoke comes in the end, once. */
static void
test_smoke_sources (void)
{
	guint turn;

	for (turn = 0; turn < 3; turn++)
	{
		House                  h;
		g_autoptr(LrgAirFlow)  flow = NULL;
		g_autoptr(LrgAirSmoke) smoke = NULL;
		gdouble                given = 0.0;
		gdouble                got;
		guint                  i;
		guint                  k;

		make_house (&h);
		flow = lrg_air_flow_new (h.grid);
		smoke = smoke_in (flow, 1);
		for (i = 0; turn == 0 && i < 150; i++)
		{
			const gfloat at[3] = { 0.5f + 0.02f * (gfloat) i, 1.0f, 1.0f + 0.1f * (gfloat) (i % 16) };

			(void) lrg_air_smoke_add_source (smoke, at, 0.2f, NULL, 1e-4f, 0.0f);
		}
		for (k = 0; k < 60; k++)
		{
			for (i = 0; turn == 1 && i < 100; i++)
			{
				/* a level with a hundred things that smoke, and a box that takes
				 * every fourth step */
				const gfloat at[3] = { 0.5f + 0.03f * (gfloat) i, 1.0f, 1.0f + 0.1f * (gfloat) (i % 16) };

				lrg_air_smoke_puff (smoke, at, 0.2f, NULL, 1e-6f, 0.0f);
				given += 1e-6;
			}
			for (i = 0; turn == 2 && k == 0 && i < 300; i++)
			{
				/* a salvo in one step */
				const gfloat at[3] = { 0.5f + 0.01f * (gfloat) i, 1.0f, 1.0f + 0.1f * (gfloat) (i % 16) };

				lrg_air_smoke_puff (smoke, at, 0.2f, NULL, 1e-6f, 0.0f);
				given += 1e-6;
			}
			lrg_air_flow_step (flow, STEP);
			if (turn != 1 || k % 4u == 3u)
				lrg_air_smoke_step (smoke, turn != 1 ? STEP : 4.0f * STEP);
			given += turn == 0 ? 150.0 * 1e-4 * STEP : 0.0;
		}
		for (k = 0; k < 6; k++)
			lrg_air_smoke_step (smoke, 1e-4f);
		given += turn == 0 ? 150.0 * 1e-4 * 6e-4 : 0.0;
		got = soot_of (smoke);
		g_test_message ("%u: %.4g kg of %.4g", turn, got, given);
		/* with sources that go on two or three steps of some are still to come */
		g_assert_cmpfloat (fabs (got / given - 1.0), <, turn == 0 ? 0.03 : 0.002);
		g_object_unref (h.grid);
	}
}

static gint stop_now = 0;

static gpointer
be_busy (gpointer data)
{
	volatile guint x;

	while (!g_atomic_int_get (&stop_now))
		x = GPOINTER_TO_UINT (data);
	(void) x;
	return data;
}

static gint
compare_times (gconstpointer a,
               gconstpointer b)
{
	const gdouble x = *(const gdouble *) a;
	const gdouble y = *(const gdouble *) b;

	return x < y ? -1 : x > y;
}

/* Smoke on a processor that has other things to do: a step waits for its work,
 * not for every one of its threads to get a turn in each of some 200 rounds,
 * which took 240 ms here where it takes 10 to 20 now. */
static void
test_smoke_busy (void)
{
	const guint            n_busy = 2u * g_get_num_processors ();
	g_autofree GThread   **busy = g_new0 (GThread *, n_busy);
	House                  h;
	g_autoptr(LrgAirFlow)  flow = NULL;
	g_autoptr(LrgAirSmoke) smoke = NULL;
	gdouble                took[40];
	gdouble                alone;
	guint                  i;

	if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
	{
		g_test_skip ("measures time");
		return;
	}
	make_house (&h);
	flow = lrg_air_flow_new (h.grid);
	smoke = smoke_in (flow, 1);
	(void) lrg_air_smoke_add_source (smoke, in_room[0], 0.3f, NULL, 0.001f, 1000.0f);
	for (i = 0; i < G_N_ELEMENTS (took); i++)
	{
		const gint64 start = g_get_monotonic_time ();

		lrg_air_smoke_step (smoke, STEP);
		took[i] = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
	}
	qsort (took, G_N_ELEMENTS (took), sizeof *took, compare_times);
	alone = took[G_N_ELEMENTS (took) / 4u];
	g_atomic_int_set (&stop_now, 0);
	for (i = 0; i < n_busy; i++)
		busy[i] = g_thread_new ("busy", be_busy, NULL);
	for (i = 0; i < G_N_ELEMENTS (took); i++)
	{
		const gint64 start = g_get_monotonic_time ();

		lrg_air_smoke_step (smoke, STEP);
		took[i] = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
	}
	g_atomic_int_set (&stop_now, 1);
	for (i = 0; i < n_busy; i++)
		g_thread_join (busy[i]);
	qsort (took, G_N_ELEMENTS (took), sizeof *took, compare_times);
	g_test_message ("9216 cells: %.1f ms, at best %.1f; %.1f without the others", took[G_N_ELEMENTS (took) / 2u], took[0], alone);
	/* a turn of the scheduler is 3 to 10 ms, whatever the machine */
	g_assert_cmpfloat (took[G_N_ELEMENTS (took) / 4u], <, 12.0 * alone + 40.0);
	g_object_unref (h.grid);
}

/* ==========================================================================
 * Levels
 * ========================================================================== */

/* A closed room of 4 x 2.5 x 4 m with a pane at x = 4. */
static LrgWorld3D *
make_level (const gchar *flow_props)
{
	static const gdouble walls[][6] = {
		{ -0.2, -0.2, -0.2, 4.2, 0.0, 4.2 }, { -0.2, 2.5, -0.2, 4.2, 2.7, 4.2 }, { -0.2, 0.0, -0.2, 0.0, 2.5, 4.2 },
		{ 0.0, 0.0, -0.2, 4.2, 2.5, 0.0 }, { 0.0, 0.0, 4.0, 4.2, 2.5, 4.2 }, { 4.0, 0.0, 0.0, 4.2, 1.0, 4.0 },
		{ 4.0, 2.0, 0.0, 4.2, 2.5, 4.0 }, { 4.0, 1.0, 0.0, 4.2, 2.0, 1.5 }, { 4.0, 1.0, 2.5, 4.2, 2.0, 4.0 }
	};
	GString             *s = g_string_new ("type: level\nname: room\ndefault_view: 3d\nnodes:\n");
	g_autofree gchar    *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "room.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	guint                i;

	g_string_append_printf (s, "  - name: Air\n    transform: {location: [2, -1, 2]}\n    components:\n"
	                           "      - {type: air-flow3d, props: {size-x: 12, size-y: 6, size-z: 12, cell: 0.125%s}}\n", flow_props);
	for (i = 0; i < G_N_ELEMENTS (walls); i++)
	{
		const gdouble *w = walls[i];

		g_string_append_printf (s, "  - name: Wall %u\n    transform: {location: [%.3f, %.3f, %.3f]}\n"
		                           "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f, size_z: %.3f}}\n"
		                           "    components:\n      - {type: air-surface3d, props: {material: concrete}}\n",
		                        i, 0.5 * (w[0] + w[3]), 0.5 * (w[1] + w[4]), 0.5 * (w[2] + w[5]), w[3] - w[0], w[4] - w[1], w[5] - w[2]);
	}
	g_string_append (s, "  - name: Pane\n    transform: {location: [4.1, 1.5, 2]}\n"
	                    "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.02, size_y: 1.0, size_z: 1.0}}\n"
	                    "    components:\n      - {type: air-surface3d, props: {material: glass}}\n"
	                    "      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0}}\n"
	                    "  - name: Curtain\n    transform: {location: [1, 2, 1]}\n    components:\n"
	                    "      - {type: cloth3d, props: {width: 1, height: 1, wind-x: 0, wind-z: 0}}\n"
	                    "  - name: Basket\n    transform: {location: [2, 0.3, 2]}\n    components:\n"
	                    "      - {type: air-smoke3d, props: {soot: 0.5}}\n");
	g_assert_true (g_file_set_contents (path, s->str, -1, NULL));
	g_string_free (s, TRUE);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

#ifdef __linux__
static LrgAirPaneComponent *
pane_of (LrgWorld3D *world)
{
	return LRG_AIR_PANE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Pane"), LRG_TYPE_AIR_PANE_COMPONENT));
}
#endif

static guint
count_shards (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) bodies = lrg_world3d_get_components_of_type (world, LRG_TYPE_RIGID_BODY_COMPONENT);

	return bodies->len;
}

/* Panes of any form that a game puts into a level by itself: a strip does not
 * fall into thousands of pieces, one without a GUID does not end the program,
 * one that is scaled to nothing or lost is no pane. */
static void
test_pane_forms (void)
{
	static const struct
	{
		gfloat   size[3];
		gfloat   scale;
		gboolean falls;
	} forms[] = {
		{ { 1.0f, 1.0f, 0.01f }, 1.0f, TRUE }, { { 0.05f, 100.0f, 0.01f }, 1.0f, TRUE }, { { 100.0f, 0.05f, 0.01f }, 1.0f, TRUE },
		{ { 0.001f, 100.0f, 0.001f }, 1.0f, TRUE }, { { 0.001f, 0.001f, 100.0f }, 1.0f, TRUE }, { { 1.0f, 1.0f, 0.01f }, 1e6f, FALSE },
		{ { 1.0f, 1.0f, 0.01f }, 1e-6f, FALSE }, { { 1.0f, 1.0f, 0.01f }, 1e20f, FALSE }, { { 1.0f, 1.0f, 0.01f }, NAN, FALSE }
	};
	guint i;

	if (!in_child ())
		return;
	for (i = 0; i < G_N_ELEMENTS (forms); i++)
	{
		g_autoptr(LrgWorld3D)          world = make_level ("");
		g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new_with_name ("Strip");
		g_autoptr(LrgAirPaneComponent) pane = lrg_air_pane_component_new ();
		const gfloat                   scale[3] = { forms[i].scale, forms[i].scale, forms[i].scale };
		guint                          n;
		guint                          k;

		g_object_set (pane, "size-x", forms[i].size[0], "size-y", forms[i].size[1], "size-z", forms[i].size[2], "shards", 20u, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (pane));
		lrg_entity3d_set_position_xyz (entity, 2.0f, 60.0f, 2.0f);
		lrg_entity3d_set_scale (entity, scale);
		lrg_world3d_add_entity (world, entity);
		for (k = 0; k < 3; k++)
			lrg_world3d_fixed_update (world, STEP);
		lrg_air_pane_component_break (pane);
		n = count_shards (world);
		g_test_message ("%g x %g x %g by %g: %u pieces", (gdouble) forms[i].size[0], (gdouble) forms[i].size[1], (gdouble) forms[i].size[2],
		                (gdouble) forms[i].scale, n);
		g_assert_cmpuint (n, <=, 20);
		if (forms[i].falls)
			g_assert_cmpuint (n, >=, 10);
		lrg_world3d_fixed_update (world, STEP);
	}
}

/* In a level the box goes to a shot within some steps, because another thread
 * looks at the new place; the smoke of the shot waits for it, and what was in
 * both places stays. */
static void
test_smoke_moves (void)
{
	g_autoptr(LrgWorld3D) world = make_level (", smoke: true, smoke-level: 2");
	const gfloat          here[3] = { 5.0f, 2.0f, 2.0f };
	const gfloat          there[3] = { 6.6f, 0.5f, 2.0f };
	LrgAirSmoke          *smoke;
	gfloat                min[3];
	gfloat                max[3];
	guint                 i;

	lrg_component_set_enabled (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Basket"), LRG_TYPE_AIR_SMOKE_COMPONENT), FALSE);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, STEP);
	smoke = lrg_air_flow_component_get_smoke (lrg_air_flow_component_find (world));
	g_assert_nonnull (smoke);
	/* in the open, in the calm */
	lrg_air_smoke_puff (smoke, here, 0.4f, NULL, 0.01f, 0.0f);
	lrg_world3d_step (world, STEP);
	g_assert_cmpfloat (fabs (soot_of (smoke) / 0.01 - 1.0), <, 0.01);
	lrg_air_smoke_get_box (smoke, min, max, NULL);
	g_assert_cmpfloat (max[0], <, there[0]);
	lrg_air_smoke_set_center (smoke, there);
	lrg_air_smoke_puff (smoke, there, 0.4f, NULL, 0.02f, 0.0f);
	for (i = 0; i < 6; i++)
		lrg_world3d_step (world, STEP);
	lrg_air_smoke_get_box (smoke, min, max, NULL);
	g_assert_cmpfloat (max[0], >, there[0]);
	g_assert_cmpfloat (fabs (soot_of (smoke) / 0.03 - 1.0), <, 0.01);
	/* and it can end on its way */
	min[0] = min[1] = min[2] = 0.0f;
	lrg_air_smoke_set_center (smoke, min);
	lrg_world3d_step (world, STEP);
}

/* Sizes, smoke and the component itself go on and off in every order while the
 * level runs. */
static void
test_component_changes (void)
{
	g_autoptr(LrgWorld3D) world = make_level (", wind-speed: 8, follow-all: true, smoke: true, smoke-level: 2");
	LrgAirFlowComponent  *air = lrg_air_flow_component_find (world);
	LrgClothComponent    *curtain;
	g_autoptr(GRand)      rand = g_rand_new_with_seed (11);
	gboolean              smoky;
	guint                 i;

	curtain = LRG_CLOTH_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Curtain"), LRG_TYPE_CLOTH_COMPONENT));
	g_assert_nonnull (curtain);
	for (i = 0; i < 200; i++)
	{
		switch (g_rand_int_range (rand, 0, 9))
		{
		case 0: g_object_set (air, "smoke", g_rand_boolean (rand), NULL); break;
		case 1: g_object_set (air, "smoke-size-x", (gfloat) g_rand_double_range (rand, 1.0, 9.0), NULL); break;
		case 2: g_object_set (air, "smoke-level", (guint) g_rand_int_range (rand, 1, 3), NULL); break;
		case 3: g_object_set (air, "follow-all", g_rand_boolean (rand), "live", g_rand_boolean (rand), NULL); break;
		case 4: g_object_set (air, "roughness", (gfloat) g_rand_double_range (rand, 0.01, 1.0), "pressure", 90000.0f, NULL); break;
		case 5: g_object_set (air, "size-y", (gfloat) g_rand_double_range (rand, 4.0, 7.0), "cell", g_rand_boolean (rand) ? 0.25f : 0.125f, NULL); break;
		case 6: lrg_component_set_enabled (LRG_COMPONENT (air), g_rand_boolean (rand)); break;
		case 7: lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "Pane"), g_rand_boolean (rand)); break;
		default: break;
		}
		lrg_world3d_step (world, STEP);
	}
	lrg_component_set_enabled (LRG_COMPONENT (air), TRUE);
	g_object_set (air, "smoke", TRUE, "size-y", 6.0f, NULL);
	for (i = 0; i < 40; i++)
		lrg_world3d_step (world, STEP);
	g_assert_nonnull (g_object_get_data (G_OBJECT (world), "lrg-air-smoke"));
	/* switched off, no smoke hangs in the air */
	lrg_component_set_enabled (LRG_COMPONENT (air), FALSE);
	g_assert_null (g_object_get_data (G_OBJECT (world), "lrg-air-smoke"));
	lrg_component_set_enabled (LRG_COMPONENT (air), TRUE);
	lrg_world3d_step (world, STEP);
	g_assert_nonnull (g_object_get_data (G_OBJECT (world), "lrg-air-smoke"));
	g_object_get (air, "smoke", &smoky, NULL);
	g_assert_true (smoky);
	{
		LrgAirSample sample;
		const gfloat inside[3] = { 2.0f, 1.25f, 1.0f };

		(void) lrg_air_flow_sample (lrg_air_flow_component_get_flow (air), inside, &sample);
		g_assert_true (is_sound (&sample));
	}
}

/* What leaves the level or is not to follow any more has its own wind again. */
static void
test_let_go (void)
{
	g_autoptr(LrgWorld3D)          world = make_level (", wind-speed: 12, follow-all: true");
	g_autoptr(LrgFoliage)          trees = lrg_foliage_new ();
	g_autoptr(LrgFoliageComponent) forest = lrg_foliage_component_new ();
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new_with_name ("Forest");
	LrgAirFlowComponent           *air = lrg_air_flow_component_find (world);
	guint                          turn;

	lrg_foliage_set_wind (trees, 1.0f, 2.0f);
	lrg_foliage_component_set_foliage_set (forest, trees);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (forest));
	lrg_entity3d_set_position_xyz (entity, 30.0f, 10.0f, 0.0f);
	for (turn = 0; turn < 3; turn++)
	{
		gfloat x;
		gfloat z;
		guint  i;

		if (turn != 1)
			lrg_world3d_add_entity (world, entity);
		g_object_set (air, "follow-all", TRUE, NULL);
		for (i = 0; i < 240; i++)
			lrg_world3d_fixed_update (world, STEP);
		lrg_foliage_get_wind (trees, &x, &z);
		g_test_message ("%u: %.1f %.1f m/s", turn, (gdouble) x, (gdouble) z);
		g_assert_cmpfloat (x, >, 5.0f);
		if (turn == 0)
			g_object_set (air, "follow-all", FALSE, NULL);
		else if (turn == 1)
			(void) lrg_world3d_remove_entity (world, entity);
		else
			lrg_component_set_enabled (LRG_COMPONENT (air), FALSE);
		for (i = 0; i < 32; i++)
			lrg_world3d_fixed_update (world, STEP);
		lrg_foliage_get_wind (trees, &x, &z);
		g_assert_cmpfloat (x, ==, 1.0f);
		g_assert_cmpfloat (z, ==, 2.0f);
	}
}

#ifdef __linux__
/* kB of memory in use, threads and open files. */
static void
count_things (gulong *out)
{
	g_autofree gchar *text = NULL;
	const gchar      *at;
	GDir             *files = g_dir_open ("/proc/self/fd", 0, NULL);

	g_assert_true (g_file_get_contents ("/proc/self/status", &text, NULL, NULL));
	at = strstr (text, "RssAnon:");
	out[0] = at != NULL ? strtoul (at + 8, NULL, 10) : 0;
	at = strstr (text, "Threads:");
	out[1] = at != NULL ? strtoul (at + 8, NULL, 10) : 0;
	out[2] = 0;
	while (g_dir_read_name (files) != NULL)
		out[2]++;
	g_dir_close (files);
}

/* Levels that come and go, two at a time, with panes that break in the middle of
 * it: nothing stays behind. */
static void
test_levels_come_and_go (void)
{
	const guint turns = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 6 : 30;
	gulong      before[3] = { 0, 0, 0 };
	gulong      after[3];
	guint       i;

	if (!in_child ())
		return;
	for (i = 0; i < turns; i++)
	{
		g_autoptr(LrgWorld3D) world = make_level (", wind-speed: 9, follow-all: true, smoke: true, smoke-level: 2");
		g_autoptr(LrgWorld3D) other = make_level (", wind-speed: 9, cell: 0.25");
		guint                 k;

		for (k = 0; k < 6 + i % 5u; k++)
		{
			if (k == 3)
				lrg_air_pane_component_break (pane_of (world));
			lrg_world3d_step (world, STEP);
			lrg_world3d_step (other, STEP);
		}
		if (i == turns / 3u)
			count_things (before);
	}
	count_things (after);
	g_test_message ("%lu kB, %lu threads, %lu files; then %lu, %lu, %lu", before[0], before[1], before[2], after[0], after[1], after[2]);
	/* threads that GLib keeps for a while come and go */
	g_assert_cmpuint (after[1], <=, before[1] + 4u);
	g_assert_cmpuint (after[2], <=, before[2] + 2u);
	/* a level has some 30 MB */
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpuint (after[0], <=, before[0] + 12000u);
}
#endif

/* What changes in the grid of a game that runs is there two steps later, on
 * every machine: the same level goes the same way twice. */
static void
test_same_twice (void)
{
	gdouble p[2][60];
	guint   turn;
	guint   i;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgWorld3D) world = make_level ("");
		LrgAirFlow           *flow;
		const gfloat          inside[3] = { 2.0f, 1.25f, 1.0f };
		LrgAirSample          air;

		lrg_world3d_fixed_update (world, STEP);
		flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
		(void) lrg_air_flow_sample (flow, inside, &air);
		lrg_air_sample_init_standard (&air, 103000.0, 293.15, 0.5);
		{
			LrgAirSample was;

			(void) lrg_air_flow_sample (flow, inside, &was);
			g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), was.room, &air));
		}
		for (i = 0; i < 60; i++)
		{
			if (i == 10)
				lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "Pane"), FALSE);
			lrg_world3d_fixed_update (world, STEP);
			/* one of them on a slower machine */
			if (turn == 1)
				g_usleep (3000);
			g_assert_true (lrg_air_flow_sample (flow, inside, &air));
			p[turn][i] = air.pressure;
		}
	}
	for (i = 0; i < 60; i++)
		g_assert_cmpfloat (p[0][i], ==, p[1][i]);
	g_assert_cmpfloat (p[0][9], >, 102500.0);
	g_assert_cmpfloat (p[0][14], <, 102000.0);
	g_assert_cmpfloat (fabs (p[0][59] - 101325.0), <, 30.0);
}

#define WIDTH  320
#define HEIGHT 180

/* Dark smoke before a bright sky makes nothing brighter, however thin it is: on
 * the screen as in the linear image of a render quality.  (Its light was encoded
 * for the screen as if there were a cloud of it, in both, and thin smoke had a
 * halo.) */
static void
test_smoke_dark (void)
{
	const gchar *qualities[2] = { NULL, "{level: high, temporal_antialiasing: false, reflections: 0, "
		                             "ambient_occlusion: off, indirect_light: 0, contact_shadows: false, auto_exposure: false, bloom: 0}" };
	guint        turn;

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return;
	}
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (WIDTH, HEIGHT, "air");
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgWorld3D)         world = make_level (", smoke: true, smoke-level: 2");
		g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
		g_autoptr(LrgRenderQuality)   quality = NULL;
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgCamera3D)        camera = lrg_camera3d_new ();
		g_autoptr(GrlRenderTexture)   picture = grl_render_texture_new (WIDTH, HEIGHT);
		LrgAirSmoke                  *smoke;
		const gfloat                  here[3] = { 5.0f, 2.0f, 2.0f };
		guint8                       *image[2];
		gint                          brighter = 0;
		gint                          darker = 0;
		guint                         i;
		guint                         k;

		lrg_component_set_enabled (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Basket"), LRG_TYPE_AIR_SMOKE_COMPONENT), FALSE);
		if (qualities[turn] != NULL)
		{
			quality = lrg_render_quality_new_from_data (qualities[turn], -1, &error);
			g_assert_no_error (error);
			lrg_world3d_renderer_set_quality (renderer, quality);
		}
		lrg_camera3d_set_position_xyz (camera, 5.0f, 2.0f, 12.0f);
		lrg_camera3d_set_target_xyz (camera, 5.5f, 2.2f, 2.0f);
		lrg_camera3d_set_fovy (camera, 40.0f);
		lrg_world3d_step (world, STEP);
		smoke = lrg_air_flow_component_get_smoke (lrg_air_flow_component_find (world));
		lrg_air_smoke_set_look (smoke, 0.15f, 0.15f, 0.15f, 48);
		for (k = 0; k < 2; k++)
		{
			for (i = 0; i < 3; i++)
				lrg_world3d_renderer_render (renderer, world, camera, picture, WIDTH, HEIGHT);
			grl_render_texture_begin (picture);
			image[k] = rlReadScreenPixels (WIDTH, HEIGHT);
			grl_render_texture_end (picture);
			if (k == 1)
				break;
			lrg_air_smoke_puff (smoke, here, 0.8f, NULL, 0.0004f, 0.0f);
			for (i = 0; i < 3; i++)
				lrg_world3d_step (world, STEP);
		}
		for (i = 0; i < WIDTH * HEIGHT * 4u; i++)
			if (i % 4u != 3u)
			{
				const gint more = (gint) image[1][i] - image[0][i];

				brighter = MAX (brighter, more);
				darker = MAX (darker, -more);
			}
		g_test_message ("%s: brighter by %d of 255, darker by %d", turn == 0 ? "screen" : "linear", brighter, darker);
		MemFree (image[0]);
		MemFree (image[1]);
		lrg_world3d_renderer_release (renderer);
		g_assert_cmpint (darker, >, 40);
		g_assert_cmpint (brighter, <, 6);
	}
	CloseWindow ();
}

int
main (int   argc,
      char *argv[])
{
	guint i;

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-flow-limits/numbers/gas", test_gas_numbers);
	/* each makes its winds anew: together they would come near the limit of a child */
	for (i = 0; i < WIND_NUMBERS; i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/air-flow-limits/numbers/wind/%u", i);

		g_test_add_data_func (path, GUINT_TO_POINTER (i), test_wind_numbers);
	}
	g_test_add_func ("/air-flow-limits/numbers/smoke", test_smoke_numbers);
	g_test_add_func ("/air-flow-limits/calm", test_calm);
	g_test_add_func ("/air-flow-limits/hours", test_hours);
	g_test_add_func ("/air-flow-limits/vacuum", test_vacuum);
	g_test_add_func ("/air-flow-limits/in-walls", test_in_walls);
	g_test_add_func ("/air-flow-limits/roughness", test_roughness);
	g_test_add_func ("/air-flow-limits/sway", test_sway);
	g_test_add_func ("/air-flow-limits/smoke-sources", test_smoke_sources);
	g_test_add_func ("/air-flow-limits/smoke-busy", test_smoke_busy);
	g_test_add_func ("/air-flow-limits/pane-forms", test_pane_forms);
	g_test_add_func ("/air-flow-limits/smoke-moves", test_smoke_moves);
	g_test_add_func ("/air-flow-limits/component-changes", test_component_changes);
	g_test_add_func ("/air-flow-limits/let-go", test_let_go);
#ifdef __linux__
	g_test_add_func ("/air-flow-limits/levels-come-and-go", test_levels_come_and_go);
#endif
	g_test_add_func ("/air-flow-limits/same-twice", test_same_twice);
	g_test_add_func ("/air-flow-limits/smoke-dark", test_smoke_dark);
	return g_test_run ();
}
