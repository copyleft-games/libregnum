/* lrg-machine-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the machine of a level and its parts know of each other.
 */

#pragma once

#include "../air/lrg-air-sound.h"
#include "../world3d/lrg-entity3d.h"
#include "../electric/lrg-powered-private.h"
#include "lrg-drive-train.h"
#include "lrg-machine-component.h"
#include "lrg-machine-parts.h"
#include "lrg-motor-component.h"
#include "lrg-motor-sound.h"

G_BEGIN_DECLS

#define MACHINE_RPM (2.0 * G_PI / 60.0)

/* How a part is in a train; begins with nothing. */
typedef struct
{
	LrgDriveTrain *train;     /* weak */
	guint          id;
	gchar         *name;      /* what the machine calls it */
	guint          shaft;     /* that it is on */
	guint          own;       /* one that it had to make, as its entity has none */
	gboolean       placed;    /* what it is to be on has been looked for */
} MachinePlace;

struct _LrgShaftComponent
{
	LrgComponent parent_instance;

	gfloat       inertia;
	gfloat       rpm;         /* it begins with */
	gfloat       friction;
	gfloat       drag;
	gfloat       load;
	gfloat       load_rpm;
	LrgDriveLaw  law;
	gfloat       drive;
	gfloat       drive_rpm;
	gfloat       throttle;
	gfloat       torque;
	gfloat       axis[3];
	gboolean     powers;

	MachinePlace place;
	gboolean     has_rest;
	gfloat       rest[4];     /* its rotation before it turned */
	gdouble      drawn;       /* radians it has turned to */
	GPtrArray   *takers;
	guint64      takers_tree;
};

struct _LrgGearboxComponent
{
	LrgComponent parent_instance;

	LrgDriveLink is;          /* without its ends */
	gchar       *from;
	gchar       *to;
	gchar       *second;
	gboolean     breaks;
	gboolean     broken;
	MachinePlace place;
};

struct _LrgWinchComponent
{
	LrgComponent parent_instance;

	gfloat       radius;
	gfloat       least;
	gfloat       inertia;
	gchar       *shaft;
	MachinePlace place;       /* its id is that of the stop at the end of the rope */
	gdouble      length;      /* less than nothing: not known yet */
	gdouble      tension;
	gdouble      turned;      /* of its shaft when it last looked */
	gdouble      speed;
	gdouble      faster;      /* rad/s2 of the drum in the last step */
	gdouble      mass;        /* kg that were on the taut rope */
	gboolean     loaded;      /* its tension is that of a state and not of the rope */
};

typedef struct
{
	gdouble inertia;
	gdouble friction;
	gdouble rpm;              /* on its plate */
	gdouble watts;
	gdouble volts;
	gdouble amps;             /* at these */
	gboolean regulated;
	LrgDriveMotor drive;      /* by its plate */
	const gchar  *shaft;
} MotorPlate;

/* the parts in lrg-machine-parts.c and lrg-motor-component.c */
G_GNUC_INTERNAL MachinePlace * _lrg_motor_component_get_place (LrgMotorComponent *self);
G_GNUC_INTERNAL void           _lrg_motor_component_get_plate (LrgMotorComponent *self,
                                                               MotorPlate        *out);
/* Whether a machine turns it: a motor that none does lets no current through. */
G_GNUC_INTERNAL void           _lrg_motor_component_set_turned (LrgMotorComponent *self,
                                                                gboolean           turned);
/* What it makes against its supply. */
G_GNUC_INTERNAL void           _lrg_motor_component_set_volts (LrgMotorComponent *self,
                                                               gdouble            volts);
/* Is heard as it was in the last step. */
G_GNUC_INTERNAL void           _lrg_motor_component_sound     (LrgMotorComponent     *self,
                                                               const LrgDriveReading *now);
G_GNUC_INTERNAL void           _lrg_gearbox_component_break   (LrgGearboxComponent *self);
/* Turns its entity, and tells what is on it how fast. */
G_GNUC_INTERNAL void           _lrg_shaft_component_turn      (LrgShaftComponent     *self,
                                                               const LrgDriveReading *now);
G_GNUC_INTERNAL void           _lrg_shaft_component_rest      (LrgShaftComponent *self);

G_GNUC_INTERNAL void _lrg_machine_place_clear (MachinePlace *place);
/* Takes a part out of its machine; what was on its shaft looks for another. */
G_GNUC_INTERNAL void _lrg_machine_part_leave (LrgComponent *component);

/* Puts back what a shaft was doing. */
G_GNUC_INTERNAL gboolean _lrg_drive_train_put (LrgDriveTrain *self,
                                               guint          shaft,
                                               gdouble        speed,
                                               gdouble        turned);

G_END_DECLS
