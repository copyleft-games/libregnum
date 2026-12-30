/* lrg-vehicle-net-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgVehicleNet and LrgVehicleReplica share: the records of the wire and how a vehicle
 * is shown that somebody else simulates.
 *
 * The wire is described in docs/modules/automotive/net.org#vehicle-net-wire; whoever changes
 * it raises LRG_VEHICLE_WIRE_VERSION and that page.
 */

#pragma once

#include "../physics/lrg-body-state-private.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-motor-input.h"

G_BEGIN_DECLS

#define LRG_VEHICLE_WIRE_VERSION (1u)
#define LRG_VEHICLE_WIRE_WHEELS  (2u * LRG_MOTOR_VEHICLE_AXLES)
#define LRG_VEHICLE_WIRE_PAGE    'P'     /* server to viewer */
#define LRG_VEHICLE_WIRE_WHOLE   'W'     /* a part of the whole state of the viewer's own car */
#define LRG_VEHICLE_WIRE_REPORT  'R'     /* viewer to server */
#define LRG_VEHICLE_WIRE_HEAD    (4u)    /* "Lv", version, kind */
#define LRG_VEHICLE_WIRE_AHEAD   (64u)   /* ticks that inputs may be ahead */
#define LRG_VEHICLE_WIRE_INPUTS  (32u)   /* most inputs of a report */
#define LRG_VEHICLE_WIRE_BIGGEST (1u << 20)   /* bytes of a whole state, unpacked */

typedef struct
{
	gdouble  height;       /* m, as LrgMotorWheel */
	gdouble  spin;         /* rad/s */
	gdouble  turned;       /* rad; not on the wire: the viewer adds up the spin */
	gdouble  slides;       /* m/s */
	gdouble  load;         /* N */
	gdouble  thrown;       /* kg/s of soil */
	gboolean on_ground;
} LrgVehicleShownWheel;

/* One vehicle at one moment.  Place and speed are those of the origin of its body. */
typedef struct
{
	gdouble              at[3];
	gdouble              turn[4];
	gdouble              speed[3];     /* m/s */
	gdouble              spin[3];      /* rad/s */
	gdouble              rack;         /* -1 to 1 */
	gdouble              rpm;
	gint                 gear;
	gboolean             running;
	LrgMotorInput        input;
	guint                n_wheels;
	LrgVehicleShownWheel wheels[LRG_VEHICLE_WIRE_WHEELS];
} LrgVehicleShown;

/* What changes seldom. */
#define LRG_VEHICLE_WIRE_FAULTS (255u)
#define LRG_VEHICLE_WIRE_DENTS  (255u)
typedef struct
{
	gdouble fuel;                       /* 0 to 1 */
	gdouble charge;                     /* 0 to 1 */
	guint   n_wheels;
	gdouble pressure[LRG_VEHICLE_WIRE_WHEELS];     /* kPa */
	gdouble bent[LRG_VEHICLE_WIRE_WHEELS][5];      /* m ahead, up, right; rad of camber and toe */
	guint   n_faults;                   /* how many the list of its faults has */
	gdouble faults[LRG_VEHICLE_WIRE_FAULTS];
	guint   n_dents;                    /* nodes of the frame, 0 while it is as made */
	gdouble dents[LRG_VEHICLE_WIRE_DENTS][3];      /* m that each has moved */
} LrgVehicleSlow;

/* -- the wire, lrg-vehicle-net-wire.c -- */

G_GNUC_INTERNAL void     _lrg_vehicle_wire_begin       (GByteArray            *out,
                                                        guint8                 kind);
/* FALSE with an error of G_IO_ERROR: NOT_SUPPORTED for another version, else INVALID_DATA. */
G_GNUC_INTERNAL gboolean _lrg_vehicle_wire_check       (GBytes                *bytes,
                                                        guint8                *kind,
                                                        GError               **error);
G_GNUC_INTERNAL void     _lrg_vehicle_wire_put         (GByteArray            *out,
                                                        guint64                value,
                                                        guint                  n_bytes);
/* Seven bits a byte. */
G_GNUC_INTERNAL void     _lrg_vehicle_wire_put_count   (GByteArray            *out,
                                                        guint32                value);

typedef struct
{
	const guint8 *data;
	gsize         size;
	gsize         at;
	gboolean      bad;                  /* it read past the end, or something that cannot be */
} LrgVehicleReader;

G_GNUC_INTERNAL void     _lrg_vehicle_reader_init      (LrgVehicleReader      *self,
                                                        GBytes                *bytes);
G_GNUC_INTERNAL guint64  _lrg_vehicle_reader_get       (LrgVehicleReader      *self,
                                                        guint                  n_bytes);
G_GNUC_INTERNAL guint32  _lrg_vehicle_reader_get_count (LrgVehicleReader      *self);

G_GNUC_INTERNAL void     _lrg_vehicle_shown_write      (const LrgVehicleShown *self,
                                                        GByteArray            *out);
G_GNUC_INTERNAL gboolean _lrg_vehicle_shown_read       (LrgVehicleShown       *self,
                                                        LrgVehicleReader      *reader);
G_GNUC_INTERNAL void     _lrg_vehicle_slow_write       (const LrgVehicleSlow  *self,
                                                        GByteArray            *out);
G_GNUC_INTERNAL gboolean _lrg_vehicle_slow_read        (LrgVehicleSlow        *self,
                                                        LrgVehicleReader      *reader);

/* -- a car that is told how it stands, lrg-motor-vehicle.c and its component -- */

/* Wheels, revs and gear as they are in @shown; what they stand on is felt where they are now.
 * The vehicle must be on no body; @body is the one that its feelers pass through. */
G_GNUC_INTERNAL void     _lrg_motor_vehicle_show       (LrgMotorVehicle       *self,
                                                        LrgDynamicsWorld      *world,
                                                        guint                  body,
                                                        const LrgVehicleShown *shown,
                                                        gdouble                seconds);
/* Whether it was simulated since this was asked last.  The wheels of one whose body sleeps say
 * what they did before that, or, after a state was loaded, nothing that can be used. */
G_GNUC_INTERNAL gboolean _lrg_motor_vehicle_take_stepped (LrgMotorVehicle    *self);
G_GNUC_INTERNAL gdouble  _lrg_motor_vehicle_get_rack   (LrgMotorVehicle       *self);

/* While it is guided a car is not simulated: its body is moved as said, its wheels, sounds and
 * gauges go by what was shown last. */
G_GNUC_INTERNAL void     _lrg_motor_vehicle_component_set_guided (LrgMotorVehicleComponent *self,
                                                                  gboolean                  guided);
G_GNUC_INTERNAL void     _lrg_motor_vehicle_component_show       (LrgMotorVehicleComponent *self,
                                                                  const LrgVehicleShown    *shown);
/* FALSE when it is on no body yet. */
G_GNUC_INTERNAL gboolean _lrg_motor_vehicle_component_look_at    (LrgMotorVehicleComponent *self,
                                                                  LrgVehicleShown          *out);
G_GNUC_INTERNAL gboolean _lrg_motor_vehicle_component_get_body   (LrgMotorVehicleComponent *self,
                                                                  LrgBodyState             *out);
G_GNUC_INTERNAL gboolean _lrg_motor_vehicle_component_put_body   (LrgMotorVehicleComponent *self,
                                                                  const LrgBodyState       *state);
G_GNUC_INTERNAL gboolean _lrg_motor_vehicle_component_get_slow   (LrgMotorVehicleComponent *self,
                                                                  LrgVehicleSlow           *out);
G_GNUC_INTERNAL void     _lrg_motor_vehicle_component_put_slow   (LrgMotorVehicleComponent *self,
                                                                  const LrgVehicleSlow     *slow);
/* What it is drawn beside where it is, in the world: how far it was put right just now. */
G_GNUC_INTERNAL void     _lrg_motor_vehicle_component_set_aside  (LrgMotorVehicleComponent *self,
                                                                  const gfloat             *offset,
                                                                  const gfloat             *turn);

G_END_DECLS
