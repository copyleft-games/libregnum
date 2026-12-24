/* lrg-air-flow-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirFlowComponent.  In the fixed update, before the physics: look at the
 * world, step the air, push the bodies.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-flow-component.h"
#include "lrg-air-flow-private.h"
#include "lrg-air-follow.h"
#include "lrg-air-smoke-component.h"
#include "../world3d/lrg-entity3d.h"

struct _LrgAirFlowComponent
{
	LrgComponent  parent_instance;

	gfloat        size[3];
	gfloat        cell;
	gfloat        wind_speed;
	gfloat        wind_heading;
	gfloat        roughness;
	gfloat        turbulence;
	gfloat        pressure;
	gfloat        temperature;
	gfloat        humidity;
	gfloat        gravity;
	gboolean      push;
	gboolean      follow_all;
	gboolean      live;
	gboolean      smoky;
	gfloat        smoke_size[3];
	guint         smoke_level;

	LrgAirGrid   *grid;
	LrgAirFlow   *flow;
	LrgAirForces *forces;
	LrgAirSmoke  *smoke;
	LrgWorld3D   *shown_in;         /* not a reference */
	GHashTable   *followers;
	gboolean      wind_new;
	gboolean      outside_new;
	guint         turn;
};

G_DEFINE_FINAL_TYPE (LrgAirFlowComponent, lrg_air_flow_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_WIND_SPEED,
	PROP_WIND_HEADING,
	PROP_ROUGHNESS,
	PROP_TURBULENCE,
	PROP_PRESSURE,
	PROP_TEMPERATURE,
	PROP_HUMIDITY,
	PROP_GRAVITY,
	PROP_PUSH_BODIES,
	PROP_FOLLOW_ALL,
	PROP_LIVE,
	PROP_SMOKE,
	PROP_SMOKE_SIZE_X,
	PROP_SMOKE_SIZE_Y,
	PROP_SMOKE_SIZE_Z,
	PROP_SMOKE_LEVEL,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
drop_smoke (LrgAirFlowComponent *self)
{
	if (self->shown_in != NULL)
		g_object_set_data (G_OBJECT (self->shown_in), "lrg-air-smoke", NULL);
	self->shown_in = NULL;
	g_clear_object (&self->smoke);
}

static void
drop (LrgAirFlowComponent *self)
{
	GHashTableIter iter;
	gpointer       object;

	drop_smoke (self);

	if (self->followers != NULL && self->flow != NULL)
	{
		g_hash_table_iter_init (&iter, self->followers);
		while (g_hash_table_iter_next (&iter, &object, NULL))
			lrg_air_flow_release (self->flow, object);
	}
	g_clear_pointer (&self->followers, g_hash_table_unref);
	g_clear_object (&self->forces);
	g_clear_object (&self->flow);
	g_clear_object (&self->grid);
}

static void
apply_settings (LrgAirFlowComponent *self)
{
	if (self->wind_new)
		g_object_set (lrg_air_flow_get_wind (self->flow), "speed", self->wind_speed, "heading", self->wind_heading,
		              "roughness", self->roughness, "turbulence", self->turbulence, NULL);
	if (self->outside_new)
	{
		LrgAirSample air;

		lrg_air_sample_init_standard (&air, self->pressure, self->temperature, self->humidity);
		lrg_air_gas_set_outside (lrg_air_flow_get_gas (self->flow), &air);
		g_object_set (lrg_air_flow_get_gas (self->flow), "gravity", (gdouble) self->gravity, NULL);
	}
	self->wind_new = self->outside_new = FALSE;
}

LrgAirFlow *
lrg_air_flow_component_get_flow (LrgAirFlowComponent *self)
{
	LrgWorld3D  *world;
	LrgEntity3D *entity;
	LrgAirSample air;
	gfloat       matrix[16];
	gfloat       min[3];

	g_return_val_if_fail (LRG_IS_AIR_FLOW_COMPONENT (self), NULL);

	if (self->flow != NULL)
		return self->flow;
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (world == NULL || entity == NULL)
		return NULL;
	lrg_entity3d_get_world_matrix (entity, matrix);
	min[0] = matrix[12] - 0.5f * self->size[0];
	min[1] = matrix[13];
	min[2] = matrix[14] - 0.5f * self->size[2];
	self->grid = lrg_air_grid_new (min, self->size, self->cell);
	lrg_air_grid_sync_world (self->grid, world);
	while (lrg_air_grid_update (self->grid))
		;
	self->flow = lrg_air_flow_new (self->grid);
	self->wind_new = self->outside_new = TRUE;
	apply_settings (self);
	lrg_air_gas_get_outside (lrg_air_flow_get_gas (self->flow), &air);
	/* indoors it is 20 degrees, unless a game says otherwise; in space there
	 * is air where it is closed */
	if (air.pressure <= 0.0)
		air.pressure = 101325.0;
	lrg_air_sample_init_standard (&air, air.pressure, 293.15, 0.5);
	(void) lrg_air_gas_fill (lrg_air_flow_get_gas (self->flow), 0, &air);
	lrg_air_flow_step (self->flow, 0.0);
	self->forces = lrg_air_forces_new (self->flow);
	self->followers = g_hash_table_new (NULL, NULL);
	return self->flow;
}

LrgAirForces *
lrg_air_flow_component_get_forces (LrgAirFlowComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FLOW_COMPONENT (self), NULL);
	return lrg_air_flow_component_get_flow (self) != NULL ? self->forces : NULL;
}

LrgAirSmoke *
lrg_air_flow_component_get_smoke (LrgAirFlowComponent *self)
{
	LrgWorld3D        *world;
	g_autoptr(GError)  error = NULL;
	gfloat             matrix[16];
	gfloat             center[3];

	g_return_val_if_fail (LRG_IS_AIR_FLOW_COMPONENT (self), NULL);

	if (self->smoke != NULL || !self->smoky || lrg_air_flow_component_get_flow (self) == NULL)
		return self->smoke;
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (self)), matrix);
	center[0] = matrix[12];
	center[1] = matrix[13] + 0.5f * self->smoke_size[1];
	center[2] = matrix[14];
	self->smoke = lrg_air_smoke_new (self->flow, center, self->smoke_size, self->smoke_level, LRG_AIR_BACKEND_AUTO, NULL, &error);
	if (self->smoke == NULL)
	{
		g_warning ("LrgAirFlowComponent: no smoke: %s", error->message);
		self->smoky = FALSE;
		return NULL;
	}
	/* where the renderer looks for it */
	self->shown_in = world;
	g_object_set_data (G_OBJECT (world), "lrg-air-smoke", self->smoke);
	return self->smoke;
}

/* The box stands round what smokes. */
static void
lead_smoke (LrgAirFlowComponent *self,
            LrgWorld3D          *world)
{
	g_autoptr(GPtrArray) sources = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_SMOKE_COMPONENT);
	gfloat               lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat               hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat               center[3];
	guint                i;
	guint                k;

	for (i = 0; i < sources->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (sources, i);
		gfloat        m[16];

		if (!lrg_component_get_enabled (c) || lrg_component_get_entity (c) == NULL)
			continue;
		lrg_entity3d_get_world_matrix (lrg_component_get_entity (c), m);
		for (k = 0; k < 3; k++)
		{
			lo[k] = MIN (lo[k], m[12u + k]);
			hi[k] = MAX (hi[k], m[12u + k]);
		}
	}
	if (lo[0] > hi[0])
		return;
	for (k = 0; k < 3; k++)
		center[k] = 0.5f * (lo[k] + hi[k]);
	/* smoke rises: two thirds of the box lie over it */
	center[1] += 0.17f * self->smoke_size[1];
	lrg_air_smoke_set_center (self->smoke, center);
}

LrgAirFlowComponent *
lrg_air_flow_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_FLOW_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (lrg_component_get_enabled (g_ptr_array_index (all, i)))
			return g_ptr_array_index (all, i);
	return NULL;
}

static void
lrg_air_flow_component_fixed_update (LrgComponent *component,
                                     gfloat        step)
{
	LrgAirFlowComponent *self = LRG_AIR_FLOW_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgDynamicsWorld    *physics;

	if (!lrg_component_get_enabled (component) || world == NULL || lrg_air_flow_component_get_flow (self) == NULL)
		return;
	apply_settings (self);
	if (self->live)
	{
		lrg_air_grid_sync_world (self->grid, world);
		lrg_air_grid_update (self->grid);
	}
	/* who follows changes seldom */
	if (self->turn++ % 30u == 0)
		_lrg_air_follow_world (self->flow, lrg_world3d_get_root (world), self->follow_all, self->followers);
	lrg_air_flow_step (self->flow, step);
	if (lrg_air_flow_component_get_smoke (self) != NULL)
	{
		if (self->turn % 15u == 0)
			lead_smoke (self, world);
		lrg_air_smoke_step (self->smoke, step);
	}
	physics = lrg_world3d_get_physics (world);
	if (self->push && physics != NULL)
		(void) lrg_air_forces_apply (self->forces, physics, step);
}

static void
lrg_air_flow_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	drop (LRG_AIR_FLOW_COMPONENT (component));
}

static void
lrg_air_flow_component_finalize (GObject *object)
{
	drop (LRG_AIR_FLOW_COMPONENT (object));
	G_OBJECT_CLASS (lrg_air_flow_component_parent_class)->finalize (object);
}

static void
lrg_air_flow_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgAirFlowComponent *self = LRG_AIR_FLOW_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:       g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y:       g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z:       g_value_set_float (value, self->size[2]); break;
	case PROP_CELL:         g_value_set_float (value, self->cell); break;
	case PROP_WIND_SPEED:   g_value_set_float (value, self->wind_speed); break;
	case PROP_WIND_HEADING: g_value_set_float (value, self->wind_heading); break;
	case PROP_ROUGHNESS:    g_value_set_float (value, self->roughness); break;
	case PROP_TURBULENCE:   g_value_set_float (value, self->turbulence); break;
	case PROP_PRESSURE:     g_value_set_float (value, self->pressure); break;
	case PROP_TEMPERATURE:  g_value_set_float (value, self->temperature); break;
	case PROP_HUMIDITY:     g_value_set_float (value, self->humidity); break;
	case PROP_GRAVITY:      g_value_set_float (value, self->gravity); break;
	case PROP_PUSH_BODIES:  g_value_set_boolean (value, self->push); break;
	case PROP_FOLLOW_ALL:   g_value_set_boolean (value, self->follow_all); break;
	case PROP_LIVE:         g_value_set_boolean (value, self->live); break;
	case PROP_SMOKE:        g_value_set_boolean (value, self->smoky); break;
	case PROP_SMOKE_SIZE_X: g_value_set_float (value, self->smoke_size[0]); break;
	case PROP_SMOKE_SIZE_Y: g_value_set_float (value, self->smoke_size[1]); break;
	case PROP_SMOKE_SIZE_Z: g_value_set_float (value, self->smoke_size[2]); break;
	case PROP_SMOKE_LEVEL:  g_value_set_uint (value, self->smoke_level); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_flow_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgAirFlowComponent *self = LRG_AIR_FLOW_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:       self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Y:       self->size[1] = g_value_get_float (value); break;
	case PROP_SIZE_Z:       self->size[2] = g_value_get_float (value); break;
	case PROP_CELL:         self->cell = g_value_get_float (value); break;
	case PROP_WIND_SPEED:   self->wind_speed = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_WIND_HEADING: self->wind_heading = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_ROUGHNESS:    self->roughness = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_TURBULENCE:   self->turbulence = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_PRESSURE:     self->pressure = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_TEMPERATURE:  self->temperature = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_HUMIDITY:     self->humidity = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_GRAVITY:      self->gravity = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_PUSH_BODIES:  self->push = g_value_get_boolean (value); break;
	case PROP_FOLLOW_ALL:   self->follow_all = g_value_get_boolean (value); break;
	case PROP_LIVE:         self->live = g_value_get_boolean (value); break;
	case PROP_SMOKE:        self->smoky = g_value_get_boolean (value); drop_smoke (self); break;
	case PROP_SMOKE_SIZE_X: self->smoke_size[0] = g_value_get_float (value); drop_smoke (self); break;
	case PROP_SMOKE_SIZE_Y: self->smoke_size[1] = g_value_get_float (value); drop_smoke (self); break;
	case PROP_SMOKE_SIZE_Z: self->smoke_size[2] = g_value_get_float (value); drop_smoke (self); break;
	case PROP_SMOKE_LEVEL:  self->smoke_level = g_value_get_uint (value); drop_smoke (self); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_flow_component_class_init (LrgAirFlowComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_flow_component_finalize;
	object_class->get_property = lrg_air_flow_component_get_property;
	object_class->set_property = lrg_air_flow_component_set_property;
	component_class->fixed_update = lrg_air_flow_component_fixed_update;
	component_class->world_exited = lrg_air_flow_component_world_exited;

	/**
	 * LrgAirFlowComponent:size-x:
	 *
	 * Metres along x that are looked at in cells, about the entity.  Outside
	 * of them the wind blows over open land.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "m along x", 1.0f, 4096.0f, 64.0f, flags);

	/**
	 * LrgAirFlowComponent:size-y:
	 *
	 * Metres up from the entity.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "m up", 1.0f, 1024.0f, 16.0f, flags);

	/**
	 * LrgAirFlowComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "m along z", 1.0f, 4096.0f, 64.0f, flags);

	/**
	 * LrgAirFlowComponent:cell:
	 *
	 * The edge of the finest cell in metres (lrg_air_grid_new()).
	 *
	 * Since: 0.34
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Finest cell in m", 0.02f, 4.0f, 0.125f, flags);

	/**
	 * LrgAirFlowComponent:wind-speed:
	 *
	 * #LrgAirWind:speed.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WIND_SPEED] = g_param_spec_float ("wind-speed", NULL, "m/s at 10 m", 0.0f, 150.0f, 0.0f, flags);

	/**
	 * LrgAirFlowComponent:wind-heading:
	 *
	 * #LrgAirWind:heading.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WIND_HEADING] = g_param_spec_float ("wind-heading", NULL, "Degrees from x to z", -36000.0f, 36000.0f, 0.0f, flags);

	/**
	 * LrgAirFlowComponent:roughness:
	 *
	 * #LrgAirWind:roughness.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ROUGHNESS] = g_param_spec_float ("roughness", NULL, "Roughness of the land in m", 0.0003f, 3.0f, 0.05f, flags);

	/**
	 * LrgAirFlowComponent:turbulence:
	 *
	 * #LrgAirWind:turbulence.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TURBULENCE] = g_param_spec_float ("turbulence", NULL, "Strength of gusts", 0.0f, 3.0f, 1.0f, flags);

	/**
	 * LrgAirFlowComponent:pressure:
	 *
	 * Pascal outside; 0 is space.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pa outside", 0.0f, 1e8f, 101325.0f, flags);

	/**
	 * LrgAirFlowComponent:temperature:
	 *
	 * Kelvin outside.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K outside", 50.0f, 2000.0f, 293.15f, flags);

	/**
	 * LrgAirFlowComponent:humidity:
	 *
	 * Relative humidity outside.
	 *
	 * Since: 0.34
	 */
	properties[PROP_HUMIDITY] = g_param_spec_float ("humidity", NULL, "Relative humidity", 0.0f, 1.0f, 0.5f, flags);

	/**
	 * LrgAirFlowComponent:gravity:
	 *
	 * #LrgAirGas:gravity.
	 *
	 * Since: 0.34
	 */
	properties[PROP_GRAVITY] = g_param_spec_float ("gravity", NULL, "m/s2", 0.0f, 1000.0f, 9.81f, flags);

	/**
	 * LrgAirFlowComponent:push-bodies:
	 *
	 * Whether the air moves the bodies of the level's physics.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PUSH_BODIES] = g_param_spec_boolean ("push-bodies", NULL, "Forces on rigid bodies", TRUE, flags);

	/**
	 * LrgAirFlowComponent:follow-all:
	 *
	 * Whether all cloth, grooms, landscapes and particles of the level follow
	 * the air, not only those with an #LrgAirFollowComponent.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FOLLOW_ALL] = g_param_spec_boolean ("follow-all", NULL, "Everything soft follows", FALSE, flags);

	/**
	 * LrgAirFlowComponent:live:
	 *
	 * Whether it looks every step for what moved and broke.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LIVE] = g_param_spec_boolean ("live", NULL, "Follows doors and destruction", TRUE, flags);

	/**
	 * LrgAirFlowComponent:smoke:
	 *
	 * Whether there is a box of detailed air with smoke that can be seen
	 * (#LrgAirSmoke).  It goes with the #LrgAirSmokeComponents of the level.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOKE] = g_param_spec_boolean ("smoke", NULL, "Air in detail near the action", FALSE, flags);

	/**
	 * LrgAirFlowComponent:smoke-size-x:
	 *
	 * Metres of that box along x.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOKE_SIZE_X] = g_param_spec_float ("smoke-size-x", NULL, "m along x", 1.0f, 256.0f, 6.0f, flags);

	/**
	 * LrgAirFlowComponent:smoke-size-y:
	 *
	 * Metres up.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOKE_SIZE_Y] = g_param_spec_float ("smoke-size-y", NULL, "m up", 1.0f, 256.0f, 4.0f, flags);

	/**
	 * LrgAirFlowComponent:smoke-size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOKE_SIZE_Z] = g_param_spec_float ("smoke-size-z", NULL, "m along z", 1.0f, 256.0f, 6.0f, flags);

	/**
	 * LrgAirFlowComponent:smoke-level:
	 *
	 * How large its cells are: 0 for #LrgAirFlowComponent:cell, 1 for twice
	 * and 2 for four times that.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOKE_LEVEL] = g_param_spec_uint ("smoke-level", NULL, "Level of the grid", 0, 2, 0, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_flow_component_init (LrgAirFlowComponent *self)
{
	self->size[0] = self->size[2] = 64.0f;
	self->size[1] = 16.0f;
	self->cell = 0.125f;
	self->roughness = 0.05f;
	self->turbulence = 1.0f;
	self->pressure = 101325.0f;
	self->temperature = 293.15f;
	self->humidity = 0.5f;
	self->gravity = 9.81f;
	self->push = TRUE;
	self->live = TRUE;
	self->smoke_size[0] = self->smoke_size[2] = 6.0f;
	self->smoke_size[1] = 4.0f;
}

LrgAirFlowComponent *
lrg_air_flow_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_FLOW_COMPONENT, NULL);
}
