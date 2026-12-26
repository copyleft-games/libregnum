/* lrg-destructible-terrain-component.c - Craters in a terrain3d entity
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Joins on its first fixed update (the terrain3d component may load its
 * asset late), then keeps the destructible's placement in step with the
 * entity every fixed update. The asset's region-changed signal makes the
 * terrain3d component re-mesh and rebuild its collision.
 */

#include "config.h"

#include <string.h>

#include "lrg-destructible-terrain-component.h"
#include "lrg-terrain-component.h"
#include "../lrg-entity3d.h"
#include "../lrg-world3d.h"
#include "../../substance/lrg-made-of-private.h"
#include "../../destruction/lrg-destruction-world.h"
#include "../../destruction/lrg-destruction-material.h"
#include "../../destruction/lrg-destructible.h"

struct _LrgDestructibleTerrainComponent
{
	LrgComponent                parent_instance;

	gchar                      *material;
	gboolean           material_given;
	gdouble                     crater_scale;
	gdouble                     max_depth;
	gint                        scorch_material;
	LrgDestructibleHeightfield *heightfield;
};

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_CRATER_SCALE,
	PROP_MAX_DEPTH,
	PROP_SCORCH_MATERIAL,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgDestructibleTerrainComponent, lrg_destructible_terrain_component, LRG_TYPE_COMPONENT)

gboolean
lrg_destructible_terrain_component_join (LrgDestructibleTerrainComponent  *self,
                                         GError                          **error)
{
	LrgEntity3D                          *entity;
	LrgWorld3D                           *world;
	LrgTerrainComponent                  *terrain;
	LrgTerrainAsset                      *asset;
	g_autoptr(LrgDestructionMaterial)     material = NULL;
	g_autoptr(LrgDestructibleHeightfield) hf = NULL;
	g_autofree gchar                     *id = NULL;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN_COMPONENT (self), FALSE);

	if (self->heightfield != NULL)
		return TRUE;
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	if (entity == NULL || world == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "destructible-terrain3d joins once its entity is in a world");
		return FALSE;
	}
	terrain = (LrgTerrainComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_TERRAIN_COMPONENT);
	asset = terrain != NULL ? lrg_terrain_component_get_asset (terrain) : NULL;
	if (asset == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "destructible-terrain3d needs a terrain3d component with an asset on its entity");
		return FALSE;
	}
	/* a material given by hand counts, then what the entity is made of */
	if (!self->material_given)
	{
		material = _lrg_made_of_breaks_as (entity);
		/* The energy of a blast is what digs here, all of it.  What is loose falls apart at
		 * nothing, but has to be thrown out: no less than of the preset "dirt", 30 kJ/m3. */
		if (material != NULL && lrg_destruction_material_get_toughness (material) < 3e4)
			g_object_set (material, "toughness", 3e4, NULL);
	}
	if (material == NULL)
		material = g_str_has_suffix (self->material, ".rdmat") ? lrg_destruction_material_new_from_file (self->material, error)
		                                                       : lrg_destruction_material_new_preset (self->material, error);
	if (material == NULL)
		return FALSE;
	_lrg_made_of_note_entity (G_OBJECT (material), entity);
	id = g_strdup_printf ("terrain/%s", lrg_entity3d_get_guid (entity) != NULL ? lrg_entity3d_get_guid (entity)
	                                                                              : "entity");
	hf = lrg_destructible_heightfield_new (id, asset, material);
	g_object_set (hf, "crater-scale", self->crater_scale, "max-depth", self->max_depth, "scorch-material",
	              self->scorch_material, NULL);
	lrg_destructible_heightfield_set_transform (hf, lrg_entity3d_peek_world_matrix (entity));
	if (!lrg_destruction_world_add (lrg_world3d_get_destruction (world), LRG_DESTRUCTIBLE (hf), error))
		return FALSE;
	self->heightfield = g_steal_pointer (&hf);
	return TRUE;
}

static void
lrg_destructible_terrain_component_fixed_update (LrgComponent *component,
                                                 gfloat        delta)
{
	LrgDestructibleTerrainComponent *self = LRG_DESTRUCTIBLE_TERRAIN_COMPONENT (component);
	LrgEntity3D                     *entity = lrg_component_get_entity (component);
	g_autoptr(GError)                error = NULL;

	if (self->heightfield == NULL)
	{
		if (!lrg_destructible_terrain_component_join (self, &error))
			g_debug ("destructible-terrain3d: %s", error->message);
		return;
	}
	/* the terrain may move (a floating island, an elevator of earth) */
	if (entity != NULL)
		lrg_destructible_heightfield_set_transform (self->heightfield, lrg_entity3d_peek_world_matrix (entity));
}

static void
lrg_destructible_terrain_component_world_exited (LrgComponent *component,
                                                 LrgWorld3D   *world)
{
	LrgDestructibleTerrainComponent *self = LRG_DESTRUCTIBLE_TERRAIN_COMPONENT (component);

	if (self->heightfield != NULL && world != NULL && lrg_world3d_has_destruction (world))
		lrg_destruction_world_remove (lrg_world3d_get_destruction (world), LRG_DESTRUCTIBLE (self->heightfield));
	g_clear_object (&self->heightfield);
}

static void
lrg_destructible_terrain_component_finalize (GObject *object)
{
	LrgDestructibleTerrainComponent *self = LRG_DESTRUCTIBLE_TERRAIN_COMPONENT (object);

	g_clear_object (&self->heightfield);
	g_free (self->material);
	G_OBJECT_CLASS (lrg_destructible_terrain_component_parent_class)->finalize (object);
}

static void
lrg_destructible_terrain_component_get_property (GObject    *object,
                                                 guint       prop_id,
                                                 GValue     *value,
                                                 GParamSpec *pspec)
{
	LrgDestructibleTerrainComponent *self = LRG_DESTRUCTIBLE_TERRAIN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_value_set_string (value, self->material);
		break;
	case PROP_CRATER_SCALE:
		g_value_set_double (value, self->crater_scale);
		break;
	case PROP_MAX_DEPTH:
		g_value_set_double (value, self->max_depth);
		break;
	case PROP_SCORCH_MATERIAL:
		g_value_set_int (value, self->scorch_material);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_terrain_component_set_property (GObject      *object,
                                                 guint         prop_id,
                                                 const GValue *value,
                                                 GParamSpec   *pspec)
{
	LrgDestructibleTerrainComponent *self = LRG_DESTRUCTIBLE_TERRAIN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_free (self->material);
		self->material = g_value_dup_string (value);
		self->material_given = self->material != NULL && *self->material != '\0';
		if (self->material == NULL)
			self->material = g_strdup ("dirt");
		break;
	case PROP_CRATER_SCALE:
		self->crater_scale = g_value_get_double (value);
		break;
	case PROP_MAX_DEPTH:
		self->max_depth = g_value_get_double (value);
		break;
	case PROP_SCORCH_MATERIAL:
		self->scorch_material = g_value_get_int (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	/* a joined heightfield takes the new settings at once */
	if (self->heightfield != NULL && prop_id != PROP_MATERIAL)
		g_object_set (self->heightfield, "crater-scale", self->crater_scale, "max-depth", self->max_depth,
		              "scorch-material", self->scorch_material, NULL);
}

static void
lrg_destructible_terrain_component_class_init (LrgDestructibleTerrainComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	GParamFlags        rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_destructible_terrain_component_finalize;
	object_class->get_property = lrg_destructible_terrain_component_get_property;
	object_class->set_property = lrg_destructible_terrain_component_set_property;
	component_class->fixed_update = lrg_destructible_terrain_component_fixed_update;
	component_class->world_exited = lrg_destructible_terrain_component_world_exited;

	/**
	 * LrgDestructibleTerrainComponent:material:
	 *
	 * The ground's destruction material: a preset name or a .rdmat path
	 * (default "dirt"). Read when the component joins.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "Destruction material", "dirt", rw);
	/**
	 * LrgDestructibleTerrainComponent:crater-scale:
	 *
	 * #LrgDestructibleHeightfield:crater-scale.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CRATER_SCALE] = g_param_spec_double ("crater-scale", NULL, "Crater scale", 0.01, 100.0, 0.6, rw);
	/**
	 * LrgDestructibleTerrainComponent:max-depth:
	 *
	 * #LrgDestructibleHeightfield:max-depth, in metres.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_DEPTH] = g_param_spec_double ("max-depth", NULL, "Max depth", 0.0, 1.0e4, 3.0, rw);
	/**
	 * LrgDestructibleTerrainComponent:scorch-material:
	 *
	 * #LrgDestructibleHeightfield:scorch-material (-1: off).
	 *
	 * Since: 0.16
	 */
	properties[PROP_SCORCH_MATERIAL] = g_param_spec_int ("scorch-material", NULL, "Scorch material", -1, G_MAXINT, -1,
	                                                      rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_destructible_terrain_component_init (LrgDestructibleTerrainComponent *self)
{
	self->material = g_strdup ("dirt");
	self->crater_scale = 0.6;
	self->max_depth = 3.0;
	self->scorch_material = -1;
}

LrgDestructibleTerrainComponent *
lrg_destructible_terrain_component_new (void)
{
	return g_object_new (LRG_TYPE_DESTRUCTIBLE_TERRAIN_COMPONENT, NULL);
}

LrgDestructibleHeightfield *
lrg_destructible_terrain_component_get_heightfield (LrgDestructibleTerrainComponent *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN_COMPONENT (self), NULL);
	return self->heightfield;
}
