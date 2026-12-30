/* lrg-vehicle-winch-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `vehicle-winch3d`, see docs/modules/automotive/towing.org.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../save/lrg-save-context.h"
#include "lrg-vehicle-winch-component.h"
#include "lrg-car-electrics.h"
#include "lrg-tow-anchor-component.h"
#include "lrg-vehicle-systems.h"
#include "lrg-tow-gear-private.h"

#define STATE_VERSION 1

struct _LrgVehicleWinchComponent
{
	LrgComponent parent_instance;

	gboolean       hooked;
	gboolean       stale;        /* somebody said something else: hooked on anew */
	gboolean       other_kind;   /* and it is another winch */
	gboolean       free, hydraulic, gets_hot;
	gfloat         drive, pull, rope, radius;
	LrgTowLineKind kind;
	guint          falls;
	LrgWinch      *winch;
	gboolean       takes;        /* current from the vehicle */
	guint          ended;        /* its rope snapped, 1, or its anchor came out, 2, in this step */
	gdouble        ended_with[2];
	TowGear        gear;
};

static void lrg_vehicle_winch_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_vehicle_winch_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVehicleWinchComponent, lrg_vehicle_winch_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_vehicle_winch_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_vehicle_winch_component_stateful_init))

enum
{
	PROP_0,
	PROP_HOOKED,
	PROP_DRIVE,
	PROP_FREE,
	PROP_TARGET_GUID,
	PROP_FROM_X,
	PROP_FROM_Y,
	PROP_FROM_Z,
	PROP_TO_X,
	PROP_TO_Y,
	PROP_TO_Z,
	PROP_PULL,
	PROP_HYDRAULIC,
	PROP_ROPE_LENGTH,
	PROP_ROPE_KIND,
	PROP_FALLS,
	PROP_GETS_HOT,
	PROP_RADIUS,
	PROP_TENSION,
	PROP_OUT,
	PROP_ROPE_SPEED,
	PROP_AMPS,
	PROP_TEMPERATURE,
	PROP_STALLED,
	PROP_SNAPPED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_SNAPPED,
	SIGNAL_TORN_OUT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static LrgTowLine *
get_line (LrgVehicleWinchComponent *self)
{
	return self->winch != NULL ? lrg_winch_get_line (self->winch) : NULL;
}

static void
on_snapped (LrgTowLine               *line,
            gdouble                   tension,
            gdouble                   energy,
            LrgVehicleWinchComponent *self)
{
	(void) line;
	self->ended = 1;
	self->ended_with[0] = tension;
	self->ended_with[1] = energy;
}

static void
on_torn_out (LrgTowLine               *line,
             gdouble                   tension,
             gdouble                   energy,
             LrgVehicleWinchComponent *self)
{
	(void) line;
	self->ended = 2;
	self->ended_with[0] = tension;
	self->ended_with[1] = energy;
}

/* the electric system of the vehicle that it is on; nullable */
static LrgCarElectrics *
find_electrics (LrgVehicleWinchComponent *self,
                gdouble                  *volts)
{
	LrgMotorVehicleComponent *vehicle = _lrg_tow_gear_find_vehicle (lrg_component_get_entity (LRG_COMPONENT (self)));
	GObject                  *system = vehicle != NULL ? lrg_motor_vehicle_component_get_system (vehicle, LRG_VEHICLE_SYSTEM_ELECTRIC) : NULL;
	LrgCarReading             reading;

	*volts = 0.0;
	if (system == NULL || !LRG_IS_CAR_ELECTRICS (system))
		return NULL;
	if (lrg_motor_vehicle_component_read_car (vehicle, &reading))
		*volts = reading.volts;
	return LRG_CAR_ELECTRICS (system);
}

/* Its current: something below the volts of the vehicle hangs on its battery, as a flat one
 * would at a jump lead, and takes just as much. */
static void
take_current (LrgVehicleWinchComponent *self,
              LrgCarElectrics          *electrics,
              gdouble                   volts,
              gdouble                   amps,
              gdouble                   back)
{
	if (electrics == NULL)
		return;
	if (amps > 0.01 && volts - back > 1e-3)
	{
		(void) lrg_car_electrics_jump (electrics, CLAMP (back, 0.01, 40.0), CLAMP ((volts - back) / amps, 0.0001, 1000.0));
		self->takes = TRUE;
	}
	else if (self->takes)
	{
		(void) lrg_car_electrics_jump (electrics, 0.0, 0.01);
		self->takes = FALSE;
	}
}

/* Oil comes from a pump at the engine of its vehicle; on something that is none there is always some. */
static gboolean
has_oil (LrgVehicleWinchComponent *self)
{
	LrgMotorVehicleComponent *component = _lrg_tow_gear_find_vehicle (lrg_component_get_entity (LRG_COMPONENT (self)));
	LrgMotorVehicle          *vehicle = component != NULL ? lrg_motor_vehicle_component_get_vehicle (component) : NULL;
	LrgMotorReading           reading;

	if (vehicle == NULL)
		return TRUE;
	lrg_motor_vehicle_read (vehicle, &reading);
	return reading.running;
}

static void
drop (LrgVehicleWinchComponent *self)
{
	LrgTowLine *line = get_line (self);

	if (line != NULL)
	{
		g_signal_handlers_disconnect_by_data (line, self);
		lrg_winch_unhook (self->winch);
	}
	if (self->takes)
	{
		gdouble volts;

		take_current (self, find_electrics (self, &volts), 0.0, 0.0, 0.0);
	}
	self->ended = 0;
	_lrg_tow_gear_let_go (&self->gear);
}

static gboolean
ensure (LrgVehicleWinchComponent  *self,
        GError                   **error)
{
	LrgWinchSpec   spec;
	LrgTowLineSpec rope;

	if (self->winch != NULL)
		return TRUE;
	lrg_winch_spec_init (&spec);
	if (self->pull > 0.0f)
		lrg_winch_spec_scale (&spec, (gdouble) self->pull);
	if (self->hydraulic)
		spec.volts = 0.0;
	/* a rope of the other stuff is as strong; it stretches otherwise and weighs otherwise */
	if (self->kind != spec.rope.kind || self->rope > 0.0f)
	{
		lrg_tow_line_spec_init (&rope, self->kind, self->rope > 0.0f ? (gdouble) self->rope : spec.rope.length);
		rope.strength = spec.rope.strength;
		spec.rope = rope;
	}
	spec.rope.falls = self->falls;
	/* the length is that of the whole rope, also where it goes there and back */
	if (self->gets_hot)
		/* some 5 kg of copper and iron in a winch for 35.6 kN: a guess, and by its pull */
		spec.heat = 2250.0 * spec.pull / 35586.0;
	self->winch = lrg_winch_new (&spec, error);
	return self->winch != NULL;
}

static gboolean
hook (LrgVehicleWinchComponent  *self,
      guint                      body,
      guint                      other,
      gfloat                     place[2][3],
      gboolean                   anyhow,
      GError                   **error)
{
	LrgDynamicsWorld      *physics = self->gear.bodies.physics;
	LrgTowAnchorComponent *anchor = NULL;
	LrgTowLine            *line;

	drop (self);
	if (!ensure (self, error) ||
	    !(anyhow ? _lrg_winch_hook_anyhow : lrg_winch_hook) (self->winch, physics, body, place[0], other, place[1], error))
		return FALSE;
	line = get_line (self);
	if (other == LRG_DYNAMICS_WORLD_BODY && self->gear.bodies.target != NULL)
		anchor = (LrgTowAnchorComponent *) lrg_entity3d_get_component (self->gear.bodies.target, LRG_TYPE_TOW_ANCHOR_COMPONENT);
	if (anchor != NULL && lrg_tow_anchor_component_get_anchor (anchor) != NULL)
		(void) lrg_tow_line_set_anchor (line, lrg_tow_anchor_component_get_anchor (anchor));
	g_signal_connect (line, "snapped", G_CALLBACK (on_snapped), self);
	g_signal_connect (line, "torn-out", G_CALLBACK (on_torn_out), self);
	_lrg_tow_gear_hold (&self->gear, LRG_COMPONENT (self), body, other, place);
	return TRUE;
}

/* somebody said something else: a new one */
static void
settle (LrgVehicleWinchComponent *self)
{
	if (!self->stale)
		return;
	drop (self);
	g_clear_pointer (&self->gear.saved, g_bytes_unref);
	if (self->other_kind)
		g_clear_object (&self->winch);
	self->stale = self->other_kind = self->gear.said = FALSE;
}

/* what hangs where, before a step */
static void
look_after_hook (LrgVehicleWinchComponent *self)
{
	g_autoptr(GError) error = NULL;
	gfloat            place[2][3];
	guint             body, other;

	if (!self->hooked)
	{
		g_clear_pointer (&self->gear.saved, g_bytes_unref);
		drop (self);
		return;
	}
	if (!_lrg_tow_gear_find (&self->gear, LRG_COMPONENT (self), self->gear.from, self->gear.to, &body, &other, place))
	{
		_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
		drop (self);
		return;
	}
	if (get_line (self) != NULL && (self->gear.body != body || self->gear.other != other))
	{
		_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
		drop (self);
	}
	_lrg_tow_gear_put_saved (&self->gear, LRG_SIM_STATEFUL (self));
	if (get_line (self) == NULL && !self->gear.said && !hook (self, body, other, place, FALSE, &error))
	{
		self->gear.said = TRUE;
		g_warning ("vehicle-winch3d: %s", error->message);
	}
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (client);
	LrgCarElectrics          *electrics;
	LrgWinchSpec              spec;
	gdouble                   volts, amps, back = 0.0;

	self->gear.bodies.physics = physics;
	settle (self);
	look_after_hook (self);
	if (self->winch == NULL && (self->gear.said || !ensure (self, NULL)))
		return;
	lrg_winch_get_spec (self->winch, &spec);
	electrics = spec.volts > 0.0 ? find_electrics (self, &volts) : NULL;
	/* without a battery that is simulated there is always a good one */
	if (electrics == NULL)
		volts = spec.volts > 0.0 ? spec.volts : has_oil (self) ? 1.0 : 0.0;
	lrg_winch_set_drive (self->winch, (gdouble) self->drive);
	lrg_winch_set_free (self->winch, self->free);
	lrg_winch_step (self->winch, volts, (gdouble) dt);
	amps = lrg_winch_get_amps (self->winch, &back);
	take_current (self, electrics, volts, amps, back);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (client);
	const guint               ended = self->ended;

	(void) physics;
	(void) dt;
	if (get_line (self) == NULL)
		return;
	_lrg_tow_gear_lead_anchor (&self->gear, get_line (self));
	self->ended = 0;
	if (ended != 0)
		g_signal_emit (self, signals[ended == 1 ? SIGNAL_SNAPPED : SIGNAL_TORN_OUT], 0, self->ended_with[0], self->ended_with[1]);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (client);

	(void) before;
	(void) now;
	_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
	drop (self);
}

static const LrgPhysicsClientClass towing_client = { client_physics_changed, client_pre_step, client_post_step, NULL };

static void
lrg_vehicle_winch_component_world_entered (LrgComponent *component,
                                           LrgWorld3D   *world)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (component);

	self->gear.bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &towing_client);
}

static void
lrg_vehicle_winch_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	drop (self);
	_lrg_make_forget_target (&self->gear.bodies);
	self->gear.bodies.world = NULL;
	self->gear.bodies.physics = NULL;
}

static void
lrg_vehicle_winch_component_late_update (LrgComponent *component,
                                         gfloat        delta)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (component);

	(void) delta;
	_lrg_tow_gear_draw (&self->gear, component, get_line (self), (gdouble) self->radius);
}

/* ==== saving ==== */

static void
lrg_vehicle_winch_component_save_state (LrgSimStateful *stateful,
                                        LrgStateBuffer *buffer)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (stateful);
	const gboolean            there = ensure (self, NULL);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (self->hooked ? 1u : 0u) | (self->free ? 2u : 0u) | (self->takes ? 4u : 0u) | (there ? 8u : 0u));
	lrg_state_buffer_write_float (buffer, self->drive);
	_lrg_tow_gear_write (&self->gear, buffer);
	if (there)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->winch), buffer);
}

static gboolean
lrg_vehicle_winch_component_load_state (LrgSimStateful  *stateful,
                                        LrgStateBuffer  *buffer,
                                        GError         **error)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (stateful);
	const guint32             version = lrg_state_buffer_read_uint32 (buffer);
	const guint32             bits = lrg_state_buffer_read_uint32 (buffer);
	const gfloat              drive = lrg_state_buffer_read_float (buffer);
	gboolean                  on;
	gfloat                    place[2][3], now[2][3];
	guint                     body, other;

	settle (self);
	if (!_lrg_tow_gear_read (buffer, &on, place, error))
		return FALSE;
	if (self->gear.bodies.physics == NULL && self->gear.bodies.world != NULL)
		self->gear.bodies.physics = lrg_world3d_get_physics (self->gear.bodies.world);
	if (version != STATE_VERSION || (bits & ~15u) != 0 || !(drive >= -1.0f && drive <= 1.0f) || ((bits & 8u) != 0) != ensure (self, NULL) || (on && (bits & 8u) == 0) ||
	    (on && !_lrg_tow_gear_find (&self->gear, LRG_COMPONENT (self), self->gear.from, self->gear.to, &body, &other, now)))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this winch, or what it hangs on is not there");
		return FALSE;
	}
	if (on && (get_line (self) == NULL || self->gear.body != body || self->gear.other != other || memcmp (place, self->gear.place, sizeof place) != 0) &&
	    !hook (self, body, other, place, TRUE, error))
		return FALSE;
	if (!on)
		drop (self);
	if ((bits & 8u) != 0 && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->winch), buffer, error))
		return FALSE;
	self->hooked = (bits & 1u) != 0;
	self->free = (bits & 2u) != 0;
	self->takes = (bits & 4u) != 0;
	self->drive = drive;
	self->ended = 0;
	return TRUE;
}

static const gchar *
lrg_vehicle_winch_component_get_state_id (LrgSimStateful *stateful)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (stateful);

	return _lrg_make_save_id (LRG_COMPONENT (self), "vehicle-winch", &self->gear.save_id);
}

static void
lrg_vehicle_winch_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_vehicle_winch_component_get_state_id;
	iface->save_state = lrg_vehicle_winch_component_save_state;
	iface->load_state = lrg_vehicle_winch_component_load_state;
}

static const gchar *
lrg_vehicle_winch_component_get_save_id (LrgSaveable *saveable)
{
	return lrg_vehicle_winch_component_get_state_id (LRG_SIM_STATEFUL (saveable));
}

static gboolean
lrg_vehicle_winch_component_save (LrgSaveable     *saveable,
                                  LrgSaveContext  *context,
                                  GError         **error)
{
	(void) error;
	return _lrg_tow_gear_save (&LRG_VEHICLE_WINCH_COMPONENT (saveable)->gear, LRG_SIM_STATEFUL (saveable), context);
}

static gboolean
lrg_vehicle_winch_component_load (LrgSaveable     *saveable,
                                  LrgSaveContext  *context,
                                  GError         **error)
{
	(void) error;
	settle (LRG_VEHICLE_WINCH_COMPONENT (saveable));
	return _lrg_tow_gear_load (&LRG_VEHICLE_WINCH_COMPONENT (saveable)->gear, context);
}

static void
lrg_vehicle_winch_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_vehicle_winch_component_get_save_id;
	iface->save = lrg_vehicle_winch_component_save;
	iface->load = lrg_vehicle_winch_component_load;
}

LrgWinch *
lrg_vehicle_winch_component_get_winch (LrgVehicleWinchComponent *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_WINCH_COMPONENT (self), NULL);

	return self->winch;
}

/* ==== the object ==== */

LrgVehicleWinchComponent *
lrg_vehicle_winch_component_new (void)
{
	return g_object_new (LRG_TYPE_VEHICLE_WINCH_COMPONENT, NULL);
}

static void
lrg_vehicle_winch_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_HOOKED: g_value_set_boolean (value, self->hooked); break;
	case PROP_DRIVE: g_value_set_float (value, self->drive); break;
	case PROP_FREE: g_value_set_boolean (value, self->free); break;
	case PROP_TARGET_GUID: g_value_set_string (value, self->gear.guid); break;
	case PROP_FROM_X: g_value_set_float (value, self->gear.from[0]); break;
	case PROP_FROM_Y: g_value_set_float (value, self->gear.from[1]); break;
	case PROP_FROM_Z: g_value_set_float (value, self->gear.from[2]); break;
	case PROP_TO_X: g_value_set_float (value, self->gear.to[0]); break;
	case PROP_TO_Y: g_value_set_float (value, self->gear.to[1]); break;
	case PROP_TO_Z: g_value_set_float (value, self->gear.to[2]); break;
	case PROP_PULL: g_value_set_float (value, self->pull); break;
	case PROP_HYDRAULIC: g_value_set_boolean (value, self->hydraulic); break;
	case PROP_ROPE_LENGTH: g_value_set_float (value, self->rope); break;
	case PROP_ROPE_KIND: g_value_set_enum (value, self->kind); break;
	case PROP_FALLS: g_value_set_uint (value, self->falls); break;
	case PROP_GETS_HOT: g_value_set_boolean (value, self->gets_hot); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_TENSION: g_value_set_float (value, get_line (self) != NULL ? (gfloat) lrg_tow_line_get_tension (get_line (self)) : 0.0f); break;
	case PROP_OUT: g_value_set_float (value, self->winch != NULL ? (gfloat) lrg_winch_get_out (self->winch) : 0.0f); break;
	case PROP_ROPE_SPEED: g_value_set_float (value, self->winch != NULL ? (gfloat) lrg_winch_get_speed (self->winch) : 0.0f); break;
	case PROP_AMPS: g_value_set_float (value, self->winch != NULL ? (gfloat) lrg_winch_get_amps (self->winch, NULL) : 0.0f); break;
	case PROP_TEMPERATURE: g_value_set_float (value, self->winch != NULL ? (gfloat) lrg_winch_get_temperature (self->winch) : 0.0f); break;
	case PROP_STALLED: g_value_set_boolean (value, self->winch != NULL && lrg_winch_is_stalled (self->winch)); break;
	case PROP_SNAPPED: g_value_set_boolean (value, get_line (self) != NULL && lrg_tow_line_is_snapped (get_line (self))); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vehicle_winch_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_HOOKED: self->hooked = g_value_get_boolean (value); break;
	case PROP_DRIVE: self->drive = g_value_get_float (value); break;
	case PROP_FREE: self->free = g_value_get_boolean (value); break;
	case PROP_TARGET_GUID:
		g_free (self->gear.guid);
		self->gear.guid = g_value_dup_string (value);
		_lrg_make_forget_target (&self->gear.bodies);
		self->stale = TRUE;
		break;
	case PROP_FROM_X: self->gear.from[0] = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_FROM_Y: self->gear.from[1] = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_FROM_Z: self->gear.from[2] = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_TO_X: self->gear.to[0] = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_TO_Y: self->gear.to[1] = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_TO_Z: self->gear.to[2] = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_PULL: self->pull = g_value_get_float (value); self->stale = self->other_kind = TRUE; break;
	case PROP_HYDRAULIC: self->hydraulic = g_value_get_boolean (value); self->stale = self->other_kind = TRUE; break;
	case PROP_ROPE_LENGTH: self->rope = g_value_get_float (value); self->stale = self->other_kind = TRUE; break;
	case PROP_ROPE_KIND: self->kind = (LrgTowLineKind) g_value_get_enum (value); self->stale = self->other_kind = TRUE; break;
	case PROP_FALLS: self->falls = g_value_get_uint (value); self->stale = self->other_kind = TRUE; break;
	case PROP_GETS_HOT: self->gets_hot = g_value_get_boolean (value); self->stale = self->other_kind = TRUE; break;
	case PROP_RADIUS: self->radius = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vehicle_winch_component_finalize (GObject *object)
{
	LrgVehicleWinchComponent *self = LRG_VEHICLE_WINCH_COMPONENT (object);

	drop (self);
	g_clear_object (&self->winch);
	_lrg_tow_gear_clear (&self->gear);
	G_OBJECT_CLASS (lrg_vehicle_winch_component_parent_class)->finalize (object);
}

static void
lrg_vehicle_winch_component_class_init (LrgVehicleWinchComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS, shows = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_vehicle_winch_component_finalize;
	object_class->get_property = lrg_vehicle_winch_component_get_property;
	object_class->set_property = lrg_vehicle_winch_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_vehicle_winch_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_vehicle_winch_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_vehicle_winch_component_late_update;

	/**
	 * LrgVehicleWinchComponent:hooked:
	 *
	 * Whether its rope is hooked on to the target. Off and on again puts a new rope on after
	 * the old one snapped.
	 *
	 * Since: 0.49
	 */
	properties[PROP_HOOKED] = g_param_spec_boolean ("hooked", NULL, "Its rope is hooked on", FALSE, flags);

	/**
	 * LrgVehicleWinchComponent:drive:
	 *
	 * 1 winds in, -1 lets out, 0 stops: then its brake holds.
	 *
	 * Since: 0.49
	 */
	properties[PROP_DRIVE] = g_param_spec_float ("drive", NULL, "1 winds in, -1 out", -1.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:free:
	 *
	 * Whether the clutch of its drum is open: the rope runs out by itself and holds nothing.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FREE] = g_param_spec_boolean ("free", NULL, "The clutch of its drum is open", FALSE, flags);

	/**
	 * LrgVehicleWinchComponent:target-guid:
	 *
	 * The entity at the other end: one with a body, or below one, or one without, as a `tow-
	 * anchor3d`. Empty: a place in the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The entity at its other end", NULL, flags);

	/**
	 * LrgVehicleWinchComponent:from-x:
	 *
	 * Where it is fastened, x in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_X] = g_param_spec_float ("from-x", NULL, "Its own end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:from-y:
	 *
	 * Where it is fastened, y in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_Y] = g_param_spec_float ("from-y", NULL, "Its own end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:from-z:
	 *
	 * Where it is fastened, z in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_Z] = g_param_spec_float ("from-z", NULL, "Its own end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:to-x:
	 *
	 * Where its other end is, x in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "The other end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:to-y:
	 *
	 * Where its other end is, y in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "The other end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:to-z:
	 *
	 * Where its other end is, z in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "The other end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:pull:
	 *
	 * N that it is made for on the first layer of its drum. 0: 35 600, that of a common winch
	 * for 8000 lb. Another one is that scaled.
	 *
	 * Since: 0.49
	 */
	properties[PROP_PULL] = g_param_spec_float ("pull", NULL, "N that it is made for, 0: 35.6 kN", 0.0f, 1e7f, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:hydraulic:
	 *
	 * Whether it is turned by oil or by a shaft from the gearbox instead of by a battery.
	 *
	 * Since: 0.49
	 */
	properties[PROP_HYDRAULIC] = g_param_spec_boolean ("hydraulic", NULL, "It is turned by oil", FALSE, flags);

	/**
	 * LrgVehicleWinchComponent:rope-length:
	 *
	 * m of rope that are on its drum. 0: what is usual, 28 m for the common one.
	 *
	 * Since: 0.49
	 */
	properties[PROP_ROPE_LENGTH] = g_param_spec_float ("rope-length", NULL, "m on its drum, 0: what is usual", 0.0f, 500.0f, 0.0f, flags);

	/**
	 * LrgVehicleWinchComponent:rope-kind:
	 *
	 * What its rope is made of: `steel` or `synthetic`; `bar` cannot be.
	 *
	 * Since: 0.49
	 */
	properties[PROP_ROPE_KIND] = g_param_spec_enum ("rope-kind", NULL, "What its rope is made of", LRG_TYPE_TOW_LINE_KIND, LRG_TOW_LINE_KIND_STEEL, flags);

	/**
	 * LrgVehicleWinchComponent:falls:
	 *
	 * 2 with a pulley at the target and the hook back at the vehicle: half as fast and twice
	 * as strong.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FALLS] = g_param_spec_uint ("falls", NULL, "How often the rope goes there and back", 1, 16, 1, flags);

	/**
	 * LrgVehicleWinchComponent:gets-hot:
	 *
	 * Whether its motor gets hot, and stops until it has cooled.
	 *
	 * Since: 0.49
	 */
	properties[PROP_GETS_HOT] = g_param_spec_boolean ("gets-hot", NULL, "Its motor gets too hot", FALSE, flags);

	/**
	 * LrgVehicleWinchComponent:radius:
	 *
	 * m: half of what its rope is thick, to look at.
	 *
	 * Since: 0.49
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m, to look at", 0.0001f, 1.0f, 0.004f, flags);

	/**
	 * LrgVehicleWinchComponent:tension:
	 *
	 * N on its rope.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TENSION] = g_param_spec_float ("tension", NULL, "N on its rope", 0.0f, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgVehicleWinchComponent:out:
	 *
	 * m of rope that are off the drum.
	 *
	 * Since: 0.49
	 */
	properties[PROP_OUT] = g_param_spec_float ("out", NULL, "m of rope that are off the drum", 0.0f, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgVehicleWinchComponent:rope-speed:
	 *
	 * m/s that the rope comes in with; less than 0: it goes out.
	 *
	 * Since: 0.49
	 */
	properties[PROP_ROPE_SPEED] = g_param_spec_float ("rope-speed", NULL, "m/s that the rope comes in with", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgVehicleWinchComponent:amps:
	 *
	 * A that it takes from the battery.
	 *
	 * Since: 0.49
	 */
	properties[PROP_AMPS] = g_param_spec_float ("amps", NULL, "A that it takes", 0.0f, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgVehicleWinchComponent:temperature:
	 *
	 * K that its motor is warmer than the air.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K that its motor is warmer than the air", 0.0f, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgVehicleWinchComponent:stalled:
	 *
	 * Whether it is on and does not turn: what it pulls at is too much.
	 *
	 * Since: 0.49
	 */
	properties[PROP_STALLED] = g_param_spec_boolean ("stalled", NULL, "It is on and does not turn", FALSE, shows);

	/**
	 * LrgVehicleWinchComponent:snapped:
	 *
	 * Whether its rope broke.
	 *
	 * Since: 0.49
	 */
	properties[PROP_SNAPPED] = g_param_spec_boolean ("snapped", NULL, "Its rope broke", FALSE, shows);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgVehicleWinchComponent::snapped:
	 * @self: the component
	 * @tension: N that it broke at
	 * @energy: J that were in it
	 *
	 * Its rope broke. It is told after the step in which that was.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_DOUBLE);

	/**
	 * LrgVehicleWinchComponent::torn-out:
	 * @self: the component
	 * @tension: N that it pulled with
	 * @energy: J that were in it
	 *
	 * Its anchor came out. The rope is whole and lies there.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_TORN_OUT] = g_signal_new ("torn-out", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_vehicle_winch_component_init (LrgVehicleWinchComponent *self)
{
	self->kind = LRG_TOW_LINE_KIND_STEEL;
	self->falls = 1;
	self->radius = 0.004f;
}
