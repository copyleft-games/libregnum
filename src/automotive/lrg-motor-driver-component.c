/* lrg-motor-driver-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `motor-driver3d`, see docs/modules/automotive/ai.org.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-coupling-component.h"
#include "lrg-drive-line-component.h"
#include "lrg-motor-driver-component.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-tow-gear-private.h"

#define STATE_VERSION 1
#define LIGHTEST      20.0f     /* kg: what is lighter it drives over */
#define BESIDE        0.3       /* m that it wants free on each side */
#define TALLEST       3.0       /* m over the way: what is higher it goes under */
#define PACE          4.0       /* m between two looks along the line */
#define TOLD          (LRG_MOTOR_DRIVER_STATE_STUCK + 1)

struct _LrgMotorDriverComponent
{
	LrgComponent parent_instance;

	LrgWorld3D         *world;
	LrgMotorDriver     *driver;
	LrgMotorDriverSpec  spec;

	gchar              *where;       /* GUID or name of the entity with the line */
	LrgEntity3D        *holder;      /* weak: that entity */
	gfloat              right;
	gboolean            watches;

	LrgDriveLine       *given;       /* nullable: from somebody's code */
	LrgDriveLine       *source;      /* what the line of the driver was made of; a ref */
	gfloat              source_right;

	guint               in_way;
	gdouble             gap;
	LrgMotorDriverState told;
	gchar              *save_id;
};

static void lrg_motor_driver_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_motor_driver_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMotorDriverComponent, lrg_motor_driver_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_motor_driver_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_motor_driver_component_stateful_init))

enum
{
	PROP_0,
	PROP_LINE,
	PROP_JOB,
	PROP_RIGHT,
	PROP_WATCHES,
	PROP_ASIDE,
	PROP_FASTER,
	PROP_SLOWER,
	PROP_MOST,
	PROP_BACKWARD,
	PROP_GAP,
	PROP_HEADWAY,
	PROP_LAPS,
	PROP_LOCKS,
	PROP_TRIES,
	PROP_STATE,
	PROP_DISTANCE,
	PROP_OFF_LINE,
	PROP_GOAL,
	PROP_LAPS_DONE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_ARRIVED,
	SIGNAL_STUCK,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==== its line ==== */

static void
forget_holder (LrgMotorDriverComponent *self)
{
	if (self->holder != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->holder), (gpointer *) &self->holder);
	self->holder = NULL;
}

static LrgDriveLine *
find_line (LrgMotorDriverComponent *self)
{
	LrgComponent *of;

	if (self->given != NULL)
		return self->given;
	if (self->world == NULL || self->where == NULL || *self->where == '\0')
		return NULL;
	if (self->holder != NULL && lrg_entity3d_get_world (self->holder) != self->world)
		forget_holder (self);
	if (self->holder == NULL)
	{
		self->holder = lrg_world3d_find_by_guid (self->world, self->where);
		if (self->holder == NULL)
			self->holder = lrg_world3d_find_by_name (self->world, self->where);
		if (self->holder == NULL)
			return NULL;
		g_object_add_weak_pointer (G_OBJECT (self->holder), (gpointer *) &self->holder);
	}
	of = lrg_entity3d_get_component (self->holder, LRG_TYPE_DRIVE_LINE_COMPONENT);
	return of != NULL ? lrg_drive_line_component_get_line (LRG_DRIVE_LINE_COMPONENT (of)) : NULL;
}

static void
look_up_line (LrgMotorDriverComponent *self)
{
	LrgDriveLine            *line = find_line (self);
	g_autoptr(LrgDriveLine)  beside = NULL;

	if (line == self->source && self->right == self->source_right)
		return;
	self->source_right = self->right;
	g_set_object (&self->source, line);
	if (line != NULL && self->right != 0.0f)
		beside = lrg_drive_line_new_beside (line, (gdouble) self->right);
	lrg_motor_driver_set_line (self->driver, beside != NULL ? beside : line);
}

/* ==== what is in the way ==== */

/* the middle of a body, how far it reaches along @way and across it, and its height */
static gboolean
measure (LrgDynamicsWorld *physics,
         guint             body,
         const gdouble    *way,
         gdouble          *middle,
         gdouble          *along,
         gdouble          *across,
         gdouble          *up)
{
	LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (physics, body);
	gfloat           m[16], low[3], high[3];
	guint            i, k;

	if (shape == NULL || !lrg_dynamics_world_get_transform (physics, body, m, NULL))
		return FALSE;
	lrg_physics_shape_get_local_bounds (shape, low, high);
	*along = *across = *up = 0.0;
	for (k = 0; k < 3; k++)
		middle[k] = (gdouble) m[12 + k];
	for (i = 0; i < 3; i++)
	{
		const gdouble half = 0.5 * (gdouble) (high[i] - low[i]), at = 0.5 * (gdouble) (high[i] + low[i]);

		for (k = 0; k < 3; k++)
			middle[k] += at * (gdouble) m[4 * i + k];
		*along += half * fabs ((gdouble) m[4 * i] * way[0] + (gdouble) m[4 * i + 2] * way[2]);
		*across += half * fabs ((gdouble) m[4 * i + 2] * way[0] - (gdouble) m[4 * i] * way[2]);
		*up += half * fabs ((gdouble) m[4 * i + 1]);
	}
	return TRUE;
}

/* the nearest body on the way that it is about to take */
static void
watch (LrgMotorDriverComponent *self,
       LrgDynamicsWorld        *physics,
       guint                    own,
       guint                    trailer,
       gdouble                  speed)
{
	LrgDriveLine          *line = lrg_motor_driver_get_line (self->driver);
	LrgMotorDriverReading  is;
	LrgDriveLinePoint      at;
	LrgDynamicsBodyKind            kind;
	const gboolean         back = lrg_motor_driver_get_job (self->driver) == LRG_MOTOR_DRIVER_JOB_REVERSE;
	const guint            first = back && trailer != LRG_PHYSICS_NO_BODY ? trailer : own;
	g_autoptr(GArray)      bodies = NULL;
	gdouble                middle[3], along, across, up, reach, length, tip, over, best = -1.0, goes = 0.0;
	gfloat                 low[3], high[3];
	guint                  i, k, n;

	self->in_way = LRG_PHYSICS_NO_BODY;
	self->gap = -1.0;
	lrg_motor_driver_read (self->driver, &is);
	if (!self->watches || line == NULL || is.distance < 0.0 || is.state == LRG_MOTOR_DRIVER_STATE_RESTS || is.state == LRG_MOTOR_DRIVER_STATE_ARRIVED)
	{
		lrg_motor_driver_set_ahead (self->driver, -1.0, 0.0);
		return;
	}
	length = lrg_drive_line_get_length (line);
	lrg_drive_line_sample (line, is.distance, &at);
	if (!measure (physics, first, at.way, middle, &along, &across, &up))
		return;
	/* where its bumper is, and how high it goes over the line */
	tip = lrg_drive_line_find (line, middle[0], middle[2], is.distance, NULL);
	lrg_drive_line_sample (line, tip, &at);
	over = middle[1] - up - at.position[1];
	tip += along;
	speed = MAX (speed, 0.0);
	reach = 10.0 + self->spec.gap + speed * self->spec.headway + speed * speed / (2.0 * 0.6 * self->spec.slower);
	n = (guint) ceil (reach / PACE);

	/* everything in the box around that piece of the line */
	for (i = 0; i <= n; i++)
	{
		lrg_drive_line_sample (line, tip + reach * i / n, &at);
		for (k = 0; k < 3; k++)
		{
			const gfloat place = (gfloat) at.position[k];

			low[k] = i == 0 ? place : MIN (low[k], place);
			high[k] = i == 0 ? place : MAX (high[k], place);
		}
	}
	for (k = 0; k < 3; k++)
	{
		low[k] -= (gfloat) (across + 2.0);
		high[k] += (gfloat) (across + 2.0);
	}
	low[1] = -G_MAXFLOAT / 4.0f;
	high[1] = G_MAXFLOAT / 4.0f;
	bodies = lrg_dynamics_world_overlap_aabb (physics, low, high, G_MAXUINT32);
	for (i = 0; i < bodies->len; i++)
	{
		const guint body = g_array_index (bodies, guint, i);
		gdouble     there[3], half[3], begins, right, near_at = 0.0, nearest = G_MAXDOUBLE;
		gfloat      velocity[3];
		guint       j;

		if (body == own || body == trailer || !lrg_dynamics_world_get_body_kind (physics, body, &kind, NULL) || kind == LRG_DYNAMICS_BODY_STATIC ||
		    (kind == LRG_DYNAMICS_BODY_DYNAMIC && lrg_dynamics_world_get_mass (physics, body) < LIGHTEST) || lrg_dynamics_world_get_sensor (physics, body))
			continue;
		if (!measure (physics, body, at.way, there, &half[0], &half[1], &half[2]))
			continue;
		/* next to which piece of the way it is; the line may be there twice */
		for (j = 0; j <= n; j++)
		{
			LrgDriveLinePoint piece;
			gdouble           d;

			lrg_drive_line_sample (line, tip + reach * j / n, &piece);
			d = (piece.position[0] - there[0]) * (piece.position[0] - there[0]) + (piece.position[2] - there[2]) * (piece.position[2] - there[2]);
			if (d < nearest)
			{
				nearest = d;
				near_at = tip + reach * j / n;
			}
		}
		if (lrg_drive_line_get_closed (line))
			near_at = near_at >= length ? near_at - length : near_at;
		begins = lrg_drive_line_find (line, there[0], there[2], MIN (near_at, length), &right);
		{
			LrgDriveLinePoint beside;

			lrg_drive_line_sample (line, begins, &beside);
			(void) measure (physics, body, beside.way, there, &half[0], &half[1], &half[2]);
			if (fabs (right) > half[1] + across + BESIDE)
				continue;
			if (there[1] - half[2] > beside.position[1] + over + TALLEST || there[1] + half[2] < beside.position[1] + over - 1.0)
				continue;
			begins -= half[0] + tip;
			if (lrg_drive_line_get_closed (line))
				begins = remainder (begins, length);
			/* what is beside or behind its bumper is not in the way */
			if (begins < -0.5 || begins > reach || (best >= 0.0 && begins >= best))
				continue;
			best = MAX (begins, 0.0);
			self->in_way = body;
			goes = 0.0;
			if (lrg_dynamics_world_get_linear_velocity (physics, body, velocity, NULL))
				for (k = 0; k < 3; k++)
					goes += (gdouble) velocity[k] * beside.way[k];
		}
	}
	self->gap = best;
	lrg_motor_driver_set_ahead (self->driver, best, goes);
}

/* ==== a step ==== */

static guint
hook_up_trailer (LrgMotorDriverComponent *self)
{
	LrgComponent             *coupling = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (self)), LRG_TYPE_COUPLING_COMPONENT);
	LrgMotorVehicleComponent *trailer = NULL;
	LrgMotorVehicle          *is = NULL;
	gfloat                    place[2][3];

	if (coupling != NULL)
		trailer = _lrg_coupling_component_get_held (LRG_COUPLING_COMPONENT (coupling), place);
	if (trailer != NULL)
		is = lrg_motor_vehicle_component_get_vehicle (trailer);
	lrg_motor_driver_set_trailer (self->driver, is, is != NULL ? (gdouble) place[0][0] : 0.0, is != NULL ? (gdouble) place[1][0] : 0.0);
	return is != NULL ? lrg_motor_vehicle_get_body (is, NULL) : LRG_PHYSICS_NO_BODY;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgMotorDriverComponent  *self = LRG_MOTOR_DRIVER_COMPONENT (client);
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMotorVehicleComponent *car = entity != NULL ? (LrgMotorVehicleComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT) : NULL;
	LrgMotorVehicle          *vehicle = car != NULL ? lrg_motor_vehicle_component_get_vehicle (car) : NULL;
	LrgMotorControls          controls;
	LrgMotorReading           reading;
	LrgGearboxMode            mode;
	guint                     body, trailer;

	if (vehicle == NULL || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	body = lrg_motor_vehicle_get_body (vehicle, NULL);
	if (body == LRG_PHYSICS_NO_BODY)
		return;
	look_up_line (self);
	trailer = hook_up_trailer (self);
	lrg_motor_vehicle_read (vehicle, &reading);
	watch (self, physics, body, trailer, fabs (reading.speed));
	lrg_motor_vehicle_get_controls (vehicle, &controls);
	if (!lrg_motor_driver_step (self->driver, vehicle, (gdouble) dt, &controls, &mode))
		return;
	/* somebody who wants to go starts an engine that died */
	controls.starter = !reading.running && lrg_motor_driver_get_job (self->driver) != LRG_MOTOR_DRIVER_JOB_REST && self->source != NULL;
	g_object_set (car, "throttle", (gfloat) controls.throttle, "brake", (gfloat) controls.brake, "clutch", (gfloat) controls.clutch, "steer", (gfloat) controls.steer,
	              "hand-brake", (gfloat) controls.hand_brake, "starter", controls.starter, "mode", mode, NULL);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (client);
	LrgMotorDriverReading    is;

	(void) physics;
	(void) dt;
	lrg_motor_driver_read (self->driver, &is);
	if (is.state == self->told)
		return;
	self->told = is.state;
	/* who is told may take the entity away */
	if (is.state == LRG_MOTOR_DRIVER_STATE_ARRIVED)
		g_signal_emit (self, signals[SIGNAL_ARRIVED], 0);
	else if (is.state == LRG_MOTOR_DRIVER_STATE_STUCK)
		g_signal_emit (self, signals[SIGNAL_STUCK], 0);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (client);

	(void) before;
	(void) now;
	self->in_way = LRG_PHYSICS_NO_BODY;
}

static const LrgPhysicsClientClass driver_client = { client_physics_changed, client_pre_step, client_post_step, NULL };

static void
lrg_motor_driver_component_world_entered (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (component);

	self->world = world;
	/* before the vehicles, so that its feet count in the same step */
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &driver_client);
}

static void
lrg_motor_driver_component_world_exited (LrgComponent *component,
                                         LrgWorld3D   *world)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	forget_holder (self);
	lrg_motor_driver_set_trailer (self->driver, NULL, 0.0, 0.0);
	self->in_way = LRG_PHYSICS_NO_BODY;
	self->world = NULL;
}

LrgMotorDriver *
lrg_motor_driver_component_get_driver (LrgMotorDriverComponent *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_DRIVER_COMPONENT (self), NULL);

	return self->driver;
}

void
lrg_motor_driver_component_set_drive_line (LrgMotorDriverComponent *self,
                                           LrgDriveLine            *line)
{
	g_return_if_fail (LRG_IS_MOTOR_DRIVER_COMPONENT (self));
	g_return_if_fail (line == NULL || LRG_IS_DRIVE_LINE (line));

	g_set_object (&self->given, line);
	look_up_line (self);
}

guint
lrg_motor_driver_component_get_in_way (LrgMotorDriverComponent *self,
                                       gdouble                 *gap)
{
	g_return_val_if_fail (LRG_IS_MOTOR_DRIVER_COMPONENT (self), LRG_PHYSICS_NO_BODY);

	if (gap != NULL)
		*gap = self->gap;
	return self->in_way;
}

/* ==== saving ==== */

static void
lrg_motor_driver_component_save_state (LrgSimStateful *stateful,
                                       LrgStateBuffer *buffer)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_string (buffer, self->where != NULL ? self->where : "");
	lrg_state_buffer_write_float (buffer, self->right);
	lrg_state_buffer_write_uint32 (buffer, (guint32) self->told);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->driver), buffer);
}

static gboolean
lrg_motor_driver_component_load_state (LrgSimStateful  *stateful,
                                       LrgStateBuffer  *buffer,
                                       GError         **error)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (stateful);
	const guint32            version = lrg_state_buffer_read_uint32 (buffer);
	g_autofree gchar        *where = lrg_state_buffer_read_string (buffer);
	const gfloat             right = lrg_state_buffer_read_float (buffer);
	const guint32            told = lrg_state_buffer_read_uint32 (buffer);

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || where == NULL || !(fabsf (right) <= 1000.0f) || told > TOLD)
	{
		g_set_error_literal (error, LRG_MOTOR_DRIVER_ERROR, LRG_MOTOR_DRIVER_ERROR_STATE, "This is not the state of a driver");
		return FALSE;
	}
	if (g_strcmp0 (self->where != NULL ? self->where : "", where) != 0)
		g_object_set (self, "line", where, NULL);
	self->right = right;
	/* its place on the line is in what comes next */
	look_up_line (self);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->driver), buffer, error))
		return FALSE;
	self->told = (LrgMotorDriverState) told;
	return TRUE;
}

static const gchar *
lrg_motor_driver_component_get_state_id (LrgSimStateful *stateful)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (stateful);

	return _lrg_make_save_id (LRG_COMPONENT (self), "motor-driver", &self->save_id);
}

static void
lrg_motor_driver_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_motor_driver_component_get_state_id;
	iface->save_state = lrg_motor_driver_component_save_state;
	iface->load_state = lrg_motor_driver_component_load_state;
}

static const gchar *
lrg_motor_driver_component_get_save_id (LrgSaveable *saveable)
{
	return lrg_motor_driver_component_get_state_id (LRG_SIM_STATEFUL (saveable));
}

static gboolean
lrg_motor_driver_component_save (LrgSaveable     *saveable,
                                 LrgSaveContext  *context,
                                 GError         **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autofree gchar         *text = NULL;

	(void) error;
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (saveable), buffer);
	text = _lrg_make_to_text (buffer);
	lrg_save_context_write_string (context, "driver", text);
	return TRUE;
}

static gboolean
lrg_motor_driver_component_load (LrgSaveable     *saveable,
                                 LrgSaveContext  *context,
                                 GError         **error)
{
	const gchar              *text = lrg_save_context_read_string (context, "driver", NULL);
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (text == NULL)
		return TRUE;
	buffer = _lrg_make_from_text (text);
	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (saveable), buffer, error);
}

static void
lrg_motor_driver_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_motor_driver_component_get_save_id;
	iface->save = lrg_motor_driver_component_save;
	iface->load = lrg_motor_driver_component_load;
}

/* ==== the object ==== */

LrgMotorDriverComponent *
lrg_motor_driver_component_new (void)
{
	return g_object_new (LRG_TYPE_MOTOR_DRIVER_COMPONENT, NULL);
}

static void
lrg_motor_driver_component_get_property (GObject    *object,
                                         guint       prop_id,
                                         GValue     *value,
                                         GParamSpec *pspec)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (object);
	LrgMotorDriverReading    is;

	lrg_motor_driver_read (self->driver, &is);
	switch (prop_id)
	{
	case PROP_LINE: g_value_set_string (value, self->where); break;
	case PROP_JOB: g_value_set_enum (value, lrg_motor_driver_get_job (self->driver)); break;
	case PROP_RIGHT: g_value_set_float (value, self->right); break;
	case PROP_WATCHES: g_value_set_boolean (value, self->watches); break;
	case PROP_ASIDE: g_value_set_float (value, (gfloat) self->spec.aside); break;
	case PROP_FASTER: g_value_set_float (value, (gfloat) self->spec.faster); break;
	case PROP_SLOWER: g_value_set_float (value, (gfloat) self->spec.slower); break;
	case PROP_MOST: g_value_set_float (value, (gfloat) self->spec.most); break;
	case PROP_BACKWARD: g_value_set_float (value, (gfloat) self->spec.backward); break;
	case PROP_GAP: g_value_set_float (value, (gfloat) self->spec.gap); break;
	case PROP_HEADWAY: g_value_set_float (value, (gfloat) self->spec.headway); break;
	case PROP_LAPS: g_value_set_uint (value, self->spec.laps); break;
	case PROP_LOCKS: g_value_set_boolean (value, self->spec.locks); break;
	case PROP_TRIES: g_value_set_uint (value, self->spec.tries); break;
	case PROP_STATE: g_value_set_enum (value, is.state); break;
	case PROP_DISTANCE: g_value_set_float (value, (gfloat) MAX (is.distance, 0.0)); break;
	case PROP_OFF_LINE: g_value_set_float (value, (gfloat) is.right); break;
	case PROP_GOAL: g_value_set_float (value, (gfloat) is.goal); break;
	case PROP_LAPS_DONE: g_value_set_uint (value, is.laps); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_motor_driver_component_set_property (GObject      *object,
                                         guint         prop_id,
                                         const GValue *value,
                                         GParamSpec   *pspec)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (object);
	g_autoptr(GError)        error = NULL;

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_LINE:
		g_free (self->where);
		self->where = g_value_dup_string (value);
		forget_holder (self);
		return;
	case PROP_JOB: lrg_motor_driver_set_job (self->driver, (LrgMotorDriverJob) g_value_get_enum (value)); return;
	case PROP_RIGHT: self->right = g_value_get_float (value); return;
	case PROP_WATCHES: self->watches = g_value_get_boolean (value); return;
	case PROP_ASIDE: self->spec.aside = (gdouble) g_value_get_float (value); break;
	case PROP_FASTER: self->spec.faster = (gdouble) g_value_get_float (value); break;
	case PROP_SLOWER: self->spec.slower = (gdouble) g_value_get_float (value); break;
	case PROP_MOST: self->spec.most = (gdouble) g_value_get_float (value); break;
	case PROP_BACKWARD: self->spec.backward = (gdouble) g_value_get_float (value); break;
	case PROP_GAP: self->spec.gap = (gdouble) g_value_get_float (value); break;
	case PROP_HEADWAY: self->spec.headway = (gdouble) g_value_get_float (value); break;
	case PROP_LAPS: self->spec.laps = g_value_get_uint (value); break;
	case PROP_LOCKS: self->spec.locks = g_value_get_boolean (value); break;
	case PROP_TRIES: self->spec.tries = g_value_get_uint (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (!lrg_motor_driver_set_spec (self->driver, &self->spec, &error))
	{
		g_warning ("motor-driver3d: %s", error->message);
		lrg_motor_driver_get_spec (self->driver, &self->spec);
	}
}

static void
lrg_motor_driver_component_finalize (GObject *object)
{
	LrgMotorDriverComponent *self = LRG_MOTOR_DRIVER_COMPONENT (object);

	forget_holder (self);
	g_clear_object (&self->given);
	g_clear_object (&self->source);
	g_clear_object (&self->driver);
	g_clear_pointer (&self->where, g_free);
	g_clear_pointer (&self->save_id, g_free);
	G_OBJECT_CLASS (lrg_motor_driver_component_parent_class)->finalize (object);
}

static void
lrg_motor_driver_component_class_init (LrgMotorDriverComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS, ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_motor_driver_component_finalize;
	object_class->get_property = lrg_motor_driver_component_get_property;
	object_class->set_property = lrg_motor_driver_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_motor_driver_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_motor_driver_component_world_exited;

	/**
	 * LrgMotorDriverComponent:line:
	 *
	 * The entity whose `drive-line3d` it drives along, by its GUID or its name.
	 *
	 * Since: 0.50
	 */
	properties[PROP_LINE] = g_param_spec_string ("line", NULL, "The entity with its drive-line3d, by GUID or name", NULL, rw);

	/**
	 * LrgMotorDriverComponent:job:
	 *
	 * `rest`, `follow`, `drift` or `reverse`, see #LrgMotorDriverJob.
	 *
	 * Since: 0.50
	 */
	properties[PROP_JOB] = g_param_spec_enum ("job", NULL, "What it does", LRG_TYPE_MOTOR_DRIVER_JOB, LRG_MOTOR_DRIVER_JOB_FOLLOW, rw);

	/**
	 * LrgMotorDriverComponent:right:
	 *
	 * Metres to the right of the line that it keeps, seen the way the line goes: its lane.
	 *
	 * Since: 0.50
	 */
	properties[PROP_RIGHT] = g_param_spec_float ("right", NULL, "Its lane: right of the line (m)", -1000.0f, 1000.0f, 0.0f, rw);

	/**
	 * LrgMotorDriverComponent:watches:
	 *
	 * Whether it minds other vehicles and whatever else of 20 kg or more lies in its lane.
	 *
	 * Since: 0.50
	 */
	properties[PROP_WATCHES] = g_param_spec_boolean ("watches", NULL, "It minds what is in the way", TRUE, rw);

	/**
	 * LrgMotorDriverComponent:aside:
	 *
	 * m/s2 that it takes bends with.
	 *
	 * Since: 0.50
	 */
	properties[PROP_ASIDE] = g_param_spec_float ("aside", NULL, "Takes bends with (m/s2)", 0.1f, 100.0f, 3.0f, rw);

	/**
	 * LrgMotorDriverComponent:faster:
	 *
	 * m/s2 that it gets faster by at most.
	 *
	 * Since: 0.50
	 */
	properties[PROP_FASTER] = g_param_spec_float ("faster", NULL, "Gets faster by (m/s2)", 0.1f, 100.0f, 2.5f, rw);

	/**
	 * LrgMotorDriverComponent:slower:
	 *
	 * m/s2 that it brakes with when nothing is in the way.
	 *
	 * Since: 0.50
	 */
	properties[PROP_SLOWER] = g_param_spec_float ("slower", NULL, "Brakes with (m/s2)", 0.1f, 100.0f, 3.5f, rw);

	/**
	 * LrgMotorDriverComponent:most:
	 *
	 * m/s, never faster than this.
	 *
	 * Since: 0.50
	 */
	properties[PROP_MOST] = g_param_spec_float ("most", NULL, "Never faster than (m/s)", 0.1f, 200.0f, 25.0f, rw);

	/**
	 * LrgMotorDriverComponent:backward:
	 *
	 * m/s, never faster backward.
	 *
	 * Since: 0.50
	 */
	properties[PROP_BACKWARD] = g_param_spec_float ("backward", NULL, "Never faster backward than (m/s)", 0.1f, 10.0f, 1.5f, rw);

	/**
	 * LrgMotorDriverComponent:gap:
	 *
	 * Metres that it leaves to who stands ahead.
	 *
	 * Since: 0.50
	 */
	properties[PROP_GAP] = g_param_spec_float ("gap", NULL, "Leaves to who stands ahead (m)", 0.0f, 1000.0f, 4.0f, rw);

	/**
	 * LrgMotorDriverComponent:headway:
	 *
	 * Seconds that it stays behind who drives ahead, beside `gap`.
	 *
	 * Since: 0.50
	 */
	properties[PROP_HEADWAY] = g_param_spec_float ("headway", NULL, "Stays behind who drives ahead (s)", 0.0f, 60.0f, 1.2f, rw);

	/**
	 * LrgMotorDriverComponent:laps:
	 *
	 * How often it goes round a closed line; 0: for ever.
	 *
	 * Since: 0.50
	 */
	properties[PROP_LAPS] = g_param_spec_uint ("laps", NULL, "Rounds of a closed line, 0: for ever", 0, G_MAXUINT, 0, rw);

	/**
	 * LrgMotorDriverComponent:locks:
	 *
	 * Whether it locks differentials and takes the low range when wheels spin.
	 *
	 * Since: 0.50
	 */
	properties[PROP_LOCKS] = g_param_spec_boolean ("locks", NULL, "Locks differentials where wheels spin", TRUE, rw);

	/**
	 * LrgMotorDriverComponent:tries:
	 *
	 * How often it rocks to and fro before it gives up; 0: it does not rock, and never gives up.
	 *
	 * Since: 0.50
	 */
	properties[PROP_TRIES] = g_param_spec_uint ("tries", NULL, "Rocks free so often before it gives up, 0: does neither", 0, 1000, 6, rw);

	/**
	 * LrgMotorDriverComponent:state:
	 *
	 * How it goes, see #LrgMotorDriverState.
	 *
	 * Since: 0.50
	 */
	properties[PROP_STATE] = g_param_spec_enum ("state", NULL, "How it goes", LRG_TYPE_MOTOR_DRIVER_STATE, LRG_MOTOR_DRIVER_STATE_RESTS, ro);

	/**
	 * LrgMotorDriverComponent:distance:
	 *
	 * Metres along its line.
	 *
	 * Since: 0.50
	 */
	properties[PROP_DISTANCE] = g_param_spec_float ("distance", NULL, "Along its line (m)", 0.0f, G_MAXFLOAT, 0.0f, ro);

	/**
	 * LrgMotorDriverComponent:off-line:
	 *
	 * Metres that it is to the right of where it should be.
	 *
	 * Since: 0.50
	 */
	properties[PROP_OFF_LINE] = g_param_spec_float ("off-line", NULL, "Right of its lane (m)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);

	/**
	 * LrgMotorDriverComponent:goal:
	 *
	 * m/s that it wants to go now; less than 0 backward.
	 *
	 * Since: 0.50
	 */
	properties[PROP_GOAL] = g_param_spec_float ("goal", NULL, "Wants to go (m/s)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);

	/**
	 * LrgMotorDriverComponent:laps-done:
	 *
	 * Rounds that are done.
	 *
	 * Since: 0.50
	 */
	properties[PROP_LAPS_DONE] = g_param_spec_uint ("laps-done", NULL, "Rounds that are done", 0, G_MAXUINT, 0, ro);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgMotorDriverComponent::arrived:
	 * @self: the component
	 *
	 * It stands at the end of its line, or has done its rounds. It is told after the step.
	 *
	 * Since: 0.50
	 */
	signals[SIGNAL_ARRIVED] = g_signal_new ("arrived", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LrgMotorDriverComponent::stuck:
	 * @self: the component
	 *
	 * It does not get on and has given up: somebody has to pull it out. Give it a job again
	 * then. It is told after the step.
	 *
	 * Since: 0.50
	 */
	signals[SIGNAL_STUCK] = g_signal_new ("stuck", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_motor_driver_component_init (LrgMotorDriverComponent *self)
{
	lrg_motor_driver_spec_init (&self->spec);
	self->driver = lrg_motor_driver_new (&self->spec, NULL);
	lrg_motor_driver_set_job (self->driver, LRG_MOTOR_DRIVER_JOB_FOLLOW);
	self->watches = TRUE;
	self->in_way = LRG_PHYSICS_NO_BODY;
	self->gap = -1.0;
	self->told = LRG_MOTOR_DRIVER_STATE_RESTS;
}
