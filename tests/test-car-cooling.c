/* test-car-cooling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCooling beside printed numbers of coolant and of common cars, and in a car.
 */

#include "lrg-test-car.h"
#include "lrg-test-stateful.h"

/* A common car of 2.0 l at 50 km/h: 1.9 kg/h of petrol, of which some 8.5 kW warm it. */
static LrgCoolingInput
in_town (gdouble outside)
{
	LrgCoolingInput in = { 8500.0, 2000.0, 1.0, TRUE, 1.0, 14.0, outside, 0.0, 0.0 };

	return in;
}

static LrgCoolingInput
idling (gdouble outside)
{
	LrgCoolingInput in = { 3300.0, 750.0, 1.0, TRUE, 1.0, 0.0, outside, 0.0, 0.0 };

	return in;
}

static LrgCooling *
new_at (gdouble temperature)
{
	g_autoptr(GError) error = NULL;
	LrgCoolingSpec    spec;
	LrgCooling       *self;

	lrg_cooling_spec_init (&spec, NULL);
	self = lrg_cooling_new (&spec, temperature, &error);
	g_assert_no_error (error);
	return self;
}

static void
go (LrgCooling            *self,
    const LrgCoolingInput *in,
    gdouble                seconds,
    LrgCoolingOutput      *out)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 10.0 + 0.5); i++)
		lrg_cooling_step (self, in, 0.1, out);
}

/* s until the gauge shows @is; -1 when it does not within an hour */
static gdouble
wait_for (LrgCooling            *self,
          const LrgCoolingInput *in,
          gdouble                is,
          LrgCoolingOutput      *out)
{
	guint i;

	for (i = 0; i < 36000; i++)
	{
		lrg_cooling_step (self, in, 0.1, out);
		if (out->coolant >= is)
			return i * 0.1;
	}
	return -1.0;
}

static void
test_coolant (void)
{
	/* ASHRAE, as the Engineering ToolBox prints it */
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_freezing_point (0.0), 0.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_freezing_point (0.3), -13.7, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_freezing_point (0.5), -36.8, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_freezing_point (0.45), -30.15, 1e-9);
	/* steam tables: 100 °C at 101.325 kPa, 120.2 at 200 kPa, 95.0 at 84.6 kPa */
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_boiling_point (0.0, 101325.0), 100.0, 0.4);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_boiling_point (0.0, 200000.0), 120.2, 0.6);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_boiling_point (0.0, 84600.0), 95.0, 0.4);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_boiling_point (0.5, 101325.0), 107.2, 0.5);
	/* Prestone prints 265 °F, 129 °C, for one half under a cap of 15 psi */
	g_assert_cmpfloat_with_epsilon (lrg_cooling_get_boiling_point (0.5, 101325.0 + 103400.0), 129.0, 2.0);
	g_assert_true (isfinite (lrg_cooling_get_boiling_point (NAN, NAN)));
	g_assert_true (isfinite (lrg_cooling_get_freezing_point (NAN)));
}

static void
test_warm_up (void)
{
	const gdouble outside[] = { 20.0, -10.0 };
	/* min to 80 °C in town: 6 to 10 on a mild day, half as long again and more in frost */
	const gdouble least[] = { 5.0, 7.0 }, most[] = { 10.0, 16.0 };
	guint         i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgCooling) self = new_at (outside[i]);
		g_autoptr(LrgCooling) stands = new_at (outside[i]);
		const LrgCoolingInput in = in_town (outside[i]), idle = idling (outside[i]);
		LrgCoolingOutput      out;
		gdouble               minutes = wait_for (self, &in, 80.0, &out) / 60.0;

		g_test_message ("from %g °C: 80 °C after %.1f min in town, %.1f idling", outside[i], minutes, wait_for (stands, &idle, 80.0, &out) / 60.0);
		g_assert_cmpfloat (minutes, >, least[i]);
		g_assert_cmpfloat (minutes, <, most[i]);
		go (self, &in, 1200.0, &out);
		g_test_message ("then %.1f °C, thermostat %.2f, radiator %.1f °C, block %.1f, %.0f kPa", out.coolant, out.thermostat, out.radiator, out.block, out.pressure);
		/* the thermostat holds it */
		g_assert_cmpfloat (out.coolant, >, 85.0);
		g_assert_cmpfloat (out.coolant, <, 98.0);
		g_assert_false (out.warns);
		g_assert_false (out.boils);
		g_assert_cmpfloat (out.strength, ==, 1.0);
		g_assert_cmpfloat (out.warmth, ==, 1.0);
	}
}

static void
test_uphill (void)
{
	g_autoptr(LrgCooling) self = new_at (90.0);
	/* 60 kW up a mountain at 90 km/h and 35 °C: 46 kW into the coolant */
	LrgCoolingInput       in = { 46e3, 4000.0, 1.0, TRUE, 1.0, 25.0, 35.0, 0.0, 0.0 };
	LrgCoolingOutput      out;

	go (self, &in, 1800.0, &out);
	g_test_message ("uphill: coolant %.1f, radiator %.1f, block %.1f, fan %.1f, %.1f kW, %.0f kPa", out.coolant, out.radiator, out.block, out.fan, out.radiator_heat / 1e3, out.pressure);
	g_assert_cmpfloat (out.coolant, >, 92.0);
	g_assert_cmpfloat (out.coolant, <, 112.0);
	g_assert_false (out.warns);
	g_assert_false (out.boils);
	{
		/* with all its power at 180 km/h, for as long as the road goes on */
		g_autoptr(LrgCooling) races = new_at (90.0);
		LrgCoolingInput       all = { 0.0, 6000.0, 1.0, TRUE, 1.0, 50.0, 35.0, 0.0, 0.0 };
		LrgCoolingSpec        spec;
		LrgCoolingOutput      did;

		lrg_cooling_get_spec (races, &spec);
		/* 14 K through the pump is how it was laid out */
		all.heat = spec.pump_flow * 3700.0 * 14.0;
		go (races, &all, 1800.0, &did);
		g_test_message ("all power, %.0f kW: coolant %.1f, radiator %.1f, block %.1f", all.heat / 1e3, did.coolant, did.radiator, did.block);
		g_assert_cmpfloat (did.coolant, <, 115.0);
		g_assert_false (did.boils);
	}
	/* all of it goes out by the radiator but what the block loses */
	g_assert_cmpfloat (out.radiator_heat, >, 0.9 * in.heat);
	g_assert_cmpfloat (out.radiator_heat, <, in.heat);
	/* what flows carries what it takes: a kilogram has 3.7 kJ/K */
	g_assert_cmpfloat_with_epsilon (out.flow * out.thermostat * 3700.0 * (out.coolant - out.radiator) / out.radiator_heat, 1.0, 0.03);
}

/* In a jam at 35 °C the fan holds it; without one it boils over and then breaks. */
static void
test_jam (void)
{
	g_autoptr(LrgCooling) self = new_at (90.0);
	LrgCoolingInput       in = idling (35.0);
	LrgCoolingOutput      out;
	gdouble               first = -1.0, seized = -1.0, gone = -1.0;
	guint                 i, turned = 0;

	go (self, &in, 1200.0, &out);
	for (i = 0; i < 12000; i++)
	{
		const gboolean was = out.fan_wanted;

		lrg_cooling_step (self, &in, 0.1, &out);
		turned += out.fan_wanted && !was;
		g_assert_cmpfloat (out.coolant, <, 101.0);
	}
	g_test_message ("the fan came on %u times in 20 min", turned);
	g_assert_cmpuint (turned, >, 2);

	lrg_cooling_set_condition (self, LRG_COOLING_PART_FAN, 0.0);
	for (i = 0; i < 72000 && seized < 0.0; i++)
	{
		lrg_cooling_step (self, &in, 0.1, &out);
		if (out.boils && first < 0.0)
		{
			g_test_message ("boils at %.1f °C", out.coolant);
			g_assert_true (out.warns);
			first = i * 0.1;
		}
		if (lrg_cooling_get_condition (self, LRG_COOLING_PART_GASKET) <= 0.0 && gone < 0.0)
		{
			/* a driver who goes on in spite of the lamp */
			gone = i * 0.1;
			in = in_town (35.0);
		}
		if (out.seized)
			seized = i * 0.1;
	}
	g_test_message ("boils after %.1f min, gasket after %.1f, seized after %.1f, level %.2f", first / 60.0, gone / 60.0, seized / 60.0, out.level);
	g_assert_cmpfloat (first, >, 180.0);
	g_assert_cmpfloat (first, <, 1800.0);
	g_assert_cmpfloat (gone, >, first);
	g_assert_cmpfloat (seized, >, gone);
	g_assert_cmpfloat (out.strength, ==, 0.0);
	/* only a new block helps */
	lrg_cooling_repair (self, LRG_COOLING_PART_FAN);
	lrg_cooling_set_temperature (self, 20.0);
	lrg_cooling_step (self, &in, 0.1, &out);
	g_assert_true (out.seized);
	lrg_cooling_repair (self, LRG_COOLING_PART_LAST);
	(void) lrg_cooling_fill (self, 100.0, 0.5, 20.0);
	lrg_cooling_step (self, &in, 0.1, &out);
	g_assert_false (out.seized);
	g_assert_cmpfloat (out.strength, ==, 1.0);
}

static void
test_parts (void)
{
	LrgCoolingInput  town = in_town (0.0);
	LrgCoolingOutput out, other;
	guint            i;

	{
		/* stuck open it never gets warm on a cold day, stuck closed it gets too hot */
		g_autoptr(LrgCooling) open = new_at (0.0);
		g_autoptr(LrgCooling) closed = new_at (0.0);

		lrg_cooling_set_stuck (open, 1.0);
		lrg_cooling_set_stuck (closed, 0.0);
		g_assert_cmpfloat (lrg_cooling_get_condition (open, LRG_COOLING_PART_THERMOSTAT), ==, 0.0);
		go (open, &town, 2400.0, &out);
		go (closed, &town, 2400.0, &other);
		g_test_message ("thermostat stuck open %.1f °C, closed %.1f °C", out.coolant, other.coolant);
		g_assert_cmpfloat (out.coolant, <, 60.0);
		g_assert_cmpfloat (out.thermostat, ==, 1.0);
		g_assert_true (other.boils);
		lrg_cooling_repair (closed, LRG_COOLING_PART_THERMOSTAT);
		go (closed, &town, 600.0, &other);
		g_assert_cmpfloat (other.coolant, <, 98.0);
		/* what is only worn still works; what is at 0 stays where it is */
		lrg_cooling_set_condition (closed, LRG_COOLING_PART_THERMOSTAT, 0.5);
		go (closed, &town, 60.0, &out);
		lrg_cooling_set_condition (closed, LRG_COOLING_PART_THERMOSTAT, 0.0);
		go (closed, &town, 1.0, &out);
		go (closed, &town, 60.0, &other);
		g_assert_cmpfloat (out.thermostat, ==, other.thermostat);
	}
	{
		/* a torn belt stops the pump: the metal gets hotter than the gauge says */
		g_autoptr(LrgCooling) self = new_at (90.0);

		town.belt = 0.0;
		go (self, &town, 300.0, &out);
		g_test_message ("belt torn: coolant %.1f, block %.1f after 5 min", out.coolant, out.block);
		g_assert_cmpfloat (out.flow, ==, 0.0);
		g_assert_cmpfloat (out.block, >, out.coolant + 5.0);
		town.belt = 1.0;
		/* and a pump that is half gone moves half */
		lrg_cooling_step (self, &town, 0.1, &out);
		lrg_cooling_set_condition (self, LRG_COOLING_PART_PUMP, 0.5);
		lrg_cooling_step (self, &town, 0.1, &other);
		g_assert_cmpfloat_with_epsilon (other.flow / out.flow, 0.5, 1e-3);
	}
	{
		/* without its cap it boils as an open pot does, and on a mountain sooner still */
		g_autoptr(LrgCooling) self = new_at (90.0);

		lrg_cooling_set_condition (self, LRG_COOLING_PART_CAP, 0.0);
		lrg_cooling_step (self, &town, 0.1, &out);
		g_assert_cmpfloat_with_epsilon (out.boiling_point, 107.2, 0.5);
		g_assert_cmpfloat (out.pressure, <=, 1e-9);
		town.pressure = 60000.0;
		lrg_cooling_step (self, &town, 0.1, &out);
		g_assert_cmpfloat_with_epsilon (out.boiling_point, 93.0, 1.0);
		town.pressure = 0.0;
	}
	{
		/* the cabin has what it asks for, and the engine is colder by it */
		g_autoptr(LrgCooling) self = new_at (-10.0);
		g_autoptr(LrgCooling) warm = new_at (-10.0);

		town.outside = -10.0;
		go (self, &town, 420.0, &out);
		town.heater = 4000.0;
		go (warm, &town, 420.0, &other);
		g_test_message ("7 min at -10 °C: %.1f °C, with the heater on %.1f", out.coolant, other.coolant);
		g_assert_cmpfloat (other.coolant, <, out.coolant - 5.0);
		g_assert_cmpfloat (other.heater, ==, 4000.0);
		town.heater = 0.0;
	}
	{
		/* a gasket that is gone burns coolant and costs power */
		g_autoptr(LrgCooling) self = new_at (90.0);

		lrg_cooling_set_condition (self, LRG_COOLING_PART_GASKET, 0.0);
		go (self, &town, 60.0, &out);
		g_assert_cmpfloat (out.burns, >, 0.0);
		g_assert_cmpfloat (out.level, <, 1.0);
		g_assert_cmpfloat_with_epsilon (out.strength, 0.6, 1e-6);
	}
	{
		/* each can be broken and is new after a repair */
		g_autoptr(LrgCooling) self = new_at (20.0);

		for (i = 0; i < LRG_COOLING_PART_LAST; i++)
		{
			g_assert_cmpfloat (lrg_cooling_get_condition (self, (LrgCoolingPart) i), ==, 1.0);
			lrg_cooling_set_condition (self, (LrgCoolingPart) i, 0.25);
			g_assert_cmpfloat (lrg_cooling_get_condition (self, (LrgCoolingPart) i), ==, 0.25);
			lrg_cooling_repair (self, (LrgCoolingPart) i);
			g_assert_cmpfloat (lrg_cooling_get_condition (self, (LrgCoolingPart) i), ==, 1.0);
		}
		lrg_cooling_set_condition (self, LRG_COOLING_PART_FAN, NAN);
		g_assert_cmpfloat (lrg_cooling_get_condition (self, LRG_COOLING_PART_FAN), ==, 0.0);
	}
}

static void
test_leak (void)
{
	g_autoptr(LrgCooling) self = new_at (90.0);
	const LrgCoolingInput in = in_town (20.0);
	LrgCoolingSpec        spec;
	LrgCoolingOutput      out;
	LrgCarLeak            leaks[2];
	gdouble               lost, sum = 0.0;
	guint                 i;

	lrg_cooling_get_spec (self, &spec);
	g_assert_cmpuint (lrg_cooling_get_leaks (self, leaks, 2), ==, 0);
	g_assert_false (lrg_cooling_set_leak (self, LRG_COOLING_PART_PUMP, 1e-6));
	go (self, &in, 600.0, &out);
	/* a square millimetre at some 100 kPa: 0.6 sqrt (2 dp / rho) = 8.5 m/s, 8.5 ml/s */
	g_assert_true (lrg_cooling_set_leak (self, LRG_COOLING_PART_RADIATOR, 1e-6));
	lrg_cooling_step (self, &in, 0.1, &out);
	g_test_message ("1 mm2 at %.0f kPa: %.2f ml/s", out.pressure, out.leaks * 1e3);
	g_assert_cmpfloat_with_epsilon (out.leaks, 0.6e-3 * sqrt (2.0 * out.pressure * 1e3 / 1050.0 + 2.0 * 9.81 * 0.4), 2e-4);
	g_assert_cmpuint (lrg_cooling_get_leaks (self, leaks, 2), ==, 1);
	g_assert_cmpstr (leaks[0].liquid, ==, "coolant");
	g_assert_cmpfloat (leaks[0].rate, ==, out.leaks);
	g_assert_cmpfloat (leaks[0].place[0], ==, spec.radiator_place[0]);
	g_assert_true (lrg_cooling_set_leak (self, LRG_COOLING_PART_HOSE, 3e-6));
	lrg_cooling_step (self, &in, 0.1, &out);
	g_assert_cmpuint (lrg_cooling_get_leaks (self, leaks, 2), ==, 2);
	g_assert_cmpuint (lrg_cooling_get_leaks (self, leaks, 1), ==, 1);
	g_assert_cmpuint (lrg_cooling_get_leaks (self, NULL, 0), ==, 0);
	/* what runs out is what is missing */
	lost = out.level;
	for (i = 0; i < 600; i++)
	{
		lrg_cooling_step (self, &in, 0.1, &out);
		sum += out.leaks * 0.1;
		g_assert_false (out.boils);
	}
	g_assert_cmpfloat_with_epsilon ((lost - out.level) * spec.volume, sum, 1e-6);
	/* below the hose only the radiator drips */
	go (self, &in, 900.0, &out);
	g_test_message ("after a quarter of an hour level %.2f, coolant %.1f, block %.1f", out.level, out.coolant, out.block);
	g_assert_true (out.warns);
	g_assert_cmpfloat (out.level, <, 0.35);
	g_assert_cmpfloat (out.block, >, spec.gasket_limit);

	/* mended and filled with water it is full again, and freezes sooner */
	lrg_cooling_repair (self, LRG_COOLING_PART_LAST);
	lost = lrg_cooling_get_antifreeze (self);
	(void) lrg_cooling_fill (self, 100.0, 0.0, 15.0);
	lrg_cooling_read (self, &out);
	g_assert_cmpfloat_with_epsilon (out.level, 1.0, 1e-9);
	g_assert_cmpfloat (lrg_cooling_get_antifreeze (self), <, lost);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_fill (self, -1.0, 0.0, 0.0), -1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_cooling_fill (self, 5.0, 0.5, NAN), 1.0, 1e-9);
	g_assert_cmpuint (lrg_cooling_get_leaks (self, leaks, 2), ==, 0);
}

/* A night at -20 °C. */
static void
test_frost (void)
{
	const gdouble   glycol[] = { 0.0, 0.33, 0.5 };
	LrgCoolingInput in = { 0.0, 0.0, 1.0, FALSE, 1.0, 0.0, -20.0, 0.0, 0.0 };
	guint           i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgCooling) self = NULL;
		LrgCoolingSpec        spec;
		LrgCoolingOutput      out;
		guint                 k;

		lrg_cooling_spec_init (&spec, NULL);
		spec.antifreeze = glycol[i];
		self = lrg_cooling_new (&spec, 0.5, NULL);
		for (k = 0; k < 8 * 3600 * 4; k++)
			lrg_cooling_step (self, &in, 0.25, &out);
		g_test_message ("glycol %.2f: %.1f °C, radiator %.2f, frozen %d", glycol[i], out.coolant, lrg_cooling_get_condition (self, LRG_COOLING_PART_RADIATOR), out.frozen);
		g_assert_cmpfloat (out.coolant, <, -15.0);
		g_assert_true (out.frozen == (i < 2));
		/* water bursts it; a third of glycol is slush, which cannot be pumped and breaks nothing */
		g_assert_true ((lrg_cooling_get_condition (self, LRG_COOLING_PART_RADIATOR) <= 0.0) == (i == 0));
		g_assert_true ((lrg_cooling_get_condition (self, LRG_COOLING_PART_HOSE) <= 0.0) == (i == 0));
		/* ice does not run out; when it thaws it does */
		g_assert_cmpfloat (out.leaks, ==, 0.0);
		lrg_cooling_set_temperature (self, 10.0);
		in.outside = 10.0;
		lrg_cooling_step (self, &in, 0.1, &out);
		g_assert_true ((out.leaks > 0.0) == (i == 0));
		in.outside = -20.0;
	}
}

/* The strength of a cold engine falls with the cold, and that of a diesel more. */
static void
test_cold_start (void)
{
	const gdouble   at[] = { 90.0, 20.0, -10.0, -25.0, -40.0 };
	LrgCoolingInput in = { 0 };
	gdouble         last[2] = { 1.0, 1.0 };
	guint           i, k;

	for (i = 0; i < G_N_ELEMENTS (at); i++)
		for (k = 0; k < 2; k++)
		{
			g_autoptr(LrgCooling) self = NULL;
			LrgCombustionSpec     engine;
			LrgCoolingSpec        spec;
			LrgCoolingOutput      out;

			lrg_combustion_spec_init (&engine, k == 0 ? LRG_COMBUSTION_KIND_PETROL : LRG_COMBUSTION_KIND_DIESEL);
			lrg_cooling_spec_init (&spec, &engine);
			g_assert_true (spec.diesel == (k == 1));
			self = lrg_cooling_new (&spec, at[i], NULL);
			in.outside = MIN (at[i], 20.0);
			lrg_cooling_step (self, &in, 0.01, &out);
			g_test_message ("%s at %g °C: %.2f", k == 0 ? "petrol" : "diesel", at[i], out.warmth);
			g_assert_true (i == 0 ? out.warmth == 1.0 : out.warmth < last[k]);
			last[k] = out.warmth;
		}
	/* petrol still starts at -40 °C, the diesel does not: its fuel is wax */
	g_assert_cmpfloat (last[0], >, 0.3);
	g_assert_cmpfloat (last[1], ==, 0.0);
}

static void
test_electric (void)
{
	g_autoptr(LrgCooling) self = NULL;
	LrgCoolingSpec        spec;
	/* 150 kW, 60 kWh; 20 kW at 130 km/h lose 2 kW */
	LrgCoolingInput       in = { 2000.0, 9000.0, 1.0, TRUE, 1.0, 36.0, 30.0, 0.0, 0.0 };
	LrgCoolingOutput      out;

	lrg_cooling_spec_init_electric (&spec, 150e3, 375.0);
	g_assert_true (lrg_cooling_spec_check (&spec, NULL));
	self = lrg_cooling_new (&spec, 30.0, NULL);
	go (self, &in, 7200.0, &out);
	g_test_message ("electric, 130 km/h at 30 °C: %.1f °C, block %.1f", out.coolant, out.block);
	g_assert_cmpfloat (out.block, <, 45.0);
	g_assert_cmpfloat (out.warmth, ==, 1.0);
	/* on a race track it gives less after some laps and breaks nothing */
	in.heat = 25e3;
	in.fan_power = 0.0;
	in.air_speed = 5.0;
	go (self, &in, 3600.0, &out);
	g_test_message ("raced: %.1f °C, strength %.2f", out.block, out.strength);
	g_assert_cmpfloat (out.strength, <, 0.9);
	g_assert_true (out.warns);
	g_assert_false (out.seized);
	g_assert_cmpfloat (lrg_cooling_get_condition (self, LRG_COOLING_PART_BLOCK), ==, 1.0);
	g_assert_cmpfloat (lrg_cooling_get_condition (self, LRG_COOLING_PART_GASKET), ==, 1.0);
}

/* The length of the steps changes little, and no numbers whatever make it lose its mind. */
static void
test_steps (void)
{
	const gdouble    each[] = { 1.0 / 240.0, 1.0 / 60.0, 0.1, 0.25 };
	g_autoptr(GRand) dice = g_rand_new_with_seed (7);
	g_autoptr(LrgCooling) wild = new_at (20.0);
	gdouble          is[G_N_ELEMENTS (each)];
	guint            i, k;

	for (i = 0; i < G_N_ELEMENTS (each); i++)
	{
		g_autoptr(LrgCooling) self = new_at (0.0);
		const LrgCoolingInput in = { 46e3, 4000.0, 1.0, TRUE, 1.0, 25.0, 35.0, 0.0, 0.0 };
		LrgCoolingOutput      out;

		for (k = 0; k < (guint) (180.0 / each[i] + 0.5); k++)
			lrg_cooling_step (self, &in, each[i], &out);
		is[i] = out.coolant;
	}
	g_test_message ("after 3 min by steps of 4, 17, 100, 250 ms: %.2f %.2f %.2f %.2f °C", is[0], is[1], is[2], is[3]);
	for (i = 1; i < G_N_ELEMENTS (each); i++)
		g_assert_cmpfloat_with_epsilon (is[i], is[0], 0.5);
	for (i = 0; i < 60000; i++)
	{
		LrgCoolingInput  in;
		LrgCoolingOutput out;

		in.heat = g_rand_double_range (dice, -1e4, 4e5);
		in.rpm = g_rand_double_range (dice, -100.0, 9000.0);
		in.belt = g_rand_double_range (dice, -1.0, 2.0);
		in.running = g_rand_boolean (dice);
		in.fan_power = i % 97 == 0 ? NAN : g_rand_double (dice);
		in.air_speed = i % 101 == 0 ? INFINITY : g_rand_double_range (dice, -60.0, 60.0);
		in.outside = g_rand_double_range (dice, -60.0, 60.0);
		in.pressure = g_rand_double_range (dice, -1.0, 1.1e5);
		in.heater = g_rand_double_range (dice, -100.0, 2e4);
		if (i % 500 == 0)
			lrg_cooling_set_condition (wild, (LrgCoolingPart) g_rand_int_range (dice, 0, LRG_COOLING_PART_LAST), g_rand_double (dice));
		if (i % 1500 == 0)
			lrg_cooling_repair (wild, LRG_COOLING_PART_LAST);
		if (i % 700 == 0)
			(void) lrg_cooling_fill (wild, g_rand_double_range (dice, -8.0, 8.0), g_rand_double (dice), g_rand_double_range (dice, -40.0, 90.0));
		lrg_cooling_step (wild, &in, g_rand_double_range (dice, 0.0, 0.3), &out);
		g_assert_true (isfinite (out.coolant) && isfinite (out.block) && isfinite (out.radiator) && isfinite (out.pressure));
		g_assert_true (out.coolant > -100.0 && out.coolant < 1500.0);
		g_assert_true (out.level >= 0.0 && out.level <= 1.0 + 1e-9);
		g_assert_true (out.strength >= 0.0 && out.strength <= 1.0 && out.warmth >= 0.0 && out.warmth <= 1.0);
		g_assert_true (out.fan >= 0.0 && out.thermostat >= 0.0 && out.thermostat <= 1.0);
	}
	{
		LrgCoolingOutput a, b;

		lrg_cooling_read (wild, &a);
		lrg_cooling_step (wild, &(LrgCoolingInput) { 0 }, NAN, &b);
		g_assert_true (memcmp (&a, &b, sizeof a) == 0);
		lrg_cooling_step (wild, &(LrgCoolingInput) { 0 }, 0.1, NULL);
	}
}

static void
test_spec (void)
{
	LrgCoolingSpec    good, bad;
	guint             i;

	lrg_cooling_spec_init (&good, NULL);
	g_assert_true (lrg_cooling_spec_check (&good, NULL));
	for (i = 0; i < 9; i++)
	{
		g_autoptr(GError) error = NULL;

		bad = good;
		switch (i)
		{
		case 0: bad.volume = 0.0; break;
		case 1: bad.block_heat = NAN; break;
		case 2: bad.full_open = bad.opens; break;
		case 3: bad.fan = (LrgCoolingFan) 7; break;
		case 4: bad.fan_off = bad.fan_on + 1.0; break;
		case 5: bad.block_limit = bad.gasket_limit; break;
		case 6: bad.tank = bad.volume; break;
		case 7: bad.antifreeze = 0.9; break;
		default: bad.engine_place[1] = INFINITY; break;
		}
		g_assert_null (lrg_cooling_new (&bad, 20.0, &error));
		g_assert_error (error, LRG_COOLING_ERROR, LRG_COOLING_ERROR_VALUE);
	}
	g_assert_nonnull (g_type_class_ref (LRG_TYPE_COOLING_FAN));
	g_assert_nonnull (g_type_class_ref (LRG_TYPE_COOLING_PART));
}

static void
go_on (gpointer is)
{
	const LrgCoolingInput in = { 30e3, 3000.0, 1.0, TRUE, 1.0, 3.0, 30.0, 0.0, 500.0 };
	guint                 i;

	for (i = 0; i < 20; i++)
		lrg_cooling_step (is, &in, 0.1, NULL);
}

static void
test_state (void)
{
	g_autoptr(LrgCooling) self = new_at (96.0);
	guint                 i;

	(void) lrg_cooling_set_leak (self, LRG_COOLING_PART_HOSE, 1e-6);
	lrg_cooling_set_condition (self, LRG_COOLING_PART_CAP, 0.4);
	for (i = 0; i < 40; i++)
	{
		if (i == 20)
			lrg_cooling_set_stuck (self, 0.0);
		test_state_goes_on (self, go_on);
	}
	test_state_damaged (self, go_on, 481);
	{
		/* of another version */
		g_autoptr(GBytes)  state = test_state_of (self);
		g_autofree guint8 *data = g_memdup2 (g_bytes_get_data (state, NULL), g_bytes_get_size (state));
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GError)  error = NULL;

		data[0] ^= 0x40;
		bad = g_bytes_new (data, g_bytes_get_size (state));
		g_assert_false (test_put_state (self, bad, &error));
		g_assert_error (error, LRG_COOLING_ERROR, LRG_COOLING_ERROR_STATE);
	}
}

/* ==========================================================================
 * In a car
 * ========================================================================== */

static LrgCooling *
get_cooling (TestCar *car)
{
	return (LrgCooling *) lrg_motor_vehicle_component_get_system (car->is, LRG_VEHICLE_SYSTEM_COOLING);
}

static void
test_in_car (void)
{
	TestCar       car;
	LrgCarReading now;

	/* off, it is as warm as it should be, whatever is outside */
	test_car_open (&car, "cooling: {begin: -10}\n", NULL);
	g_object_set (car.is, "air-temperature", 263.15f, NULL);
	test_car_play (&car, 60);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.coolant, ==, 90.0);
	g_assert_null (get_cooling (&car));
	test_car_close (&car);

	/* one that runs when the level begins has been driven there */
	test_car_open (&car, NULL, "cooling");
	test_car_play (&car, 60);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.coolant, >, 85.0);
	g_assert_cmpfloat (now.coolant, <, 97.0);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_COOLANT, ==, 0);
	/* the fan asks for current, and turns where nothing gives any */
	lrg_cooling_set_temperature (get_cooling (&car), 105.0);
	test_car_play (&car, 3);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_COOLING_FAN], ==, 1.0);
	/* a block that has seized stands, and cannot be started */
	lrg_cooling_set_condition (get_cooling (&car), LRG_COOLING_PART_BLOCK, 0.0);
	test_car_play (&car, 120);
	test_car_read (&car, &now);
	g_assert_false (now.motor.running);
	g_assert_true ((now.warnings & LRG_CAR_WARNING_ENGINE) != 0);
	/* switched off it is well again */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_COOLING, LRG_SUBSTANCE_SWITCH_OFF);
	test_car_play (&car, 5);
	g_assert_cmpfloat (lrg_combustion_get_strength (lrg_motor_vehicle_get_engine (car.vehicle), LRG_COMBUSTION_FACTOR_HEAT), ==, 1.0);
	g_assert_cmpfloat (lrg_combustion_get_strength (lrg_motor_vehicle_get_engine (car.vehicle), LRG_COMBUSTION_FACTOR_COLD), ==, 1.0);
	test_car_close (&car);

	/* one that begins cold is weaker, and gets warm */
	test_car_open (&car, "cooling: {begin: -10, coolant: 8, fan: belt, cap: 90, radiator_at: [2.2, 0.2, 0]}\n", "cooling");
	g_object_set (car.is, "air-temperature", 263.15f, NULL);
	test_car_play (&car, 60);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.coolant, <, -5.0);
	g_assert_cmpfloat (lrg_combustion_get_strength (lrg_motor_vehicle_get_engine (car.vehicle), LRG_COMBUSTION_FACTOR_COLD), <, 0.7);
	{
		LrgCoolingSpec spec;

		lrg_cooling_get_spec (get_cooling (&car), &spec);
		g_assert_cmpfloat (spec.volume, ==, 8.0);
		g_assert_cmpfloat_with_epsilon (spec.tank, 0.96, 1e-9);
		g_assert_cmpint (spec.fan, ==, LRG_COOLING_FAN_BELT);
		g_assert_cmpfloat_with_epsilon (spec.radiator_place[0], 2.2, 1e-6);
	}
	test_car_close (&car);
}

static void
test_file (void)
{
	static const struct
	{
		const gchar *part;
		const gchar *at;
	} wrong[] = {
		{ "cooling: 7", "/cooling" }, { "cooling: {fann: belt}", "/cooling/fann" }, { "cooling: {fan: wind}", "/cooling/fan" },
		{ "cooling: {coolant: -1}", "/cooling/coolant" }, { "cooling: {opens: 95, full_open: 90}", "/cooling" }, { "cooling: {radiator_at: [1, 2]}", "/cooling/radiator_at" },
		{ "cooling: {engine_at: [1, 2000, 0]}", "/cooling/engine_at" }, { "cooling: {begin: hot}", "/cooling/begin" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autofree gchar             *text = g_strdup_printf ("mass: 900\ncenter: [0, 0.5, 0]\n%s\naxles: [{along: 1, driven: true}, {along: -1}]\n", wrong[i].part);
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);

		g_assert_null (def);
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
		g_assert_nonnull (strstr (error->message, wrong[i].at));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/car-cooling/coolant", test_coolant);
	g_test_add_func ("/car-cooling/warm-up", test_warm_up);
	g_test_add_func ("/car-cooling/uphill", test_uphill);
	g_test_add_func ("/car-cooling/jam", test_jam);
	g_test_add_func ("/car-cooling/parts", test_parts);
	g_test_add_func ("/car-cooling/leak", test_leak);
	g_test_add_func ("/car-cooling/frost", test_frost);
	g_test_add_func ("/car-cooling/cold-start", test_cold_start);
	g_test_add_func ("/car-cooling/electric", test_electric);
	g_test_add_func ("/car-cooling/steps", test_steps);
	g_test_add_func ("/car-cooling/spec", test_spec);
	g_test_add_func ("/car-cooling/state", test_state);
	g_test_add_func ("/car-cooling/in-car", test_in_car);
	g_test_add_func ("/car-cooling/file", test_file);
	return g_test_run ();
}
