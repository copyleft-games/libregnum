/* lrg-car-system-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How a motor-vehicle3d carries the systems of a car: brakes with fluid, a battery, a
 * cabin.  Each is a row in the table of lrg-car-system.c and a class of its own that also
 * works without any vehicle.  The row only takes things from one to the other.
 *
 * What holds for all of them:
 *  - Off, there is no object, no step and nothing in saves.  What it would tell the others
 *    is then the stand-in that _lrg_car_begin_reading () writes.
 *  - A system looks only at the LrgCarCase, never at another system.  So any of them can be
 *    missing.
 *  - before () runs ahead of the physics step in the order of the table: it reads what the
 *    systems before it have written to case->reading in this step.
 *  - The object is an LrgSimStateful, which is how it gets into saves and rollback.
 */

#pragma once

#include "../ecs/lrg-component.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "../life/lrg-outdoors.h"
#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-car-leaks.h"
#include "lrg-car-state.h"
#include "lrg-motor-vehicle-def.h"

G_BEGIN_DECLS

/* names of switches that one object may answer to */
#define LRG_CAR_SYSTEM_NAMES 3

typedef struct _LrgCarCase        LrgCarCase;
typedef struct _LrgCarSystemClass LrgCarSystemClass;
typedef struct _LrgCarSystems     LrgCarSystems;

struct _LrgCarCase
{
	LrgComponent              *component;  /* the motor-vehicle3d, or NULL in a test */
	LrgWorld3D                *world;      /* or NULL */
	LrgEntity3D               *entity;     /* or NULL */
	LrgMotorVehicle           *vehicle;
	LrgMotorVehicleDef        *def;
	const LrgMotorVehicleSpec *spec;
	const LrgCarSwitches      *switches;
	LrgMotorControls          *controls;   /* what goes to the vehicle: a system may take away from it */
	LrgCarReading             *reading;    /* of this step; write yours */
	LrgConditions              outside;    /* K, W/m2, m/s, kg/m2s, at the vehicle */
	gdouble                    pressure;   /* Pa of the air outside */
	guint                      people;     /* a bit for each LrgOccupantSeat with somebody on it */
	guint                      unbelted;   /* and for each without a belt on */
	gboolean                   stepped;    /* after a step: the vehicle was simulated, its body did not sleep */
	gboolean                   lit_by[LRG_CAR_LOAD_LAST]; /* what is switched on, whether or not it works */

	/* What systems do to each other that no gauge shows.  Before a step it is that of a car
	 * that is well; who changes it says so in ask () or before (). */
	gdouble                    belt;         /* 1: it turns water pump and alternator; 0: it is torn */
	gdouble                    strength;     /* 1 to 0: of the engine by all that is worn or broken: multiply */
	gboolean                   seized;       /* the crank does not turn any more */
	gdouble                    worn;         /* 0 to 1: how far its cylinders are: it burns oil by that */
	gdouble                    grinds;       /* 1 or more: how much faster it wears, by its oil */
	gdouble                    heater_watts; /* W that the cabin takes out of the coolant */

	/* between cabin and glass */
	gboolean                   has_glass;    /* said in ask (): the panes tell what they took from the air of the cabin */
	gdouble                    glass_joules; /* J, and kg of water, in this step */
	gdouble                    glass_water;
	gboolean                   has_cabin;    /* said in before (): what follows is so, and not a guess */
	gdouble                    cabin_vapour; /* kg/m3 */
	gdouble                    vent_temperature; /* K of what blows on the windscreen */
	gdouble                    vent_vapour;  /* kg/m3 */
	gdouble                    screen_flow;  /* kg/s */
};

struct _LrgCarSystemClass
{
	/* the switches; which are on is a bit mask in this order */
	const gchar *names[LRG_CAR_SYSTEM_NAMES];
	/* its part of a *.vehicle.yaml, or NULL */
	const gchar *key;

	/* Reads that part.  @node is NULL when the file has none: then it says what a vehicle
	 * of @spec and @mass usually has.  Called for each file, also when the system is off, so
	 * that mistakes are found.  Freed with free_part (). */
	gpointer (*read_part) (TerrainReader             *rd,
	                       YamlNode                  *node,
	                       const LrgMotorVehicleSpec *spec,
	                       gdouble                    mass);
	void     (*free_part) (gpointer part);

	/* An LrgSimStateful.  @part is what read_part () gave. */
	GObject * (*make)     (LrgCarCase  *of,
	                       gconstpointer part,
	                       GError      **error);
	/* Which of @names are on; more than none.  May be NULL for one name. */
	void     (*set_parts) (GObject *object,
	                       guint    parts);
	void     (*before)    (GObject    *object,
	                       LrgCarCase *of,
	                       gdouble     seconds);
	/* after the physics step; may be NULL */
	void     (*after)     (GObject    *object,
	                       LrgCarCase *of,
	                       gdouble     seconds);
	/* It is switched off: gives back to the vehicle what it had taken.  @object is NULL when
	 * a save had it on and it is off here.  May be NULL. */
	void     (*drop)      (GObject    *object,
	                       LrgCarCase *of);
	/* Ahead of before () of all systems: what it wants of those that come before it in the
	 * table, by its state alone: a load in lit_by, a torn belt.  May be NULL. */
	void     (*ask)       (GObject    *object,
	                       LrgCarCase *of);
	/* After before () of all: takes what those that come after it have written.  What it makes
	 * of that is told from the next step on, so it is kept in its state.  May be NULL. */
	void     (*settle)    (GObject    *object,
	                       LrgCarCase *of,
	                       gdouble     seconds);
};

/* the rows, each in a file of its own */
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_electric_class;
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_cooling_class;
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_oil_class;
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_wear_class;
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_tire_air_class;
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_brakes_class;
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_cabin_class;
G_GNUC_INTERNAL extern const LrgCarSystemClass _lrg_car_glass_class;

/* The rows, in the order that they are worked out. */
G_GNUC_INTERNAL const LrgCarSystemClass * const * _lrg_car_system_list (guint *n);

/* -- the parts of a file, held by the LrgMotorVehicleDef -- */

G_GNUC_INTERNAL gboolean      _lrg_car_system_is_key      (const gchar *key);
/* gpointer for each row; NULL when one of them is wrong, and then @rd has the error */
G_GNUC_INTERNAL gpointer *    _lrg_car_system_read_parts  (TerrainReader             *rd,
                                                           YamlMapping               *vehicle,
                                                           const LrgMotorVehicleSpec *spec,
                                                           gdouble                    mass);
G_GNUC_INTERNAL void          _lrg_car_system_free_parts  (gpointer *parts);
G_GNUC_INTERNAL gconstpointer _lrg_motor_vehicle_def_get_part (LrgMotorVehicleDef *self,
                                                           guint               row);

/* -- those of one vehicle, held by its component -- */

G_GNUC_INTERNAL LrgCarSystems * _lrg_car_systems_new    (void);
G_GNUC_INTERNAL void            _lrg_car_systems_free   (LrgCarSystems *self);
/* Makes and drops until those of @parts (a mask of names for each row) are there. */
G_GNUC_INTERNAL void            _lrg_car_systems_choose (LrgCarSystems *self,
                                                         LrgCarCase    *of,
                                                         const guint   *parts);
G_GNUC_INTERNAL gboolean        _lrg_car_systems_are_any (LrgCarSystems *self);
G_GNUC_INTERNAL void            _lrg_car_systems_before (LrgCarSystems *self,
                                                         LrgCarCase    *of,
                                                         gdouble        seconds);
G_GNUC_INTERNAL void            _lrg_car_systems_after  (LrgCarSystems *self,
                                                         LrgCarCase    *of,
                                                         gdouble        seconds);
/* that answers to the switch @name, or NULL */
G_GNUC_INTERNAL GObject *       _lrg_car_systems_get    (LrgCarSystems *self,
                                                         const gchar   *name);
G_GNUC_INTERNAL void            _lrg_car_systems_save   (LrgCarSystems  *self,
                                                         LrgStateBuffer *buffer);
/* What is not there now is passed over, and what the save does not have is made anew. */
G_GNUC_INTERNAL gboolean        _lrg_car_systems_load   (LrgCarSystems   *self,
                                                         LrgCarCase      *of,
                                                         LrgStateBuffer  *buffer,
                                                         GError         **error);

/* Tells the engine of->strength and of->seized, once all have said theirs: in settle (). */
G_GNUC_INTERNAL void            _lrg_car_give_strength  (LrgCarCase *of);

/* What of @names runs out now, for the car-leaks3d of the car, if there is one; the others are
 * dry.  @is may be NULL when there are none. */
G_GNUC_INTERNAL void            _lrg_car_tell_leaks     (LrgCarCase          *of,
                                                         const gchar * const *names,
                                                         const LrgCarLeak    *is,
                                                         guint                n);

/* What was read last is not in the state of a vehicle.  The systems go by it, so a component
 * that has any saves it, and gives it back with this. */
G_GNUC_INTERNAL void            _lrg_motor_vehicle_put_reading (LrgMotorVehicle       *self,
                                                                const LrgMotorReading *reading);

/* What a car that is well has, and what is switched on, into of->reading and of->lit_by. */
G_GNUC_INTERNAL void            _lrg_car_begin_reading  (LrgCarCase *of);

/* -- reading numbers of a part -- */

/* A number at @key, or @out as it was without that key; also a list of @n of them. */
G_GNUC_INTERNAL gboolean        _lrg_car_read_number    (TerrainReader *rd,
                                                         YamlMapping   *map,
                                                         const gchar   *path,
                                                         const gchar   *key,
                                                         gdouble        least,
                                                         gdouble        most,
                                                         gdouble       *out);
/* [x, y, z] in m, in the frame of the vehicle; @out stays as it was without @key */
G_GNUC_INTERNAL gboolean        _lrg_car_read_place     (TerrainReader *rd,
                                                         YamlMapping   *map,
                                                         const gchar   *path,
                                                         const gchar   *key,
                                                         gdouble       *out);
/* FALSE with an error when @map has a key that is not among @keys (ends with NULL). */
G_GNUC_INTERNAL gboolean        _lrg_car_read_only      (TerrainReader      *rd,
                                                         YamlMapping        *map,
                                                         const gchar        *path,
                                                         const gchar *const *keys);

G_END_DECLS
