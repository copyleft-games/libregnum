/* lrg-occupant.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOccupant: somebody on the seat of a car while it crashes, as a crash-test dummy is one:
 * pelvis, chest, head and hands, held by seat, belt and airbag, and the loads that are
 * measured on it.
 *
 * docs/modules/automotive/occupants.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgOccupantError:
 * @LRG_OCCUPANT_ERROR_VALUE: a number of its seat cannot be
 * @LRG_OCCUPANT_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgOccupant.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_OCCUPANT_ERROR_VALUE,
	LRG_OCCUPANT_ERROR_STATE
} LrgOccupantError;

/**
 * LRG_OCCUPANT_ERROR:
 *
 * The domain of #LrgOccupantError.
 *
 * Since: 0.49
 */
#define LRG_OCCUPANT_ERROR (lrg_occupant_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_occupant_error_quark (void);

/**
 * LrgOccupantSeat:
 * @LRG_OCCUPANT_SEAT_DRIVER: behind the wheel
 * @LRG_OCCUPANT_SEAT_PASSENGER: beside the driver
 * @LRG_OCCUPANT_SEAT_LAST: how many there are
 *
 * Which seat of a car.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_OCCUPANT_SEAT_DRIVER,
	LRG_OCCUPANT_SEAT_PASSENGER,
	LRG_OCCUPANT_SEAT_LAST
} LrgOccupantSeat;

#define LRG_TYPE_OCCUPANT_SEAT (lrg_occupant_seat_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_occupant_seat_get_type (void) G_GNUC_CONST;

typedef struct _LrgOccupantSpec    LrgOccupantSpec;
typedef struct _LrgOccupantReading LrgOccupantReading;
typedef struct _LrgOccupantLoads   LrgOccupantLoads;
typedef struct _LrgOccupantRisks   LrgOccupantRisks;
typedef struct _LrgOccupantLedger  LrgOccupantLedger;

/**
 * LrgOccupantSpec:
 * @mass: kg of the person, 30 to 200
 * @hip: (array fixed-size=3): m, the middle between the hip joints
 * @recline: rad that the back leans back
 * @belt_upper: (array fixed-size=3): m, where the belt comes from behind the shoulder
 * @belt_outer: (array fixed-size=3): m, where it ends beside the seat
 * @belt_buckle: (array fixed-size=3): m, its buckle
 * @slack: m of belt that are too long when it locks
 * @pretension: N with which the belt is pulled tight as the airbag is fired; 0: it is not
 * @limit: N at which the belt over the shoulder gives way; 0: it does not
 * @has_wheel: there is a steering wheel, and hands on it
 * @wheel: (array fixed-size=3): m, the middle of the steering wheel
 * @column: rad that its axis rises towards the driver
 * @wheel_radius: m
 * @dash: (array fixed-size=2): m, x and y of the upper rear edge of the dashboard
 * @knee_gap: m between the knees and what is before them
 * @screen: (array fixed-size=2): m, x and y of the lower edge of the windscreen
 * @screen_tilt: rad that it rises from the horizontal
 * @roof: m, y of the roof lining
 * @door_gap: m between the chest and the door
 * @bag_at: (array fixed-size=3): m, where the airbag comes out
 * @bag_rise: rad that it points up from there, and back
 * @bag_volume: m3 of the airbag when it is full; 0: there is none
 * @bag_depth: m that it is deep then
 * @bag_radius: m
 * @bag_time: s from firing until it is full
 * @bag_pressure: Pa above the air that all of its gas would have in it
 * @bag_vent: m2 of the holes that let the gas out
 *
 * Somebody and the seat they are on, in the frame of the car: x ahead, y up, z to the right.
 * Begin with lrg_occupant_spec_init().
 *
 * Since: 0.49
 */
struct _LrgOccupantSpec
{
	gdouble  mass;
	gdouble  hip[3];
	gdouble  recline;
	gdouble  belt_upper[3];
	gdouble  belt_outer[3];
	gdouble  belt_buckle[3];
	gdouble  slack;
	gdouble  pretension;
	gdouble  limit;
	gboolean has_wheel;
	gdouble  wheel[3];
	gdouble  column;
	gdouble  wheel_radius;
	gdouble  dash[2];
	gdouble  knee_gap;
	gdouble  screen[2];
	gdouble  screen_tilt;
	gdouble  roof;
	gdouble  door_gap;
	gdouble  bag_at[3];
	gdouble  bag_rise;
	gdouble  bag_volume;
	gdouble  bag_depth;
	gdouble  bag_radius;
	gdouble  bag_time;
	gdouble  bag_pressure;
	gdouble  bag_vent;
};

/**
 * LrgOccupantReading:
 * @pelvis: (array fixed-size=3): m, the middle between the hip joints
 * @chest: (array fixed-size=3): m, the middle of the chest
 * @neck: (array fixed-size=3): m, where the neck begins
 * @head: (array fixed-size=3): m, the middle of the head
 * @hands: (array fixed-size=6): m, the left hand and the right one
 * @holds: (array fixed-size=2): whether each hand holds the steering wheel
 * @moves: whether it is worked out now; else all is at rest
 * @thrown: whether they are not as they sat before: a crash is over and has left its marks
 * @shoulder_belt: N in the belt over the shoulder
 * @lap_belt: N in the belt over the lap
 * @belt_out: m by which the belt has become longer for good
 * @bag_fired: whether the airbag was fired
 * @bag_age: s since then
 * @bag_fill: 0 to 1, how much of its full depth it stands out
 * @bag_pressure: Pa above the air in it
 *
 * Where somebody is, in the frame of the car.
 *
 * Since: 0.49
 */
struct _LrgOccupantReading
{
	gdouble  pelvis[3];
	gdouble  chest[3];
	gdouble  neck[3];
	gdouble  head[3];
	gdouble  hands[6];
	gboolean holds[2];
	gboolean moves;
	gboolean thrown;
	gdouble  shoulder_belt;
	gdouble  lap_belt;
	gdouble  belt_out;
	gboolean bag_fired;
	gdouble  bag_age;
	gdouble  bag_fill;
	gdouble  bag_pressure;
};

/**
 * LrgOccupantLoads:
 * @hic15: the head injury criterion over at most 15 ms
 * @head: g that the head had for at least 3 ms
 * @chest: g that the chest had for at least 3 ms
 * @deflection: m that the breastbone was pushed in
 * @neck_tension: N that pulled at the neck
 * @neck_compression: N that pressed on it
 * @femur: N along each thigh
 * @shoulder_belt: N, the most in the belt over the shoulder
 *
 * The worst of each since the last lrg_occupant_reset(), as it is measured on a dummy.
 *
 * Since: 0.49
 */
struct _LrgOccupantLoads
{
	gdouble hic15;
	gdouble head;
	gdouble chest;
	gdouble deflection;
	gdouble neck_tension;
	gdouble neck_compression;
	gdouble femur;
	gdouble shoulder_belt;
};

/**
 * LrgOccupantRisks:
 * @head: of a serious injury of the head (AIS 3 or more), by @hic15
 * @neck: of a serious injury of the neck (AIS 3 or more), by its force
 * @chest: of a serious injury of the chest (AIS 3 or more), by @deflection
 * @femur: of a broken thigh, knee or hip (AIS 2 or more), by @femur
 * @any: of any of them
 *
 * How probable it is that an adult is hurt by such loads, 0 to 1.
 *
 * Since: 0.49
 */
struct _LrgOccupantRisks
{
	gdouble head;
	gdouble neck;
	gdouble chest;
	gdouble femur;
	gdouble any;
};

/**
 * LrgOccupantLedger:
 * @given: J that the crash gave to the body, seen from the car
 * @moving: J that are in its movement now
 * @belt: J that the belt took
 * @bag: J that the airbag took; less than 0 when it pushed more than it caught
 * @padding: J that wheel, dashboard, glass, roof and door took
 * @seat: J that the seat took
 * @body: J that the body took itself
 *
 * Where the energy went: @given is the sum of all others.
 *
 * Since: 0.49
 */
struct _LrgOccupantLedger
{
	gdouble given;
	gdouble moving;
	gdouble belt;
	gdouble bag;
	gdouble padding;
	gdouble seat;
	gdouble body;
};

/**
 * lrg_occupant_spec_init:
 * @spec: (out caller-allocates): where it goes
 * @seat: which seat; the driver has a steering wheel, the passenger a larger airbag
 * @hip: (array fixed-size=3) (nullable): m, the hips; %NULL for those of a common car
 *
 * What is usual: a man of 78 kg in a car of the middle class, everything placed about his hips.
 * The door is on the side that @hip is on.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_spec_init (LrgOccupantSpec *spec,
                             LrgOccupantSeat  seat,
                             const gdouble   *hip);

#define LRG_TYPE_OCCUPANT (lrg_occupant_get_type ())

/**
 * LrgOccupant:
 *
 * Somebody on a seat. It is asleep, and costs one comparison a step, until the car is
 * shaken by more than three g.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOccupant, lrg_occupant, LRG, OCCUPANT, GObject)

/**
 * lrg_occupant_new:
 * @spec: the seat and who is on it
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgOccupant with the belt on, or %NULL with
 *   @error set
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgOccupant * lrg_occupant_new (const LrgOccupantSpec  *spec,
                                GError                **error);

/**
 * lrg_occupant_get_spec:
 * @self: an #LrgOccupant
 * @out: (out caller-allocates): what it was made with
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_get_spec (LrgOccupant     *self,
                            LrgOccupantSpec *out);

/**
 * lrg_occupant_set_belted:
 * @self: an #LrgOccupant
 * @belted: whether the belt is on
 *
 * While a crash lasts nobody puts it on or takes it off: then it counts after that.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_set_belted (LrgOccupant *self,
                              gboolean     belted);

/**
 * lrg_occupant_get_belted:
 * @self: an #LrgOccupant
 *
 * Returns: whether the belt is on
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_occupant_get_belted (LrgOccupant *self);

/**
 * lrg_occupant_step:
 * @self: an #LrgOccupant
 * @felt: (array fixed-size=3): m/s2 that an accelerometer on the seat shows, in the frame of
 *   the car: (0, 9.81, 0) in a car that stands, x less than 0 when it is braked
 * @seconds: how long
 *
 * Goes on. It is worked out in steps of a quarter of a millisecond.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_step (LrgOccupant   *self,
                        const gdouble *felt,
                        gdouble        seconds);

/**
 * lrg_occupant_fire_bag:
 * @self: an #LrgOccupant
 *
 * Fires the airbag and pulls the belt tight, whatever the sensor says.
 *
 * Returns: %FALSE when there is none, or it was fired already
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_occupant_fire_bag (LrgOccupant *self);

/**
 * lrg_occupant_reset:
 * @self: an #LrgOccupant
 *
 * As new: they sit as before, the airbag is packed again, and no load was measured.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_reset (LrgOccupant *self);

/**
 * lrg_occupant_read:
 * @self: an #LrgOccupant
 * @out: (out caller-allocates): where they are and what holds them
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_read (LrgOccupant        *self,
                        LrgOccupantReading *out);

/**
 * lrg_occupant_get_loads:
 * @self: an #LrgOccupant
 * @out: (out caller-allocates): the worst of each
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_get_loads (LrgOccupant      *self,
                             LrgOccupantLoads *out);

/**
 * lrg_occupant_get_ledger:
 * @self: an #LrgOccupant
 * @out: (out caller-allocates): the energy since it woke up last
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_get_ledger (LrgOccupant       *self,
                              LrgOccupantLedger *out);

/**
 * lrg_occupant_loads_get_risks:
 * @loads: what was measured
 * @out: (out caller-allocates): how probable injuries are
 *
 * By the curves that the crash tests of NHTSA are rated with.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_occupant_loads_get_risks (const LrgOccupantLoads *loads,
                                   LrgOccupantRisks       *out);

/**
 * lrg_head_injury_criterion:
 * @g: (array length=n): accelerations of a head, in g, evenly over time
 * @n: how many there are
 * @step: s from one to the next
 * @window: s, the longest time that counts: 0.015 or 0.036
 *
 * The largest of t * a^2.5 over all times of at most @window, with a as the mean over that
 * time. Each number holds for one @step.
 *
 * Returns: the criterion
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_head_injury_criterion (const gdouble *g,
                                   guint          n,
                                   gdouble        step,
                                   gdouble        window);

G_END_DECLS
