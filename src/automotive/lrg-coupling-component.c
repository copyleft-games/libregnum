/* lrg-coupling-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `coupling3d`, see docs/modules/automotive/towing.org.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../save/lrg-save-context.h"
#include "lrg-coupling-component.h"
#include "lrg-tow-gear-private.h"

#define STATE_VERSION 1

struct _LrgCouplingComponent
{
	LrgComponent parent_instance;

	gboolean         locked;
	gboolean         stale;
	gboolean         own_places, plug;
	gfloat           strength;
	LrgCouplingKind  kind;
	LrgCouplingBrake brakes;
	LrgCoupling     *coupling;
	gboolean         ended;         /* it broke in this step */
	TowGear          gear;
	guint            legs_of;       /* the body whose legs are up, */
	LrgPhysicsShape *legs_up;       /* ref: its shape with them up, */
	LrgPhysicsShape *legs_down;     /* ref: and as it was */
	LrgEntity3D     *feet;          /* weak: what is seen of them, and how far that went */
	gfloat           feet_went;
};

static void lrg_coupling_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_coupling_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCouplingComponent, lrg_coupling_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_coupling_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_coupling_component_stateful_init))

enum
{
	PROP_0,
	PROP_LOCKED,
	PROP_TARGET_GUID,
	PROP_FROM_X,
	PROP_FROM_Y,
	PROP_FROM_Z,
	PROP_TO_X,
	PROP_TO_Y,
	PROP_TO_Z,
	PROP_OWN_PLACES,
	PROP_KIND,
	PROP_BRAKE_KIND,
	PROP_STRENGTH,
	PROP_PLUG,
	PROP_HOLDS,
	PROP_BROKEN,
	PROP_TRAILER_BRAKE,
	PROP_PULL,
	PROP_NOSE_LOAD,
	PROP_ANGLE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_BROKEN,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static gboolean
is_locked (LrgCouplingComponent *self)
{
	return self->coupling != NULL && lrg_coupling_is_locked (self->coupling);
}

static gfloat
get_part (LrgCouplingComponent *self,
          gboolean              angle,
          guint                 which)
{
	gdouble is[3] = { 0.0, 0.0, 0.0 };

	if (!is_locked (self))
		return 0.0f;
	if (angle)
	{
		lrg_coupling_get_angles (self->coupling, &is[0], &is[1], &is[2]);
		return (gfloat) (is[which] * 180.0 / G_PI);
	}
	lrg_coupling_get_force (self->coupling, is);
	/* what it does to the vehicle ahead: turned round */
	return (gfloat) -is[which];
}

/* the vehicle that is towed; nullable */
static LrgMotorVehicleComponent *
find_trailer (LrgCouplingComponent *self)
{
	return self->gear.felt[1] != NULL ? self->gear.felt[1] : self->gear.bodies.target != NULL ? _lrg_tow_gear_find_vehicle (self->gear.bodies.target) : NULL;
}

/* what goes through its lines: the brake, and by its plug the lamps */
static void
tell_trailer (LrgCouplingComponent *self,
              gboolean              holds)
{
	LrgMotorVehicleComponent *ahead = _lrg_tow_gear_find_vehicle (lrg_component_get_entity (LRG_COMPONENT (self)));
	LrgMotorVehicleComponent *trailer = find_trailer (self);
	LrgCouplingSpec           spec;
	LrgCarSwitches            has, wants;

	if (trailer == NULL)
		return;
	lrg_coupling_get_spec (self->coupling, &spec);
	if (spec.brake != LRG_COUPLING_BRAKE_NONE)
		g_object_set (trailer, "brake", (gfloat) lrg_coupling_get_brake (self->coupling), NULL);
	if (!self->plug || ahead == NULL)
		return;
	lrg_motor_vehicle_component_get_switches (ahead, &wants);
	lrg_motor_vehicle_component_get_switches (trailer, &has);
	has.lights = holds ? wants.lights : LRG_CAR_LIGHTS_OFF;
	has.indicator = holds ? wants.indicator : 0;
	has.hazard = holds && wants.hazard;
	lrg_motor_vehicle_component_set_switches (trailer, &has);
}

static void
on_broken (LrgCoupling          *coupling,
           LrgCouplingComponent *self)
{
	(void) coupling;
	self->ended = TRUE;
}

static void
move_feet (LrgCouplingComponent *self,
           gfloat                up)
{
	gfloat at[3];

	if (self->feet == NULL)
		return;
	lrg_entity3d_get_position (self->feet, at);
	at[1] += up;
	lrg_entity3d_set_position (self->feet, at);
}

/* another shape for the body of a trailer, whose mass is that of its file */
static gboolean
change_shape (LrgMotorVehicleDef *def,
              LrgDynamicsWorld   *physics,
              guint               body,
              LrgPhysicsShape    *shape)
{
	return lrg_dynamics_world_set_shape (physics, body, shape, NULL) &&
	       lrg_motor_vehicle_def_prepare_body (def, physics, body, NULL);
}

/* The legs a trailer stands on go up behind a tractor, else they dig into the first dip and
 * tear it off.  Asked before every step: a body that was made anew has them down again. */
static void
lift_legs (LrgCouplingComponent *self)
{
	LrgDynamicsWorld           *physics = self->gear.bodies.physics;
	LrgMotorVehicleComponent   *trailer = find_trailer (self);
	LrgMotorVehicleDef         *def = trailer != NULL ? lrg_motor_vehicle_component_get_def (trailer) : NULL;
	LrgPhysicsShape            *is;
	g_autoptr(LrgPhysicsShape)  up = NULL;
	guint                       legs[LRG_MOTOR_VEHICLE_LEGS], n, i, k;
	gfloat                      by = 0.0f;

	n = def != NULL ? lrg_motor_vehicle_def_get_legs (def, legs, &by) : 0;
	if (n == 0)
		return;
	is = lrg_dynamics_world_get_shape (physics, self->gear.other);
	if (is == NULL || is == self->legs_up)
		return;
	up = lrg_physics_shape_new_compound ();
	for (i = 0; i < lrg_physics_shape_get_child_count (is); i++)
	{
		gfloat           at[3], turn[4];
		LrgPhysicsShape *part = lrg_physics_shape_get_child (is, i, at, turn);

		for (k = 0; k < n; k++)
			if (legs[k] == i)
				at[1] += by;
		lrg_physics_shape_compound_add_child (up, part, at, turn);
	}
	if (lrg_physics_shape_get_child_count (up) == 0)
		return;
	/* held before the body lets go of it */
	g_set_object (&self->legs_down, is);
	if (!change_shape (def, physics, self->gear.other, up))
		return;
	g_set_object (&self->legs_up, up);
	self->legs_of = self->gear.other;
	/* the feet are modelled as they are on the road; they were let down only if that was seen */
	if (self->feet_went != 0.0f)
		move_feet (self, -self->feet_went);
	self->feet_went = 0.0f;
}

static void
lower_legs (LrgCouplingComponent *self)
{
	LrgDynamicsWorld         *physics = self->gear.bodies.physics;
	LrgMotorVehicleComponent *trailer = self->legs_up != NULL ? find_trailer (self) : NULL;
	LrgMotorVehicleDef       *def = trailer != NULL ? lrg_motor_vehicle_component_get_def (trailer) : NULL;

	if (def != NULL && physics != NULL && lrg_dynamics_world_get_shape (physics, self->legs_of) == self->legs_up &&
	    change_shape (def, physics, self->legs_of, self->legs_down))
	{
		LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (trailer));

		(void) lrg_motor_vehicle_def_get_legs (def, NULL, &self->feet_went);
		g_set_weak_pointer (&self->feet, entity != NULL ? lrg_entity3d_find_child (entity, "landing-legs", TRUE) : NULL);
		self->feet_went = -self->feet_went;
		move_feet (self, self->feet_went);
	}
	g_clear_object (&self->legs_up);
	g_clear_object (&self->legs_down);
}

/* opens it, and says so to the trailer: @tell, else it is only taken apart here */
static void
open_it (LrgCouplingComponent *self,
         gboolean              tell)
{
	const gboolean held = self->gear.on;

	if (self->coupling != NULL)
		lrg_coupling_unlock (self->coupling);
	if (held && tell)
		tell_trailer (self, FALSE);
	lower_legs (self);
	_lrg_tow_gear_let_go (&self->gear);
}

static void
drop (LrgCouplingComponent *self)
{
	open_it (self, FALSE);
	if (self->coupling != NULL)
		g_signal_handlers_disconnect_by_data (self->coupling, self);
	g_clear_object (&self->coupling);
	self->ended = FALSE;
}

/* where the two are fastened, by their files or by its own properties */
static gboolean
find_two (LrgCouplingComponent *self,
          guint                *body,
          guint                *other,
          gfloat                place[2][3],
          LrgCouplingSpec      *spec)
{
	LrgMotorVehicleComponent *ahead, *trailer;
	LrgMotorVehicleDef       *def;
	gfloat                    at[3];

	if (!_lrg_tow_gear_find (&self->gear, LRG_COMPONENT (self), self->gear.from, self->gear.to, body, other, place) || *other == LRG_DYNAMICS_WORLD_BODY)
		return FALSE;
	lrg_coupling_spec_init (spec, self->kind, MAX ((gdouble) lrg_dynamics_world_get_mass (self->gear.bodies.physics, *body), 1.0),
	                        MAX ((gdouble) lrg_dynamics_world_get_mass (self->gear.bodies.physics, *other), 1.0));
	lrg_coupling_spec_set_brake (spec, self->brakes);
	ahead = _lrg_tow_gear_find_vehicle (lrg_component_get_entity (LRG_COMPONENT (self)));
	trailer = _lrg_tow_gear_find_vehicle (self->gear.bodies.target);
	def = ahead != NULL ? lrg_motor_vehicle_component_get_def (ahead) : NULL;
	if (def != NULL && lrg_motor_vehicle_def_get_tows (def, at, NULL) && !self->own_places)
		memcpy (place[0], at, sizeof at);
	def = trailer != NULL ? lrg_motor_vehicle_component_get_def (trailer) : NULL;
	if (def != NULL && lrg_motor_vehicle_def_get_towed (def, at, NULL))
	{
		(void) lrg_motor_vehicle_def_get_towed (def, NULL, spec);
		if (!self->own_places)
			memcpy (place[1], at, sizeof at);
	}
	if (self->strength > 0.0f)
	{
		/* what is said here is of the whole coupling: it bends off as much later as it tears */
		spec->moment *= (gdouble) self->strength / spec->strength;
		spec->strength = (gdouble) self->strength;
	}
	return TRUE;
}

static gboolean
hook (LrgCouplingComponent   *self,
      guint                   body,
      guint                   other,
      gfloat                  place[2][3],
      const LrgCouplingSpec  *spec,
      gboolean                anyhow,
      GError                **error)
{
	if (self->gear.on)
		open_it (self, FALSE);
	if (self->coupling == NULL)
	{
		self->coupling = lrg_coupling_new (spec, error);
		if (self->coupling == NULL)
			return FALSE;
		g_signal_connect (self->coupling, "broken", G_CALLBACK (on_broken), self);
	}
	if (!(anyhow ? _lrg_coupling_lock_anyhow : lrg_coupling_lock) (self->coupling, self->gear.bodies.physics, body, place[0], other, place[1], error))
		return FALSE;
	_lrg_tow_gear_hold (&self->gear, LRG_COMPONENT (self), body, other, place);
	return TRUE;
}

/* somebody said something else: a new one */
static void
settle (LrgCouplingComponent *self)
{
	if (!self->stale)
		return;
	drop (self);
	g_clear_pointer (&self->gear.saved, g_bytes_unref);
	self->stale = self->gear.said = FALSE;
}

/* what hangs on what, before a step */
static void
look_after_hook (LrgCouplingComponent *self)
{
	g_autoptr(GError) error = NULL;
	LrgCouplingSpec   spec;
	gfloat            place[2][3];
	guint             body, other;

	settle (self);
	if (!self->locked)
	{
		g_clear_pointer (&self->gear.saved, g_bytes_unref);
		open_it (self, TRUE);
		if (self->coupling != NULL)
			lrg_coupling_mend (self->coupling);
		return;
	}
	if (!find_two (self, &body, &other, place, &spec))
	{
		_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
		open_it (self, FALSE);
		return;
	}
	if (self->gear.on && (self->gear.body != body || self->gear.other != other))
	{
		_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
		open_it (self, FALSE);
	}
	_lrg_tow_gear_put_saved (&self->gear, LRG_SIM_STATEFUL (self));
	if (self->gear.on || self->gear.said || (self->coupling != NULL && lrg_coupling_is_broken (self->coupling)))
		return;
	if (!hook (self, body, other, place, &spec, FALSE, &error) && !g_error_matches (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_REACH))
	{
		/* too far or too much aslant is no fault: it waits */
		self->gear.said = TRUE;
		g_warning ("coupling3d: %s", error->message);
	}
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgCouplingComponent     *self = LRG_COUPLING_COMPONENT (client);
	LrgMotorVehicleComponent *ahead;
	gfloat                    pedal = 0.0f, hand = 0.0f;

	self->gear.bodies.physics = physics;
	look_after_hook (self);
	if (!self->gear.on)
		return;
	ahead = _lrg_tow_gear_find_vehicle (lrg_component_get_entity (LRG_COMPONENT (self)));
	if (ahead != NULL)
		g_object_get (ahead, "brake", &pedal, "hand-brake", &hand, NULL);
	lrg_coupling_step (self->coupling, (gdouble) pedal, (gdouble) hand, (gdouble) dt);
	tell_trailer (self, lrg_coupling_is_locked (self->coupling));
	if (lrg_coupling_is_locked (self->coupling))
		lift_legs (self);
	else
	{
		lower_legs (self);
		_lrg_tow_gear_let_go (&self->gear);
	}
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (client);
	const gboolean        ended = self->ended;

	(void) physics;
	(void) dt;
	self->ended = FALSE;
	/* who is told may take the entity away */
	if (ended)
		g_signal_emit (self, signals[SIGNAL_BROKEN], 0);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (client);

	(void) before;
	(void) now;
	_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
	drop (self);
}

static const LrgPhysicsClientClass towing_client = { client_physics_changed, client_pre_step, client_post_step, NULL };

static void
lrg_coupling_component_world_entered (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (component);

	self->gear.bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &towing_client);
}

static void
lrg_coupling_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	drop (self);
	_lrg_make_forget_target (&self->gear.bodies);
	self->gear.bodies.world = NULL;
	self->gear.bodies.physics = NULL;
}

/* ==== saving ==== */

static void
lrg_coupling_component_save_state (LrgSimStateful *stateful,
                                   LrgStateBuffer *buffer)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (self->locked ? 1u : 0u) | (self->coupling != NULL ? 2u : 0u));
	_lrg_tow_gear_write (&self->gear, buffer);
	if (self->coupling != NULL)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->coupling), buffer);
}

static gboolean
lrg_coupling_component_load_state (LrgSimStateful  *stateful,
                                   LrgStateBuffer  *buffer,
                                   GError         **error)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (stateful);
	const guint32         version = lrg_state_buffer_read_uint32 (buffer);
	const guint32         bits = lrg_state_buffer_read_uint32 (buffer);
	LrgCouplingSpec       spec;
	gboolean              on;
	gfloat                place[2][3], now[2][3];
	guint                 body, other;

	settle (self);
	if (!_lrg_tow_gear_read (buffer, &on, place, error))
		return FALSE;
	if (self->gear.bodies.physics == NULL && self->gear.bodies.world != NULL)
		self->gear.bodies.physics = lrg_world3d_get_physics (self->gear.bodies.world);
	/* it broke or was never closed: which trailer that would be does not matter */
	if (version != STATE_VERSION || (bits & ~3u) != 0 || (on && (bits & 2u) == 0) || ((bits & 2u) != 0 && !find_two (self, &body, &other, now, &spec)))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this coupling, or one of the two is not there");
		return FALSE;
	}
	if ((bits & 2u) == 0)
		drop (self);
	else if (on)
	{
		if (!self->gear.on || self->gear.body != body || self->gear.other != other || memcmp (place, self->gear.place, sizeof place) != 0)
		{
			/* a broken one would not close, and what is loaded may be from before that */
			if (self->coupling != NULL)
				lrg_coupling_mend (self->coupling);
			if (!hook (self, body, other, place, &spec, TRUE, error))
				return FALSE;
		}
	}
	else
	{
		open_it (self, FALSE);
		if (self->coupling == NULL)
		{
			self->coupling = lrg_coupling_new (&spec, error);
			if (self->coupling == NULL)
				return FALSE;
			g_signal_connect (self->coupling, "broken", G_CALLBACK (on_broken), self);
		}
	}
	if ((bits & 2u) != 0 && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->coupling), buffer, error))
		return FALSE;
	self->locked = (bits & 1u) != 0;
	self->ended = FALSE;
	return TRUE;
}

static const gchar *
lrg_coupling_component_get_state_id (LrgSimStateful *stateful)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (stateful);

	return _lrg_make_save_id (LRG_COMPONENT (self), "coupling", &self->gear.save_id);
}

static void
lrg_coupling_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_coupling_component_get_state_id;
	iface->save_state = lrg_coupling_component_save_state;
	iface->load_state = lrg_coupling_component_load_state;
}

static const gchar *
lrg_coupling_component_get_save_id (LrgSaveable *saveable)
{
	return lrg_coupling_component_get_state_id (LRG_SIM_STATEFUL (saveable));
}

static gboolean
lrg_coupling_component_save (LrgSaveable     *saveable,
                             LrgSaveContext  *context,
                             GError         **error)
{
	(void) error;
	return _lrg_tow_gear_save (&LRG_COUPLING_COMPONENT (saveable)->gear, LRG_SIM_STATEFUL (saveable), context);
}

static gboolean
lrg_coupling_component_load (LrgSaveable     *saveable,
                             LrgSaveContext  *context,
                             GError         **error)
{
	(void) error;
	settle (LRG_COUPLING_COMPONENT (saveable));
	return _lrg_tow_gear_load (&LRG_COUPLING_COMPONENT (saveable)->gear, context);
}

static void
lrg_coupling_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_coupling_component_get_save_id;
	iface->save = lrg_coupling_component_save;
	iface->load = lrg_coupling_component_load;
}

LrgMotorVehicleComponent *
_lrg_coupling_component_get_held (LrgCouplingComponent *self,
                                  gfloat                place[2][3])
{
	if (!self->gear.on || !is_locked (self))
		return NULL;
	memcpy (place, self->gear.place, sizeof self->gear.place);
	return find_trailer (self);
}

LrgCoupling *
lrg_coupling_component_get_coupling (LrgCouplingComponent *self)
{
	g_return_val_if_fail (LRG_IS_COUPLING_COMPONENT (self), NULL);

	return self->coupling;
}

/* ==== the object ==== */

LrgCouplingComponent *
lrg_coupling_component_new (void)
{
	return g_object_new (LRG_TYPE_COUPLING_COMPONENT, NULL);
}

static void
lrg_coupling_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LOCKED: g_value_set_boolean (value, self->locked); break;
	case PROP_TARGET_GUID: g_value_set_string (value, self->gear.guid); break;
	case PROP_FROM_X: g_value_set_float (value, self->gear.from[0]); break;
	case PROP_FROM_Y: g_value_set_float (value, self->gear.from[1]); break;
	case PROP_FROM_Z: g_value_set_float (value, self->gear.from[2]); break;
	case PROP_TO_X: g_value_set_float (value, self->gear.to[0]); break;
	case PROP_TO_Y: g_value_set_float (value, self->gear.to[1]); break;
	case PROP_TO_Z: g_value_set_float (value, self->gear.to[2]); break;
	case PROP_OWN_PLACES: g_value_set_boolean (value, self->own_places); break;
	case PROP_KIND: g_value_set_enum (value, self->kind); break;
	case PROP_BRAKE_KIND: g_value_set_enum (value, self->brakes); break;
	case PROP_STRENGTH: g_value_set_float (value, self->strength); break;
	case PROP_PLUG: g_value_set_boolean (value, self->plug); break;
	case PROP_HOLDS: g_value_set_boolean (value, is_locked (self)); break;
	case PROP_BROKEN: g_value_set_boolean (value, self->coupling != NULL && lrg_coupling_is_broken (self->coupling)); break;
	case PROP_TRAILER_BRAKE: g_value_set_float (value, self->coupling != NULL ? (gfloat) lrg_coupling_get_brake (self->coupling) : 0.0f); break;
	case PROP_PULL: g_value_set_float (value, get_part (self, FALSE, 0)); break;
	case PROP_NOSE_LOAD: g_value_set_float (value, get_part (self, FALSE, 1)); break;
	case PROP_ANGLE: g_value_set_float (value, get_part (self, TRUE, 0)); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_coupling_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_LOCKED: self->locked = g_value_get_boolean (value); break;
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
	case PROP_OWN_PLACES: self->own_places = g_value_get_boolean (value); self->stale = TRUE; break;
	case PROP_KIND: self->kind = (LrgCouplingKind) g_value_get_enum (value); self->stale = TRUE; break;
	case PROP_BRAKE_KIND: self->brakes = (LrgCouplingBrake) g_value_get_enum (value); self->stale = TRUE; break;
	case PROP_STRENGTH: self->strength = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_PLUG: self->plug = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_coupling_component_finalize (GObject *object)
{
	LrgCouplingComponent *self = LRG_COUPLING_COMPONENT (object);

	drop (self);
	g_clear_object (&self->legs_up);
	g_clear_object (&self->legs_down);
	g_clear_weak_pointer (&self->feet);
	_lrg_tow_gear_clear (&self->gear);
	G_OBJECT_CLASS (lrg_coupling_component_parent_class)->finalize (object);
}

static void
lrg_coupling_component_class_init (LrgCouplingComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS, shows = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_coupling_component_finalize;
	object_class->get_property = lrg_coupling_component_get_property;
	object_class->set_property = lrg_coupling_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_coupling_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_coupling_component_world_exited;

	/**
	 * LrgCouplingComponent:locked:
	 *
	 * Whether it holds. While the trailer is too far away for that, it closes as soon as it
	 * comes near enough. Off and on again mends one that broke.
	 *
	 * Since: 0.49
	 */
	properties[PROP_LOCKED] = g_param_spec_boolean ("locked", NULL, "It holds, or closes as soon as it can", TRUE, flags);

	/**
	 * LrgCouplingComponent:target-guid:
	 *
	 * The entity at the other end: one with a body, or below one, or one without, as a `tow-
	 * anchor3d`. Empty: a place in the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The entity at its other end", NULL, flags);

	/**
	 * LrgCouplingComponent:from-x:
	 *
	 * Where it is fastened, x in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_X] = g_param_spec_float ("from-x", NULL, "Its own end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgCouplingComponent:from-y:
	 *
	 * Where it is fastened, y in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_Y] = g_param_spec_float ("from-y", NULL, "Its own end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgCouplingComponent:from-z:
	 *
	 * Where it is fastened, z in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_Z] = g_param_spec_float ("from-z", NULL, "Its own end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgCouplingComponent:to-x:
	 *
	 * Where its other end is, x in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "The other end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgCouplingComponent:to-y:
	 *
	 * Where its other end is, y in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "The other end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgCouplingComponent:to-z:
	 *
	 * Where its other end is, z in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "The other end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgCouplingComponent:own-places:
	 *
	 * Whether `from-x` to `to-z` say where the two are fastened. Otherwise the vehicle files
	 * do, with `tows` and `towed`, and these are for things that have none.
	 *
	 * Since: 0.49
	 */
	properties[PROP_OWN_PLACES] = g_param_spec_boolean ("own-places", NULL, "The places here count, not those of the vehicle files", FALSE, flags);

	/**
	 * LrgCouplingComponent:kind:
	 *
	 * `ball`, `drawbar` or `fifth-wheel`, for a trailer whose file does not say it.
	 *
	 * Since: 0.49
	 */
	properties[PROP_KIND] = g_param_spec_enum ("kind", NULL, "What it is, where no file says so", LRG_TYPE_COUPLING_KIND, LRG_COUPLING_KIND_BALL, flags);

	/**
	 * LrgCouplingComponent:brake-kind:
	 *
	 * `none`, `overrun`, `electric` or `air`, for a trailer whose file does not say it.
	 *
	 * Since: 0.49
	 */
	properties[PROP_BRAKE_KIND] = g_param_spec_enum ("brake-kind", NULL, "How the trailer brakes, where no file says so", LRG_TYPE_COUPLING_BRAKE, LRG_COUPLING_BRAKE_NONE, flags);

	/**
	 * LrgCouplingComponent:strength:
	 *
	 * N that it breaks at. 0: what the file says, or else what is usual for the masses.
	 *
	 * Since: 0.49
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "N that it breaks at, 0: what is usual", 0.0f, 1e9f, 0.0f, flags);

	/**
	 * LrgCouplingComponent:plug:
	 *
	 * Whether lights, indicators and hazard lights are passed on to a trailer that is a
	 * `motor-vehicle3d`.
	 *
	 * Since: 0.49
	 */
	properties[PROP_PLUG] = g_param_spec_boolean ("plug", NULL, "The lamps of the trailer are connected", TRUE, flags);

	/**
	 * LrgCouplingComponent:holds:
	 *
	 * Whether it holds a trailer now.
	 *
	 * Since: 0.49
	 */
	properties[PROP_HOLDS] = g_param_spec_boolean ("holds", NULL, "It holds a trailer", FALSE, shows);

	/**
	 * LrgCouplingComponent:broken:
	 *
	 * Whether it broke.
	 *
	 * Since: 0.49
	 */
	properties[PROP_BROKEN] = g_param_spec_boolean ("broken", NULL, "It broke", FALSE, shows);

	/**
	 * LrgCouplingComponent:trailer-brake:
	 *
	 * Share of its brakes that the trailer is told to use.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TRAILER_BRAKE] = g_param_spec_float ("trailer-brake", NULL, "Share that the trailer brakes with", 0.0f, 1.0f, 0.0f, shows);

	/**
	 * LrgCouplingComponent:pull:
	 *
	 * N that it pulls the trailer ahead with; less than 0: the trailer pushes.
	 *
	 * Since: 0.49
	 */
	properties[PROP_PULL] = g_param_spec_float ("pull", NULL, "N that it pulls the trailer with", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgCouplingComponent:nose-load:
	 *
	 * N that the trailer rests on it with; less than 0: it lifts.
	 *
	 * Since: 0.49
	 */
	properties[PROP_NOSE_LOAD] = g_param_spec_float ("nose-load", NULL, "N that the trailer rests on it", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgCouplingComponent:angle:
	 *
	 * Degrees that the trailer is turned to the left of the vehicle ahead; near 90 the rig is
	 * jack-knifed.
	 *
	 * Since: 0.49
	 */
	properties[PROP_ANGLE] = g_param_spec_float ("angle", NULL, "Degrees that the trailer stands to the side", -360.0f, 360.0f, 0.0f, shows);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgCouplingComponent::broken:
	 * @self: the component
	 *
	 * It broke. It is told after the step in which that was; the trailer brakes by itself
	 * where it can.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_BROKEN] = g_signal_new ("broken", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                G_TYPE_NONE, 0);
}

static void
lrg_coupling_component_init (LrgCouplingComponent *self)
{
	self->locked = TRUE;
	self->plug = TRUE;
	self->kind = LRG_COUPLING_KIND_BALL;
	self->brakes = LRG_COUPLING_BRAKE_NONE;
}
