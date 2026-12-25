/* lrg-pusher-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-pusher-component.h"
#include "lrg-handling.h"
#include "lrg-weight-settings-private.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"

struct _LrgPusherComponent
{
	LrgComponent     parent_instance;

	LrgWeightSwitch  pushes;
	gdouble          traction;
	gdouble          body_mass;
	gdouble          force;
	gdouble          reach;
	gdouble          hands;
	gboolean         braced;

	LrgWorld3D      *world;
	LrgPusher       *pusher;
	guint            body;
	gfloat           want[3];
	gboolean         wants;
	gfloat           last[3];
	gboolean         been;
};

G_DEFINE_FINAL_TYPE (LrgPusherComponent, lrg_pusher_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_PUSHES,
	PROP_TRACTION,
	PROP_BODY_MASS,
	PROP_FORCE,
	PROP_REACH,
	PROP_HANDS,
	PROP_BRACED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
let_go (LrgPusherComponent *self)
{
	if (self->pusher != NULL && self->body != LRG_PHYSICS_NO_BODY)
		lrg_pusher_release (self->pusher);
	self->body = LRG_PHYSICS_NO_BODY;
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	LrgPusherComponent *self = LRG_PUSHER_COMPONENT (client);

	(void) old_physics;
	(void) new_physics;
	let_go (self);
	g_clear_object (&self->pusher);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgPusherComponent    *self = LRG_PUSHER_COMPONENT (client);
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWeightSettings     *settings = lrg_weight_settings_get (self->world);
	LrgRigidBodyComponent *own;
	LrgDynamicsBodyKind    kind;
	LrgRayHit              hit;
	gfloat                 at[3];
	gfloat                 v[3];
	gfloat                 way[3];
	gfloat                 speed;
	gdouble                force;
	guint                  k;

	if (entity == NULL || self->pushes == LRG_WEIGHT_SWITCH_OFF || !lrg_component_get_enabled (LRG_COMPONENT (self)) ||
	    !lrg_entity3d_is_active_in_hierarchy (entity) ||
	    (self->pushes == LRG_WEIGHT_SWITCH_AS_LEVEL && !_lrg_weight_settings_get_rules (settings)->pushing))
	{
		let_go (self);
		self->been = FALSE;
		return;
	}
	lrg_entity3d_get_world_position (entity, at);
	for (k = 0; k < 3; k++)
	{
		v[k] = self->wants ? self->want[k] : self->been && dt > 0.0f ? (at[k] - self->last[k]) / dt : 0.0f;
		self->last[k] = at[k];
	}
	self->been = TRUE;
	v[1] = 0.0f;
	speed = sqrtf (v[0] * v[0] + v[2] * v[2]);
	/* one who stands does not push, one who was set elsewhere did not walk */
	if (!(speed > 0.05f) || !(speed < 20.0f))
	{
		let_go (self);
		return;
	}
	at[1] += (gfloat) self->hands;
	for (k = 0; k < 3; k++)
		way[k] = v[k] / speed * (gfloat) self->reach;
	own = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	lrg_ray_hit_reset (&hit);
	if (!lrg_dynamics_world_raycast (physics, at, way, 1.0f, G_MAXUINT32, own != NULL ? lrg_rigid_body_component_get_body_id (own) : LRG_PHYSICS_NO_BODY, &hit) ||
	    !lrg_dynamics_world_get_body_kind (physics, hit.body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC)
	{
		let_go (self);
		return;
	}
	force = self->force > 0.0 ? self->force : lrg_weight_settings_get_push_force (settings, self->traction, self->braced, self->body_mass);
	if (self->pusher == NULL)
		self->pusher = lrg_pusher_new (physics);
	self->body = hit.body;
	lrg_pusher_push (self->pusher, hit.body, hit.point, v, (gfloat) force);
}

static const LrgPhysicsClientClass pusher_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_pusher_component_world_entered (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgPusherComponent *self = LRG_PUSHER_COMPONENT (component);

	self->world = world;
	self->been = FALSE;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &pusher_client);
}

static void
lrg_pusher_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgPusherComponent *self = LRG_PUSHER_COMPONENT (component);

	let_go (self);
	g_clear_object (&self->pusher);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
}

static void
lrg_pusher_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgPusherComponent *self = LRG_PUSHER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_PUSHES:
		g_value_set_enum (value, (gint) self->pushes);
		break;
	case PROP_TRACTION:
		g_value_set_double (value, self->traction);
		break;
	case PROP_BODY_MASS:
		g_value_set_double (value, self->body_mass);
		break;
	case PROP_FORCE:
		g_value_set_double (value, self->force);
		break;
	case PROP_REACH:
		g_value_set_double (value, self->reach);
		break;
	case PROP_HANDS:
		g_value_set_double (value, self->hands);
		break;
	case PROP_BRACED:
		g_value_set_boolean (value, self->braced);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_pusher_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgPusherComponent *self = LRG_PUSHER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_PUSHES:
		self->pushes = (LrgWeightSwitch) g_value_get_enum (value);
		break;
	case PROP_TRACTION:
		self->traction = g_value_get_double (value);
		break;
	case PROP_BODY_MASS:
		self->body_mass = g_value_get_double (value);
		break;
	case PROP_FORCE:
		self->force = g_value_get_double (value);
		break;
	case PROP_REACH:
		self->reach = g_value_get_double (value);
		break;
	case PROP_HANDS:
		self->hands = g_value_get_double (value);
		break;
	case PROP_BRACED:
		self->braced = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_pusher_component_class_init (LrgPusherComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_pusher_component_get_property;
	object_class->set_property = lrg_pusher_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_pusher_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_pusher_component_world_exited;

	/**
	 * LrgPusherComponent:pushes:
	 *
	 * Whether they push at all.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSHES] = g_param_spec_enum ("pushes", NULL, "Pushes", LRG_TYPE_WEIGHT_SWITCH, LRG_WEIGHT_SWITCH_AS_LEVEL, rw);
	/**
	 * LrgPusherComponent:traction:
	 *
	 * Friction between their shoes and the floor, by which the force goes.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TRACTION] = g_param_spec_double ("traction", NULL, "Grip of the shoes", 0.0, 10.0, 0.6, rw);
	/**
	 * LrgPusherComponent:body-mass:
	 *
	 * Their mass, kg.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BODY_MASS] = g_param_spec_double ("body-mass", NULL, "Their mass (kg)", 0.0, 1e6, 75.0, rw);
	/**
	 * LrgPusherComponent:force:
	 *
	 * N they push with at most; 0 for what a person can on that floor.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FORCE] = g_param_spec_double ("force", NULL, "Force (N, 0: a person's)", 0.0, 1e9, 0.0, rw);
	/**
	 * LrgPusherComponent:reach:
	 *
	 * How far in front of them they push, m.
	 *
	 * Since: 0.36
	 */
	properties[PROP_REACH] = g_param_spec_double ("reach", NULL, "Reach (m)", 0.01, 100.0, 0.6, rw);
	/**
	 * LrgPusherComponent:hands:
	 *
	 * How high above the origin of the entity, m.
	 *
	 * Since: 0.36
	 */
	properties[PROP_HANDS] = g_param_spec_double ("hands", NULL, "Height of the hands (m)", -100.0, 100.0, 0.5, rw);
	/**
	 * LrgPusherComponent:braced:
	 *
	 * Whether they push with the shoulder, feet against something.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BRACED] = g_param_spec_boolean ("braced", NULL, "Braced", FALSE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_pusher_component_init (LrgPusherComponent *self)
{
	self->traction = 0.6;
	self->body_mass = 75.0;
	self->reach = 0.6;
	self->hands = 0.5;
	self->body = LRG_PHYSICS_NO_BODY;
}

LrgPusherComponent *
lrg_pusher_component_new (void)
{
	return g_object_new (LRG_TYPE_PUSHER_COMPONENT, NULL);
}

void
lrg_pusher_component_walk (LrgPusherComponent *self,
                           const gfloat       *velocity)
{
	g_return_if_fail (LRG_IS_PUSHER_COMPONENT (self));
	self->wants = velocity != NULL && isfinite (velocity[0] + velocity[1] + velocity[2]);
	if (self->wants)
		memcpy (self->want, velocity, sizeof self->want);
}

guint
lrg_pusher_component_get_body (LrgPusherComponent *self,
                               gfloat             *force)
{
	g_return_val_if_fail (LRG_IS_PUSHER_COMPONENT (self), LRG_PHYSICS_NO_BODY);
	if (force != NULL)
		*force = self->pusher != NULL && self->body != LRG_PHYSICS_NO_BODY ? lrg_pusher_get_force (self->pusher) : 0.0f;
	return self->body;
}
