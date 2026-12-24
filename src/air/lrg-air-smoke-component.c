/* lrg-air-smoke-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSmokeComponent: a source of LrgAirSmoke that goes with its entity.
 */

#include "config.h"

#include "lrg-air-flow-component.h"
#include "lrg-air-smoke-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

struct _LrgAirSmokeComponent
{
	LrgComponent  parent_instance;

	gfloat        soot;             /* g/s */
	gfloat        watts;
	gfloat        radius;
	gfloat        speed;
	GWeakRef      air;              /* the LrgAirFlowComponent found last */
	guint         wait;             /* steps to the next look for one */
};

G_DEFINE_FINAL_TYPE (LrgAirSmokeComponent, lrg_air_smoke_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SOOT,
	PROP_WATTS,
	PROP_RADIUS,
	PROP_SPEED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* The air of the level.  Looking for it goes through all of the level, so it is
 * remembered, and with none there it looks twice a second. */
static LrgAirFlowComponent *
find_air (LrgAirSmokeComponent *self,
          LrgWorld3D           *world)
{
	g_autoptr(GObject)   known = g_weak_ref_get (&self->air);
	LrgAirFlowComponent *air = (LrgAirFlowComponent *) known;

	if (air != NULL && lrg_component_get_enabled (LRG_COMPONENT (air)) && lrg_component_get_world3d (LRG_COMPONENT (air)) == world)
		return air;                 /* its entity holds it */
	if (self->wait > 0)
	{
		self->wait--;
		return NULL;
	}
	self->wait = 30;
	air = lrg_air_flow_component_find (world);
	g_weak_ref_set (&self->air, air);
	return air;
}

/* What it gives in this step.  An entity that is switched off gives nothing
 * because it is not asked. */
static void
lrg_air_smoke_component_fixed_update (LrgComponent *component,
                                      gfloat        step)
{
	LrgAirSmokeComponent *self = LRG_AIR_SMOKE_COMPONENT (component);
	LrgWorld3D           *world = lrg_component_get_world3d (component);
	LrgAirFlowComponent  *air = world != NULL ? find_air (self, world) : NULL;
	LrgAirSmoke          *smoke = air != NULL ? lrg_air_flow_component_get_smoke (air) : NULL;
	gfloat                m[16];
	gfloat                velocity[3];
	guint                 k;

	if (smoke == NULL || !lrg_component_get_enabled (component) || lrg_component_get_entity (component) == NULL)
		return;
	lrg_entity3d_get_world_matrix (lrg_component_get_entity (component), m);
	/* along its own up */
	for (k = 0; k < 3; k++)
		velocity[k] = m[4u + k] * self->speed;
	lrg_air_smoke_puff (smoke, m + 12, self->radius, self->speed > 0.0f ? velocity : NULL, self->soot * 1e-3f * step,
	                    self->watts * step);
}

static void
lrg_air_smoke_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgAirSmokeComponent *self = LRG_AIR_SMOKE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SOOT:   g_value_set_float (value, self->soot); break;
	case PROP_WATTS:  g_value_set_float (value, self->watts); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_SPEED:  g_value_set_float (value, self->speed); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_smoke_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgAirSmokeComponent *self = LRG_AIR_SMOKE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SOOT:   self->soot = g_value_get_float (value); break;
	case PROP_WATTS:  self->watts = g_value_get_float (value); break;
	case PROP_RADIUS: self->radius = g_value_get_float (value); break;
	case PROP_SPEED:  self->speed = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_smoke_component_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_AIR_SMOKE_COMPONENT (object)->air);
	G_OBJECT_CLASS (lrg_air_smoke_component_parent_class)->finalize (object);
}

static void
lrg_air_smoke_component_class_init (LrgAirSmokeComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_smoke_component_finalize;
	object_class->get_property = lrg_air_smoke_component_get_property;
	object_class->set_property = lrg_air_smoke_component_set_property;
	component_class->fixed_update = lrg_air_smoke_component_fixed_update;

	/**
	 * LrgAirSmokeComponent:soot:
	 *
	 * Grams of soot a second: 0.01 for a cigarette, 2 for a smoke grenade or a
	 * burning armchair.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SOOT] = g_param_spec_float ("soot", NULL, "g/s", 0.0f, 10000.0f, 0.5f, flags);

	/**
	 * LrgAirSmokeComponent:watts:
	 *
	 * Heat that goes into the air.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WATTS] = g_param_spec_float ("watts", NULL, "W", 0.0f, 1e8f, 500.0f, flags);

	/**
	 * LrgAirSmokeComponent:radius:
	 *
	 * Metres.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m", 0.01f, 10.0f, 0.2f, flags);

	/**
	 * LrgAirSmokeComponent:speed:
	 *
	 * m/s that it blows with along the y of its entity, 0 to let go only.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SPEED] = g_param_spec_float ("speed", NULL, "m/s", 0.0f, 300.0f, 0.0f, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_smoke_component_init (LrgAirSmokeComponent *self)
{
	g_weak_ref_init (&self->air, NULL);
	self->soot = 0.5f;
	self->watts = 500.0f;
	self->radius = 0.2f;
}

LrgAirSmokeComponent *
lrg_air_smoke_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_SMOKE_COMPONENT, NULL);
}
