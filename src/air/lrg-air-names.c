/* lrg-air-names.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "../explosive/lrg-blowout-component.h"
#include "../explosive/lrg-grenade-component.h"
#include "../explosive/lrg-smoke-component.h"
#include "../explosive/lrg-sprayer-component.h"
#include "../firearm/lrg-firearm-component.h"
#include "../flame/lrg-flame-component.h"
#include "../foot/lrg-walker-component.h"
#include "../bond/lrg-bond-component.h"
#include "../depth/lrg-hull-component.h"
#include "../liquid/lrg-liquid-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-air-charge-component.h"
#include "lrg-air-component.h"
#include "lrg-air-devices.h"
#include "lrg-air-gun-component.h"
#include "lrg-air-names-private.h"
#include "lrg-air-pane-component.h"

AirNames *
_lrg_air_names_new (LrgWorld3D *world)
{
	static GType (*const types[]) (void) = { lrg_air_pane_component_get_type, lrg_air_tank_component_get_type,
		                                     lrg_air_charge_component_get_type, lrg_air_gun_component_get_type,
		                                     lrg_air_vent_component_get_type, lrg_air_source_component_get_type,
		                                     lrg_liquid_component_get_type, lrg_liquid_source_component_get_type,
		                                     lrg_air_component_get_type, lrg_hull_component_get_type,
		                                     lrg_vessel_component_get_type, lrg_pipe_component_get_type,
		                                     lrg_bond_source_component_get_type, lrg_dew_component_get_type,
		                                     /* these last: what was named before keeps its name */
		                                     lrg_walker_component_get_type, lrg_firearm_component_get_type,
		                                     lrg_flame_component_get_type, lrg_smoke_component_get_type,
		                                     lrg_sprayer_component_get_type, lrg_grenade_component_get_type,
		                                     lrg_blowout_component_get_type };
	AirNames             *self = g_new0 (AirNames, 1);
	g_autoptr(GHashTable) seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	guint                 t;
	guint                 i;

	self->by_name = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->by_entity = g_hash_table_new (NULL, NULL);
	for (t = 0; t < G_N_ELEMENTS (types); t++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, types[t] ());

		for (i = 0; i < all->len; i++)
		{
			LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
			gchar       *path;
			gchar       *name;
			guint        n;

			if (entity == NULL || g_hash_table_contains (self->by_entity, entity))
				continue;
			path = lrg_entity3d_get_path (entity);
			if (path == NULL)
				path = g_strdup ("");
			n = GPOINTER_TO_UINT (g_hash_table_lookup (seen, path));
			name = g_strdup_printf ("%s#%u", path, n);
			g_hash_table_insert (seen, path, GUINT_TO_POINTER (n + 1u));
			g_hash_table_insert (self->by_name, name, entity);
			g_hash_table_insert (self->by_entity, entity, name);
		}
	}
	return self;
}

void
_lrg_air_names_free (AirNames *self)
{
	if (self == NULL)
		return;
	g_hash_table_unref (self->by_entity);
	g_hash_table_unref (self->by_name);
	g_free (self);
}

const gchar *
_lrg_air_names_get (AirNames    *self,
                    LrgEntity3D *entity)
{
	return g_hash_table_lookup (self->by_entity, entity);
}

LrgEntity3D *
_lrg_air_names_find (AirNames    *self,
                     LrgWorld3D  *world,
                     const gchar *guid,
                     const gchar *name)
{
	LrgEntity3D *entity = guid != NULL && *guid != '\0' ? lrg_world3d_find_by_guid (world, guid) : NULL;

	return entity != NULL ? entity : name != NULL ? g_hash_table_lookup (self->by_name, name) : NULL;
}
