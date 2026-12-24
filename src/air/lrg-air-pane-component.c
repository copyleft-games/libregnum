/* lrg-air-pane-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirPaneComponent.
 */

#include "config.h"

#include <math.h>

#include "lrg-air-flow-component.h"
#include "lrg-air-pane-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

#define POISSON 0.22        /* glass */
#define TERMS   60u

struct _LrgAirPaneComponent
{
	LrgComponent  parent_instance;

	gfloat        size[3];
	gfloat        thickness;
	gfloat        strength;         /* MPa */
	gboolean      broken;
	gdouble       holds;            /* Pa, < 0: not worked out */
	gdouble       load;
	GWeakRef      air;              /* the LrgAirFlowComponent found last */
	guint         wait;
};

G_DEFINE_FINAL_TYPE (LrgAirPaneComponent, lrg_air_pane_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_THICKNESS,
	PROP_STRENGTH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_BROKE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* The stress in the middle of the plate across its shorter side b is
 * beta q b^2 / t^2: 6 / t^2 times the moment of Navier's series
 *   16 q / pi^4 sum of +- (n^2 + nu m^2 / r^2) / (m n (m^2 / r^2 + n^2)^2) b^2,
 * m and n odd, r the longer side against the shorter. */
gdouble
lrg_air_pane_get_strength (gdouble width,
                           gdouble height,
                           gdouble thickness,
                           gdouble strength)
{
	const gdouble b = MIN (width, height);
	gdouble       ratio;
	gdouble       sum = 0.0;
	guint         m;
	guint         n;

	g_return_val_if_fail (width > 0.0 && height > 0.0 && thickness > 0.0 && strength > 0.0, 0.0);

	/* beyond that it is a strip */
	ratio = MIN (MAX (width, height) / b, 10.0);
	for (m = 1; m < 2u * TERMS; m += 2)
		for (n = 1; n < 2u * TERMS; n += 2)
		{
			gdouble along = (gdouble) m * m / (ratio * ratio);
			gdouble all = along + (gdouble) n * n;
			gdouble sign = ((m / 2u + n / 2u) & 1u) ? -1.0 : 1.0;

			sum += sign * ((gdouble) n * n + POISSON * along) / ((gdouble) m * n * all * all);
		}
	return strength * thickness * thickness / (96.0 / pow (G_PI, 4.0) * sum * b * b);
}

static LrgAirFlowComponent *
find_air (LrgAirPaneComponent *self,
          LrgWorld3D          *world)
{
	g_autoptr(GObject)   known = g_weak_ref_get (&self->air);
	LrgAirFlowComponent *air = (LrgAirFlowComponent *) known;

	if (air != NULL && lrg_component_get_enabled (LRG_COMPONENT (air)) && lrg_component_get_world3d (LRG_COMPONENT (air)) == world)
		return air;
	/* it goes through all of the level */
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

static void
shatter (LrgAirPaneComponent *self,
         gdouble              pressure)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (self->broken)
		return;
	g_object_ref (self);
	self->broken = TRUE;
	self->load = 1.0;
	if (entity != NULL)
		lrg_entity3d_set_active (entity, FALSE);
	g_signal_emit (self, signals[SIGNAL_BROKE], 0, pressure);
	g_object_unref (self);
}

static void
lrg_air_pane_component_fixed_update (LrgComponent *component,
                                     gfloat        step)
{
	LrgAirPaneComponent *self = LRG_AIR_PANE_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgAirFlowComponent *air;
	LrgAirFlow          *flow;
	gfloat               m[16];
	gfloat               normal[3];
	gfloat               scale[3];
	gdouble              drop;
	guint                thin = 0;
	guint                k;

	if (self->broken || world == NULL || entity == NULL || !lrg_component_get_enabled (component))
		return;
	air = find_air (self, world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow == NULL)
		return;
	lrg_entity3d_get_world_matrix (entity, m);
	for (k = 0; k < 3; k++)
	{
		scale[k] = sqrtf (m[4u * k] * m[4u * k] + m[4u * k + 1u] * m[4u * k + 1u] + m[4u * k + 2u] * m[4u * k + 2u]);
		if (self->size[k] * scale[k] < self->size[thin] * scale[thin])
			thin = k;
	}
	if (scale[thin] <= 0.0f)
		return;
	if (self->holds < 0.0)
		self->holds = lrg_air_pane_get_strength (self->size[(thin + 1u) % 3u] * MAX (scale[(thin + 1u) % 3u], 1e-3f),
		                                         self->size[(thin + 2u) % 3u] * MAX (scale[(thin + 2u) % 3u], 1e-3f),
		                                         self->thickness, 1e6 * self->strength);
	for (k = 0; k < 3; k++)
		normal[k] = m[4u * thin + k] / scale[thin];
	if (!lrg_air_flow_get_pressure_drop (flow, m + 12, normal, 0.5f * self->size[thin] * scale[thin], &drop))
	{
		self->load = 0.0;
		return;
	}
	self->load = fabs (drop) / self->holds;
	if (self->load >= 1.0)
		shatter (self, drop);
}

static void
lrg_air_pane_component_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_AIR_PANE_COMPONENT (object)->air);
	G_OBJECT_CLASS (lrg_air_pane_component_parent_class)->finalize (object);
}

static void
lrg_air_pane_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgAirPaneComponent *self = LRG_AIR_PANE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:    g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y:    g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z:    g_value_set_float (value, self->size[2]); break;
	case PROP_THICKNESS: g_value_set_float (value, self->thickness); break;
	case PROP_STRENGTH:  g_value_set_float (value, self->strength); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_pane_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgAirPaneComponent *self = LRG_AIR_PANE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:    self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Y:    self->size[1] = g_value_get_float (value); break;
	case PROP_SIZE_Z:    self->size[2] = g_value_get_float (value); break;
	case PROP_THICKNESS: self->thickness = g_value_get_float (value); break;
	case PROP_STRENGTH:  self->strength = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	self->holds = -1.0;
}

static void
lrg_air_pane_component_class_init (LrgAirPaneComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_pane_component_finalize;
	object_class->get_property = lrg_air_pane_component_get_property;
	object_class->set_property = lrg_air_pane_component_set_property;
	component_class->fixed_update = lrg_air_pane_component_fixed_update;

	/**
	 * LrgAirPaneComponent:size-x:
	 *
	 * Metres along x of its entity.  The smallest of the three is the way
	 * through the pane.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "m along x", 0.001f, 100.0f, 1.0f, flags);

	/**
	 * LrgAirPaneComponent:size-y:
	 *
	 * Metres along y.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "m along y", 0.001f, 100.0f, 1.0f, flags);

	/**
	 * LrgAirPaneComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "m along z", 0.001f, 100.0f, 0.01f, flags);

	/**
	 * LrgAirPaneComponent:thickness:
	 *
	 * Of the glass, in metres.  The pane may be drawn thicker than that.
	 *
	 * Since: 0.34
	 */
	properties[PROP_THICKNESS] = g_param_spec_float ("thickness", NULL, "m of glass", 0.0001f, 1.0f, 0.004f, flags);

	/**
	 * LrgAirPaneComponent:strength:
	 *
	 * The bending stress it holds, in MPa: 45 for new float glass (EN 572-1),
	 * 15 to 25 for old and scratched panes, 120 for toughened ones (EN 12150).
	 *
	 * Since: 0.34
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "MPa", 0.01f, 10000.0f, 45.0f, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgAirPaneComponent::broke:
	 * @self: the pane
	 * @pressure: Pa that pressed on it, along the axis of its entity that goes
	 *   through it (below 0: against it); 0 for lrg_air_pane_component_break()
	 *
	 * It broke.  Its entity is switched off already: this is the time for
	 * shards and a sound.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_BROKE] = g_signal_new ("broke", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                      G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
lrg_air_pane_component_init (LrgAirPaneComponent *self)
{
	g_weak_ref_init (&self->air, NULL);
	self->size[0] = self->size[1] = 1.0f;
	self->size[2] = 0.01f;
	self->thickness = 0.004f;
	self->strength = 45.0f;
	self->holds = -1.0;
}

LrgAirPaneComponent *
lrg_air_pane_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_PANE_COMPONENT, NULL);
}

gdouble
lrg_air_pane_component_get_load (LrgAirPaneComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_PANE_COMPONENT (self), 0.0);
	return self->load;
}

void
lrg_air_pane_component_break (LrgAirPaneComponent *self)
{
	g_return_if_fail (LRG_IS_AIR_PANE_COMPONENT (self));
	shatter (self, 0.0);
}
