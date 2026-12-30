/* lrg-vehicle-systems.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The systems of a vehicle are parts like those of the materials, in one table: a system
 * that is new has one row here, with what is in its place while it is off.
 */

#include "config.h"

#include "../substance/lrg-substance-private.h"
#include "lrg-vehicle-systems.h"
#include "lrg-vehicle-systems-private.h"

typedef struct
{
	const gchar *name;
	const gchar *meaning;
	const gchar *cost;
	gboolean     standard;
	gboolean     unsaid;    /* what it is when nobody says anything */
} System;

static const System systems[] = {
	{ LRG_VEHICLE_SYSTEM_FUEL, "vehicles: the tank gets empty; off: never", "nothing to speak of", TRUE, FALSE },
	{ LRG_VEHICLE_SYSTEM_TIRE_WEAR, "vehicles: tires lose their tread; off: they stay as they are", "nothing to speak of", TRUE, FALSE },
	{ LRG_VEHICLE_SYSTEM_TIRE_HEAT, "vehicles: tires get warm and grip by it; off: always as warm as they like best", "nothing to speak of", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_GROUND, "wheels sink into ground that gives, where a level has it; off: it is hard", "up to 0.9 ms a step for a car in soil", TRUE, TRUE },
	{ LRG_VEHICLE_SYSTEM_ELECTRIC, "vehicles: battery, alternator, fuses; off: lamps, horn and starter just work", "up to 20 us a step for a car", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_BRAKE_FLUID, "vehicles: brakes by fluid in lines that can leak; off: the pedal brakes directly", "1 us a step for a car, 12 while the pedal is pressed or a line leaks", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_BRAKE_HEAT, "vehicles: hot brakes fade; off: never", "0.7 us a step for a car", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_TIRE_AIR, "vehicles: tires lose air and burst; off: the pressure of the file", "1.4 us a step for a car", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_COOLING, "vehicles: the engine gets hot; off: always warm, never too hot", "less than 1 us a step", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_OIL, "vehicles: oil with pressure, lost or used up; off: there is always enough", "less than 1 us a step", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_WEAR, "vehicles: clutch, pads, belts and engine wear; off: they last for ever", "less than 1 us a step", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_CABIN, "vehicles: warmth and moisture in the cabin; off: no climate", "1 us a step for a car", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_GLASS, "vehicles: fog, frost and rain on the panes; off: clear ones", "20 to 30 us a step for a car, 45 kB", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_CRUMPLE, "vehicles: the body crumples in a crash and takes up its energy; off: it is stiff", "nothing while it drives, 1.5 ms a step for a car that crashes", FALSE, FALSE },
	{ LRG_VEHICLE_SYSTEM_OCCUPANTS, "vehicles: people are thrown forward in a crash, into belt and airbag; off: the driver is only seen", "nothing while it drives, 0.1 ms a step for each while it crashes", FALSE, FALSE }
};

GType
lrg_vehicle_preset_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_VEHICLE_PRESET_UNSAID, "LRG_VEHICLE_PRESET_UNSAID", "unsaid" },
			{ LRG_VEHICLE_PRESET_SIMPLE, "LRG_VEHICLE_PRESET_SIMPLE", "simple" },
			{ LRG_VEHICLE_PRESET_STANDARD, "LRG_VEHICLE_PRESET_STANDARD", "standard" },
			{ LRG_VEHICLE_PRESET_FULL, "LRG_VEHICLE_PRESET_FULL", "full" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgVehiclePreset"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* A level or a project may name them before there is any vehicle. */
void
_lrg_vehicle_systems_know (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (systems); i++)
	{
		lrg_substance_part_register (systems[i].name, systems[i].meaning);
		lrg_substance_part_set_cost (systems[i].name, systems[i].cost);
	}
}

const gchar * const *
lrg_vehicle_system_list (void)
{
	static const gchar *names[G_N_ELEMENTS (systems) + 1];
	static gsize        done = 0;

	if (g_once_init_enter (&done))
	{
		guint i;

		for (i = 0; i < G_N_ELEMENTS (systems); i++)
			names[i] = systems[i].name;
		g_once_init_leave (&done, 1);
	}
	return names;
}

LrgSubstanceSwitch
lrg_vehicle_preset_has (LrgVehiclePreset  preset,
                        const gchar      *system)
{
	guint i;

	g_return_val_if_fail (system != NULL, LRG_SUBSTANCE_SWITCH_UNSAID);

	for (i = 0; i < G_N_ELEMENTS (systems); i++)
		if (g_str_equal (systems[i].name, system))
			break;
	if (i == G_N_ELEMENTS (systems) || preset == LRG_VEHICLE_PRESET_UNSAID)
		return LRG_SUBSTANCE_SWITCH_UNSAID;
	if (preset == LRG_VEHICLE_PRESET_FULL || (preset == LRG_VEHICLE_PRESET_STANDARD && systems[i].standard))
		return LRG_SUBSTANCE_SWITCH_ON;
	return LRG_SUBSTANCE_SWITCH_OFF;
}

void
lrg_vehicle_preset_apply (LrgVehiclePreset   preset,
                          LrgSubstanceParts *parts)
{
	const gchar * const *name;

	g_return_if_fail (LRG_IS_SUBSTANCE_PARTS (parts));

	for (name = lrg_vehicle_system_list (); *name != NULL; name++)
		lrg_substance_parts_set (parts, *name, lrg_vehicle_preset_has (preset, *name));
}

gboolean
lrg_vehicle_system_is_on (GObject          *thing,
                          LrgVehiclePreset  preset,
                          const gchar      *system)
{
	LrgSubstanceParts *own = thing != NULL ? lrg_substance_parts_peek (thing) : NULL;
	LrgSubstanceSwitch says = LRG_SUBSTANCE_SWITCH_UNSAID;

	g_return_val_if_fail (system != NULL, FALSE);

	(void) lrg_vehicle_system_list ();
	if (own != NULL)
	{
		says = lrg_substance_parts_get (own, system);
		if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
			says = lrg_substance_parts_get (own, LRG_SUBSTANCE_PARTS_ALL);
	}
	/* what a material-parts3d beside it says is its own as well */
	own = thing != NULL ? _lrg_substance_parts_get_of_file (thing) : NULL;
	if (says == LRG_SUBSTANCE_SWITCH_UNSAID && own != NULL)
	{
		says = lrg_substance_parts_get (own, system);
		if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
			says = lrg_substance_parts_get (own, LRG_SUBSTANCE_PARTS_ALL);
	}
	if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
		says = lrg_vehicle_preset_has (preset, system);
	if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
		says = lrg_substance_part_get_state (thing, system);
	if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
	{
		guint i;

		for (i = 0; i < G_N_ELEMENTS (systems); i++)
			if (g_str_equal (systems[i].name, system))
				return systems[i].unsaid;
	}
	return says == LRG_SUBSTANCE_SWITCH_ON;
}
