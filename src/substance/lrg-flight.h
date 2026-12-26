/* lrg-flight.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFlight: something that flies, a bullet, a splinter, an arrow, with what it takes
 * along from one place to the next: how fast it is, where its long axis points, how it
 * spins and swings, what is left of it.  There is no scene in it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ballistics.h"
#include "lrg-failure.h"

G_BEGIN_DECLS

/**
 * LRG_FLIGHT_AIR:
 *
 * kg/m3 of the air at 15 degrees and sea level, for which Miller's rule holds.
 *
 * Since: 0.38
 */
#define LRG_FLIGHT_AIR (1.225)

typedef struct _LrgFlight LrgFlight;

/**
 * LrgFlight:
 * @load: what flies: mass, size, nose, speed, strength
 * @way: (array fixed-size=3): where it goes, a unit vector
 * @axis: (array fixed-size=3): where its nose points, a unit vector
 * @momentum: (array fixed-size=3): its angular momentum, N m s: the part along @axis is
 *   its spin, the rest makes it swing and turn over
 * @luck: the state of its dice: the same one does the same
 *
 * Something on its way.
 *
 * Since: 0.38
 */
struct _LrgFlight
{
	LrgLoad load;
	gdouble way[3];
	gdouble axis[3];
	gdouble momentum[3];
	guint64 luck;
};

LRG_AVAILABLE_IN_ALL
GType lrg_flight_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FLIGHT (lrg_flight_get_type ())

/**
 * lrg_flight_copy:
 * @self: an #LrgFlight
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFlight * lrg_flight_copy (const LrgFlight *self);

/**
 * lrg_flight_free:
 * @self: (transfer full) (nullable): an #LrgFlight
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_flight_free (LrgFlight *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgFlight, lrg_flight_free)

/**
 * lrg_flight_init:
 * @self: (out caller-allocates): an #LrgFlight
 * @load: what flies, with its speed
 * @way: (array fixed-size=3): where to
 * @twist: m in which the barrel turns it round once, to the right; below 0 to the left,
 *   0 for something that does not spin
 * @wear: 0 for a good barrel, 1 for one that turns nothing any more
 * @rules: (nullable): constants, %NULL for the real ones
 * @seed: the same one swings the same way
 *
 * As it leaves a barrel: spinning, and swinging a little.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_flight_init (LrgFlight           *self,
                      const LrgLoad       *load,
                      const gdouble       *way,
                      gdouble              twist,
                      gdouble              wear,
                      const LrgBallistics *rules,
                      guint64              seed);

/**
 * lrg_flight_get_yaw:
 * @self: an #LrgFlight
 *
 * Returns: radians between its axis and its way: 0 nose first, a right angle across, pi
 *   base first
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flight_get_yaw (const LrgFlight *self);

/**
 * lrg_flight_get_spin:
 * @self: an #LrgFlight
 *
 * Returns: radians a second about its own axis
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flight_get_spin (const LrgFlight *self);

/**
 * lrg_flight_get_turning:
 * @self: an #LrgFlight
 *
 * Returns: radians a second its axis turns with: how fast it tumbles
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flight_get_turning (const LrgFlight *self);

/**
 * lrg_flight_get_stability:
 * @self: an #LrgFlight
 * @density: of the air, kg/m3; #LRG_FLIGHT_AIR
 * @rules: (nullable): constants, %NULL for the real ones
 *
 * Miller's rule, with the spin it has now.  Above 1 the spin holds the nose in front,
 * below it the bullet turns over.
 *
 * Returns: the gyroscopic stability; infinite for a ball, which has no nose
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flight_get_stability (const LrgFlight     *self,
                                  gdouble              density,
                                  const LrgBallistics *rules);

/**
 * lrg_flight_is_tumbling:
 * @self: an #LrgFlight
 * @density: of the air, kg/m3
 * @rules: (nullable): constants, %NULL for the real ones
 *
 * Returns: whether it goes head over heels: it is turned by more than half a right angle,
 *   or turns so fast that its spin does not hold it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flight_is_tumbling (const LrgFlight     *self,
                                 gdouble              density,
                                 const LrgBallistics *rules);

/**
 * lrg_flight_get_shown:
 * @self: an #LrgFlight
 *
 * Returns: m2 of it one sees from where it goes to
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flight_get_shown (const LrgFlight *self);

/**
 * lrg_flight_advance:
 * @self: an #LrgFlight
 * @length: m
 * @reach: m of air in which it loses 1 - 1/e of its speed nose first, 0 for no drag
 * @density: of the air, kg/m3
 * @rules: (nullable): constants, %NULL for the real ones
 *
 * Lets it fly.  It swings, is calmed or turns over, and is slowed the more the more of
 * its side it shows.  Its way stays straight.
 *
 * Returns: seconds that took
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flight_advance (LrgFlight           *self,
                            gdouble              length,
                            gdouble              reach,
                            gdouble              density,
                            const LrgBallistics *rules);

typedef struct _LrgFlightMeeting LrgFlightMeeting;

/**
 * LrgFlightMeeting:
 * @ask: (nullable) (scope forever): who knows the numbers of what it went through
 * @substance: (nullable): given to @ask
 * @density: kg/m3 of it
 * @path: m through it
 * @normal: (array fixed-size=3): of the face it went into, towards where it came from
 * @speed_in: m/s it came with
 * @speed_out: m/s it left with
 *
 * Something a flight went through.
 *
 * Since: 0.38
 */
struct _LrgFlightMeeting
{
	LrgSubstanceAskFunc ask;
	gpointer            substance;
	gdouble             density;
	gdouble             path;
	gdouble             normal[3];
	gdouble             speed_in;
	gdouble             speed_out;
};

LRG_AVAILABLE_IN_ALL
GType lrg_flight_meeting_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FLIGHT_MEETING (lrg_flight_meeting_get_type ())

/**
 * LrgFlightDisturbance:
 * @self: what flies, before; to be left as it comes out
 * @meeting: what it goes through
 * @rules: (nullable): constants
 * @user_data: as it was registered
 *
 * A law of what going through something does to a flight: its axis, its spin, its way.
 * The speed and the shape are set by who calls.  It is called on any thread.
 *
 * Returns: %FALSE when it does not apply: the next one is asked
 *
 * Since: 0.38
 */
typedef gboolean (*LrgFlightDisturbance) (LrgFlight              *self,
                                          const LrgFlightMeeting *meeting,
                                          const LrgBallistics    *rules,
                                          gpointer                user_data);

/**
 * lrg_flight_disturb:
 * @self: an #LrgFlight with the shape it leaves with
 * @meeting: what it went through
 * @rules: (nullable): constants, %NULL for the real ones
 *
 * What a sheet, a twig, a pane or a wall it went through does to its balance: whatever
 * is dense turns it over as air does, only a thousand times as strongly, and what it
 * loses in it pushes it a little aside.  Its speed is @speed_out afterwards.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_flight_disturb (LrgFlight              *self,
                         const LrgFlightMeeting *meeting,
                         const LrgBallistics    *rules);

/**
 * lrg_flight_register_disturbance:
 * @name: of the law
 * @func: (scope notified): the law
 * @user_data: for @func
 * @destroy: (nullable): for @user_data
 *
 * Adds a law that is asked before those there are, or takes the place of the one of that
 * name.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_flight_register_disturbance (const gchar          *name,
                                      LrgFlightDisturbance  func,
                                      gpointer              user_data,
                                      GDestroyNotify        destroy);

/**
 * lrg_flight_unregister_disturbance:
 * @name: of a law
 *
 * The engine's own cannot be taken away, only be answered before.
 *
 * Returns: whether there was one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flight_unregister_disturbance (const gchar *name);

/**
 * lrg_flight_list_disturbances:
 *
 * Returns: (transfer full) (array zero-terminated=1): their names, in the order they are
 *   asked; the last, "pushed-aside", is the engine's
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_flight_list_disturbances (void);

/**
 * lrg_flight_push:
 * @self: an #LrgFlight
 * @impulse: (array fixed-size=3): N s
 * @arm: (array fixed-size=3): m from its middle to where it is pushed
 *
 * Pushes it: its way, its speed and its turning change.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_flight_push (LrgFlight     *self,
                      const gdouble *impulse,
                      const gdouble *arm);

/**
 * lrg_flight_make_load:
 * @self: an #LrgFlight
 * @load: (out caller-allocates): what a panel, a body or somebody is hit with
 *
 * Its load with #LrgLoad.yaw and #LrgLoad.axis as it flies now.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_flight_make_load (const LrgFlight *self,
                           LrgLoad         *load);

G_END_DECLS
