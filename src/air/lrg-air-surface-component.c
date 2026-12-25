/* lrg-air-surface-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSurfaceComponent: a name of a material and a switch.
 */

#include "config.h"

#include "lrg-air-report-private.h"
#include "lrg-air-surface-component-private.h"

struct _LrgAirSurfaceComponent
{
	LrgComponent    parent_instance;

	gchar          *material;
	LrgAirMaterial *custom;
	gboolean        solid;
	gboolean        made;
	guint           version;       /* counts changes of the material */
	guint           told;            /* the version that was found to be no material */
};

G_DEFINE_FINAL_TYPE (LrgAirSurfaceComponent, lrg_air_surface_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_SOLID,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
lrg_air_surface_component_finalize (GObject *object)
{
	LrgAirSurfaceComponent *self = LRG_AIR_SURFACE_COMPONENT (object);

	g_free (self->material);
	g_clear_object (&self->custom);
	G_OBJECT_CLASS (lrg_air_surface_component_parent_class)->finalize (object);
}

static void
lrg_air_surface_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgAirSurfaceComponent *self = LRG_AIR_SURFACE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_value_set_string (value, self->material);
		break;
	case PROP_SOLID:
		g_value_set_boolean (value, self->solid);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_surface_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgAirSurfaceComponent *self = LRG_AIR_SURFACE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_free (self->material);
		self->material = g_value_dup_string (value);
		self->version++;
		break;
	case PROP_SOLID:
		self->solid = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_surface_component_class_init (LrgAirSurfaceComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_air_surface_component_finalize;
	object_class->get_property = lrg_air_surface_component_get_property;
	object_class->set_property = lrg_air_surface_component_set_property;

	/**
	 * LrgAirSurfaceComponent:material:
	 *
	 * A preset of #LrgAirMaterial (lrg_air_material_list_presets()); empty to
	 * guess it from the names of the entity and its materials.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is made of, for sound and heat", NULL,
	                                                 G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirSurfaceComponent:solid:
	 *
	 * Whether sound, gas and liquids see the entity.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SOLID] = g_param_spec_boolean ("solid", NULL, "Whether air stops at it", TRUE,
	                                               G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_surface_component_init (LrgAirSurfaceComponent *self)
{
	self->solid = TRUE;
}

LrgAirSurfaceComponent *
lrg_air_surface_component_new (const gchar *material)
{
	return g_object_new (LRG_TYPE_AIR_SURFACE_COMPONENT, "material", material, NULL);
}

void
lrg_air_surface_component_set_custom (LrgAirSurfaceComponent *self,
                                      LrgAirMaterial         *material)
{
	g_return_if_fail (LRG_IS_AIR_SURFACE_COMPONENT (self));
	g_return_if_fail (material == NULL || LRG_IS_AIR_MATERIAL (material));
	/* the same one may have other numbers now */
	g_set_object (&self->custom, material);
	self->version++;
}

guint
_lrg_air_surface_component_get_version (LrgAirSurfaceComponent *self)
{
	return self->version;
}

void
_lrg_air_surface_component_set_made (LrgAirSurfaceComponent *self)
{
	self->made = TRUE;
}

gboolean
_lrg_air_surface_component_is_made (LrgAirSurfaceComponent *self)
{
	return self->made;
}

LrgAirMaterial *
lrg_air_surface_component_ref_material (LrgAirSurfaceComponent *self)
{
	LrgAirMaterial *preset;

	g_return_val_if_fail (LRG_IS_AIR_SURFACE_COMPONENT (self), NULL);

	if (self->custom != NULL)
		return g_object_ref (self->custom);
	if (self->material == NULL || *self->material == '\0')
		return NULL;
	preset = lrg_air_material_new_preset (self->material);
	if (preset != NULL)
		return preset;
	/* a word that is no preset can still be a synonym of one */
	if (!_lrg_air_surface_component_is_known (self) && self->told != self->version + 1u)
	{
		LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
		const gchar *name = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;

		self->told = self->version + 1u;
		g_warning ("LrgAirSurfaceComponent: \"%s\" is of \"%s\", which is no material: it counts as plaster", name != NULL ? name : "",
		           self->material);
	}
	return lrg_air_material_new_guess (self->material);
}

gboolean
_lrg_air_surface_component_is_known (LrgAirSurfaceComponent *self)
{
	return self->custom != NULL || lrg_air_material_find_preset (self->material) != NULL;
}

gboolean
lrg_air_surface_component_get_solid (LrgAirSurfaceComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_SURFACE_COMPONENT (self), FALSE);
	return self->solid;
}

void
lrg_air_surface_component_set_solid (LrgAirSurfaceComponent *self,
                                     gboolean                solid)
{
	g_return_if_fail (LRG_IS_AIR_SURFACE_COMPONENT (self));
	g_object_set (self, "solid", solid, NULL);
}
