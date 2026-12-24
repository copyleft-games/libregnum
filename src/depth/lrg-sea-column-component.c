/* lrg-sea-column-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSeaColumnComponent.
 */

#include "config.h"

#include <math.h>

#include "../liquid/lrg-liquid-component-private.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-sea-column-component.h"

struct _LrgSeaColumnComponent
{
	LrgComponent       parent_instance;

	gfloat             salinity;
	gfloat             surface;            /* °C */
	gfloat             deep;
	gfloat             thermocline;
	gfloat             air;
	gfloat             size;
	gfloat             depth;
	LrgSeaColumn      *column;
	gdouble            gravity;            /* that it was made for */
	LrgLiquidFloating *floats;
	LrgLiquidBasin    *basin;
	gfloat             at[3];              /* of the entity when that was made */
};

G_DEFINE_FINAL_TYPE (LrgSeaColumnComponent, lrg_sea_column_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SALINITY,
	PROP_SURFACE_TEMPERATURE,
	PROP_DEEP_TEMPERATURE,
	PROP_THERMOCLINE,
	PROP_AIR_PRESSURE,
	PROP_SIZE,
	PROP_DEPTH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

LrgSeaColumn *
lrg_sea_column_component_get_column (LrgSeaColumnComponent *self)
{
	LrgWorld3D       *world;
	LrgDynamicsWorld *physics;
	gdouble           gravity = 9.81;

	g_return_val_if_fail (LRG_IS_SEA_COLUMN_COMPONENT (self), NULL);
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	if (physics != NULL)
	{
		LrgPhysicsSettings settings;

		lrg_dynamics_world_get_settings (physics, &settings);
		gravity = -settings.gravity[1];
	}
	if (self->column == NULL || gravity != self->gravity)
	{
		g_clear_pointer (&self->column, lrg_sea_column_unref);
		self->gravity = gravity;
		self->column = lrg_sea_column_new (self->salinity, self->surface, self->deep, self->thermocline, self->air, gravity);
	}
	return self->column;
}

static void
drain (LrgSeaColumnComponent *self)
{
	if (self->basin != NULL && self->floats != NULL)
		lrg_buoyancy_remove_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->basin));
	g_clear_object (&self->basin);
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
}

/* The box of water bodies float in. */
static void
fill (LrgSeaColumnComponent *self)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld    *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	g_autoptr(LrgLiquid) water = NULL;
	LrgSeaState          top;
	gfloat               at[3];
	gfloat               lo[3];
	gfloat               hi[3];
	guint                k;

	if (self->floats != NULL && physics != self->floats->physics)
		drain (self);
	if (entity == NULL || physics == NULL || !(self->size > 0.0f) || !lrg_component_get_enabled (LRG_COMPONENT (self)))
	{
		drain (self);
		return;
	}
	lrg_entity3d_get_world_position (entity, at);
	if (self->basin != NULL && at[0] == self->at[0] && at[1] == self->at[1] && at[2] == self->at[2])
		return;
	drain (self);
	for (k = 0; k < 3; k++)
	{
		if (!isfinite (at[k]))
			return;
		self->at[k] = at[k];
		lo[k] = at[k] - 0.5f * self->size;
		hi[k] = at[k] + 0.5f * self->size;
	}
	lo[1] = at[1] - self->depth;
	hi[1] = at[1];
	lrg_sea_column_sample (lrg_sea_column_component_get_column (self), 0.0, &top);
	water = lrg_liquid_new_preset ("sea-water");
	water->density = (gfloat) top.density;
	self->basin = lrg_liquid_basin_new (water, lo, hi);
	self->floats = _lrg_liquid_floating_join (physics);
	lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->basin));
}

static void
lrg_sea_column_component_fixed_update (LrgComponent *component,
                                       gfloat        step)
{
	fill (LRG_SEA_COLUMN_COMPONENT (component));
}

static void
lrg_sea_column_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	drain (LRG_SEA_COLUMN_COMPONENT (component));
}

static void
on_enabled (LrgSeaColumnComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		drain (self);
}

static void
lrg_sea_column_component_dispose (GObject *object)
{
	LrgSeaColumnComponent *self = LRG_SEA_COLUMN_COMPONENT (object);

	drain (self);
	g_clear_pointer (&self->column, lrg_sea_column_unref);
	G_OBJECT_CLASS (lrg_sea_column_component_parent_class)->dispose (object);
}

static void
lrg_sea_column_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgSeaColumnComponent *self = LRG_SEA_COLUMN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SALINITY:            g_value_set_float (value, self->salinity); break;
	case PROP_SURFACE_TEMPERATURE: g_value_set_float (value, self->surface); break;
	case PROP_DEEP_TEMPERATURE:    g_value_set_float (value, self->deep); break;
	case PROP_THERMOCLINE:         g_value_set_float (value, self->thermocline); break;
	case PROP_AIR_PRESSURE:        g_value_set_float (value, self->air); break;
	case PROP_SIZE:                g_value_set_float (value, self->size); break;
	case PROP_DEPTH:               g_value_set_float (value, self->depth); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_sea_column_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgSeaColumnComponent *self = LRG_SEA_COLUMN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SALINITY:            self->salinity = g_value_get_float (value); break;
	case PROP_SURFACE_TEMPERATURE: self->surface = g_value_get_float (value); break;
	case PROP_DEEP_TEMPERATURE:    self->deep = g_value_get_float (value); break;
	case PROP_THERMOCLINE:         self->thermocline = g_value_get_float (value); break;
	case PROP_AIR_PRESSURE:        self->air = g_value_get_float (value); break;
	case PROP_SIZE:                self->size = g_value_get_float (value); break;
	case PROP_DEPTH:               self->depth = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	g_clear_pointer (&self->column, lrg_sea_column_unref);
	drain (self);
}

static void
lrg_sea_column_component_class_init (LrgSeaColumnComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_sea_column_component_dispose;
	object_class->get_property = lrg_sea_column_component_get_property;
	object_class->set_property = lrg_sea_column_component_set_property;
	component_class->fixed_update = lrg_sea_column_component_fixed_update;
	component_class->world_exited = lrg_sea_column_component_world_exited;

	/**
	 * LrgSeaColumnComponent:salinity:
	 *
	 * Practical salinity: 35 for oceans, 7 for the Baltic, 0 for lakes.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SALINITY] = g_param_spec_float ("salinity", NULL, "Practical salinity", 0.0f, 42.0f, 35.0f, flags);

	/**
	 * LrgSeaColumnComponent:surface-temperature:
	 *
	 * Degrees Celsius at the top.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SURFACE_TEMPERATURE] = g_param_spec_float ("surface-temperature", NULL, "Degrees Celsius", -2.0f, 40.0f, 10.0f, flags);

	/**
	 * LrgSeaColumnComponent:deep-temperature:
	 *
	 * Degrees Celsius far down.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DEEP_TEMPERATURE] = g_param_spec_float ("deep-temperature", NULL, "Degrees Celsius", -2.0f, 40.0f, 4.0f, flags);

	/**
	 * LrgSeaColumnComponent:thermocline:
	 *
	 * Metres in which two thirds of the way between the two are gone.
	 *
	 * Since: 0.36
	 */
	properties[PROP_THERMOCLINE] = g_param_spec_float ("thermocline", NULL, "Metres", 0.0f, 10000.0f, 500.0f, flags);

	/**
	 * LrgSeaColumnComponent:air-pressure:
	 *
	 * Pascal on the surface.
	 *
	 * Since: 0.36
	 */
	properties[PROP_AIR_PRESSURE] = g_param_spec_float ("air-pressure", NULL, "Pascal", 0.0f, 1e8f, 101325.0f, flags);

	/**
	 * LrgSeaColumnComponent:size:
	 *
	 * Metres the sea is wide around the entity, for levels that have no other
	 * water that bodies float in.  0 for none.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE] = g_param_spec_float ("size", NULL, "Metres of sea", 0.0f, 1e6f, 0.0f, flags);

	/**
	 * LrgSeaColumnComponent:depth:
	 *
	 * Metres to the bottom of that sea.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "Metres to the bottom", 0.1f, 12000.0f, 1000.0f, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_sea_column_component_init (LrgSeaColumnComponent *self)
{
	self->salinity = 35.0f;
	self->surface = 10.0f;
	self->deep = 4.0f;
	self->thermocline = 500.0f;
	self->air = 101325.0f;
	self->depth = 1000.0f;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgSeaColumnComponent *
lrg_sea_column_component_new (void)
{
	return g_object_new (LRG_TYPE_SEA_COLUMN_COMPONENT, NULL);
}

LrgSeaColumnComponent *
lrg_sea_column_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_SEA_COLUMN_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (all, i);

		if (lrg_component_get_enabled (c) && lrg_component_get_entity (c) != NULL
		    && lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (c)))
			return LRG_SEA_COLUMN_COMPONENT (c);
	}
	return NULL;
}
