/* lrg-bond-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The bond of a level.  The parts are only descriptions with a number: what belongs to
 * them is made, moved and taken away here, in the order of the level, so that a saved
 * game finds them again.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-draught-private.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-names-private.h"
#include "../air/lrg-air-share-private.h"
#include "../air/lrg-air-sound-component.h"
#include "../air/lrg-air-sound-private.h"
#include "../graphics/lrg-material.h"
#include "../graphics/lrg-water-surface-private.h"
#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "../liquid/lrg-liquid-private.h"
#include "../liquid/lrg-liquid-sound.h"
#include "../ocean/lrg-ocean-component.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../scene/lrg-material3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/components/lrg-water-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-bond-component-private.h"
#include "lrg-bond-private.h"
#include "../electric/lrg-powered.h"

#define VOICES     4u
#define APART      1.5f
#define ONE_PASCAL 93.9794f     /* dB */
#define WHITE      0.015        /* kg/m2 of dew that hides what is behind it */

static gfloat
finite_or (gfloat value,
           gfloat otherwise)
{
	return isfinite (value) ? value : otherwise;
}

static gboolean
is_on (LrgComponent *c)
{
	LrgEntity3D *entity = lrg_component_get_entity (c);

	return lrg_component_get_enabled (c) && entity != NULL && lrg_entity3d_is_active_in_hierarchy (entity);
}

/* ==========================================================================
 * LrgVesselComponent
 * ========================================================================== */

struct _LrgVesselComponent
{
	LrgComponent parent_instance;

	guint        id;
	guint        ways[2];         /* above and below, 0 for none */
	LrgBond     *bond;            /* weak */
	gfloat       area;
	gfloat       height;
	gboolean     open_top;
	gboolean     open_bottom;
	gchar       *liquid;
	gfloat       fill;
	gfloat       temperature;
	gchar       *gas;
	gfloat       pressure;
	gfloat       watts;
	gfloat       wall;
	gboolean     carries;
	gboolean     displaces;
	gboolean     weighed;         /* whether its body is known, */
	gboolean     solid;           /* and is not hollow */
	guint        round;           /* sides of the liquid that is drawn, 0 for none */
	gchar       *shows;
	gfloat               share;             /* by its current, 1 when it runs by itself */
	gfloat               heat;              /* W it gets, below 0 when it runs by itself */
};

static void lrg_vessel_component_powered_init (LrgPoweredInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVesselComponent, lrg_vessel_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_POWERED, lrg_vessel_component_powered_init))

enum
{
	VESSEL_0,
	VESSEL_AREA,
	VESSEL_HEIGHT,
	VESSEL_OPEN_TOP,
	VESSEL_OPEN_BOTTOM,
	VESSEL_LIQUID,
	VESSEL_FILL,
	VESSEL_TEMPERATURE,
	VESSEL_GAS,
	VESSEL_PRESSURE,
	VESSEL_WATTS,
	VESSEL_WALL,
	VESSEL_CARRIES,
	VESSEL_DISPLACES,
	VESSEL_SIDES,
	VESSEL_SHOWS,
	VESSEL_N
};

static GParamSpec *vessel_props[VESSEL_N];

static void
vessel_leave (LrgVesselComponent *self)
{
	if (self->bond != NULL && self->id != 0)
		lrg_bond_remove_vessel (self->bond, self->id);
	g_clear_weak_pointer (&self->bond);
	self->id = self->ways[0] = self->ways[1] = 0;
	self->weighed = self->solid = FALSE;
}

/* What an appliance on the same entity gives it; NULL: it runs by itself. */
static gdouble
lrg_vessel_component_set_power (LrgPowered     *powered,
                                const LrgPower *power)
{
	LrgVesselComponent *self = LRG_VESSEL_COMPONENT (powered);
	/* it warms with what there is, and cools by its share of what it can */
	self->share = power != NULL ? (gfloat) power->share : 1.0f;
	self->heat = power == NULL ? -1.0f : self->watts > 0.0f ? (gfloat) power->watts : 0.0f;
	return power != NULL ? (gdouble) self->heat : 0.0;
}

static void
lrg_vessel_component_powered_init (LrgPoweredInterface *iface)
{
	iface->set_power = lrg_vessel_component_set_power;
}

static void
lrg_vessel_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgVesselComponent *self = LRG_VESSEL_COMPONENT (object);

	switch (prop_id)
	{
	case VESSEL_AREA: g_value_set_float (value, self->area); break;
	case VESSEL_HEIGHT: g_value_set_float (value, self->height); break;
	case VESSEL_OPEN_TOP: g_value_set_boolean (value, self->open_top); break;
	case VESSEL_OPEN_BOTTOM: g_value_set_boolean (value, self->open_bottom); break;
	case VESSEL_LIQUID: g_value_set_string (value, self->liquid); break;
	case VESSEL_FILL: g_value_set_float (value, self->fill); break;
	case VESSEL_TEMPERATURE: g_value_set_float (value, self->temperature); break;
	case VESSEL_GAS: g_value_set_string (value, self->gas); break;
	case VESSEL_PRESSURE: g_value_set_float (value, self->pressure); break;
	case VESSEL_WATTS: g_value_set_float (value, self->watts); break;
	case VESSEL_WALL: g_value_set_float (value, self->wall); break;
	case VESSEL_CARRIES: g_value_set_boolean (value, self->carries); break;
	case VESSEL_DISPLACES: g_value_set_boolean (value, self->displaces); break;
	case VESSEL_SIDES: g_value_set_uint (value, self->round); break;
	case VESSEL_SHOWS: g_value_set_string (value, self->shows); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vessel_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgVesselComponent *self = LRG_VESSEL_COMPONENT (object);

	switch (prop_id)
	{
	case VESSEL_AREA: self->area = finite_or (g_value_get_float (value), self->area); break;
	case VESSEL_HEIGHT: self->height = finite_or (g_value_get_float (value), self->height); break;
	case VESSEL_OPEN_TOP: self->open_top = g_value_get_boolean (value); break;
	case VESSEL_OPEN_BOTTOM: self->open_bottom = g_value_get_boolean (value); break;
	case VESSEL_LIQUID:
		g_free (self->liquid);
		self->liquid = g_value_dup_string (value);
		break;
	case VESSEL_FILL: self->fill = finite_or (g_value_get_float (value), self->fill); break;
	case VESSEL_TEMPERATURE: self->temperature = finite_or (g_value_get_float (value), self->temperature); break;
	case VESSEL_GAS:
		g_free (self->gas);
		self->gas = g_value_dup_string (value);
		break;
	case VESSEL_PRESSURE: self->pressure = finite_or (g_value_get_float (value), self->pressure); break;
	case VESSEL_WATTS: self->watts = finite_or (g_value_get_float (value), self->watts); break;
	case VESSEL_WALL: self->wall = finite_or (g_value_get_float (value), self->wall); break;
	case VESSEL_CARRIES: self->carries = g_value_get_boolean (value); break;
	case VESSEL_DISPLACES: self->displaces = g_value_get_boolean (value); break;
	case VESSEL_SIDES: self->round = MIN (g_value_get_uint (value), 64u); break;
	case VESSEL_SHOWS:
		g_free (self->shows);
		self->shows = g_value_dup_string (value);
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	/* another vessel */
	if (prop_id == VESSEL_AREA || prop_id == VESSEL_HEIGHT || prop_id == VESSEL_LIQUID || prop_id == VESSEL_GAS)
		vessel_leave (self);
}

static void
lrg_vessel_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	(void) world;
	vessel_leave (LRG_VESSEL_COMPONENT (component));
}

static void
lrg_vessel_component_finalize (GObject *object)
{
	LrgVesselComponent *self = LRG_VESSEL_COMPONENT (object);

	vessel_leave (self);
	g_free (self->liquid);
	g_free (self->gas);
	g_free (self->shows);
	G_OBJECT_CLASS (lrg_vessel_component_parent_class)->finalize (object);
}

static gboolean
lrg_vessel_component_get_bounds (LrgComponent     *component,
                                 LrgBoundingBox3D *out_local)
{
	LrgVesselComponent *self = LRG_VESSEL_COMPONENT (component);
	const gfloat        r = sqrtf (self->area / (gfloat) G_PI);

	out_local->min.x = out_local->min.z = -r;
	out_local->max.x = out_local->max.z = r;
	out_local->min.y = 0.0f;
	out_local->max.y = self->height;
	return TRUE;
}

static void
lrg_vessel_component_class_init (LrgVesselComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_vessel_component_get_property;
	object_class->set_property = lrg_vessel_component_set_property;
	object_class->finalize = lrg_vessel_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_vessel_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->get_bounds = lrg_vessel_component_get_bounds;

	/**
	 * LrgVesselComponent:area:
	 *
	 * m2 across.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_AREA] = g_param_spec_float ("area", NULL, "m2 across", 1e-6f, 1e6f, 1.0f, rw);

	/**
	 * LrgVesselComponent:height:
	 *
	 * Metres inside.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_HEIGHT] = g_param_spec_float ("height", NULL, "Metres inside", 1e-3f, 1e4f, 1.0f, rw);

	/**
	 * LrgVesselComponent:open-top:
	 *
	 * Whether it has no lid: a bucket, a kettle.  May change at any time.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_OPEN_TOP] = g_param_spec_boolean ("open-top", NULL, "Has no lid", FALSE, rw);

	/**
	 * LrgVesselComponent:open-bottom:
	 *
	 * Whether it has no bottom: a bell, a glass that is held upside down.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_OPEN_BOTTOM] = g_param_spec_boolean ("open-bottom", NULL, "Has no bottom", FALSE, rw);

	/**
	 * LrgVesselComponent:liquid:
	 *
	 * What it is filled with, one of lrg_liquid_list_presets().
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_LIQUID] = g_param_spec_string ("liquid", NULL, "What is in it", "water", rw);

	/**
	 * LrgVesselComponent:fill:
	 *
	 * How high that stands in it when the level begins, in metres.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_FILL] = g_param_spec_float ("fill", NULL, "Metres of it at the start", 0.0f, 1e4f, 0.0f, rw);

	/**
	 * LrgVesselComponent:temperature:
	 *
	 * Of the liquid when the level begins, K.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K at the start", 100.0f, 3000.0f, 293.15f, rw);

	/**
	 * LrgVesselComponent:gas:
	 *
	 * What is over the liquid: the nick of an #LrgAirSpecies or `air`.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_GAS] = g_param_spec_string ("gas", NULL, "What is over it", "air", rw);

	/**
	 * LrgVesselComponent:pressure:
	 *
	 * Of the gas when the level begins, absolute, in pascal; below 0 it is the air
	 * that is around it.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pa at the start, -1: as around it", -1.0f, 1e9f, -1.0f, rw);

	/**
	 * LrgVesselComponent:watts:
	 *
	 * What a burner under it gives, or below 0 what a cooler takes.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_WATTS] = g_param_spec_float ("watts", NULL, "W", -1e9f, 1e9f, 0.0f, rw);

	/**
	 * LrgVesselComponent:wall:
	 *
	 * W/(m2 K) that go through its walls.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_WALL] = g_param_spec_float ("wall", NULL, "W/(m2 K)", 0.0f, 1e5f, 5.0f, rw);

	/**
	 * LrgVesselComponent:carries:
	 *
	 * Whether the weight of what is in it, and the lift of the air it holds under
	 * water, act on the body of its entity.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_CARRIES] = g_param_spec_boolean ("carries", NULL, "Its body has the weight and lift", TRUE, rw);

	/**
	 * LrgVesselComponent:displaces:
	 *
	 * Whether it pushes away the liquid it stands or hangs in, which rises by that.
	 * One whose entity has a body that is not hollow never does: the body does it.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_DISPLACES] = g_param_spec_boolean ("displaces", NULL, "Liquid around it rises", TRUE, rw);

	/**
	 * LrgVesselComponent:sides:
	 *
	 * Draws the liquid in it as an upright body with that many sides: 4 for a box
	 * along the axes, 32 for a round one, 0 for none.  In a bell under water the air
	 * is left out of the water of the #LrgLiquidComponent around it.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_SIDES] = g_param_spec_uint ("sides", NULL, "Of the liquid that is drawn, 0 for none", 0, 64, 0, rw);

	/**
	 * LrgVesselComponent:shows:
	 *
	 * The name of an entity that is the liquid to look at: its mesh is 1 m high round
	 * its middle, and it is moved and stretched to where the liquid stands.
	 *
	 * Since: 0.36
	 */
	vessel_props[VESSEL_SHOWS] = g_param_spec_string ("shows", NULL, "Entity that is the liquid to look at", NULL, rw);
	g_object_class_install_properties (object_class, VESSEL_N, vessel_props);
}

static void
lrg_vessel_component_init (LrgVesselComponent *self)
{
	self->share = 1.0f;
	self->heat = -1.0f;
	self->area = self->height = 1.0f;
	self->liquid = g_strdup ("water");
	self->gas = g_strdup ("air");
	self->temperature = 293.15f;
	self->pressure = -1.0f;
	self->wall = 5.0f;
	self->carries = TRUE;
	self->displaces = TRUE;
}

LrgVesselComponent *
lrg_vessel_component_new (gfloat area,
                          gfloat height)
{
	return g_object_new (LRG_TYPE_VESSEL_COMPONENT, "area", area, "height", height, NULL);
}

gboolean
lrg_vessel_component_get_state (LrgVesselComponent *self,
                                LrgBondVessel      *out)
{
	g_return_val_if_fail (LRG_IS_VESSEL_COMPONENT (self) && out != NULL, FALSE);

	if (self->bond != NULL)
		return lrg_bond_get_vessel (self->bond, self->id, out);
	memset (out, 0, sizeof *out);
	return FALSE;
}

/* ==========================================================================
 * LrgPipeComponent
 * ========================================================================== */

struct _LrgPipeComponent
{
	LrgComponent parent_instance;

	guint        id;
	LrgBond     *bond;            /* weak */
	guint        ends[2];         /* the vessels it was made with */
	gfloat       offset[2][3];    /* of its ends in them */
	gboolean     stale;
	gchar       *from;
	gchar       *to;
	gfloat       way[3];
	gfloat       diameter;
	gfloat       tall;
	gfloat       length;
	gfloat       roughness;
	gfloat       loss;
	gfloat       crest;
	gfloat       open;
	gboolean     check;
	gboolean     primed;
	gfloat       pump_pressure;
	gfloat       pump_flow;
	LrgAirDraught *hiss;          /* gas that rushes through it, */
	guint        plays;           /* and its number in the LrgAirSound */
	gfloat       speed;                     /* of its pump by the current, 1 when it runs by itself */
};

static void lrg_pipe_component_powered_init (LrgPoweredInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgPipeComponent, lrg_pipe_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_POWERED, lrg_pipe_component_powered_init))

enum
{
	PIPE_0,
	PIPE_FROM,
	PIPE_TO,
	PIPE_TO_X,
	PIPE_TO_Y,
	PIPE_TO_Z,
	PIPE_DIAMETER,
	PIPE_TALL,
	PIPE_LENGTH,
	PIPE_ROUGHNESS,
	PIPE_LOSS,
	PIPE_CREST,
	PIPE_OPEN,
	PIPE_CHECK,
	PIPE_PRIMED,
	PIPE_PUMP_PRESSURE,
	PIPE_PUMP_FLOW,
	PIPE_N
};

static GParamSpec *pipe_props[PIPE_N];

static gfloat *
pipe_field (LrgPipeComponent *self,
            guint             prop_id)
{
	switch (prop_id)
	{
	case PIPE_TO_X:
	case PIPE_TO_Y:
	case PIPE_TO_Z: return &self->way[prop_id - PIPE_TO_X];
	case PIPE_DIAMETER: return &self->diameter;
	case PIPE_TALL: return &self->tall;
	case PIPE_LENGTH: return &self->length;
	case PIPE_ROUGHNESS: return &self->roughness;
	case PIPE_LOSS: return &self->loss;
	case PIPE_CREST: return &self->crest;
	case PIPE_OPEN: return &self->open;
	case PIPE_PUMP_PRESSURE: return &self->pump_pressure;
	case PIPE_PUMP_FLOW: return &self->pump_flow;
	default: return NULL;
	}
}

static void
pipe_leave (LrgPipeComponent *self)
{
	if (self->bond != NULL && self->id != 0)
		lrg_bond_remove_way (self->bond, self->id);
	g_clear_weak_pointer (&self->bond);
	self->id = 0;
	self->stale = TRUE;
}

/* What an appliance on the same entity gives it; NULL: it runs by itself. */
static gdouble
lrg_pipe_component_set_power (LrgPowered     *powered,
                              const LrgPower *power)
{
	LrgPipeComponent *self = LRG_PIPE_COMPONENT (powered);
	const gfloat speed = power != NULL ? (gfloat) MIN (power->speed, 10.0) : 1.0f;

	if (speed != self->speed && (self->pump_pressure > 0.0f || self->pump_flow > 0.0f))
		self->stale = TRUE;
	self->speed = speed;
	return 0.0;
}

static void
lrg_pipe_component_powered_init (LrgPoweredInterface *iface)
{
	iface->set_power = lrg_pipe_component_set_power;
}

static void
lrg_pipe_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgPipeComponent *self = LRG_PIPE_COMPONENT (object);

	switch (prop_id)
	{
	case PIPE_FROM: g_value_set_string (value, self->from); break;
	case PIPE_TO: g_value_set_string (value, self->to); break;
	case PIPE_CHECK: g_value_set_boolean (value, self->check); break;
	case PIPE_PRIMED: g_value_set_boolean (value, self->primed); break;
	default:
		if (pipe_field (self, prop_id) != NULL)
			g_value_set_float (value, *pipe_field (self, prop_id));
		else
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_pipe_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgPipeComponent *self = LRG_PIPE_COMPONENT (object);

	switch (prop_id)
	{
	case PIPE_FROM:
		g_free (self->from);
		self->from = g_value_dup_string (value);
		pipe_leave (self);
		break;
	case PIPE_TO:
		g_free (self->to);
		self->to = g_value_dup_string (value);
		pipe_leave (self);
		break;
	case PIPE_CHECK: self->check = g_value_get_boolean (value); break;
	case PIPE_PRIMED: self->primed = g_value_get_boolean (value); break;
	default:
		if (pipe_field (self, prop_id) != NULL)
			*pipe_field (self, prop_id) = finite_or (g_value_get_float (value), *pipe_field (self, prop_id));
		else
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	self->stale = TRUE;
}

static void
lrg_pipe_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	(void) world;
	pipe_leave (LRG_PIPE_COMPONENT (component));
}

static void
lrg_pipe_component_finalize (GObject *object)
{
	LrgPipeComponent *self = LRG_PIPE_COMPONENT (object);

	pipe_leave (self);
	g_clear_object (&self->hiss);
	g_free (self->from);
	g_free (self->to);
	G_OBJECT_CLASS (lrg_pipe_component_parent_class)->finalize (object);
}

static void
lrg_pipe_component_class_init (LrgPipeComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_pipe_component_get_property;
	object_class->set_property = lrg_pipe_component_set_property;
	object_class->finalize = lrg_pipe_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_pipe_component_world_exited;

	/**
	 * LrgPipeComponent:from:
	 *
	 * The name of the entity with the #LrgVesselComponent it begins in; empty for
	 * what is there.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_FROM] = g_param_spec_string ("from", NULL, "Entity with the vessel it begins in", NULL, rw);

	/**
	 * LrgPipeComponent:to:
	 *
	 * The name of the entity with the #LrgVesselComponent it ends in; empty for
	 * what is there.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_TO] = g_param_spec_string ("to", NULL, "Entity with the vessel it ends in", NULL, rw);

	/**
	 * LrgPipeComponent:to-x:
	 *
	 * Where it ends, from its entity, which turns with it.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_TO_X] = g_param_spec_float ("to-x", NULL, "Metres to its end", -1e5f, 1e5f, 0.0f, rw);

	/**
	 * LrgPipeComponent:to-y:
	 *
	 * Where it ends, from its entity.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_TO_Y] = g_param_spec_float ("to-y", NULL, "Metres up to its end", -1e5f, 1e5f, 0.0f, rw);

	/**
	 * LrgPipeComponent:to-z:
	 *
	 * Where it ends, from its entity.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_TO_Z] = g_param_spec_float ("to-z", NULL, "Metres to its end", -1e5f, 1e5f, 0.0f, rw);

	/**
	 * LrgPipeComponent:diameter:
	 *
	 * Metres.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_DIAMETER] = g_param_spec_float ("diameter", NULL, "Metres", 1e-4f, 100.0f, 0.05f, rw);

	/**
	 * LrgPipeComponent:tall:
	 *
	 * For a hole in a wall that is so high that liquid goes through below while gas
	 * does above: its height in metres.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_TALL] = g_param_spec_float ("tall", NULL, "Height of an opening in a wall", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgPipeComponent:length:
	 *
	 * Metres; 0 for as far as its ends are apart, which below 10 cm is a hole.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_LENGTH] = g_param_spec_float ("length", NULL, "Metres, 0: straight", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgPipeComponent:roughness:
	 *
	 * Of its wall, metres: 0.0000015 plastic, 0.000046 steel, 0.00026 cast iron.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_ROUGHNESS] = g_param_spec_float ("roughness", NULL, "Metres", 0.0f, 0.1f, 1.5e-6f, rw);

	/**
	 * LrgPipeComponent:loss:
	 *
	 * What bends, entry and exit cost, in the energy of the flow; 0 for the usual.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_LOSS] = g_param_spec_float ("loss", NULL, "Loss coefficient, 0: usual", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgPipeComponent:crest:
	 *
	 * How far it goes up over its higher end: a siphon.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_CREST] = g_param_spec_float ("crest", NULL, "Metres over its higher end", 0.0f, 1e4f, 0.0f, rw);

	/**
	 * LrgPipeComponent:open:
	 *
	 * Its valve: 0 closed to 1 open.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_OPEN] = g_param_spec_float ("open", NULL, "Valve, 0 to 1", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgPipeComponent:check:
	 *
	 * Whether nothing comes back through it.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_CHECK] = g_param_spec_boolean ("check", NULL, "One way only", FALSE, rw);

	/**
	 * LrgPipeComponent:primed:
	 *
	 * Whether it is full of liquid when the level begins: a siphon has to be.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_PRIMED] = g_param_spec_boolean ("primed", NULL, "Full at the start", FALSE, rw);

	/**
	 * LrgPipeComponent:pump-pressure:
	 *
	 * Pa that a pump at its beginning has against a closed valve; 0 for no pump.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_PUMP_PRESSURE] = g_param_spec_float ("pump-pressure", NULL, "Pa against a closed end", 0.0f, 1e9f, 0.0f, rw);

	/**
	 * LrgPipeComponent:pump-flow:
	 *
	 * m3/s that the pump moves against nothing.
	 *
	 * Since: 0.36
	 */
	pipe_props[PIPE_PUMP_FLOW] = g_param_spec_float ("pump-flow", NULL, "m3/s against nothing", 0.0f, 1e6f, 0.0f, rw);
	g_object_class_install_properties (object_class, PIPE_N, pipe_props);
}

static void
lrg_pipe_component_init (LrgPipeComponent *self)
{
	self->speed = 1.0f;
	self->diameter = 0.05f;
	self->roughness = 1.5e-6f;
	self->open = 1.0f;
	self->stale = TRUE;
}

LrgPipeComponent *
lrg_pipe_component_new (const gchar *from,
                        const gchar *to,
                        gfloat       diameter)
{
	return g_object_new (LRG_TYPE_PIPE_COMPONENT, "from", from, "to", to, "diameter", diameter, NULL);
}

gboolean
lrg_pipe_component_get_flow (LrgPipeComponent *self,
                             LrgBondFlow      *out)
{
	g_return_val_if_fail (LRG_IS_PIPE_COMPONENT (self) && out != NULL, FALSE);

	if (self->bond != NULL)
		return lrg_bond_get_flow (self->bond, self->id, out);
	memset (out, 0, sizeof *out);
	return FALSE;
}

/* ==========================================================================
 * LrgHatchComponent
 * ========================================================================== */

struct _LrgHatchComponent
{
	LrgComponent parent_instance;

	gfloat       width;
	gfloat       height;
	gfloat       depth;
	gdouble      load;
};

G_DEFINE_FINAL_TYPE (LrgHatchComponent, lrg_hatch_component, LRG_TYPE_COMPONENT)

enum
{
	HATCH_0,
	HATCH_SIZE_X,
	HATCH_SIZE_Y,
	HATCH_SIZE_Z,
	HATCH_N
};

static GParamSpec *hatch_props[HATCH_N];

static void
lrg_hatch_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgHatchComponent *self = LRG_HATCH_COMPONENT (object);

	switch (prop_id)
	{
	case HATCH_SIZE_X: g_value_set_float (value, self->width); break;
	case HATCH_SIZE_Y: g_value_set_float (value, self->height); break;
	case HATCH_SIZE_Z: g_value_set_float (value, self->depth); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hatch_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgHatchComponent *self = LRG_HATCH_COMPONENT (object);

	switch (prop_id)
	{
	case HATCH_SIZE_X: self->width = finite_or (g_value_get_float (value), self->width); break;
	case HATCH_SIZE_Y: self->height = finite_or (g_value_get_float (value), self->height); break;
	case HATCH_SIZE_Z: self->depth = finite_or (g_value_get_float (value), self->depth); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hatch_component_class_init (LrgHatchComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_hatch_component_get_property;
	object_class->set_property = lrg_hatch_component_set_property;

	/**
	 * LrgHatchComponent:size-x:
	 *
	 * Its width in metres.
	 *
	 * Since: 0.36
	 */
	hatch_props[HATCH_SIZE_X] = g_param_spec_float ("size-x", NULL, "Width", 0.01f, 1000.0f, 0.9f, rw);

	/**
	 * LrgHatchComponent:size-y:
	 *
	 * Its height in metres.
	 *
	 * Since: 0.36
	 */
	hatch_props[HATCH_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Height", 0.01f, 1000.0f, 2.0f, rw);

	/**
	 * LrgHatchComponent:size-z:
	 *
	 * How thick it is, in metres.
	 *
	 * Since: 0.36
	 */
	hatch_props[HATCH_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Thickness", 0.0f, 100.0f, 0.05f, rw);
	g_object_class_install_properties (object_class, HATCH_N, hatch_props);
}

static void
lrg_hatch_component_init (LrgHatchComponent *self)
{
	self->width = 0.9f;
	self->height = 2.0f;
	self->depth = 0.05f;
}

LrgHatchComponent *
lrg_hatch_component_new (gfloat width,
                         gfloat height)
{
	return g_object_new (LRG_TYPE_HATCH_COMPONENT, "size-x", width, "size-y", height, NULL);
}

gdouble
lrg_hatch_component_get_load (LrgHatchComponent *self,
                              gdouble           *out_handle)
{
	g_return_val_if_fail (LRG_IS_HATCH_COMPONENT (self), 0.0);

	/* it acts in the middle between hinge and handle */
	if (out_handle != NULL)
		*out_handle = 0.5 * fabs (self->load);
	return self->load;
}

/* ==========================================================================
 * LrgDewComponent
 * ========================================================================== */

struct _LrgDewComponent
{
	LrgComponent parent_instance;

	guint        id;
	LrgBond     *bond;            /* weak */
	gfloat       area;
	gfloat       conductance;
	gfloat       capacity;
	gfloat       depth;
	gboolean     show;
	gfloat       fog;
	gfloat       shown;
	gboolean     has_look;
	gfloat       color[4];        /* of the mesh without dew */
	gfloat       roughness;
};

G_DEFINE_FINAL_TYPE (LrgDewComponent, lrg_dew_component, LRG_TYPE_COMPONENT)

enum
{
	DEW_0,
	DEW_AREA,
	DEW_CONDUCTANCE,
	DEW_CAPACITY,
	DEW_DEPTH,
	DEW_SHOW,
	DEW_N
};

static GParamSpec *dew_props[DEW_N];

static void
dew_leave (LrgDewComponent *self)
{
	if (self->bond != NULL && self->id != 0)
		lrg_bond_remove_pane (self->bond, self->id);
	g_clear_weak_pointer (&self->bond);
	self->id = 0;
}

static void
lrg_dew_component_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	LrgDewComponent *self = LRG_DEW_COMPONENT (object);

	switch (prop_id)
	{
	case DEW_AREA: g_value_set_float (value, self->area); break;
	case DEW_CONDUCTANCE: g_value_set_float (value, self->conductance); break;
	case DEW_CAPACITY: g_value_set_float (value, self->capacity); break;
	case DEW_DEPTH: g_value_set_float (value, self->depth); break;
	case DEW_SHOW: g_value_set_boolean (value, self->show); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_dew_component_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	LrgDewComponent *self = LRG_DEW_COMPONENT (object);

	switch (prop_id)
	{
	case DEW_AREA: self->area = finite_or (g_value_get_float (value), self->area); break;
	case DEW_CONDUCTANCE: self->conductance = finite_or (g_value_get_float (value), self->conductance); break;
	case DEW_CAPACITY: self->capacity = finite_or (g_value_get_float (value), self->capacity); break;
	case DEW_DEPTH: self->depth = finite_or (g_value_get_float (value), self->depth); break;
	case DEW_SHOW: self->show = g_value_get_boolean (value); return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	dew_leave (self);
}

static void
lrg_dew_component_world_exited (LrgComponent *component,
                                LrgWorld3D   *world)
{
	(void) world;
	dew_leave (LRG_DEW_COMPONENT (component));
}

static void
lrg_dew_component_finalize (GObject *object)
{
	dew_leave (LRG_DEW_COMPONENT (object));
	G_OBJECT_CLASS (lrg_dew_component_parent_class)->finalize (object);
}

static void
lrg_dew_component_class_init (LrgDewComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_dew_component_get_property;
	object_class->set_property = lrg_dew_component_set_property;
	object_class->finalize = lrg_dew_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_dew_component_world_exited;

	/**
	 * LrgDewComponent:area:
	 *
	 * m2 of one side.
	 *
	 * Since: 0.36
	 */
	dew_props[DEW_AREA] = g_param_spec_float ("area", NULL, "m2", 1e-4f, 1e5f, 1.0f, rw);

	/**
	 * LrgDewComponent:conductance:
	 *
	 * W/(m2 K) through the pane alone: 250 for 4 mm of glass, 6 for double glazing.
	 *
	 * Since: 0.36
	 */
	dew_props[DEW_CONDUCTANCE] = g_param_spec_float ("conductance", NULL, "W/(m2 K)", 0.0f, 1e6f, 250.0f, rw);

	/**
	 * LrgDewComponent:capacity:
	 *
	 * J/(m2 K) that it takes to warm: 7500 for 4 mm of glass.
	 *
	 * Since: 0.36
	 */
	dew_props[DEW_CAPACITY] = g_param_spec_float ("capacity", NULL, "J/(m2 K)", 1.0f, 1e9f, 7500.0f, rw);

	/**
	 * LrgDewComponent:depth:
	 *
	 * How far before and behind the entity the air on its two sides is looked for,
	 * in metres: through the wall it is in.
	 *
	 * Since: 0.36
	 */
	dew_props[DEW_DEPTH] = g_param_spec_float ("depth", NULL, "Metres to the air on both sides", 0.01f, 100.0f, 0.4f, rw);

	/**
	 * LrgDewComponent:show:
	 *
	 * Whether it changes colour and roughness of the mesh of its entity.
	 *
	 * Since: 0.36
	 */
	dew_props[DEW_SHOW] = g_param_spec_boolean ("show", NULL, "Is seen on the mesh", TRUE, rw);
	g_object_class_install_properties (object_class, DEW_N, dew_props);
}

static void
lrg_dew_component_init (LrgDewComponent *self)
{
	self->area = 1.0f;
	self->conductance = 250.0f;
	self->capacity = 7500.0f;
	self->depth = 0.4f;
	self->show = TRUE;
}

LrgDewComponent *
lrg_dew_component_new (gfloat area)
{
	return g_object_new (LRG_TYPE_DEW_COMPONENT, "area", area, NULL);
}

gfloat
lrg_dew_component_get_fog (LrgDewComponent *self)
{
	g_return_val_if_fail (LRG_IS_DEW_COMPONENT (self), 0.0f);
	return self->fog;
}

/* ==========================================================================
 * LrgBondSourceComponent
 * ========================================================================== */

struct _LrgBondSourceComponent
{
	LrgComponent parent_instance;

	gchar       *what;
	gfloat       mass;
	gfloat       rate;
	gfloat       temperature;
	gfloat       bubble;
	gboolean     lit;
	gboolean     begun;           /* @mass has been given */
	gboolean     told;
	gfloat       waits;           /* s until it is lit */
	gchar       *shows;
	gchar       *flames;
};

G_DEFINE_FINAL_TYPE (LrgBondSourceComponent, lrg_bond_source_component, LRG_TYPE_COMPONENT)

enum
{
	LEAK_0,
	LEAK_WHAT,
	LEAK_MASS,
	LEAK_RATE,
	LEAK_TEMPERATURE,
	LEAK_BUBBLE,
	LEAK_LIT,
	LEAK_SHOWS,
	LEAK_FLAMES,
	LEAK_N
};

static GParamSpec *leak_props[LEAK_N];

static void
lrg_bond_source_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgBondSourceComponent *self = LRG_BOND_SOURCE_COMPONENT (object);

	switch (prop_id)
	{
	case LEAK_WHAT: g_value_set_string (value, self->what); break;
	case LEAK_MASS: g_value_set_float (value, self->mass); break;
	case LEAK_RATE: g_value_set_float (value, self->rate); break;
	case LEAK_TEMPERATURE: g_value_set_float (value, self->temperature); break;
	case LEAK_BUBBLE: g_value_set_float (value, self->bubble); break;
	case LEAK_LIT: g_value_set_boolean (value, self->lit); break;
	case LEAK_SHOWS: g_value_set_string (value, self->shows); break;
	case LEAK_FLAMES: g_value_set_string (value, self->flames); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bond_source_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgBondSourceComponent *self = LRG_BOND_SOURCE_COMPONENT (object);

	switch (prop_id)
	{
	case LEAK_WHAT:
		g_free (self->what);
		self->what = g_value_dup_string (value);
		self->told = FALSE;
		break;
	case LEAK_MASS: self->mass = finite_or (g_value_get_float (value), self->mass); break;
	case LEAK_RATE: self->rate = finite_or (g_value_get_float (value), self->rate); break;
	case LEAK_TEMPERATURE: self->temperature = finite_or (g_value_get_float (value), self->temperature); break;
	case LEAK_BUBBLE: self->bubble = finite_or (g_value_get_float (value), self->bubble); break;
	case LEAK_LIT: self->lit = g_value_get_boolean (value); break;
	case LEAK_SHOWS:
		g_free (self->shows);
		self->shows = g_value_dup_string (value);
		break;
	case LEAK_FLAMES:
		g_free (self->flames);
		self->flames = g_value_dup_string (value);
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bond_source_component_world_exited (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	(void) world;
	LRG_BOND_SOURCE_COMPONENT (component)->begun = FALSE;
}

static void
lrg_bond_source_component_finalize (GObject *object)
{
	g_free (LRG_BOND_SOURCE_COMPONENT (object)->what);
	g_free (LRG_BOND_SOURCE_COMPONENT (object)->shows);
	g_free (LRG_BOND_SOURCE_COMPONENT (object)->flames);
	G_OBJECT_CLASS (lrg_bond_source_component_parent_class)->finalize (object);
}

static void
lrg_bond_source_component_class_init (LrgBondSourceComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_bond_source_component_get_property;
	object_class->set_property = lrg_bond_source_component_set_property;
	object_class->finalize = lrg_bond_source_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_bond_source_component_world_exited;

	/**
	 * LrgBondSourceComponent:what:
	 *
	 * The nick of an #LrgAirSpecies (`propane`), `air`, or a liquid (`petrol`).
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_WHAT] = g_param_spec_string ("what", NULL, "A gas or a liquid", "air", rw);

	/**
	 * LrgBondSourceComponent:mass:
	 *
	 * kg that are there at once when the level begins.
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_MASS] = g_param_spec_float ("mass", NULL, "kg at the start", 0.0f, 1e8f, 0.0f, rw);

	/**
	 * LrgBondSourceComponent:rate:
	 *
	 * Grams a second that go on coming, as with #LrgAirSourceComponent:rate.
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_RATE] = g_param_spec_float ("rate", NULL, "Grams a second", 0.0f, 1e9f, 0.0f, rw);

	/**
	 * LrgBondSourceComponent:temperature:
	 *
	 * K.
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K", 50.0f, 3000.0f, 293.15f, rw);

	/**
	 * LrgBondSourceComponent:bubble:
	 *
	 * How wide the bubbles of a gas are, in metres.
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_BUBBLE] = g_param_spec_float ("bubble", NULL, "Metres", 1e-5f, 1.0f, 0.005f, rw);

	/**
	 * LrgBondSourceComponent:lit:
	 *
	 * Whether a flame is held to it: what can burn there burns.
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_LIT] = g_param_spec_boolean ("lit", NULL, "A flame is held to it", FALSE, rw);

	/**
	 * LrgBondSourceComponent:shows:
	 *
	 * The name of an entity that is the oil to look at: a disc 1 m across, moved and
	 * stretched to the slick.
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_SHOWS] = g_param_spec_string ("shows", NULL, "Entity that is the slick to look at", NULL, rw);

	/**
	 * LrgBondSourceComponent:flames:
	 *
	 * The name of an entity that is there while it burns: particles, a light.
	 *
	 * Since: 0.36
	 */
	leak_props[LEAK_FLAMES] = g_param_spec_string ("flames", NULL, "Entity that is there while it burns", NULL, rw);
	g_object_class_install_properties (object_class, LEAK_N, leak_props);
}

static void
lrg_bond_source_component_init (LrgBondSourceComponent *self)
{
	self->what = g_strdup ("air");
	self->temperature = 293.15f;
	self->bubble = 0.005f;
}

LrgBondSourceComponent *
lrg_bond_source_component_new (const gchar *what,
                               gfloat       rate)
{
	return g_object_new (LRG_TYPE_BOND_SOURCE_COMPONENT, "what", what, "rate", 1e3f * rate, NULL);
}

/* ==========================================================================
 * LrgBondComponent
 * ========================================================================== */

/* A place where bubbles burst. */
typedef struct
{
	LrgLiquidSound *sound;
	guint           id;
	gfloat          at[3];
	gfloat          quiet;        /* s */
} Voice;

struct _LrgBondComponent
{
	LrgComponent    parent_instance;

	LrgBond        *bond;
	gboolean        push;
	gboolean        sounds;
	GWeakRef        air;
	guint           wait;
	LrgWorld3D     *home;         /* weak: whose air is joined */
	GHashTable     *basins;       /* LrgWaterComponent -> LrgLiquidBasin, LrgOceanComponent -> LrgOcean */
	gchar          *save_id;
	gchar          *saved;        /* waits for the parts to be there */
	LrgAirSound    *plays_in;
	Voice           voices[VOICES];
	guint32         count;
	LrgLiquidFloating *floats;    /* who makes bodies float in the vessels */
	LrgWaterSurface   *look;      /* of the liquid in vessels that draw it */
	gdouble            time;
};

static void lrg_bond_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgBondComponent, lrg_bond_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_bond_component_saveable_init))

enum
{
	PROP_0,
	PROP_PUSH_BODIES,
	PROP_SOUNDS,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

LrgBondComponent *
lrg_bond_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_BOND_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (is_on (g_ptr_array_index (all, i)))
			return g_ptr_array_index (all, i);
	return NULL;
}

LrgBond *
lrg_bond_component_get_bond (LrgBondComponent *self)
{
	g_return_val_if_fail (LRG_IS_BOND_COMPONENT (self), NULL);
	return self->bond;
}

/* ----- What it joins ----- */

static void
join_level (LrgBondComponent *self,
            LrgWorld3D       *world)
{
	LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->air, &self->wait, world);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	g_autoptr(GPtrArray) liquids = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	g_autoptr(GPtrArray) waters = lrg_world3d_get_components_of_type (world, LRG_TYPE_WATER_COMPONENT);
	LrgLiquidFlow       *floors = NULL;
	LrgOceanComponent   *sea;
	LrgOcean            *ocean;
	GHashTableIter       iter;
	gpointer             key;
	gpointer             value;
	gfloat               deep = 50.0f;
	g_autofree gchar    *name = NULL;
	guint                i;

	lrg_bond_set_air (self->bond, flow != NULL ? lrg_air_flow_get_gas (flow) : NULL);
	if (flow != NULL)
	{
		gdouble gravity;

		/* as heavy as its air */
		g_object_get (lrg_air_flow_get_gas (flow), "gravity", &gravity, NULL);
		g_object_set (self->bond, "gravity", gravity, NULL);
	}
	/* one box of flowing liquid: the first that is there */
	for (i = 0; i < liquids->len && floors == NULL; i++)
	{
		if (!is_on (g_ptr_array_index (liquids, i)))
			continue;
		floors = lrg_liquid_component_get_flow (g_ptr_array_index (liquids, i));
		g_free (name);
		g_object_get (g_ptr_array_index (liquids, i), "liquid", &name, "water-depth", &deep, NULL);
	}
	if (name != NULL && lrg_bond_find_liquid (self->bond, name) < 0)
		g_clear_pointer (&name, g_free);
	lrg_bond_set_flow (self->bond, floors, name);
	/* the sea is one too */
	sea = lrg_ocean_component_find (world);
	ocean = sea != NULL ? lrg_ocean_component_get_ocean (sea) : NULL;
	if (ocean != NULL)
		g_ptr_array_add (waters, sea);
	g_hash_table_iter_init (&iter, self->basins);
	while (g_hash_table_iter_next (&iter, &key, &value))
		if (!g_ptr_array_find (waters, key, NULL) || !is_on (key) || (key == (gpointer) sea && value != (gpointer) ocean))
		{
			lrg_bond_remove_water (self->bond, LRG_LIQUID_FIELD (value));
			g_hash_table_iter_remove (&iter);
		}
	for (i = 0; i < waters->len; i++)
	{
		LrgLiquidBasin *basin;

		if (!is_on (g_ptr_array_index (waters, i)) || g_hash_table_contains (self->basins, g_ptr_array_index (waters, i)))
			continue;
		if (g_ptr_array_index (waters, i) == (gpointer) sea)
		{
			lrg_bond_add_water (self->bond, LRG_LIQUID_FIELD (ocean), "sea-water");
			g_hash_table_insert (self->basins, sea, g_object_ref (ocean));
			continue;
		}
		basin = lrg_liquid_basin_new_from_water (NULL, g_ptr_array_index (waters, i), deep);
		lrg_bond_add_water (self->bond, LRG_LIQUID_FIELD (basin), NULL);
		g_hash_table_insert (self->basins, g_ptr_array_index (waters, i), basin);
	}
}

static gboolean
content_of (LrgVesselComponent *v,
            const gfloat       *at,
            LrgBond            *bond,
            LrgAirSample       *out)
{
	GEnumValue *value;
	GEnumClass *klass;
	gfloat      pressure = v->pressure;

	if (pressure < 0.0f && (v->gas == NULL || strcmp (v->gas, "air") == 0))
		return FALSE;
	if (pressure < 0.0f)
		pressure = (gfloat) lrg_bond_get_pressure (bond, at, NULL);
	lrg_air_sample_init_standard (out, pressure, 293.15, 0.5);
	if (v->gas == NULL || strcmp (v->gas, "air") == 0)
		return TRUE;
	klass = g_type_class_ref (LRG_TYPE_AIR_SPECIES);
	value = g_enum_get_value_by_nick (klass, v->gas);
	if (value != NULL && _lrg_air_species_molar ((guint) value->value) > 0.0)
	{
		memset (out->content, 0, sizeof out->content);
		out->density = (gfloat) (pressure * _lrg_air_species_molar ((guint) value->value) / (8314.462618 * 293.15));
		out->content[value->value] = out->density;
	}
	else
		g_warning ("LrgVesselComponent: there is no gas \"%s\"", v->gas);
	g_type_class_unref (klass);
	return TRUE;
}

/* ----- Saved games: what is what ----- */

/* The record of each vessel in the part of a saved game that is about lids. */
typedef struct
{
	gchar   *key;
	gchar   *name;
	gboolean open[2];
	gboolean taken;
} Lids;

static void
lids_free (gpointer data)
{
	Lids *lids = data;

	g_free (lids->key);
	g_free (lids->name);
	g_free (lids);
}

static void
name_part (LrgBondComponent *self,
           AirNames         *names,
           LrgComponent     *component,
           guint             number,
           const gchar      *what)
{
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	const gchar      *name = entity != NULL ? _lrg_air_names_get (names, entity) : NULL;
	const gchar      *guid = entity != NULL ? lrg_entity3d_get_guid (entity) : NULL;
	g_autofree gchar *key = guid != NULL ? g_strconcat (guid, what, NULL) : NULL;
	g_autofree gchar *called = name != NULL ? g_strconcat (name, what, NULL) : NULL;

	if (number != 0)
		lrg_bond_set_key (self->bond, number, key, called);
}

/* Numbers follow from the order in which things came and went, and that is another one
 * in each game: a save goes by the entities. */
static void
name_parts (LrgBondComponent *self,
            LrgWorld3D       *world,
            AirNames         *names)
{
	g_autoptr(GPtrArray) vessels = lrg_world3d_get_components_of_type (world, LRG_TYPE_VESSEL_COMPONENT);
	g_autoptr(GPtrArray) pipes = lrg_world3d_get_components_of_type (world, LRG_TYPE_PIPE_COMPONENT);
	g_autoptr(GPtrArray) dews = lrg_world3d_get_components_of_type (world, LRG_TYPE_DEW_COMPONENT);
	guint                i;

	for (i = 0; i < vessels->len; i++)
	{
		LrgVesselComponent *v = g_ptr_array_index (vessels, i);

		if (v->bond != self->bond)
			continue;
		name_part (self, names, LRG_COMPONENT (v), v->id, "");
		name_part (self, names, LRG_COMPONENT (v), v->ways[0], "/top");
		name_part (self, names, LRG_COMPONENT (v), v->ways[1], "/bottom");
	}
	for (i = 0; i < pipes->len; i++)
	{
		LrgPipeComponent *p = g_ptr_array_index (pipes, i);

		if (p->bond == self->bond)
			name_part (self, names, LRG_COMPONENT (p), p->id, "");
	}
	for (i = 0; i < dews->len; i++)
	{
		LrgDewComponent *d = g_ptr_array_index (dews, i);

		if (d->bond == self->bond)
			name_part (self, names, LRG_COMPONENT (d), d->id, "");
	}
}

/* What a saved game has of lids comes first, a line for each vessel; the rest is of
 * LrgBond.  Returns that, or %NULL when the lines are damaged. */
static const gchar *
read_lids (const gchar *text,
           GPtrArray   *out)
{
	while (g_str_has_prefix (text, "lids "))
	{
		Lids        *lids = g_new0 (Lids, 1);
		const gchar *at = text + 4;

		g_ptr_array_add (out, lids);
		if (!_lrg_bond_read_word (&at, &lids->key) || !_lrg_bond_read_word (&at, &lids->name) || strlen (at) < 5 || at[0] != ' '
		    || (at[1] != '0' && at[1] != '1') || at[2] != ' ' || (at[3] != '0' && at[3] != '1') || at[4] != '\n')
			return NULL;
		lids->open[0] = at[1] == '1';
		lids->open[1] = at[3] == '1';
		text = at + 5;
	}
	return text;
}

/* A lid is a way, and those have to be there before what goes through them is loaded. */
static void
load_lids (LrgWorld3D *world,
           GPtrArray  *all,
           AirNames   *names)
{
	g_autoptr(GPtrArray)  vessels = lrg_world3d_get_components_of_type (world, LRG_TYPE_VESSEL_COMPONENT);
	g_autoptr(GHashTable) done = g_hash_table_new (NULL, NULL);
	guint                 pass;
	guint                 i;
	guint                 k;

	/* by GUID, and what has none of those by name */
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < vessels->len; i++)
		{
			LrgVesselComponent *v = g_ptr_array_index (vessels, i);
			LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (v));
			const gchar        *want = entity == NULL ? NULL : pass == 0 ? lrg_entity3d_get_guid (entity) : _lrg_air_names_get (names, entity);

			for (k = 0; k < all->len && want != NULL && !g_hash_table_contains (done, v); k++)
			{
				Lids *lids = g_ptr_array_index (all, k);

				if (lids->taken || g_strcmp0 (want, pass == 0 ? lids->key : lids->name) != 0)
					continue;
				lids->taken = TRUE;
				g_hash_table_add (done, v);
				if (v->open_top != lids->open[0])
					g_object_set (v, "open-top", lids->open[0], NULL);
				if (v->open_bottom != lids->open[1])
					g_object_set (v, "open-bottom", lids->open[1], NULL);
			}
		}
}

/* What the bond has now is what its components say from now on: they would set it back
 * with the next change. */
static void
tell_parts (LrgBondComponent *self,
            GPtrArray        *vessels,
            GPtrArray        *pipes)
{
	guint i;
	guint k;

	for (i = 0; i < vessels->len; i++)
	{
		LrgVesselComponent *v = g_ptr_array_index (vessels, i);

		for (k = 0; k < self->bond->vessels->len && v->bond == self->bond; k++)
		{
			const BondVessel *now = bond_vessel (self->bond, (gint) k);

			if (now->id != v->id)
				continue;
			if ((gfloat) now->watts != v->watts)
				g_object_set (v, "watts", (gfloat) CLAMP (now->watts, -1e9, 1e9), NULL);
			if ((gfloat) now->wall != v->wall)
				g_object_set (v, "wall", (gfloat) CLAMP (now->wall, 0.0, 1e5), NULL);
			break;
		}
	}
	for (i = 0; i < pipes->len; i++)
	{
		LrgPipeComponent *p = g_ptr_array_index (pipes, i);

		for (k = 0; k < self->bond->pipes->len && p->bond == self->bond; k++)
		{
			const BondPipe *now = &g_array_index (self->bond->pipes, BondPipe, k);
			const gboolean  stale = p->stale;

			if (now->id != p->id)
				continue;
			if (now->w.open != p->open)
				g_object_set (p, "open", now->w.open, NULL);
			if (now->w.pump_pressure != p->pump_pressure)
				g_object_set (p, "pump-pressure", MIN (now->w.pump_pressure, 1e9f), NULL);
			if (now->w.pump_flow != p->pump_flow)
				g_object_set (p, "pump-flow", MIN (now->w.pump_flow, 1e6f), NULL);
			/* the bond knows it already */
			p->stale = stale || p->speed != 1.0f;
			break;
		}
	}
}

/* The way out above or below. */
static void
open_vessel (LrgVesselComponent *v,
             LrgBond            *bond,
             guint               side,
             gboolean            open)
{
	LrgBondWay way;
	gfloat     in[3] = { 0.0f, 0.0f, 0.0f };
	gfloat     out[3] = { 0.0f, -0.02f, 0.0f };

	if (open == (v->ways[side] != 0))
		return;
	if (!open)
	{
		lrg_bond_remove_way (bond, v->ways[side]);
		v->ways[side] = 0;
		return;
	}
	if (side == 0)
	{
		in[1] = v->height;
		out[1] = v->height + 0.02f;
	}
	lrg_bond_way_init (&way, v->id, in, 0, out, 0.1f, 0.0f);
	way.area = v->area;
	way.follows = TRUE;
	way.direction[1] = side == 0 ? 1.0f : -1.0f;
	v->ways[side] = lrg_bond_add_way (bond, &way, FALSE);
}

/* What the body of its entity, if it has one, is to it. */
static void
weigh_vessel (LrgBondComponent   *self,
              LrgVesselComponent *v,
              LrgEntity3D        *entity)
{
	LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT));
	LrgDynamicsWorld      *physics = body != NULL ? lrg_rigid_body_component_get_physics (body) : NULL;
	LrgPhysicsShape       *shape = physics != NULL ? lrg_dynamics_world_get_shape (physics, lrg_rigid_body_component_get_body_id (body)) : NULL;
	LrgLiquidSubmerged     whole;

	if (!v->weighed && (body == NULL || shape != NULL))
	{
		v->weighed = TRUE;
		v->solid = shape != NULL && lrg_liquid_submerge_shape (shape, NULL, 0.0f, &whole) && whole.total_volume > 0.5f * v->area * v->height;
	}
	lrg_bond_set_vessel_displaces (self->bond, v->id, v->displaces && !v->solid);
	_lrg_bond_hide_vessel (self->bond, v->id, body != NULL);
}

static void
follow_vessel (LrgBondComponent   *self,
               LrgVesselComponent *v)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (v));
	gfloat       at[3];

	if (!is_on (LRG_COMPONENT (v)))
	{
		vessel_leave (v);
		return;
	}
	lrg_entity3d_get_world_position (entity, at);
	if (!liquid_is_finite3 (at))
		return;
	if (v->bond != self->bond)
	{
		LrgAirSample air;
		gboolean     has;

		vessel_leave (v);
		has = content_of (v, at, self->bond, &air);
		v->id = lrg_bond_add_vessel (self->bond, at, v->area, v->height, has ? &air : NULL);
		if (v->id == 0)
			return;
		g_set_weak_pointer (&v->bond, self->bond);
		if (v->fill > 0.0f)
		{
			const gint liquid = lrg_bond_find_liquid (self->bond, v->liquid);

			if (liquid < 0)
				g_warning ("LrgVesselComponent: there is no liquid \"%s\"", v->liquid);
			else
				(void) lrg_bond_fill (self->bond, v->id, (guint) liquid,
				                      (gdouble) v->fill * v->area * self->bond->liquids[liquid].liquid->density, v->temperature);
		}
	}
	else
		lrg_bond_move_vessel (self->bond, v->id, at);
	lrg_bond_set_heat (self->bond, v->id, v->watts > 0.0f && v->heat >= 0.0f ? v->heat : v->watts * v->share, v->wall);
	weigh_vessel (self, v, entity);
	open_vessel (v, self->bond, 0, v->open_top);
	open_vessel (v, self->bond, 1, v->open_bottom);
}

/* The weight of what is in it, or the lift of its air. */
static void
carry_vessel (LrgBondComponent   *self,
              LrgVesselComponent *v,
              gfloat              step)
{
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (v));
	LrgRigidBodyComponent *body;
	LrgBondVessel          state;
	gboolean               wet;
	gfloat                 speed[3];
	gfloat                 force[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                 at[3];
	gfloat                 weight = 0.0f;
	guint                  k;

	if (!v->carries || v->bond == NULL || entity == NULL)
		return;
	body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT));
	if (body == NULL || lrg_rigid_body_component_get_body_kind (body) != LRG_DYNAMICS_BODY_DYNAMIC
	    || lrg_rigid_body_component_get_physics (body) == NULL || !lrg_bond_get_vessel (self->bond, v->id, &state))
		return;
	/* what is around it is lifted by LrgBuoyancy as far as its shape is solid; this is
	 * what its hollow does: a bell has water in it that carries itself */
	for (k = 0; k < self->bond->n_liquids; k++)
		weight += (gfloat) (state.liquid[k] * self->bond->gravity);
	force[1] = v->open_bottom ? (gfloat) state.lift : -weight;
	memcpy (at, state.position, sizeof at);
	at[1] += v->open_bottom ? 0.75f * v->height : (gfloat) (0.5 * (state.surface - state.position[1]));
	/* a bell pushes water out of its way: a short cylinder has 0.9 (White, Fluid
	 * Mechanics, table 7.3) */
	(void) lrg_bond_get_pressure (self->bond, state.position, &wet);
	if (v->open_bottom && wet)
	{
		const gfloat mass = MAX (lrg_rigid_body_component_get_mass (body), 1e-3f);
		gfloat       fast;
		gfloat       pull;

		lrg_rigid_body_component_get_linear_velocity (body, speed);
		fast = sqrtf (speed[0] * speed[0] + speed[1] * speed[1] + speed[2] * speed[2]);
		pull = 0.45f * self->bond->liquids[0].liquid->density * v->area * fast;
		/* as at the end of the step, so that it never turns round */
		pull /= 1.0f + pull * step / mass;
		for (k = 0; k < 3 && isfinite (pull); k++)
			force[k] -= pull * speed[k];
	}
	if (fabsf (force[0]) + fabsf (force[1]) + fabsf (force[2]) > 1e-3f)
		(void) lrg_dynamics_world_apply_force_at_point (lrg_rigid_body_component_get_physics (body),
		                                                lrg_rigid_body_component_get_body_id (body), force, at, NULL);
}

static LrgVesselComponent *
vessel_named (LrgWorld3D  *world,
              const gchar *name)
{
	LrgEntity3D *entity = name != NULL && *name != '\0' ? lrg_world3d_find_by_name (world, name) : NULL;

	return entity != NULL ? (LrgVesselComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_VESSEL_COMPONENT) : NULL;
}

static void
follow_pipe (LrgBondComponent *self,
             LrgPipeComponent *p,
             LrgWorld3D       *world)
{
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (p));
	LrgVesselComponent *v[2];
	LrgBondWay          way;
	gfloat              m[16];
	gfloat              at[2][3];
	gfloat              far = 0.0f;
	gboolean            moved = FALSE;
	guint               side;
	guint               k;

	if (!is_on (LRG_COMPONENT (p)))
	{
		pipe_leave (p);
		return;
	}
	if (p->bond != self->bond)
		pipe_leave (p);
	v[0] = vessel_named (world, p->from);
	v[1] = vessel_named (world, p->to);
	lrg_entity3d_get_world_matrix (entity, m);
	for (k = 0; k < 3; k++)
	{
		at[0][k] = m[12u + k];
		at[1][k] = m[12u + k] + m[k] * p->way[0] + m[4u + k] * p->way[1] + m[8u + k] * p->way[2];
		far += (at[1][k] - at[0][k]) * (at[1][k] - at[0][k]);
	}
	if (!liquid_is_finite3 (at[0]) || !liquid_is_finite3 (at[1]))
		return;
	far = sqrtf (far);
	/* its ends are gone or others: it is made anew */
	if (p->id != 0 && ((v[0] != NULL ? v[0]->id : 0) != p->ends[0] || (v[1] != NULL ? v[1]->id : 0) != p->ends[1]))
		pipe_leave (p);
	/* one that is named and not there yet is no hole into the open */
	if ((p->from != NULL && *p->from != '\0' && (v[0] == NULL || v[0]->id == 0))
	    || (p->to != NULL && *p->to != '\0' && (v[1] == NULL || v[1]->id == 0)))
		return;
	for (side = 0; side < 2; side++)
	{
		BondVessel *in = NULL;
		guint       i;

		if (v[side] == NULL)
		{
			moved = moved || memcmp (p->offset[side], at[side], sizeof at[side]) != 0;
			memcpy (p->offset[side], at[side], sizeof at[side]);
			continue;
		}
		if (p->id != 0 && !p->stale)
			continue;
		for (i = 0; i < self->bond->vessels->len; i++)
			if (bond_vessel (self->bond, (gint) i)->id == v[side]->id)
				in = bond_vessel (self->bond, (gint) i);
		/* where it is in its vessel, and stays */
		for (k = 0; in != NULL && k < 3; k++)
			p->offset[side][k] = at[side][k] - in->at[k];
		if (in != NULL)
			p->offset[side][1] = CLAMP (p->offset[side][1], 0.0f, v[side]->height);
	}
	if (p->id != 0 && !p->stale && !moved)
		return;
	lrg_bond_way_init (&way, v[0] != NULL ? v[0]->id : 0, p->offset[0], v[1] != NULL ? v[1]->id : 0, p->offset[1], p->diameter,
	                   p->length > 0.0f ? p->length : far < 0.1f ? 0.0f : far);
	way.tall = way.length > 0.0f ? 0.0f : p->tall;
	way.roughness = p->roughness;
	way.loss = p->loss;
	way.crest = p->crest;
	way.open = p->open;
	way.check = p->check;
	/* a pump moves liquid by its speed, and presses by the square of it */
	way.pump_pressure = p->pump_pressure * p->speed * p->speed;
	way.pump_flow = p->pump_flow * p->speed;
	for (k = 0; k < 3 && far > 1e-4f; k++)
		way.direction[k] = (at[1][k] - at[0][k]) / far;
	if (p->id == 0)
	{
		p->id = lrg_bond_add_way (self->bond, &way, p->primed);
		if (p->id == 0)
			return;
		g_set_weak_pointer (&p->bond, self->bond);
		p->ends[0] = way.from;
		p->ends[1] = way.to;
	}
	else
		lrg_bond_set_way (self->bond, p->id, &way);
	p->stale = FALSE;
}

static void
press_hatch (LrgBondComponent  *self,
             LrgHatchComponent *h,
             gboolean           forces)
{
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (h));
	LrgRigidBodyComponent *body;
	gfloat                 m[16];
	gfloat                 normal[3];
	gfloat                 up[3];
	gfloat                 at[3];
	gfloat                 force[3];
	gdouble                push;
	guint                  k;

	h->load = 0.0;
	if (!is_on (LRG_COMPONENT (h)))
		return;
	lrg_entity3d_get_world_matrix (entity, m);
	for (k = 0; k < 3; k++)
	{
		normal[k] = m[8u + k];
		up[k] = m[4u + k];
	}
	{
		const gfloat a = sqrtf (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
		const gfloat b = sqrtf (up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);

		if (!(a > 1e-6f) || !(b > 1e-6f) || !isfinite (a) || !isfinite (b))
			return;
		for (k = 0; k < 3; k++)
		{
			normal[k] /= a;
			up[k] /= b;
		}
	}
	h->load = lrg_bond_get_load (self->bond, m + 12, normal, up, h->width, h->height, 0.5 * h->depth + 0.3, at);
	if (!self->push)
		return;
	body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT));
	if (body == NULL || lrg_rigid_body_component_get_body_kind (body) != LRG_DYNAMICS_BODY_DYNAMIC
	    || lrg_rigid_body_component_get_physics (body) == NULL)
		return;
	/* where LrgAirForces presses with the air, only the liquid is missing */
	push = _lrg_bond_find_load (self->bond, m + 12, normal, up, h->width, h->height, 0.5 * h->depth + 0.3, forces, at);
	if (fabs (push) < 0.1)
		return;
	for (k = 0; k < 3; k++)
		force[k] = (gfloat) push * normal[k];
	(void) lrg_dynamics_world_apply_force_at_point (lrg_rigid_body_component_get_physics (body), lrg_rigid_body_component_get_body_id (body),
	                                                force, at, NULL);
}

static void
follow_dew (LrgBondComponent *self,
            LrgDewComponent  *d)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (d));
	gfloat       m[16];
	gfloat       before[3];
	gfloat       behind[3];
	gfloat       size;
	gdouble      dew;
	guint        k;

	if (!is_on (LRG_COMPONENT (d)))
	{
		dew_leave (d);
		return;
	}
	if (d->bond != self->bond)
	{
		dew_leave (d);
		lrg_entity3d_get_world_matrix (entity, m);
		size = sqrtf (m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
		if (!(size > 1e-6f) || !isfinite (size) || !liquid_is_finite3 (m + 12))
			return;
		for (k = 0; k < 3; k++)
		{
			before[k] = m[12u + k] + m[8u + k] / size * d->depth;
			behind[k] = m[12u + k] - m[8u + k] / size * d->depth;
		}
		d->id = lrg_bond_add_pane (self->bond, before, behind, d->area, d->conductance, d->capacity);
		if (d->id == 0)
			return;
		g_set_weak_pointer (&d->bond, self->bond);
	}
	(void) lrg_bond_get_pane (self->bond, d->id, &dew, NULL);
	d->fog = (gfloat) (1.0 - exp (-2.5 * dew / WHITE));
}

/* The look of a mesh, whichever kind of material it has. */
static void
read_look (LrgMeshRendererComponent *mesh,
           gfloat                   *color,
           gfloat                   *out_roughness)
{
	GObject *material = lrg_mesh_renderer_component_get_material (mesh);

	if (LRG_IS_MATERIAL (material))
	{
		lrg_material_get_base_color (LRG_MATERIAL (material), color);
		*out_roughness = lrg_material_get_roughness (LRG_MATERIAL (material));
	}
	else if (LRG_IS_MATERIAL3D (material))
	{
		lrg_material3d_get_color (LRG_MATERIAL3D (material), &color[0], &color[1], &color[2], &color[3]);
		*out_roughness = lrg_material3d_get_roughness (LRG_MATERIAL3D (material));
	}
	else
		g_object_get (mesh, "color-r", &color[0], "color-g", &color[1], "color-b", &color[2], "color-a", &color[3], "roughness",
		              out_roughness, NULL);
}

static void
write_look (LrgMeshRendererComponent *mesh,
            const gfloat             *color,
            gfloat                    roughness)
{
	GObject *material = lrg_mesh_renderer_component_get_material (mesh);

	if (LRG_IS_MATERIAL (material))
	{
		lrg_material_set_base_color (LRG_MATERIAL (material), color[0], color[1], color[2], color[3]);
		lrg_material_set_roughness (LRG_MATERIAL (material), roughness);
	}
	else if (LRG_IS_MATERIAL3D (material))
	{
		lrg_material3d_set_color (LRG_MATERIAL3D (material), color[0], color[1], color[2], color[3]);
		lrg_material3d_set_roughness (LRG_MATERIAL3D (material), roughness);
	}
	else
		g_object_set (mesh, "color-r", color[0], "color-g", color[1], "color-b", color[2], "color-a", color[3], "roughness", roughness, NULL);
}

/* Dew scatters: white, rough, and little is seen through it. */
static void
show_dew (LrgDewComponent *d)
{
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (d));
	LrgMeshRendererComponent *mesh = entity != NULL ? (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)
	                                                : NULL;
	gfloat                    c[4];
	guint                     k;

	if (!d->show || mesh == NULL)
		return;
	if (!d->has_look)
	{
		if (d->fog <= 0.0f)
			return;
		read_look (mesh, d->color, &d->roughness);
		d->has_look = TRUE;
	}
	if (fabsf (d->fog - d->shown) < 0.002f)
		return;
	d->shown = d->fog;
	for (k = 0; k < 3; k++)
		c[k] = d->color[k] + d->fog * (0.88f - d->color[k]);
	c[3] = d->color[3] + d->fog * (MAX (0.92f, d->color[3]) - d->color[3]);
	write_look (mesh, c, d->roughness + d->fog * (0.9f - d->roughness));
}

static void
pour_source (LrgBondComponent       *self,
             LrgBondSourceComponent *s,
             gfloat                  dt)
{
	GEnumClass *klass;
	GEnumValue *value;
	gfloat      at[3];
	gdouble     kg = 1e-3 * s->rate * dt;
	gint        liquid;

	if (!is_on (LRG_COMPONENT (s)))
		return;
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (s)), at);
	if (!liquid_is_finite3 (at))
		return;
	if (!s->begun)
	{
		/* what a saved game has of it is there already */
		if (self->saved == NULL)
			kg += s->mass;
		s->begun = TRUE;
		s->waits = 0.0f;
	}
	if (kg > 0.0 && s->what != NULL)
	{
		klass = g_type_class_ref (LRG_TYPE_AIR_SPECIES);
		value = g_enum_get_value_by_nick (klass, s->what);
		if (strcmp (s->what, "air") == 0)
		{
			lrg_bond_release (self->bond, at, LRG_AIR_NITROGEN, 0.768 * kg, s->temperature, s->bubble);
			lrg_bond_release (self->bond, at, LRG_AIR_OXYGEN, 0.232 * kg, s->temperature, s->bubble);
		}
		else if (value != NULL)
			lrg_bond_release (self->bond, at, (LrgAirSpecies) value->value, kg, s->temperature, s->bubble);
		else if ((liquid = lrg_bond_find_liquid (self->bond, s->what)) >= 0)
			lrg_bond_pour (self->bond, at, (guint) liquid, kg, s->temperature);
		else if (!s->told)
		{
			s->told = TRUE;
			g_warning ("LrgBondSourceComponent: \"%s\" is no gas and no liquid", s->what);
		}
		g_type_class_unref (klass);
	}
	if (s->lit && (s->waits -= dt) <= 0.0f)
	{
		gfloat over[3] = { at[0], at[1] + 0.1f, at[2] };

		s->waits = 0.5f;
		(void) lrg_bond_ignite (self->bond, over, 0.5);
	}
}

/* ----- Sound ----- */

static void
stop_sounds (LrgBondComponent *self)
{
	guint i;

	for (i = 0; i < VOICES; i++)
	{
		if (self->plays_in != NULL && self->voices[i].id != 0)
			lrg_air_sound_stop (self->plays_in, self->voices[i].id);
		g_clear_object (&self->voices[i].sound);
		self->voices[i].id = 0;
	}
	g_clear_object (&self->plays_in);
}

static gfloat
apart (const gfloat *a,
       const gfloat *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* Each bubble that comes to the surface rings; and gas that rushes out of a pipe
 * hisses. */
static void
hear (LrgBondComponent *self,
      LrgWorld3D       *world,
      GPtrArray        *pipes,
      gfloat            dt)
{
	LrgAirSoundComponent *listens = self->sounds ? lrg_air_sound_component_find (world) : NULL;
	LrgAirSound          *system = listens != NULL ? lrg_air_sound_component_get_sound (listens) : NULL;
	guint                 i;
	guint                 k;

	if (system != self->plays_in)
	{
		stop_sounds (self);
		for (i = 0; i < pipes->len; i++)
		{
			LrgPipeComponent *p = g_ptr_array_index (pipes, i);

			g_clear_object (&p->hiss);
			p->plays = 0;
		}
		if (system != NULL)
			self->plays_in = g_object_ref (system);
	}
	if (system == NULL)
		return;
	for (k = 0; k < VOICES; k++)
		self->voices[k].quiet += dt;
	for (i = 0; i < self->bond->bursts->len; i++)
	{
		const BondBurst *b = &g_array_index (self->bond->bursts, BondBurst, i);
		Voice           *voice = NULL;
		const gdouble    each = G_PI / 6.0 * pow (b->diameter, 3.0);
		guint            n = (guint) CLAMP (b->volume / MAX (each, 1e-15), 1.0, 12.0);
		guint            j;

		for (k = 0; k < VOICES && voice == NULL; k++)
			if (self->voices[k].sound != NULL && apart (self->voices[k].at, b->at) < APART)
				voice = &self->voices[k];
		for (k = 0; k < VOICES && voice == NULL; k++)
			if (self->voices[k].sound == NULL || self->voices[k].quiet > 1.0f || !lrg_air_sound_is_playing (system, self->voices[k].id))
			{
				voice = &self->voices[k];
				if (voice->sound != NULL)
					lrg_air_sound_stop (system, voice->id);
				g_clear_object (&voice->sound);
				memcpy (voice->at, b->at, sizeof voice->at);
				voice->sound = lrg_liquid_sound_new (self->bond->liquids[0].liquid, LRG_AIR_PULSE_RATE, 301u + self->count++);
				voice->id = lrg_air_sound_play_source (system, LRG_AUDIO_SOURCE (voice->sound), ONE_PASCAL, voice->at);
				if (voice->id == 0)
				{
					g_clear_object (&voice->sound);
					voice = NULL;
				}
			}
		if (voice == NULL)
			continue;
		voice->quiet = 0.0f;
		/* a cloud comes up over the tenth of a second it was let out in */
		for (j = 0; j < n; j++)
			(void) lrg_liquid_sound_add_bubble (voice->sound, (gfloat) (0.5 * b->diameter), 0.02f, 0.1f * (gfloat) j / (gfloat) n);
	}
	for (i = 0; i < pipes->len; i++)
	{
		LrgPipeComponent *p = g_ptr_array_index (pipes, i);
		LrgBondFlow       flow;
		gdouble           speed = 0.0;
		const gfloat      area = 0.25f * (gfloat) G_PI * p->diameter * p->diameter;
		gfloat            m[16];
		gfloat            at[3];

		if (p->bond != NULL && lrg_bond_get_flow (self->bond, p->id, &flow) && fabs (flow.gas) > 0.0)
			speed = MIN (fabs (flow.gas) / (1.2 * area), 340.0);
		if (speed > 3.0 && p->hiss == NULL)
		{
			lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (p)), m);
			for (k = 0; k < 3; k++)
				at[k] = flow.gas > 0.0 ? m[12u + k] + m[k] * p->way[0] + m[4u + k] * p->way[1] + m[8u + k] * p->way[2] : m[12u + k];
			p->hiss = _lrg_air_draught_new (977u + self->count++);
			p->plays = lrg_air_sound_play_source (system, LRG_AUDIO_SOURCE (p->hiss), ONE_PASCAL, at);
			if (p->plays == 0)
				g_clear_object (&p->hiss);
		}
		if (p->hiss != NULL)
			_lrg_air_draught_set (p->hiss, speed > 3.0 ? speed : 0.0, area);
	}
}

/* Bodies of the level float in vessels as they do in floods. */
static void
join_bodies (LrgBondComponent *self,
             LrgWorld3D       *world,
             gboolean          any)
{
	LrgDynamicsWorld *physics = world != NULL && any && self->push ? lrg_world3d_get_physics (world) : NULL;

	if (self->floats != NULL && self->floats->physics != physics)
	{
		lrg_buoyancy_remove_field (self->floats->buoyancy, lrg_bond_get_vessels (self->bond));
		g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
	}
	if (self->floats != NULL || physics == NULL)
		return;
	self->floats = _lrg_liquid_floating_join (physics);
	lrg_buoyancy_add_field (self->floats->buoyancy, lrg_bond_get_vessels (self->bond));
}

/* The air and the liquid of @world have nobody that joins them any more, unless another
 * one is there. */
static void
part_level (LrgBondComponent *self,
            LrgWorld3D       *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_BOND_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
		if (g_ptr_array_index (all, i) != (gpointer) self && is_on (g_ptr_array_index (all, i)))
			return;
	_lrg_air_share_set_bonded (world, FALSE);
}

/* Lets go of the level: air and liquid go their own ways again. */
static void
let_go (LrgBondComponent *self)
{
	stop_sounds (self);
	join_bodies (self, NULL, FALSE);
	lrg_bond_set_air (self->bond, NULL);
	lrg_bond_set_flow (self->bond, NULL, NULL);
	if (self->home != NULL)
		part_level (self, self->home);
	g_clear_weak_pointer (&self->home);
	g_weak_ref_set (&self->air, NULL);
	self->wait = 0;
}

/* From now on it is this one that joins them, and only one can. */
static void
take_level (LrgBondComponent *self,
            LrgWorld3D       *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_BOND_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
		if (g_ptr_array_index (all, i) != (gpointer) self && LRG_BOND_COMPONENT (g_ptr_array_index (all, i))->home != NULL)
			let_go (g_ptr_array_index (all, i));
	g_set_weak_pointer (&self->home, world);
	_lrg_air_share_set_bonded (world, TRUE);
}

/* ----- The step ----- */

static void
lrg_bond_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgBondComponent    *self = LRG_BOND_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	g_autoptr(GPtrArray) vessels = NULL;
	g_autoptr(GPtrArray) pipes = NULL;
	g_autoptr(GPtrArray) hatches = NULL;
	g_autoptr(GPtrArray) dews = NULL;
	g_autoptr(GPtrArray) sources = NULL;
	g_autoptr(GObject)   air = NULL;
	g_autoptr(AirNames)  names = NULL;
	g_autoptr(GPtrArray) lids = NULL;
	const gchar         *rest = NULL;
	gboolean             forces = FALSE;
	guint                i;

	if (world == NULL || !is_on (component) || lrg_bond_component_find (world) != self)
		return;
	if (self->home != world)
		take_level (self, world);
	join_level (self, world);
	if (self->saved != NULL)
	{
		names = _lrg_air_names_new (world);
		lids = g_ptr_array_new_with_free_func (lids_free);
		rest = read_lids (self->saved, lids);
		if (rest != NULL && !_lrg_bond_is_save (self->bond, rest))
			rest = NULL;
		if (rest != NULL)
			load_lids (world, lids, names);
	}
	vessels = lrg_world3d_get_components_of_type (world, LRG_TYPE_VESSEL_COMPONENT);
	pipes = lrg_world3d_get_components_of_type (world, LRG_TYPE_PIPE_COMPONENT);
	hatches = lrg_world3d_get_components_of_type (world, LRG_TYPE_HATCH_COMPONENT);
	dews = lrg_world3d_get_components_of_type (world, LRG_TYPE_DEW_COMPONENT);
	sources = lrg_world3d_get_components_of_type (world, LRG_TYPE_BOND_SOURCE_COMPONENT);
	air = g_weak_ref_get (&self->air);
	if (air != NULL)
		g_object_get (air, "push-bodies", &forces, NULL);
	for (i = 0; i < vessels->len; i++)
		follow_vessel (self, g_ptr_array_index (vessels, i));
	join_bodies (self, world, vessels->len > 0);
	for (i = 0; i < pipes->len; i++)
		follow_pipe (self, g_ptr_array_index (pipes, i), world);
	for (i = 0; i < dews->len; i++)
		follow_dew (self, g_ptr_array_index (dews, i));
	for (i = 0; i < sources->len; i++)
		pour_source (self, g_ptr_array_index (sources, i), step);
	if (self->saved != NULL)
	{
		g_auto(GStrv) unfit = NULL;

		name_parts (self, world, names);
		if (rest == NULL || !lrg_bond_load (self->bond, rest, &unfit))
			g_warning ("LrgBondComponent: what a saved game has of vessels and pipes is damaged; they stay as they are");
		else
			tell_parts (self, vessels, pipes);
		if (unfit != NULL)
		{
			g_autofree gchar *list = g_strjoinv (", ", unfit);

			g_warning ("LrgBondComponent: not in both the saved game and this level, and left as it was: %s", list);
		}
		g_clear_pointer (&self->saved, g_free);
	}
	lrg_bond_step (self->bond, step);
	if (self->push)
		for (i = 0; i < vessels->len; i++)
			carry_vessel (self, g_ptr_array_index (vessels, i), step);
	for (i = 0; i < hatches->len; i++)
		press_hatch (self, g_ptr_array_index (hatches, i), forces);
	hear (self, world, pipes, step);
}

static void
show_level (LrgBondComponent   *self,
            LrgWorld3D         *world,
            LrgVesselComponent *v)
{
	LrgEntity3D  *entity = v->shows != NULL && *v->shows != '\0' ? lrg_world3d_find_by_name (world, v->shows) : NULL;
	LrgBondVessel state;
	gfloat        at[3];
	gfloat        scale[3];
	gfloat        high;

	if (entity == NULL || v->bond != self->bond || !lrg_bond_get_vessel (self->bond, v->id, &state))
		return;
	high = (gfloat) (state.surface - state.position[1]);
	lrg_entity3d_set_active (entity, high > 1e-4f);
	if (high <= 1e-4f)
		return;
	memcpy (at, state.position, sizeof at);
	at[1] += 0.5f * high;
	lrg_entity3d_get_scale (entity, scale);
	scale[1] = high;
	lrg_entity3d_set_scale (entity, scale);
	lrg_entity3d_set_world_position (entity, at);
}

static void
show_slick (LrgBondComponent       *self,
            LrgWorld3D             *world,
            LrgBondSourceComponent *s)
{
	LrgEntity3D        *disc = s->shows != NULL && *s->shows != '\0' ? lrg_world3d_find_by_name (world, s->shows) : NULL;
	LrgEntity3D        *flames = s->flames != NULL && *s->flames != '\0' ? lrg_world3d_find_by_name (world, s->flames) : NULL;
	const LrgBondSlick *near = NULL;
	GArray             *all;
	gfloat              at[3];
	gfloat              best = 5.0f;
	guint               i;

	if ((disc == NULL && flames == NULL) || lrg_component_get_entity (LRG_COMPONENT (s)) == NULL)
		return;
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (s)), at);
	all = lrg_bond_get_slicks (self->bond);
	for (i = 0; i < all->len; i++)
	{
		const LrgBondSlick *one = &g_array_index (all, LrgBondSlick, i);

		if (g_strcmp0 (lrg_bond_get_liquid_name (self->bond, one->liquid), s->what) == 0 && apart (one->position, at) < best)
		{
			best = apart (one->position, at);
			near = one;
		}
	}
	if (disc != NULL)
	{
		lrg_entity3d_set_active (disc, near != NULL);
		if (near != NULL)
		{
			const gfloat place[3] = { near->position[0], near->position[1] + 0.02f, near->position[2] };
			gfloat       scale[3];

			lrg_entity3d_get_scale (disc, scale);
			scale[0] = scale[2] = (gfloat) (2.0 * near->radius);
			lrg_entity3d_set_scale (disc, scale);
			lrg_entity3d_set_world_position (disc, place);
		}
	}
	if (flames != NULL)
	{
		lrg_entity3d_set_active (flames, near != NULL && near->fire > 0.0);
		if (near != NULL)
			lrg_entity3d_set_world_position (flames, near->position);
	}
}

/* The liquid that is seen in vessels: its surface, and the body under it. */
static void
shape_vessels (LrgBondComponent *self,
               LrgWorld3D       *world,
               GPtrArray        *vessels)
{
	g_autoptr(GPtrArray) liquids = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	g_autoptr(GArray)    corners = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    faces = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)    body = g_array_new (FALSE, FALSE, sizeof (gfloat));
	gfloat               holes[LRG_WATER_SURFACE_MAX_HOLES][5];
	guint                n_holes = 0;
	guint                loose = 0;
	guint                i;
	guint                k;

	/* bells last: the surface in them is not the top of a body of their own */
	for (i = 0; i < 2u * vessels->len; i++)
	{
		LrgVesselComponent *v = g_ptr_array_index (vessels, i % vessels->len);
		const guint         n = MAX (v->round, 3u);
		LrgBondVessel       state;
		const guint32       first = corners->len / 3;
		gfloat              radius;
		gfloat              top;

		if (i == vessels->len)
			loose = faces->len;
		if (v->open_bottom != (i >= vessels->len))
			continue;
		if (v->round == 0 || v->bond != self->bond || !lrg_bond_get_vessel (self->bond, v->id, &state))
			continue;
		/* a body of that many sides has the area of the vessel */
		radius = (gfloat) sqrt (2.0 * state.area / (n * sin (2.0 * G_PI / n)));
		top = (gfloat) state.surface;
		if (v->open_bottom)
		{
			LrgLiquidFlow  *flow = self->bond->flow;
			LrgLiquidSample around;

			/* the water in a bell is that around it, and its air is a hole in that */
			if (flow == NULL || !lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), state.position, &around)
			    || around.surface <= state.position[1])
				continue;
			if (n_holes < LRG_WATER_SURFACE_MAX_HOLES && around.surface > top)
			{
				holes[n_holes][0] = state.position[0];
				holes[n_holes][1] = state.position[2];
				holes[n_holes][2] = (gfloat) sqrt (state.area / G_PI);
				holes[n_holes][3] = top;
				holes[n_holes][4] = MIN (around.surface, state.position[1] + (gfloat) state.height);
				n_holes++;
			}
		}
		else if (state.surface - state.position[1] < 1e-4)
			continue;
		for (k = 0; k < n; k++)
		{
			const gfloat  turn = 2.0f * (gfloat) G_PI * ((gfloat) k + 0.5f) / (gfloat) n;
			const gfloat  next = 2.0f * (gfloat) G_PI * ((gfloat) k + 1.5f) / (gfloat) n;
			const gfloat  low = state.position[1] + 0.002f;
			const gfloat  a[3] = { state.position[0] + radius * sinf (turn), top, state.position[2] + radius * cosf (turn) };
			const gfloat  b[3] = { state.position[0] + radius * sinf (next), top, state.position[2] + radius * cosf (next) };
			const gfloat  c[3] = { b[0], low, b[2] };
			const gfloat  d[3] = { a[0], low, a[2] };
			const gfloat  down[3] = { state.position[0], low, state.position[2] };
			const guint32 face[3] = { first, first + k, first + k + 1u };

			g_array_append_vals (corners, a, 3);
			if (k > 0 && k + 1u < n)
				g_array_append_vals (faces, face, 3);
			if (v->open_bottom)
				continue;
			g_array_append_vals (body, down, 3);
			g_array_append_vals (body, c, 3);
			g_array_append_vals (body, d, 3);
			g_array_append_vals (body, a, 3);
			g_array_append_vals (body, d, 3);
			g_array_append_vals (body, c, 3);
			g_array_append_vals (body, a, 3);
			g_array_append_vals (body, c, 3);
			g_array_append_vals (body, b, 3);
		}
	}
	for (i = 0; i < liquids->len; i++)
		lrg_water_surface_set_holes (lrg_liquid_component_get_surface (g_ptr_array_index (liquids, i)), (const gfloat *) holes, n_holes);
	if (corners->len == 0 && self->look == NULL)
		return;
	if (self->look == NULL)
	{
		self->look = lrg_water_surface_new ();
		lrg_liquid_setup_surface (self->bond->liquids[0].liquid, self->look);
		lrg_water_surface_set_ripples (self->look, 0.02f, 0.8f, 0.05f);
	}
	_lrg_water_surface_set_loose (self->look, loose);
	lrg_water_surface_set_moving_mesh (self->look, (const gfloat *) (gpointer) corners->data, corners->len, NULL, NULL,
	                                   (const guint32 *) (gpointer) faces->data, faces->len);
	lrg_water_surface_set_body (self->look, (const gfloat *) (gpointer) body->data, body->len);
}

static void
lrg_bond_component_collect_render (LrgComponent  *component,
                                   LrgRenderList *list)
{
	LrgBondComponent *self = LRG_BOND_COMPONENT (component);
	LrgEntity3D      *entity = lrg_component_get_entity (component);

	if (entity != NULL && self->look != NULL)
		_lrg_liquid_collect_surface (component, entity, self->look, (gfloat) self->time, list);
}

static void
lrg_bond_component_update (LrgComponent *component,
                           gfloat        delta)
{
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	g_autoptr(GPtrArray) dews = NULL;
	g_autoptr(GPtrArray) vessels = NULL;
	g_autoptr(GPtrArray) sources = NULL;
	guint                i;

	if (delta > 0.0f)
		LRG_BOND_COMPONENT (component)->time += delta;
	if (world == NULL || lrg_bond_component_find (world) != LRG_BOND_COMPONENT (component))
		return;
	dews = lrg_world3d_get_components_of_type (world, LRG_TYPE_DEW_COMPONENT);
	for (i = 0; i < dews->len; i++)
		show_dew (g_ptr_array_index (dews, i));
	vessels = lrg_world3d_get_components_of_type (world, LRG_TYPE_VESSEL_COMPONENT);
	for (i = 0; i < vessels->len; i++)
		show_level (LRG_BOND_COMPONENT (component), world, g_ptr_array_index (vessels, i));
	shape_vessels (LRG_BOND_COMPONENT (component), world, vessels);
	sources = lrg_world3d_get_components_of_type (world, LRG_TYPE_BOND_SOURCE_COMPONENT);
	for (i = 0; i < sources->len; i++)
		show_slick (LRG_BOND_COMPONENT (component), world, g_ptr_array_index (sources, i));
}

static void
on_enabled (LrgBondComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		let_go (self);
}

/* Before the air of the level is made. */
static void
lrg_bond_component_world_entered (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	if (lrg_component_get_enabled (component))
		_lrg_air_share_set_bonded (world, TRUE);
}

static void
lrg_bond_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	let_go (LRG_BOND_COMPONENT (component));
	part_level (LRG_BOND_COMPONENT (component), world);
}

static void
lrg_bond_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgBondComponent *self = LRG_BOND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_PUSH_BODIES: g_value_set_boolean (value, self->push); break;
	case PROP_SOUNDS: g_value_set_boolean (value, self->sounds); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bond_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgBondComponent *self = LRG_BOND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_PUSH_BODIES: self->push = g_value_get_boolean (value); break;
	case PROP_SOUNDS: self->sounds = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bond_component_dispose (GObject *object)
{
	LrgBondComponent *self = LRG_BOND_COMPONENT (object);

	if (self->bond != NULL)
		let_go (self);
	g_clear_object (&self->bond);
	g_clear_object (&self->look);
	g_clear_pointer (&self->basins, g_hash_table_unref);
	G_OBJECT_CLASS (lrg_bond_component_parent_class)->dispose (object);
}

static void
lrg_bond_component_finalize (GObject *object)
{
	LrgBondComponent *self = LRG_BOND_COMPONENT (object);

	g_weak_ref_clear (&self->air);
	g_free (self->save_id);
	g_free (self->saved);
	G_OBJECT_CLASS (lrg_bond_component_parent_class)->finalize (object);
}

static void
lrg_bond_component_class_init (LrgBondComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_bond_component_dispose;
	object_class->finalize = lrg_bond_component_finalize;
	object_class->get_property = lrg_bond_component_get_property;
	object_class->set_property = lrg_bond_component_set_property;
	component_class->fixed_update = lrg_bond_component_fixed_update;
	component_class->update = lrg_bond_component_update;
	component_class->collect_render = lrg_bond_component_collect_render;
	component_class->world_entered = lrg_bond_component_world_entered;
	component_class->world_exited = lrg_bond_component_world_exited;

	/**
	 * LrgBondComponent:push-bodies:
	 *
	 * Whether liquid presses on hatches, and vessels carry their bodies.
	 *
	 * Since: 0.36
	 */
	props[PROP_PUSH_BODIES] = g_param_spec_boolean ("push-bodies", NULL, "Presses on hatches and vessels", TRUE, rw);

	/**
	 * LrgBondComponent:sounds:
	 *
	 * Whether bubbles that burst and gas that rushes out of pipes are heard, in a
	 * level with an #LrgAirSoundComponent.
	 *
	 * Since: 0.36
	 */
	props[PROP_SOUNDS] = g_param_spec_boolean ("sounds", NULL, "Bubbles and leaks are heard", TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_bond_component_init (LrgBondComponent *self)
{
	self->bond = lrg_bond_new ();
	self->push = self->sounds = TRUE;
	g_weak_ref_init (&self->air, NULL);
	self->basins = g_hash_table_new_full (NULL, NULL, NULL, g_object_unref);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgBondComponent *
lrg_bond_component_new (void)
{
	return g_object_new (LRG_TYPE_BOND_COMPONENT, NULL);
}

/* ----- Saving ----- */

/* What was set since the last step would only get to the bond in the next.  Pumps and
 * heaters are saved as they are at full power: what they get says the circuit, and the
 * next step puts that in again. */
static void
catch_up (LrgBondComponent *self,
          GPtrArray        *vessels,
          GPtrArray        *pipes)
{
	guint i;
	guint k;

	for (i = 0; i < vessels->len; i++)
	{
		LrgVesselComponent *v = g_ptr_array_index (vessels, i);

		if (v->bond != self->bond)
			continue;
		lrg_bond_set_heat (self->bond, v->id, v->watts, v->wall);
		open_vessel (v, self->bond, 0, v->open_top);
		open_vessel (v, self->bond, 1, v->open_bottom);
	}
	for (i = 0; i < pipes->len; i++)
	{
		LrgPipeComponent *p = g_ptr_array_index (pipes, i);

		for (k = 0; k < self->bond->pipes->len && p->bond == self->bond; k++)
		{
			BondPipe *now = &g_array_index (self->bond->pipes, BondPipe, k);

			if (now->id != p->id)
				continue;
			now->w.open = p->open;
			now->w.pump_pressure = p->pump_pressure;
			now->w.pump_flow = p->pump_flow;
			if (p->speed != 1.0f)
				p->stale = TRUE;
			break;
		}
	}
}

gchar *
_lrg_bond_component_save (LrgBondComponent *self)
{
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(AirNames)  names = NULL;
	g_autoptr(GPtrArray) vessels = NULL;
	g_autoptr(GPtrArray) pipes = NULL;
	g_autofree gchar    *rest = NULL;
	GString             *out;
	guint                i;

	if (self->saved != NULL)
		return g_strdup (self->saved);
	if (world == NULL)
		return lrg_bond_save (self->bond);
	names = _lrg_air_names_new (world);
	vessels = lrg_world3d_get_components_of_type (world, LRG_TYPE_VESSEL_COMPONENT);
	pipes = lrg_world3d_get_components_of_type (world, LRG_TYPE_PIPE_COMPONENT);
	catch_up (self, vessels, pipes);
	out = g_string_new (NULL);
	for (i = 0; i < vessels->len; i++)
	{
		LrgVesselComponent *v = g_ptr_array_index (vessels, i);
		LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (v));

		if (entity == NULL)
			continue;
		g_string_append (out, "lids");
		_lrg_bond_write_word (out, lrg_entity3d_ensure_guid (entity));
		_lrg_bond_write_word (out, _lrg_air_names_get (names, entity));
		g_string_append_printf (out, " %d %d\n", v->open_top ? 1 : 0, v->open_bottom ? 1 : 0);
	}
	name_parts (self, world, names);
	rest = lrg_bond_save (self->bond);
	g_string_append (out, rest);
	return g_string_free (out, FALSE);
}

void
_lrg_bond_component_restore (LrgBondComponent *self,
                             const gchar      *text)
{
	g_free (self->saved);
	self->saved = g_strdup (text);
}

static const gchar *
lrg_bond_component_get_save_id (LrgSaveable *saveable)
{
	LrgBondComponent *self = LRG_BOND_COMPONENT (saveable);
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "bond";
	g_free (self->save_id);
	self->save_id = g_strconcat ("bond-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_bond_component_save (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	g_autofree gchar *text = _lrg_bond_component_save (LRG_BOND_COMPONENT (saveable));

	(void) error;
	lrg_save_context_write_string (context, "bond", text);
	return TRUE;
}

static gboolean
lrg_bond_component_load (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	const gchar *text = lrg_save_context_read_string (context, "bond", NULL);

	(void) error;
	if (text != NULL)
		_lrg_bond_component_restore (LRG_BOND_COMPONENT (saveable), text);
	return TRUE;
}

static void
lrg_bond_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_bond_component_get_save_id;
	iface->save = lrg_bond_component_save;
	iface->load = lrg_bond_component_load;
}
