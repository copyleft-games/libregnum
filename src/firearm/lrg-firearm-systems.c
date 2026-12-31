/* lrg-firearm-systems.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "lrg-firearm-component.h"
#include "lrg-firearm-systems.h"
#include "lrg-firearm-systems-private.h"
#include "lrg-shooter-component.h"
#include "../substance/lrg-substance-private.h"

typedef struct
{
	const gchar *name;
	const gchar *meaning;
	const gchar *cost;
	gboolean     standard;
} System;

static const System systems[] = {
	{ LRG_FIREARM_SYSTEM_TRAJECTORY, "bullets of a firearm3d take their time, fall and drift; off: straight and at once", "some 3 us a step for each bullet in the air", TRUE },
	{ LRG_FIREARM_SYSTEM_BARREL_HEAT, "barrels of a firearm3d get hot: groups open, cartridges go off by themselves; off: always cold", "some 2 us a step for each", FALSE },
	{ LRG_FIREARM_SYSTEM_FOULING, "a firearm3d gets dirty and wears, and jams by it; off: always clean", "nothing to speak of", FALSE },
	{ LRG_FIREARM_SYSTEM_HANDLING, "guns kick and sway in the hands of a shooter3d; off: they stay where they are aimed", "nothing to speak of", TRUE },
	{ LRG_FIREARM_SYSTEM_PROJECTILES, "bullets of a firearm3d are made of what their file says: noses open, hard cores go on alone or break; off: a lump of lead", "nothing to speak of", TRUE }
};

GType
lrg_firearm_preset_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_FIREARM_PRESET_UNSAID, "LRG_FIREARM_PRESET_UNSAID", "unsaid" },
			{ LRG_FIREARM_PRESET_SIMPLE, "LRG_FIREARM_PRESET_SIMPLE", "simple" },
			{ LRG_FIREARM_PRESET_STANDARD, "LRG_FIREARM_PRESET_STANDARD", "standard" },
			{ LRG_FIREARM_PRESET_FULL, "LRG_FIREARM_PRESET_FULL", "full" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgFirearmPreset", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* A level or a project may name them before there is any firearm. */
void
_lrg_firearm_systems_know (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (systems); i++)
	{
		lrg_substance_part_register (systems[i].name, systems[i].meaning);
		lrg_substance_part_set_cost (systems[i].name, systems[i].cost);
	}
}

const gchar * const *
lrg_firearm_system_list (void)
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
lrg_firearm_preset_has (LrgFirearmPreset  preset,
                        const gchar      *system)
{
	guint i;

	g_return_val_if_fail (system != NULL, LRG_SUBSTANCE_SWITCH_UNSAID);

	for (i = 0; i < G_N_ELEMENTS (systems) && !g_str_equal (systems[i].name, system); i++)
		;
	if (i == G_N_ELEMENTS (systems) || preset == LRG_FIREARM_PRESET_UNSAID)
		return LRG_SUBSTANCE_SWITCH_UNSAID;
	return preset == LRG_FIREARM_PRESET_FULL || (preset == LRG_FIREARM_PRESET_STANDARD && systems[i].standard) ? LRG_SUBSTANCE_SWITCH_ON : LRG_SUBSTANCE_SWITCH_OFF;
}

void
lrg_firearm_preset_apply (LrgFirearmPreset   preset,
                          LrgSubstanceParts *parts)
{
	guint i;

	g_return_if_fail (LRG_IS_SUBSTANCE_PARTS (parts));

	for (i = 0; i < G_N_ELEMENTS (systems); i++)
		lrg_substance_parts_set (parts, systems[i].name, lrg_firearm_preset_has (preset, systems[i].name));
}

/* what some switches say about it, by its name or by that of all */
static LrgSubstanceSwitch
ask (LrgSubstanceParts *parts,
     const gchar       *system)
{
	const LrgSubstanceSwitch says = parts != NULL ? lrg_substance_parts_get (parts, system) : LRG_SUBSTANCE_SWITCH_UNSAID;

	return says != LRG_SUBSTANCE_SWITCH_UNSAID || parts == NULL ? says : lrg_substance_parts_get (parts, LRG_SUBSTANCE_PARTS_ALL);
}

gboolean
lrg_firearm_system_is_on (GObject          *thing,
                          LrgFirearmPreset  preset,
                          const gchar      *system)
{
	LrgSubstanceSwitch says = LRG_SUBSTANCE_SWITCH_UNSAID;

	g_return_val_if_fail (system != NULL, FALSE);

	if (thing != NULL)
	{
		says = ask (lrg_substance_parts_peek (thing), system);
		/* what a material-parts3d beside it says is its own as well */
		if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
			says = ask (_lrg_substance_parts_get_of_file (thing), system);
	}
	if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
		says = lrg_firearm_preset_has (preset, system);
	if (says == LRG_SUBSTANCE_SWITCH_UNSAID)
		says = lrg_substance_part_get_state (thing, system);
	return says == LRG_SUBSTANCE_SWITCH_ON;
}
