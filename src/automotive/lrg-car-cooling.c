/* lrg-car-cooling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The cooling of a motor-vehicle3d: carries things between LrgCooling and the vehicle.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-car-system-private.h"
#include "lrg-cooling.h"
#include "lrg-vehicle-systems.h"

#define KELVIN 273.15

typedef struct
{
	LrgCoolingSpec spec;
	gboolean       begins;   /* whether the file says how warm it is at first */
	gdouble        begin;    /* °C */
} Part;

/* Number of the file into the same of the spec. */
typedef struct
{
	const gchar *key;
	gsize        offset;
	gdouble      least;
	gdouble      most;
} Key;

static const Key numbers[] = {
	{ "coolant", G_STRUCT_OFFSET (LrgCoolingSpec, volume), 0.5, 500.0 },
	{ "tank", G_STRUCT_OFFSET (LrgCoolingSpec, tank), 0.0, 200.0 },
	{ "antifreeze", G_STRUCT_OFFSET (LrgCoolingSpec, antifreeze), 0.0, 0.7 },
	{ "block", G_STRUCT_OFFSET (LrgCoolingSpec, block_heat), 1e2, 1e9 },
	{ "pump", G_STRUCT_OFFSET (LrgCoolingSpec, pump_flow), 0.0, 200.0 },
	{ "opens", G_STRUCT_OFFSET (LrgCoolingSpec, opens), -50.0, 200.0 },
	{ "full_open", G_STRUCT_OFFSET (LrgCoolingSpec, full_open), -49.0, 250.0 },
	{ "radiator", G_STRUCT_OFFSET (LrgCoolingSpec, radiator_conductance), 0.0, 1e7 },
	{ "area", G_STRUCT_OFFSET (LrgCoolingSpec, radiator_area), 0.0, 100.0 },
	{ "ram", G_STRUCT_OFFSET (LrgCoolingSpec, ram), 0.0, 1.0 },
	{ "fan_speed", G_STRUCT_OFFSET (LrgCoolingSpec, fan_speed), 0.0, 50.0 },
	{ "fan_on", G_STRUCT_OFFSET (LrgCoolingSpec, fan_on), -50.0, 250.0 },
	{ "fan_off", G_STRUCT_OFFSET (LrgCoolingSpec, fan_off), -50.0, 250.0 },
	{ "cap", G_STRUCT_OFFSET (LrgCoolingSpec, cap_pressure), 0.0, 500.0 },
	{ "hot", G_STRUCT_OFFSET (LrgCoolingSpec, hot), 0.0, 300.0 },
	{ "gasket_limit", G_STRUCT_OFFSET (LrgCoolingSpec, gasket_limit), 0.0, 500.0 },
	{ "block_limit", G_STRUCT_OFFSET (LrgCoolingSpec, block_limit), 1.0, 1000.0 }
};

static const gchar *const keys[] = {
	"coolant", "tank", "antifreeze", "block", "pump", "opens", "full_open", "radiator", "area", "ram", "fan", "fan_speed", "fan_on", "fan_off", "cap", "hot",
	"gasket_limit", "block_limit", "begin", "radiator_at", "engine_at", NULL
};

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	g_autofree Part *part = g_new0 (Part, 1);
	g_autoptr(GError) error = NULL;
	YamlMapping      *map;
	gdouble           full;
	gint              fan;
	guint             i;

	(void) mass;
	if (spec->power == LRG_MOTOR_POWER_ELECTRIC)
		/* cells have some 160 Wh/kg */
		lrg_cooling_spec_init_electric (&part->spec, spec->motor.peak_power, spec->motor.energy * 1000.0 / 160.0);
	else
		lrg_cooling_spec_init (&part->spec, &spec->engine);
	/* the radiator is ahead of the front axle, the engine above it */
	part->spec.radiator_place[0] = spec->axles[0].along + 0.6;
	part->spec.engine_place[0] = spec->axles[0].along + 0.1;
	if (node == NULL)
		return g_steal_pointer (&part);
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		(void) _lrg_terrain_rd_fail (rd, "/cooling", "has to be a map");
		return NULL;
	}
	map = yaml_node_get_mapping (node);
	if (!_lrg_car_read_only (rd, map, "/cooling", keys))
		return NULL;
	full = part->spec.volume;
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (!_lrg_car_read_number (rd, map, "/cooling", numbers[i].key, numbers[i].least, numbers[i].most, &G_STRUCT_MEMBER (gdouble, &part->spec, numbers[i].offset)))
			return NULL;
	/* a tank goes by what is in all of it */
	if (!yaml_mapping_has_member (map, "tank"))
		part->spec.tank *= part->spec.volume / full;
	fan = part->spec.fan;
	if (yaml_mapping_has_member (map, "fan") && !_lrg_terrain_rd_enum (rd, yaml_mapping_get_member (map, "fan"), "/cooling/fan", LRG_TYPE_COOLING_FAN, &fan))
		return NULL;
	part->spec.fan = (LrgCoolingFan) fan;
	part->begins = yaml_mapping_has_member (map, "begin");
	if (!_lrg_car_read_number (rd, map, "/cooling", "begin", -60.0, 150.0, &part->begin) ||
	    !_lrg_car_read_place (rd, map, "/cooling", "radiator_at", part->spec.radiator_place) ||
	    !_lrg_car_read_place (rd, map, "/cooling", "engine_at", part->spec.engine_place))
		return NULL;
	if (!lrg_cooling_spec_check (&part->spec, &error))
	{
		(void) _lrg_terrain_rd_fail (rd, "/cooling", "%s", error->message);
		return NULL;
	}
	return g_steal_pointer (&part);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   data,
      GError        **error)
{
	const Part    *part = data;
	const gdouble  outside = of->outside.temperature - KELVIN;
	LrgCombustion *engine = lrg_motor_vehicle_get_engine (of->vehicle);
	gdouble        begin = part->begin;

	/* one that runs already has been driven here */
	if (!part->begins)
		begin = part->spec.electric ? MAX (outside, 25.0) : engine == NULL || !lrg_combustion_is_running (engine) ? outside : 0.5 * (part->spec.opens + part->spec.full_open) - 2.0;
	return (GObject *) lrg_cooling_new (&part->spec, begin, error);
}

static void
ask (GObject    *object,
     LrgCarCase *of)
{
	LrgCoolingOutput is;

	lrg_cooling_read (LRG_COOLING (object), &is);
	if (!is.fan_wanted)
		return;
	/* where nothing carries current it just turns */
	of->lit_by[LRG_CAR_LOAD_COOLING_FAN] = TRUE;
	of->reading->lit[LRG_CAR_LOAD_COOLING_FAN] = 1.0;
}

/* Afterwards, as only now all of them have said what they take and turn. */
static void
settle (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCombustion   *engine = lrg_motor_vehicle_get_engine (of->vehicle);
	LrgCoolingInput  in;
	LrgCoolingOutput is;

	memset (&in, 0, sizeof in);
	in.running = of->reading->motor.running;
	if (of->spec->power == LRG_MOTOR_POWER_ELECTRIC)
	{
		in.running = of->controls->ignition;
		/* what the battery gives and the shaft does not get, and the other way round */
		in.heat = MAX (of->reading->motor.battery_power - of->reading->motor.motor_torque * lrg_motor_vehicle_get_motor_rpm (of->vehicle) * G_PI / 30.0, 0.0);
	}
	else if (engine != NULL)
	{
		LrgCombustionOutput burns;

		lrg_combustion_read (engine, &burns);
		in.heat = burns.heat_coolant;
		in.rpm = burns.rpm;
	}
	in.belt = of->belt;
	in.fan_power = of->reading->lit[LRG_CAR_LOAD_COOLING_FAN];
	in.air_speed = lrg_motor_vehicle_get_air_speed (of->vehicle);
	in.outside = of->outside.temperature - KELVIN;
	/* what stands in water is cooled by it: as wind of 30 m/s does; a guess */
	if (of->outside.water > 0.0)
		in.air_speed = MAX (in.air_speed, 30.0 * MIN (of->outside.water, 1.0));
	in.pressure = of->pressure;
	in.heater = of->heater_watts;
	lrg_cooling_step (LRG_COOLING (object), &in, seconds, &is);
}

static const gchar *const leaking[] = { "cooling/radiator", "cooling/hose", NULL };

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCarLeak leaks[2];
	LrgCombustion   *engine = lrg_motor_vehicle_get_engine (of->vehicle);
	LrgCoolingOutput is;

	(void) seconds;
	_lrg_car_tell_leaks (of, leaking, leaks, lrg_cooling_get_leaks (LRG_COOLING (object), leaks, G_N_ELEMENTS (leaks)));
	lrg_cooling_read (LRG_COOLING (object), &is);
	of->reading->coolant = is.coolant;
	if (is.warns)
		of->reading->warnings |= LRG_CAR_WARNING_COOLANT;
	if (of->spec->power == LRG_MOTOR_POWER_ELECTRIC)
	{
		/* it takes back what the pedal asks for */
		of->controls->throttle *= is.strength;
		return;
	}
	if (is.strength < 0.99)
		of->reading->warnings |= LRG_CAR_WARNING_ENGINE;
	if (is.seized)
	{
		of->seized = TRUE;
		of->controls->starter = FALSE;
	}
	if (engine != NULL)
	{
		lrg_combustion_set_strength (engine, LRG_COMBUSTION_FACTOR_HEAT, is.strength);
		lrg_combustion_set_strength (engine, LRG_COMBUSTION_FACTOR_COLD, is.warmth);
	}
}

static void
drop (GObject    *object,
      LrgCarCase *of)
{
	LrgCombustion *engine = lrg_motor_vehicle_get_engine (of->vehicle);

	(void) object;
	_lrg_car_tell_leaks (of, leaking, NULL, 0);
	if (engine == NULL)
		return;
	lrg_combustion_set_strength (engine, LRG_COMBUSTION_FACTOR_HEAT, 1.0);
	lrg_combustion_set_strength (engine, LRG_COMBUSTION_FACTOR_COLD, 1.0);
}

const LrgCarSystemClass _lrg_car_cooling_class = {
	{ LRG_VEHICLE_SYSTEM_COOLING, NULL, NULL },
	"cooling",
	read_part,
	g_free,
	make,
	NULL,
	before,
	NULL,
	drop,
	ask,
	settle
};
