/* lrg-car-wearing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wears in a motor-vehicle3d: carries things between LrgCarWear and the vehicle.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "lrg-car-system-private.h"
#include "lrg-car-wear.h"
#include "lrg-vehicle-systems.h"

#define KELVIN 273.15

/* what a file may say of a used car */
#define SINGLE LRG_CAR_WEAR_PART_PADS

typedef struct
{
	LrgCarWearSpec spec;
	gdouble        begin[LRG_CAR_WEAR_PART_LAST];
} Part;

typedef struct
{
	const gchar *key;
	gsize        offset;
	gdouble      least;
	gdouble      most;
} Key;

static const Key numbers[] = {
	{ "speed", G_STRUCT_OFFSET (LrgCarWearSpec, speed), 0.0, 1e6 },
	{ "engine", G_STRUCT_OFFSET (LrgCarWearSpec, engine), 1e3, 1e15 },
	{ "plugs", G_STRUCT_OFFSET (LrgCarWearSpec, plugs), 1e3, 1e15 },
	{ "belt", G_STRUCT_OFFSET (LrgCarWearSpec, belt), 1e3, 1e15 },
	{ "clutch", G_STRUCT_OFFSET (LrgCarWearSpec, clutch), 1e3, 1e15 },
	{ "pads", G_STRUCT_OFFSET (LrgCarWearSpec, pads), 1e3, 1e15 },
	{ "discs", G_STRUCT_OFFSET (LrgCarWearSpec, discs), 1e3, 1e15 },
	{ "intake", G_STRUCT_OFFSET (LrgCarWearSpec, intake), -10.0, 100.0 },
	{ "intake_along", G_STRUCT_OFFSET (LrgCarWearSpec, intake_along), -100.0, 100.0 }
};

static const gchar *const keys[] = { "speed", "engine", "plugs", "belt", "clutch", "pads", "discs", "intake", "intake_along", "tank_at", "begin", NULL };
static const gchar *const parts[] = { "engine", "plugs", "belt", "clutch", "tank", "pads", "discs", NULL };

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	g_autofree Part  *part = g_new0 (Part, 1);
	g_autoptr(GError) error = NULL;
	YamlMapping      *map;
	const gdouble     back = spec->axles[spec->n_axles - 1].along;
	gdouble           high;
	guint             i;

	lrg_car_wear_spec_init (&part->spec, spec->power != LRG_MOTOR_POWER_ELECTRIC ? &spec->engine : NULL, mass);
	if (spec->tank > 0.0)
		part->spec.tank = spec->tank;
	/* a tire of 0.31 m has the intake at 0.65 m, and higher ones higher */
	high = (spec->axles[0].tire.rim_radius + spec->axles[0].tire.sidewall) / 0.31;
	part->spec.intake = 0.65 * CLAMP (high, 0.3, 4.0);
	part->spec.intake_along = spec->axles[0].along + 0.4;
	part->spec.tank_place[0] = back + 0.4;
	part->spec.tank_place[1] = 0.25 * CLAMP (high, 0.3, 4.0);
	for (i = 0; i < G_N_ELEMENTS (part->begin); i++)
		part->begin[i] = 1.0;
	if (node == NULL)
		return g_steal_pointer (&part);
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		(void) _lrg_terrain_rd_fail (rd, "/wear", "has to be a map");
		return NULL;
	}
	map = yaml_node_get_mapping (node);
	if (!_lrg_car_read_only (rd, map, "/wear", keys))
		return NULL;
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (!_lrg_car_read_number (rd, map, "/wear", numbers[i].key, numbers[i].least, numbers[i].most, &G_STRUCT_MEMBER (gdouble, &part->spec, numbers[i].offset)))
			return NULL;
	if (!yaml_mapping_has_member (map, "discs"))
		part->spec.discs = 2.0 * part->spec.pads;
	if (!_lrg_car_read_place (rd, map, "/wear", "tank_at", part->spec.tank_place))
		return NULL;
	if (yaml_mapping_has_member (map, "begin"))
	{
		YamlNode    *begins = yaml_mapping_get_member (map, "begin");
		YamlMapping *of;

		if (yaml_node_get_node_type (begins) != YAML_NODE_MAPPING)
		{
			(void) _lrg_terrain_rd_fail (rd, "/wear/begin", "has to be a map of parts");
			return NULL;
		}
		of = yaml_node_get_mapping (begins);
		if (!_lrg_car_read_only (rd, of, "/wear/begin", parts))
			return NULL;
		for (i = 0; i < G_N_ELEMENTS (part->begin); i++)
			if (!_lrg_car_read_number (rd, of, "/wear/begin", parts[i], 0.0, 1.0, &part->begin[i]))
				return NULL;
	}
	if (!lrg_car_wear_spec_check (&part->spec, &error))
	{
		(void) _lrg_terrain_rd_fail (rd, "/wear", "%s", error->message);
		return NULL;
	}
	return g_steal_pointer (&part);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   data,
      GError        **error)
{
	const Part *part = data;
	LrgCarWear *self = lrg_car_wear_new (&part->spec, error);
	guint       i, k;

	(void) of;
	if (self == NULL)
		return NULL;
	for (i = 0; i < LRG_CAR_WEAR_PART_LAST; i++)
		for (k = 0; k < (i < SINGLE ? 1u : LRG_CAR_WEAR_AXLES); k++)
			lrg_car_wear_set_condition (self, (LrgCarWearPart) i, k, part->begin[i]);
	return (GObject *) self;
}

static void
ask (GObject    *object,
     LrgCarCase *of)
{
	LrgCarWearOutput is;

	if (of->spec->power == LRG_MOTOR_POWER_ELECTRIC)
		return;
	lrg_car_wear_read (LRG_CAR_WEAR (object), &is);
	of->belt = is.belt;
	of->worn = is.worn;
}

static const gchar *const leaking[] = { "wear/tank", NULL };

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCarLeak leaks[1];
	LrgCarWearOutput is;
	guint            i;

	(void) seconds;
	_lrg_car_tell_leaks (of, leaking, leaks, lrg_car_wear_get_leaks (LRG_CAR_WEAR (object), leaks, G_N_ELEMENTS (leaks)));
	lrg_car_wear_read (LRG_CAR_WEAR (object), &is);
	if (of->spec->power != LRG_MOTOR_POWER_ELECTRIC)
	{
		of->strength *= is.strength;
		of->seized |= is.seized;
		if (is.warns_engine)
			of->reading->warnings |= LRG_CAR_WARNING_ENGINE;
		/* the lamp of a car whose alternator stands */
		if (is.belt <= 0.0 && of->controls->ignition)
			of->reading->warnings |= LRG_CAR_WARNING_BATTERY;
	}
	if (is.warns_brakes)
		of->reading->warnings |= LRG_CAR_WARNING_BRAKES;
	lrg_motor_vehicle_set_clutch_strength (of->vehicle, is.clutch);
	for (i = 0; i < MIN (of->spec->n_axles, LRG_CAR_WEAR_AXLES); i++)
		lrg_motor_vehicle_set_brake_lining (of->vehicle, i, is.brakes[i]);
}

/* m of water above the intake; less than 0 when it is dry */
static gdouble
find_water (LrgCarCase           *of,
            const LrgCarWearSpec *spec)
{
	LrgDynamicsWorld *physics = NULL;
	const guint       body = lrg_motor_vehicle_get_body (of->vehicle, &physics);
	LrgBuoyancy      *floats = physics != NULL ? _lrg_liquid_floating_peek (physics) : NULL;
	/* who only says how much of the car is under water means a car of 1.4 m */
	gdouble           deep = of->outside.water > 0.0 ? 1.4 * MIN (of->outside.water, 1.0) - spec->intake : -1.0;

	if (floats != NULL)
	{
		const gfloat    own[3] = { (gfloat) spec->intake_along, (gfloat) spec->intake, 0.0f };
		gfloat          at[3], turned[4], away[3];
		LrgLiquidSample is;
		guint           k;

		if (lrg_dynamics_world_get_position (physics, body, at, NULL) && lrg_dynamics_world_get_orientation (physics, body, turned, NULL))
		{
			lrg_math3d_quat_rotate_vector (turned, own, away);
			for (k = 0; k < 3; k++)
				at[k] += away[k];
			if (_lrg_buoyancy_sample (floats, at, &is) && at[1] >= is.floor)
				deep = MAX (deep, (gdouble) is.surface - (gdouble) at[1]);
		}
	}
	return deep;
}

static void
settle (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCarWear         *self = LRG_CAR_WEAR (object);
	LrgCombustion      *engine = lrg_motor_vehicle_get_engine (of->vehicle);
	LrgCombustionOutput burns;
	LrgCarWearSpec      spec;
	LrgCarWearInput     in;
	LrgCarWearOutput    is;

	memset (&in, 0, sizeof in);
	lrg_car_wear_get_spec (self, &spec);
	in.outside = of->outside.temperature - KELVIN;
	in.coolant = of->reading->coolant;
	in.grinds = of->grinds;
	in.under_water = -1.0;
	if (of->spec->power != LRG_MOTOR_POWER_ELECTRIC && engine != NULL)
	{
		lrg_combustion_read (engine, &burns);
		in.rpm = burns.rpm;
		in.load = burns.load;
		in.fuel = of->reading->motor.fuel;
		in.under_water = find_water (of, &spec);
	}
	lrg_car_wear_step (self, &in, seconds, &is);
	if (of->spec->power == LRG_MOTOR_POWER_ELECTRIC)
		return;
	/* a tank that is never empty can drip for ever */
	if (is.fuel_leak > 0.0 && lrg_motor_vehicle_get_uses_fuel (of->vehicle))
		lrg_motor_vehicle_set_fuel (of->vehicle, in.fuel - is.fuel_leak * seconds);
	_lrg_car_give_strength (of);
}

static void
after (GObject    *object,
       LrgCarCase *of,
       gdouble     seconds)
{
	LrgCarWear *self = LRG_CAR_WEAR (object);
	guint       i;

	(void) seconds;
	(void) lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_CLUTCH, 0, lrg_motor_vehicle_get_clutch_work (of->vehicle), 0.0);
	for (i = 0; i < MIN (of->spec->n_axles, LRG_CAR_WEAR_AXLES); i++)
	{
		const gdouble joules = lrg_motor_vehicle_get_brake_work (of->vehicle, i);

		if (joules > 0.0)
			(void) lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_PADS, i, joules, of->reading->brake_heat);
	}
}

static void
drop (GObject    *object,
      LrgCarCase *of)
{
	LrgCombustion *engine = lrg_motor_vehicle_get_engine (of->vehicle);
	guint          i;

	(void) object;
	_lrg_car_tell_leaks (of, leaking, NULL, 0);
	if (engine != NULL)
		lrg_combustion_set_strength (engine, LRG_COMBUSTION_FACTOR_WEAR, 1.0);
	lrg_motor_vehicle_set_clutch_strength (of->vehicle, 1.0);
	for (i = 0; i < of->spec->n_axles; i++)
		lrg_motor_vehicle_set_brake_lining (of->vehicle, i, 1.0);
}

const LrgCarSystemClass _lrg_car_wear_class = {
	{ LRG_VEHICLE_SYSTEM_WEAR, NULL, NULL },
	"wear",
	read_part,
	g_free,
	make,
	NULL,
	before,
	after,
	drop,
	ask,
	settle
};
