/* lrg-car-cabin-row.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The cabin of a motor-vehicle3d: carries things between LrgCabin and the vehicle.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-cabin.h"
#include "lrg-car-system-private.h"
#include "lrg-humid-air-private.h"
#include "lrg-vehicle-systems.h"

/* rad/s: a belt holds no harder below 500 turns a minute */
#define BELT_SPEED 52.0

typedef struct
{
	LrgCabinSpec spec;
	gboolean     begins;     /* whether the file says how it is at first */
	gdouble      begin;      /* °C */
	gdouble      humidity;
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
	{ "trim", G_STRUCT_OFFSET (LrgCabinSpec, trim), 1000.0, 1e8 },
	{ "body", G_STRUCT_OFFSET (LrgCabinSpec, body), 1000.0, 1e9 },
	{ "walls", G_STRUCT_OFFSET (LrgCabinSpec, walls), 0.0, 1e5 },
	{ "glass", G_STRUCT_OFFSET (LrgCabinSpec, glass), 0.0, 500.0 },
	{ "sun", G_STRUCT_OFFSET (LrgCabinSpec, glass_sun), 0.0, 500.0 },
	{ "blower", G_STRUCT_OFFSET (LrgCabinSpec, blower), 0.0, 10.0 },
	{ "heater", G_STRUCT_OFFSET (LrgCabinSpec, heater), 0.0, 1e6 },
	{ "cooler", G_STRUCT_OFFSET (LrgCabinSpec, cooler), 0.0, 1e6 },
	{ "leaks", G_STRUCT_OFFSET (LrgCabinSpec, leaks), 0.0, 1000.0 },
	{ "window", G_STRUCT_OFFSET (LrgCabinSpec, window), 0.0, 10.0 }
};

static const gchar *const keys[] = {
	"volume", "people", "trim", "body", "walls", "glass", "sun", "blower", "heater", "cooler", "leaks", "window", "begin", "humidity", NULL
};

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	g_autofree Part *part = g_new0 (Part, 1);
	YamlMapping     *map = NULL;
	/* 3 m3 in a car of 1250 kg; the cab of a truck is no larger for its load */
	gdouble          volume = 3.0 * sqrt (CLAMP (mass / 1250.0, 0.3, 4.0));
	gdouble          people;
	guint            i;

	(void) spec;
	if (node != NULL)
	{
		if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		{
			(void) _lrg_terrain_rd_fail (rd, "/cabin", "has to be a map");
			return NULL;
		}
		map = yaml_node_get_mapping (node);
		if (!_lrg_car_read_only (rd, map, "/cabin", keys) || !_lrg_car_read_number (rd, map, "/cabin", "volume", 0.2, 200.0, &volume))
			return NULL;
	}
	(void) lrg_cabin_spec_init (&part->spec, volume);
	part->humidity = 0.45;
	if (map == NULL)
		return g_steal_pointer (&part);
	people = part->spec.people;
	part->begins = yaml_mapping_has_member (map, "begin");
	if (!_lrg_car_read_number (rd, map, "/cabin", "people", 0.0, 100.0, &people) || !_lrg_car_read_number (rd, map, "/cabin", "begin", -60.0, 100.0, &part->begin) ||
	    !_lrg_car_read_number (rd, map, "/cabin", "humidity", 0.0, 1.0, &part->humidity))
		return NULL;
	part->spec.people = (guint) (people + 0.5);
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (!_lrg_car_read_number (rd, map, "/cabin", numbers[i].key, numbers[i].least, numbers[i].most, &G_STRUCT_MEMBER (gdouble, &part->spec, numbers[i].offset)))
			return NULL;
	return g_steal_pointer (&part);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   data,
      GError        **error)
{
	const Part *part = data;
	gdouble     begin = part->begin + HUMID_ZERO, humidity = part->humidity;

	/* one that runs already has been driven here; else it is as cold as outside, and as
	 * damp as the air there */
	if (!part->begins && of->reading->motor.running)
		begin = 21.0 + HUMID_ZERO;
	else if (!part->begins)
	{
		begin = of->outside.temperature;
		humidity = of->outside.humidity;
	}
	return (GObject *) lrg_cabin_new (&part->spec, begin, humidity, error);
}

static void
tell (LrgCarCase           *of,
      const LrgCabinOutput *is)
{
	of->reading->cabin_temperature = is->temperature - HUMID_ZERO;
	of->reading->cabin_humidity = is->humidity;
	of->has_cabin = TRUE;
	of->cabin_vapour = is->vapour;
	of->vent_temperature = is->vent_temperature;
	of->vent_vapour = is->vent_vapour;
	of->screen_flow = is->screen_flow;
}

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	const LrgCarSwitches *is = of->switches;
	const gboolean        electric = of->spec->power == LRG_MOTOR_POWER_ELECTRIC;
	LrgCabinSpec          spec;
	LrgCabinInput         in;
	LrgCabinOutput        out;
	guint                 i;

	lrg_cabin_get_spec (LRG_CABIN (object), &spec);
	lrg_cabin_input_init (&in);
	in.temperature = of->outside.temperature;
	in.humidity = of->outside.humidity;
	in.pressure = of->pressure;
	in.speed = fabs (of->reading->motor.speed) + 0.5 * sqrt (of->outside.wind[0] * of->outside.wind[0] + of->outside.wind[2] * of->outside.wind[2]);
	in.sun = of->outside.sun;
	in.coolant = of->reading->coolant + HUMID_ZERO;
	in.blower = of->reading->lit[LRG_CAR_LOAD_BLOWER];
	in.warmth = is->warmth;
	in.screen = is->screen;
	in.recirculate = is->recirculate;
	/* it hangs on the belt that the alternator has too */
	in.cooler = is->cooler && of->controls->ignition && (electric || of->belt > 0.0);
	/* that of an electric car has a motor of its own */
	in.rpm = electric ? (of->controls->ignition ? spec.cooler_rpm : 0.0) : of->reading->motor.running ? of->reading->motor.rpm : 0.0;
	for (i = 0; i < LRG_CABIN_WINDOWS; i++)
		in.windows[i] = is->windows[i];
	in.panes = of->has_glass;
	lrg_cabin_step (LRG_CABIN (object), &in, seconds, &out);
	tell (of, &out);
	/* both take current from the drive battery, or the one holds the crank and the other
	 * cools the coolant */
	if (electric)
		lrg_motor_vehicle_set_battery_load (of->vehicle, out.compressor_watts + out.heater_watts);
	else
	{
		lrg_motor_vehicle_set_accessory_torque (of->vehicle, LRG_MOTOR_ACCESSORY_COOLER,
		                                        out.compressor_watts / MAX (fabs (of->reading->motor.rpm) * (G_PI / 30.0), BELT_SPEED));
		of->heater_watts = out.heater_watts;
	}
}

static void
settle (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCabinOutput out;

	(void) seconds;
	if (!of->has_glass || (of->glass_joules == 0.0 && of->glass_water == 0.0))
		return;
	(void) lrg_cabin_exchange (LRG_CABIN (object), of->glass_joules, of->glass_water);
	lrg_cabin_read (LRG_CABIN (object), &out);
	tell (of, &out);
}

static void
drop (GObject    *object,
      LrgCarCase *of)
{
	(void) object;
	lrg_motor_vehicle_set_battery_load (of->vehicle, 0.0);
	lrg_motor_vehicle_set_accessory_torque (of->vehicle, LRG_MOTOR_ACCESSORY_COOLER, 0.0);
}

const LrgCarSystemClass _lrg_car_cabin_class = {
	.names = { LRG_VEHICLE_SYSTEM_CABIN, NULL },
	.key = "cabin",
	.read_part = read_part,
	.free_part = g_free,
	.make = make,
	.before = before,
	.drop = drop,
	.settle = settle
};
