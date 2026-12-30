/* lrg-crash-test.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCrashTest: a vehicle file against a wall, a block or another car, in a world of its own.
 *
 * docs/modules/automotive/crash-test.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-motor-vehicle-def.h"
#include "lrg-occupant.h"

G_BEGIN_DECLS

#define LRG_TYPE_CRASH_TEST     (lrg_crash_test_get_type ())
#define LRG_TYPE_CRASH_OBSTACLE (lrg_crash_obstacle_get_type ())
#define LRG_TYPE_CRASH_SIDE     (lrg_crash_side_get_type ())
#define LRG_CRASH_TEST_ERROR    (lrg_crash_test_error_quark ())

/**
 * LRG_CRASH_TEST_RATE:
 *
 * How many values the curve of an #LrgCrashTest has for each second.
 *
 * Since: 0.49
 */
#define LRG_CRASH_TEST_RATE (480)

/**
 * LrgCrashTestError:
 * @LRG_CRASH_TEST_ERROR_SETUP: a number of the setup is out of its range
 * @LRG_CRASH_TEST_ERROR_VEHICLE: the vehicle does not stand on its wheels, or is stuck in the road
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_CRASH_TEST_ERROR_SETUP,
	LRG_CRASH_TEST_ERROR_VEHICLE
} LrgCrashTestError;

/**
 * LrgCrashObstacle:
 * @LRG_CRASH_OBSTACLE_WALL: a wall that stands
 * @LRG_CRASH_OBSTACLE_BLOCK: a block that stands free and is pushed away
 * @LRG_CRASH_OBSTACLE_VEHICLE: the same vehicle, which comes along as fast
 *
 * What a vehicle is driven into.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_CRASH_OBSTACLE_WALL,
	LRG_CRASH_OBSTACLE_BLOCK,
	LRG_CRASH_OBSTACLE_VEHICLE
} LrgCrashObstacle;

/**
 * LrgCrashSide:
 * @LRG_CRASH_SIDE_FRONT: with its nose
 * @LRG_CRASH_SIDE_REAR: with its tail
 * @LRG_CRASH_SIDE_LEFT: sideways, on its left
 * @LRG_CRASH_SIDE_RIGHT: sideways, on its right
 *
 * What a vehicle hits something with.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_CRASH_SIDE_FRONT,
	LRG_CRASH_SIDE_REAR,
	LRG_CRASH_SIDE_LEFT,
	LRG_CRASH_SIDE_RIGHT
} LrgCrashSide;

typedef struct _LrgCrashTestSetup  LrgCrashTestSetup;
typedef struct _LrgCrashTestResult LrgCrashTestResult;

/**
 * LrgCrashTestSetup:
 * @speed: m/s, 2.5 to 60. 15.56 (56 km/h) at first
 * @side: what it hits with
 * @overlap: how much of that side is hit, 0.1 to 1; 1 at first
 * @from_right: which part that is when @overlap is less than 1: seen from its seat towards
 *   what it hits, the left one or the right one
 * @obstacle: what is hit
 * @mass: kg of a block, 10 to 100000; 1500 at first
 * @yields: whether it has a frame that yields, which is the system `crumple`; %TRUE at first
 * @belted: whether driver and passenger wear their belts; %TRUE at first
 * @half: m, half of its length, height and width; 0: worked out from its axles
 * @middle: m, where the middle of that is; only read when @half is not 0
 * @seconds: how long it is watched after it was let go, 0.1 to 5; 0.8 at first
 *
 * Begin with lrg_crash_test_setup_init().
 *
 * Since: 0.49
 */
struct _LrgCrashTestSetup
{
	gdouble          speed;
	LrgCrashSide     side;
	gdouble          overlap;
	gboolean         from_right;
	LrgCrashObstacle obstacle;
	gdouble          mass;
	gboolean         yields;
	gboolean         belted;
	gdouble          half[3];
	gdouble          middle[3];
	gdouble          seconds;
};

/**
 * LrgCrashTestResult:
 * @hardest: g, the most that slowed it down, over 4 ms
 * @mean: g, over @lasted
 * @lasted: s from the first 1.5 g until 95 % of the change of its speed is over
 * @back: m/s that it came back with; less than 0: it went on
 * @crush: m that front, rear, left and right are shorter now
 * @bent: J that bent its frame
 * @people: the loads on the dummies of driver and passenger, by #LrgOccupantSeat
 * @risk: how probable it is that each is hurt badly, 0 to 1: `any` of #LrgOccupantRisks
 *
 * What came out.
 *
 * Since: 0.49
 */
struct _LrgCrashTestResult
{
	gdouble          hardest;
	gdouble          mean;
	gdouble          lasted;
	gdouble          back;
	gdouble          crush[4];
	gdouble          bent;
	LrgOccupantLoads people[LRG_OCCUPANT_SEAT_LAST];
	gdouble          risk[LRG_OCCUPANT_SEAT_LAST];
};

/**
 * LrgCrashTest:
 *
 * A crash hall for one vehicle file. It needs no window, and the same setup gives the same
 * numbers each time.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCrashTest, lrg_crash_test, LRG, CRASH_TEST, GObject)

LRG_AVAILABLE_IN_ALL
GType lrg_crash_obstacle_get_type (void) G_GNUC_CONST;

LRG_AVAILABLE_IN_ALL
GType lrg_crash_side_get_type (void) G_GNUC_CONST;

LRG_AVAILABLE_IN_ALL
GQuark lrg_crash_test_error_quark (void);

/**
 * lrg_crash_test_setup_init:
 * @setup: (out caller-allocates): gets 56 km/h with the whole front against a wall
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crash_test_setup_init (LrgCrashTestSetup *setup);

/**
 * lrg_crash_test_new:
 * @def: (transfer none): what a vehicle file says
 *
 * Returns: (transfer full): a new #LrgCrashTest
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgCrashTest * lrg_crash_test_new (LrgMotorVehicleDef *def);

/**
 * lrg_crash_test_run:
 * @self: an #LrgCrashTest
 * @setup: how
 * @error: (nullable): return location for an error
 *
 * Makes a world, crashes the vehicle in it and takes the world away again. That takes about
 * a tenth of a second.
 *
 * Returns: whether it came to a test; without one the last result stays
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_crash_test_run (LrgCrashTest             *self,
                             const LrgCrashTestSetup  *setup,
                             GError                  **error);

/**
 * lrg_crash_test_get_result:
 * @self: an #LrgCrashTest
 * @out: (out caller-allocates): gets it; all 0 before the first test
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crash_test_get_result (LrgCrashTest       *self,
                                LrgCrashTestResult *out);

/**
 * lrg_crash_test_get_curve:
 * @self: an #LrgCrashTest
 * @n: (out): how many values there are
 *
 * What slowed it down over time, %LRG_CRASH_TEST_RATE values for each second, from just
 * before it touched.
 *
 * Returns: (transfer none) (array length=n) (nullable): g; until the next test
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_crash_test_get_curve (LrgCrashTest *self,
                                         guint        *n);

/**
 * lrg_crash_test_get_broken:
 * @self: an #LrgCrashTest
 *
 * What broke, in the order in which it did: names as `cooling/radiator` or
 * `body/door-left`, whether or not the system that has it is on.
 *
 * Returns: (transfer none) (array zero-terminated=1): names, until the next test
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_crash_test_get_broken (LrgCrashTest *self);

/**
 * lrg_crash_test_get_amount:
 * @self: an #LrgCrashTest
 * @name: one of lrg_crash_test_get_broken()
 *
 * Returns: how badly it is broken, 0 to 1; 0 for a name that is not among them
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_crash_test_get_amount (LrgCrashTest *self,
                                   const gchar  *name);

G_END_DECLS
