/* lrg-track-drive-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tracks below a body of a level.
 */

#include "config.h"

#include <string.h>

#include "../physics/lrg-body-state-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-drive-private.h"
#include "lrg-track-drive-component.h"
#include "lrg-vehicle-systems.h"

#define STATE_VERSION 1u

/* numbers of the tracks that a level can say; less than 0: by the mass */
enum
{
	LENGTH,
	WIDTH,
	GAUGE,
	RISE,
	GRIP,
	ROLLING,
	PULL,
	MOST_SPEED,
	POWER,
	N_SAID
};

struct _LrgTrackDriveComponent
{
	LrgComponent    parent_instance;

	gfloat          said[N_SAID];
	gfloat          along;
	guint           rollers;
	gfloat          sag;
	gdouble         levers[2];

	LrgTrackDrive  *drive;
	guint           body;            /* that it is below */
	guint           refused;
	gboolean        begun;
	gboolean        sinks;           /* into ground that gives */
	guint           asked;           /* generation of the switches */
	gboolean        asked_once;
	LrgWorld3D     *home;

	gchar          *save_id;
	GBytes         *saved;           /* waits for the body to be there */
};

static void lrg_track_drive_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_track_drive_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTrackDriveComponent, lrg_track_drive_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_track_drive_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_track_drive_component_stateful_init))

enum
{
	PROP_0,
	PROP_SAID,                       /* N_SAID of them */
	PROP_ALONG = PROP_SAID + N_SAID,
	PROP_ROLLERS,
	PROP_SAG,
	PROP_LEFT,
	PROP_RIGHT,
	PROP_SPEED,
	PROP_SUNK,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==== the tracks ==== */

static void
let_go (LrgTrackDriveComponent *self)
{
	if (self->drive != NULL)
		lrg_track_drive_detach (self->drive);
	self->body = self->refused = LRG_PHYSICS_NO_BODY;
}

static void
forget_drive (LrgTrackDriveComponent *self)
{
	let_go (self);
	g_clear_object (&self->drive);
	self->begun = FALSE;
}

static void
feel_surface (LrgTrackDrive   *drive,
              const LrgRayHit *hit,
              LrgMotorGround  *ground,
              gpointer         user_data)
{
	LrgTrackDriveComponent *self = user_data;

	(void) drive;
	_lrg_drive_feel_surface (self->home, hit, self->sinks, ground);
}

static gboolean
make_drive (LrgTrackDriveComponent *self,
            gdouble                 mass)
{
	g_autoptr(GError) error = NULL;
	LrgTrackSpec      spec;
	guint             i;

	lrg_track_spec_init (&spec, mass);
	{
		gdouble *const numbers[N_SAID] = { &spec.length, &spec.width, &spec.gauge, &spec.rise, &spec.grip, &spec.rolling, &spec.pull, &spec.speed, &spec.power };

		for (i = 0; i < N_SAID; i++)
			if (self->said[i] >= 0.0f)
				*numbers[i] = (gdouble) self->said[i];
	}
	spec.along = (gdouble) self->along;
	spec.rollers = self->rollers;
	spec.sag = (gdouble) self->sag;
	self->drive = lrg_track_drive_new (&spec, &error);
	if (self->drive == NULL)
	{
		g_warning ("track-drive3d: %s", error->message);
		return FALSE;
	}
	lrg_track_drive_set_ground_func (self->drive, feel_surface, self, NULL);
	return TRUE;
}

static guint
find_body (LrgTrackDriveComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *body = NULL;

	if (entity != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)))
		body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	return body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : LRG_PHYSICS_NO_BODY;
}

static gboolean
take_body (LrgTrackDriveComponent *self,
           LrgDynamicsWorld       *physics,
           guint                   body)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgStateBuffer) was = NULL;

	if (self->begun)
	{
		was = lrg_state_buffer_new ();
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->drive), was);
	}
	if (self->drive == NULL && !make_drive (self, (gdouble) lrg_dynamics_world_get_mass (physics, body)))
		return FALSE;
	if (!lrg_track_drive_attach (self->drive, physics, body, &error) ||
	    (was != NULL && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->drive), was, &error)))
	{
		g_warning ("track-drive3d: %s", error->message);
		lrg_track_drive_detach (self->drive);
		return FALSE;
	}
	self->begun = TRUE;
	self->body = body;
	return TRUE;
}

static void
put_saved (LrgTrackDriveComponent *self)
{
	g_autoptr(GBytes)         saved = g_steal_pointer (&self->saved);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (saved);
	g_autoptr(GError)         error = NULL;

	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, &error))
		g_warning ("track-drive3d: what was saved does not fit: %s", error->message);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	(void) before;
	(void) now;
	let_go (LRG_TRACK_DRIVE_COMPONENT (client));
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (client);
	const guint             body = find_body (self);

	(void) dt;
	if (body == LRG_PHYSICS_NO_BODY)
	{
		let_go (self);
		return;
	}
	if (body == self->refused)
		return;
	if (body != self->body)
	{
		if (self->drive != NULL)
			lrg_track_drive_detach (self->drive);
		self->body = LRG_PHYSICS_NO_BODY;
		if (!take_body (self, physics, body))
		{
			/* said once; another body may be better */
			self->refused = body;
			return;
		}
	}
	if (self->saved != NULL)
		put_saved (self);
	if (!self->asked_once || self->asked != lrg_substance_parts_get_generation ())
	{
		self->sinks = lrg_vehicle_system_is_on ((GObject *) lrg_component_get_entity (LRG_COMPONENT (self)), LRG_VEHICLE_PRESET_UNSAID, LRG_VEHICLE_SYSTEM_GROUND);
		/* asking makes switches known, which counts as saying something */
		self->asked = lrg_substance_parts_get_generation ();
		self->asked_once = TRUE;
	}
	lrg_track_drive_set_levers (self->drive, self->levers[0], self->levers[1]);
}

static const LrgPhysicsClientClass track_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_track_drive_component_world_entered (LrgComponent *component,
                                         LrgWorld3D   *world)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (component);

	self->home = world;
	self->asked_once = FALSE;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &track_client);
}

static void
lrg_track_drive_component_world_exited (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	let_go (self);
	self->home = NULL;
}

/* ==== saving ==== */

static const gchar *
lrg_track_drive_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "track-drive3d";
}

static void
lrg_track_drive_component_save_state (LrgSimStateful *stateful,
                                      LrgStateBuffer *buffer)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (stateful);
	LrgDynamicsWorld       *physics = self->home != NULL ? lrg_world3d_get_physics (self->home) : NULL;
	LrgBodyState            body;
	const gboolean          there = self->drive != NULL && _lrg_body_state_get (physics, self->body, &body);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_double (buffer, self->levers[0]);
	lrg_state_buffer_write_double (buffer, self->levers[1]);
	lrg_state_buffer_write_boolean (buffer, there);
	if (!there)
		return;
	_lrg_body_state_write (&body, buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->drive), buffer);
}

static gboolean
lrg_track_drive_component_load_state (LrgSimStateful  *stateful,
                                      LrgStateBuffer  *buffer,
                                      GError         **error)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (stateful);
	LrgDynamicsWorld       *physics = self->home != NULL ? lrg_world3d_get_physics (self->home) : NULL;
	const guint32           version = lrg_state_buffer_read_uint32 (buffer);
	gdouble                 levers[2];
	LrgBodyState            body, now;
	gboolean                there;

	levers[0] = lrg_state_buffer_read_double (buffer);
	levers[1] = lrg_state_buffer_read_double (buffer);
	there = lrg_state_buffer_read_boolean (buffer);
	if (there)
		_lrg_body_state_read (&body, buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || !(levers[0] >= -1.0 && levers[0] <= 1.0) || !(levers[1] >= -1.0 && levers[1] <= 1.0) ||
	    (there && (self->drive == NULL || !_lrg_body_state_is_sane (&body) || !_lrg_body_state_get (physics, self->body, &now))))
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "This is not the state of these tracks");
		return FALSE;
	}
	if (there)
	{
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->drive), buffer, error))
			return FALSE;
		_lrg_body_state_put (physics, self->body, &body);
	}
	self->levers[0] = levers[0];
	self->levers[1] = levers[1];
	return TRUE;
}

static void
lrg_track_drive_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_track_drive_component_get_state_id;
	iface->save_state = lrg_track_drive_component_save_state;
	iface->load_state = lrg_track_drive_component_load_state;
}

static const gchar *
lrg_track_drive_component_get_save_id (LrgSaveable *saveable)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (saveable);
	LrgEntity3D            *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "track-drive";
	g_free (self->save_id);
	self->save_id = g_strconcat ("track-drive-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_track_drive_component_save (LrgSaveable     *saveable,
                                LrgSaveContext  *context,
                                GError         **error)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (saveable);
	g_autoptr(GBytes)       bytes = NULL;
	g_autofree gchar       *text = NULL;
	gconstpointer           data;
	gsize                   size;

	(void) error;
	if (self->saved != NULL)
		bytes = g_bytes_ref (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_track_drive_component_save_state (LRG_SIM_STATEFUL (self), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "tracks", text);
	return TRUE;
}

static gboolean
lrg_track_drive_component_load (LrgSaveable     *saveable,
                                LrgSaveContext  *context,
                                GError         **error)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (saveable);
	const gchar            *text = lrg_save_context_read_string (context, "tracks", NULL);
	guchar                 *data;
	gsize                   size;

	(void) error;
	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	g_clear_pointer (&self->saved, g_bytes_unref);
	self->saved = g_bytes_new_take (data, size);
	return TRUE;
}

static void
lrg_track_drive_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_track_drive_component_get_save_id;
	iface->save = lrg_track_drive_component_save;
	iface->load = lrg_track_drive_component_load;
}

/* ==== the class ==== */

LrgTrackDrive *
lrg_track_drive_component_get_drive (LrgTrackDriveComponent *self)
{
	g_return_val_if_fail (LRG_IS_TRACK_DRIVE_COMPONENT (self), NULL);
	return self->body != LRG_PHYSICS_NO_BODY ? self->drive : NULL;
}

static void
lrg_track_drive_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (object);
	LrgTrackReading         left, right;

	if (prop_id >= PROP_SAID && prop_id < PROP_SAID + N_SAID)
	{
		g_value_set_float (value, self->said[prop_id - PROP_SAID]);
		return;
	}
	memset (&left, 0, sizeof left);
	memset (&right, 0, sizeof right);
	if (prop_id >= PROP_SPEED && self->body != LRG_PHYSICS_NO_BODY && self->drive != NULL)
	{
		(void) lrg_track_drive_read (self->drive, 0, &left);
		(void) lrg_track_drive_read (self->drive, 1, &right);
	}
	switch (prop_id)
	{
	case PROP_ALONG:
		g_value_set_float (value, self->along);
		break;
	case PROP_ROLLERS:
		g_value_set_uint (value, self->rollers);
		break;
	case PROP_SAG:
		g_value_set_float (value, self->sag);
		break;
	case PROP_LEFT:
		g_value_set_float (value, (gfloat) self->levers[0]);
		break;
	case PROP_RIGHT:
		g_value_set_float (value, (gfloat) self->levers[1]);
		break;
	case PROP_SPEED:
		g_value_set_float (value, (gfloat) (0.5 * (left.goes + right.goes)));
		break;
	case PROP_SUNK:
		g_value_set_float (value, (gfloat) MAX (left.sunk, right.sunk));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_track_drive_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (object);

	if (prop_id >= PROP_SAID && prop_id < PROP_SAID + N_SAID)
	{
		self->said[prop_id - PROP_SAID] = g_value_get_float (value);
		forget_drive (self);
		return;
	}
	switch (prop_id)
	{
	case PROP_ALONG:
		self->along = g_value_get_float (value);
		forget_drive (self);
		break;
	case PROP_ROLLERS:
		self->rollers = g_value_get_uint (value);
		forget_drive (self);
		break;
	case PROP_SAG:
		self->sag = g_value_get_float (value);
		break;
	case PROP_LEFT:
		self->levers[0] = (gdouble) g_value_get_float (value);
		break;
	case PROP_RIGHT:
		self->levers[1] = (gdouble) g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_track_drive_component_dispose (GObject *object)
{
	forget_drive (LRG_TRACK_DRIVE_COMPONENT (object));
	G_OBJECT_CLASS (lrg_track_drive_component_parent_class)->dispose (object);
}

static void
lrg_track_drive_component_finalize (GObject *object)
{
	LrgTrackDriveComponent *self = LRG_TRACK_DRIVE_COMPONENT (object);

	g_free (self->save_id);
	g_clear_pointer (&self->saved, g_bytes_unref);
	G_OBJECT_CLASS (lrg_track_drive_component_parent_class)->finalize (object);
}

static void
lrg_track_drive_component_class_init (LrgTrackDriveComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags  ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_track_drive_component_get_property;
	object_class->set_property = lrg_track_drive_component_set_property;
	object_class->dispose = lrg_track_drive_component_dispose;
	object_class->finalize = lrg_track_drive_component_finalize;
	component_class->world_entered = lrg_track_drive_component_world_entered;
	component_class->world_exited = lrg_track_drive_component_world_exited;

	/**
	 * LrgTrackDriveComponent:length:
	 *
	 * Metres of track that lie on flat ground; -1: by the mass.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + LENGTH] = g_param_spec_float ("length", NULL, "Track on the ground (m); -1: by the mass", -1.0f, 50.0f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:width:
	 *
	 * Metres, of one track; -1: by the mass.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + WIDTH] = g_param_spec_float ("width", NULL, "Width of a track (m); -1: by the mass", -1.0f, 10.0f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:gauge:
	 *
	 * Metres from the middle of one track to that of the other; -1: by the mass.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + GAUGE] = g_param_spec_float ("gauge", NULL, "Between the tracks (m); -1: by the mass", -1.0f, 50.0f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:rise:
	 *
	 * Metres by which the ends go up; -1: by the mass.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + RISE] = g_param_spec_float ("rise", NULL, "The ends go up by (m); -1: by the mass", -1.0f, 5.0f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:grip:
	 *
	 * Friction on hard ground; -1: that of steel, 0.6.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + GRIP] = g_param_spec_float ("grip", NULL, "Friction on hard ground; -1: 0.6", -1.0f, 5.0f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:rolling:
	 *
	 * How much of its weight it takes to turn the tracks; -1: 0.05.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + ROLLING] = g_param_spec_float ("rolling", NULL, "Part of its weight that turns the tracks; -1: 0.05", -1.0f, 1.0f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:pull:
	 *
	 * The most newtons of both tracks; -1: by the mass.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + PULL] = g_param_spec_float ("pull", NULL, "Most pull (N); -1: by the mass", -1.0f, 1e8f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:most-speed:
	 *
	 * Metres a second with a lever all the way; -1: 2.9.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + MOST_SPEED] = g_param_spec_float ("most-speed", NULL, "Most speed (m/s); -1: 2.9", -1.0f, 60.0f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:power:
	 *
	 * Watts that come to the tracks; -1: by the mass.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAID + POWER] = g_param_spec_float ("power", NULL, "Power at the tracks (W); -1: by the mass", -1.0f, 1e8f, -1.0f, rw);
	/**
	 * LrgTrackDriveComponent:along:
	 *
	 * Metres that the middle of the tracks is ahead of the entity.
	 *
	 * Since: 0.47
	 */
	properties[PROP_ALONG] = g_param_spec_float ("along", NULL, "Middle of the tracks ahead of the entity (m)", -50.0f, 50.0f, 0.0f, rw);
	/**
	 * LrgTrackDriveComponent:rollers:
	 *
	 * How many rollers bear it on each side.
	 *
	 * Since: 0.47
	 */
	properties[PROP_ROLLERS] = g_param_spec_uint ("rollers", NULL, "Rollers on each side", 2, LRG_TRACK_MOST_ROLLERS, 7, rw);
	/**
	 * LrgTrackDriveComponent:sag:
	 *
	 * How far the tracks give under the weight of the body they are on (m).  What hangs on
	 * that body by joints comes on top: a hull of 8 t that carries 21 t sinks almost three
	 * times as far.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SAG] = g_param_spec_float ("sag", NULL, "How far its tracks give under the weight of its body, in metres", 0.001f, 0.5f, 0.012f, rw);
	/**
	 * LrgTrackDriveComponent:left:
	 *
	 * Lever of the left track, -1 back to 1 ahead.
	 *
	 * Since: 0.47
	 */
	properties[PROP_LEFT] = g_param_spec_float ("left", NULL, "Lever of the left track", -1.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgTrackDriveComponent:right:
	 *
	 * Lever of the right track, -1 back to 1 ahead.
	 *
	 * Since: 0.47
	 */
	properties[PROP_RIGHT] = g_param_spec_float ("right", NULL, "Lever of the right track", -1.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgTrackDriveComponent:speed:
	 *
	 * How fast it goes ahead.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SPEED] = g_param_spec_float ("speed", NULL, "Goes ahead at (m/s)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgTrackDriveComponent:sunk:
	 *
	 * Metres by which it presses soil deeper than it lay a step ago. Standing it is 0.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SUNK] = g_param_spec_float ("sunk", NULL, "Presses soil deeper by (m)", 0.0f, G_MAXFLOAT, 0.0f, ro);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_track_drive_component_init (LrgTrackDriveComponent *self)
{
	guint i;

	for (i = 0; i < N_SAID; i++)
		self->said[i] = -1.0f;
	self->rollers = 7;
	self->sag = 0.012f;
	self->body = self->refused = LRG_PHYSICS_NO_BODY;
}

LrgTrackDriveComponent *
lrg_track_drive_component_new (void)
{
	return g_object_new (LRG_TYPE_TRACK_DRIVE_COMPONENT, NULL);
}
