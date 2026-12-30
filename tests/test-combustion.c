/* test-combustion.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCombustion: against an engine that was measured, by its energy, and with a real
 * LrgDriveTrain that turns its crank.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#ifndef LRG_TYPE_COMBUSTION
#include "automotive/lrg-combustion.h"
#endif
#include "lrg-physics-check.h"

#define RPM (2.0 * G_PI / 60.0)
/* a vehicle steps its train 8 times within 1/60 s */
#define DT  (1.0 / 480.0)

#define near(a, b, off) g_assert_cmpfloat_with_epsilon ((a), (b), (off))

/* ==========================================================================
 * A bench
 * ========================================================================== */

typedef struct
{
	LrgCombustion       *engine;
	LrgDriveTrain       *train;
	guint                crank;
	gdouble              load;      /* N m that something takes from the crank */
	LrgCombustionOutput  now;
} Bench;

static LrgCombustion *
make_engine (const LrgCombustionSpec *spec)
{
	g_autoptr(GError) error = NULL;
	LrgCombustion    *engine = lrg_combustion_new (spec, &error);

	g_assert_no_error (error);
	g_assert_nonnull (engine);
	return engine;
}

static void
open_bench (Bench                   *bench,
            const LrgCombustionSpec *spec)
{
	g_autoptr(GError) error = NULL;
	LrgDriveShaft     shaft;

	memset (bench, 0, sizeof *bench);
	memset (&shaft, 0, sizeof shaft);
	bench->engine = make_engine (spec);
	bench->train = lrg_drive_train_new ();
	shaft.inertia = spec->inertia;
	bench->crank = lrg_drive_train_add_shaft (bench->train, &shaft, &error);
	g_assert_no_error (error);
}

static void
close_bench (Bench *bench)
{
	g_clear_object (&bench->engine);
	g_clear_object (&bench->train);
}

static gdouble
get_speed (Bench *bench)
{
	LrgDriveReading now;

	g_assert_true (lrg_drive_train_read (bench->train, bench->crank, &now));
	return now.speed;
}

static void
set_speed (Bench   *bench,
           gdouble  speed)
{
	LrgDriveShaft shaft;

	g_assert_true (lrg_drive_train_get_shaft (bench->train, bench->crank, &shaft));
	shaft.speed = speed;
	g_assert_true (lrg_drive_train_set_shaft (bench->train, bench->crank, &shaft));
}

static void
turn (Bench   *bench,
      gdouble  throttle,
      gdouble  seconds)
{
	const guint steps = (guint) (seconds / DT + 0.5);
	guint       i;

	for (i = 0; i < steps; i++)
	{
		LrgDriveShaft shaft;

		lrg_combustion_step (bench->engine, throttle, get_speed (bench), DT, &bench->now);
		g_assert_true (lrg_combustion_output_feed (&bench->now, bench->train, bench->crank));
		g_assert_true (lrg_drive_train_get_shaft (bench->train, bench->crank, &shaft));
		shaft.load = bench->load;
		g_assert_true (lrg_drive_train_set_shaft (bench->train, bench->crank, &shaft));
		g_assert_true (lrg_drive_train_step (bench->train, DT));
	}
}

static void
idle_bench (Bench *bench)
{
	LrgCombustionSpec spec;

	lrg_combustion_get_spec (bench->engine, &spec);
	set_speed (bench, spec.idle_rpm * RPM);
	g_assert_true (lrg_combustion_start (bench->engine));
	turn (bench, 0.0, 3.0);
}

/* What it does at a speed that a dynamometer holds, once all is steady. */
static LrgCombustionOutput
hold (LrgCombustion *engine,
      gdouble        throttle,
      gdouble        speed)
{
	LrgCombustionOutput out;
	guint               i;

	lrg_combustion_start (engine);
	for (i = 0; i < 1000; i++)
		lrg_combustion_step (engine, throttle, speed, 0.02, &out);
	return out;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

static void
test_spec (void)
{
	g_autoptr(GError)     error = NULL;
	LrgCombustionSpec     good;
	LrgCombustionSpec     spec;
	g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_COMBUSTION_KIND);
	g_autoptr(GEnumClass) factors = g_type_class_ref (LRG_TYPE_COMBUSTION_FACTOR);
	guint                 i;

	g_assert_cmpuint (kinds->n_values, ==, 2);
	g_assert_cmpuint (factors->n_values, ==, 4);
	for (i = 0; i < 2; i++)
	{
		lrg_combustion_spec_init (&good, (LrgCombustionKind) i);
		g_assert_true (lrg_combustion_spec_check (&good, &error));
		g_assert_no_error (error);
		g_assert_cmpint (good.kind, ==, i);
	}
	lrg_combustion_spec_init (&good, LRG_COMBUSTION_KIND_PETROL);
	/* on its points and halfway between two */
	near (lrg_combustion_spec_get_torque (&good, good.curve_rpm[3]), good.curve_torque[3], 1e-9);
	near (lrg_combustion_spec_get_torque (&good, 0.5 * (good.curve_rpm[3] + good.curve_rpm[4])), 0.5 * (good.curve_torque[3] + good.curve_torque[4]), 1e-9);
	near (lrg_combustion_spec_get_torque (&good, 0.0), 0.5 * good.curve_torque[0], 1e-9);
	near (lrg_combustion_spec_get_torque (&good, 12000.0), 92.0, 1e-9);
	g_assert_cmpfloat (lrg_combustion_spec_get_torque (&good, NAN), ==, 0.0);
	g_assert_cmpfloat (lrg_combustion_spec_get_drag (&good, NAN), ==, 0.0);

	spec = good;
	spec.n_points = 1;
	g_assert_false (lrg_combustion_spec_check (&spec, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_CURVE);
	g_clear_error (&error);
	spec = good;
	spec.curve_rpm[4] = spec.curve_rpm[3];
	g_assert_null (lrg_combustion_new (&spec, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_CURVE);
	g_clear_error (&error);
	spec = good;
	spec.curve_torque[2] = NAN;
	g_assert_false (lrg_combustion_spec_check (&spec, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_CURVE);
	g_clear_error (&error);
	spec = good;
	spec.idle_rpm = INFINITY;
	g_assert_false (lrg_combustion_spec_check (&spec, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE);
	g_clear_error (&error);
	/* 90 % of the fuel into work */
	spec = good;
	spec.best_consumption = 100.0;
	g_assert_false (lrg_combustion_spec_check (&spec, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE);
	g_clear_error (&error);
	/* less at idle than its friction takes */
	spec = good;
	spec.idle_consumption = 0.05;
	g_assert_false (lrg_combustion_spec_check (&spec, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE);
}

static void
test_peaks (void)
{
	/* a small one without a turbo, a Golf GTI, a car's diesel, a truck's */
	static const struct
	{
		LrgCombustionKind kind;
		gdouble           litres, torque, torque_rpm, kilowatts, power_rpm;
	} known[] = {
		{ LRG_COMBUSTION_KIND_PETROL, 1.0, 95.0, 3400.0, 55.0, 6200.0 },
		{ LRG_COMBUSTION_KIND_PETROL, 1.984, 350.0, 4400.0, 162.0, 6200.0 },
		{ LRG_COMBUSTION_KIND_DIESEL, 1.968, 340.0, 3000.0, 110.0, 4000.0 },
		{ LRG_COMBUSTION_KIND_DIESEL, 12.8, 2600.0, 1350.0, 375.0, 1700.0 }
	};
	g_autoptr(GError) error = NULL;
	LrgCombustionSpec spec;
	guint             i;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
	{
		gdouble most_torque = 0.0;
		gdouble most_power = 0.0;
		gdouble torque_at = 0.0;
		gdouble power_at = 0.0;
		gdouble rpm;

		g_assert_true (lrg_combustion_spec_from_peaks (&spec, known[i].kind, known[i].litres, known[i].torque, known[i].torque_rpm,
		                                               known[i].kilowatts * 1e3, known[i].power_rpm, &error));
		g_assert_no_error (error);
		for (rpm = spec.idle_rpm; rpm <= spec.limit_rpm; rpm += 5.0)
		{
			const gdouble torque = lrg_combustion_spec_get_torque (&spec, rpm);

			if (torque > most_torque + 1e-9)
			{
				most_torque = torque;
				torque_at = rpm;
			}
			if (torque * rpm * RPM > most_power)
			{
				most_power = torque * rpm * RPM;
				power_at = rpm;
			}
		}
		near (most_torque, known[i].torque, 0.002 * known[i].torque);
		near (most_power, known[i].kilowatts * 1e3, 0.01 * known[i].kilowatts * 1e3);
		g_assert_cmpfloat (torque_at, <=, known[i].torque_rpm + 5.0);
		near (power_at, known[i].power_rpm, 0.05 * known[i].power_rpm);
	}
	g_assert_false (lrg_combustion_spec_from_peaks (&spec, LRG_COMBUSTION_KIND_PETROL, 2.0, 100.0, 4000.0, 200e3, 6000.0, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE);
	g_clear_error (&error);
	g_assert_false (lrg_combustion_spec_from_peaks (&spec, LRG_COMBUSTION_KIND_PETROL, 2.0, NAN, 4000.0, 100e3, 6000.0, &error));
	g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE);
}

/* ==========================================================================
 * Against the engine of the EPA
 * ========================================================================== */

/* the pedal that makes it give this torque there */
static LrgCombustionOutput
hold_torque (LrgCombustion *engine,
             gdouble        torque,
             gdouble        speed)
{
	LrgCombustionOutput out;
	gdouble             low = 0.0;
	gdouble             high = 1.0;
	guint               i;

	for (i = 0; i < 25; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		out = hold (engine, middle, speed);
		if (out.torque < torque)
			low = middle;
		else
			high = middle;
	}
	near (out.torque, torque, 0.05);
	return out;
}

static void
test_measured (void)
{
	/* g/s of the map of the 2.0 l: U.S. EPA, "Process for Generating Engine Fuel
	 * Consumption Map (Mazda SKYACTIV 2.0L engine using Tier 2 fuel)", 11-28-2016 */
	static const gdouble speeds[] = { 88.717, 156.894, 209.282, 310.888, 415.796, 562.869 };
	static const gdouble torques[] = { 19.3905, 49.5753, 89.7291, 129.529, 150.275, 183.080 };
	static const gdouble rates[6][6] = {
		{ 0.20936, 0.35487, 0.47857, 0.72249, 1.06266, 1.61959 },
		{ 0.34761, 0.57674, 0.76964, 1.18486, 1.74898, 2.49729 },
		{ 0.55107, 0.91592, 1.22694, 1.84858, 2.61759, 3.70050 },
		{ 0.86388, 1.37365, 1.70751, 2.54573, 3.51899, 4.98313 },
		{ 1.07360, 1.60999, 2.02169, 2.95260, 4.02900, 5.74172 },
		{ 1.47577, 2.24668, 2.84172, 4.02046, 5.32314, 7.15021 }
	};
	/* its closed throttle, N m by rad/s */
	static const gdouble closed[][2] = { { 146.555, 20.648 }, { 403.167, 28.764 }, { 465.837, 34.964 }, { 680.678, 42.711 } };
	g_autoptr(LrgCombustion) engine = NULL;
	LrgCombustionSpec        spec;
	LrgCombustionOutput      out;
	gdouble                  sum = 0.0;
	guint                    n = 0;
	guint                    i;
	guint                    j;

	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_PETROL);
	engine = make_engine (&spec);
	for (i = 0; i < G_N_ELEMENTS (torques); i++)
		for (j = 0; j < G_N_ELEMENTS (speeds); j++)
		{
			gdouble off;

			/* more than it has there */
			if (torques[i] > 0.995 * lrg_combustion_spec_get_torque (&spec, speeds[j] / RPM))
				continue;
			out = hold_torque (engine, torques[i], speeds[j]);
			off = out.fuel_rate * 1e3 / rates[i][j] - 1.0;
			g_test_message ("%5.1f N m at %4.0f rpm: %.3f g/s, measured %.3f (%+.1f %%)", torques[i], speeds[j] / RPM, out.fuel_rate * 1e3, rates[i][j], 100.0 * off);
			g_assert_cmpfloat (fabs (off), <, 0.16);
			/* a light load, half and nearly all of it, slow and fast */
			if ((i == 1 || i == 3 || i == 4) && (j == 1 || j == 4))
				physics_check ("engine", physics_words ("Petrol at %.0f N m and %.0f rpm", torques[i], speeds[j] / RPM), "EPA 2016, Mazda 2.0 l, measured", "g/s",
				               rates[i][j], out.fuel_rate * 1e3, 0.16 * rates[i][j]);
			sum += fabs (off);
			n++;
		}
	g_test_message ("%.1f %% off in the mean of %u", 100.0 * sum / n, n);
	g_assert_cmpuint (n, >=, 28);
	g_assert_cmpfloat (sum / n, <, 0.06);

	for (i = 0; i < G_N_ELEMENTS (closed); i++)
	{
		const gdouble drag = lrg_combustion_spec_get_drag (&spec, closed[i][0] / RPM);

		near (drag, closed[i][1], 4.5);
		physics_check ("engine", physics_words ("Drag with a closed throttle at %.0f rpm", closed[i][0] / RPM), "EPA 2016, Mazda 2.0 l, measured", "N m", closed[i][1], drag, 4.5);
		if (closed[i][0] < spec.limit_rpm * RPM)
		{
			out = hold (engine, 0.0, closed[i][0]);
			near (out.torque, -drag, 1e-9);
			g_assert_true (out.overrun);
			g_assert_cmpfloat (out.fuel_rate, ==, 0.0);
		}
	}
}

static void
test_consumption (void)
{
	guint kind;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgCombustion) engine = NULL;
		LrgCombustionSpec        spec;
		LrgCombustionOutput      out;
		gdouble                  rpm;
		gdouble                  load;
		gdouble                  best = 1e9;

		lrg_combustion_spec_init (&spec, (LrgCombustionKind) kind);
		spec.idle_consumption = kind == 0 ? 0.41 : 0.45;
		engine = make_engine (&spec);
		/* the two numbers it is made by */
		out = hold_torque (engine, spec.best_load * lrg_combustion_spec_get_torque (&spec, spec.best_rpm), spec.best_rpm * RPM);
		near (out.fuel_rate / out.power * 3.6e9, spec.best_consumption, 0.002 * spec.best_consumption);
		out = hold_torque (engine, 0.0, spec.idle_rpm * RPM);
		near (out.fuel_rate * 3600.0, spec.idle_consumption, 0.01 * spec.idle_consumption);
		/* nowhere is it much better than at its best, and at little load it is bad */
		for (rpm = 1200.0; rpm < spec.limit_rpm; rpm += 400.0)
			for (load = 0.2; load < 1.0; load += 0.1)
			{
				out = hold_torque (engine, load * lrg_combustion_spec_get_torque (&spec, rpm), rpm * RPM);
				best = MIN (best, out.fuel_rate / out.power * 3.6e9);
			}
		g_assert_cmpfloat (best, >, 0.97 * spec.best_consumption);
		out = hold_torque (engine, 0.1 * lrg_combustion_spec_get_torque (&spec, spec.best_rpm), spec.best_rpm * RPM);
		g_assert_cmpfloat (out.fuel_rate / out.power * 3.6e9, >, 1.4 * spec.best_consumption);
	}
}

static void
test_full_load (void)
{
	guint kind;
	guint i;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgCombustion) engine = NULL;
		LrgCombustionSpec        spec;

		lrg_combustion_spec_init (&spec, (LrgCombustionKind) kind);
		engine = make_engine (&spec);
		for (i = 0; i < spec.n_points; i++)
		{
			LrgCombustionOutput out;

			if (spec.curve_rpm[i] < 900.0 || spec.curve_rpm[i] > spec.limit_rpm)
				continue;
			out = hold (engine, 1.0, spec.curve_rpm[i] * RPM);
			near (out.torque, spec.curve_torque[i], 1e-3 * spec.curve_torque[i]);
			near (out.load, 1.0, 1e-3);
			near (out.boost, spec.boost > 0.0 ? spec.boost * CLAMP ((spec.curve_rpm[i] - spec.boost_wake_rpm) / (spec.boost_full_rpm - spec.boost_wake_rpm), 0.0, 1.0) : 0.0, 0.01 * spec.boost + 1e-9);
			near (out.manifold, 100.0 + out.boost, 0.2);
			near (out.rpm, spec.curve_rpm[i], 1e-9);
			near (out.power, out.torque * spec.curve_rpm[i] * RPM, 1e-6);
		}
	}
}

/* ==========================================================================
 * Running
 * ========================================================================== */

static void
test_idle (void)
{
	guint kind;

	for (kind = 0; kind < 3; kind++)
	{
		LrgCombustionSpec spec;
		Bench             bench;
		gdouble           least = 1e9;
		gdouble           most = 0.0;
		guint             i;

		if (kind < 2)
			lrg_combustion_spec_init (&spec, (LrgCombustionKind) kind);
		else
			g_assert_true (lrg_combustion_spec_from_peaks (&spec, LRG_COMBUSTION_KIND_DIESEL, 12.8, 2600.0, 1350.0, 375e3, 1700.0, NULL));
		open_bench (&bench, &spec);
		idle_bench (&bench);
		near (get_speed (&bench), spec.idle_rpm * RPM, 0.01 * spec.idle_rpm * RPM);
		/* an alternator and an air conditioning: 10 N m a litre at once, and off again */
		for (i = 0; i < 8 * 480; i++)
		{
			bench.load = i < 4 * 480 ? 10.0 * spec.displacement : 0.0;
			turn (&bench, 0.0, DT);
			least = MIN (least, get_speed (&bench));
			most = MAX (most, get_speed (&bench));
			g_assert_true (bench.now.running);
			if (i == 4 * 480 - 1)
				near (get_speed (&bench), spec.idle_rpm * RPM, 0.01 * spec.idle_rpm * RPM);
		}
		near (get_speed (&bench), spec.idle_rpm * RPM, 0.01 * spec.idle_rpm * RPM);
		g_test_message ("idle of %g l at %g rpm: %.0f to %.0f", spec.displacement, spec.idle_rpm, least / RPM, most / RPM);
		g_assert_cmpfloat (least, >, 0.88 * spec.idle_rpm * RPM);
		g_assert_cmpfloat (most, <, 1.12 * spec.idle_rpm * RPM);
		close_bench (&bench);
	}
}

static void
test_start (void)
{
	LrgCombustionSpec spec;
	Bench             bench;
	guint             kind;

	for (kind = 0; kind < 2; kind++)
	{
		gdouble warm;
		gdouble cold;

		lrg_combustion_spec_init (&spec, (LrgCombustionKind) kind);
		open_bench (&bench, &spec);
		/* nothing happens by itself */
		turn (&bench, 0.5, 1.0);
		g_assert_false (lrg_combustion_is_running (bench.engine));
		g_assert_cmpfloat (get_speed (&bench), ==, 0.0);
		g_assert_cmpfloat (lrg_combustion_get_used (bench.engine), ==, 0.0);
		/* a starter turns it, and it catches */
		lrg_combustion_set_cranking (bench.engine, 1.0);
		g_assert_cmpfloat (lrg_combustion_get_cranking (bench.engine), ==, 1.0);
		for (warm = 0.0; !lrg_combustion_is_running (bench.engine) && warm < 10.0; warm += DT)
			turn (&bench, 0.0, DT);
		g_test_message ("caught after %.2f s", warm);
		g_assert_cmpfloat (warm, >, 0.4);
		g_assert_cmpfloat (warm, <, 1.5);
		lrg_combustion_set_cranking (bench.engine, 0.0);
		turn (&bench, 0.0, 4.0);
		g_assert_true (bench.now.running);
		near (get_speed (&bench), spec.idle_rpm * RPM, 0.01 * spec.idle_rpm * RPM);
		/* the key stops it */
		lrg_combustion_set_ignition (bench.engine, FALSE);
		g_assert_false (lrg_combustion_get_ignition (bench.engine));
		g_assert_false (lrg_combustion_start (bench.engine));
		turn (&bench, 1.0, 4.0);
		g_assert_false (lrg_combustion_is_running (bench.engine));
		near (get_speed (&bench), 0.0, 1e-6);
		/* without the key a starter only turns it */
		lrg_combustion_set_cranking (bench.engine, 1.0);
		turn (&bench, 0.0, 2.0);
		g_assert_false (lrg_combustion_is_running (bench.engine));
		g_assert_cmpfloat (get_speed (&bench), >, 120.0 * RPM);
		g_assert_cmpfloat (get_speed (&bench), <, spec.starter_rpm * RPM);
		g_assert_cmpfloat (bench.now.starter_power, >, 0.0);
		lrg_combustion_set_cranking (bench.engine, 0.0);
		turn (&bench, 0.0, 4.0);
		/* cold it takes longer, and with an empty battery it does not go at all */
		lrg_combustion_set_ignition (bench.engine, TRUE);
		lrg_combustion_set_strength (bench.engine, LRG_COMBUSTION_FACTOR_COLD, 0.5);
		lrg_combustion_set_cranking (bench.engine, 0.2);
		turn (&bench, 0.0, 5.0);
		g_assert_false (lrg_combustion_is_running (bench.engine));
		lrg_combustion_set_cranking (bench.engine, 1.0);
		for (cold = 0.0; !lrg_combustion_is_running (bench.engine) && cold < 20.0; cold += DT)
			turn (&bench, 0.0, DT);
		g_assert_cmpfloat (cold, >, 1.3 * warm);
		g_assert_cmpfloat (cold, <, 5.0);
		close_bench (&bench);
	}
}

static void
test_stall (void)
{
	LrgCombustionSpec   spec;
	Bench               bench;
	LrgCombustionOutput out;
	guint               died = 0;
	guint               i;

	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_PETROL);
	open_bench (&bench, &spec);
	idle_bench (&bench);
	/* more than it can idle against */
	bench.load = 140.0;
	for (i = 0; i < 480 * 3; i++)
	{
		turn (&bench, 0.0, DT);
		died += bench.now.stalled ? 1 : 0;
	}
	g_assert_cmpuint (died, ==, 1);
	g_assert_false (lrg_combustion_is_running (bench.engine));
	near (get_speed (&bench), 0.0, 1e-6);
	g_assert_cmpfloat (bench.now.fuel_rate, ==, 0.0);
	/* pushed fast enough it comes back, slower not */
	bench.load = 0.0;
	for (i = 0; i < 480; i++)
		lrg_combustion_step (bench.engine, 0.0, 450.0 * RPM, DT, &out);
	g_assert_false (out.running);
	for (i = 0; i < 480; i++)
		lrg_combustion_step (bench.engine, 0.0, 600.0 * RPM, DT, &out);
	g_assert_true (out.running);
	/* starved it dies at once, and does not start */
	lrg_combustion_set_fuel (bench.engine, FALSE);
	g_assert_false (lrg_combustion_get_fuel (bench.engine));
	lrg_combustion_step (bench.engine, 1.0, 3000.0 * RPM, DT, &out);
	g_assert_false (out.running);
	g_assert_true (out.stalled);
	g_assert_cmpfloat (out.torque, <, 0.0);
	g_assert_false (lrg_combustion_start (bench.engine));
	lrg_combustion_set_fuel (bench.engine, TRUE);
	g_assert_true (lrg_combustion_start (bench.engine));
	/* brought to life without any speed it comes up by itself */
	close_bench (&bench);
	open_bench (&bench, &spec);
	g_assert_true (lrg_combustion_start (bench.engine));
	turn (&bench, 0.0, 4.0);
	near (get_speed (&bench), spec.idle_rpm * RPM, 0.01 * spec.idle_rpm * RPM);
	/* turned backwards it dies and is only friction */
	lrg_combustion_step (bench.engine, 1.0, -20.0, DT, &out);
	g_assert_false (out.running);
	g_assert_cmpfloat (out.torque, >, 0.0);
	close_bench (&bench);
}

static void
test_limiter (void)
{
	LrgCombustionSpec spec;
	Bench             bench;
	gdouble           least = 1e9;
	gdouble           most = 0.0;
	guint             cuts = 0;
	gboolean          was = FALSE;
	guint             i;

	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_PETROL);
	open_bench (&bench, &spec);
	idle_bench (&bench);
	turn (&bench, 1.0, 2.0);
	for (i = 0; i < 480 * 2; i++)
	{
		turn (&bench, 1.0, DT);
		least = MIN (least, get_speed (&bench));
		most = MAX (most, get_speed (&bench));
		cuts += bench.now.limited && !was ? 1 : 0;
		was = bench.now.limited;
	}
	g_test_message ("limiter: %.0f to %.0f rpm, %u cuts in 2 s", least / RPM, most / RPM, cuts);
	g_assert_cmpfloat (most, <, (spec.limit_rpm + 60.0) * RPM);
	g_assert_cmpfloat (least, >, (spec.limit_rpm - spec.limiter_band - 40.0) * RPM);
	g_assert_cmpuint (cuts, >, 5);
	g_assert_cmpuint (cuts, <, 60);
	close_bench (&bench);
}

static void
test_boost (void)
{
	g_autoptr(LrgCombustion) engine = NULL;
	LrgCombustionSpec        spec;
	LrgCombustionOutput      out;
	const gdouble            speed = 3000.0 * RPM;
	gdouble                  full;
	gdouble                  first = 0.0;
	gdouble                  t;

	g_assert_true (lrg_combustion_spec_from_peaks (&spec, LRG_COMBUSTION_KIND_PETROL, 1.984, 350.0, 4400.0, 162e3, 6200.0, NULL));
	g_assert_cmpfloat (spec.boost, >, 50.0);
	spec.spool_time = 0.8;
	engine = make_engine (&spec);
	full = lrg_combustion_spec_get_torque (&spec, 3000.0);
	hold (engine, 0.0, speed);
	/* the pedal goes down: the air that is there at once, the rest as the turbo spins up */
	for (t = 0.0; t < 6.0; t += DT)
	{
		lrg_combustion_step (engine, 1.0, speed, DT, &out);
		if (t < 0.25)
			first = out.torque;
		if (fabs (t - 0.8) < 0.5 * DT)
		{
			g_test_message ("boost %.0f kPa, %.0f of %.0f N m after 0.8 s, %.0f at first", out.boost, out.torque, full, first);
			g_assert_cmpfloat (out.boost, >, 0.8 * spec.boost);
			g_assert_cmpfloat (out.boost, <, 0.95 * spec.boost);
		}
	}
	g_assert_cmpfloat (first, >, 0.5 * full);
	g_assert_cmpfloat (first, <, 0.85 * full);
	near (out.torque, full, 0.01 * full);
	near (out.boost, spec.boost, 0.01 * spec.boost);
	/* asleep below */
	out = hold (engine, 1.0, spec.boost_wake_rpm * RPM);
	near (out.boost, 0.0, 1e-6);
}

static void
test_strength (void)
{
	g_autoptr(LrgCombustion) engine = NULL;
	LrgCombustionSpec        spec;
	LrgCombustionOutput      whole;
	LrgCombustionOutput      out;
	const gdouble            speed = 3000.0 * RPM;
	guint                    i;

	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_PETROL);
	engine = make_engine (&spec);
	whole = hold (engine, 1.0, speed);
	for (i = 0; i < 4; i++)
	{
		const LrgCombustionFactor which = (LrgCombustionFactor) i;

		g_assert_cmpfloat (lrg_combustion_get_strength (engine, which), ==, 1.0);
		lrg_combustion_set_strength (engine, which, 0.7);
		lrg_combustion_set_strength (engine, which, NAN);
		g_assert_cmpfloat (lrg_combustion_get_strength (engine, which), ==, 0.7);
		out = hold (engine, 1.0, speed);
		near (out.drive, 0.7 * whole.drive, 1e-6);
		if (which == LRG_COMBUSTION_FACTOR_AIR)
			g_assert_cmpfloat (out.fuel_rate, <, 0.75 * whole.fuel_rate);
		else
			near (out.fuel_rate, whole.fuel_rate, 1e-9);
		if (which == LRG_COMBUSTION_FACTOR_COLD)
			g_assert_cmpfloat (out.friction, >, 1.3 * whole.friction);
		else
			near (out.friction, whole.friction, 1e-3);
		lrg_combustion_set_strength (engine, which, 0.0);
		lrg_combustion_step (engine, 1.0, speed, DT, &out);
		g_assert_false (out.running);
		lrg_combustion_set_strength (engine, which, 1.0);
	}
	hold (engine, 1.0, speed);
	lrg_combustion_set_torque_cut (engine, 0.4);
	g_assert_cmpfloat (lrg_combustion_get_torque_cut (engine), ==, 0.4);
	lrg_combustion_step (engine, 1.0, speed, DT, &out);
	near (out.drive, 0.6 * whole.drive, 0.01 * whole.drive);
	lrg_combustion_set_torque_cut (engine, 1.0);
	lrg_combustion_step (engine, 1.0, speed, DT, &out);
	g_assert_cmpfloat (out.drive, ==, 0.0);
	g_assert_cmpfloat (out.fuel_rate, ==, 0.0);
	lrg_combustion_set_torque_cut (engine, NAN);
	lrg_combustion_step (engine, 1.0, speed, DT, &out);
	near (out.torque, whole.torque, 0.01 * whole.torque);
	/* tuned while it runs */
	spec.curve_torque[7] *= 1.2;
	g_assert_true (lrg_combustion_set_spec (engine, &spec, NULL));
	out = hold (engine, 1.0, spec.curve_rpm[7] * RPM);
	near (out.torque, spec.curve_torque[7], 0.01 * whole.torque);
	spec.displacement = -1.0;
	g_assert_false (lrg_combustion_set_spec (engine, &spec, NULL));
	lrg_combustion_get_spec (engine, &spec);
	g_assert_cmpfloat (spec.displacement, ==, 1.998);
	g_assert_true (lrg_combustion_is_running (engine));
}

/* ==========================================================================
 * Energy
 * ========================================================================== */

static void
test_energy (void)
{
	guint kind;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(GRand)    lot = g_rand_new_with_seed (77 + kind);
		LrgCombustionSpec   spec;
		LrgCombustionOutput last;
		Bench               bench;
		LrgDriveLedger      books;
		gdouble             fuel = 0.0;
		gdouble             starter = 0.0;
		gdouble             work = 0.0;
		gdouble             heat = 0.0;
		gdouble             pedal = 0.0;
		guint               i;

		lrg_combustion_spec_init (&spec, (LrgCombustionKind) kind);
		open_bench (&bench, &spec);
		for (i = 0; i < 480 * 60; i++)
		{
			if (i % 240 == 0)
			{
				pedal = g_rand_boolean (lot) ? g_rand_double (lot) : 0.0;
				bench.load = 120.0 * g_rand_double (lot) * pedal;
				lrg_combustion_set_cranking (bench.engine, lrg_combustion_is_running (bench.engine) ? 0.0 : 1.0);
				lrg_combustion_set_torque_cut (bench.engine, g_rand_double (lot) < 0.2 ? g_rand_double (lot) : 0.0);
			}
			turn (&bench, pedal, DT);
			near (bench.now.fuel_rate * spec.heating_value * 1e6 + bench.now.starter_power, bench.now.power + bench.now.heat_coolant + bench.now.heat_exhaust, 1e-6);
			g_assert_cmpfloat (bench.now.heat_coolant, >=, -1e-6);
			g_assert_cmpfloat (bench.now.heat_exhaust, >=, -1e-6);
			fuel += bench.now.fuel_rate * spec.heating_value * 1e6 * DT;
			starter += bench.now.starter_power * DT;
			work += bench.now.power * DT;
			heat += (bench.now.heat_coolant + bench.now.heat_exhaust) * DT;
		}
		near (lrg_combustion_get_used (bench.engine) * spec.heating_value * 1e6, fuel, 1e-9 * fuel);
		near (fuel + starter, work + heat, 1e-9 * fuel);
		/* and what the crank says that it got: given less its friction */
		lrg_drive_train_get_ledger (bench.train, &books);
		g_test_message ("%.0f kJ of fuel, %.0f of work, the train says %.0f", fuel / 1e3, work / 1e3, (books.given - books.heat) / 1e3);
		near (books.given - books.heat, work, 0.01 * fuel);
		lrg_combustion_read (bench.engine, &last);
		g_assert_true (memcmp (&last, &bench.now, sizeof last) == 0);
		close_bench (&bench);
	}
}

/* ==========================================================================
 * State and bad numbers
 * ========================================================================== */

static LrgStateBuffer *
save (LrgCombustion *engine)
{
	LrgStateBuffer *buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (engine), buffer);
	return buffer;
}

static void
test_state (void)
{
	g_autoptr(GRand)          lot = g_rand_new_with_seed (5);
	g_autoptr(LrgCombustion)  a = NULL;
	g_autoptr(LrgCombustion)  b = NULL;
	g_autoptr(LrgStateBuffer) kept = NULL;
	g_autoptr(GError)         error = NULL;
	LrgCombustionSpec         spec;
	LrgCombustionOutput       one;
	LrgCombustionOutput       other;
	gsize                     size;
	gsize                     k;
	const guint8             *data;
	guint64                   before;
	guint                     i;

	g_assert_true (lrg_combustion_spec_from_peaks (&spec, LRG_COMBUSTION_KIND_PETROL, 1.984, 350.0, 4400.0, 162e3, 6200.0, NULL));
	a = make_engine (&spec);
	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_DIESEL);
	b = make_engine (&spec);
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (a)), ==, "combustion");
	lrg_combustion_set_strength (a, LRG_COMBUSTION_FACTOR_WEAR, 0.9);
	lrg_combustion_set_cranking (a, 0.7);
	for (i = 0; i < 900; i++)
		lrg_combustion_step (a, g_rand_double (lot), 100.0 + 4.0 * (i % 160), DT, NULL);
	g_assert_true (lrg_combustion_is_running (a));
	kept = save (a);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), kept, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_state_buffer_get_remaining (kept), ==, 0);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)), ==, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)));
	lrg_combustion_read (a, &one);
	lrg_combustion_read (b, &other);
	g_assert_true (memcmp (&one, &other, sizeof one) == 0);
	for (i = 0; i < 3000; i++)
	{
		const gdouble pedal = g_rand_double (lot);
		const gdouble speed = 700.0 * g_rand_double (lot);

		lrg_combustion_step (a, pedal, speed, DT, &one);
		lrg_combustion_step (b, pedal, speed, DT, &other);
		g_assert_true (memcmp (&one, &other, sizeof one) == 0);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)), ==, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)));

	/* cut short anywhere, or of another version, it is refused and nothing changes */
	before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b));
	data = lrg_state_buffer_get_data (kept, &size);
	for (k = 0; k < size; k++)
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (data, k);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), cut, NULL));
	}
	{
		g_autofree guint8        *copy = g_memdup2 (data, size);
		g_autoptr(LrgStateBuffer) bad = NULL;

		copy[0] ^= 2;
		bad = lrg_state_buffer_new_from_data (copy, size);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), bad, &error));
		g_assert_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_STATE);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)), ==, before);
	/* with any bits turned it is refused or can be lived with */
	for (i = 0; i < 4000; i++)
	{
		g_autofree guint8        *copy = g_memdup2 (data, size);
		g_autoptr(LrgStateBuffer) bad = NULL;
		guint                     n = (guint) g_rand_int_range (lot, 1, 4);

		while (n-- > 0)
			copy[g_rand_int_range (lot, 0, (gint32) size)] ^= (guint8) (1u << g_rand_int_range (lot, 0, 8));
		bad = lrg_state_buffer_new_from_data (copy, size);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), bad, NULL))
			continue;
		lrg_combustion_step (b, 0.5, 300.0, DT, &one);
		g_assert_true (isfinite (one.torque) && isfinite (one.fuel_rate) && isfinite (one.heat_exhaust) && isfinite (one.slope));
	}
}

static void
test_nonsense (void)
{
	static const gdouble bad[] = { NAN, INFINITY, -INFINITY, 1e300, -1e300, -1.0, 0.0, 1.0, 1e-300 };
	g_autoptr(LrgCombustion) engine = NULL;
	LrgCombustionSpec        spec;
	LrgCombustionOutput      out;
	guint                    i;
	guint                    j;
	guint                    k;

	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_DIESEL);
	/* what is not used of the curve does not matter */
	spec.n_points = 12;
	spec.curve_rpm[14] = NAN;
	engine = make_engine (&spec);
	lrg_combustion_start (engine);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (j = 0; j < G_N_ELEMENTS (bad); j++)
			for (k = 0; k < G_N_ELEMENTS (bad); k++)
			{
				g_autoptr(LrgStateBuffer) kept = NULL;

				lrg_combustion_set_cranking (engine, bad[k]);
				lrg_combustion_step (engine, bad[i], bad[j], fabs (bad[k]) < 1e10 ? bad[k] : NAN, &out);
				g_assert_true (isfinite (out.torque) && isfinite (out.drive) && isfinite (out.slope) && isfinite (out.friction) && isfinite (out.fuel_rate));
				g_assert_true (isfinite (out.heat_coolant) && isfinite (out.heat_exhaust) && isfinite (out.boost) && out.slope <= 0.0 && out.friction >= 0.0);
				kept = save (engine);
				g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (engine), kept, NULL));
			}
	lrg_combustion_set_cranking (engine, 0.0);
	out = hold (engine, 1.0, 2000.0 * RPM);
	near (out.torque, lrg_combustion_spec_get_torque (&spec, 2000.0), 1.0);
}

static void
test_feed (void)
{
	LrgCombustionOutput out;
	LrgCombustionSpec   spec;
	Bench               bench;
	LrgDriveShaft       shaft;
	guint               i;

	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_PETROL);
	open_bench (&bench, &spec);
	memset (&out, 0, sizeof out);
	g_assert_false (lrg_combustion_output_feed (&out, bench.train, 999));
	/* the line that the train reckons with goes through the point, with its slope */
	for (i = 0; i < 6; i++)
	{
		static const gdouble lines[6][3] = { { 100.0, -0.5, 200.0 }, { -30.0, -0.5, 10.0 }, { 5.0, -2.0, 0.0 }, { 80.0, 0.0, 300.0 }, { 0.0, 0.0, 0.0 }, { 10.0, -1.0, 90.0 } };

		out.drive = lines[i][0];
		out.slope = lines[i][1];
		out.speed = lines[i][2];
		out.friction = 7.0;
		g_assert_true (lrg_drive_train_get_shaft (bench.train, bench.crank, &shaft));
		shaft.torque = 3.0;
		shaft.drag = 0.25;
		g_assert_true (lrg_drive_train_set_shaft (bench.train, bench.crank, &shaft));
		g_assert_true (lrg_combustion_output_feed (&out, bench.train, bench.crank));
		g_assert_true (lrg_drive_train_get_shaft (bench.train, bench.crank, &shaft));
		near (shaft.drive - (shaft.drive_speed > 0.0 ? fabs (shaft.drive) * out.speed / shaft.drive_speed : 0.0), out.drive, 1e-9);
		near (shaft.drive_speed > 0.0 ? -fabs (shaft.drive) / shaft.drive_speed : 0.0, out.slope, 1e-12);
		g_assert_cmpfloat (shaft.friction, ==, 7.0);
		g_assert_cmpfloat (shaft.torque, ==, 3.0);
		g_assert_cmpfloat (shaft.drag, ==, 0.25);
	}
	close_bench (&bench);
}

static void
test_cost (void)
{
	g_autoptr(LrgCombustion) engine = NULL;
	LrgCombustionSpec        spec;
	LrgCombustionOutput      out;
	gint64                   from;
	guint                    i;

	lrg_combustion_spec_init (&spec, LRG_COMBUSTION_KIND_DIESEL);
	engine = make_engine (&spec);
	lrg_combustion_start (engine);
	from = g_get_monotonic_time ();
	for (i = 0; i < 200000; i++)
		lrg_combustion_step (engine, 0.5, 200.0 + (i & 127), DT, &out);
	g_test_message ("a step costs %.0f ns", (g_get_monotonic_time () - from) / 200.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/combustion/spec", test_spec);
	g_test_add_func ("/combustion/peaks", test_peaks);
	g_test_add_func ("/combustion/measured", test_measured);
	g_test_add_func ("/combustion/consumption", test_consumption);
	g_test_add_func ("/combustion/full-load", test_full_load);
	g_test_add_func ("/combustion/idle", test_idle);
	g_test_add_func ("/combustion/start", test_start);
	g_test_add_func ("/combustion/stall", test_stall);
	g_test_add_func ("/combustion/limiter", test_limiter);
	g_test_add_func ("/combustion/boost", test_boost);
	g_test_add_func ("/combustion/strength", test_strength);
	g_test_add_func ("/combustion/energy", test_energy);
	g_test_add_func ("/combustion/state", test_state);
	g_test_add_func ("/combustion/nonsense", test_nonsense);
	g_test_add_func ("/combustion/feed", test_feed);
	g_test_add_func ("/combustion/cost", test_cost);
	return g_test_run ();
}
