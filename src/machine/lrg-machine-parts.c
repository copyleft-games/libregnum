/* lrg-machine-parts.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of a machine are; LrgMachineComponent makes them work.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-machine-private.h"

void
_lrg_machine_place_clear (MachinePlace *place)
{
	g_clear_weak_pointer (&place->train);
	g_clear_pointer (&place->name, g_free);
	place->id = place->shaft = place->own = 0;
	place->placed = FALSE;
}

static void
part_world_exited (LrgComponent *component,
                   LrgWorld3D   *world)
{
	(void) world;
	_lrg_machine_part_leave (component);
}

static gboolean
read_place (const MachinePlace *place,
            guint               id,
            LrgDriveReading    *reading)
{
	memset (reading, 0, sizeof *reading);
	return place->train != NULL && id != 0 && lrg_drive_train_read (place->train, id, reading);
}

/* Numbers that are none are not taken. */
static void
take_float (gfloat       *to,
            const GValue *value)
{
	const gfloat number = g_value_get_float (value);

	if (isfinite (number))
		*to = number;
}

static void
take_text (gchar       **to,
           const GValue *value)
{
	(void) g_set_str (to, g_value_get_string (value));
}

#define FLAGS (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS)

/* ==========================================================================
 * shaft3d
 * ========================================================================== */

G_DEFINE_FINAL_TYPE (LrgShaftComponent, lrg_shaft_component, LRG_TYPE_COMPONENT)

enum
{
	SHAFT_0,
	SHAFT_INERTIA,
	SHAFT_RPM,
	SHAFT_FRICTION,
	SHAFT_DRAG,
	SHAFT_LOAD,
	SHAFT_LOAD_RPM,
	SHAFT_LAW,
	SHAFT_DRIVE,
	SHAFT_DRIVE_RPM,
	SHAFT_THROTTLE,
	SHAFT_TORQUE,
	SHAFT_AXIS_X,
	SHAFT_AXIS_Y,
	SHAFT_AXIS_Z,
	SHAFT_POWERS,
	N_SHAFT_PROPS
};

static GParamSpec *shaft_props[N_SHAFT_PROPS];

gboolean
lrg_shaft_component_read (LrgShaftComponent *self,
                          LrgDriveReading   *reading)
{
	g_return_val_if_fail (LRG_IS_SHAFT_COMPONENT (self), FALSE);
	g_return_val_if_fail (reading != NULL, FALSE);

	return read_place (&self->place, self->place.id, reading);
}

void
_lrg_shaft_component_rest (LrgShaftComponent *self)
{
	if (self->takers != NULL)
	{
		_lrg_powered_give (lrg_component_get_entity (LRG_COMPONENT (self)), NULL, &self->takers, &self->takers_tree);
		g_clear_pointer (&self->takers, g_ptr_array_unref);
	}
}

void
_lrg_shaft_component_turn (LrgShaftComponent     *self,
                           const LrgDriveReading *now)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gdouble size = sqrt ((gdouble) (self->axis[0] * self->axis[0] + self->axis[1] * self->axis[1] + self->axis[2] * self->axis[2]));

	if (entity == NULL)
		return;
	if (!self->has_rest)
	{
		lrg_entity3d_get_rotation (entity, self->rest);
		self->has_rest = TRUE;
		self->drawn = 0.0;
	}
	if (now->turned != self->drawn && size > 1e-6)
	{
		const gdouble half = 0.5 * now->turned;
		const gdouble s = lrg_det_sin (half) / size;
		const gdouble q[4] = { s * (gdouble) self->axis[0], s * (gdouble) self->axis[1], s * (gdouble) self->axis[2], lrg_det_cos (half) };
		const gdouble r[4] = { (gdouble) self->rest[0], (gdouble) self->rest[1], (gdouble) self->rest[2], (gdouble) self->rest[3] };
		gfloat        out[4];

		/* first about its own axis, then as it lay */
		out[0] = (gfloat) (r[3] * q[0] + r[0] * q[3] + r[1] * q[2] - r[2] * q[1]);
		out[1] = (gfloat) (r[3] * q[1] - r[0] * q[2] + r[1] * q[3] + r[2] * q[0]);
		out[2] = (gfloat) (r[3] * q[2] + r[0] * q[1] - r[1] * q[0] + r[2] * q[3]);
		out[3] = (gfloat) (r[3] * q[3] - r[0] * q[0] - r[1] * q[1] - r[2] * q[2]);
		lrg_entity3d_set_rotation (entity, out);
		self->drawn = now->turned;
	}
	if (self->powers && self->load_rpm > 0.0f)
	{
		LrgPower power;

		memset (&power, 0, sizeof power);
		power.speed = fabs (now->speed) / (MACHINE_RPM * (gdouble) self->load_rpm);
		power.volts = power.speed;
		power.share = power.speed * power.speed * power.speed;
		power.watts = MAX (now->watts, 0.0);
		_lrg_powered_give (entity, &power, &self->takers, &self->takers_tree);
	}
	else
		_lrg_shaft_component_rest (self);
}

static gfloat *
shaft_float (LrgShaftComponent *self,
             guint              prop_id)
{
	switch (prop_id)
	{
	case SHAFT_INERTIA: return &self->inertia;
	case SHAFT_RPM: return &self->rpm;
	case SHAFT_FRICTION: return &self->friction;
	case SHAFT_DRAG: return &self->drag;
	case SHAFT_LOAD: return &self->load;
	case SHAFT_LOAD_RPM: return &self->load_rpm;
	case SHAFT_DRIVE: return &self->drive;
	case SHAFT_DRIVE_RPM: return &self->drive_rpm;
	case SHAFT_THROTTLE: return &self->throttle;
	case SHAFT_TORQUE: return &self->torque;
	case SHAFT_AXIS_X: return &self->axis[0];
	case SHAFT_AXIS_Y: return &self->axis[1];
	case SHAFT_AXIS_Z: return &self->axis[2];
	default: return NULL;
	}
}

static void
lrg_shaft_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgShaftComponent *self = LRG_SHAFT_COMPONENT (object);
	const gfloat      *number = shaft_float (self, prop_id);
	LrgDriveReading    now;

	if (prop_id == SHAFT_RPM && lrg_shaft_component_read (self, &now))
		g_value_set_float (value, (gfloat) (now.speed / MACHINE_RPM));
	else if (number != NULL)
		g_value_set_float (value, *number);
	else if (prop_id == SHAFT_LAW)
		g_value_set_enum (value, (gint) self->law);
	else if (prop_id == SHAFT_POWERS)
		g_value_set_boolean (value, self->powers);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_shaft_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgShaftComponent *self = LRG_SHAFT_COMPONENT (object);
	gfloat            *number = shaft_float (self, prop_id);

	if (number != NULL)
		take_float (number, value);
	else if (prop_id == SHAFT_LAW)
		self->law = (LrgDriveLaw) g_value_get_enum (value);
	else if (prop_id == SHAFT_POWERS)
		self->powers = g_value_get_boolean (value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	if (prop_id == SHAFT_RPM && self->place.train != NULL)
	{
		LrgDriveReading now;

		if (lrg_drive_train_read (self->place.train, self->place.id, &now))
			(void) _lrg_drive_train_put (self->place.train, self->place.id, (gdouble) self->rpm * MACHINE_RPM, now.turned);
	}
}

static void
lrg_shaft_component_dispose (GObject *object)
{
	LrgShaftComponent *self = LRG_SHAFT_COMPONENT (object);

	_lrg_shaft_component_rest (self);
	_lrg_machine_place_clear (&self->place);
	G_OBJECT_CLASS (lrg_shaft_component_parent_class)->dispose (object);
}

static void
lrg_shaft_component_class_init (LrgShaftComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_shaft_component_get_property;
	object_class->set_property = lrg_shaft_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_exited = part_world_exited;
	object_class->dispose = lrg_shaft_component_dispose;

	/**
	 * LrgShaftComponent:inertia:
	 *
	 * kg m2 of all that turns with it: half its mass by the square of its radius for
	 * a disc.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_INERTIA] = g_param_spec_float ("inertia", NULL, "kg m2: half the mass by radius squared for a disc", 1e-6f, 1e9f, 0.1f, FLAGS);
	/**
	 * LrgShaftComponent:rpm:
	 *
	 * Turns a minute: what it begins with, and how fast it is.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_RPM] = g_param_spec_float ("rpm", NULL, "Turns a minute, now", -1e6f, 1e6f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:friction:
	 *
	 * N m of its bearings at any speed.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_FRICTION] = g_param_spec_float ("friction", NULL, "N m of its bearings", 0.0f, 1e9f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:drag:
	 *
	 * N m for each rad/s.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_DRAG] = g_param_spec_float ("drag", NULL, "N m for each rad/s", 0.0f, 1e9f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:load:
	 *
	 * N m that its work takes at #LrgShaftComponent:load-rpm.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_LOAD] = g_param_spec_float ("load", NULL, "N m that its work takes at load-rpm", 0.0f, 1e9f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:load-rpm:
	 *
	 * Turns a minute at which its work takes #LrgShaftComponent:load, and at which
	 * what it #LrgShaftComponent:powers runs at full speed.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_LOAD_RPM] = g_param_spec_float ("load-rpm", NULL, "Turns a minute that its work is made for", 0.0f, 1e6f, 1500.0f, FLAGS);
	/**
	 * LrgShaftComponent:law:
	 *
	 * How its work goes by the speed.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_LAW] = g_param_spec_enum ("law", NULL, "How the load goes by the speed", LRG_TYPE_DRIVE_LAW, LRG_DRIVE_LAW_CONSTANT, FLAGS);
	/**
	 * LrgShaftComponent:drive:
	 *
	 * N m that an engine, a water wheel or a crank turns it with while it stands.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_DRIVE] = g_param_spec_float ("drive", NULL, "N m of an engine, a wheel, a crank", -1e9f, 1e9f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:drive-rpm:
	 *
	 * Turns a minute at which that gives nothing any more, 0: the same at any speed.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_DRIVE_RPM] = g_param_spec_float ("drive-rpm", NULL, "Turns a minute at which the drive ends, 0: none", 0.0f, 1e6f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:throttle:
	 *
	 * How much of #LrgShaftComponent:drive there is.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_THROTTLE] = g_param_spec_float ("throttle", NULL, "How much of the drive there is", 0.0f, 1.0f, 1.0f, FLAGS);
	/**
	 * LrgShaftComponent:torque:
	 *
	 * N m from outside, whichever way it turns.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_TORQUE] = g_param_spec_float ("torque", NULL, "N m from outside", -1e9f, 1e9f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:axis-x:
	 *
	 * The axis that its entity turns about, in its own space. 0, 0, 0: it stands
	 * still to the eye.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_AXIS_X] = g_param_spec_float ("axis-x", NULL, "Axis X", -1.0f, 1.0f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:axis-y:
	 *
	 * See #LrgShaftComponent:axis-x.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_AXIS_Y] = g_param_spec_float ("axis-y", NULL, "Axis Y", -1.0f, 1.0f, 1.0f, FLAGS);
	/**
	 * LrgShaftComponent:axis-z:
	 *
	 * See #LrgShaftComponent:axis-x.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_AXIS_Z] = g_param_spec_float ("axis-z", NULL, "Axis Z", -1.0f, 1.0f, 0.0f, FLAGS);
	/**
	 * LrgShaftComponent:powers:
	 *
	 * Whether it turns the fan or the pump that is on the same entity: every
	 * #LrgPowered there gets its speed.
	 *
	 * Since: 0.42
	 */
	shaft_props[SHAFT_POWERS] = g_param_spec_boolean ("powers", NULL, "Turns the fan or pump on its entity", FALSE, FLAGS);
	g_object_class_install_properties (object_class, N_SHAFT_PROPS, shaft_props);
}

static void
lrg_shaft_component_init (LrgShaftComponent *self)
{
	self->inertia = 0.1f;
	self->load_rpm = 1500.0f;
	self->throttle = 1.0f;
	self->axis[1] = 1.0f;
}

LrgShaftComponent *
lrg_shaft_component_new (gfloat inertia)
{
	return g_object_new (LRG_TYPE_SHAFT_COMPONENT, "inertia", inertia, NULL);
}

/* ==========================================================================
 * gearbox3d
 * ========================================================================== */

G_DEFINE_FINAL_TYPE (LrgGearboxComponent, lrg_gearbox_component, LRG_TYPE_COMPONENT)

enum
{
	GEARBOX_0,
	GEARBOX_KIND,
	GEARBOX_FROM,
	GEARBOX_TO,
	GEARBOX_SECOND,
	GEARBOX_RATIO,
	GEARBOX_EFFICIENCY,
	GEARBOX_MOST,
	GEARBOX_ENGAGED,
	GEARBOX_BREAKS,
	GEARBOX_BROKEN,
	N_GEARBOX_PROPS
};

static GParamSpec *gearbox_props[N_GEARBOX_PROPS];
static guint       broken_signal;

gboolean
lrg_gearbox_component_read (LrgGearboxComponent *self,
                            LrgDriveReading     *reading)
{
	g_return_val_if_fail (LRG_IS_GEARBOX_COMPONENT (self), FALSE);
	g_return_val_if_fail (reading != NULL, FALSE);

	return read_place (&self->place, self->place.id, reading);
}

void
_lrg_gearbox_component_break (LrgGearboxComponent *self)
{
	self->broken = TRUE;
	g_object_notify_by_pspec (G_OBJECT (self), gearbox_props[GEARBOX_BROKEN]);
	g_signal_emit (self, broken_signal, 0);
}

static void
lrg_gearbox_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgGearboxComponent *self = LRG_GEARBOX_COMPONENT (object);

	switch (prop_id)
	{
	case GEARBOX_KIND: g_value_set_enum (value, (gint) self->is.kind); break;
	case GEARBOX_FROM: g_value_set_string (value, self->from); break;
	case GEARBOX_TO: g_value_set_string (value, self->to); break;
	case GEARBOX_SECOND: g_value_set_string (value, self->second); break;
	case GEARBOX_RATIO: g_value_set_float (value, (gfloat) self->is.ratio); break;
	case GEARBOX_EFFICIENCY: g_value_set_float (value, (gfloat) self->is.efficiency); break;
	case GEARBOX_MOST: g_value_set_float (value, (gfloat) self->is.most); break;
	case GEARBOX_ENGAGED: g_value_set_float (value, (gfloat) self->is.engaged); break;
	case GEARBOX_BREAKS: g_value_set_boolean (value, self->breaks); break;
	case GEARBOX_BROKEN: g_value_set_boolean (value, self->broken); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_gearbox_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgGearboxComponent *self = LRG_GEARBOX_COMPONENT (object);

	switch (prop_id)
	{
	case GEARBOX_KIND: self->is.kind = (LrgDriveLinkKind) g_value_get_enum (value); break;
	case GEARBOX_FROM: take_text (&self->from, value); break;
	case GEARBOX_TO: take_text (&self->to, value); break;
	case GEARBOX_SECOND: take_text (&self->second, value); break;
	case GEARBOX_RATIO:
		/* a gear that turns nothing is one that is not engaged */
		if (fabsf (g_value_get_float (value)) >= 1e-6f)
			self->is.ratio = (gdouble) g_value_get_float (value);
		break;
	case GEARBOX_EFFICIENCY: self->is.efficiency = (gdouble) g_value_get_float (value); break;
	case GEARBOX_MOST: self->is.most = (gdouble) g_value_get_float (value); break;
	case GEARBOX_ENGAGED: self->is.engaged = (gdouble) g_value_get_float (value); break;
	case GEARBOX_BREAKS: self->breaks = g_value_get_boolean (value); break;
	case GEARBOX_BROKEN: self->broken = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	/* these two may change at any time, the others make it another one */
	if (prop_id != GEARBOX_RATIO && prop_id != GEARBOX_ENGAGED)
		self->place.placed = FALSE;
}

static void
lrg_gearbox_component_finalize (GObject *object)
{
	LrgGearboxComponent *self = LRG_GEARBOX_COMPONENT (object);

	_lrg_machine_place_clear (&self->place);
	g_free (self->from);
	g_free (self->to);
	g_free (self->second);
	G_OBJECT_CLASS (lrg_gearbox_component_parent_class)->finalize (object);
}

static void
lrg_gearbox_component_class_init (LrgGearboxComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_gearbox_component_get_property;
	object_class->set_property = lrg_gearbox_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_exited = part_world_exited;
	object_class->finalize = lrg_gearbox_component_finalize;

	/**
	 * LrgGearboxComponent:kind:
	 *
	 * What it is.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_KIND] = g_param_spec_enum ("kind", NULL, "What it is", LRG_TYPE_DRIVE_LINK_KIND, LRG_DRIVE_LINK_GEAR, FLAGS);
	/**
	 * LrgGearboxComponent:from:
	 *
	 * Path, name or GUID of the entity whose shaft drives; empty: its own.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_FROM] = g_param_spec_string ("from", NULL, "Entity whose shaft drives, empty: its own", NULL, FLAGS);
	/**
	 * LrgGearboxComponent:to:
	 *
	 * That of the shaft that is driven; empty: the housing, as a brake or a pawl has.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_TO] = g_param_spec_string ("to", NULL, "Entity whose shaft is driven, empty: the housing", NULL, FLAGS);
	/**
	 * LrgGearboxComponent:second:
	 *
	 * That of the other shaft that a differential drives.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_SECOND] = g_param_spec_string ("second", NULL, "The other one of a differential", NULL, FLAGS);
	/**
	 * LrgGearboxComponent:ratio:
	 *
	 * Turns of the driven shaft for each of the driving one; less than nothing: the
	 * other way round.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_RATIO] = g_param_spec_float ("ratio", NULL, "Turns behind it for each before it", -1e6f, 1e6f, 1.0f, FLAGS);
	/**
	 * LrgGearboxComponent:efficiency:
	 *
	 * How much of what goes in comes out.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_EFFICIENCY] = g_param_spec_float ("efficiency", NULL, "How much of what goes in comes out", 0.01f, 1.0f, 1.0f, FLAGS);
	/**
	 * LrgGearboxComponent:most:
	 *
	 * N m at the driving shaft that it bears before it slips, 0: any.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_MOST] = g_param_spec_float ("most", NULL, "N m it bears before it slips, 0: any", 0.0f, 1e9f, 0.0f, FLAGS);
	/**
	 * LrgGearboxComponent:engaged:
	 *
	 * How far a clutch or a brake is, 0 to 1; a gear at 0 is out.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_ENGAGED] = g_param_spec_float ("engaged", NULL, "0 lets go, 1 holds", 0.0f, 1.0f, 1.0f, FLAGS);
	/**
	 * LrgGearboxComponent:breaks:
	 *
	 * Whether more than #LrgGearboxComponent:most breaks it and not only makes it slip.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_BREAKS] = g_param_spec_boolean ("breaks", NULL, "More than most breaks it", FALSE, FLAGS);
	/**
	 * LrgGearboxComponent:broken:
	 *
	 * Whether it is. Set it %FALSE to repair it.
	 *
	 * Since: 0.42
	 */
	gearbox_props[GEARBOX_BROKEN] = g_param_spec_boolean ("broken", NULL, "It joins nothing any more", FALSE, FLAGS);
	g_object_class_install_properties (object_class, N_GEARBOX_PROPS, gearbox_props);

	/**
	 * LrgGearboxComponent::broken:
	 * @self: the gearbox
	 *
	 * More was asked of it than it bears.
	 *
	 * Since: 0.42
	 */
	broken_signal = g_signal_new ("broken", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_gearbox_component_init (LrgGearboxComponent *self)
{
	self->is.ratio = self->is.efficiency = self->is.engaged = 1.0;
}

LrgGearboxComponent *
lrg_gearbox_component_new (LrgDriveLinkKind  kind,
                           const gchar      *from,
                           const gchar      *to)
{
	return g_object_new (LRG_TYPE_GEARBOX_COMPONENT, "kind", kind, "from", from, "to", to, NULL);
}

/* ==========================================================================
 * winch3d
 * ========================================================================== */

G_DEFINE_FINAL_TYPE (LrgWinchComponent, lrg_winch_component, LRG_TYPE_COMPONENT)

enum
{
	WINCH_0,
	WINCH_RADIUS,
	WINCH_LEAST,
	WINCH_INERTIA,
	WINCH_SHAFT,
	N_WINCH_PROPS
};

static GParamSpec *winch_props[N_WINCH_PROPS];

gdouble
lrg_winch_component_get_length (LrgWinchComponent *self)
{
	g_return_val_if_fail (LRG_IS_WINCH_COMPONENT (self), 0.0);

	return MAX (self->length, 0.0);
}

gdouble
lrg_winch_component_get_tension (LrgWinchComponent *self)
{
	g_return_val_if_fail (LRG_IS_WINCH_COMPONENT (self), 0.0);

	return self->tension;
}

static void
lrg_winch_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgWinchComponent *self = LRG_WINCH_COMPONENT (object);

	switch (prop_id)
	{
	case WINCH_RADIUS: g_value_set_float (value, self->radius); break;
	case WINCH_LEAST: g_value_set_float (value, self->least); break;
	case WINCH_INERTIA: g_value_set_float (value, self->inertia); break;
	case WINCH_SHAFT: g_value_set_string (value, self->shaft); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_winch_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgWinchComponent *self = LRG_WINCH_COMPONENT (object);

	switch (prop_id)
	{
	case WINCH_RADIUS: take_float (&self->radius, value); break;
	case WINCH_LEAST: take_float (&self->least, value); break;
	case WINCH_INERTIA: take_float (&self->inertia, value); break;
	case WINCH_SHAFT:
		take_text (&self->shaft, value);
		self->place.placed = FALSE;
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_winch_component_finalize (GObject *object)
{
	LrgWinchComponent *self = LRG_WINCH_COMPONENT (object);

	_lrg_machine_place_clear (&self->place);
	g_free (self->shaft);
	G_OBJECT_CLASS (lrg_winch_component_parent_class)->finalize (object);
}

static void
lrg_winch_component_class_init (LrgWinchComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_winch_component_get_property;
	object_class->set_property = lrg_winch_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_exited = part_world_exited;
	object_class->finalize = lrg_winch_component_finalize;

	/**
	 * LrgWinchComponent:radius:
	 *
	 * Metres from the middle of the drum to the rope. A shaft that turns forward winds
	 * it in.
	 *
	 * Since: 0.42
	 */
	winch_props[WINCH_RADIUS] = g_param_spec_float ("radius", NULL, "Metres of its drum", 1e-3f, 1e3f, 0.1f, FLAGS);
	/**
	 * LrgWinchComponent:least:
	 *
	 * Metres of rope that stay out: there the drum stops.
	 *
	 * Since: 0.42
	 */
	winch_props[WINCH_LEAST] = g_param_spec_float ("least", NULL, "Metres of rope that stay out", 0.0f, 1e6f, 0.5f, FLAGS);
	/**
	 * LrgWinchComponent:inertia:
	 *
	 * kg m2 of its drum.
	 *
	 * Since: 0.42
	 */
	winch_props[WINCH_INERTIA] = g_param_spec_float ("inertia", NULL, "kg m2 of its drum", 1e-6f, 1e9f, 0.1f, FLAGS);
	/**
	 * LrgWinchComponent:shaft:
	 *
	 * Path, name or GUID of the entity on whose shaft the drum is; empty: its own.
	 *
	 * Since: 0.42
	 */
	winch_props[WINCH_SHAFT] = g_param_spec_string ("shaft", NULL, "Entity whose shaft has the drum, empty: its own", NULL, FLAGS);
	g_object_class_install_properties (object_class, N_WINCH_PROPS, winch_props);
}

static void
lrg_winch_component_init (LrgWinchComponent *self)
{
	self->radius = 0.1f;
	self->least = 0.5f;
	self->inertia = 0.1f;
	self->length = -1.0;
}

LrgWinchComponent *
lrg_winch_component_new (gfloat radius)
{
	return g_object_new (LRG_TYPE_WINCH_COMPONENT, "radius", radius, NULL);
}
