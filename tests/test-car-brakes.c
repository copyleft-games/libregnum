/* test-car-brakes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBrakes beside the numbers of the standards that brakes are tested by (FMVSS 116, 121
 * and 135), beside numbers worked out by hand, and in a car on a road.
 */

#include "lrg-test-car.h"
#include "lrg-physics-check.h"

#define STEP (1.0 / 60.0)

/* a car of 1200 kg as a point with four brakes */
#define MASS   1200.0
#define RADIUS 0.31

static const gdouble car_torque[] = { 2200.0, 1000.0 };
static const gdouble truck_torque[] = { 9000.0, 14000.0, 14000.0 };

/* a step with what the wheels do in it */
typedef struct
{
	gdouble  brake;
	gdouble  hand_brake;
	gboolean running;
	gdouble  rpm;
	gdouble  speed;
	gdouble  outside;
	gdouble  torque[16];
	gdouble  spin[16];
} Drive;

static void
go (LrgBrakes       *brakes,
    const Drive     *drive,
    gdouble          seconds,
    LrgBrakesOutput *out)
{
	LrgBrakesInput in;
	guint          i;

	in.brake = drive->brake;
	in.hand_brake = drive->hand_brake;
	in.running = drive->running;
	in.rpm = drive->rpm;
	in.speed = drive->speed;
	in.outside = drive->outside;
	for (i = 0; i < 16; i++)
		(void) lrg_brakes_set_wheel (brakes, i / 2, i % 2, drive->torque[i], drive->spin[i]);
	lrg_brakes_step (brakes, &in, seconds, out);
}

static LrgBrakes *
new_car (LrgBrakesSplit split)
{
	LrgBrakesSpec     spec;
	g_autoptr(GError) error = NULL;
	LrgBrakes        *made;

	g_assert_true (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_FLUID, 2, car_torque));
	spec.split = split;
	made = lrg_brakes_new (&spec, &error);
	g_assert_no_error (error);
	return made;
}

static LrgBrakes *
new_truck (void)
{
	LrgBrakesSpec spec;

	g_assert_true (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_AIR, 3, truck_torque));
	return lrg_brakes_new (&spec, NULL);
}

static void
press (LrgBrakes       *brakes,
       gdouble          pedal,
       gboolean         running,
       gdouble          seconds,
       LrgBrakesOutput *out)
{
	Drive          in = { 0 };
	guint          i;

	in.brake = pedal;
	in.running = running;
	in.rpm = 2000.0;
	in.outside = 20.0;
	for (i = 0; i < (guint) (seconds / STEP + 0.5); i++)
		go (brakes, &in, STEP, out);
}

/* m that the car goes from @from to @to m/s with the pedal so; the tires give up to
 * 0.95 g.  @most is a deceleration that the driver does not go over, 0: none. */
static gdouble
brake_down (LrgBrakes *brakes,
            gdouble    from,
            gdouble    to,
            gdouble    pedal,
            gdouble    most,
            gboolean   running,
            gdouble    slope)
{
	Drive           in = { 0 };
	LrgBrakesOutput out;
	gdouble         speed = from, way = 0.0, presses = pedal;
	guint           i, k;

	in.rpm = 2000.0;
	in.running = running;
	in.outside = 20.0;
	for (i = 0; i < 60 * 120 && speed > to; i++)
	{
		gdouble force = 0.0;

		in.brake = presses;
		in.speed = speed;
		go (brakes, &in, STEP, &out);
		for (k = 0; k < 4; k++)
		{
			const gdouble grip = 0.95 * MASS * 9.81 * (k < 2 ? 0.35 : 0.15);

			in.torque[k] = MIN (out.brake * out.share[k] * car_torque[k / 2], grip * RADIUS);
			in.spin[k] = speed / RADIUS;
			force += in.torque[k] / RADIUS;
		}
		/* a foot that holds a deceleration, as those who do these tests */
		if (most > 0.0)
			presses = CLAMP (presses + 0.02 * (most - force / MASS), 0.0, pedal);
		way += 0.5 * speed * STEP;
		speed += (9.81 * slope - force / MASS) * STEP;
		way += 0.5 * speed * STEP;
	}
	press (brakes, 0.0, running, 0.5, &out);
	return way;
}

/* ==========================================================================
 * What they are
 * ========================================================================== */

static void
test_spec (void)
{
	const gdouble     bad[] = { NAN };
	LrgBrakesSpec     spec, wrong;
	guint             i;

	g_assert_false (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_FLUID, 0, car_torque));
	g_assert_false (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_FLUID, 9, car_torque));
	g_assert_false (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_FLUID, 1, bad));
	g_assert_false (lrg_brakes_spec_init (&spec, (LrgBrakesKind) 7, 2, car_torque));
	g_assert_true (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_AIR, 3, truck_torque));
	g_assert_true (lrg_brakes_spec_check (&spec, NULL));
	/* 2 x 67 and 4 x 89 cubic inches, twelve times */
	g_assert_cmpfloat_with_epsilon (2.0 * spec.tank * 1e3, 12.0 * (2.0 * 67.0 + 4.0 * 89.0) * 0.016387, 0.01);
	g_assert_true (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_FLUID, 2, car_torque));
	g_assert_true (lrg_brakes_spec_check (&spec, NULL));
	for (i = 0; i < 12; i++)
	{
		g_autoptr(GError) error = NULL;

		wrong = spec;
		switch (i)
		{
		case 0: wrong.kind = (LrgBrakesKind) 9; break;
		case 1: wrong.n_axles = 0; break;
		case 2: wrong.torque[1] = -1.0; break;
		case 3: wrong.along[0] = INFINITY; break;
		case 4: wrong.disc_mass[0] = 0.0; break;
		case 5: wrong.pressure = NAN; break;
		case 6: wrong.force = 0.0; break;
		case 7: wrong.bore = 1.0; break;
		case 8: wrong.stroke = 0.0; break;
		case 9: wrong.booster = -1.0; break;
		case 10: wrong.reservoir = 0.0; break;
		default: wrong.water = 50.0; break;
		}
		g_assert_false (lrg_brakes_spec_check (&wrong, &error));
		g_assert_error (error, LRG_BRAKES_ERROR, LRG_BRAKES_ERROR_VALUE);
		g_assert_null (lrg_brakes_new (&wrong, NULL));
	}
	g_assert_true (lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_AIR, 3, truck_torque));
	for (i = 0; i < 4; i++)
	{
		wrong = spec;
		if (i == 0)
			wrong.tank = 0.0;
		else if (i == 1)
			wrong.compressor = -1.0;
		else if (i == 2)
			wrong.cut_out = 0.5 * wrong.cut_in;
		else
			wrong.chamber[2] = 0.0;
		g_assert_false (lrg_brakes_spec_check (&wrong, NULL));
	}
	{
		g_autoptr(LrgBrakes) brakes = new_truck ();

		lrg_brakes_get_spec (brakes, &wrong);
		g_assert_cmpuint (wrong.n_axles, ==, 3);
		g_assert_cmpfloat (wrong.tank, ==, spec.tank);
	}
}

static void
test_laws (void)
{
	/* FMVSS 116 S5.1.1 and S5.1.2 */
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_3, 0.0), 205.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_3, 3.7), 140.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_4, 0.0), 230.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_4, 3.7), 155.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_5_1, 0.0), 260.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_5_1, 3.7), 180.0, 1e-9);
	g_assert_cmpfloat (lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_4, 10.0), >=, 110.0);

	g_assert_cmpfloat (lrg_brakes_get_friction (LRG_BRAKES_PADS_ROAD, 100.0), ==, 1.0);
	g_assert_cmpfloat (lrg_brakes_get_friction (LRG_BRAKES_PADS_ROAD, 600.0), <, 0.5);
	g_assert_cmpfloat (lrg_brakes_get_friction (LRG_BRAKES_PADS_RACE, 20.0), <, 0.7);
	g_assert_cmpfloat (lrg_brakes_get_friction (LRG_BRAKES_PADS_RACE, 600.0), >, 0.9);
	g_assert_cmpfloat (lrg_brakes_get_friction (LRG_BRAKES_PADS_TRUCK, 400.0), <, lrg_brakes_get_friction (LRG_BRAKES_PADS_SPORT, 400.0));
	g_assert_cmpfloat (lrg_brakes_get_friction (LRG_BRAKES_PADS_ROAD, NAN), ==, 1.0);

	/* Draper's point: 977 °F */
	g_assert_cmpfloat (lrg_brakes_get_glow (524.0), ==, 0.0);
	g_assert_cmpfloat (lrg_brakes_get_glow (700.0), >, 0.3);
	g_assert_cmpfloat (lrg_brakes_get_glow (950.0), ==, 1.0);
	g_assert_cmpfloat (lrg_brakes_get_glow (NAN), ==, 0.0);
}

/* ==========================================================================
 * Fluid
 * ========================================================================== */

static void
test_pedal (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
	Drive                in = { 0 };
	LrgBrakesOutput      out;
	gdouble              seconds;
	guint                i;

	/* half of the foot is half of the pressure, and a hard one all of it */
	press (brakes, 0.5, TRUE, 1.0, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 4e6, 1e5);
	g_assert_cmpfloat_with_epsilon (out.pressure[1], 4e6, 1e5);
	g_assert_cmpfloat_with_epsilon (out.brake, 0.5, 0.02);
	press (brakes, 1.0, TRUE, 1.0, &out);
	g_assert_cmpfloat_with_epsilon (out.brake, 1.0, 0.02);
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat_with_epsilon (out.share[i], 0.95, 0.06);
	/* by hand: each circuit takes up 2 x 1.5 cm3 and 2 x 0.68 at the pistons of 5.07 cm2,
	 * together 8.6 mm of 36, and what the fluid gives */
	g_assert_cmpfloat (out.travel, >, 0.22);
	g_assert_cmpfloat (out.travel, <, 0.34);
	g_assert_false (out.low || out.lost);
	press (brakes, 0.0, TRUE, 1.0, &out);
	g_assert_cmpfloat (out.brake, ==, 0.0);
	g_assert_cmpfloat (out.travel, <, 0.01);
	g_assert_cmpfloat (out.fluid, >, 0.99);
	/* with the pedal up a wheel keeps its share, for the ESP */
	g_assert_cmpfloat (out.share[2], >, 0.9);

	/* handbooks count 0.1 to 0.3 s until brakes hold */
	in.brake = 1.0;
	in.running = TRUE;
	in.outside = 20.0;
	for (seconds = 0.0; seconds < 2.0; seconds += 1.0 / 240.0)
	{
		go (brakes, &in, 1.0 / 240.0, &out);
		if (out.brake > 0.9)
			break;
	}
	g_assert_cmpfloat (seconds, >, 0.05);
	g_assert_cmpfloat (seconds, <, 0.35);
}

/* The engine is off: some good stops are left in the booster, then only the leg. */
static void
test_booster (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
	LrgBrakesOutput      out;
	gdouble              before = 2.0;
	guint                i, good = 0;

	for (i = 0; i < 12; i++)
	{
		press (brakes, 1.0, FALSE, 0.7, &out);
		g_assert_cmpfloat (out.brake, <, before + 1e-6);
		before = out.brake;
		good += out.brake > 0.7;
		press (brakes, 0.0, FALSE, 0.5, &out);
	}
	g_assert_cmpuint (good, >=, 2);
	g_assert_cmpuint (good, <=, 4);
	/* 500 N x 3 on 5.07 cm2 are 2.96 MPa of 8; a last bit of vacuum is left */
	g_assert_cmpfloat (before, >, 0.36);
	g_assert_cmpfloat (before, <, 0.45);
	/* and the engine makes it good again */
	press (brakes, 0.0, TRUE, 10.0, &out);
	g_assert_cmpfloat (out.vacuum, >, 0.98);
	press (brakes, 1.0, TRUE, 0.7, &out);
	g_assert_cmpfloat (out.brake, >, 0.97);
}

/* FMVSS 135: from 100 km/h with 500 N at the pedal at the most.  S7.5: 70 m; S7.10 with a
 * circuit gone and S7.11 without booster: 168 m. */
static void
test_distances (void)
{
	const gdouble speed = 100.0 / 3.6;
	guint         split, i;

	for (split = 0; split < 2; split++)
	{
		g_autoptr(LrgBrakes) well = new_car ((LrgBrakesSplit) split);
		const gdouble        cold = brake_down (well, speed, 0.0, 1.0, 0.0, TRUE, 0.0);

		g_test_message ("well: %.1f m", cold);
		g_assert_cmpfloat (cold, <, 70.0);
		g_assert_cmpfloat (cold, >, speed * speed / (2.0 * 0.95 * 9.81));
		if (split == 0)
			/* between the best that grip allows and what the law asks */
			physics_check ("brakes", "From 100 km/h, 500 N at the pedal", "grip and FMVSS 135 S7.5", "m", 0.5 * (70.0 + speed * speed / (2.0 * 0.95 * 9.81)), cold,
			               0.5 * (70.0 - speed * speed / (2.0 * 0.95 * 9.81)));
		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgBrakes) brakes = new_car ((LrgBrakesSplit) split);
			LrgBrakesOutput      out;
			gdouble              way;

			/* a cut brake pipe of 3 mm inside has 7 mm2 */
			g_assert_true (lrg_brakes_set_leak (brakes, i, 7.0));
			press (brakes, 0.0, TRUE, 1.0, &out);
			way = brake_down (brakes, speed, 0.0, 1.0, 0.0, TRUE, 0.0);
			g_test_message ("split %u without circuit %u: %.1f m", split, i + 1, way);
			g_assert_cmpfloat (way, >, cold + 10.0);
			g_assert_cmpfloat (way, <, 168.0);
			press (brakes, 1.0, TRUE, 0.5, &out);
			g_assert_true (out.lost);
			g_assert_cmpfloat (out.travel, >, 0.45);
			g_assert_cmpfloat (out.pressure[1 - i], >, 7e6);
			g_assert_cmpfloat (out.pressure[i], <, 1e6);
		}
	}
	{
		g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
		LrgBrakesOutput      out;
		gdouble              way;

		for (i = 0; i < 40; i++)
		{
			press (brakes, 1.0, FALSE, 0.5, &out);
			press (brakes, 0.0, FALSE, 0.3, &out);
		}
		way = brake_down (brakes, speed, 0.0, 1.0, 0.0, FALSE, 0.0);
		g_test_message ("without booster: %.1f m", way);
		g_assert_cmpfloat (way, <, 168.0);
		g_assert_cmpfloat (way, >, 55.0);
	}
}

/* A cut line on the way down: the pedal goes deep, that wheel does nothing, the fluid runs
 * out to the wall of the reservoir, and the other circuit stops the car. */
static void
test_downhill (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_DIAGONAL);
	const gint           line = lrg_brakes_find_line (brakes, "front-left");
	LrgBrakesOutput      out;
	gdouble              way, place[3], most = 0.0;
	guint                i;

	g_assert_cmpint (line, ==, 2);
	g_assert_true (lrg_brakes_set_leak (brakes, (guint) line, 7.0));
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_leak (brakes, (guint) line), 7.0, 1e-9);
	for (i = 0; i < 6; i++)
	{
		press (brakes, 1.0, TRUE, STEP, &out);
		most = MAX (most, lrg_brakes_get_lost (brakes, (guint) line));
	}
	/* what a piston holds is out in a tenth of a second */
	g_assert_cmpfloat (most, >, 0.05);
	g_assert_cmpfloat (most, <, 1.0);
	g_assert_true (lrg_brakes_get_line_place (brakes, (guint) line, place));
	g_assert_cmpfloat (place[0], >, 1.0);
	g_assert_cmpfloat (place[2], <, -0.4);
	press (brakes, 0.0, TRUE, 0.5, &out);
	way = brake_down (brakes, 20.0, 0.0, 1.0, 0.0, TRUE, 0.10);
	g_test_message ("20 m/s down a slope of 10 %%: %.1f m", way);
	/* by hand: one front brake and one rear one of 3200 N m hold 10.3 kN, 8.6 m/s2, but the
	 * front tire only 3.9 kN; 400 / 2 / (0.95 g 0.5 - 0.1 g) = 54 m */
	g_assert_cmpfloat (way, >, 45.0);
	g_assert_cmpfloat (way, <, 75.0);
	/* pumping it out */
	for (i = 0; i < 60; i++)
	{
		press (brakes, 1.0, TRUE, 0.4, &out);
		press (brakes, 0.0, TRUE, 0.4, &out);
	}
	g_assert_true (out.low);
	/* half of its own half and all above the wall are gone */
	g_assert_cmpfloat (out.fluid, >, 0.2);
	g_assert_cmpfloat (out.fluid, <, 0.3);
	/* and air is where it was */
	g_assert_cmpfloat (lrg_brakes_get_air (brakes, 0) + lrg_brakes_get_air (brakes, (guint) line), >, 5.0);
	/* the other circuit has all it needs */
	press (brakes, 1.0, TRUE, 0.6, &out);
	g_assert_cmpfloat (MAX (out.pressure[0], out.pressure[1]), >, 7e6);

	/* a new line and new fluid, and it is as it was */
	press (brakes, 0.0, TRUE, 1.0, &out);
	g_assert_true (lrg_brakes_replace_line (brakes, (guint) line));
	g_assert_cmpfloat (lrg_brakes_refill (brakes, 5.0), >, 0.15);
	g_assert_true (lrg_brakes_bleed (brakes, -1));
	press (brakes, 0.0, TRUE, 1.0, &out);
	press (brakes, 1.0, TRUE, 1.0, &out);
	g_assert_false (out.low || out.lost);
	g_assert_cmpfloat (out.brake, >, 0.95);
	g_assert_cmpfloat (out.travel, <, 0.34);
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat (out.share[i], >, 0.9);
}

/* What only drips: by Torricelli, 0.6 x A x sqrt (2 p / rho) with the pedal held. */
static void
test_drip (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
	LrgBrakesOutput      out;
	const gdouble        area = 0.002;
	gdouble              hand;

	press (brakes, 0.5, TRUE, 1.0, &out);
	g_assert_true (lrg_brakes_set_leak (brakes, 3, area));
	press (brakes, 0.5, TRUE, 1.0, &out);
	hand = 0.6 * area * 1e-6 * sqrt (2.0 * out.pressure[0] / 1050.0) * 1e3;
	g_test_message ("%g l/s, by hand %g", lrg_brakes_get_lost (brakes, 3), hand);
	g_assert_cmpfloat (lrg_brakes_get_lost (brakes, 3), >, 0.5 * hand);
	g_assert_cmpfloat (lrg_brakes_get_lost (brakes, 3), <, 1.4 * hand);
	/* the pedal hardly shows it */
	g_assert_cmpfloat (out.brake, >, 0.48);
	g_assert_false (out.lost);
	/* a minute on it, and it has sunk */
	{
		const gdouble was = out.travel;

		press (brakes, 0.5, TRUE, 60.0, &out);
		g_assert_cmpfloat (out.travel, >, was + 0.05);
	}
	g_assert_true (lrg_brakes_set_leak (brakes, 3, 0.0));
	g_assert_cmpfloat (lrg_brakes_get_lost (brakes, 3), ==, 0.0);
	g_assert_false (lrg_brakes_set_leak (brakes, 3, -1.0));
	g_assert_false (lrg_brakes_set_leak (brakes, 3, 1e3));
	g_assert_false (lrg_brakes_set_leak (brakes, 6, 1.0));
	g_assert_cmpfloat (lrg_brakes_get_leak (brakes, 77), ==, 0.0);
	g_assert_cmpfloat (lrg_brakes_get_lost (brakes, 77), ==, 0.0);
}

static void
test_air_in_lines (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
	LrgBrakesOutput      out;
	gdouble              hard, soft, first, pumped = 0.0;
	guint                i;

	press (brakes, 1.0, TRUE, 0.6, &out);
	hard = out.travel;
	press (brakes, 0.0, TRUE, 0.6, &out);
	g_assert_true (lrg_brakes_set_air (brakes, 2, 3.0));
	g_assert_true (lrg_brakes_set_air (brakes, 3, 3.0));
	g_assert_cmpfloat_with_epsilon (lrg_brakes_get_air (brakes, 2), 3.0, 1e-9);
	press (brakes, 1.0, TRUE, 0.6, &out);
	soft = out.travel;
	/* by hand: 6 cm3 that are pressed to nearly nothing are 11.8 mm of 36 */
	g_assert_cmpfloat_with_epsilon (soft - hard, 0.33, 0.06);
	g_assert_cmpfloat (out.brake, >, 0.95);
	press (brakes, 0.0, TRUE, 0.6, &out);

	/* more air than a piston has way: nothing comes at the first press, and more when it is
	 * pumped */
	g_assert_true (lrg_brakes_set_air (brakes, 2, 8.0));
	g_assert_true (lrg_brakes_set_air (brakes, 3, 8.0));
	press (brakes, 0.0, TRUE, 1.0, &out);
	press (brakes, 1.0, TRUE, 0.3, &out);
	first = out.pressure[0];
	for (i = 0; i < 6; i++)
	{
		press (brakes, 0.0, TRUE, 0.2, &out);
		press (brakes, 1.0, TRUE, 0.3, &out);
		pumped = MAX (pumped, out.pressure[0]);
	}
	g_test_message ("first %.0f kPa, pumped %.0f kPa", first * 1e-3, pumped * 1e-3);
	g_assert_cmpfloat (first, <, 2e6);
	g_assert_cmpfloat (pumped, >, 1.5 * first);
	/* it does not last */
	press (brakes, 0.0, TRUE, 5.0, &out);
	press (brakes, 1.0, TRUE, 0.3, &out);
	g_assert_cmpfloat (out.pressure[0], <, 1.3 * first);
	press (brakes, 0.0, TRUE, 1.0, &out);
	g_assert_true (lrg_brakes_bleed (brakes, 2));
	g_assert_true (lrg_brakes_bleed (brakes, 3));
	g_assert_cmpfloat (lrg_brakes_get_air (brakes, 2), ==, 0.0);
	press (brakes, 1.0, TRUE, 0.6, &out);
	g_assert_cmpfloat_with_epsilon (out.travel, hard, 0.03);

	g_assert_false (lrg_brakes_set_air (brakes, 2, -1.0));
	g_assert_false (lrg_brakes_set_air (brakes, 9, 1.0));
	g_assert_false (lrg_brakes_bleed (brakes, 9));
	g_assert_false (lrg_brakes_bleed (brakes, -2));
}

/* ==========================================================================
 * Heat
 * ========================================================================== */

/* one stop from 100 km/h: what is warm in the discs is what the car had */
static void
test_energy (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
	LrgBrakesOutput      out;
	const gdouble        speed = 100.0 / 3.6;
	LrgBrakesSpec        spec;
	gdouble              warm = 0.0;
	guint                i;

	(void) brake_down (brakes, speed, 0.0, 1.0, 0.0, TRUE, 0.0);
	lrg_brakes_read (brakes, &out);
	lrg_brakes_get_spec (brakes, &spec);
	for (i = 0; i < 4; i++)
		warm += spec.disc_mass[i / 2] * 470.0 * (out.heat[i] - 20.0);
	g_test_message ("front %.0f, rear %.0f degrees", out.heat[0], out.heat[2]);
	/* 463 kJ, of which 95 % go in and some few are gone already */
	g_assert_cmpfloat (warm, >, 0.85 * 0.5 * MASS * speed * speed);
	g_assert_cmpfloat (warm, <, 0.97 * 0.5 * MASS * speed * speed);
	physics_check ("brakes", "Heat in the discs after it", "what the car had, 95 % go in", "kJ", 0.95e-3 * 0.5 * MASS * speed * speed, warm * 1e-3, 0.1e-3 * 0.5 * MASS * speed * speed);
	physics_check ("brakes", "Front discs after it", "small cars, measured", "K", 75.0, out.heat[0] - 20.0, 25.0);
	/* measured in small cars: 50 to 100 K for such a stop */
	g_assert_cmpfloat (out.heat[0], >, 65.0);
	g_assert_cmpfloat (out.heat[0], <, 120.0);
	g_assert_cmpfloat (out.hottest, ==, MAX (out.heat[0], out.heat[1]));
}

/* FMVSS 135 S7.13 and S7.14: fifteen snubs from 120 to 60 km/h at 3 m/s2, one each 45 s.
 * The hot stop then has to be within 89 m and to have 60 % of the cold deceleration. */
static void
test_fade (void)
{
	guint pads;

	for (pads = 0; pads < 3; pads++)
	{
		LrgBrakesSpec        spec;
		LrgBrakesOutput      out;
		g_autoptr(LrgBrakes) brakes = NULL;
		Drive                in = { 0 };
		gdouble              cold, hot;
		guint                i, k;

		(void) lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_FLUID, 2, car_torque);
		spec.pads = (LrgBrakesPads) pads;
		brakes = lrg_brakes_new (&spec, NULL);
		(void) lrg_brakes_set_heat (brakes, 0, 0, 80.0);
		(void) lrg_brakes_set_heat (brakes, 0, 1, 80.0);
		cold = brake_down (brakes, 100.0 / 3.6, 0.0, 0.6, 0.0, TRUE, 0.0);
		for (i = 0; i < 15; i++)
		{
			(void) brake_down (brakes, 120.0 / 3.6, 60.0 / 3.6, 1.0, 3.0, TRUE, 0.0);
			/* back to 120 and there until 45 s are over */
			in.running = TRUE;
			in.outside = 20.0;
			in.speed = 105.0 / 3.6;
			for (k = 0; k < 60 * 39; k++)
				go (brakes, &in, STEP, &out);
		}
		hot = brake_down (brakes, 100.0 / 3.6, 0.0, 0.6, 0.0, TRUE, 0.0);
		g_test_message ("pads %u: front discs %.0f degrees, cold %.1f m, hot %.1f m", pads, out.heat[0], cold, hot);
		/* front discs of cars reach 250 to 450 degrees in this test */
		g_assert_cmpfloat (out.heat[0], >, 220.0);
		g_assert_cmpfloat (out.heat[0], <, 450.0);
		g_assert_cmpfloat (hot, <, 89.0);
		g_assert_cmpfloat (cold / hot, >, 0.6);
	}
}

/* What magazines do: fifteen stops from 100 km/h one after the other, with only the 12 s
 * between them that a car needs to be fast again.  Discs of small cars get to 500 °C and
 * more in it, and road pads need a harder foot each time. */
static void
test_many_stops (void)
{
	gdouble worst[3];
	guint   pads;

	for (pads = 0; pads < 3; pads++)
	{
		LrgBrakesSpec        spec;
		LrgBrakesOutput      out;
		g_autoptr(LrgBrakes) brakes = NULL;
		Drive                in = { 0 };
		gdouble              first = 0.0, last = 0.0;
		guint                i, k;

		(void) lrg_brakes_spec_init (&spec, LRG_BRAKES_KIND_FLUID, 2, car_torque);
		spec.pads = (LrgBrakesPads) pads;
		brakes = lrg_brakes_new (&spec, NULL);
		for (i = 0; i < 15; i++)
		{
			last = brake_down (brakes, 100.0 / 3.6, 0.0, 0.5, 0.0, TRUE, 0.0);
			if (i == 0)
				first = last;
			lrg_brakes_read (brakes, &out);
			in.running = TRUE;
			in.outside = 20.0;
			for (k = 0; k < 60 * 12; k++)
			{
				in.speed = 100.0 / 3.6 * (gdouble) k / 720.0;
				go (brakes, &in, STEP, &out);
			}
		}
		worst[pads] = last / first;
		g_test_message ("pads %u: %.0f degrees, first %.1f m, last %.1f m", pads, out.heat[0], first, last);
		g_assert_cmpfloat (out.heat[0], >, 400.0);
		g_assert_cmpfloat (out.heat[0], <, 750.0);
	}
	g_assert_cmpfloat (worst[LRG_BRAKES_PADS_ROAD], >, 1.15);
	g_assert_cmpfloat (worst[LRG_BRAKES_PADS_ROAD], <, 2.0);
	g_assert_cmpfloat (worst[LRG_BRAKES_PADS_SPORT], <, 1.1);
	g_assert_cmpfloat (worst[LRG_BRAKES_PADS_RACE], <, 1.0);
}

/* Down a pass with the foot on the brake: road pads fade, old fluid boils when the car
 * stands afterwards, and the pedal falls through. */
static void
test_boils (void)
{
	guint old;

	for (old = 0; old < 2; old++)
	{
		g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
		Drive                in = { 0 };
		LrgBrakesOutput      out;
		gdouble              hottest = 0.0, most = 0.0;
		guint                i;

		if (old == 1)
			g_assert_true (lrg_brakes_change_fluid (brakes, LRG_BRAKES_FLUID_DOT_3, 5.0));
		g_assert_cmpfloat (lrg_brakes_get_water (brakes), ==, old == 1 ? 5.0 : 0.0);
		in.brake = 0.12;
		in.running = TRUE;
		in.outside = 25.0;
		in.speed = 14.0;
		/* 1200 kg down 12 % at 14 m/s: 19.8 kW */
		for (i = 0; i < 4; i++)
		{
			in.spin[i] = in.speed / RADIUS;
			in.torque[i] = 19800.0 * (i < 2 ? 0.34375 : 0.15625) / in.spin[i];
		}
		for (i = 0; i < 60 * 900; i++)
			go (brakes, &in, STEP, &out);
		g_assert_cmpfloat (out.heat[0], >, 350.0);
		g_assert_cmpfloat (out.heat[0], <, 700.0);
		g_assert_cmpfloat (out.share[0], <, 0.9);
		g_test_message ("disc %.0f, glow %.2f, fluid %.0f", out.heat[0], out.glow[0], lrg_brakes_get_fluid_heat (brakes, 0, 0));
		/* and now it stands in the sun */
		memset (&in, 0, sizeof in);
		in.running = TRUE;
		in.outside = 25.0;
		for (i = 0; i < 60 * 600; i++)
		{
			go (brakes, &in, STEP, &out);
			hottest = MAX (hottest, lrg_brakes_get_fluid_heat (brakes, 0, 0));
			most = MAX (most, lrg_brakes_get_air (brakes, 2));
			if (old == 1 && most >= 7.0)
				break;
		}
		g_test_message ("fluid up to %.0f degrees, %.1f cm3 of vapour", hottest, most);
		if (old == 0)
		{
			g_assert_cmpfloat (most, ==, 0.0);
			continue;
		}
		g_assert_cmpfloat (hottest, >, lrg_brakes_get_boiling_point (LRG_BRAKES_FLUID_DOT_3, 5.0));
		g_assert_cmpfloat (most, >, 5.0);
		press (brakes, 0.0, TRUE, 1.0, &out);
		press (brakes, 1.0, TRUE, 0.4, &out);
		g_test_message ("the pedal goes to %.2f and gives %.0f kPa", out.travel, out.pressure[0] * 1e-3);
		g_assert_cmpfloat (out.pressure[0], <, 4e6);
		/* when it is cold again the pedal is hard again */
		press (brakes, 0.0, TRUE, 3600.0, &out);
		g_assert_cmpfloat (lrg_brakes_get_air (brakes, 2), <, 0.01);
	}
}

static void
test_glows (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
	LrgBrakesOutput      out;
	gdouble              was;
	guint                i;

	g_assert_true (lrg_brakes_set_heat (brakes, 0, 1, 800.0));
	lrg_brakes_read (brakes, &out);
	g_assert_cmpfloat (out.glow[1], >, 0.6);
	g_assert_cmpfloat (out.glow[0], ==, 0.0);
	g_assert_cmpfloat (out.share[1], <, 0.4);
	/* it gets cold, and never colder than the air */
	was = out.heat[1];
	for (i = 0; i < 40; i++)
	{
		press (brakes, 0.0, TRUE, 60.0, &out);
		g_assert_cmpfloat (out.heat[1], <=, was);
		was = out.heat[1];
	}
	g_assert_cmpfloat (was, >=, 20.0);
	g_assert_cmpfloat (was, <, 120.0);
	g_assert_false (lrg_brakes_set_wheel (brakes, 2, 0, 100.0, 1.0));
	g_assert_true (lrg_brakes_set_wheel (brakes, 1, 1, NAN, 1.0));
	g_assert_false (lrg_brakes_set_heat (brakes, 2, 0, 100.0));
	g_assert_false (lrg_brakes_set_heat (brakes, 0, 2, 100.0));
	g_assert_false (lrg_brakes_set_heat (brakes, 0, 0, NAN));
	g_assert_cmpfloat (lrg_brakes_get_fluid_heat (brakes, 5, 0), ==, 0.0);
}

static void
test_parts (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
	Drive                in = { 0 };
	LrgBrakesOutput      out;
	guint                i;

	g_assert_cmpuint (lrg_brakes_get_parts (brakes), ==, LRG_BRAKES_PART_LINES | LRG_BRAKES_PART_HEAT);
	/* heat alone: at once what the pedal asks, less what fades */
	lrg_brakes_set_parts (brakes, LRG_BRAKES_PART_HEAT);
	g_assert_false (lrg_brakes_set_leak (brakes, 2, 5.0));
	g_assert_false (lrg_brakes_set_air (brakes, 2, 5.0));
	g_assert_false (lrg_brakes_bleed (brakes, -1));
	g_assert_false (lrg_brakes_change_fluid (brakes, LRG_BRAKES_FLUID_DOT_3, 1.0));
	g_assert_cmpfloat (lrg_brakes_refill (brakes, 1.0), ==, 0.0);
	g_assert_true (lrg_brakes_set_heat (brakes, 0, 0, 500.0));
	in.brake = 0.7;
	in.outside = 20.0;
	go (brakes, &in, STEP, &out);
	g_assert_cmpfloat (out.brake, ==, 0.7);
	g_assert_cmpfloat_with_epsilon (out.share[0], 0.6, 0.01);
	g_assert_cmpfloat (out.share[1], >, 0.9);
	/* the lines alone: nothing gets hot */
	lrg_brakes_set_parts (brakes, LRG_BRAKES_PART_LINES);
	g_assert_false (lrg_brakes_set_heat (brakes, 0, 0, 500.0));
	for (i = 0; i < 4; i++)
	{
		in.torque[i] = 2000.0;
		in.spin[i] = 100.0;
	}
	for (i = 0; i < 600; i++)
		go (brakes, &in, STEP, &out);
	g_assert_cmpfloat (out.hottest, ==, 20.0);
	g_assert_cmpfloat (out.share[0], >, 0.98);
	g_assert_cmpfloat_with_epsilon (out.brake, 0.7, 0.03);
	/* no numbers count as none, and no time changes nothing */
	in.brake = NAN;
	in.torque[0] = INFINITY;
	in.spin[1] = NAN;
	in.speed = NAN;
	in.outside = NAN;
	lrg_brakes_set_parts (brakes, LRG_BRAKES_PART_LINES | LRG_BRAKES_PART_HEAT);
	for (i = 0; i < 60; i++)
		go (brakes, &in, STEP, &out);
	g_assert_true (isfinite (out.hottest) && isfinite (out.brake));
	go (brakes, &in, 0.0, &out);
	go (brakes, &in, NAN, &out);
	g_assert_true (isfinite (out.hottest));
}

/* ==========================================================================
 * Air
 * ========================================================================== */

static void
test_truck (void)
{
	g_autoptr(LrgBrakes) brakes = new_truck ();
	Drive                in = { 0 };
	LrgBrakesOutput      out;
	gdouble              seconds, was;
	guint                i;

	/* 125 psi, and the springs are held back */
	in.outside = 20.0;
	go (brakes, &in, STEP, &out);
	g_assert_cmpfloat_with_epsilon (out.air, 861845.0, 1.0);
	g_assert_cmpfloat (out.hand_brake, ==, 0.0);
	g_assert_false (out.low_air);

	/* FMVSS 121 S5.3.3: 60 psi in the chambers after 0.45 s from 100 in the tanks */
	g_assert_true (lrg_brakes_set_tank (brakes, 0, 689476.0));
	g_assert_true (lrg_brakes_set_tank (brakes, 1, 689476.0));
	in.brake = 1.0;
	for (seconds = 0.0; seconds < 0.45 - 1e-9; seconds += 1.0 / 240.0)
		go (brakes, &in, 1.0 / 240.0, &out);
	g_assert_cmpfloat (out.brake, >, 0.6);
	g_assert_cmpfloat (out.brake, <, 0.9);
	for (i = 0; i < 480; i++)
		go (brakes, &in, 1.0 / 240.0, &out);
	was = out.brake;
	/* S5.3.4: from 95 psi to 5 within 0.55 s */
	in.brake = 0.0;
	for (seconds = 0.0; seconds < 0.55 - 1e-9; seconds += 1.0 / 240.0)
		go (brakes, &in, 1.0 / 240.0, &out);
	g_assert_cmpfloat (out.brake, <, 5.0 / 95.0 * was + 0.01);

	/* by hand: tanks of twelve times the chambers lose a twelfth of the pressure of the
	 * chambers each time; the front circuit has two of 67 for its 6 x 490 cubic inches */
	for (i = 0; i < 300; i++)
		go (brakes, &in, STEP, &out);
	g_assert_true (lrg_brakes_set_tank (brakes, 0, 689476.0));
	g_assert_true (lrg_brakes_set_tank (brakes, 1, 689476.0));
	in.brake = 1.0;
	for (i = 0; i < 180; i++)
		go (brakes, &in, STEP, &out);
	/* the rear one: 4 x 89 of 2940: 1 / (1 + 0.121) */
	g_assert_cmpfloat_with_epsilon (out.air, 689476.0 / (1.0 + 4.0 * 89.0 / 2940.0), 3000.0);
	in.brake = 0.0;

	/* pumping without the engine: the lamp, then the springs */
	for (i = 0; i < 40 && !out.low_air; i++)
	{
		press (brakes, 1.0, FALSE, 1.0, &out);
		press (brakes, 0.0, FALSE, 1.0, &out);
	}
	g_assert_cmpuint (i, >, 2);
	g_assert_cmpuint (i, <, 12);
	for (i = 0; i < 60; i++)
	{
		press (brakes, 1.0, FALSE, 1.0, &out);
		press (brakes, 0.0, FALSE, 1.0, &out);
	}
	press (brakes, 0.0, FALSE, 2.0, &out);
	g_assert_cmpfloat (out.hand_brake, >, 0.95);
	press (brakes, 1.0, FALSE, 1.0, &out);
	g_assert_cmpfloat (out.brake, <, 0.2);

	/* the engine fills them again: S5.1.1, 85 to 100 psi within 25 s */
	g_assert_true (lrg_brakes_set_tank (brakes, 0, 586055.0));
	g_assert_true (lrg_brakes_set_tank (brakes, 1, 586055.0));
	in.brake = 0.0;
	in.running = TRUE;
	in.rpm = 2000.0;
	for (seconds = 0.0; seconds < 60.0; seconds += STEP)
	{
		go (brakes, &in, STEP, &out);
		if (out.air >= 689476.0)
			break;
	}
	g_assert_cmpfloat_with_epsilon (seconds, 25.0, 0.5);
	for (i = 0; i < 60 * 120; i++)
		go (brakes, &in, STEP, &out);
	g_assert_cmpfloat (out.air, >=, 861845.0);
	g_assert_cmpfloat (out.air, <, 870000.0);
	g_assert_cmpfloat (out.hand_brake, ==, 0.0);

	/* the lever */
	in.hand_brake = 1.0;
	for (i = 0; i < 60; i++)
		go (brakes, &in, STEP, &out);
	g_assert_cmpfloat (out.hand_brake, ==, 1.0);
	g_assert_false (lrg_brakes_set_tank (brakes, 2, 1e5));
	g_assert_false (lrg_brakes_set_tank (brakes, 0, 1e9));
	g_assert_false (lrg_brakes_set_air (brakes, 2, 1.0));
	{
		g_autoptr(LrgBrakes) car = new_car (LRG_BRAKES_SPLIT_AXLES);

		g_assert_false (lrg_brakes_set_tank (car, 0, 1e5));
	}
}

/* A hole in a tank: as long as the air has the speed of sound in it, the pressure falls as
 * exp (-t / T) with T = V / (0.8 x 198.6 m/s x A). */
static void
test_truck_leaks (void)
{
	g_autoptr(LrgBrakes) brakes = new_truck ();
	LrgBrakesSpec        spec;
	LrgBrakesOutput      out;
	gdouble              hand;

	lrg_brakes_get_spec (brakes, &spec);
	g_assert_true (lrg_brakes_set_leak (brakes, 1, 10.0));
	press (brakes, 0.0, FALSE, 20.0, &out);
	hand = (861845.0 + 101325.0) * exp (-20.0 * 0.8 * 198.6 * 10e-6 / spec.tank) - 101325.0;
	g_test_message ("%.0f kPa, by hand %.0f", out.air * 1e-3, hand * 1e-3);
	g_assert_cmpfloat_with_epsilon (out.air, hand, 0.005 * hand);
	/* the other tank has its air still, and holds the springs back */
	press (brakes, 1.0, FALSE, 1.0, &out);
	g_assert_cmpfloat (out.pressure[0], >, 6e5);
	press (brakes, 0.0, FALSE, 120.0, &out);
	g_assert_true (out.low_air);
	g_assert_cmpfloat (out.hand_brake, ==, 0.0);
	/* and a hose that is torn off at a wheel takes its brake */
	lrg_brakes_repair (brakes);
	g_assert_true (lrg_brakes_set_leak (brakes, 5, 100.0));
	press (brakes, 1.0, TRUE, 1.0, &out);
	g_assert_cmpfloat (out.share[3], <, 0.35);
	g_assert_cmpfloat (out.share[2], >, 0.9);
	g_assert_cmpfloat (lrg_brakes_get_lost (brakes, 5), ==, 0.0);
	g_assert_true (lrg_brakes_replace_line (brakes, 5));
	press (brakes, 1.0, TRUE, 1.0, &out);
	g_assert_cmpfloat (out.share[3], >, 0.9);
	g_assert_false (lrg_brakes_replace_line (brakes, 99));
}

static void
test_lines (void)
{
	g_autoptr(LrgBrakes) brakes = new_truck ();
	static const gchar  *names[] = { "circuit-1", "circuit-2", "front-left", "front-right", "axle-2-left", "axle-2-right", "rear-left", "rear-right" };
	gdouble              place[3];
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autofree gchar *name = lrg_brakes_get_line_name (brakes, i);

		g_assert_cmpstr (name, ==, names[i]);
		g_assert_cmpint (lrg_brakes_find_line (brakes, names[i]), ==, (gint) i);
		g_assert_true (lrg_brakes_get_line_place (brakes, i, place));
	}
	g_assert_null (lrg_brakes_get_line_name (brakes, i));
	g_assert_false (lrg_brakes_get_line_place (brakes, i, place));
	g_assert_cmpint (lrg_brakes_find_line (brakes, "middle-left"), ==, -1);
}

/* ==========================================================================
 * Saving, and anything at all
 * ========================================================================== */

static GBytes *
save (LrgBrakes *brakes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (brakes), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgBrakes  *brakes,
      GBytes     *state,
      GError    **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (brakes), buffer, error);
}

/* Someone who does all kinds of things to brakes; what comes out has to be possible. */
static void
play (LrgBrakes *brakes,
      GRand     *dice,
      guint      steps)
{
	Drive           in = { 0 };
	LrgBrakesOutput out;
	LrgBrakesSpec   spec;
	guint           i, k;

	lrg_brakes_get_spec (brakes, &spec);
	in.running = TRUE;
	in.rpm = 1500.0;
	for (i = 0; i < steps; i++)
	{
		const guint n = 2 + 2 * spec.n_axles;

		if (i % 20 == 0)
		{
			in.brake = g_rand_boolean (dice) ? g_rand_double (dice) : 0.0;
			in.hand_brake = g_rand_int_range (dice, 0, 5) == 0 ? 1.0 : 0.0;
			in.speed = g_rand_double_range (dice, 0.0, 60.0);
			in.running = g_rand_int_range (dice, 0, 4) != 0;
			in.outside = g_rand_double_range (dice, -30.0, 45.0);
			for (k = 0; k < 2 * spec.n_axles; k++)
				in.spin[k] = in.speed / RADIUS;
		}
		switch (g_rand_int_range (dice, 0, 150))
		{
		case 0: (void) lrg_brakes_set_leak (brakes, (guint) g_rand_int_range (dice, 0, (gint32) n), g_rand_double_range (dice, 0.0, 10.0)); break;
		case 1: (void) lrg_brakes_set_leak (brakes, (guint) g_rand_int_range (dice, 0, (gint32) n), 0.0); break;
		case 2: (void) lrg_brakes_set_air (brakes, (guint) g_rand_int_range (dice, 0, (gint32) n), g_rand_double_range (dice, 0.0, 60.0)); break;
		case 3: (void) lrg_brakes_bleed (brakes, g_rand_int_range (dice, -1, (gint32) n)); break;
		case 4: (void) lrg_brakes_refill (brakes, g_rand_double_range (dice, 0.0, 0.3)); break;
		case 5: (void) lrg_brakes_set_heat (brakes, (guint) g_rand_int_range (dice, 0, (gint32) spec.n_axles), 0, g_rand_double_range (dice, 0.0, 1200.0)); break;
		case 6: (void) lrg_brakes_replace_line (brakes, (guint) g_rand_int_range (dice, 0, (gint32) n)); break;
		case 7: (void) lrg_brakes_change_fluid (brakes, LRG_BRAKES_FLUID_DOT_3, g_rand_double_range (dice, 0.0, 10.0)); break;
		default: break;
		}
		go (brakes, &in, i % 3 == 0 ? 0.1 : i % 3 == 1 ? 1.0 / 60.0 : 1.0 / 240.0, &out);
		g_assert_true (out.brake >= 0.0 && out.brake <= 1.0 && out.travel >= 0.0 && out.travel <= 1.0 && out.fluid >= 0.0 && out.fluid <= 1.0);
		g_assert_true (out.hand_brake >= 0.0 && out.hand_brake <= 1.0 && out.air >= 0.0 && out.vacuum >= 0.0 && out.vacuum <= 1.0);
		for (k = 0; k < 2; k++)
			g_assert_true (out.pressure[k] >= 0.0 && out.pressure[k] < 1.6e7);
		for (k = 0; k < 2 * spec.n_axles; k++)
		{
			g_assert_true (out.share[k] >= 0.0 && out.share[k] <= 1.0 && out.heat[k] >= -60.0 && out.heat[k] <= 1500.0);
			in.torque[k] = out.brake * out.share[k] * spec.torque[k / 2];
		}
	}
}

static void
test_anything (void)
{
	guint seed;

	for (seed = 0; seed < 24; seed++)
	{
		g_autoptr(GRand)     dice = g_rand_new_with_seed (seed);
		g_autoptr(LrgBrakes) brakes = seed % 3 == 2 ? new_truck () : new_car ((LrgBrakesSplit) (seed % 3));

		play (brakes, dice, 1500);
	}
}

/* Steps of 1/240 and of 1/15 s tell the same story. */
static void
test_steps (void)
{
	const gdouble   lengths[] = { 1.0 / 240.0, 1.0 / 60.0, 1.0 / 15.0 };
	LrgBrakesOutput outs[3];
	guint           i, k;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_AXLES);
		Drive                in = { 0 };

		in.running = TRUE;
		in.outside = 20.0;
		in.speed = 20.0;
		(void) lrg_brakes_set_leak (brakes, 4, 0.05);
		for (k = 0; k < 4; k++)
		{
			in.torque[k] = 500.0;
			in.spin[k] = 60.0;
		}
		for (k = 0; k < (guint) (30.0 / lengths[i] + 0.5); k++)
		{
			in.brake = (guint) ((gdouble) k * lengths[i] + 1e-9) % 4 < 2 ? 0.5 : 0.0;
			go (brakes, &in, lengths[i], &outs[i]);
		}
	}
	for (i = 0; i < 2; i++)
	{
		g_assert_cmpfloat_with_epsilon (outs[i].heat[0], outs[2].heat[0], 1.0);
		g_assert_cmpfloat_with_epsilon (outs[i].fluid, outs[2].fluid, 0.03);
	}
}

static void
test_saves (void)
{
	guint kind;

	for (kind = 0; kind < 6; kind++)
	{
		g_autoptr(GRand)     dice = g_rand_new_with_seed (kind);
		g_autoptr(GRand)     same = NULL;
		g_autoptr(LrgBrakes) brakes = kind % 3 == 2 ? new_truck () : new_car ((LrgBrakesSplit) (kind % 3));
		g_autoptr(LrgBrakes) other = kind % 3 == 2 ? new_truck () : new_car ((LrgBrakesSplit) (kind % 3));
		g_autoptr(GBytes)    middle = NULL;
		g_autoptr(GBytes)    first = NULL;
		g_autoptr(GBytes)    again = NULL;
		g_autoptr(GBytes)    at_once = NULL;
		g_autoptr(GError)    error = NULL;
		LrgBrakesOutput      a, b;

		if (kind >= 3)
			lrg_brakes_set_parts (brakes, kind == 3 ? LRG_BRAKES_PART_HEAT : LRG_BRAKES_PART_LINES);
		lrg_brakes_set_parts (other, lrg_brakes_get_parts (brakes));
		play (brakes, dice, 400);
		middle = save (brakes);
		lrg_brakes_read (brakes, &a);
		same = g_rand_copy (dice);
		play (brakes, dice, 400);
		first = save (brakes);
		g_assert_true (load (other, middle, &error));
		g_assert_no_error (error);
		at_once = save (other);
		g_assert_true (g_bytes_equal (at_once, middle));
		lrg_brakes_read (other, &b);
		g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
		play (other, same, 400);
		again = save (other);
		g_assert_true (g_bytes_equal (first, again));
	}
	/* other brakes */
	{
		g_autoptr(LrgBrakes) car = new_car (LRG_BRAKES_SPLIT_AXLES);
		g_autoptr(LrgBrakes) truck = new_truck ();
		g_autoptr(GBytes)    of_car = save (car);
		g_autoptr(GBytes)    of_heat = NULL;
		g_autoptr(GError)    error = NULL;
		LrgBrakesOutput      out;

		g_assert_false (load (truck, of_car, &error));
		g_assert_error (error, LRG_BRAKES_ERROR, LRG_BRAKES_ERROR_STATE);
		/* lines that the save knows nothing of are new, and heat that nobody wants is gone */
		(void) lrg_brakes_set_heat (car, 0, 0, 300.0);
		lrg_brakes_set_parts (car, LRG_BRAKES_PART_HEAT);
		of_heat = save (car);
		lrg_brakes_set_parts (car, LRG_BRAKES_PART_LINES);
		(void) lrg_brakes_set_leak (car, 0, 5.0);
		g_assert_true (load (car, of_heat, NULL));
		g_assert_cmpfloat (lrg_brakes_get_leak (car, 0), ==, 0.0);
		press (car, 1.0, TRUE, 1.0, &out);
		g_assert_cmpfloat (out.brake, >, 0.95);
		g_assert_cmpfloat (out.hottest, ==, 20.0);
	}
}

static void
test_damaged (void)
{
	g_autoptr(LrgBrakes) brakes = new_car (LRG_BRAKES_SPLIT_DIAGONAL);
	g_autoptr(GRand)     dice = g_rand_new_with_seed (135);
	g_autoptr(GBytes)    state = NULL;
	const guint8        *data;
	gsize                size;
	guint                i, refused = 0;

	(void) lrg_brakes_set_leak (brakes, 3, 1.0);
	play (brakes, dice, 60);
	state = save (brakes);
	data = g_bytes_get_data (state, &size);
	for (i = 0; i < 1500; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GBytes)  before = save (brakes);
		g_autoptr(GBytes)  after = NULL;
		g_autoptr(GError)  error = NULL;

		bad[g_rand_int_range (dice, 0, (gint32) size)] ^= (guint8) (1u << g_rand_int_range (dice, 0, 8));
		piece = g_bytes_new (bad, i % 4 == 0 ? (gsize) g_rand_int_range (dice, 0, (gint32) size) : size);
		if (load (brakes, piece, &error))
		{
			play (brakes, dice, 3);
			continue;
		}
		g_assert_nonnull (error);
		refused++;
		after = save (brakes);
		g_assert_true (g_bytes_equal (before, after));
	}
	g_assert_cmpuint (refused, >, 400);
	g_assert_true (load (brakes, state, NULL));
}

/* ==========================================================================
 * The list of leaks
 * ========================================================================== */

static void
test_leak_list (void)
{
	g_autoptr(LrgCarLeaks) list = lrg_car_leaks_new ();
	g_autoptr(GObject)     thing = g_object_new (G_TYPE_OBJECT, NULL);
	const gdouble          place[3] = { 1.0, 0.3, -0.5 };
	const gdouble          nowhere[3] = { 1.0, NAN, 0.0 };
	LrgCarLeak             leak;
	guint                  i;

	g_assert_null (lrg_car_leaks_peek (thing));
	g_assert_nonnull (lrg_car_leaks_ensure (thing));
	g_assert_true (lrg_car_leaks_ensure (thing) == lrg_car_leaks_peek (thing));

	g_assert_true (lrg_car_leaks_set (list, "brakes/front-left", "brake-fluid", place, 0.01));
	g_assert_true (lrg_car_leaks_set (list, "cooling/radiator", "coolant", place, 0.02));
	g_assert_true (lrg_car_leaks_set (list, "brakes/front-left", "brake-fluid", place, 0.03));
	g_assert_cmpuint (lrg_car_leaks_get_count (list), ==, 2);
	g_assert_true (lrg_car_leaks_get (list, 0, &leak));
	g_assert_cmpstr (leak.name, ==, "brakes/front-left");
	g_assert_cmpstr (leak.liquid, ==, "brake-fluid");
	g_assert_cmpfloat (leak.rate, ==, 0.03);
	g_assert_cmpfloat (leak.place[2], ==, -0.5);
	g_assert_false (lrg_car_leaks_get (list, 2, &leak));
	g_assert_false (lrg_car_leaks_set (list, "x", "water", place, -1.0));
	g_assert_false (lrg_car_leaks_set (list, "x", "water", place, NAN));
	g_assert_false (lrg_car_leaks_set (list, "x", "water", nowhere, 1.0));
	g_assert_true (lrg_car_leaks_set (list, "x", "water", place, 0.0));
	lrg_car_leaks_forget (list, "brakes/");
	g_assert_cmpuint (lrg_car_leaks_get_count (list), ==, 1);
	for (i = 0; i < LRG_CAR_LEAKS_MOST - 1; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("oil/%u", i);

		g_assert_true (lrg_car_leaks_set (list, name, "engine-oil", place, 1.0));
	}
	g_assert_false (lrg_car_leaks_set (list, "oil/more", "engine-oil", place, 1.0));
	g_assert_true (lrg_car_leaks_set (list, "oil/3", "engine-oil", place, 0.0));
	g_assert_cmpuint (lrg_car_leaks_get_count (list), ==, LRG_CAR_LEAKS_MOST - 1);
	lrg_car_leaks_forget (list, "");
	g_assert_cmpuint (lrg_car_leaks_get_count (list), ==, 0);
}

/* ==========================================================================
 * In a car
 * ========================================================================== */

/* m from @speed to a stand */
static gdouble
stop_car (TestCar *car,
          gfloat   speed)
{
	LrgCarReading now;
	gdouble       way = 0.0;
	guint         i;

	g_object_set (car->is, "throttle", 1.0f, "brake", 0.0f, NULL);
	for (i = 0; i < 60 * 60; i++)
	{
		test_car_play (car, 1);
		test_car_read (car, &now);
		if (now.motor.speed >= speed)
			break;
	}
	g_assert_cmpfloat (now.motor.speed, >=, speed);
	g_object_set (car->is, "throttle", 0.0f, "brake", 1.0f, NULL);
	for (i = 0; i < 60 * 30; i++)
	{
		test_car_play (car, 1);
		test_car_read (car, &now);
		if (now.motor.speed < 0.3)
			break;
		way += now.motor.speed * TEST_CAR_STEP;
	}
	return way;
}

static void
test_in_a_car (void)
{
	TestCar       car;
	LrgCarReading now;
	LrgBrakes    *brakes;
	LrgCarLeaks  *leaks;
	gdouble       plain, well, cut;

	test_car_open (&car, NULL, NULL);
	plain = stop_car (&car, 22.0f);
	test_car_close (&car);

	test_car_open (&car, NULL, "brake-fluid, brake-heat");
	test_car_play (&car, 1);
	brakes = LRG_BRAKES (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_BRAKE_FLUID));
	g_assert_true (LRG_IS_BRAKES (brakes));
	g_assert_true (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_BRAKE_HEAT) == G_OBJECT (brakes));
	well = stop_car (&car, 22.0f);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.brake_heat, >, 30.0);
	g_assert_cmpfloat_with_epsilon (now.brake_pressure[0], 8000.0, 250.0);
	g_assert_cmpfloat (now.brake_fluid, >, 0.9);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_BRAKES, ==, 0);

	leaks = lrg_car_leaks_ensure (G_OBJECT (car.entity));
	g_assert_true (lrg_brakes_set_leak (brakes, 0, 7.0));
	cut = stop_car (&car, 22.0f);
	test_car_read (&car, &now);
	g_test_message ("from 22 m/s: %.1f m without the system, %.1f m with, %.1f m with one circuit", plain, well, cut);
	g_assert_cmpfloat (well, >, plain);
	g_assert_cmpfloat (well, <, plain + 8.0);
	g_assert_cmpfloat (cut, >, well + 5.0);
	/* the 168 m of FMVSS 135 S7.10 at this speed: 0.10 V + 0.0158 V2 with V in km/h */
	g_assert_cmpfloat (cut, <, 0.10 * 79.2 + 0.0158 * 79.2 * 79.2);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_BRAKES, !=, 0);
	/* it runs out there while there is something to press */
	g_assert_true (lrg_brakes_replace_line (brakes, 0));
	g_assert_true (lrg_brakes_set_leak (brakes, 0, 0.05));
	test_car_play (&car, 10);
	g_assert_cmpuint (lrg_car_leaks_get_count (leaks), ==, 1);

	/* the hand brake is a cable */
	g_assert_true (lrg_brakes_set_leak (brakes, 1, 7.0));
	g_object_set (car.is, "hand-brake", 1.0f, "brake", 0.0f, NULL);
	test_car_play (&car, 5);
	{
		LrgMotorWheel wheel;

		g_assert_true (lrg_motor_vehicle_get_wheel (car.vehicle, 1, 0, &wheel));
		g_assert_cmpfloat (wheel.brake, >, 500.0);
	}
	g_object_set (car.is, "hand-brake", 0.0f, NULL);

	/* off again: the pedal has all wheels, and nothing drips */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_BRAKE_FLUID, LRG_SUBSTANCE_SWITCH_OFF);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_BRAKE_HEAT, LRG_SUBSTANCE_SWITCH_OFF);
	g_assert_cmpfloat_with_epsilon (stop_car (&car, 22.0f), plain, 1.0);
	g_assert_null (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_BRAKE_FLUID));
	g_assert_cmpuint (lrg_car_leaks_get_count (leaks), ==, 0);
	test_car_close (&car);
}

static void
test_files (void)
{
	static const gchar *const wrong[][2] = {
		{ "brakes: {drums: 4}\n", "/brakes/drums" },
		{ "brakes: 7\n", "/brakes" },
		{ "brakes: {kind: string}\n", "/brakes/kind" },
		{ "brakes: {pads: wood}\n", "/brakes/pads" },
		{ "brakes: {water: 40}\n", "/brakes/water" },
		{ "brakes: {disc_mass: [1, 2, 3]}\n", "/brakes/disc_mass" },
		{ "brakes: {disc_radius: [1, 9]}\n", "/brakes/disc_radius" },
		{ "brakes: {kind: air, cut_in: 900, cut_out: 300}\n", "/brakes" }
	};
	TestCar       car;
	LrgBrakesSpec spec;
	guint         i;

	test_car_open (&car,
	               "brakes:\n"
	               "  split: axles\n"
	               "  pads: sport\n"
	               "  fluid: dot-5-1\n"
	               "  pressure: 9000\n"
	               "  reservoir: 0.4\n"
	               "  water: 1.5\n"
	               "  disc_mass: [8, 5]\n"
	               "  vented: [1, 1]\n",
	               "brake-fluid");
	test_car_play (&car, 1);
	lrg_brakes_get_spec (LRG_BRAKES (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_BRAKE_FLUID)), &spec);
	g_assert_cmpint (spec.split, ==, LRG_BRAKES_SPLIT_AXLES);
	g_assert_cmpint (spec.pads, ==, LRG_BRAKES_PADS_SPORT);
	g_assert_cmpint (spec.fluid, ==, LRG_BRAKES_FLUID_DOT_5_1);
	g_assert_cmpfloat_with_epsilon (spec.pressure, 9e6, 1e-3);
	g_assert_cmpfloat_with_epsilon (spec.reservoir, 4e-4, 1e-12);
	g_assert_cmpfloat (spec.water, ==, 1.5);
	g_assert_cmpfloat (spec.disc_mass[1], ==, 5.0);
	g_assert_true (spec.vented[1]);
	g_assert_cmpfloat (spec.along[0], ==, 1.3);
	test_car_close (&car);

	/* a car that pulls in front has its circuits across */
	test_car_open (&car, NULL, "brake-fluid");
	test_car_play (&car, 1);
	lrg_brakes_get_spec (LRG_BRAKES (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_BRAKE_FLUID)), &spec);
	g_assert_cmpint (spec.split, ==, LRG_BRAKES_SPLIT_DIAGONAL);
	g_assert_cmpint (spec.kind, ==, LRG_BRAKES_KIND_FLUID);
	test_car_close (&car);

	/* air in a car, because its file says so */
	test_car_open (&car, "brakes: {kind: air}\n", "brake-fluid");
	{
		LrgCarReading now;

		test_car_play (&car, 60);
		test_car_read (&car, &now);
		g_assert_cmpfloat (now.brake_air, >, 800.0);
		g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_AIR, ==, 0);
	}
	test_car_close (&car);

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autofree gchar             *text = g_strdup_printf ("mass: 900\ncenter: [0, 0.5, 0]\n%saxles: [{along: 1, driven: true}, {along: -1}]\n", wrong[i][0]);
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);

		g_assert_null (def);
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
		g_assert_nonnull (strstr (error->message, wrong[i][1]));
	}
}

/* what a step takes, for docs/modules/automotive/brakes.org */
static void
test_cost (void)
{
	const guint parts[] = { LRG_BRAKES_PART_LINES, LRG_BRAKES_PART_HEAT, LRG_BRAKES_PART_LINES | LRG_BRAKES_PART_HEAT };
	guint       kind, i;

	if (!g_test_perf ())
	{
		g_test_skip ("only with -m perf");
		return;
	}
	for (kind = 0; kind < 3; kind++)
		for (i = 0; i < 6; i++)
		{
			g_autoptr(LrgBrakes) brakes = kind == 1 ? new_truck () : new_car (LRG_BRAKES_SPLIT_AXLES);
			LrgBrakesOutput      out;
			gint64               start;

			lrg_brakes_set_parts (brakes, (LrgBrakesParts) parts[i % 3]);
			if (kind == 2)
				(void) lrg_brakes_set_leak (brakes, 2, 0.01);
			press (brakes, i < 3 ? 0.0 : 0.5, TRUE, 5.0, &out);
			start = g_get_monotonic_time ();
			press (brakes, i < 3 ? 0.0 : 0.5, TRUE, 200.0, &out);
			g_test_message ("%s, parts %u, pedal %s: %.2f us a step", kind == 0 ? "car" : kind == 1 ? "truck" : "car that drips", parts[i % 3], i < 3 ? "up" : "down",
			                (gdouble) (g_get_monotonic_time () - start) / 12000.0);
		}
}

/* What runs out makes a puddle where it falls, larger with every drop, and a trail when the
 * car drives. */
static void
test_puddles (void)
{
	TestCar               car;
	LrgCarLeaksComponent *puddles;
	LrgCarLeaks          *leaks;
	LrgBrakes            *brakes;
	const gchar          *liquid;
	const gdouble         sump[3] = { 1.0, 0.2, 0.0 };
	const gdouble         bad[3] = { 1.0, 0.2, 0.5 };
	gfloat                at[3], radius, wider;
	gdouble               litres, more, still;
	guint                 most;

	test_car_open (&car, NULL, "brake-fluid");
	puddles = lrg_car_leaks_component_new ();
	lrg_entity3d_add_component (car.entity, LRG_COMPONENT (puddles));
	/* or it creeps, as automatics do */
	g_object_set (car.is, "brake", 1.0f, NULL);
	test_car_play (&car, 2);
	leaks = lrg_car_leaks_peek (G_OBJECT (car.entity));
	g_assert_nonnull (leaks);
	g_assert_cmpuint (lrg_car_leaks_component_get_n_puddles (puddles), ==, 0);

	g_assert_true (lrg_car_leaks_set (leaks, "oil/sump", "engine-oil", sump, 0.001));
	g_assert_true (lrg_car_leaks_set (leaks, "test/none", "no-such-liquid", bad, 0.001));
	test_car_play (&car, 600);
	g_assert_cmpuint (lrg_car_leaks_component_get_n_puddles (puddles), ==, 1);
	g_assert_true (lrg_car_leaks_component_get_puddle (puddles, 0, &liquid, at, &radius, &litres));
	g_assert_cmpstr (liquid, ==, "engine-oil");
	g_assert_cmpfloat (at[1], <, 0.05);
	g_assert_cmpfloat (at[1], >, -0.05);
	g_test_message ("%.4f l of oil, %.3f m", litres, (gdouble) radius);
	test_car_play (&car, 600);
	g_assert_true (lrg_car_leaks_component_get_puddle (puddles, 0, NULL, NULL, &wider, &more));
	g_assert_cmpfloat_with_epsilon (more / litres, 2.0, 0.03);
	g_assert_cmpfloat (wider, >, radius * 1.3f);
	g_assert_false (lrg_car_leaks_component_get_puddle (puddles, 1, NULL, NULL, NULL, NULL));

	/* a trail, and no more of it than there may be */
	g_object_set (puddles, "max-puddles", 20, "strength", 0.5f, NULL);
	g_object_get (puddles, "max-puddles", &most, NULL);
	g_assert_cmpuint (most, ==, 20);
	lrg_car_leaks_set (leaks, "oil/sump", "engine-oil", sump, 0.005);
	(void) stop_car (&car, 15.0f);
	g_assert_cmpuint (lrg_car_leaks_component_get_n_puddles (puddles), ==, 20);
	/* what lay under the car before it drove off is still there */
	g_assert_true (lrg_car_leaks_component_get_puddle (puddles, 0, NULL, NULL, NULL, &still));
	g_assert_cmpfloat (still, >=, more);
	lrg_car_leaks_component_clear (puddles);
	g_assert_cmpuint (lrg_car_leaks_component_get_n_puddles (puddles), ==, 0);

	/* and what the brakes report */
	lrg_car_leaks_forget (leaks, "");
	brakes = LRG_BRAKES (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_BRAKE_FLUID));
	g_assert_true (lrg_brakes_set_leak (brakes, 2, 1.0));
	g_object_set (car.is, "brake", 1.0f, NULL);
	test_car_play (&car, 120);
	g_assert_cmpuint (lrg_car_leaks_component_get_n_puddles (puddles), >, 0);
	g_assert_true (lrg_car_leaks_component_get_puddle (puddles, 0, &liquid, NULL, NULL, NULL));
	g_assert_cmpstr (liquid, ==, "brake-fluid");
	g_object_unref (puddles);
	test_car_close (&car);
}

/* Fuel on the ground burns when it is asked to, there is a fire and that is near; it lights
 * what is beside it, and is gone when all of it has burned. */
static void
test_fuel_burns (void)
{
	static const struct { gboolean burns, fire; const gchar *liquid; gboolean lights; } cases[] = {
		{ TRUE, TRUE, "petrol", TRUE }, { TRUE, TRUE, "diesel", TRUE }, { FALSE, TRUE, "petrol", FALSE },
		{ TRUE, FALSE, "petrol", FALSE }, { TRUE, TRUE, "coolant", FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		TestCar                     car;
		g_autoptr(LrgCarLeaksComponent) puddles = lrg_car_leaks_component_new ();
		g_autoptr(LrgFireComponent) match = lrg_fire_component_new ();
		g_autoptr(LrgEntity3D)      torch = lrg_entity3d_new ();
		LrgCarLeaks                *leaks;
		const gdouble               one[3] = { 1.0, 0.2, 0.0 }, two[3] = { 1.0, 0.2, 0.9 };
		gfloat                      at[3];
		gdouble                     before = 0.0, after = 0.0;
		gboolean                    said;

		test_car_open (&car, NULL, "brake-fluid");
		g_object_set (puddles, "burns", cases[i].burns, NULL);
		g_object_get (puddles, "burns", &said, NULL);
		g_assert_cmpint (said, ==, cases[i].burns);
		lrg_entity3d_add_component (car.entity, LRG_COMPONENT (puddles));
		g_object_set (car.is, "brake", 1.0f, NULL);
		test_car_play (&car, 2);
		leaks = lrg_car_leaks_peek (G_OBJECT (car.entity));
		/* two puddles of 0.2 l, side by side */
		g_assert_true (lrg_car_leaks_set (leaks, "fuel/a", cases[i].liquid, one, 0.1));
		g_assert_true (lrg_car_leaks_set (leaks, "fuel/b", cases[i].liquid, two, 0.1));
		test_car_play (&car, 120);
		lrg_car_leaks_forget (leaks, "");
		g_assert_cmpuint (lrg_car_leaks_component_get_n_puddles (puddles), ==, 2);
		g_assert_cmpuint (lrg_car_leaks_component_get_n_burning (puddles), ==, 0);
		g_assert_true (lrg_car_leaks_component_get_puddle (puddles, 0, NULL, at, NULL, &before));

		if (cases[i].fire)
		{
			g_object_set (match, "radius", 0.1f, "temperature", 1300.0f, NULL);
			lrg_entity3d_set_world_position (torch, at);
			lrg_entity3d_add_component (torch, LRG_COMPONENT (match));
			lrg_entity3d_add_child (lrg_world3d_get_root (car.world), torch);
		}
		/* diesel takes three seconds to get hot */
		test_car_play (&car, 240);
		if (!cases[i].lights)
		{
			const guint lit = lrg_car_leaks_component_light (puddles, at, 0.1f);

			/* a match lights fuel also where no fire is yet, but it does not burn away there */
			g_assert_cmpuint (lit, ==, cases[i].burns && strcmp (cases[i].liquid, "petrol") == 0 ? 1 : 0);
			test_car_play (&car, 60);
			g_assert_true (lrg_car_leaks_component_get_puddle (puddles, 0, NULL, NULL, NULL, &after));
			g_assert_cmpfloat (after, ==, before);
		}
		else
		{
			LrgFireSystem *fire = lrg_fire_component_find (car.world);
			const gdouble  over[3] = { (gdouble) at[0], (gdouble) at[1] + 0.05, (gdouble) at[2] };
			guint          seconds;

			g_assert_cmpuint (lrg_car_leaks_component_get_n_burning (puddles), >=, 1);
			g_object_set (match, "lit", FALSE, NULL);
			test_car_play (&car, 60);
			g_assert_cmpfloat (lrg_fire_system_sample_temperature (fire, over), >, 900.0);
			g_assert_true (lrg_car_leaks_component_get_puddle (puddles, 0, NULL, NULL, NULL, &after));
			g_assert_cmpfloat (after, <, before);
			if (i == 0)
				g_assert_cmpuint (lrg_car_leaks_component_get_n_burning (puddles), ==, 2);
			for (seconds = 3; seconds < 200 && lrg_car_leaks_component_get_n_burning (puddles) > 0; seconds++)
				test_car_play (&car, 60);
			g_test_message ("%s: burned for %u s", cases[i].liquid, seconds);
			g_assert_cmpuint (seconds, >, 5);
			g_assert_cmpuint (seconds, <, 200);
		}
		test_car_close (&car);
	}
}

/* A disc glows by its heat, and is as it was when the system is off. */
static void
test_glow_shows (void)
{
	gfloat                 strength;
	TestCar                     car;
	g_autoptr(LrgEntity3D)      disc = lrg_entity3d_new ();
	g_autoptr(LrgComponent)     mesh = LRG_COMPONENT (lrg_mesh_renderer_component_new ());
	g_autoptr(LrgComponent)     glow = LRG_COMPONENT (lrg_brake_glow_component_new ());
	g_autoptr(LrgMaterial)      metal = lrg_material_new ();
	GObject                    *now;
	LrgBrakes                  *brakes;
	gfloat                      cold, hot;

	test_car_open (&car, NULL, "brake-heat");
	lrg_entity3d_set_name (disc, "brake-disc-front-left");
	lrg_mesh_renderer_component_set_material (LRG_MESH_RENDERER_COMPONENT (mesh), G_OBJECT (metal));
	lrg_entity3d_add_component (disc, mesh);
	lrg_entity3d_add_child (car.entity, disc);
	lrg_entity3d_add_component (car.entity, glow);
	test_car_play (&car, 2);
	g_assert_cmpuint (lrg_brake_glow_component_get_n_discs (LRG_BRAKE_GLOW_COMPONENT (glow)), ==, 1);
	/* a cold one keeps the material that all share */
	g_assert_true (lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (mesh)) == G_OBJECT (metal));
	cold = lrg_material_get_emission_strength (metal);
	brakes = LRG_BRAKES (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_BRAKE_HEAT));
	g_assert_true (lrg_brakes_set_heat (brakes, 0, 0, 750.0));
	test_car_play (&car, 2);
	now = lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (mesh));
	g_assert_true (now != G_OBJECT (metal));
	hot = lrg_material_get_emission_strength (LRG_MATERIAL (now));
	g_assert_cmpfloat (hot, >, cold + 0.5f);
	g_assert_cmpfloat (lrg_material_get_emission_strength (metal), ==, cold);
	/* it follows the property: half of it is half as bright, but for what the disc cools in two steps */
	g_object_get (glow, "strength", &strength, NULL);
	g_object_set (glow, "strength", 0.5f * strength, NULL);
	test_car_play (&car, 2);
	g_assert_cmpfloat_with_epsilon (lrg_material_get_emission_strength (LRG_MATERIAL (now)), 0.5f * hot, 0.03f * hot);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_BRAKE_HEAT, LRG_SUBSTANCE_SWITCH_OFF);
	test_car_play (&car, 2);
	g_assert_true (lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (mesh)) == G_OBJECT (metal));
	test_car_close (&car);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

	g_test_add_func ("/car-brakes/spec", test_spec);
	g_test_add_func ("/car-brakes/laws", test_laws);
	g_test_add_func ("/car-brakes/pedal", test_pedal);
	g_test_add_func ("/car-brakes/booster", test_booster);
	g_test_add_func ("/car-brakes/distances", test_distances);
	g_test_add_func ("/car-brakes/downhill", test_downhill);
	g_test_add_func ("/car-brakes/drip", test_drip);
	g_test_add_func ("/car-brakes/air-in-lines", test_air_in_lines);
	g_test_add_func ("/car-brakes/energy", test_energy);
	g_test_add_func ("/car-brakes/fade", test_fade);
	g_test_add_func ("/car-brakes/many-stops", test_many_stops);
	g_test_add_func ("/car-brakes/boils", test_boils);
	g_test_add_func ("/car-brakes/glows", test_glows);
	g_test_add_func ("/car-brakes/parts", test_parts);
	g_test_add_func ("/car-brakes/truck", test_truck);
	g_test_add_func ("/car-brakes/truck-leaks", test_truck_leaks);
	g_test_add_func ("/car-brakes/lines", test_lines);
	g_test_add_func ("/car-brakes/anything", test_anything);
	g_test_add_func ("/car-brakes/steps", test_steps);
	g_test_add_func ("/car-brakes/saves", test_saves);
	g_test_add_func ("/car-brakes/damaged", test_damaged);
	g_test_add_func ("/car-brakes/leak-list", test_leak_list);
	g_test_add_func ("/car-brakes/in-a-car", test_in_a_car);
	g_test_add_func ("/car-brakes/puddles", test_puddles);
	g_test_add_func ("/car-brakes/fuel-burns", test_fuel_burns);
	g_test_add_func ("/car-brakes/glow-shows", test_glow_shows);
	g_test_add_func ("/car-brakes/files", test_files);
	g_test_add_func ("/car-brakes/cost", test_cost);
	return g_test_run ();
}
