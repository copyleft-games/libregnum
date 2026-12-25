/* lrg-ageing-settings-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAgeingSettingsComponent: a property for each setting, made from the one table.
 */

#include "config.h"

#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-ageing-component.h"
#include "lrg-ageing-settings-component.h"
#include "lrg-ageing-settings-private.h"

typedef struct
{
	LrgAgeingSettings *settings;
} LrgAgeingSettingsComponentPrivate;

G_DEFINE_TYPE_WITH_PRIVATE (LrgAgeingSettingsComponent, lrg_ageing_settings_component, LRG_TYPE_COMPONENT)

#define PRIVATE(self) ((LrgAgeingSettingsComponentPrivate *) lrg_ageing_settings_component_get_instance_private (self))

LrgAgeingSettings *
lrg_ageing_settings_component_get_settings (LrgAgeingSettingsComponent *self)
{
	LrgAgeingSettings *settings;
	LrgWorld3D        *world;

	g_return_val_if_fail (LRG_IS_AGEING_SETTINGS_COMPONENT (self), NULL);
	settings = PRIVATE (self)->settings;
	/* those above it may have come or gone */
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	_lrg_ageing_settings_set_parent (settings, LRG_IS_AGEING_COMPONENT (self) ? lrg_ageing_settings_get_for_world (world) :
	                                           _lrg_ageing_settings_get_of_project (world));
	return settings;
}

LrgAgeingSettingsComponent *
lrg_ageing_settings_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_AGEING_SETTINGS_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (all, i);

		if (!LRG_IS_AGEING_COMPONENT (c) && lrg_component_get_enabled (c) && lrg_component_get_entity (c) != NULL &&
		    lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (c)))
			return LRG_AGEING_SETTINGS_COMPONENT (c);
	}
	return NULL;
}

#define OF_LEVEL "lrg-ageing-level-settings"

LrgAgeingSettingsComponent *
_lrg_ageing_settings_component_of (LrgWorld3D *world)
{
	LrgAgeingSettingsComponent *known = g_object_get_data (G_OBJECT (world), OF_LEVEL);

	/* most levels have none, and each thing asks at each step */
	if (known == NULL)
		return NULL;
	if (lrg_component_get_enabled (LRG_COMPONENT (known)) && lrg_component_get_entity (LRG_COMPONENT (known)) != NULL &&
	    lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (LRG_COMPONENT (known))))
		return known;
	return lrg_ageing_settings_component_find (world);
}

static void
lrg_ageing_settings_component_world_entered (LrgComponent *component,
                                             LrgWorld3D   *world)
{
	if (!LRG_IS_AGEING_COMPONENT (component) && g_object_get_data (G_OBJECT (world), OF_LEVEL) == NULL)
		g_object_set_data (G_OBJECT (world), OF_LEVEL, component);
}

static void
lrg_ageing_settings_component_world_exited (LrgComponent *component,
                                            LrgWorld3D   *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	if (g_object_get_data (G_OBJECT (world), OF_LEVEL) != component)
		return;
	g_object_set_data (G_OBJECT (world), OF_LEVEL, NULL);
	/* another one may be there */
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_AGEING_SETTINGS_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (g_ptr_array_index (all, i) != component && !LRG_IS_AGEING_COMPONENT (g_ptr_array_index (all, i)))
		{
			g_object_set_data (G_OBJECT (world), OF_LEVEL, g_ptr_array_index (all, i));
			break;
		}
}

static void
lrg_ageing_settings_component_finalize (GObject *object)
{
	g_object_unref (PRIVATE (LRG_AGEING_SETTINGS_COMPONENT (object))->settings);
	G_OBJECT_CLASS (lrg_ageing_settings_component_parent_class)->finalize (object);
}

static void
lrg_ageing_settings_component_get_property (GObject    *object,
                                            guint       prop_id,
                                            GValue     *value,
                                            GParamSpec *pspec)
{
	LrgAgeingSettings *settings = PRIVATE (LRG_AGEING_SETTINGS_COMPONENT (object))->settings;

	if (prop_id == 0 || prop_id > SET_N)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_value_set_double (value, lrg_ageing_settings_is_set (settings, pspec->name) ? lrg_ageing_settings_get (settings, pspec->name) : -1.0);
}

static void
lrg_ageing_settings_component_set_property (GObject      *object,
                                            guint         prop_id,
                                            const GValue *value,
                                            GParamSpec   *pspec)
{
	LrgAgeingSettings *settings = PRIVATE (LRG_AGEING_SETTINGS_COMPONENT (object))->settings;

	if (prop_id == 0 || prop_id > SET_N)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	if (g_value_get_double (value) < 0.0)
		lrg_ageing_settings_unset (settings, pspec->name);
	else
		lrg_ageing_settings_set (settings, pspec->name, g_value_get_double (value));
}

static void
lrg_ageing_settings_component_class_init (LrgAgeingSettingsComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	guint         i;

	object_class->finalize = lrg_ageing_settings_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_ageing_settings_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_ageing_settings_component_world_exited;
	object_class->get_property = lrg_ageing_settings_component_get_property;
	object_class->set_property = lrg_ageing_settings_component_set_property;
	for (i = 0; i < SET_N; i++)
	{
		const gchar        *name = i < SET_N_PARTS ? lrg_ageing_settings_list_parts ()[i] : lrg_ageing_settings_list_numbers ()[i - SET_N_PARTS];
		const gchar        *unit;
		gdouble             fallback;
		const gchar        *meaning = lrg_ageing_settings_describe (name, &unit, &fallback);
		g_autofree gchar   *blurb = i < SET_N_PARTS ? g_strdup_printf ("%s. 0: off, 1: as in life, below 0: as above it", meaning) :
		                                              g_strdup_printf ("%s; %g %s in life, below 0: as above it", meaning, fallback, unit);

		g_object_class_install_property (object_class, i + 1, g_param_spec_double (name, NULL, blurb, -1.0, 1e12, -1.0,
		                                                                          G_PARAM_READWRITE | G_PARAM_STATIC_NAME));
	}
}

static void
lrg_ageing_settings_component_init (LrgAgeingSettingsComponent *self)
{
	PRIVATE (self)->settings = lrg_ageing_settings_new (NULL);
}

LrgAgeingSettingsComponent *
lrg_ageing_settings_component_new (void)
{
	return g_object_new (LRG_TYPE_AGEING_SETTINGS_COMPONENT, NULL);
}
