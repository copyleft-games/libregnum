/* test-car-electrics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The 12 V of a car: battery, alternator, starter and lamps beside published numbers and
 * sums done by hand; what breaks and how it is repaired; saving; and all of it in a car.
 */

#include "lrg-test-car.h"
#include "lrg-physics-check.h"

#define WARM 298.15
#define STEP (1.0 / 60.0)

typedef struct
{
	LrgCarElectricsSpec   spec;
	LrgCarElectricsInput  in;
	LrgCarElectricsOutput out;
	LrgCarElectrics      *is;
} Bench;

static void
open_bench (Bench   *bench,
            gdouble  volts,
            gdouble  kelvin)
{
	memset (bench, 0, sizeof *bench);
	lrg_car_electrics_spec_init (&bench->spec, volts, volts > 12.0 ? 11.0 : 1.6, volts > 12.0);
	bench->in.temperature = kelvin;
}

static void
make (Bench *bench)
{
	g_autoptr(GError) error = NULL;

	bench->is = lrg_car_electrics_new (&bench->spec, bench->in.temperature, &error);
	g_assert_no_error (error);
	g_assert_nonnull (bench->is);
}

static void
play (Bench   *bench,
      gdouble  seconds,
      gdouble  step)
{
	const guint n = (guint) floor (seconds / step + 0.5);
	guint       i;

	for (i = 0; i < n; i++)
		lrg_car_electrics_step (bench->is, &bench->in, step, &bench->out);
}

static void
close_bench (Bench *bench)
{
	g_clear_object (&bench->is);
}

static void
read_part (Bench            *bench,
           const gchar      *name,
           LrgWiringReading *out)
{
	LrgWiring *wiring = lrg_car_electrics_get_wiring (bench->is);

	g_assert_true (lrg_wiring_read (wiring, lrg_wiring_find (wiring, name), out));
}

static GBytes *
save (LrgCarElectrics *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgCarElectrics  *self,
      GBytes           *state,
      GError          **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, error);
}

/* ==========================================================================
 * What there is
 * ========================================================================== */

/* Under valgrind and the sanitizers hours of a battery take too long: the
 * same code runs in the first minutes. */
static gboolean
memcheck (void)
{
	return g_getenv ("LRG_TEST_MEMCHECK") != NULL;
}

static void
test_spec (void)
{
	LrgCarElectricsSpec       good, bad;
	const LrgCarElectricsSpec *is = &bad;
	struct
	{
		gdouble *at;
		gdouble  value;
	} wrong[] = {
		{ &bad.volts, 13.0 }, { &bad.volts, NAN }, { &bad.capacity, 0.0 }, { &bad.cold_amps, -1.0 }, { &bad.charge, 1.5 }, { &bad.worn, -0.1 },
		{ &bad.alternator, INFINITY }, { &bad.alternator_ratio, 0.0 }, { &bad.regulator, 11.0 }, { &bad.starter_torque, -1.0 }, { &bad.starter_rpm, 0.0 },
		{ &bad.watts[LRG_CAR_LOAD_LOW], -5.0 }, { &bad.watts[LRG_CAR_LOAD_LOW], 1e-6 }, { &bad.fuses[LRG_CAR_LOAD_HORN], 0.0 }, { &bad.ignition, -1.0 }, { &bad.standby, NAN }
	};
	guint i;

	lrg_car_electrics_spec_init (&good, 12.0, NAN, FALSE);
	g_assert_true (lrg_car_electrics_spec_check (&good, NULL));
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) error = NULL;

		bad = good;
		*wrong[i].at = wrong[i].value;
		g_assert_false (lrg_car_electrics_spec_check (is, &error));
		g_assert_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_VALUE);
		g_assert_null (lrg_car_electrics_new (is, WARM, NULL));
	}
	bad = good;
	bad.led = 1u << LRG_CAR_LOAD_LAST;
	g_assert_false (lrg_car_electrics_spec_check (&bad, NULL));

	/* a bigger engine has more of all, and a truck two batteries in a row */
	lrg_car_electrics_spec_init (&bad, 12.0, 3.0, TRUE);
	g_assert_cmpfloat (bad.capacity, >, good.capacity);
	g_assert_cmpfloat (bad.starter_torque, >, good.starter_torque);
	lrg_car_electrics_spec_init (&bad, 24.0, 11.0, TRUE);
	g_assert_cmpfloat (bad.volts, ==, 24.0);
	g_assert_cmpfloat (bad.regulator, >, 27.0);
	g_assert_true (lrg_car_electrics_spec_check (&bad, NULL));

	g_assert_cmpuint (lrg_car_electrics_count_bulbs (LRG_CAR_LOAD_SIDE), ==, LRG_CAR_ELECTRICS_BULBS);
	g_assert_cmpuint (lrg_car_electrics_count_bulbs (LRG_CAR_LOAD_HORN), ==, 0);
	g_assert_cmpuint (lrg_car_electrics_count_bulbs (LRG_CAR_LOAD_LAST), ==, 0);
	g_assert_cmpint (lrg_car_electrics_get_fuse (LRG_CAR_LOAD_WASHER), ==, LRG_CAR_LOAD_WIPERS);
	g_assert_cmpint (lrg_car_electrics_get_fuse (LRG_CAR_LOAD_HORN), ==, LRG_CAR_LOAD_HORN);
	g_assert_cmpint (lrg_car_electrics_get_fuse (LRG_CAR_LOAD_STARTER), ==, LRG_CAR_LOAD_LAST);
	{
		Bench               bench;
		LrgCarElectricsSpec again;

		open_bench (&bench, 12.0, WARM);
		make (&bench);
		lrg_car_electrics_get_spec (bench.is, &again);
		g_assert_cmpfloat (again.capacity, ==, bench.spec.capacity);
		g_assert_true (g_type_is_a (LRG_TYPE_CAR_ELECTRICS_FAULT, G_TYPE_ENUM));
		close_bench (&bench);
	}
}

/* ==========================================================================
 * Battery
 * ========================================================================== */

/* At rest, by the Battery Council International: 12.65 V full, 12.45 at 3/4, 12.24 half
 * full, 12.06 at 1/4, 11.89 empty. */
static void
test_rest (void)
{
	static const gdouble table[][2] = { { 1.0, 12.65 }, { 0.75, 12.45 }, { 0.5, 12.24 }, { 0.25, 12.06 }, { 0.1, 11.96 } };
	guint                i;

	for (i = 0; i < 2 * G_N_ELEMENTS (table); i++)
	{
		const gdouble twice = i % 2 + 1.0;
		Bench         bench;

		open_bench (&bench, 12.0 * twice, WARM);
		bench.spec.charge = table[i / 2][0];
		make (&bench);
		play (&bench, 0.5, STEP);
		g_assert_cmpfloat_with_epsilon (bench.out.volts / twice, table[i / 2][1], 0.04);
		if (i % 2 == 0)
			physics_check ("battery", physics_words ("At rest with %.0f %% in it", 100.0 * table[i / 2][0]), "Battery Council International", "V", table[i / 2][1], bench.out.volts, 0.04);
		g_assert_cmpfloat_with_epsilon (bench.out.battery, table[i / 2][0], 1e-3);
		/* the clock and the alarm */
		g_assert_cmpfloat_with_epsilon (bench.out.amps, -0.02, 0.005);
		g_assert_false (bench.out.warning);
		g_assert_true (bench.out.sparks);
		close_bench (&bench);
	}
}

/* EN 50342-1: at -18 C it gives the amps on its label with 7.5 V.  Read off the line
 * through what it has now, as the starter takes what it takes. */
static void
test_cold_amps (void)
{
	const gdouble kelvin[] = { 255.35, 273.15, 299.85 };
	gdouble       amps[3];
	guint         i;

	for (i = 0; i < 3; i++)
	{
		Bench            bench;
		LrgWiringReading is;

		open_bench (&bench, 12.0, kelvin[i]);
		make (&bench);
		bench.in.want[LRG_CAR_LOAD_STARTER] = 1.0;
		play (&bench, 0.2, STEP);
		read_part (&bench, "battery", &is);
		amps[i] = is.amps * (12.65 - 7.5) / (12.65 - is.volts);
		close_bench (&bench);
		if (i == 0)
			g_assert_cmpfloat_with_epsilon (amps[0], bench.spec.cold_amps, 0.03 * bench.spec.cold_amps);
	}
	/* BCI: 40 % of what it gives at 80 F is left at 0 F, 65 % at 32 F */
	g_assert_cmpfloat_with_epsilon (amps[0] / amps[2], 0.40, 0.02);
	g_assert_cmpfloat_with_epsilon (amps[1] / amps[2], 0.65, 0.02);
	physics_check ("battery", "Starting amps left at -18 °C", "Battery Council International", "%", 40.0, 100.0 * amps[0] / amps[2], 2.0);
	physics_check ("battery", "Starting amps left at 0 °C", "Battery Council International", "%", 65.0, 100.0 * amps[1] / amps[2], 2.0);
}

/* Lights left on, with a fifth of a battery so that it is sooner over: by Peukert 10 Ah
 * last 20 h * (10 / (20 * 9.7))^1.2 = 0.57 h at 9.7 A.  A whole one lasts 4.3 h. */
static gdouble
empty_it (gdouble kelvin,
          gdouble worn)
{
	Bench   bench;
	gdouble hours = 0.0;

	open_bench (&bench, 12.0, kelvin);
	bench.spec.worn = worn;
	bench.spec.capacity = 10.0;
	make (&bench);
	bench.in.want[LRG_CAR_LOAD_SIDE] = bench.in.want[LRG_CAR_LOAD_LOW] = 1.0;
	play (&bench, 5.0, 0.1);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_LOW], >, 0.4);
	g_assert_cmpfloat (bench.out.amps, <, -7.0);
	for (; bench.out.lit[LRG_CAR_LOAD_LOW] > 0.1 && hours < 5.0; hours += 0.01)
		play (&bench, 36.0, 0.1);
	g_assert_cmpfloat (bench.out.battery, <, 0.05);
	/* and then nothing turns the engine */
	play (&bench, 1200.0, 0.1);
	bench.in.want[LRG_CAR_LOAD_STARTER] = 1.0;
	bench.in.ignition = TRUE;
	play (&bench, 0.5, STEP);
	g_assert_cmpfloat (bench.out.starter, <, 0.05);
	g_assert_false (bench.out.sparks);
	/* to empty it below its half wears it */
	g_assert_cmpfloat (lrg_car_electrics_get_worn (bench.is), >, worn);
	g_assert_cmpfloat (lrg_car_electrics_get_worn (bench.is), <, worn + 0.03);
	close_bench (&bench);
	return hours;
}

static void
test_lights_left_on (void)
{
	const gdouble warm = empty_it (WARM, 0.0);

	g_assert_cmpfloat (warm, >, 0.5);
	g_assert_cmpfloat (warm, <, 0.65);
	g_assert_cmpfloat (empty_it (269.25, 0.0) / warm, <, 0.75);
	g_assert_cmpfloat (empty_it (WARM, 0.5) / warm, <, 0.65);
}

static void
test_help (void)
{
	Bench   bench;
	gdouble slow;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	lrg_car_electrics_set_charge (bench.is, 0.0);
	bench.in.want[LRG_CAR_LOAD_STARTER] = 1.0;
	play (&bench, 0.5, STEP);
	g_assert_cmpfloat (bench.out.starter, <, 0.05);
	/* what cannot be is not taken */
	g_assert_false (lrg_car_electrics_jump (bench.is, 41.0, 0.01));
	g_assert_false (lrg_car_electrics_jump (bench.is, -1.0, 0.01));
	g_assert_false (lrg_car_electrics_jump (bench.is, 12.0, 0.0));
	g_assert_false (lrg_car_electrics_jump (bench.is, NAN, 0.01));
	g_assert_cmpfloat (lrg_car_electrics_get_jump_amps (bench.is), ==, 0.0);
	/* another car whose engine runs */
	g_assert_true (lrg_car_electrics_jump (bench.is, 14.0, 0.01));
	play (&bench, 0.5, STEP);
	g_assert_cmpfloat (bench.out.starter, >, 0.9);
	g_assert_cmpfloat (lrg_car_electrics_get_jump_amps (bench.is), >, 200.0);
	g_assert_true (lrg_car_electrics_jump (bench.is, 0.0, 0.0));
	g_assert_cmpfloat (lrg_car_electrics_get_jump_amps (bench.is), ==, 0.0);
	play (&bench, 0.5, STEP);
	g_assert_cmpfloat (bench.out.starter, <, 0.05);

	/* a charger on the mains, over a night */
	bench.in.want[LRG_CAR_LOAD_STARTER] = 0.0;
	g_assert_true (lrg_car_electrics_jump (bench.is, 14.4, 0.1));
	play (&bench, 3600.0, 0.1);
	g_assert_true (bench.out.charging);
	slow = bench.out.battery;
	g_assert_cmpfloat (slow, >, 0.1);
	g_assert_cmpfloat (slow, <, 0.6);
	if (!memcheck ())
	{
		play (&bench, 7.0 * 3600.0, 0.1);
		g_assert_cmpfloat (bench.out.battery, >, 0.95);
		/* full, it takes next to nothing */
		g_assert_cmpfloat (bench.out.amps, <, 3.0);
	}
	g_assert_true (lrg_car_electrics_jump (bench.is, 0.0, 0.0));

	lrg_car_electrics_set_worn (bench.is, 1.0);
	lrg_car_electrics_set_charge (bench.is, 0.3);
	lrg_car_electrics_swap_battery (bench.is, 280.0);
	lrg_car_electrics_read (bench.is, &bench.out);
	g_assert_cmpfloat (bench.out.battery, ==, 1.0);
	g_assert_cmpfloat (bench.out.battery_temperature, ==, 280.0);
	g_assert_cmpfloat (lrg_car_electrics_get_worn (bench.is), ==, 0.0);
	close_bench (&bench);
}

/* It takes hours until a battery is as cold as a night. */
static void
test_cools (void)
{
	Bench bench;

	open_bench (&bench, 12.0, 293.15);
	make (&bench);
	bench.in.temperature = 263.15;
	play (&bench, 1.0e4, 0.1);
	g_assert_cmpfloat_with_epsilon (bench.out.battery_temperature, 263.15 + 30.0 / G_E, 0.3);
	bench.in.temperature = NAN;
	play (&bench, 10.0, 0.1);
	g_assert_cmpfloat_with_epsilon (bench.out.battery_temperature, 263.15 + 30.0 / G_E, 0.4);
	close_bench (&bench);
}

/* ==========================================================================
 * Alternator and starter
 * ========================================================================== */

static void
test_alternator (void)
{
	Bench   bench;
	gdouble amps[3], torque;
	guint   i;

	open_bench (&bench, 12.0, WARM);
	bench.spec.alternator_ratio = 3.0;
	bench.spec.charge = 0.2;
	make (&bench);
	bench.in.ignition = TRUE;
	/* more than it can give */
	for (i = LRG_CAR_LOAD_SIDE; i < LRG_CAR_LOAD_LAST; i++)
		bench.in.want[i] = 1.0;
	/* nothing below 1000 of its turns, half at 1800, all at 6000 (ISO 8854) */
	for (i = 0; i < 3; i++)
	{
		bench.in.rpm = (i == 0 ? 990.0 : i == 1 ? 1800.0 : 6000.0) / 3.0;
		play (&bench, 1.0, STEP);
		amps[i] = bench.out.alternator;
	}
	g_assert_cmpfloat (amps[0], ==, 0.0);
	g_assert_cmpfloat_with_epsilon (amps[1] / bench.spec.alternator, 0.49, 0.03);
	g_assert_cmpfloat_with_epsilon (amps[2] / bench.spec.alternator, 1.0, 0.02);
	g_assert_cmpfloat (bench.out.volts, <, 14.0);

	/* what it takes is torque by speed, less what the belt itself takes */
	torque = (bench.out.torque - 0.3) * 2000.0 * G_PI / 30.0;
	g_assert_cmpfloat_with_epsilon (torque, bench.out.alternator_watts, 1.0);
	g_assert_cmpfloat_with_epsilon (bench.out.alternator_watts * 0.55, bench.out.alternator * bench.out.volts, 0.02 * bench.out.alternator_watts);

	/* with little to do it holds its volts, more of them in the cold */
	for (i = LRG_CAR_LOAD_SIDE; i < LRG_CAR_LOAD_LAST; i++)
		bench.in.want[i] = 0.0;
	lrg_car_electrics_set_charge (bench.is, 1.0);
	play (&bench, 2.0, STEP);
	g_assert_cmpfloat_with_epsilon (bench.out.volts, 14.2, 0.1);
	g_assert_true (bench.out.charging);
	g_assert_false (bench.out.warning);
	lrg_car_electrics_swap_battery (bench.is, 263.15);
	bench.in.temperature = 263.15;
	play (&bench, 2.0, STEP);
	g_assert_cmpfloat_with_epsilon (bench.out.volts, 14.55, 0.1);

	/* the key is turned and nothing charges */
	bench.in.rpm = 0.0;
	play (&bench, 1.0, STEP);
	g_assert_true (bench.out.warning);
	g_assert_cmpfloat (bench.out.torque, ==, 0.0);
	/* torn by whoever else hangs on that belt */
	bench.in.rpm = 2000.0;
	bench.in.belt_gone = TRUE;
	play (&bench, 1.0, STEP);
	g_assert_true (bench.out.warning);
	g_assert_cmpfloat (bench.out.torque, ==, 0.0);
	close_bench (&bench);

	/* from the battery that drives, and from no engine */
	open_bench (&bench, 12.0, WARM);
	bench.spec.converter = TRUE;
	make (&bench);
	bench.in.ignition = TRUE;
	bench.in.drive_charge = 0.5;
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat_with_epsilon (bench.out.volts, 14.2, 0.1);
	g_assert_cmpfloat (bench.out.torque, ==, 0.0);
	bench.in.drive_charge = 0.0;
	play (&bench, 1.0, STEP);
	g_assert_true (bench.out.warning);
	close_bench (&bench);
}

/* The torque that the strength stands for is that of the amps: power at the crank is
 * 65 % of what goes into what turns. */
static void
test_starter (void)
{
	const gdouble rpm[] = { 0.0, 80.0, 160.0, 240.0, 400.0 };
	Bench         bench;
	gdouble       before = 1e9;
	guint         i;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	bench.in.want[LRG_CAR_LOAD_STARTER] = 1.0;
	bench.in.ignition = TRUE;
	for (i = 0; i < G_N_ELEMENTS (rpm); i++)
	{
		gdouble torque;

		bench.in.rpm = rpm[i];
		play (&bench, 0.2, STEP);
		torque = bench.spec.starter_torque * (bench.out.starter - MIN (rpm[i], 279.0) / bench.spec.starter_rpm);
		g_assert_cmpfloat_with_epsilon (torque * bench.spec.starter_rpm * G_PI / 30.0, 0.65 * 12.6 * bench.out.starter_amps, 30.0);
		g_assert_cmpfloat (bench.out.starter_amps, <, before);
		g_assert_true (bench.out.sparks);
		before = bench.out.starter_amps;
		/* a good battery sags to some 9.5 V at first */
		if (i == 0)
		{
			g_assert_cmpfloat (bench.out.volts, >, 8.5);
			g_assert_cmpfloat (bench.out.volts, <, 10.5);
			g_assert_cmpfloat (bench.out.starter, >, 0.95);
		}
	}
	/* once the engine runs it is only dragged along */
	g_assert_cmpfloat (bench.out.starter_amps, <, 60.0);
	bench.in.want[LRG_CAR_LOAD_STARTER] = 0.0;
	play (&bench, 0.1, STEP);
	g_assert_cmpfloat (bench.out.starter, ==, 0.0);
	g_assert_cmpfloat (bench.out.starter_amps, ==, 0.0);

	/* an old one in the cold */
	lrg_car_electrics_swap_battery (bench.is, 255.35);
	lrg_car_electrics_set_worn (bench.is, 0.9);
	bench.in.want[LRG_CAR_LOAD_STARTER] = 1.0;
	bench.in.rpm = 0.0;
	play (&bench, 0.2, STEP);
	g_assert_cmpfloat (bench.out.starter, <, 0.5);
	close_bench (&bench);
}

/* ==========================================================================
 * Loads
 * ========================================================================== */

/* Light of a filament goes by the volts to the power of some 3.4 (IES handbook: 3.38 for
 * vacuum and gas-filled lamps). */
static void
test_lamps (void)
{
	Bench            bench;
	LrgWiringReading is;
	gdouble          volts[2], light[2];
	guint            i;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	bench.in.want[LRG_CAR_LOAD_LOW] = 1.0;
	for (i = 0; i < 2; i++)
	{
		lrg_car_electrics_set_charge (bench.is, i == 0 ? 1.0 : 0.05);
		play (&bench, 2.0, STEP);
		read_part (&bench, "low-1", &is);
		volts[i] = is.volts;
		light[i] = lrg_car_electrics_get_bulb (bench.is, LRG_CAR_LOAD_LOW, 1);
		g_assert_cmpfloat_with_epsilon (light[i], lrg_car_electrics_get_bulb (bench.is, LRG_CAR_LOAD_LOW, 0), 1e-6);
		g_assert_cmpfloat_with_epsilon (light[i], bench.out.lit[LRG_CAR_LOAD_LOW], 1e-6);
	}
	g_assert_cmpfloat_with_epsilon (log (light[1] / light[0]) / log (volts[1] / volts[0]), 3.4, 0.35);
	g_assert_cmpfloat_with_epsilon (light[0], pow (volts[0] / 13.5, 3.4), 0.06);
	/* they do not go out at once, but nearly */
	bench.in.want[LRG_CAR_LOAD_LOW] = 0.0;
	play (&bench, STEP, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_LOW], >, 0.0);
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_LOW], ==, 0.0);
	g_assert_cmpfloat (lrg_car_electrics_get_bulb (bench.is, LRG_CAR_LOAD_LOW, 7), ==, 0.0);
	g_assert_cmpfloat (lrg_car_electrics_get_bulb (bench.is, LRG_CAR_LOAD_HORN, 0), ==, 0.0);
	close_bench (&bench);

	/* diodes keep their light and drop out */
	open_bench (&bench, 12.0, WARM);
	bench.spec.led = 1u << LRG_CAR_LOAD_LOW;
	bench.spec.watts[LRG_CAR_LOAD_LOW] = 50.0;
	make (&bench);
	bench.in.want[LRG_CAR_LOAD_LOW] = 1.0;
	lrg_car_electrics_set_charge (bench.is, 0.1);
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_LOW], ==, 1.0);
	lrg_car_electrics_set_charge (bench.is, 0.0);
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_LOW], <, 0.05);
	close_bench (&bench);
}

static void
test_motors (void)
{
	Bench   bench;
	gdouble full[LRG_CAR_LOAD_LAST];
	guint   i;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	bench.in.ignition = TRUE;
	bench.in.rpm = 3000.0;
	for (i = LRG_CAR_LOAD_HORN; i < LRG_CAR_LOAD_LAST; i++)
		bench.in.want[i] = 1.0;
	bench.in.want[LRG_CAR_LOAD_BLOWER] = 0.5;
	bench.in.want[LRG_CAR_LOAD_REAR_HEATER] = bench.in.want[LRG_CAR_LOAD_COOLING_FAN] = 0.0;
	play (&bench, 1.0, STEP);
	memcpy (full, bench.out.lit, sizeof full);
	g_assert_cmpfloat (full[LRG_CAR_LOAD_WIPERS], >, 0.9);
	g_assert_cmpfloat (full[LRG_CAR_LOAD_FUEL_PUMP], >, 0.9);
	g_assert_cmpfloat (full[LRG_CAR_LOAD_HORN], >, 0.9);
	g_assert_cmpfloat_with_epsilon (full[LRG_CAR_LOAD_BLOWER], 0.5, 0.05);
	/* the battery alone, and tired */
	bench.in.rpm = 0.0;
	lrg_car_electrics_set_charge (bench.is, 0.02);
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_WIPERS], <, 0.9 * full[LRG_CAR_LOAD_WIPERS]);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_HORN], <, 0.85 * full[LRG_CAR_LOAD_HORN]);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_COOLING_FAN], ==, 0.0);

	/* somebody else may switch one on, and it is felt */
	lrg_car_electrics_set_charge (bench.is, 1.0);
	bench.in.want[LRG_CAR_LOAD_WIPERS] = bench.in.want[LRG_CAR_LOAD_WASHER] = bench.in.want[LRG_CAR_LOAD_HORN] = 0.0;
	play (&bench, 1.0, STEP);
	full[0] = bench.out.amps;
	lrg_car_electrics_set_demand (bench.is, LRG_CAR_LOAD_COOLING_FAN, 0.5);
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat_with_epsilon (bench.out.lit[LRG_CAR_LOAD_COOLING_FAN], 0.45, 0.05);
	g_assert_cmpfloat_with_epsilon (full[0] - bench.out.amps, 150.0 / 13.5 * 12.2 / 13.5, 2.0);
	close_bench (&bench);
}

/* turns from dark to lit in @seconds */
static guint
count_blinks (Bench      *bench,
              LrgCarLoad  load,
              gdouble     seconds)
{
	const gdouble t = 1.0 / 60.0;
	gboolean      was = TRUE;
	guint         n = 0, i;

	for (i = 0; i * t < seconds; i++)
	{
		gboolean lit;

		play (bench, t, t);
		lit = bench->out.lit[load] > 0.25;
		n += lit && !was;
		was = lit;
	}
	return n;
}

static void
test_blinking (void)
{
	Bench bench;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	/* it begins lit */
	bench.in.want[LRG_CAR_LOAD_RIGHT] = 1.0;
	play (&bench, 0.25, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_RIGHT], >, 0.3);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_LEFT], ==, 0.0);
	/* UN R6: 60 to 120 times a minute */
	g_assert_cmpuint (count_blinks (&bench, LRG_CAR_LOAD_RIGHT, 20.0), ==, 30);
	/* and with a dead bulb it hurries, to tell the driver, but only on that side */
	g_assert_true (lrg_car_electrics_add_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_BULB, LRG_CAR_LOAD_RIGHT, 1));
	g_assert_cmpuint (count_blinks (&bench, LRG_CAR_LOAD_RIGHT, 20.0), >=, 57);
	bench.in.want[LRG_CAR_LOAD_RIGHT] = 0.0;
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_RIGHT], ==, 0.0);
	bench.in.want[LRG_CAR_LOAD_LEFT] = 1.0;
	g_assert_cmpuint (count_blinks (&bench, LRG_CAR_LOAD_LEFT, 20.0), <=, 30);
	close_bench (&bench);
}

/* ==========================================================================
 * Faults
 * ========================================================================== */

static void
test_fuses (void)
{
	Bench bench;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	bench.in.want[LRG_CAR_LOAD_SIDE] = 1.0;
	/* a bare wire does nothing until it carries something */
	g_assert_true (lrg_car_electrics_add_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_SHORT, LRG_CAR_LOAD_REVERSE, 0));
	play (&bench, 0.5, STEP);
	g_assert_false (lrg_car_electrics_has_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_REVERSE, 0));
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_REVERSE), ==, 0.0);
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_BRAKE), >, 0.9);
	bench.in.want[LRG_CAR_LOAD_BRAKE] = 1.0;
	play (&bench, 0.5, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_BRAKE], >, 0.5);
	/* then the fuse goes, and with it what hangs on it too, and nothing else */
	bench.in.want[LRG_CAR_LOAD_REVERSE] = 1.0;
	play (&bench, 1.0, STEP);
	g_assert_true (lrg_car_electrics_has_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_REVERSE, 0));
	g_assert_true (lrg_car_electrics_has_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_BRAKE, 0));
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_BRAKE], ==, 0.0);
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_BRAKE), ==, 0.0);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_SIDE], >, 0.5);
	g_assert_cmpfloat (bench.out.volts, >, 12.0);
	/* a new one goes the same way, until the wire is new */
	g_assert_true (lrg_car_electrics_remove_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_BRAKE, 0));
	g_assert_false (lrg_car_electrics_has_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_BRAKE, 0));
	play (&bench, 1.0, STEP);
	g_assert_true (lrg_car_electrics_has_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_BRAKE, 0));
	g_assert_true (lrg_car_electrics_remove_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_SHORT, LRG_CAR_LOAD_REVERSE, 0));
	g_assert_true (lrg_car_electrics_remove_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_BRAKE, 0));
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_BRAKE], >, 0.5);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_REVERSE], >, 0.5);
	close_bench (&bench);

	/* one that is too small for what hangs on it */
	open_bench (&bench, 12.0, WARM);
	bench.spec.fuses[LRG_CAR_LOAD_BLOWER] = 5.0;
	make (&bench);
	bench.in.want[LRG_CAR_LOAD_BLOWER] = 1.0;
	play (&bench, 60.0, STEP);
	g_assert_true (lrg_car_electrics_has_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_FUSE, LRG_CAR_LOAD_BLOWER, 0));
	close_bench (&bench);
}

/* None of them blows a fuse that is as made, whatever is on, in a car and in a truck. */
static void
test_holds (void)
{
	guint k;

	for (k = 0; k < 4; k++)
	{
		g_auto(GStrv) faults = NULL;
		Bench         bench;
		guint         i;

		open_bench (&bench, k % 2 == 0 ? 12.0 : 24.0, WARM);
		if (k > 1)
			for (i = 0; i < LRG_CAR_LOAD_LAST; i++)
				if (lrg_car_electrics_count_bulbs ((LrgCarLoad) i) > 0)
					bench.spec.led |= 1u << i;
		make (&bench);
		bench.in.ignition = TRUE;
		bench.in.rpm = 2500.0;
		for (i = LRG_CAR_LOAD_SIDE; i < LRG_CAR_LOAD_LAST; i++)
			bench.in.want[i] = 1.0;
		play (&bench, memcheck () ? 5.0 : 120.0, 1.0 / 30.0);
		faults = lrg_car_electrics_list_faults (bench.is);
		g_assert_cmpstr (faults[0], ==, NULL);
		close_bench (&bench);
	}
}

/* each by its name: it is there, it does something, it is listed, and it can be repaired */
static void
test_names (void)
{
	static const gchar *const bad[] = { "", "fuse", "fuse:", "fuse:starter", "fuse:nothing", "cut:low:1", "bulb:low", "bulb:low:2", "bulb:horn:0", "bulb:low:-1", "bulb:low:x",
		                                "belt:low", "bulb:low:0:0", "rust" };
	g_auto(GStrv)             all = lrg_car_electrics_list_possible_faults ();
	Bench                     bench;
	guint                     i, k;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		g_test_message ("%s", bad[i]);
		g_assert_false (lrg_car_electrics_add_fault_by_name (bench.is, bad[i], &error));
		g_assert_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_NAME);
		g_assert_false (lrg_car_electrics_remove_fault_by_name (bench.is, bad[i], NULL));
	}
	g_assert_cmpuint (g_strv_length (all), >, 50);
	bench.in.ignition = TRUE;
	bench.in.rpm = 2000.0;
	for (i = LRG_CAR_LOAD_SIDE; i < LRG_CAR_LOAD_LAST; i++)
		bench.in.want[i] = i == LRG_CAR_LOAD_LEFT || i == LRG_CAR_LOAD_RIGHT ? 0.0 : 1.0;
	for (i = 0; all[i] != NULL; i++)
	{
		g_auto(GStrv)     now = NULL;
		g_auto(GStrv)     none = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, all[i], &error));
		g_assert_no_error (error);
		/* twice is once */
		g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, all[i], NULL));
		now = lrg_car_electrics_list_faults (bench.is);
		g_assert_true (g_strv_contains ((const gchar *const *) now, all[i]));
		play (&bench, 0.05, STEP);
		g_assert_true (lrg_car_electrics_remove_fault_by_name (bench.is, all[i], NULL));
		g_assert_true (lrg_car_electrics_remove_fault_by_name (bench.is, all[i], NULL));
		lrg_car_electrics_repair (bench.is);
		none = lrg_car_electrics_list_faults (bench.is);
		g_assert_cmpstr (none[0], ==, NULL);
	}
	/* as good as new after all that */
	play (&bench, 2.0, STEP);
	for (k = LRG_CAR_LOAD_SIDE; k < LRG_CAR_LOAD_LAST; k++)
		if (bench.in.want[k] > 0.0)
			g_assert_cmpfloat (bench.out.lit[k], >, 0.4);
	g_assert_false (lrg_car_electrics_add_fault (bench.is, (LrgCarElectricsFault) 99, LRG_CAR_LOAD_LOW, 0));
	g_assert_false (lrg_car_electrics_has_fault (bench.is, LRG_CAR_ELECTRICS_FAULT_BULB, LRG_CAR_LOAD_LAST, 0));
	close_bench (&bench);

	/* a car that does not have it */
	open_bench (&bench, 12.0, WARM);
	bench.spec.converter = TRUE;
	bench.spec.starter_torque = 0.0;
	bench.spec.watts[LRG_CAR_LOAD_REAR_HEATER] = 0.0;
	make (&bench);
	for (i = 0; i < 3; i++)
	{
		static const gchar *const missing[] = { "belt", "cut:starter", "fuse:rear-heater" };
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_car_electrics_add_fault_by_name (bench.is, missing[i], &error));
		g_assert_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_NAME);
	}
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_REAR_HEATER), ==, 0.0);
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_STARTER), ==, 0.0);
	close_bench (&bench);
}

static void
test_what_faults_do (void)
{
	Bench bench;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	bench.in.ignition = TRUE;
	bench.in.rpm = 2000.0;
	bench.in.want[LRG_CAR_LOAD_LOW] = bench.in.want[LRG_CAR_LOAD_HORN] = bench.in.want[LRG_CAR_LOAD_FUEL_PUMP] = 1.0;
	play (&bench, 1.0, STEP);
	g_assert_false (bench.out.warning);
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_STARTER), >, 0.95);
	/* one lamp of two */
	g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, "bulb:low:0", NULL));
	g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, "cut:horn", NULL));
	play (&bench, 1.0, STEP);
	g_assert_cmpfloat (lrg_car_electrics_get_bulb (bench.is, LRG_CAR_LOAD_LOW, 0), ==, 0.0);
	g_assert_cmpfloat (lrg_car_electrics_get_bulb (bench.is, LRG_CAR_LOAD_LOW, 1), >, 0.8);
	g_assert_cmpfloat (bench.out.lit[LRG_CAR_LOAD_HORN], ==, 0.0);
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_HORN), ==, 0.0);
	/* no belt: the lamp with the battery, and it goes on for as long as that lasts */
	g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, "belt", NULL));
	play (&bench, 1.0, STEP);
	g_assert_true (bench.out.warning);
	g_assert_cmpfloat (bench.out.torque, ==, 0.0);
	g_assert_true (bench.out.sparks);
	g_assert_true (lrg_car_electrics_remove_fault_by_name (bench.is, "belt", NULL));
	g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, "alternator", NULL));
	play (&bench, 1.0, STEP);
	g_assert_true (bench.out.warning);
	/* its belt still turns it */
	g_assert_cmpfloat_with_epsilon (bench.out.torque, 0.3, 1e-9);
	/* nothing for the engine: it goes out after a tenth of a second and not before */
	g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, "fuse:fuel-pump", NULL));
	play (&bench, 0.05, STEP);
	g_assert_true (bench.out.sparks);
	play (&bench, 0.1, STEP);
	g_assert_false (bench.out.sparks);
	lrg_car_electrics_repair (bench.is);
	play (&bench, 0.1, STEP);
	g_assert_true (bench.out.sparks);
	g_assert_false (bench.out.warning);
	/* no wire, no starter */
	bench.in.rpm = 0.0;
	bench.in.want[LRG_CAR_LOAD_STARTER] = 1.0;
	g_assert_true (lrg_car_electrics_add_fault_by_name (bench.is, "cut:starter", NULL));
	play (&bench, 0.5, STEP);
	g_assert_cmpfloat (bench.out.starter, <, 1e-3);
	g_assert_cmpfloat (lrg_car_electrics_get_ready (bench.is, LRG_CAR_LOAD_STARTER), ==, 0.0);
	close_bench (&bench);
}

static void
test_flood (void)
{
	const gdouble depths[] = { -1.0, 0.3, 0.5, 0.7, 1.0 };
	guint         i, before = 0;

	for (i = 0; i < G_N_ELEMENTS (depths); i++)
	{
		g_auto(GStrv) names = NULL;
		Bench         bench;
		guint         n;

		open_bench (&bench, 12.0, WARM);
		make (&bench);
		n = lrg_car_electrics_flood (bench.is, depths[i]);
		names = lrg_car_electrics_list_faults (bench.is);
		g_assert_cmpuint (n, ==, g_strv_length (names));
		g_assert_cmpuint (n, >=, before);
		/* the same water does nothing more */
		g_assert_cmpuint (lrg_car_electrics_flood (bench.is, depths[i]), ==, 0);
		if (depths[i] < 0.4)
			g_assert_cmpuint (n, ==, 0);
		if (depths[i] >= 0.5)
			g_assert_true (g_strv_contains ((const gchar *const *) names, "alternator"));
		before = n;
		close_bench (&bench);
	}
	g_assert_cmpuint (before, >, 8);
}

/* ==========================================================================
 * Steps and states
 * ========================================================================== */

/* the same at any step, and with input that is rubbish */
static void
test_steps (void)
{
	static const gdouble steps[] = { 1.0 / 240.0, 1.0 / 60.0, 1.0 / 30.0, 0.1 };
	gdouble              volts[4], charge[4], low[4], torque[4];
	guint                i, k;

	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		Bench bench;

		open_bench (&bench, 12.0, WARM);
		bench.spec.charge = 0.7;
		make (&bench);
		bench.in.ignition = TRUE;
		bench.in.want[LRG_CAR_LOAD_LOW] = bench.in.want[LRG_CAR_LOAD_BLOWER] = 1.0;
		play (&bench, 60.0, steps[i]);
		bench.in.rpm = 900.0;
		play (&bench, 120.0, steps[i]);
		volts[i] = bench.out.volts;
		charge[i] = bench.out.battery;
		low[i] = bench.out.lit[LRG_CAR_LOAD_LOW];
		torque[i] = bench.out.torque;
		g_assert_cmpfloat_with_epsilon (volts[i], volts[0], 0.02);
		g_assert_cmpfloat_with_epsilon (charge[i], charge[0], 1e-3);
		g_assert_cmpfloat_with_epsilon (low[i], low[0], 0.01);
		g_assert_cmpfloat_with_epsilon (torque[i], torque[0], 0.1);

		for (k = 0; k < LRG_CAR_LOAD_LAST; k++)
			bench.in.want[k] = k % 3 == 0 ? NAN : k % 3 == 1 ? -INFINITY : INFINITY;
		bench.in.rpm = NAN;
		bench.in.drive_charge = NAN;
		bench.in.temperature = INFINITY;
		play (&bench, 5.0, steps[i]);
		lrg_car_electrics_step (bench.is, &bench.in, NAN, NULL);
		lrg_car_electrics_step (bench.is, &bench.in, -1.0, &bench.out);
		g_assert_true (isfinite (bench.out.volts) && isfinite (bench.out.amps) && isfinite (bench.out.torque));
		for (k = 0; k < LRG_CAR_LOAD_LAST; k++)
			g_assert_true (bench.out.lit[k] >= 0.0 && bench.out.lit[k] <= 1.0);
		close_bench (&bench);
	}
}

static void
stir (Bench *bench,
      GRand *dice)
{
	guint i;

	for (i = 0; i < LRG_CAR_LOAD_LAST; i++)
		bench->in.want[i] = g_rand_int_range (dice, 0, 3) == 0 ? g_rand_double (dice) : 0.0;
	bench->in.ignition = g_rand_int_range (dice, 0, 4) > 0;
	bench->in.rpm = g_rand_double_range (dice, 0.0, 5000.0);
	bench->in.temperature = g_rand_double_range (dice, 240.0, 320.0);
}

static void
test_goes_on (void)
{
	g_autoptr(GRand) dice = g_rand_new_with_seed (12);
	Bench            a, b;
	guint            i;

	open_bench (&a, 12.0, WARM);
	a.spec.led = 1u << LRG_CAR_LOAD_BRAKE;
	make (&a);
	/* the other one is another car altogether */
	open_bench (&b, 24.0, 250.0);
	b.spec.converter = TRUE;
	make (&b);
	for (i = 0; i < 24; i++)
	{
		g_autoptr(GBytes) was = NULL;
		g_autoptr(GBytes) same = NULL;
		g_autoptr(GBytes) first = NULL;
		g_autoptr(GBytes) second = NULL;
		g_autoptr(GError) error = NULL;

		if (i == 8)
			g_assert_true (lrg_car_electrics_add_fault_by_name (a.is, "short:wipers", NULL));
		if (i == 12)
			g_assert_true (lrg_car_electrics_jump (a.is, 14.0, 0.02));
		stir (&a, dice);
		play (&a, 1.0 + i % 3, STEP);
		was = save (a.is);
		g_assert_true (load (b.is, was, &error));
		g_assert_no_error (error);
		same = save (b.is);
		g_assert_true (g_bytes_equal (was, same));
		stir (&a, dice);
		b.in = a.in;
		play (&a, 2.0, STEP);
		play (&b, 2.0, STEP);
		first = save (a.is);
		second = save (b.is);
		g_assert_true (g_bytes_equal (first, second));
		g_assert_true (memcmp (&a.out, &b.out, sizeof a.out) == 0);
	}
	close_bench (&a);
	close_bench (&b);
}

static void
test_damaged (void)
{
	g_autoptr(GRand)  dice = g_rand_new_with_seed (13);
	g_autoptr(GBytes) state = NULL;
	Bench             bench;
	const guint8     *data;
	gsize             size;
	guint             i, refused = 0;

	open_bench (&bench, 12.0, WARM);
	make (&bench);
	bench.in.want[LRG_CAR_LOAD_LOW] = 1.0;
	play (&bench, 1.0, STEP);
	state = save (bench.is);
	data = g_bytes_get_data (state, &size);
	for (i = 0; i < 600; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		/* most of it is that of the wiring, which has tests of its own */
		const gsize        within = i % 2 == 0 ? 2000 : size;
		const gsize        ends = i % 5 == 0 ? (gsize) g_rand_int_range (dice, 0, (gint32) size) : size;
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GError)  error = NULL;

		bad[g_rand_int_range (dice, 0, (gint32) within)] ^= (guint8) (1u << g_rand_int_range (dice, 0, 8));
		piece = g_bytes_new (bad, ends);
		if (load (bench.is, piece, &error))
		{
			play (&bench, 2.0 * STEP, STEP);
			g_assert_true (isfinite (bench.out.volts));
			g_assert_true (load (bench.is, state, NULL));
		}
		else
		{
			g_autoptr(GBytes) still = save (bench.is);

			g_assert_nonnull (error);
			g_assert_true (g_bytes_equal (still, state));
			refused++;
		}
	}
	g_assert_cmpuint (refused, >, 100);
	/* another version */
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GError)  error = NULL;

		bad[0] = 77;
		piece = g_bytes_new (bad, size);
		g_assert_false (load (bench.is, piece, &error));
		g_assert_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_STATE);
	}
	close_bench (&bench);
}

/* ==========================================================================
 * In a car
 * ========================================================================== */

static LrgCarElectrics *
get_electrics (TestCar *car)
{
	return (LrgCarElectrics *) lrg_motor_vehicle_component_get_system (car->is, LRG_VEHICLE_SYSTEM_ELECTRIC);
}

/* a night with the lights on, and what one does in the morning */
static void
test_in_a_car (void)
{
	TestCar          car;
	LrgCarReading    now;
	LrgCarElectrics *is;

	test_car_open (&car, "electrics: {capacity: 60, watts: {horn: 80}}\n", "car-electric");
	is = get_electrics (&car);
	g_assert_nonnull (is);
	test_car_play (&car, 120);
	test_car_read (&car, &now);
	g_assert_true (now.motor.running);
	g_assert_cmpfloat_with_epsilon (now.volts, 14.3, 0.2);
	g_assert_cmpfloat (now.amps, >, 0.0);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_BATTERY, ==, 0);
	g_assert_cmpfloat (lrg_motor_vehicle_get_accessory_torque (car.vehicle, LRG_MOTOR_ACCESSORY_ALTERNATOR), >, 1.0);

	g_object_set (car.is, "ignition", FALSE, "lights", LRG_CAR_LIGHTS_LOW, NULL);
	test_car_play (&car, 120);
	test_car_read (&car, &now);
	g_assert_false (now.motor.running);
	g_assert_cmpfloat (now.amps, <, -8.0);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_LOW], >, 0.5);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_LOW], <, 0.9);
	lrg_car_electrics_set_charge (is, 0.0);
	g_object_set (car.is, "ignition", TRUE, "starter", TRUE, NULL);
	test_car_play (&car, 180);
	test_car_read (&car, &now);
	g_assert_false (now.motor.running);
	g_assert_cmpfloat (now.motor.rpm, <, 5.0);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_LOW], <, 0.01);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_BATTERY, !=, 0);
	g_assert_true (lrg_car_electrics_jump (is, 14.0, 0.01));
	test_car_play (&car, 180);
	test_car_read (&car, &now);
	g_assert_true (now.motor.running);
	g_assert_true (lrg_car_electrics_jump (is, 0.0, 0.0));
	g_object_set (car.is, "starter", FALSE, NULL);
	test_car_play (&car, 120);
	test_car_read (&car, &now);
	g_assert_true (now.motor.running);
	g_assert_cmpfloat (now.amps, >, 10.0);

	/* no fuel, no spark */
	g_assert_true (lrg_car_electrics_add_fault_by_name (is, "cut:fuel-pump", NULL));
	test_car_play (&car, 30);
	test_car_read (&car, &now);
	g_assert_false (now.motor.running);
	/* switched off, all is well and nothing is held back */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_ELECTRIC, LRG_SUBSTANCE_SWITCH_OFF);
	g_object_set (car.is, "starter", TRUE, NULL);
	test_car_play (&car, 90);
	test_car_read (&car, &now);
	g_assert_null (get_electrics (&car));
	g_assert_true (now.motor.running);
	g_assert_cmpfloat (now.volts, ==, 14.2);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_LOW], ==, 1.0);
	g_assert_cmpfloat (lrg_motor_vehicle_get_accessory_torque (car.vehicle, LRG_MOTOR_ACCESSORY_ALTERNATOR), ==, 0.0);
	test_car_close (&car);
}

/* A belt that takes something takes it from the engine, and 0 is as if it were not there. */
static void
test_accessories (void)
{
	gdouble speed[3];
	guint   i;

	for (i = 0; i < 3; i++)
	{
		TestCar       car;
		LrgCarReading now;
		guint         k;

		test_car_open (&car, NULL, NULL);
		g_object_set (car.is, "throttle", 0.5f, NULL);
		for (k = 0; k < 300; k++)
		{
			if (i > 0)
			{
				lrg_motor_vehicle_set_accessory_torque (car.vehicle, LRG_MOTOR_ACCESSORY_FAN, i == 1 ? 0.0 : 10.0);
				lrg_motor_vehicle_set_accessory_torque (car.vehicle, LRG_MOTOR_ACCESSORY_COOLER, i == 1 ? NAN : 15.0);
			}
			test_car_play (&car, 1);
		}
		test_car_read (&car, &now);
		speed[i] = now.motor.speed;
		g_assert_cmpfloat (lrg_motor_vehicle_get_accessory_torque (car.vehicle, LRG_MOTOR_ACCESSORY_COOLER), ==, i == 2 ? 15.0 : 0.0);
		g_assert_cmpfloat (lrg_motor_vehicle_get_accessory_torque (car.vehicle, LRG_MOTOR_ACCESSORY_AIR), ==, 0.0);
		test_car_close (&car);
	}
	g_assert_cmpfloat (speed[0], ==, speed[1]);
	g_assert_cmpfloat (speed[2], <, 0.97 * speed[0]);
	g_assert_true (g_type_is_a (LRG_TYPE_MOTOR_ACCESSORY, G_TYPE_ENUM));
}

static LrgMotorVehicleDef *
read_def (const gchar  *mass,
          const gchar  *electrics,
          GError      **error)
{
	g_autofree gchar *text = g_strdup_printf ("mass: %s\ncenter: [0, 0.5, 0]\n%s\naxles: [{along: 1, driven: true}, {along: -1}]\n", mass, electrics);

	return lrg_motor_vehicle_def_new_from_data (text, -1, NULL, error);
}

static void
test_files (void)
{
	static const gchar *const bad[][2] = {
		{ "electrics: {vots: 12}", "/electrics/vots" }, { "electrics: {volts: 18}", "/electrics/volts" }, { "electrics: {charge: 2}", "/electrics/charge" },
		{ "electrics: 7", "/electrics" }, { "electrics: {watts: {starter: 5}}", "/electrics/watts/starter" }, { "electrics: {watts: {horn: loud}}", "/electrics/watts/horn" },
		{ "electrics: {fuses: {low: 0}}", "/electrics/fuses/low" }, { "electrics: {led: [horn]}", "/electrics/led" }, { "electrics: {led: [lamp]}", "/electrics/led" },
		{ "electrics: {led: 3}", "/electrics/led" }, { "electrics: {faults: [rust]}", "/electrics/faults" }, { "electrics: {faults: belt}", "/electrics/faults" },
		{ "electrics: {regulator: 10}", "/electrics/regulator" }, { "electrics: {watts: {low: 0.001}}", "watts" }
	};
	static const gchar good[] =
		"electrics:\n"
		"  capacity: 70\n"
		"  charge: 0.8\n"
		"  worn: 0.2\n"
		"  alternator: 150\n"
		"  alternator_ratio: 3\n"
		"  regulator: 14.4\n"
		"  led: [side, brake]\n"
		"  watts: {side: 8, rear-heater: 0}\n"
		"  fuses: {horn: 20}\n"
		"  ignition: 50\n"
		"  standby: 0.03\n"
		"  faults: [\"bulb:low:0\", old]\n";
	TestCar             car;
	LrgCarElectricsSpec is;
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (read_def ("900", bad[i][0], &error));
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
		g_assert_nonnull (strstr (error->message, bad[i][1]));
	}
	test_car_open (&car, good, "car-electric");
	lrg_car_electrics_get_spec (get_electrics (&car), &is);
	g_assert_cmpfloat (is.capacity, ==, 70.0);
	/* a bigger one gives more */
	g_assert_cmpfloat (is.cold_amps, ==, 630.0);
	g_assert_cmpfloat (is.watts[LRG_CAR_LOAD_SIDE], ==, 8.0);
	g_assert_cmpfloat (is.watts[LRG_CAR_LOAD_REAR_HEATER], ==, 0.0);
	g_assert_cmpfloat (is.fuses[LRG_CAR_LOAD_HORN], ==, 20.0);
	g_assert_cmpuint (is.led, ==, (1u << LRG_CAR_LOAD_SIDE) | (1u << LRG_CAR_LOAD_BRAKE));
	g_assert_cmpfloat (is.volts, ==, 12.0);
	g_assert_true (lrg_car_electrics_has_fault (get_electrics (&car), LRG_CAR_ELECTRICS_FAULT_BULB, LRG_CAR_LOAD_LOW, 0));
	g_assert_true (lrg_car_electrics_has_fault (get_electrics (&car), LRG_CAR_ELECTRICS_FAULT_OLD, LRG_CAR_LOAD_STARTER, 0));
	test_car_close (&car);

	/* all of them */
	test_car_open (&car, "electrics: {led: true}\n", "car-electric");
	lrg_car_electrics_get_spec (get_electrics (&car), &is);
	g_assert_cmpuint (is.led, ==, 0xfeu);
	test_car_close (&car);

	/* without an engine: no belt and no starter, and the battery that drives it charges */
	test_car_open (&car, NULL, "car-electric");
	{
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) def = read_def ("1500", "motor: {peak_torque: 300, limit_rpm: 12000, peak_power: 120, battery: 50}", &error);

		g_assert_no_error (error);
		lrg_motor_vehicle_component_set_def (car.is, def);
		car.vehicle = lrg_motor_vehicle_component_get_vehicle (car.is);
	}
	lrg_car_electrics_get_spec (get_electrics (&car), &is);
	g_assert_true (is.converter);
	g_assert_cmpfloat (is.starter_torque, ==, 0.0);
	{
		LrgCarReading now;

		test_car_play (&car, 60);
		test_car_read (&car, &now);
		g_assert_cmpfloat_with_epsilon (now.volts, 14.3, 0.2);
		g_assert_true (now.motor.running);
		g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_BATTERY, ==, 0);
	}
	test_car_close (&car);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

	g_test_add_func ("/car-electrics/spec", test_spec);
	g_test_add_func ("/car-electrics/rest", test_rest);
	g_test_add_func ("/car-electrics/cold-amps", test_cold_amps);
	g_test_add_func ("/car-electrics/lights-left-on", test_lights_left_on);
	g_test_add_func ("/car-electrics/help", test_help);
	g_test_add_func ("/car-electrics/cools", test_cools);
	g_test_add_func ("/car-electrics/alternator", test_alternator);
	g_test_add_func ("/car-electrics/starter", test_starter);
	g_test_add_func ("/car-electrics/lamps", test_lamps);
	g_test_add_func ("/car-electrics/motors", test_motors);
	g_test_add_func ("/car-electrics/blinking", test_blinking);
	g_test_add_func ("/car-electrics/fuses", test_fuses);
	g_test_add_func ("/car-electrics/holds", test_holds);
	g_test_add_func ("/car-electrics/names", test_names);
	g_test_add_func ("/car-electrics/what-faults-do", test_what_faults_do);
	g_test_add_func ("/car-electrics/flood", test_flood);
	g_test_add_func ("/car-electrics/steps", test_steps);
	g_test_add_func ("/car-electrics/goes-on", test_goes_on);
	g_test_add_func ("/car-electrics/damaged", test_damaged);
	g_test_add_func ("/car-electrics/in-a-car", test_in_a_car);
	g_test_add_func ("/car-electrics/accessories", test_accessories);
	g_test_add_func ("/car-electrics/files", test_files);
	return g_test_run ();
}
