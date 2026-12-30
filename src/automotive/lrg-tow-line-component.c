/* lrg-tow-line-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `tow-line3d`, see docs/modules/automotive/towing.org.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../save/lrg-save-context.h"
#include "lrg-tow-line-component.h"
#include "lrg-tow-anchor-component.h"
#include "lrg-tow-gear-private.h"

#define STATE_VERSION 1

struct _LrgTowLineComponent
{
	LrgComponent parent_instance;

	gboolean       hooked;
	gboolean       stale;         /* somebody said something else: a new one */
	LrgTowLineKind kind;
	gfloat         length, strength, stretch, tighten, radius;
	guint          falls;
	LrgTowLine    *line;
	guint          ended;         /* it snapped, 1, or its anchor came out, 2, in this step */
	gdouble        ended_with[2]; /* N and J */
	TowGear        gear;
};

static void lrg_tow_line_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_tow_line_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTowLineComponent, lrg_tow_line_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_tow_line_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_tow_line_component_stateful_init))

enum
{
	PROP_0,
	PROP_HOOKED,
	PROP_KIND,
	PROP_TARGET_GUID,
	PROP_FROM_X,
	PROP_FROM_Y,
	PROP_FROM_Z,
	PROP_TO_X,
	PROP_TO_Y,
	PROP_TO_Z,
	PROP_LENGTH,
	PROP_STRENGTH,
	PROP_STRETCH,
	PROP_FALLS,
	PROP_TIGHTEN,
	PROP_RADIUS,
	PROP_TENSION,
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

static void
on_snapped (LrgTowLine          *line,
            gdouble              tension,
            gdouble              energy,
            LrgTowLineComponent *self)
{
	(void) line;
	/* the world is in the middle of a step: it is told after that */
	self->ended = 1;
	self->ended_with[0] = tension;
	self->ended_with[1] = energy;
}

static void
on_torn_out (LrgTowLine          *line,
             gdouble              tension,
             gdouble              energy,
             LrgTowLineComponent *self)
{
	(void) line;
	self->ended = 2;
	self->ended_with[0] = tension;
	self->ended_with[1] = energy;
}

static void
drop (LrgTowLineComponent *self)
{
	if (self->line != NULL)
	{
		g_signal_handlers_disconnect_by_data (self->line, self);
		if (self->gear.bodies.physics != NULL)
			(void) lrg_dynamics_world_remove_constraint (self->gear.bodies.physics, LRG_PHYSICS_CONSTRAINT (self->line));
		g_clear_object (&self->line);
	}
	self->ended = 0;
	_lrg_tow_gear_let_go (&self->gear);
}

/* @place: where it is fastened to the two bodies */
static gboolean
hook (LrgTowLineComponent  *self,
      guint                 body,
      guint                 other,
      gfloat                place[2][3],
      GError              **error)
{
	LrgDynamicsWorld      *physics = self->gear.bodies.physics;
	LrgTowAnchorComponent *anchor = NULL;
	LrgTowLineSpec         spec;
	g_autoptr(LrgTowLine)  line = NULL;
	gdouble                a[3], b[3], apart = 0.0;
	guint                  k;

	_lrg_make_body_point (&self->gear.bodies, body, place[0], a);
	_lrg_make_body_point (&self->gear.bodies, other, place[1], b);
	for (k = 0; k < 3; k++)
		apart += (a[k] - b[k]) * (a[k] - b[k]);
	apart = MAX (sqrt (apart) * self->falls, 0.05);
	lrg_tow_line_spec_init (&spec, self->kind, self->length > 0.0f ? (gdouble) self->length : apart);
	if (self->strength > 0.0f)
		spec.strength = (gdouble) self->strength;
	if (self->stretch > 0.0f)
		spec.stretch = (gdouble) self->stretch;
	spec.falls = self->falls;
	line = lrg_tow_line_new (&spec, body, place[0], other, place[1], error);
	if (line == NULL)
		return FALSE;
	if (self->tighten > 0.0f && !lrg_tow_line_tighten (line, physics, (gdouble) self->tighten, error))
		return FALSE;
	if (other == LRG_DYNAMICS_WORLD_BODY && self->gear.bodies.target != NULL)
		anchor = (LrgTowAnchorComponent *) lrg_entity3d_get_component (self->gear.bodies.target, LRG_TYPE_TOW_ANCHOR_COMPONENT);
	if (anchor != NULL && lrg_tow_anchor_component_get_anchor (anchor) != NULL)
		(void) lrg_tow_line_set_anchor (line, lrg_tow_anchor_component_get_anchor (anchor));
	if (!lrg_dynamics_world_add_constraint (physics, LRG_PHYSICS_CONSTRAINT (line), NULL, error))
		return FALSE;
	drop (self);
	g_signal_connect (line, "snapped", G_CALLBACK (on_snapped), self);
	g_signal_connect (line, "torn-out", G_CALLBACK (on_torn_out), self);
	self->line = g_steal_pointer (&line);
	_lrg_tow_gear_hold (&self->gear, LRG_COMPONENT (self), body, other, place);
	return TRUE;
}

/* somebody said something else: a new one */
static void
settle (LrgTowLineComponent *self)
{
	if (!self->stale)
		return;
	drop (self);
	g_clear_pointer (&self->gear.saved, g_bytes_unref);
	self->stale = self->gear.said = FALSE;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (client);
	g_autoptr(GError)    error = NULL;
	gfloat               place[2][3];
	guint                body, other;

	(void) dt;
	self->gear.bodies.physics = physics;
	if (!self->hooked)
	{
		g_clear_pointer (&self->gear.saved, g_bytes_unref);
		drop (self);
		return;
	}
	if (!_lrg_tow_gear_find (&self->gear, LRG_COMPONENT (self), self->gear.from, self->gear.to, &body, &other, place))
	{
		/* a body that is gone; it may come back */
		_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
		drop (self);
		return;
	}
	settle (self);
	if (self->line != NULL && (self->gear.body != body || self->gear.other != other))
	{
		/* it was made anew: the same rope at the other one */
		_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
		drop (self);
	}
	_lrg_tow_gear_put_saved (&self->gear, LRG_SIM_STATEFUL (self));
	if (self->line == NULL && !self->gear.said && !hook (self, body, other, place, &error))
	{
		self->gear.said = TRUE;
		g_warning ("tow-line3d: %s", error->message);
	}
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (client);
	const guint          ended = self->ended;

	(void) physics;
	(void) dt;
	if (self->line == NULL)
		return;
	_lrg_tow_gear_lead_anchor (&self->gear, self->line);
	self->ended = 0;
	/* the last thing that is done: who is told may take the entity away */
	if (ended != 0)
		g_signal_emit (self, signals[ended == 1 ? SIGNAL_SNAPPED : SIGNAL_TORN_OUT], 0, self->ended_with[0], self->ended_with[1]);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (client);

	(void) before;
	(void) now;
	_lrg_tow_gear_keep (&self->gear, LRG_SIM_STATEFUL (self));
	drop (self);
}

static const LrgPhysicsClientClass towing_client = { client_physics_changed, client_pre_step, client_post_step, NULL };

static void
lrg_tow_line_component_world_entered (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (component);

	self->gear.bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &towing_client);
}

static void
lrg_tow_line_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	drop (self);
	_lrg_make_forget_target (&self->gear.bodies);
	self->gear.bodies.world = NULL;
	self->gear.bodies.physics = NULL;
}

static void
lrg_tow_line_component_late_update (LrgComponent *component,
                                    gfloat        delta)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (component);

	(void) delta;
	_lrg_tow_gear_draw (&self->gear, component, self->line, (gdouble) self->radius);
}

/* ==== saving ==== */

static void
lrg_tow_line_component_save_state (LrgSimStateful *stateful,
                                   LrgStateBuffer *buffer)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_boolean (buffer, self->hooked);
	_lrg_tow_gear_write (&self->gear, buffer);
	if (self->gear.on)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->line), buffer);
}

static gboolean
lrg_tow_line_component_load_state (LrgSimStateful  *stateful,
                                   LrgStateBuffer  *buffer,
                                   GError         **error)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (stateful);
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const gboolean       hooked = lrg_state_buffer_read_boolean (buffer);
	gboolean             on;
	gfloat               place[2][3], now[2][3];
	guint                body, other;

	settle (self);
	if (!_lrg_tow_gear_read (buffer, &on, place, error))
		return FALSE;
	if (self->gear.bodies.physics == NULL && self->gear.bodies.world != NULL)
		self->gear.bodies.physics = lrg_world3d_get_physics (self->gear.bodies.world);
	if (version != STATE_VERSION || (on && !_lrg_tow_gear_find (&self->gear, LRG_COMPONENT (self), self->gear.from, self->gear.to, &body, &other, now)))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this rope, or what it hangs on is not there");
		return FALSE;
	}
	if (on && (self->line == NULL || self->gear.body != body || self->gear.other != other || memcmp (place, self->gear.place, sizeof place) != 0) &&
	    !hook (self, body, other, place, error))
		return FALSE;
	if (on && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->line), buffer, error))
		return FALSE;
	if (!on)
		drop (self);
	self->hooked = hooked;
	self->ended = 0;
	return TRUE;
}

static const gchar *
lrg_tow_line_component_get_state_id (LrgSimStateful *stateful)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (stateful);

	return _lrg_make_save_id (LRG_COMPONENT (self), "tow-line", &self->gear.save_id);
}

static void
lrg_tow_line_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_tow_line_component_get_state_id;
	iface->save_state = lrg_tow_line_component_save_state;
	iface->load_state = lrg_tow_line_component_load_state;
}

static const gchar *
lrg_tow_line_component_get_save_id (LrgSaveable *saveable)
{
	return lrg_tow_line_component_get_state_id (LRG_SIM_STATEFUL (saveable));
}

static gboolean
lrg_tow_line_component_save (LrgSaveable     *saveable,
                             LrgSaveContext  *context,
                             GError         **error)
{
	(void) error;
	return _lrg_tow_gear_save (&LRG_TOW_LINE_COMPONENT (saveable)->gear, LRG_SIM_STATEFUL (saveable), context);
}

static gboolean
lrg_tow_line_component_load (LrgSaveable     *saveable,
                             LrgSaveContext  *context,
                             GError         **error)
{
	(void) error;
	settle (LRG_TOW_LINE_COMPONENT (saveable));
	return _lrg_tow_gear_load (&LRG_TOW_LINE_COMPONENT (saveable)->gear, context);
}

static void
lrg_tow_line_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_tow_line_component_get_save_id;
	iface->save = lrg_tow_line_component_save;
	iface->load = lrg_tow_line_component_load;
}

LrgTowLine *
lrg_tow_line_component_get_line (LrgTowLineComponent *self)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE_COMPONENT (self), NULL);

	return self->line;
}

/* ==== the object ==== */

LrgTowLineComponent *
lrg_tow_line_component_new (void)
{
	return g_object_new (LRG_TYPE_TOW_LINE_COMPONENT, NULL);
}

static void
lrg_tow_line_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_HOOKED: g_value_set_boolean (value, self->hooked); break;
	case PROP_KIND: g_value_set_enum (value, self->kind); break;
	case PROP_TARGET_GUID: g_value_set_string (value, self->gear.guid); break;
	case PROP_FROM_X: g_value_set_float (value, self->gear.from[0]); break;
	case PROP_FROM_Y: g_value_set_float (value, self->gear.from[1]); break;
	case PROP_FROM_Z: g_value_set_float (value, self->gear.from[2]); break;
	case PROP_TO_X: g_value_set_float (value, self->gear.to[0]); break;
	case PROP_TO_Y: g_value_set_float (value, self->gear.to[1]); break;
	case PROP_TO_Z: g_value_set_float (value, self->gear.to[2]); break;
	case PROP_LENGTH: g_value_set_float (value, self->length); break;
	case PROP_STRENGTH: g_value_set_float (value, self->strength); break;
	case PROP_STRETCH: g_value_set_float (value, self->stretch); break;
	case PROP_FALLS: g_value_set_uint (value, self->falls); break;
	case PROP_TIGHTEN: g_value_set_float (value, self->tighten); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_TENSION: g_value_set_float (value, self->line != NULL ? (gfloat) lrg_tow_line_get_tension (self->line) : 0.0f); break;
	case PROP_SNAPPED: g_value_set_boolean (value, self->line != NULL && lrg_tow_line_is_snapped (self->line)); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tow_line_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_HOOKED: self->hooked = g_value_get_boolean (value); break;
	case PROP_KIND: self->kind = (LrgTowLineKind) g_value_get_enum (value); self->stale = TRUE; break;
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
	case PROP_LENGTH: self->length = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_STRENGTH: self->strength = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_STRETCH: self->stretch = g_value_get_float (value); self->stale = TRUE; break;
	case PROP_FALLS: self->falls = g_value_get_uint (value); self->stale = TRUE; break;
	case PROP_TIGHTEN: self->tighten = g_value_get_float (value); break;
	case PROP_RADIUS: self->radius = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tow_line_component_finalize (GObject *object)
{
	LrgTowLineComponent *self = LRG_TOW_LINE_COMPONENT (object);

	drop (self);
	_lrg_tow_gear_clear (&self->gear);
	G_OBJECT_CLASS (lrg_tow_line_component_parent_class)->finalize (object);
}

static void
lrg_tow_line_component_class_init (LrgTowLineComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS, shows = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_tow_line_component_finalize;
	object_class->get_property = lrg_tow_line_component_get_property;
	object_class->set_property = lrg_tow_line_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_tow_line_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_tow_line_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_tow_line_component_late_update;

	/**
	 * LrgTowLineComponent:hooked:
	 *
	 * Whether it is hooked on. Off and on again puts a new one there, also after it snapped or
	 * its anchor came out.
	 *
	 * Since: 0.49
	 */
	properties[PROP_HOOKED] = g_param_spec_boolean ("hooked", NULL, "It is hooked on", TRUE, flags);

	/**
	 * LrgTowLineComponent:kind:
	 *
	 * What it is: `kinetic`, `strap`, `synthetic`, `steel`, `chain`, `lashing` or `bar`.
	 *
	 * Since: 0.49
	 */
	properties[PROP_KIND] = g_param_spec_enum ("kind", NULL, "What it is", LRG_TYPE_TOW_LINE_KIND, LRG_TOW_LINE_KIND_STRAP, flags);

	/**
	 * LrgTowLineComponent:target-guid:
	 *
	 * The entity at the other end: one with a body, or below one, or one without, as a `tow-
	 * anchor3d`. Empty: a place in the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The entity at its other end", NULL, flags);

	/**
	 * LrgTowLineComponent:from-x:
	 *
	 * Where it is fastened, x in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_X] = g_param_spec_float ("from-x", NULL, "Its own end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgTowLineComponent:from-y:
	 *
	 * Where it is fastened, y in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_Y] = g_param_spec_float ("from-y", NULL, "Its own end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgTowLineComponent:from-z:
	 *
	 * Where it is fastened, z in metres, in the space of its entity.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FROM_Z] = g_param_spec_float ("from-z", NULL, "Its own end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgTowLineComponent:to-x:
	 *
	 * Where its other end is, x in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "The other end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgTowLineComponent:to-y:
	 *
	 * Where its other end is, y in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "The other end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgTowLineComponent:to-z:
	 *
	 * Where its other end is, z in metres, in the space of the target, or of the level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "The other end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgTowLineComponent:length:
	 *
	 * m. 0: as far as its ends are apart when it is hooked on.
	 *
	 * Since: 0.49
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "m, 0: as far as its ends are apart", 0.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgTowLineComponent:strength:
	 *
	 * N that it breaks at. 0: what is usual for its kind.
	 *
	 * Since: 0.49
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "N that it breaks at, 0: what is usual", 0.0f, 1e9f, 0.0f, flags);

	/**
	 * LrgTowLineComponent:stretch:
	 *
	 * Share of its length that it is longer by when it breaks. 0: what is usual for its kind.
	 *
	 * Since: 0.49
	 */
	properties[PROP_STRETCH] = g_param_spec_float ("stretch", NULL, "Share that it is longer when it breaks, 0: what is usual", 0.0f, 2.0f, 0.0f, flags);

	/**
	 * LrgTowLineComponent:falls:
	 *
	 * 1 for a rope from here to there, 2 for one that is led over a pulley and back: half the
	 * way and twice the pull.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FALLS] = g_param_spec_uint ("falls", NULL, "How often it goes there and back", 1, 16, 1, flags);

	/**
	 * LrgTowLineComponent:tighten:
	 *
	 * N that it is tightened with when it is hooked on, as the ratchet of a lashing does. Then
	 * `length` is not asked.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TIGHTEN] = g_param_spec_float ("tighten", NULL, "N that it is tightened with", 0.0f, 1e9f, 0.0f, flags);

	/**
	 * LrgTowLineComponent:radius:
	 *
	 * m: half of what it is thick, to look at.
	 *
	 * Since: 0.49
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m, to look at", 0.0001f, 1.0f, 0.012f, flags);

	/**
	 * LrgTowLineComponent:tension:
	 *
	 * N that it pulls with; less than 0 for a bar that pushes.
	 *
	 * Since: 0.49
	 */
	properties[PROP_TENSION] = g_param_spec_float ("tension", NULL, "N that it pulls with", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgTowLineComponent:snapped:
	 *
	 * Whether it broke.
	 *
	 * Since: 0.49
	 */
	properties[PROP_SNAPPED] = g_param_spec_boolean ("snapped", NULL, "It broke", FALSE, shows);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgTowLineComponent::snapped:
	 * @self: the component
	 * @tension: N that it broke at
	 * @energy: J that were in it, and that now throw its ends about
	 *
	 * It broke. It is told after the step in which that was, so the handler may do anything.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_DOUBLE);

	/**
	 * LrgTowLineComponent::torn-out:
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
lrg_tow_line_component_init (LrgTowLineComponent *self)
{
	self->hooked = TRUE;
	self->kind = LRG_TOW_LINE_KIND_STRAP;
	self->falls = 1;
	self->radius = 0.012f;
}
