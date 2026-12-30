/* lrg-vehicle-bench.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleBench: drives a vehicle file on a flat road of its own and says what it can do.
 *
 * docs/modules/automotive/tuning.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-motor-vehicle-def.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_BENCH       (lrg_vehicle_bench_get_type ())
#define LRG_TYPE_VEHICLE_BENCH_TESTS (lrg_vehicle_bench_tests_get_type ())
#define LRG_VEHICLE_BENCH_ERROR      (lrg_vehicle_bench_error_quark ())

/**
 * LRG_VEHICLE_BENCH_RATE:
 *
 * How many points a run has for each second, and steps its world.
 *
 * Since: 0.50
 */
#define LRG_VEHICLE_BENCH_RATE (60)

/**
 * LrgVehicleBenchError:
 * @LRG_VEHICLE_BENCH_ERROR_SETUP: a number of the setup is out of its range
 * @LRG_VEHICLE_BENCH_ERROR_VEHICLE: the vehicle does not drive by itself
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_VEHICLE_BENCH_ERROR_SETUP,
	LRG_VEHICLE_BENCH_ERROR_VEHICLE
} LrgVehicleBenchError;

/**
 * LrgVehicleBenchTests:
 * @LRG_VEHICLE_BENCH_SPRINT: from standing to a speed, and the quarter mile
 * @LRG_VEHICLE_BENCH_TOP_SPEED: how fast it gets
 * @LRG_VEHICLE_BENCH_BRAKES: from that speed to a stand
 * @LRG_VEHICLE_BENCH_SKID_PAD: how hard it can go round a bend
 * @LRG_VEHICLE_BENCH_STEP_STEER: how it follows a sudden turn of the wheel; it needs the bend
 *   and does it too
 * @LRG_VEHICLE_BENCH_CRUISE: what it burns at a steady speed
 * @LRG_VEHICLE_BENCH_ALL: all of them
 *
 * Since: 0.50
 */
typedef enum /*< flags >*/
{
	LRG_VEHICLE_BENCH_SPRINT = 1 << 0,
	LRG_VEHICLE_BENCH_TOP_SPEED = 1 << 1,
	LRG_VEHICLE_BENCH_BRAKES = 1 << 2,
	LRG_VEHICLE_BENCH_SKID_PAD = 1 << 3,
	LRG_VEHICLE_BENCH_STEP_STEER = 1 << 4,
	LRG_VEHICLE_BENCH_CRUISE = 1 << 5,
	LRG_VEHICLE_BENCH_ALL = 0x3f
} LrgVehicleBenchTests;

typedef struct _LrgVehicleBenchSetup  LrgVehicleBenchSetup;
typedef struct _LrgVehicleBenchResult LrgVehicleBenchResult;
typedef struct _LrgVehicleBenchPoint  LrgVehicleBenchPoint;
typedef struct _LrgVehicleBenchPull   LrgVehicleBenchPull;
typedef struct _LrgVehicleBenchRow    LrgVehicleBenchRow;

/**
 * LrgVehicleBenchSetup:
 * @tests: which ones
 * @speed: m/s that it sprints to and brakes from, 3 to 100; 27.78 (100 km/h) at first
 * @turn_speed: m/s in the bend and for the turn of the wheel, 5 to 60; 22.22 (80 km/h)
 * @cruise_speed: m/s that it burns fuel at, 3 to 80; 27.78
 * @friction: of the road, by that of dry asphalt, 0.05 to 1.5; 1
 *
 * Begin with lrg_vehicle_bench_setup_init().
 *
 * Since: 0.50
 */
struct _LrgVehicleBenchSetup
{
	LrgVehicleBenchTests tests;
	gdouble              speed;
	gdouble              turn_speed;
	gdouble              cruise_speed;
	gdouble              friction;
};

/**
 * LrgVehicleBenchResult:
 * @done: the tests that came to an end. One that never reaches the speed of a test does not
 *   do that test, and its numbers are 0
 * @sprint: s from standing to the speed
 * @quarter: s for a quarter mile, 402.3 m, from standing
 * @quarter_speed: m/s at its end
 * @top_speed: m/s
 * @brakes: m from the speed to a stand
 * @grip: g to the side, the most that it holds for half a second
 * @balance: degrees per g that its front wheels have to be turned more the harder the bend
 *   is, up to half of @grip; more than 0: it understeers
 * @limit: degrees that the front tires slip more than the rear ones at @grip; less than 0:
 *   its rear goes first
 * @tips: whether it fell over in the bend instead of sliding
 * @response: s from the turn of the wheel to 90 % of the turning it leads to
 * @overshoot: percent that it turns faster than that before it settles
 * @fuel: l for 100 km at the steady speed
 * @energy: kWh out of the battery for 100 km there
 *
 * What came out.
 *
 * Since: 0.50
 */
struct _LrgVehicleBenchResult
{
	LrgVehicleBenchTests done;
	gdouble              sprint;
	gdouble              quarter;
	gdouble              quarter_speed;
	gdouble              top_speed;
	gdouble              brakes;
	gdouble              grip;
	gdouble              balance;
	gdouble              limit;
	gboolean             tips;
	gdouble              response;
	gdouble              overshoot;
	gdouble              fuel;
	gdouble              energy;
};

/**
 * LrgVehicleBenchPoint:
 * @time: s since the test began
 * @way: m that it has gone since then
 * @speed: m/s
 * @rpm: of its engine or motor
 * @gear: that is in
 * @forward: g that it gets faster by
 * @aside: g to the right
 * @steer: degrees that its front wheels are turned to the right
 *
 * One moment of a test.
 *
 * Since: 0.50
 */
struct _LrgVehicleBenchPoint
{
	gdouble time;
	gdouble way;
	gdouble speed;
	gdouble rpm;
	gint    gear;
	gdouble forward;
	gdouble aside;
	gdouble steer;
};

/**
 * LrgVehicleBenchPull:
 * @speed: m/s
 * @rpm: of the engine, or of the motor of an electric one
 * @torque: N m at all driven wheels together
 * @force: N that they push with
 * @power: W at them
 *
 * What a gear gives with the pedal down when no tire slips and its clutch is closed.
 *
 * Since: 0.50
 */
struct _LrgVehicleBenchPull
{
	gdouble speed;
	gdouble rpm;
	gdouble torque;
	gdouble force;
	gdouble power;
};

/**
 * LrgVehicleBenchRow:
 * @name: for files: `sprint`
 * @label: for people
 * @unit: that lrg_vehicle_bench_result_get() gives it in
 * @better: 1 when more is better, -1 when less is, 0 when that is a matter of taste
 * @test: which test it is of
 *
 * One number of a result.
 *
 * Since: 0.50
 */
struct _LrgVehicleBenchRow
{
	const gchar         *name;
	const gchar         *label;
	const gchar         *unit;
	gint                 better;
	LrgVehicleBenchTests test;
};

/**
 * LrgVehicleBench:
 *
 * A test track for one vehicle file, with a setup or without. It needs no window, and the
 * same vehicle gives the same numbers each time.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleBench, lrg_vehicle_bench, LRG, VEHICLE_BENCH, GObject)

LRG_AVAILABLE_IN_ALL
GType lrg_vehicle_bench_tests_get_type (void) G_GNUC_CONST;

LRG_AVAILABLE_IN_ALL
GQuark lrg_vehicle_bench_error_quark (void);

/**
 * lrg_vehicle_bench_setup_init:
 * @setup: (out caller-allocates): gets all tests on dry asphalt
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_bench_setup_init (LrgVehicleBenchSetup *setup);

/**
 * lrg_vehicle_bench_new:
 * @def: (transfer none): a vehicle, such as lrg_vehicle_setup_apply() makes
 *
 * Returns: (transfer full): a new #LrgVehicleBench
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleBench * lrg_vehicle_bench_new (LrgMotorVehicleDef *def);

/**
 * lrg_vehicle_bench_run:
 * @self: an #LrgVehicleBench
 * @setup: (nullable): how, or %NULL for all tests as lrg_vehicle_bench_setup_init() has them
 * @error: (nullable): return location for a #GError
 *
 * Does all tests at once. That takes about a second; lrg_vehicle_bench_begin() spreads it.
 *
 * Returns: %FALSE with an error of %LRG_VEHICLE_BENCH_ERROR; the last result stays then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_bench_run (LrgVehicleBench             *self,
                                const LrgVehicleBenchSetup  *setup,
                                GError                     **error);

/**
 * lrg_vehicle_bench_begin:
 * @self: an #LrgVehicleBench
 * @setup: (nullable): as for lrg_vehicle_bench_run()
 * @error: (nullable): return location for a #GError
 *
 * Forgets the last result and begins, for lrg_vehicle_bench_work() to go on with.
 *
 * Returns: %FALSE with an error of %LRG_VEHICLE_BENCH_ERROR; the last result stays then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_bench_begin (LrgVehicleBench             *self,
                                  const LrgVehicleBenchSetup  *setup,
                                  GError                     **error);

/**
 * lrg_vehicle_bench_work:
 * @self: an #LrgVehicleBench
 * @steps: how many steps of its world to do, %LRG_VEHICLE_BENCH_RATE for each second there
 *
 * Goes on. However the steps are divided, the result is the same.
 *
 * Returns: whether there is more to do
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_bench_work (LrgVehicleBench *self,
                                 guint            steps);

/**
 * lrg_vehicle_bench_get_result:
 * @self: an #LrgVehicleBench
 * @out: (out caller-allocates): gets what is known by now
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_bench_get_result (LrgVehicleBench       *self,
                                   LrgVehicleBenchResult *out);

/**
 * lrg_vehicle_bench_get_points:
 * @self: an #LrgVehicleBench
 * @test: one test; %LRG_VEHICLE_BENCH_TOP_SPEED goes on where %LRG_VEHICLE_BENCH_SPRINT
 *   ended, and both have the same points
 * @n: (out): how many there are
 *
 * What happened in a test, %LRG_VEHICLE_BENCH_RATE points for each second.
 *
 * Returns: (transfer none) (array length=n) (nullable): until the next run
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
const LrgVehicleBenchPoint * lrg_vehicle_bench_get_points (LrgVehicleBench      *self,
                                                           LrgVehicleBenchTests  test,
                                                           guint                *n);

/**
 * lrg_vehicle_bench_get_n_gears:
 * @self: an #LrgVehicleBench
 *
 * Returns: how many gears forward it has, 0 for one that does not drive by itself
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_bench_get_n_gears (LrgVehicleBench *self);

/**
 * lrg_vehicle_bench_get_pulls:
 * @self: an #LrgVehicleBench
 * @gear: from 1
 * @n: (out): how many there are
 *
 * What a gear gives at the wheels, from idling, or a stand, to the limiter. It is worked out
 * from the vehicle and needs no run.
 *
 * Returns: (transfer none) (array length=n) (nullable): rising speeds, as long as @self
 *   lives; %NULL without such a gear
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
const LrgVehicleBenchPull * lrg_vehicle_bench_get_pulls (LrgVehicleBench *self,
                                                         guint            gear,
                                                         guint           *n);

/**
 * lrg_vehicle_bench_describe:
 * @i: which number of a result, from 0
 * @out: (out caller-allocates): what it is
 *
 * Returns: %FALSE when there are not so many
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_bench_describe (guint               i,
                                     LrgVehicleBenchRow *out);

/**
 * lrg_vehicle_bench_result_get:
 * @result: a result
 * @i: which number, as for lrg_vehicle_bench_describe()
 * @out: (out): gets it, in the unit of its row
 *
 * Returns: %FALSE when there is no such number, or its test was not done
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_bench_result_get (const LrgVehicleBenchResult *result,
                                       guint                        i,
                                       gdouble                     *out);

G_END_DECLS
