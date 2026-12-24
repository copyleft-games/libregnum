/* lrg-vessel-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVesselComponent.  LrgBuoyancy carries the outside of it and slows it down;
 * here is what it weighs, where, and what drives and steers it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-net-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "lrg-hull-component-private.h"
#include "lrg-vessel-component.h"

#define RADIAN    ((gdouble) G_PI / 180.0)
#define FIN_STALL (25.0 * RADIAN)

struct _LrgVesselComponent
{
	LrgComponent      parent_instance;

	gfloat            mass;
	gfloat            center[3];
	gfloat            propeller;
	gfloat            turns;
	gfloat            fins;
	gfloat            stern;
	gfloat            angle;
	gfloat            capacity;
	gfloat            efficiency;
	/* the controls */
	gfloat            throttle;
	gfloat            rudder;
	gfloat            planes;
	gfloat            ballast;
	gboolean          hold;
	gfloat            target;

	gdouble           battery;            /* J left, < 0: not begun */
	gdouble           spinning;           /* turns a second now */
	gdouble           power;
	gdouble           heavy;              /* N */
	gdouble           pumping;            /* -1 to 1, what the depth keeper asks for */
	gdouble           keeping;            /* the same of the planes */
	gdouble           set_ballast;        /* as the tanks were last told */
	gdouble           set_pump;
	LrgDynamicsWorld *physics;            /* weak */
	gulong            handler;
	guint             body;
};

G_DEFINE_FINAL_TYPE (LrgVesselComponent, lrg_vessel_component, LRG_TYPE_COMPONENT)
G_DEFINE_BOXED_TYPE (LrgVesselGauges, lrg_vessel_gauges, lrg_vessel_gauges_copy, lrg_vessel_gauges_free)

enum
{
	PROP_0,
	PROP_HOLD_DEPTH,
	PROP_BATTERY,
	PROP_MASS,
	PROP_CENTER_X,
	PROP_CENTER_Y,
	PROP_CENTER_Z,
	PROP_PROPELLER,
	PROP_TURNS,
	PROP_FINS,
	PROP_STERN,
	PROP_ANGLE,
	PROP_CAPACITY,
	PROP_EFFICIENCY,
	PROP_THROTTLE,
	PROP_RUDDER,
	PROP_PLANES,
	PROP_BALLAST,
	PROP_TARGET_DEPTH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

LrgVesselGauges *
lrg_vessel_gauges_copy (const LrgVesselGauges *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_vessel_gauges_free (LrgVesselGauges *self)
{
	g_free (self);
}

gdouble
lrg_vessel_propeller_thrust (gdouble  diameter,
                             gdouble  turns,
                             gdouble  speed,
                             gdouble  density,
                             gdouble *out_power)
{
	const gdouble n = fabs (turns);
	gdouble       advance;
	gdouble       thrust;
	gdouble       torque;

	if (out_power != NULL)
		*out_power = 0.0;
	if (!(diameter > 0.0) || !(n > 1e-6) || !isfinite (n) || !isfinite (speed) || !(density > 0.0))
		return 0.0;
	/* astern it is the same one the other way round, a fifth weaker */
	advance = CLAMP ((turns > 0.0 ? speed : -speed) / (n * diameter), -1.0, 2.0);
	thrust = 0.45 * (1.0 - advance / 1.05) * density * n * n * pow (diameter, 4.0);
	torque = MAX (0.066 - 0.0486 * advance, 0.0) * density * n * n * pow (diameter, 5.0);
	if (out_power != NULL)
		*out_power = 2.0 * G_PI * n * torque;
	return turns > 0.0 ? thrust : -0.8 * thrust;
}

static LrgHullComponent *
hull_of (LrgVesselComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	return entity != NULL ? LRG_HULL_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_HULL_COMPONENT)) : NULL;
}

static LrgBuoyancy *
buoyancy_of (LrgVesselComponent *self)
{
	/* the hull joined it; one more user for a moment finds it */
	LrgLiquidFloating *floats;
	LrgBuoyancy       *buoyancy;

	if (self->physics == NULL)
		return NULL;
	floats = _lrg_liquid_floating_join (self->physics);
	buoyancy = floats->users > 1 ? floats->buoyancy : NULL;
	_lrg_liquid_floating_leave (floats);
	return buoyancy;
}

static void
cross (const gdouble *a,
       const gdouble *b,
       gdouble       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* Adds a force at a point, away from the middle of the mass by @arm. */
static void
add_force (const gdouble *force,
           const gdouble *arm,
           gdouble       *sum,
           gdouble       *torque)
{
	gdouble t[3];
	guint   k;

	cross (arm, force, t);
	for (k = 0; k < 3; k++)
	{
		sum[k] += force[k];
		torque[k] += t[k];
	}
}

/* A fin at the stern that lifts along @up: by the angle at which the water meets
 * it, with the slope of a wing of an aspect ratio of 2, until it stalls. */
static void
add_fin (LrgVesselComponent *self,
         const gdouble      *ahead,
         const gdouble      *up,
         const gdouble      *arm,
         const gdouble      *flow,
         gdouble             density,
         gdouble             turned,
         gdouble            *sum,
         gdouble            *torque)
{
	const gdouble along = flow[0] * ahead[0] + flow[1] * ahead[1] + flow[2] * ahead[2];
	const gdouble across = flow[0] * up[0] + flow[1] * up[1] + flow[2] * up[2];
	const gdouble speed2 = along * along + across * across;
	const gdouble slope = 2.0 * G_PI * 2.0 / (2.0 + sqrt (8.0));
	gdouble       attack;
	gdouble       force[3];
	gdouble       size;
	guint         k;

	if (speed2 < 1e-8)
		return;
	/* astern the water comes from behind and it steers the other way */
	attack = turned * (along >= 0.0 ? 1.0 : -1.0) - atan2 (across, fabs (along));
	size = 0.5 * density * speed2 * self->fins * slope * CLAMP (attack, -FIN_STALL, FIN_STALL);
	for (k = 0; k < 3; k++)
		force[k] = size * up[k];
	add_force (force, arm, sum, torque);
}

static void
on_pre_substep (LrgDynamicsWorld   *physics,
                gfloat              dt,
                LrgVesselComponent *self)
{
	LrgHullComponent  *home = hull_of (self);
	LrgHull           *hull = home != NULL ? lrg_hull_component_get_hull (home) : NULL;
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent      *body;
	LrgBuoyancy       *buoyancy;
	LrgBuoyancyState   state;
	LrgSeaState        sea;
	LrgPhysicsSettings settings;
	gfloat             m[16];
	gfloat             com[3];
	gfloat             v[3];
	gfloat             w[3];
	gfloat             cargo_at[3];
	gfloat             f[3];
	gfloat             t[3];
	gdouble            axis[3][3];
	gdouble            sum[3] = { 0.0, 0.0, 0.0 };
	gdouble            torque[3] = { 0.0, 0.0, 0.0 };
	gdouble            arm[3];
	gdouble            flow[3];
	gdouble            weight[3];
	gdouble            cargo;
	gdouble            all;
	gdouble            speed;
	gdouble            density;
	gdouble            power = 0.0;
	gboolean           in_water;
	guint              k;

	if (entity == NULL || hull == NULL || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	self->body = body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : G_MAXUINT;
	if (self->body == G_MAXUINT || !lrg_dynamics_world_get_transform (physics, self->body, m, NULL)
	    || !lrg_dynamics_world_get_center_of_mass (physics, self->body, com, NULL)
	    || !lrg_dynamics_world_get_linear_velocity (physics, self->body, v, NULL)
	    || !lrg_dynamics_world_get_angular_velocity (physics, self->body, w, NULL))
		return;
	lrg_dynamics_world_get_settings (physics, &settings);
	/* it weighs what is in it: that has to be stopped and turned as well */
	cargo = lrg_hull_get_cargo (hull, cargo_at);
	all = self->mass + cargo;
	if (fabs (all - lrg_dynamics_world_get_mass (physics, self->body)) > 1e-4 * all)
		(void) lrg_dynamics_world_set_mass (physics, self->body, (gfloat) all, NULL);
	for (k = 0; k < 3; k++)
	{
		axis[0][k] = m[k];                /* starboard */
		axis[1][k] = m[4 + k];            /* up */
		axis[2][k] = -m[8 + k];           /* ahead */
	}
	/* the world pulls at the middle of the shape; the weights are where they are */
	for (k = 0; k < 3; k++)
	{
		weight[k] = self->mass * settings.gravity[k];
		arm[k] = m[12 + k] + self->center[0] * m[k] + self->center[1] * m[4 + k] + self->center[2] * m[8 + k] - com[k];
	}
	{
		gdouble turn[3];

		cross (arm, weight, turn);
		for (k = 0; k < 3; k++)
			torque[k] += turn[k];
		for (k = 0; k < 3; k++)
		{
			weight[k] = cargo * settings.gravity[k];
			arm[k] = cargo_at[k] - com[k];
		}
		cross (arm, weight, turn);
		for (k = 0; k < 3 && cargo > 0.0; k++)
			torque[k] += turn[k];
	}

	buoyancy = buoyancy_of (self);
	in_water = buoyancy != NULL && lrg_buoyancy_get_state (buoyancy, self->body, &state);
	density = hull->density;
	if (in_water)
	{
		gdouble lift;

		lrg_sea_column_sample (hull->sea, MAX (state.surface - com[1], 0.0), &sea);
		/* the sea of the level has one density; with its depth it gets heavier */
		lift = (sea.density / hull->density - 1.0) * state.lift[1];
		/* and is less where the hull is squeezed: the body keeps its shape */
		{
			const gdouble all_of_it = lrg_physics_shape_get_volume (lrg_dynamics_world_get_shape (physics, self->body));

			if (all_of_it > 0.0 && state.lift[1] > 0.0f)
				lift -= sea.density * hull->gravity * lrg_hull_get_squeeze (hull)
				        * MIN (state.lift[1] / (hull->density * hull->gravity * all_of_it), 1.0);
		}
		sum[1] += lift;
		density = sea.density;
		self->heavy = -all * settings.gravity[1] - state.lift[1] - lift;
	}
	else
	{
		self->heavy = -all * settings.gravity[1];
		memset (&state, 0, sizeof state);
	}

	for (k = 0; k < 3; k++)
		flow[k] = v[k] - state.liquid_velocity[k];
	speed = flow[0] * axis[2][0] + flow[1] * axis[2][1] + flow[2] * axis[2][2];

	/* the shaft takes a second or so to change its speed */
	{
		const gdouble wanted = self->battery > 0.0 || self->capacity <= 0.0f ? self->throttle * self->turns : 0.0;

		self->spinning += (wanted - self->spinning) * (1.0 - exp (-dt));
	}
	if (in_water)
	{
		gdouble stern[3];
		gdouble at[3];
		gdouble spin[3] = { w[0], w[1], w[2] };
		gdouble turning[3];
		gdouble force[3];
		gdouble thrust;
		gfloat  tail[3];

		for (k = 0; k < 3; k++)
		{
			stern[k] = m[12 + k] - self->stern * axis[2][k];
			at[k] = stern[k] - com[k];
			tail[k] = (gfloat) stern[k];
		}
		/* a screw and fins that are out of the water do nothing */
		if (tail[1] < state.surface)
		{
			thrust = lrg_vessel_propeller_thrust (self->propeller, self->spinning, speed, density, &power);
			for (k = 0; k < 3; k++)
				force[k] = thrust * axis[2][k];
			add_force (force, at, sum, torque);
			cross (spin, at, turning);
			for (k = 0; k < 3; k++)
				flow[k] += turning[k];
			/* bow up with planes above 0: the stern is pressed down; to starboard with
			 * the rudder above 0: the stern goes to port */
			add_fin (self, axis[2], axis[1], at, flow, density, -CLAMP (self->planes + self->keeping, -1.0, 1.0) * self->angle * RADIAN, sum, torque);
			add_fin (self, axis[2], axis[0], at, flow, density, -self->rudder * self->angle * RADIAN, sum, torque);
		}
	}
	self->power = power / self->efficiency;
	if (self->capacity > 0.0f && self->battery > 0.0)
		self->battery = MAX (self->battery - self->power * dt, 0.0);

	for (k = 0; k < 3; k++)
	{
		f[k] = (gfloat) sum[k];
		t[k] = (gfloat) torque[k];
		if (!isfinite (f[k]) || !isfinite (t[k]))
			return;
	}
	(void) lrg_dynamics_world_apply_force (physics, self->body, f, NULL);
	(void) lrg_dynamics_world_apply_torque (physics, self->body, t, NULL);
}

static void
listen_to (LrgVesselComponent *self,
           LrgDynamicsWorld   *physics)
{
	if (physics == self->physics)
		return;
	if (self->physics != NULL)
		g_clear_signal_handler (&self->handler, self->physics);
	g_set_weak_pointer (&self->physics, physics);
	self->handler = physics != NULL ? g_signal_connect_object (physics, "pre-substep", G_CALLBACK (on_pre_substep), self, 0) : 0;
}

/* Turns the valves and pumps of all tanks. */
static void
work_tanks (LrgVesselComponent *self)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	if (self->ballast == self->set_ballast && fabs (self->pumping - self->set_pump) < 0.02)
		return;
	all = lrg_world3d_get_components_of_type (lrg_component_get_world3d (LRG_COMPONENT (self)), LRG_TYPE_HULL_ROOM_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		LrgHullRoomComponent *room = g_ptr_array_index (all, i);
		LrgEntity3D          *there = lrg_component_get_entity (LRG_COMPONENT (room));
		LrgHullRoomKind       kind;

		if (there == NULL || !lrg_entity3d_is_ancestor_of (entity, there))
			continue;
		g_object_get (room, "kind", &kind, NULL);
		if (kind != LRG_HULL_ROOM_TANK)
			continue;
		if (self->ballast != self->set_ballast)
			g_object_set (room, "flood", MAX (self->ballast, 0.0f), "blow", MAX (-self->ballast, 0.0f), NULL);
		if (fabs (self->pumping - self->set_pump) >= 0.02)
			g_object_set (room, "pump", (gfloat) -self->pumping, NULL);
	}
	self->set_ballast = self->ballast;
	self->set_pump = self->pumping;
}

static void
lrg_vessel_component_fixed_update (LrgComponent *component,
                                   gfloat        step)
{
	LrgVesselComponent *self = LRG_VESSEL_COMPONENT (component);
	LrgWorld3D         *world = lrg_component_get_world3d (component);
	LrgHullComponent   *home = hull_of (self);
	LrgHull            *hull;
	LrgVesselGauges     now;

	if (world == NULL)
		return;
	/* it is nothing without: a level that has no other body gets its physics here */
	listen_to (self, lrg_world3d_ensure_physics (world));
	if (self->battery < 0.0)
		self->battery = self->capacity;
	hull = home != NULL ? lrg_hull_component_get_hull (home) : NULL;
	if (hull == NULL)
		return;
	if (self->hold && lrg_vessel_component_get_gauges (self, &now))
	{
		/* How fast it should go down for what is missing, how heavy it has to be for
		 * that, and the pumps get it there: never further from its balance than they
		 * can take back in some forty seconds. */
		const gdouble can = _lrg_hull_component_get_pump_rate (home) * hull->density * hull->gravity;
		const gdouble down = CLAMP (0.03 * (self->target - now.depth), -0.6, 0.6);
		const gdouble want = CLAMP (0.3 * now.mass * (down + now.climb), -40.0 * can, 40.0 * can);

		/* under way the planes do it faster: the bow goes where it has to */
		self->keeping = 0.0;
		if (now.speed > 0.4)
		{
			const gdouble bow = CLAMP (-down / now.speed, -0.35, 0.35) / RADIAN;

			self->keeping = CLAMP (0.06 * (bow - now.pitch), -1.0, 1.0);
		}
		self->pumping = can > 0.0 ? CLAMP ((want - now.heavy) / (1.5 * can), -1.0, 1.0) : 0.0;
	}
	else if (!self->hold)
		self->pumping = self->keeping = 0.0;
	if (!_lrg_air_net_is_guest (world))
		work_tanks (self);
	(void) step;
}

static void
lrg_vessel_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	listen_to (LRG_VESSEL_COMPONENT (component), NULL);
}

gboolean
lrg_vessel_component_get_gauges (LrgVesselComponent *self,
                                 LrgVesselGauges    *out)
{
	LrgHullComponent *home;
	LrgHull          *hull;
	LrgBuoyancy      *buoyancy;
	LrgBuoyancyState  state;
	gfloat            v[3];
	gdouble           tanks = 0.0;
	gdouble           in_tanks = 0.0;
	gfloat            load;
	const gfloat     *m;
	guint             i;

	g_return_val_if_fail (LRG_IS_VESSEL_COMPONENT (self) && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	home = hull_of (self);
	hull = home != NULL ? lrg_hull_component_get_hull (home) : NULL;
	if (hull == NULL || self->physics == NULL || !lrg_dynamics_world_get_linear_velocity (self->physics, self->body, v, NULL))
		return FALSE;
	m = hull->pose;
	memset (&state, 0, sizeof state);
	buoyancy = buoyancy_of (self);
	if (buoyancy != NULL)
		(void) lrg_buoyancy_get_state (buoyancy, self->body, &state);
	out->depth = hull->surface - m[13];
	out->crush_depth = lrg_hull_get_crush_depth (hull, NULL);
	out->climb = v[1];
	for (i = 0; i < 3; i++)
		out->speed -= (v[i] - state.liquid_velocity[i]) * m[8 + i];
	out->pitch = asin (CLAMP (-m[9], -1.0f, 1.0f)) / RADIAN;
	out->roll = atan2 (-m[1], m[5]) / RADIAN;
	out->heading = atan2 (-m[8], m[10]) / RADIAN;
	if (out->heading < 0.0)
		out->heading += 360.0;
	out->mass = lrg_dynamics_world_get_mass (self->physics, self->body);
	out->lift = state.lift[1];
	out->heavy = self->heavy;
	for (i = 0; i < hull->rooms->len; i++)
	{
		const HullRoom *room = g_ptr_array_index (hull->rooms, i);
		LrgHullRoomKind kind = LRG_HULL_ROOM_CABIN;

		if (room->shape == NULL)
		{
			out->air = MAX (out->air, room->pressure);
			continue;
		}
		if (_lrg_hull_component_get_room_kind (home, i + 1u, &kind) && kind == LRG_HULL_ROOM_TANK)
		{
			tanks += room->volume;
			in_tanks += room->volume - room->space;
		}
		else
			out->flooded += room->water;
	}
	out->ballast = tanks > 0.0 ? CLAMP (in_tanks / tanks, 0.0, 1.0) : 0.0;
	g_object_get (home, "load", &load, NULL);
	out->load = load;
	out->battery = MAX (self->battery, 0.0);
	out->power = self->power;
	return TRUE;
}

static void
lrg_vessel_component_dispose (GObject *object)
{
	listen_to (LRG_VESSEL_COMPONENT (object), NULL);
	G_OBJECT_CLASS (lrg_vessel_component_parent_class)->dispose (object);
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
	case PROP_HOLD_DEPTH: g_value_set_boolean (value, self->hold); break;
	case PROP_BATTERY: g_value_set_float (value, (gfloat) (self->battery < 0.0 ? self->capacity : self->battery)); break;
	case PROP_MASS: g_value_set_float (value, self->mass); break;
	case PROP_CENTER_X: g_value_set_float (value, self->center[0]); break;
	case PROP_CENTER_Y: g_value_set_float (value, self->center[1]); break;
	case PROP_CENTER_Z: g_value_set_float (value, self->center[2]); break;
	case PROP_PROPELLER: g_value_set_float (value, self->propeller); break;
	case PROP_TURNS: g_value_set_float (value, self->turns); break;
	case PROP_FINS: g_value_set_float (value, self->fins); break;
	case PROP_STERN: g_value_set_float (value, self->stern); break;
	case PROP_ANGLE: g_value_set_float (value, self->angle); break;
	case PROP_CAPACITY: g_value_set_float (value, self->capacity); break;
	case PROP_EFFICIENCY: g_value_set_float (value, self->efficiency); break;
	case PROP_THROTTLE: g_value_set_float (value, self->throttle); break;
	case PROP_RUDDER: g_value_set_float (value, self->rudder); break;
	case PROP_PLANES: g_value_set_float (value, self->planes); break;
	case PROP_BALLAST: g_value_set_float (value, self->ballast); break;
	case PROP_TARGET_DEPTH: g_value_set_float (value, self->target); break;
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

	if (G_VALUE_HOLDS_FLOAT (value) && isnan (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_HOLD_DEPTH: self->hold = g_value_get_boolean (value); break;
	case PROP_BATTERY: self->battery = g_value_get_float (value); break;
	case PROP_MASS: self->mass = g_value_get_float (value); break;
	case PROP_CENTER_X: self->center[0] = g_value_get_float (value); break;
	case PROP_CENTER_Y: self->center[1] = g_value_get_float (value); break;
	case PROP_CENTER_Z: self->center[2] = g_value_get_float (value); break;
	case PROP_PROPELLER: self->propeller = g_value_get_float (value); break;
	case PROP_TURNS: self->turns = g_value_get_float (value); break;
	case PROP_FINS: self->fins = g_value_get_float (value); break;
	case PROP_STERN: self->stern = g_value_get_float (value); break;
	case PROP_ANGLE: self->angle = g_value_get_float (value); break;
	case PROP_CAPACITY: self->capacity = g_value_get_float (value); break;
	case PROP_EFFICIENCY: self->efficiency = g_value_get_float (value); break;
	case PROP_THROTTLE: self->throttle = g_value_get_float (value); break;
	case PROP_RUDDER: self->rudder = g_value_get_float (value); break;
	case PROP_PLANES: self->planes = g_value_get_float (value); break;
	case PROP_BALLAST: self->ballast = g_value_get_float (value); break;
	case PROP_TARGET_DEPTH: self->target = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vessel_component_class_init (LrgVesselComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_vessel_component_dispose;
	object_class->get_property = lrg_vessel_component_get_property;
	object_class->set_property = lrg_vessel_component_set_property;
	component_class->fixed_update = lrg_vessel_component_fixed_update;
	component_class->world_exited = lrg_vessel_component_world_exited;

	/**
	 * LrgVesselComponent:hold-depth:
	 *
	 * Whether the pumps of its tanks keep it at #LrgVesselComponent:target-depth.
	 *
	 * Since: 0.36
	 */
	properties[PROP_HOLD_DEPTH] = g_param_spec_boolean ("hold-depth", NULL, "Whether it keeps its depth", FALSE, flags);

	/**
	 * LrgVesselComponent:battery:
	 *
	 * Joules that are left of #LrgVesselComponent:capacity.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BATTERY] = g_param_spec_float ("battery", NULL, "Joules left", 0.0f, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgVesselComponent:mass:
	 *
	 * Kilograms of it without water in it; it takes the place of the mass of
	 * the rigid body.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MASS] = g_param_spec_float ("mass", NULL, "Kilograms of it without water in it", 0.01f, 1e10f, 1000.0f, flags);

	/**
	 * LrgVesselComponent:center-x:
	 *
	 * Where its weight is, metres from its entity: to starboard.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CENTER_X] = g_param_spec_float ("center-x", NULL, "Where its weight is", -10000.0f, 10000.0f, 0.0f, flags);

	/**
	 * LrgVesselComponent:center-y:
	 *
	 * Metres up: below the middle it stands upright by itself.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CENTER_Y] = g_param_spec_float ("center-y", NULL, "Metres up", -10000.0f, 10000.0f, -0.1f, flags);

	/**
	 * LrgVesselComponent:center-z:
	 *
	 * Metres towards the stern.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CENTER_Z] = g_param_spec_float ("center-z", NULL, "Metres towards the stern", -10000.0f, 10000.0f, 0.0f, flags);

	/**
	 * LrgVesselComponent:propeller:
	 *
	 * Metres across its propeller, 0 for none.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PROPELLER] = g_param_spec_float ("propeller", NULL, "Metres across its propeller", 0.0f, 100.0f, 0.5f, flags);

	/**
	 * LrgVesselComponent:turns:
	 *
	 * Turns a second of the propeller at full speed.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TURNS] = g_param_spec_float ("turns", NULL, "Turns a second of the propeller at full speed", 0.0f, 1000.0f, 8.0f, flags);

	/**
	 * LrgVesselComponent:fins:
	 *
	 * m2 of its rudder, and as much of its planes.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FINS] = g_param_spec_float ("fins", NULL, "m2 of its rudder", 0.0f, 10000.0f, 0.3f, flags);

	/**
	 * LrgVesselComponent:stern:
	 *
	 * Metres from its entity back to propeller and fins.
	 *
	 * Since: 0.36
	 */
	properties[PROP_STERN] = g_param_spec_float ("stern", NULL, "Metres from its entity back to propeller and fins", -10000.0f, 10000.0f, 2.0f, flags);

	/**
	 * LrgVesselComponent:angle:
	 *
	 * Degrees rudder and planes turn at most.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ANGLE] = g_param_spec_float ("angle", NULL, "Degrees rudder and planes turn at most", 0.0f, 90.0f, 25.0f, flags);

	/**
	 * LrgVesselComponent:capacity:
	 *
	 * Joules its battery holds; 0 for a motor that never stops.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CAPACITY] = g_param_spec_float ("capacity", NULL, "Joules its battery holds", 0.0f, 1e15f, 0.0f, flags);

	/**
	 * LrgVesselComponent:efficiency:
	 *
	 * Share of the power of the battery that turns the shaft.
	 *
	 * Since: 0.36
	 */
	properties[PROP_EFFICIENCY] = g_param_spec_float ("efficiency", NULL, "Share of the power of the battery that turns the shaft", 0.01f, 1.0f, 0.85f, flags);

	/**
	 * LrgVesselComponent:throttle:
	 *
	 * The propeller, 1 for full ahead.
	 *
	 * Since: 0.36
	 */
	properties[PROP_THROTTLE] = g_param_spec_float ("throttle", NULL, "The propeller", -1.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgVesselComponent:rudder:
	 *
	 * 1 to turn to starboard while it goes ahead.
	 *
	 * Since: 0.36
	 */
	properties[PROP_RUDDER] = g_param_spec_float ("rudder", NULL, "1 to turn to starboard while it goes ahead", -1.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgVesselComponent:planes:
	 *
	 * 1 to lift its bow while it goes ahead.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PLANES] = g_param_spec_float ("planes", NULL, "1 to lift its bow while it goes ahead", -1.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgVesselComponent:ballast:
	 *
	 * All of its tanks: above 0 the vents are open and they fill, below 0
	 * compressed air blows them out.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BALLAST] = g_param_spec_float ("ballast", NULL, "All of its tanks", -1.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgVesselComponent:target-depth:
	 *
	 * Metres #LrgVesselComponent:hold-depth keeps.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TARGET_DEPTH] = g_param_spec_float ("target-depth", NULL, "Metres it keeps", 0.0f, 12000.0f, 0.0f, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_vessel_component_init (LrgVesselComponent *self)
{
	self->battery = -1.0;
	self->set_ballast = self->set_pump = 1e9;
	self->body = G_MAXUINT;
	self->mass = 1000.0f;
	self->center[1] = -0.1f;
	self->propeller = 0.5f;
	self->turns = 8.0f;
	self->fins = 0.3f;
	self->stern = 2.0f;
	self->angle = 25.0f;
	self->efficiency = 0.85f;
}

LrgVesselComponent *
lrg_vessel_component_new (void)
{
	return g_object_new (LRG_TYPE_VESSEL_COMPONENT, NULL);
}
