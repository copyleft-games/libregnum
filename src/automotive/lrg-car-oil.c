/* lrg-car-oil.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The oil of a motor-vehicle3d: carries things between LrgLubrication and the vehicle.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-car-system-private.h"
#include "lrg-lubrication.h"
#include "lrg-vehicle-systems.h"

#define KELVIN 273.15

typedef struct
{
	LrgLubricationSpec spec;
	gboolean           begins;
	gdouble            begin;    /* °C */
	gdouble            quality;
	gdouble            level;    /* share of the volume at first */
} Part;

typedef struct
{
	const gchar *key;
	gsize        offset;
	gdouble      least;
	gdouble      most;
} Key;

static const Key numbers[] = {
	{ "litres", G_STRUCT_OFFSET (LrgLubricationSpec, volume), 0.2, 500.0 },
	{ "low", G_STRUCT_OFFSET (LrgLubricationSpec, low), 0.0, 200.0 },
	{ "idle_pressure", G_STRUCT_OFFSET (LrgLubricationSpec, idle_pressure), 0.0, 2000.0 },
	{ "relief", G_STRUCT_OFFSET (LrgLubricationSpec, relief), 10.0, 3000.0 },
	{ "consumption", G_STRUCT_OFFSET (LrgLubricationSpec, consumption), 0.0, 0.1 },
	{ "life", G_STRUCT_OFFSET (LrgLubricationSpec, life), 1e3, 1e12 }
};

static const gchar *const keys[] = { "litres", "low", "idle_pressure", "relief", "consumption", "life", "grade", "viscosity", "begin", "level", "quality", "sump_at", NULL };

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	g_autofree Part  *part = g_new0 (Part, 1);
	g_autoptr(GError) error = NULL;
	YamlMapping      *map;
	gdouble           full;
	guint             i;

	(void) mass;
	/* an electric car has none, and then nobody looks at it */
	lrg_lubrication_spec_init (&part->spec, spec->power != LRG_MOTOR_POWER_ELECTRIC ? &spec->engine : NULL);
	part->spec.sump_place[0] = spec->axles[0].along;
	part->quality = part->level = 1.0;
	if (node == NULL)
		return g_steal_pointer (&part);
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		(void) _lrg_terrain_rd_fail (rd, "/oil", "has to be a map");
		return NULL;
	}
	map = yaml_node_get_mapping (node);
	if (!_lrg_car_read_only (rd, map, "/oil", keys))
		return NULL;
	full = part->spec.volume;
	if (yaml_mapping_has_member (map, "grade"))
	{
		const gchar *grade;

		if (!_lrg_terrain_rd_string (rd, yaml_mapping_get_member (map, "grade"), "/oil/grade", &grade))
			return NULL;
		if (!lrg_lubrication_spec_set_grade (&part->spec, grade))
		{
			(void) _lrg_terrain_rd_fail (rd, "/oil/grade", "'%s' is not one of 0W-20, 5W-30, 5W-40, 10W-40, 15W-40 and 20W-50", grade);
			return NULL;
		}
	}
	if (yaml_mapping_has_member (map, "viscosity"))
	{
		gfloat at[2];
		guint  n;

		if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_member (map, "viscosity"), "/oil/viscosity", 2, 2, at, &n))
			return NULL;
		part->spec.viscosity_40 = (gdouble) at[0];
		part->spec.viscosity_100 = (gdouble) at[1];
	}
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (!_lrg_car_read_number (rd, map, "/oil", numbers[i].key, numbers[i].least, numbers[i].most, &G_STRUCT_MEMBER (gdouble, &part->spec, numbers[i].offset)))
			return NULL;
	if (!yaml_mapping_has_member (map, "low"))
		part->spec.low *= part->spec.volume / full;
	part->begins = yaml_mapping_has_member (map, "begin");
	if (!_lrg_car_read_number (rd, map, "/oil", "begin", -60.0, 200.0, &part->begin) || !_lrg_car_read_number (rd, map, "/oil", "level", 0.0, 1.1, &part->level) ||
	    !_lrg_car_read_number (rd, map, "/oil", "quality", 0.0, 1.0, &part->quality) || !_lrg_car_read_place (rd, map, "/oil", "sump_at", part->spec.sump_place))
		return NULL;
	if (!lrg_lubrication_spec_check (&part->spec, &error))
	{
		(void) _lrg_terrain_rd_fail (rd, "/oil", "%s", error->message);
		return NULL;
	}
	return g_steal_pointer (&part);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   data,
      GError        **error)
{
	const Part         *part = data;
	LrgCombustion      *engine = lrg_motor_vehicle_get_engine (of->vehicle);
	const gboolean      runs = of->spec->power != LRG_MOTOR_POWER_ELECTRIC && engine != NULL && lrg_combustion_is_running (engine);
	const gdouble       begin = part->begins ? part->begin : runs ? 95.0 : of->outside.temperature - KELVIN;
	LrgLubrication     *self = lrg_lubrication_new (&part->spec, begin, error);

	if (self == NULL)
		return NULL;
	if (part->level < 1.0)
		(void) lrg_lubrication_fill (self, (part->level - 1.0) * part->spec.volume);
	lrg_lubrication_set_quality (self, part->quality);
	if (runs)
		lrg_lubrication_settle (self, part->spec.idle_rpm);
	return (GObject *) self;
}

static const gchar *const leaking[] = { "oil/sump", "oil/filter", NULL };

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCarLeak leaks[2];
	LrgLubricationOutput is;

	(void) seconds;
	_lrg_car_tell_leaks (of, leaking, leaks, lrg_lubrication_get_leaks (LRG_LUBRICATION (object), leaks, G_N_ELEMENTS (leaks)));
	if (of->spec->power == LRG_MOTOR_POWER_ELECTRIC)
		return;
	lrg_lubrication_read (LRG_LUBRICATION (object), &is);
	of->reading->oil_temperature = is.temperature;
	of->reading->oil_pressure = is.pressure;
	if (is.warns && of->controls->ignition)
		of->reading->warnings |= LRG_CAR_WARNING_OIL;
	if (is.strength < 0.99)
		of->reading->warnings |= LRG_CAR_WARNING_ENGINE;
	of->strength *= is.strength;
	of->grinds = is.grinds;
	of->seized |= is.seized;
}

static void
settle (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCombustion      *engine = lrg_motor_vehicle_get_engine (of->vehicle);
	LrgLubricationInput in;
	LrgCombustionOutput burns;

	if (of->spec->power == LRG_MOTOR_POWER_ELECTRIC || engine == NULL)
		return;
	lrg_combustion_read (engine, &burns);
	memset (&in, 0, sizeof in);
	in.friction = burns.friction * fabs (burns.speed);
	in.rpm = burns.rpm;
	in.coolant = of->reading->coolant;
	in.outside = of->outside.temperature - KELVIN;
	in.air_speed = lrg_motor_vehicle_get_air_speed (of->vehicle);
	in.fuel = burns.fuel_rate;
	in.worn = of->worn;
	in.aside = sqrt (lrg_det_square (of->reading->motor.forward) + lrg_det_square (of->reading->motor.aside));
	lrg_lubrication_step (LRG_LUBRICATION (object), &in, seconds, NULL);
	_lrg_car_give_strength (of);
}

static void
drop (GObject    *object,
      LrgCarCase *of)
{
	LrgCombustion *engine = lrg_motor_vehicle_get_engine (of->vehicle);

	(void) object;
	_lrg_car_tell_leaks (of, leaking, NULL, 0);
	/* where others wear it as well, they say so again in the next step */
	if (engine != NULL)
		lrg_combustion_set_strength (engine, LRG_COMBUSTION_FACTOR_WEAR, 1.0);
}

const LrgCarSystemClass _lrg_car_oil_class = {
	{ LRG_VEHICLE_SYSTEM_OIL, NULL, NULL },
	"oil",
	read_part,
	g_free,
	make,
	NULL,
	before,
	NULL,
	drop,
	NULL,
	settle
};
