/* lrg-shimmer-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component-private.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-shimmer-component.h"
#include "lrg-shimmer-private.h"

struct _LrgShimmerComponent
{
	LrgComponent parent_instance;

	gfloat   kelvin;
	gfloat   radius;
	gfloat   length;
	gfloat   strength;
	GWeakRef air;
	guint    air_wait;
};

G_DEFINE_FINAL_TYPE (LrgShimmerComponent, lrg_shimmer_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_KELVIN,
	PROP_RADIUS,
	PROP_LENGTH,
	PROP_STRENGTH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
lrg_shimmer_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgShimmerComponent *self = LRG_SHIMMER_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgAirFlowComponent *air;
	LrgAirFlow          *flow;
	ShimmerColumn        column;
	gfloat               m[16];
	guint                k;

	(void) step;
	if (world == NULL || entity == NULL || !lrg_component_get_enabled (component))
		return;
	memset (&column, 0, sizeof column);
	lrg_entity3d_get_world_matrix (entity, m);
	for (k = 0; k < 3; k++)
	{
		column.at[k] = m[12u + k];
		column.along[k] = 0.5f * self->length * m[k];
	}
	column.radius = self->radius;
	column.kelvin = self->kelvin;
	column.strength = self->strength;
	air = _lrg_air_flow_component_seek (&self->air, &self->air_wait, world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow != NULL)
		lrg_air_flow_get_velocity (column.at, column.wind, flow);
	_lrg_shimmer_give (world, self, &column);
}

static void
lrg_shimmer_component_get_property (GObject    *object,
                                    guint       id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgShimmerComponent *self = LRG_SHIMMER_COMPONENT (object);

	switch (id)
	{
	case PROP_KELVIN:   g_value_set_float (value, self->kelvin); break;
	case PROP_RADIUS:   g_value_set_float (value, self->radius); break;
	case PROP_LENGTH:   g_value_set_float (value, self->length); break;
	case PROP_STRENGTH: g_value_set_float (value, self->strength); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_shimmer_component_set_property (GObject      *object,
                                    guint         id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgShimmerComponent *self = LRG_SHIMMER_COMPONENT (object);

	switch (id)
	{
	case PROP_KELVIN:   self->kelvin = g_value_get_float (value); break;
	case PROP_RADIUS:   self->radius = g_value_get_float (value); break;
	case PROP_LENGTH:   self->length = g_value_get_float (value); break;
	case PROP_STRENGTH: self->strength = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_shimmer_component_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_SHIMMER_COMPONENT (object)->air);
	G_OBJECT_CLASS (lrg_shimmer_component_parent_class)->finalize (object);
}

static void
lrg_shimmer_component_class_init (LrgShimmerComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_shimmer_component_get_property;
	object_class->set_property = lrg_shimmer_component_set_property;
	object_class->finalize = lrg_shimmer_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_shimmer_component_fixed_update;

	/**
	 * LrgShimmerComponent:kelvin:
	 *
	 * How much hotter than the air it is: 40 for metal in the sun, 300 for a stove.  Nothing is
	 * seen below 5.
	 *
	 * Since: 0.54
	 */
	properties[PROP_KELVIN] = g_param_spec_float ("kelvin", NULL, "K over the air", 0.0f, 3000.0f, 200.0f, rw);
	/**
	 * LrgShimmerComponent:radius:
	 *
	 * m, of a round one, or half as thick as a long one is.
	 *
	 * Since: 0.54
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m", 0.002f, 100.0f, 0.1f, rw);
	/**
	 * LrgShimmerComponent:length:
	 *
	 * m along the X of its entity; 0 for a round one.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "m along X", 0.0f, 1000.0f, 0.0f, rw);
	/**
	 * LrgShimmerComponent:strength:
	 *
	 * How much light is bent: 1 for as much as air does.
	 *
	 * Since: 0.54
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "1 for real air", 0.0f, 50.0f, 1.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_shimmer_component_init (LrgShimmerComponent *self)
{
	self->kelvin = 200.0f;
	self->radius = 0.1f;
	self->strength = 1.0f;
	g_weak_ref_init (&self->air, NULL);
}

LrgShimmerComponent *
lrg_shimmer_component_new (gfloat kelvin)
{
	return g_object_new (LRG_TYPE_SHIMMER_COMPONENT, "kelvin", isfinite (kelvin) ? CLAMP (kelvin, 0.0f, 3000.0f) : 0.0f, NULL);
}
