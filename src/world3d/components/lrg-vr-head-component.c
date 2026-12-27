/* lrg-vr-head-component.c - an entity that is where the player's head is
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "lrg-vr-head-component.h"
#include "../lrg-entity3d.h"

struct _LrgVRHeadComponent
{
	LrgComponent  parent_instance;

	LrgVRService *service;       /* explicit; NULL for the default */
	gfloat        scale;
};

G_DEFINE_FINAL_TYPE (LrgVRHeadComponent, lrg_vr_head_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SERVICE,
	PROP_SCALE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* Before the late updates, where a listener on the same entity looks where it is. */
static void
lrg_vr_head_component_update (LrgComponent *component,
                              gfloat        delta)
{
	LrgVRHeadComponent *self = LRG_VR_HEAD_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgVRService       *service = self->service != NULL ? self->service : lrg_vr_service_get_default ();
	gfloat              pose[16] = { 0.0f };
	guint               i;

	(void) delta;
	if (entity == NULL || service == NULL || !lrg_vr_service_is_hmd_present (service))
		return;
	lrg_vr_service_get_hmd_pose (service, pose);
	for (i = 0; i < 16; i++)
		if (!isfinite (pose[i]))
			return;
	/* a service that has not seen the headset yet may have no pose at all */
	if (pose[15] == 0.0f)
		return;
	for (i = 12; i < 15; i++)
		pose[i] *= self->scale;
	lrg_entity3d_set_local_matrix (entity, pose);
}

static void
lrg_vr_head_component_dispose (GObject *object)
{
	g_clear_object (&LRG_VR_HEAD_COMPONENT (object)->service);
	G_OBJECT_CLASS (lrg_vr_head_component_parent_class)->dispose (object);
}

static void
lrg_vr_head_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgVRHeadComponent *self = LRG_VR_HEAD_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SERVICE: g_value_set_object (value, self->service); break;
	case PROP_SCALE:   g_value_set_float (value, self->scale); break;
	default:           G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vr_head_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgVRHeadComponent *self = LRG_VR_HEAD_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SERVICE: lrg_vr_head_component_set_service (self, g_value_get_object (value)); break;
	case PROP_SCALE:   self->scale = g_value_get_float (value); break;
	default:           G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vr_head_component_class_init (LrgVRHeadComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_vr_head_component_dispose;
	object_class->get_property = lrg_vr_head_component_get_property;
	object_class->set_property = lrg_vr_head_component_set_property;
	LRG_COMPONENT_CLASS (klass)->update = lrg_vr_head_component_update;

	/**
	 * LrgVRHeadComponent:service:
	 *
	 * The headset; %NULL for lrg_vr_service_get_default().
	 */
	properties[PROP_SERVICE] = g_param_spec_object ("service", NULL, "The headset", LRG_TYPE_VR_SERVICE,
	                                                G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	/**
	 * LrgVRHeadComponent:scale:
	 *
	 * Units of the level in a metre of the player's room: how large the player is.
	 */
	properties[PROP_SCALE] = g_param_spec_float ("scale", NULL, "Units in a metre", 0.001f, 1000.0f, 1.0f,
	                                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_vr_head_component_init (LrgVRHeadComponent *self)
{
	self->scale = 1.0f;
}

LrgVRHeadComponent *
lrg_vr_head_component_new (void)
{
	return g_object_new (LRG_TYPE_VR_HEAD_COMPONENT, NULL);
}

void
lrg_vr_head_component_set_service (LrgVRHeadComponent *self,
                                   LrgVRService       *service)
{
	g_return_if_fail (LRG_IS_VR_HEAD_COMPONENT (self));
	g_return_if_fail (service == NULL || LRG_IS_VR_SERVICE (service));

	if (g_set_object (&self->service, service))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SERVICE]);
}

LrgVRService *
lrg_vr_head_component_get_service (LrgVRHeadComponent *self)
{
	g_return_val_if_fail (LRG_IS_VR_HEAD_COMPONENT (self), NULL);
	return self->service;
}
