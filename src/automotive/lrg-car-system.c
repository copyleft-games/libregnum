/* lrg-car-system.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The table of the systems of a car, and what carries those of one vehicle.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-car-crumple-private.h"
#include "lrg-car-occupants-private.h"
#include "lrg-car-system-private.h"

/* of the names of a save, more than there will be */
#define MOST_ROWS 64

/* The rows, in the order that they are worked out: what gives current and heat comes
 * before what uses it. */
static const LrgCarSystemClass *const rows[] = {
	&_lrg_car_electric_class,
	&_lrg_car_cooling_class,
	&_lrg_car_oil_class,
	&_lrg_car_wear_class,
	&_lrg_car_tire_air_class,
	&_lrg_car_brakes_class,
	&_lrg_car_cabin_class,
	&_lrg_car_glass_class,
	&_lrg_car_crumple_row,
	&_lrg_car_occupants_row,
	NULL
};

#define N_ROWS (G_N_ELEMENTS (rows) - 1)

struct _LrgCarSystems
{
	GObject *objects[G_N_ELEMENTS (rows)];
	guint    parts[G_N_ELEMENTS (rows)];
};

/* ==========================================================================
 * Names
 * ========================================================================== */

GType
lrg_car_lights_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CAR_LIGHTS_OFF, "LRG_CAR_LIGHTS_OFF", "off" },
			{ LRG_CAR_LIGHTS_SIDE, "LRG_CAR_LIGHTS_SIDE", "side" },
			{ LRG_CAR_LIGHTS_LOW, "LRG_CAR_LIGHTS_LOW", "low" },
			{ LRG_CAR_LIGHTS_HIGH, "LRG_CAR_LIGHTS_HIGH", "high" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgCarLights"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_car_load_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CAR_LOAD_STARTER, "LRG_CAR_LOAD_STARTER", "starter" },
			{ LRG_CAR_LOAD_SIDE, "LRG_CAR_LOAD_SIDE", "side" },
			{ LRG_CAR_LOAD_LOW, "LRG_CAR_LOAD_LOW", "low" },
			{ LRG_CAR_LOAD_HIGH, "LRG_CAR_LOAD_HIGH", "high" },
			{ LRG_CAR_LOAD_BRAKE, "LRG_CAR_LOAD_BRAKE", "brake" },
			{ LRG_CAR_LOAD_REVERSE, "LRG_CAR_LOAD_REVERSE", "reverse" },
			{ LRG_CAR_LOAD_LEFT, "LRG_CAR_LOAD_LEFT", "left" },
			{ LRG_CAR_LOAD_RIGHT, "LRG_CAR_LOAD_RIGHT", "right" },
			{ LRG_CAR_LOAD_HORN, "LRG_CAR_LOAD_HORN", "horn" },
			{ LRG_CAR_LOAD_WIPERS, "LRG_CAR_LOAD_WIPERS", "wipers" },
			{ LRG_CAR_LOAD_WASHER, "LRG_CAR_LOAD_WASHER", "washer" },
			{ LRG_CAR_LOAD_BLOWER, "LRG_CAR_LOAD_BLOWER", "blower" },
			{ LRG_CAR_LOAD_COOLING_FAN, "LRG_CAR_LOAD_COOLING_FAN", "cooling-fan" },
			{ LRG_CAR_LOAD_REAR_HEATER, "LRG_CAR_LOAD_REAR_HEATER", "rear-heater" },
			{ LRG_CAR_LOAD_COMPRESSOR, "LRG_CAR_LOAD_COMPRESSOR", "compressor" },
			{ LRG_CAR_LOAD_FUEL_PUMP, "LRG_CAR_LOAD_FUEL_PUMP", "fuel-pump" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgCarLoad"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_car_warning_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_CAR_WARNING_BATTERY, "LRG_CAR_WARNING_BATTERY", "battery" },
			{ LRG_CAR_WARNING_OIL, "LRG_CAR_WARNING_OIL", "oil" },
			{ LRG_CAR_WARNING_COOLANT, "LRG_CAR_WARNING_COOLANT", "coolant" },
			{ LRG_CAR_WARNING_BRAKES, "LRG_CAR_WARNING_BRAKES", "brakes" },
			{ LRG_CAR_WARNING_TIRES, "LRG_CAR_WARNING_TIRES", "tires" },
			{ LRG_CAR_WARNING_FUEL, "LRG_CAR_WARNING_FUEL", "fuel" },
			{ LRG_CAR_WARNING_ENGINE, "LRG_CAR_WARNING_ENGINE", "engine" },
			{ LRG_CAR_WARNING_AIDS, "LRG_CAR_WARNING_AIDS", "aids" },
			{ LRG_CAR_WARNING_AIR, "LRG_CAR_WARNING_AIR", "air" },
			{ LRG_CAR_WARNING_BELT, "LRG_CAR_WARNING_BELT", "belt" },
			{ 0, NULL, NULL }
		};
		GType made = g_flags_register_static (g_intern_static_string ("LrgCarWarning"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

const LrgCarSystemClass * const *
_lrg_car_system_list (guint *n)
{
	*n = N_ROWS;
	return rows;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

gboolean
_lrg_car_system_is_key (const gchar *key)
{
	guint i;

	for (i = 0; rows[i] != NULL; i++)
		if (g_strcmp0 (rows[i]->key, key) == 0)
			return TRUE;
	return FALSE;
}

gpointer *
_lrg_car_system_read_parts (TerrainReader             *rd,
                            YamlMapping               *vehicle,
                            const LrgMotorVehicleSpec *spec,
                            gdouble                    mass)
{
	gpointer *parts = g_new0 (gpointer, G_N_ELEMENTS (rows));
	guint     i;

	for (i = 0; rows[i] != NULL; i++)
	{
		const gchar *key = rows[i]->key;
		YamlNode    *node = key != NULL && yaml_mapping_has_member (vehicle, key) ? yaml_mapping_get_member (vehicle, key) : NULL;

		if (rows[i]->read_part == NULL)
			continue;
		parts[i] = rows[i]->read_part (rd, node, spec, mass);
		if (parts[i] == NULL)
		{
			_lrg_car_system_free_parts (parts);
			return NULL;
		}
	}
	return parts;
}

void
_lrg_car_system_free_parts (gpointer *parts)
{
	guint i;

	if (parts == NULL)
		return;
	for (i = 0; rows[i] != NULL; i++)
		if (parts[i] != NULL)
			rows[i]->free_part (parts[i]);
	g_free (parts);
}

gboolean
_lrg_car_read_number (TerrainReader *rd,
                      YamlMapping   *map,
                      const gchar   *path,
                      const gchar   *key,
                      gdouble        least,
                      gdouble        most,
                      gdouble       *out)
{
	g_autofree gchar *place = NULL;
	YamlNode         *node;
	gfloat            coarse;

	if (!yaml_mapping_has_member (map, key))
		return TRUE;
	place = g_strdup_printf ("%s/%s", path, key);
	node = yaml_mapping_get_member (map, key);
	if (!_lrg_terrain_rd_number (rd, node, place, least, most, &coarse))
		return FALSE;
	/* with all its digits */
	*out = CLAMP (g_ascii_strtod (yaml_node_get_scalar (node), NULL), least, most);
	return TRUE;
}

gboolean
_lrg_car_read_place (TerrainReader *rd,
                     YamlMapping   *map,
                     const gchar   *path,
                     const gchar   *key,
                     gdouble       *out)
{
	g_autofree gchar *place = NULL;
	gfloat            at[3];
	guint             n, k;

	if (!yaml_mapping_has_member (map, key))
		return TRUE;
	place = g_strdup_printf ("%s/%s", path, key);
	if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_member (map, key), place, 3, 3, at, &n))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		if (!(fabsf (at[k]) <= 100.0f))
			return _lrg_terrain_rd_fail (rd, place, "is not on any vehicle");
		out[k] = (gdouble) at[k];
	}
	return TRUE;
}

gboolean
_lrg_car_read_only (TerrainReader      *rd,
                    YamlMapping        *map,
                    const gchar        *path,
                    const gchar *const *keys)
{
	guint i;

	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);

		if (!g_strv_contains (keys, key))
		{
			g_autofree gchar *place = g_strdup_printf ("%s/%s", path, key);

			return _lrg_terrain_rd_fail (rd, place, "unknown key");
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Those of one vehicle
 * ========================================================================== */

LrgCarSystems *
_lrg_car_systems_new (void)
{
	return g_new0 (LrgCarSystems, 1);
}

void
_lrg_car_systems_free (LrgCarSystems *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; rows[i] != NULL; i++)
		g_clear_object (&self->objects[i]);
	g_free (self);
}

/* A new one of row @i, or none when it cannot be: that is said once, and it stays off. */
static void
make (LrgCarSystems *self,
      LrgCarCase    *of,
      guint          i)
{
	g_autoptr(GError) error = NULL;

	g_clear_object (&self->objects[i]);
	self->objects[i] = rows[i]->make (of, _lrg_motor_vehicle_def_get_part (of->def, i), &error);
	if (self->objects[i] == NULL)
		g_warning ("motor-vehicle3d: %s: %s", rows[i]->names[0], error != NULL ? error->message : "cannot be made");
	else if (rows[i]->set_parts != NULL)
		rows[i]->set_parts (self->objects[i], self->parts[i]);
}

void
_lrg_car_systems_choose (LrgCarSystems *self,
                         LrgCarCase    *of,
                         const guint   *parts)
{
	guint i;

	for (i = 0; rows[i] != NULL; i++)
	{
		const guint was = self->parts[i];

		if (was == parts[i])
			continue;
		self->parts[i] = parts[i];
		if (was == 0)
			make (self, of, i);
		else if (parts[i] == 0)
		{
			if (rows[i]->drop != NULL && self->objects[i] != NULL)
				rows[i]->drop (self->objects[i], of);
			g_clear_object (&self->objects[i]);
		}
		else if (self->objects[i] != NULL && rows[i]->set_parts != NULL)
			rows[i]->set_parts (self->objects[i], parts[i]);
	}
}

gboolean
_lrg_car_systems_are_any (LrgCarSystems *self)
{
	guint i;

	for (i = 0; rows[i] != NULL; i++)
		if (self->objects[i] != NULL)
			return TRUE;
	return FALSE;
}

void
_lrg_car_systems_before (LrgCarSystems *self,
                         LrgCarCase    *of,
                         gdouble        seconds)
{
	guint i;

	for (i = 0; rows[i] != NULL; i++)
		if (self->objects[i] != NULL && rows[i]->ask != NULL)
			rows[i]->ask (self->objects[i], of);
	for (i = 0; rows[i] != NULL; i++)
		if (self->objects[i] != NULL)
			rows[i]->before (self->objects[i], of, seconds);
	for (i = 0; rows[i] != NULL; i++)
		if (self->objects[i] != NULL && rows[i]->settle != NULL)
			rows[i]->settle (self->objects[i], of, seconds);
}

void
_lrg_car_systems_after (LrgCarSystems *self,
                        LrgCarCase    *of,
                        gdouble        seconds)
{
	guint i;

	for (i = 0; rows[i] != NULL; i++)
		if (self->objects[i] != NULL && rows[i]->after != NULL)
			rows[i]->after (self->objects[i], of, seconds);
}

GObject *
_lrg_car_systems_get (LrgCarSystems *self,
                      const gchar   *name)
{
	guint i, k;

	for (i = 0; rows[i] != NULL; i++)
		for (k = 0; k < LRG_CAR_SYSTEM_NAMES; k++)
			if (g_strcmp0 (rows[i]->names[k], name) == 0)
				return (self->parts[i] & (1u << k)) != 0 ? self->objects[i] : NULL;
	return NULL;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

void
_lrg_car_systems_save (LrgCarSystems  *self,
                       LrgStateBuffer *buffer)
{
	guint i, n = 0;

	for (i = 0; rows[i] != NULL; i++)
		n += self->objects[i] != NULL;
	lrg_state_buffer_write_uint32 (buffer, n);
	for (i = 0; rows[i] != NULL; i++)
		if (self->objects[i] != NULL)
		{
			g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new ();
			const guint8             *data;
			gsize                     size;

			/* by name and as a whole, so that a game without it can pass it over */
			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->objects[i]), own);
			data = lrg_state_buffer_get_data (own, &size);
			lrg_state_buffer_write_string (buffer, rows[i]->names[0]);
			lrg_state_buffer_write_data (buffer, data, size);
		}
}

gboolean
_lrg_car_systems_load (LrgCarSystems   *self,
                       LrgCarCase      *of,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	gboolean loaded[G_N_ELEMENTS (rows)] = { FALSE };
	guint    n, i, k;

	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n > MOST_ROWS)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "No car has so many systems");
		return FALSE;
	}
	for (k = 0; k < n; k++)
	{
		g_autofree gchar         *name = lrg_state_buffer_read_string (buffer);
		g_autoptr(GBytes)         data = lrg_state_buffer_read_data (buffer);
		g_autoptr(LrgStateBuffer) own = NULL;

		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		for (i = 0; rows[i] != NULL && g_strcmp0 (rows[i]->names[0], name) != 0; i++)
			;
		if (rows[i] == NULL)
			continue;
		if (self->objects[i] == NULL)
		{
			if (rows[i]->drop != NULL)
				rows[i]->drop (NULL, of);
			continue;
		}
		own = lrg_state_buffer_new_from_bytes (data);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->objects[i]), own, error))
			return FALSE;
		loaded[i] = TRUE;
	}
	for (i = 0; rows[i] != NULL; i++)
		if (self->objects[i] != NULL && !loaded[i])
			make (self, of, i);
	return TRUE;
}

void
_lrg_car_give_strength (LrgCarCase *of)
{
	LrgCombustion *engine = lrg_motor_vehicle_get_engine (of->vehicle);

	if (engine != NULL)
		lrg_combustion_set_strength (engine, LRG_COMBUSTION_FACTOR_WEAR, of->seized ? 0.0 : CLAMP (of->strength, 0.0, 1.0));
	/* no starter turns it any more */
	if (of->seized)
		of->controls->starter = FALSE;
}

/* ==========================================================================
 * Stand-ins
 * ========================================================================== */

/* How it stands, as a gauge for slopes has it. */
static void
find_lean (LrgCarCase    *of,
           LrgCarReading *out)
{
	LrgDynamicsWorld *physics = NULL;
	const guint       body = lrg_motor_vehicle_get_body (of->vehicle, &physics);
	gfloat            at[16];

	if (physics == NULL || body == LRG_PHYSICS_NO_BODY || !lrg_dynamics_world_get_transform (physics, body, at, NULL))
		return;
	/* how much of its X points up, and of its Z down */
	out->pitch = lrg_det_asin (CLAMP ((gdouble) at[1], -1.0, 1.0)) * (180.0 / G_PI);
	out->roll = lrg_det_asin (CLAMP (-(gdouble) at[9], -1.0, 1.0)) * (180.0 / G_PI);
}

void
_lrg_car_begin_reading (LrgCarCase *of)
{
	LrgCarReading          *out = of->reading;
	const LrgCarSwitches   *is = of->switches;
	const LrgMotorControls *by = of->controls;
	LrgDriveAidsOutput      aided;
	const gdouble           metres = out->odometer;
	gboolean               *on = of->lit_by;
	gboolean                key;
	guint                   i;

	memset (out, 0, sizeof *out);
	memset (of->lit_by, 0, sizeof of->lit_by);
	of->belt = of->strength = of->grinds = 1.0;
	of->seized = FALSE;
	of->worn = of->heater_watts = 0.0;
	lrg_motor_vehicle_read (of->vehicle, &out->motor);
	key = by->ignition != FALSE;

	on[LRG_CAR_LOAD_STARTER] = by->starter != FALSE;
	on[LRG_CAR_LOAD_SIDE] = is->lights != LRG_CAR_LIGHTS_OFF;
	on[LRG_CAR_LOAD_LOW] = is->lights == LRG_CAR_LIGHTS_LOW || is->lights == LRG_CAR_LIGHTS_HIGH;
	on[LRG_CAR_LOAD_HIGH] = is->lights == LRG_CAR_LIGHTS_HIGH;
	on[LRG_CAR_LOAD_BRAKE] = by->brake > 0.0;
	on[LRG_CAR_LOAD_REVERSE] = key && out->motor.gear < 0;
	on[LRG_CAR_LOAD_LEFT] = is->hazard || (key && is->indicator < 0);
	on[LRG_CAR_LOAD_RIGHT] = is->hazard || (key && is->indicator > 0);
	on[LRG_CAR_LOAD_HORN] = is->horn != FALSE;
	on[LRG_CAR_LOAD_WIPERS] = key && is->wipers > 0;
	on[LRG_CAR_LOAD_WASHER] = key && is->washer;
	on[LRG_CAR_LOAD_BLOWER] = key && is->blower > 0.0;
	on[LRG_CAR_LOAD_REAR_HEATER] = key && is->rear_heater;
	on[LRG_CAR_LOAD_FUEL_PUMP] = key && of->spec->power != LRG_MOTOR_POWER_ELECTRIC && of->spec->power != LRG_MOTOR_POWER_NONE;

	/* it all works as made */
	for (i = 0; i < LRG_CAR_LOAD_LAST; i++)
		out->lit[i] = on[i] ? 1.0 : 0.0;
	out->lit[LRG_CAR_LOAD_BLOWER] *= is->blower;
	if (on[LRG_CAR_LOAD_WIPERS])
		out->lit[LRG_CAR_LOAD_WIPERS] = is->wipers >= 3 ? 1.0 : 0.65;

	/* a car that is well, and warm */
	out->volts = out->motor.running || of->spec->power == LRG_MOTOR_POWER_ELECTRIC ? 14.2 : 12.6;
	out->battery = 1.0;
	out->coolant = 90.0;
	out->oil_temperature = 95.0;
	/* a relief valve holds it at some 4 bar from the middle of the revs */
	out->oil_pressure = out->motor.running ? MIN (100.0 + 0.1 * out->motor.rpm, 400.0) : 0.0;
	out->brake_pressure[0] = out->brake_pressure[1] = 8000.0 * by->brake;
	out->brake_fluid = 1.0;
	out->outside_temperature = of->outside.temperature - 273.15;
	out->outside_humidity = of->outside.humidity;
	out->brake_heat = out->outside_temperature;
	out->fuel = of->spec->power == LRG_MOTOR_POWER_ELECTRIC ? out->motor.charge : of->spec->tank > 0.0 ? out->motor.fuel / of->spec->tank : 1.0;
	if (of->spec->power != LRG_MOTOR_POWER_ELECTRIC)
	{
		LrgCombustionOutput engine;

		lrg_combustion_read (lrg_motor_vehicle_get_engine (of->vehicle), &engine);
		out->boost = engine.boost;
	}
	find_lean (of, out);
	out->n_tires = of->spec->n_axles * 2;
	for (i = 0; i < of->spec->n_axles * 2; i++)
		out->tire_pressure[i] = lrg_tire_get_pressure (lrg_motor_vehicle_get_tire (of->vehicle, i / 2, i % 2));
	out->cabin_temperature = 21.0;
	out->cabin_humidity = 0.45;
	out->clearness = 1.0;
	out->odometer = metres;

	if (by->hand_brake > 0.05)
		out->warnings |= LRG_CAR_WARNING_BRAKES;
	if (lrg_motor_vehicle_get_uses_fuel (of->vehicle) && of->spec->tank > 0.0 && out->motor.fuel < 0.1 * of->spec->tank && of->spec->power != LRG_MOTOR_POWER_ELECTRIC)
		out->warnings |= LRG_CAR_WARNING_FUEL;
	lrg_motor_vehicle_get_aided (of->vehicle, &aided);
	if (aided.anti_lock || aided.traction || aided.stability)
		out->warnings |= LRG_CAR_WARNING_AIDS;
}

void
_lrg_car_tell_leaks (LrgCarCase          *of,
                     const gchar * const *names,
                     const LrgCarLeak    *is,
                     guint                n)
{
	static const gdouble nowhere[3] = { 0.0, 0.0, 0.0 };
	LrgCarLeaks         *leaks = of->entity != NULL ? lrg_car_leaks_peek (G_OBJECT (of->entity)) : NULL;
	guint                i;

	if (leaks == NULL)
		return;
	for (; *names != NULL; names++)
	{
		for (i = 0; i < n; i++)
			if (g_str_equal (is[i].name, *names))
				break;
		if (i < n)
			(void) lrg_car_leaks_set (leaks, is[i].name, is[i].liquid, is[i].place, is[i].rate);
		else
			(void) lrg_car_leaks_set (leaks, *names, "water", nowhere, 0.0);
	}
}
