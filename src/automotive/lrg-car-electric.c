/* lrg-car-electric.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The row "car-electric" of the systems of a car: carries things between a vehicle and its
 * LrgCarElectrics, and nothing else.
 */

#include "config.h"

#include <string.h>

#include "lrg-car-electrics.h"
#include "lrg-car-system-private.h"
#include "lrg-vehicle-systems.h"

/* heavier than this has 24 V: a guess, trucks begin at 7.5 t */
#define TRUCK_MASS 7500.0

typedef struct
{
	LrgCarElectricsSpec spec;
	gchar             **faults;
} Part;

static void
electric_free_part (gpointer part)
{
	g_strfreev (((Part *) part)->faults);
	g_free (part);
}

/* A number for each load that has one: @path is a mapping by their names. */
static gboolean
read_loads (TerrainReader *rd,
            YamlMapping   *map,
            const gchar   *key,
            gdouble        least,
            gdouble        most,
            gdouble       *out)
{
	g_autoptr(GTypeClass) loads = g_type_class_ref (LRG_TYPE_CAR_LOAD);
	g_autofree gchar     *path = g_strconcat ("/electrics/", key, NULL);
	const gchar          *nicks[LRG_CAR_LOAD_LAST];
	YamlMapping          *of;
	guint                 i;

	if (!yaml_mapping_has_member (map, key))
		return TRUE;
	if (!_lrg_terrain_rd_mapping (rd, yaml_mapping_get_member (map, key), path, &of))
		return FALSE;
	/* the starter is that of the engine */
	for (i = 1; i < LRG_CAR_LOAD_LAST; i++)
		nicks[i - 1] = g_enum_get_value (G_ENUM_CLASS (loads), (gint) i)->value_nick;
	nicks[i - 1] = NULL;
	if (!_lrg_car_read_only (rd, of, path, nicks))
		return FALSE;
	for (i = 1; i < LRG_CAR_LOAD_LAST; i++)
		if (!_lrg_car_read_number (rd, of, path, nicks[i - 1], least, most, &out[i]))
			return FALSE;
	return TRUE;
}

/* `led: true`, or a list of those that are */
static gboolean
read_led (TerrainReader *rd,
          YamlNode      *node,
          guint         *led)
{
	YamlSequence *list;
	gboolean      all;
	guint         i;

	*led = 0;
	if (yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
	{
		if (!_lrg_terrain_rd_boolean (rd, node, "/electrics/led", &all))
			return FALSE;
		for (i = 0; all && i < LRG_CAR_LOAD_LAST; i++)
			if (lrg_car_electrics_count_bulbs ((LrgCarLoad) i) > 0)
				*led |= 1u << i;
		return TRUE;
	}
	if (!_lrg_terrain_rd_sequence (rd, node, "/electrics/led", &list))
		return FALSE;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		gint load = 0;

		if (!_lrg_terrain_rd_enum (rd, yaml_sequence_get_element (list, i), "/electrics/led", LRG_TYPE_CAR_LOAD, &load))
			return FALSE;
		if (lrg_car_electrics_count_bulbs ((LrgCarLoad) load) == 0)
			return _lrg_terrain_rd_fail (rd, "/electrics/led", "that is no lamp");
		*led |= 1u << load;
	}
	return TRUE;
}

static gboolean
read_faults (TerrainReader *rd,
             YamlNode      *node,
             gchar       ***out)
{
	g_auto(GStrv)       all = lrg_car_electrics_list_possible_faults ();
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func (g_free);
	YamlSequence        *list;
	guint                i;

	if (!_lrg_terrain_rd_sequence (rd, node, "/electrics/faults", &list))
		return FALSE;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		const gchar *name;

		if (!_lrg_terrain_rd_string (rd, yaml_sequence_get_element (list, i), "/electrics/faults", &name))
			return FALSE;
		if (!g_strv_contains ((const gchar *const *) all, name))
			return _lrg_terrain_rd_fail (rd, "/electrics/faults", "there is no fault '%s'", name);
		g_ptr_array_add (names, g_strdup (name));
	}
	g_ptr_array_add (names, NULL);
	*out = (gchar **) g_ptr_array_free (g_steal_pointer (&names), FALSE);
	return TRUE;
}

static gboolean
read_all (TerrainReader             *rd,
          YamlNode                  *node,
          const LrgMotorVehicleSpec *vehicle,
          gdouble                    mass,
          Part                      *part)
{
	static const gchar *const keys[] = {
		"volts", "capacity", "cold_amps", "charge", "worn", "alternator", "alternator_ratio", "regulator", "led", "watts", "fuses", "ignition", "standby", "faults", NULL
	};
	static const gchar   path[] = "/electrics";
	LrgCarElectricsSpec *spec = &part->spec;
	g_autoptr(GError)    error = NULL;
	const gboolean       burns = vehicle->power != LRG_MOTOR_POWER_ELECTRIC;
	const gdouble        litres = burns ? vehicle->engine.displacement : 0.0;
	const gboolean       diesel = burns && vehicle->engine.kind == LRG_COMBUSTION_KIND_DIESEL;
	YamlMapping         *map = NULL;
	gdouble              volts = mass > TRUCK_MASS ? 24.0 : 12.0;

	if (node != NULL && (!_lrg_terrain_rd_mapping (rd, node, path, &map) || !_lrg_car_read_only (rd, map, path, keys) ||
	                     !_lrg_car_read_number (rd, map, path, "volts", 12.0, 24.0, &volts)))
		return FALSE;
	if (volts != 12.0 && volts != 24.0)
		return _lrg_terrain_rd_fail (rd, "/electrics/volts", "a car has 12 or 24");

	/* no engine to turn: a small battery does */
	lrg_car_electrics_spec_init (spec, volts, burns ? litres : 0.7, diesel);
	spec->starter_torque = burns ? vehicle->engine.starter_torque : 0.0;
	if (burns)
		spec->starter_rpm = vehicle->engine.starter_rpm;
	else
		spec->watts[LRG_CAR_LOAD_FUEL_PUMP] = 0.0;
	spec->converter = vehicle->power != LRG_MOTOR_POWER_COMBUSTION;
	if (map == NULL)
		return TRUE;

	if (!_lrg_car_read_number (rd, map, path, "capacity", 1.0, 5000.0, &spec->capacity))
		return FALSE;
	/* a bigger one gives more too */
	spec->cold_amps = (volts > 12.0 ? 5.5 : 9.0) * spec->capacity;
	if (!_lrg_car_read_number (rd, map, path, "cold_amps", 1.0, 20000.0, &spec->cold_amps) ||
	    !_lrg_car_read_number (rd, map, path, "charge", 0.0, 1.0, &spec->charge) ||
	    !_lrg_car_read_number (rd, map, path, "worn", 0.0, 1.0, &spec->worn) ||
	    !_lrg_car_read_number (rd, map, path, "alternator", 0.0, 2000.0, &spec->alternator) ||
	    !_lrg_car_read_number (rd, map, path, "alternator_ratio", 0.1, 20.0, &spec->alternator_ratio) ||
	    !_lrg_car_read_number (rd, map, path, "regulator", volts, 1.4 * volts, &spec->regulator) ||
	    !_lrg_car_read_number (rd, map, path, "ignition", 0.0, 5000.0, &spec->ignition) ||
	    !_lrg_car_read_number (rd, map, path, "standby", 0.0, 100.0, &spec->standby) ||
	    !read_loads (rd, map, "watts", 0.0, 1e4, spec->watts) ||
	    !read_loads (rd, map, "fuses", 0.5, 1000.0, spec->fuses) ||
	    (yaml_mapping_has_member (map, "led") && !read_led (rd, yaml_mapping_get_member (map, "led"), &spec->led)) ||
	    (yaml_mapping_has_member (map, "faults") && !read_faults (rd, yaml_mapping_get_member (map, "faults"), &part->faults)))
		return FALSE;
	if (!lrg_car_electrics_spec_check (spec, &error))
		return _lrg_terrain_rd_fail (rd, path, "%s", error->message);
	return TRUE;
}

static gpointer
electric_read_part (TerrainReader             *rd,
                    YamlNode                  *node,
                    const LrgMotorVehicleSpec *spec,
                    gdouble                    mass)
{
	Part *part = g_new0 (Part, 1);

	if (read_all (rd, node, spec, mass, part))
		return part;
	electric_free_part (part);
	return NULL;
}

static GObject *
electric_make (LrgCarCase    *of,
               gconstpointer  data,
               GError       **error)
{
	const Part      *part = data;
	LrgCarElectrics *self = lrg_car_electrics_new (&part->spec, of->outside.temperature, error);
	guint            i;

	/* a fault of what this car does not have is none */
	for (i = 0; self != NULL && part->faults != NULL && part->faults[i] != NULL; i++)
		(void) lrg_car_electrics_add_fault_by_name (self, part->faults[i], NULL);
	return (GObject *) self;
}

static void
electric_before (GObject    *object,
                 LrgCarCase *of,
                 gdouble     seconds)
{
	LrgCarElectrics      *self = LRG_CAR_ELECTRICS (object);
	LrgCarReading        *reading = of->reading;
	LrgCarElectricsInput  in;
	LrgCarElectricsOutput out;
	guint                 i;

	memset (&in, 0, sizeof in);
	/* the first of all systems: what stands there is what the switches ask for */
	for (i = 0; i < LRG_CAR_LOAD_LAST; i++)
		in.want[i] = reading->lit[i];
	in.ignition = of->controls->ignition != FALSE;
	in.rpm = of->spec->power == LRG_MOTOR_POWER_ELECTRIC ? 0.0 : reading->motor.rpm;
	in.temperature = of->outside.temperature;
	in.drive_charge = reading->motor.charge;
	lrg_car_electrics_step (self, &in, seconds, &out);

	lrg_motor_vehicle_set_starter_strength (of->vehicle, out.starter);
	lrg_motor_vehicle_set_accessory_torque (of->vehicle, LRG_MOTOR_ACCESSORY_ALTERNATOR, out.torque);
	/* no spark and no fuel */
	if (!out.sparks)
		of->controls->ignition = FALSE;

	for (i = 0; i < LRG_CAR_LOAD_LAST; i++)
	{
		reading->lit[i] = out.lit[i];
		of->works[i] = lrg_car_electrics_get_ready (self, (LrgCarLoad) i);
	}
	/* these are switched by systems that come later: they say how fast they turn */
	reading->lit[LRG_CAR_LOAD_COOLING_FAN] = 0.0;
	reading->lit[LRG_CAR_LOAD_COMPRESSOR] = 0.0;
	reading->volts = out.volts;
	reading->amps = out.amps;
	reading->battery = out.battery;
	if (out.warning)
		reading->warnings |= LRG_CAR_WARNING_BATTERY;
	else
		reading->warnings &= ~(guint) LRG_CAR_WARNING_BATTERY;
}

/* What the systems behind it have switched on takes its current in the next step. */
static void
electric_after (GObject    *object,
                LrgCarCase *of,
                gdouble     seconds)
{
	static const LrgCarLoad theirs[] = { LRG_CAR_LOAD_COOLING_FAN, LRG_CAR_LOAD_COMPRESSOR };
	LrgCarElectrics        *self = LRG_CAR_ELECTRICS (object);
	guint                   i;

	(void) seconds;
	for (i = 0; i < G_N_ELEMENTS (theirs); i++)
	{
		const gdouble works = lrg_car_electrics_get_ready (self, theirs[i]);

		lrg_car_electrics_set_demand (self, theirs[i], works > 0.01 ? of->reading->lit[theirs[i]] / works : 0.0);
	}
}

static void
electric_drop (GObject    *object,
               LrgCarCase *of)
{
	(void) object;
	lrg_motor_vehicle_set_starter_strength (of->vehicle, 1.0);
	lrg_motor_vehicle_set_accessory_torque (of->vehicle, LRG_MOTOR_ACCESSORY_ALTERNATOR, 0.0);
}

const LrgCarSystemClass _lrg_car_electric_system = {
	{ LRG_VEHICLE_SYSTEM_ELECTRIC, NULL, NULL },
	"electrics",
	electric_read_part,
	electric_free_part,
	electric_make,
	NULL,
	electric_before,
	electric_after,
	electric_drop
};
