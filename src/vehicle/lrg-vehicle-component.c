/* lrg-vehicle-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Moves its entity as its LrgVehicle goes, and tells that what it weighs and carries.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-vehicle-component.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-dynamics-private.h"
#include "../substance/lrg-weight-component-private.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"

/* s over which what presses on it is taken together: longer than the shaking of what
 * stands there, shorter than loading takes */
#define SETTLES (0.1)

struct _LrgVehicleComponent
{
	LrgComponent  parent_instance;

	LrgVehicle   *vehicle;
	gdouble       mass;
	gfloat        throttle;
	gfloat        brake;
	gfloat        steering;
	gboolean      handbrake;

	gboolean      placed;
	gdouble       stands;          /* kg on it, over some time */
	gdouble       load;
	guint64       version;         /* of the entity's place after we moved it */
};

G_DEFINE_FINAL_TYPE (LrgVehicleComponent, lrg_vehicle_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_MASS,
	PROP_MAX_SPEED,
	PROP_ACCELERATION,
	PROP_BRAKING,
	PROP_MAX_STEERING,
	PROP_THROTTLE,
	PROP_BRAKE,
	PROP_STEERING,
	PROP_HANDBRAKE,
	PROP_SPEED,
	PROP_LOAD,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* what lies below it in the tree and has no body: it goes where the vehicle goes */
static gdouble
packed (LrgEntity3D *entity)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
	{
		LrgEntity3D        *child = lrg_entity3d_get_child (entity, i);
		LrgWeightComponent *weight = _lrg_weight_component_of (child);

		if (lrg_entity3d_get_component (child, LRG_TYPE_RIGID_BODY_COMPONENT) != NULL)
			continue;
		if (weight != NULL)
			sum += lrg_weight_component_get_mass (weight);
		sum += packed (child);
	}
	return sum;
}

static void
weigh (LrgVehicleComponent *self,
       LrgEntity3D         *entity,
       LrgWorld3D          *world,
       gfloat               dt)
{
	LrgWeightComponent    *weight = _lrg_weight_component_of (entity);
	LrgDynamicsWorld      *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	LrgRigidBodyComponent *body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	const guint            id = body != NULL ? lrg_rigid_body_component_get_body_id (body) : LRG_PHYSICS_NO_BODY;
	gdouble                own;
	gdouble                now = 0.0;

	if (weight == NULL)
	{
		self->load = self->stands = 0.0;
		lrg_vehicle_set_mass (self->vehicle, (gfloat) self->mass);
		lrg_vehicle_set_load (self->vehicle, 0.0f);
		return;
	}
	if (physics != NULL && id != LRG_PHYSICS_NO_BODY)
	{
		const LrgPress *press;
		gfloat          gravity[3];
		gdouble         g;

		lrg_dyn_world_get_gravity (physics, gravity);
		g = (gdouble) gravity[0] * gravity[0] + (gdouble) gravity[1] * gravity[1] + (gdouble) gravity[2] * gravity[2];
		for (press = _lrg_world3d_get_presses (world, id); press != NULL && g > 0.0; press = _lrg_world3d_next_press (world, press))
			now += (press->force[0] * gravity[0] + press->force[1] * gravity[1] + press->force[2] * gravity[2]) / g;
	}
	self->stands += (now - self->stands) * MIN (dt / SETTLES, 1.0);
	own = _lrg_weight_component_get_matter (weight);
	/* what is filled into it is no part of what its engine was made for */
	self->load = MAX (self->stands, 0.0) + packed (entity) + MAX (lrg_weight_component_get_mass (weight) - own, 0.0);
	/* a material nobody knows weighs nothing: then it is as heavy as somebody said */
	lrg_vehicle_set_mass (self->vehicle, (gfloat) (own > 0.0 && isfinite (own) ? own : self->mass));
	lrg_vehicle_set_load (self->vehicle, (gfloat) self->load);
}

static void
lrg_vehicle_component_fixed_update (LrgComponent *component,
                                    gfloat        dt)
{
	LrgVehicleComponent *self = LRG_VEHICLE_COMPONENT (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	gfloat               p[3];
	gfloat               q[4];
	gfloat               pitch;
	gfloat               yaw;
	gfloat               roll;
	gfloat               x;
	gfloat               y;
	gfloat               z;

	if (entity == NULL || !(dt > 0.0f) || !lrg_component_get_enabled (component))
		return;
	if (!self->placed || self->version != lrg_entity3d_get_world_version (entity))
	{
		/* it begins here, or somebody has put it here */
		lrg_entity3d_get_world_position (entity, p);
		lrg_entity3d_get_world_rotation (entity, q);
		lrg_vehicle_set_position (self->vehicle, p[0], p[1], p[2]);
		lrg_vehicle_set_rotation (self->vehicle, 0.0f, atan2f (2.0f * (q[0] * q[2] + q[3] * q[1]), 1.0f - 2.0f * (q[0] * q[0] + q[1] * q[1])), 0.0f);
		self->placed = TRUE;
	}
	weigh (self, entity, lrg_component_get_world3d (component), dt);
	lrg_vehicle_set_throttle (self->vehicle, self->throttle);
	lrg_vehicle_set_brake (self->vehicle, self->brake);
	lrg_vehicle_set_steering (self->vehicle, self->steering);
	lrg_vehicle_set_handbrake (self->vehicle, self->handbrake);
	/* one that stands and gets no throttle goes on standing */
	if (self->throttle == 0.0f && lrg_vehicle_get_speed (self->vehicle) < 0.05f)
	{
		if (lrg_vehicle_get_speed (self->vehicle) > 0.0f)
			lrg_vehicle_reset (self->vehicle);
		self->version = lrg_entity3d_get_world_version (entity);
		return;
	}
	lrg_vehicle_update (self->vehicle, dt);
	lrg_vehicle_get_position (self->vehicle, &x, &y, &z);
	lrg_vehicle_get_rotation (self->vehicle, &pitch, &yaw, &roll);
	p[0] = x;
	p[1] = y;
	p[2] = z;
	q[0] = q[2] = 0.0f;
	q[1] = sinf (0.5f * yaw);
	q[3] = cosf (0.5f * yaw);
	lrg_entity3d_set_world_position (entity, p);
	lrg_entity3d_set_world_rotation (entity, q);
	self->version = lrg_entity3d_get_world_version (entity);
}

static void
lrg_vehicle_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgVehicleComponent *self = LRG_VEHICLE_COMPONENT (component);

	(void) world;
	self->placed = FALSE;
	self->stands = self->load = 0.0;
	lrg_vehicle_reset (self->vehicle);
}

LrgVehicle *
lrg_vehicle_component_get_vehicle (LrgVehicleComponent *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_COMPONENT (self), NULL);
	return self->vehicle;
}

gdouble
lrg_vehicle_component_get_load (LrgVehicleComponent *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_COMPONENT (self), 0.0);
	return self->load;
}

static void
lrg_vehicle_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgVehicleComponent *self = LRG_VEHICLE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MASS:
		g_value_set_double (value, self->mass);
		break;
	case PROP_MAX_SPEED:
		g_value_set_float (value, lrg_vehicle_get_max_speed (self->vehicle));
		break;
	case PROP_ACCELERATION:
		g_value_set_float (value, lrg_vehicle_get_acceleration (self->vehicle));
		break;
	case PROP_BRAKING:
		g_value_set_float (value, lrg_vehicle_get_braking (self->vehicle));
		break;
	case PROP_MAX_STEERING:
		g_value_set_float (value, lrg_vehicle_get_max_steering_angle (self->vehicle));
		break;
	case PROP_THROTTLE:
		g_value_set_float (value, self->throttle);
		break;
	case PROP_BRAKE:
		g_value_set_float (value, self->brake);
		break;
	case PROP_STEERING:
		g_value_set_float (value, self->steering);
		break;
	case PROP_HANDBRAKE:
		g_value_set_boolean (value, self->handbrake);
		break;
	case PROP_SPEED:
		g_value_set_float (value, lrg_vehicle_get_speed (self->vehicle));
		break;
	case PROP_LOAD:
		g_value_set_double (value, self->load);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vehicle_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgVehicleComponent *self = LRG_VEHICLE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MASS:
		self->mass = g_value_get_double (value);
		break;
	case PROP_MAX_SPEED:
		lrg_vehicle_set_max_speed (self->vehicle, g_value_get_float (value));
		break;
	case PROP_ACCELERATION:
		lrg_vehicle_set_acceleration (self->vehicle, g_value_get_float (value));
		break;
	case PROP_BRAKING:
		lrg_vehicle_set_braking (self->vehicle, g_value_get_float (value));
		break;
	case PROP_MAX_STEERING:
		lrg_vehicle_set_max_steering_angle (self->vehicle, g_value_get_float (value));
		break;
	case PROP_THROTTLE:
		self->throttle = g_value_get_float (value);
		break;
	case PROP_BRAKE:
		self->brake = g_value_get_float (value);
		break;
	case PROP_STEERING:
		self->steering = g_value_get_float (value);
		break;
	case PROP_HANDBRAKE:
		self->handbrake = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vehicle_component_finalize (GObject *object)
{
	g_clear_object (&LRG_VEHICLE_COMPONENT (object)->vehicle);
	G_OBJECT_CLASS (lrg_vehicle_component_parent_class)->finalize (object);
}

static void
lrg_vehicle_component_class_init (LrgVehicleComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_vehicle_component_finalize;
	object_class->get_property = lrg_vehicle_component_get_property;
	object_class->set_property = lrg_vehicle_component_set_property;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_vehicle_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_vehicle_component_world_exited;

	/**
	 * LrgVehicleComponent:mass:
	 *
	 * Kilograms, empty.  With weight on it follows from what the vehicle is made of.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MASS] = g_param_spec_double ("mass", NULL, "Mass (kg)", 0.001, 1e9, 1200.0, rw);
	/**
	 * LrgVehicleComponent:max-speed:
	 *
	 * m/s.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MAX_SPEED] = g_param_spec_float ("max-speed", NULL, "Fastest (m/s)", 0.0f, 10000.0f, 50.0f, rw);
	/**
	 * LrgVehicleComponent:acceleration:
	 *
	 * Of the empty vehicle at full throttle, m/s2.
	 *
	 * Since: 0.38
	 */
	properties[PROP_ACCELERATION] = g_param_spec_float ("acceleration", NULL, "Speeds up, empty (m/s2)", 0.0f, 10000.0f, 15.0f, rw);
	/**
	 * LrgVehicleComponent:braking:
	 *
	 * Of the empty vehicle at full brake, m/s2.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BRAKING] = g_param_spec_float ("braking", NULL, "Slows down, empty (m/s2)", 0.0f, 10000.0f, 30.0f, rw);
	/**
	 * LrgVehicleComponent:max-steering:
	 *
	 * Radians.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MAX_STEERING] = g_param_spec_float ("max-steering", NULL, "Steers by (rad)", 0.0f, 1.5f, 0.6f, rw);
	/**
	 * LrgVehicleComponent:throttle:
	 *
	 * 0 to 1.
	 *
	 * Since: 0.38
	 */
	properties[PROP_THROTTLE] = g_param_spec_float ("throttle", NULL, "Throttle", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgVehicleComponent:brake:
	 *
	 * 0 to 1.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BRAKE] = g_param_spec_float ("brake", NULL, "Brake", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgVehicleComponent:steering:
	 *
	 * -1 to 1.
	 *
	 * Since: 0.38
	 */
	properties[PROP_STEERING] = g_param_spec_float ("steering", NULL, "Steering", -1.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgVehicleComponent:handbrake:
	 *
	 * Whether it is pulled.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HANDBRAKE] = g_param_spec_boolean ("handbrake", NULL, "Handbrake", FALSE, rw);
	/**
	 * LrgVehicleComponent:speed:
	 *
	 * m/s.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SPEED] = g_param_spec_float ("speed", NULL, "Goes at (m/s)", 0.0f, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgVehicleComponent:load:
	 *
	 * What it carries, kg.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LOAD] = g_param_spec_double ("load", NULL, "Carries (kg)", 0.0, G_MAXDOUBLE, 0.0, ro);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_vehicle_component_init (LrgVehicleComponent *self)
{
	self->vehicle = lrg_vehicle_new ();
	self->mass = lrg_vehicle_get_mass (self->vehicle);
}

LrgVehicleComponent *
lrg_vehicle_component_new (void)
{
	return g_object_new (LRG_TYPE_VEHICLE_COMPONENT, NULL);
}
