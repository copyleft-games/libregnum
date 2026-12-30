/* lrg-motor-vehicle.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorVehicle: a body of the physics on wheels: suspension, tires, driveline, gearbox
 * and engine, worked out together.
 *
 * docs/modules/automotive/vehicle.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ground/lrg-ground.h"
#include "../machine/lrg-drive-train.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-combustion.h"
#include "lrg-traction.h"
#include "lrg-gearbox.h"
#include "lrg-drive-aids.h"
#include "lrg-suspension.h"
#include "lrg-tire.h"

G_BEGIN_DECLS

/**
 * LRG_MOTOR_VEHICLE_AXLES:
 *
 * The most axles that a vehicle can have.
 *
 * Since: 0.46
 */
#define LRG_MOTOR_VEHICLE_AXLES 8

/**
 * LRG_MOTOR_VEHICLE_CENTRE:
 *
 * Instead of the number of an axle: what is between the driven axles.
 *
 * Since: 0.46
 */
#define LRG_MOTOR_VEHICLE_CENTRE G_MAXUINT

/**
 * LrgMotorVehicleError:
 * @LRG_MOTOR_VEHICLE_ERROR_VALUE: a number of it cannot be
 * @LRG_MOTOR_VEHICLE_ERROR_BODY: there is no such body, or none that moves
 * @LRG_MOTOR_VEHICLE_ERROR_BALANCE: it would fall over: the balance point is not
 *   between its axles
 * @LRG_MOTOR_VEHICLE_ERROR_STATE: a saved state is damaged or of another vehicle
 * @LRG_MOTOR_VEHICLE_ERROR_FILE: a *.vehicle.yaml says something that cannot be
 *
 * What can go wrong with an #LrgMotorVehicle.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_MOTOR_VEHICLE_ERROR_VALUE,
	LRG_MOTOR_VEHICLE_ERROR_BODY,
	LRG_MOTOR_VEHICLE_ERROR_BALANCE,
	LRG_MOTOR_VEHICLE_ERROR_STATE,
	LRG_MOTOR_VEHICLE_ERROR_FILE
} LrgMotorVehicleError;

/**
 * LRG_MOTOR_VEHICLE_ERROR:
 *
 * The domain of #LrgMotorVehicleError.
 *
 * Since: 0.46
 */
#define LRG_MOTOR_VEHICLE_ERROR (lrg_motor_vehicle_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_motor_vehicle_error_quark (void);

/**
 * LrgMotorAccessory:
 * @LRG_MOTOR_ACCESSORY_ALTERNATOR: makes the current of the car
 * @LRG_MOTOR_ACCESSORY_FAN: a fan at the radiator that hangs on a belt
 * @LRG_MOTOR_ACCESSORY_COOLER: the compressor of an air conditioning
 * @LRG_MOTOR_ACCESSORY_AIR: the compressor for air brakes
 * @LRG_MOTOR_ACCESSORY_LAST: how many there are
 *
 * What hangs on the belts of an engine and holds its crank back, see
 * lrg_motor_vehicle_set_accessory_torque().
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_MOTOR_ACCESSORY_ALTERNATOR,
	LRG_MOTOR_ACCESSORY_FAN,
	LRG_MOTOR_ACCESSORY_COOLER,
	LRG_MOTOR_ACCESSORY_AIR,
	LRG_MOTOR_ACCESSORY_LAST
} LrgMotorAccessory;

/**
 * LrgMotorSplit:
 * @LRG_MOTOR_SPLIT_OPEN: a differential: both sides get the same torque, and so both no
 *   more than the one with less grip can take
 * @LRG_MOTOR_SPLIT_LIMITED: a differential whose sides rub on each other, more so the
 *   more torque goes through
 * @LRG_MOTOR_SPLIT_LOCKED: a differential that is locked; let it go with
 *   lrg_motor_vehicle_set_locked()
 * @LRG_MOTOR_SPLIT_COUPLING: only between axles: the front ones hang on a clutch that is
 *   closed when the rear ones slip, as in most cars with four driven wheels
 *
 * How two sides share what drives them.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_MOTOR_SPLIT_OPEN,
	LRG_MOTOR_SPLIT_LIMITED,
	LRG_MOTOR_SPLIT_LOCKED,
	LRG_MOTOR_SPLIT_COUPLING
} LrgMotorSplit;

#define LRG_TYPE_MOTOR_ACCESSORY (lrg_motor_accessory_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_motor_accessory_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_MOTOR_SPLIT (lrg_motor_split_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_motor_split_get_type (void) G_GNUC_CONST;

/**
 * LrgMotorPower:
 * @LRG_MOTOR_POWER_COMBUSTION: an engine that burns fuel
 * @LRG_MOTOR_POWER_ELECTRIC: an electric motor in its place, and one fixed gear
 * @LRG_MOTOR_POWER_HYBRID: an engine, and an electric motor on the shaft into the gearbox
 *   that helps it and brakes the car into a battery
 * @LRG_MOTOR_POWER_NONE: nothing: a trailer.  It never starts; its ignition says whether it
 *   gets current and air from what pulls it. Since 0.49
 *
 * What drives a vehicle.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_MOTOR_POWER_COMBUSTION,
	LRG_MOTOR_POWER_ELECTRIC,
	LRG_MOTOR_POWER_HYBRID,
	LRG_MOTOR_POWER_NONE
} LrgMotorPower;

#define LRG_TYPE_MOTOR_POWER (lrg_motor_power_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_motor_power_get_type (void) G_GNUC_CONST;

typedef struct _LrgMotorVehicle     LrgMotorVehicle;
typedef struct _LrgMotorSharing     LrgMotorSharing;
typedef struct _LrgMotorAxleSpec    LrgMotorAxleSpec;
typedef struct _LrgMotorVehicleSpec LrgMotorVehicleSpec;
typedef struct _LrgMotorControls    LrgMotorControls;
typedef struct _LrgMotorGround      LrgMotorGround;
typedef struct _LrgMotorWheel       LrgMotorWheel;
typedef struct _LrgMotorReading     LrgMotorReading;

/**
 * LrgMotorSharing:
 * @kind: how
 * @most: N m that the clutch between the sides holds at most; 0: any
 * @preload: N m that it holds without a load
 * @bias: how much more of the torque that comes in it holds, 0 to 1
 *
 * A differential. @most, @preload and @bias are of %LRG_MOTOR_SPLIT_LIMITED, and @most of
 * %LRG_MOTOR_SPLIT_COUPLING.
 *
 * Since: 0.46
 */
struct _LrgMotorSharing
{
	LrgMotorSplit kind;
	gdouble       most;
	gdouble       preload;
	gdouble       bias;
};

/**
 * LrgMotorAxleSpec:
 * @along: m that it is ahead of the origin of the body
 * @height: m that its hubs are above the origin at rest; 0: as high as the tire is, so
 *   that the origin is on the ground
 * @suspension: its springs, with the way between its wheels
 * @tire: its tires
 * @pressure: kPa in them; 0: that of @tire
 * @twin: m between the middles of two tires on each side; 0: one on each side
 * @wheel_inertia: kg m2 of rim, brake disc and hub of one side; 0: by the size of the tire
 * @steer: rad that its wheels turn with the steering wheel at its stop; less than
 *   nothing: against it
 * @brake: N m that the brake of one side holds with the pedal down
 * @hand_brake: N m that the hand brake holds one side with
 * @driven: whether the engine drives it
 * @ratio: turns of its shaft for one of its wheels
 * @sharing: between its wheels
 * @roll_centre: m above the ground where its arms hold the body against leaning
 * @housing: m, how thick what is in its middle is, from the axis down: the differential, or
 *   the bare tube.  It rubs on rocks and hangs up in deep ruts.  0: nothing is there, as at
 *   first.  Since 0.49
 * @paired: whether it shares its springs with the axle after it, on a walking beam
 *
 * An axle and its wheels.
 *
 * Since: 0.46
 */
struct _LrgMotorAxleSpec
{
	gdouble           along;
	gdouble           height;
	LrgSuspensionSpec suspension;
	LrgTireSpec       tire;
	gdouble           pressure;
	gdouble           twin;
	gdouble           wheel_inertia;
	gdouble           steer;
	gdouble           brake;
	gdouble           hand_brake;
	gboolean          driven;
	gdouble           ratio;
	LrgMotorSharing   sharing;
	gdouble           roll_centre;
	gboolean          paired;
	gdouble           housing;
};

/**
 * LrgMotorVehicleSpec:
 * @n_axles: how many of @axles there are, 1 to %LRG_MOTOR_VEHICLE_AXLES
 * @axles: from the front to the back
 * @power: what drives it
 * @engine: its engine; not used by an electric one
 * @motor: its electric motor and battery; only of an electric one and a hybrid
 * @gearbox: what is behind it; %LRG_GEARBOX_KIND_SINGLE for an electric one
 * @transverse: whether crank and shafts lie across: then the body nods and does not lean
 *   when the engine is revved
 * @centre: between the driven axles, when there are more than one
 * @low_ratio: how many times slower the low range is; 0 or 1: there is none
 * @shaft_inertia: kg m2 of each shaft between gearbox and axle; 0: 0.02
 * @steer_time: s from one stop to the other at the fastest
 * @ackermann: 0: both wheels turn alike; 1: each turns to where the car turns about
 * @drag_area: m2: its front by its drag coefficient
 * @lift_front: m2 by which air lifts its first axle; less than nothing presses it down
 * @lift_rear: m2 for its last axle
 * @tank: l of fuel it holds
 *
 * What a vehicle is. +X is ahead, +Y up and +Z to the right of the body.
 * Begin with lrg_motor_vehicle_spec_init().
 *
 * Since: 0.46
 */
struct _LrgMotorVehicleSpec
{
	guint             n_axles;
	LrgMotorAxleSpec  axles[LRG_MOTOR_VEHICLE_AXLES];
	LrgMotorPower     power;
	LrgCombustionSpec engine;
	LrgTractionSpec   motor;
	LrgGearboxSpec    gearbox;
	gboolean          transverse;
	LrgMotorSharing   centre;
	gdouble           low_ratio;
	gdouble           shaft_inertia;
	gdouble           steer_time;
	gdouble           ackermann;
	gdouble           drag_area;
	gdouble           lift_front;
	gdouble           lift_rear;
	gdouble           tank;
};

/**
 * LrgMotorControls:
 * @throttle: pedal, 0 to 1
 * @brake: pedal, 0 to 1
 * @clutch: pedal, 0 to 1: 1 parts engine and wheels. Only of a gearbox that has one
 * @steer: -1 is to the left stop, 1 to the right
 * @hand_brake: 0 to 1
 * @ignition: whether the engine may run
 * @starter: whether the starter turns it
 *
 * What the driver does. Gears are chosen at the #LrgGearbox.
 *
 * Since: 0.46
 */
struct _LrgMotorControls
{
	gdouble  throttle;
	gdouble  brake;
	gdouble  clutch;
	gdouble  steer;
	gdouble  hand_brake;
	gboolean ignition;
	gboolean starter;
};

/**
 * LrgMotorGround:
 * @friction: how it grips beside dry asphalt, which is 1
 * @slide_friction: how much of that is left when a tire slides; 0: as the tire has it
 * @wetness: 0 to 1, how much water stands on it
 * @firm: 0 to 1: it holds together although it grips little, as oil, paint and polished
 *   ice do; 0: smoke, marks and sound judge that by @friction. It changes no force.
 * @soil: (nullable): ground that gives and whose top was hit: the wheel sinks into it and
 *   leaves a rut; where it is soft, its soil decides the grip. Since 0.47
 * @water: m of water that stand on it: a tire that is fast enough floats. Since 0.50
 *
 * What a wheel stands on.
 *
 * Since: 0.46
 */
struct _LrgMotorGround
{
	gdouble friction;
	gdouble slide_friction;
	gdouble wetness;
	gdouble firm;
	LrgGround *soil;
	gdouble water;
};

/**
 * LrgMotorGroundFunc:
 * @vehicle: the vehicle
 * @hit: where a wheel touches: the point, its body and material
 * @ground: (inout): what is there; it is dry asphalt before
 * @user_data: what was given with it
 *
 * Says what a wheel stands on. Called once for each wheel and step; the same place has to
 * get the same answer.
 *
 * Since: 0.46
 */
typedef void (*LrgMotorGroundFunc) (LrgMotorVehicle *vehicle,
                                    const LrgRayHit *hit,
                                    LrgMotorGround  *ground,
                                    gpointer         user_data);

/**
 * LrgMotorWheel:
 * @position: (array fixed-size=3): m, its hub in the world
 * @orientation: (array fixed-size=4): of its hub, without its turning: +Z is its axis to
 *   the right
 * @turned: rad it has rolled forward: turn it by this about its -Z
 * @spin: rad/s
 * @height: m that it is above its place at rest
 * @steer: rad that it points to the right
 * @on_ground: whether it touches something
 * @contact: (array fixed-size=3): m, where
 * @normal: (array fixed-size=3): away from the ground there
 * @ground_body: what it stands on
 * @material: of the ground, as its shape says
 * @load: N that the ground presses against it
 * @force: (array fixed-size=3): N that it has from the ground, all together
 * @slip: turning against going, see #LrgTireOutput
 * @slip_angle: rad between where it points and where it goes
 * @grip: how much of what it can hold is asked of it, 1: it slides
 * @slide_speed: m/s that its tread slides with
 * @heat: W that it makes warm
 * @drive: N m that shafts turn it with
 * @brake: N m that its brake holds with
 * @soil: what its tread holds on to, a soil of the ground that it is in; %G_MAXUINT: hard
 *   ground. Since 0.47
 * @sunk: m that it stands below what was there before it came. Since 0.47
 * @drag: N that soil slows it by. Since 0.47
 * @thrown: kg that its tread has thrown in the last step. Since 0.47
 *
 * What a wheel was doing in the last step.
 *
 * Since: 0.46
 */
struct _LrgMotorWheel
{
	gfloat   position[3];
	gfloat   orientation[4];
	gdouble  turned;
	gdouble  spin;
	gdouble  height;
	gdouble  steer;
	gboolean on_ground;
	gfloat   contact[3];
	gfloat   normal[3];
	guint    ground_body;
	guint    material;
	gdouble  load;
	gfloat   force[3];
	gdouble  slip;
	gdouble  slip_angle;
	gdouble  grip;
	gdouble  slide_speed;
	gdouble  heat;
	gdouble  drive;
	gdouble  brake;
	guint    soil;
	gdouble  sunk;
	gdouble  drag;
	gdouble  thrown;
};

/**
 * LrgMotorReading:
 * @speed: m/s ahead over the ground, less than nothing backward
 * @dial_speed: m/s that its wheels tell a speedometer
 * @rpm: of the engine, or of the motor of an electric one
 * @gear: 0 neutral, 1 up; less than nothing: reverse
 * @running: whether the engine runs; whether an electric one is ready to go
 * @fuel: l in the tank
 * @fuel_flow: kg/s
 * @engine_torque: N m of the crank, or of the rotor of an electric one
 * @charge: of the battery that drives it, 0 to 1; 0 without one
 * @motor_torque: N m of its electric motor, less than nothing when that brakes
 * @battery_power: W out of that battery, less than nothing into it
 * @steer_torque: N m by which the front wheels turn the steering column back
 * @forward: m/s2 that it gets faster by ahead
 * @aside: m/s2 to the right
 * @wheels_down: how many of its wheels touch the ground
 *
 * What a driver, a gauge or a sound wants to know.
 *
 * Since: 0.46
 */
struct _LrgMotorReading
{
	gdouble  speed;
	gdouble  dial_speed;
	gdouble  rpm;
	gint     gear;
	gboolean running;
	gdouble  fuel;
	gdouble  fuel_flow;
	gdouble  engine_torque;
	gdouble  charge;
	gdouble  motor_torque;
	gdouble  battery_power;
	gdouble  steer_torque;
	gdouble  forward;
	gdouble  aside;
	guint    wheels_down;
};

/**
 * lrg_motor_vehicle_spec_init:
 * @spec: (out caller-allocates): to fill
 *
 * A small car of 1300 kg with 2 axles 2.6 m from each other, driven at the front. Change
 * what you like, then see lrg_motor_vehicle_spec_fit().
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_spec_init (LrgMotorVehicleSpec *spec);

/**
 * lrg_motor_vehicle_spec_fit:
 * @spec: (inout): a vehicle
 * @mass: kg, all together
 * @ahead: m that its balance point is ahead of the origin
 * @hertz: how often each axle swings in a second; 0: leaves the springs as they are
 * @error: (nullable): return location for a #GError
 *
 * Gives each axle the springs that carry its share of @mass, so that the vehicle stands
 * level.
 *
 * Returns: %FALSE when it would not stand; nothing is changed then
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_spec_fit (LrgMotorVehicleSpec  *spec,
                                     gdouble               mass,
                                     gdouble               ahead,
                                     gdouble               hertz,
                                     GError              **error);

/**
 * lrg_motor_vehicle_spec_fit_towed:
 * @spec: (inout): a trailer
 * @mass: kg, all together
 * @ahead: m that its balance point is ahead of the origin
 * @hitch: m that its hitch is ahead of the origin
 * @hertz: how often each axle swings in a second; 0: leaves the springs as they are
 * @error: (nullable): return location for a #GError
 *
 * As lrg_motor_vehicle_spec_fit() for what rests on the vehicle ahead with a part of its
 * weight: a trailer with one axle, or a semi-trailer with all of them at its end.  Its axles
 * bear alike.
 *
 * Returns: %FALSE when it would not stand; nothing is changed then
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_spec_fit_towed (LrgMotorVehicleSpec  *spec,
                                           gdouble               mass,
                                           gdouble               ahead,
                                           gdouble               hitch,
                                           gdouble               hertz,
                                           GError              **error);

/**
 * lrg_motor_vehicle_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such a vehicle
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_spec_check (const LrgMotorVehicleSpec  *spec,
                                       GError                    **error);

#define LRG_TYPE_MOTOR_VEHICLE (lrg_motor_vehicle_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMotorVehicle, lrg_motor_vehicle, LRG, MOTOR_VEHICLE, GObject)

/**
 * lrg_motor_vehicle_new:
 * @spec: what it is
 * @error: (nullable): return location for a #GError
 *
 * A vehicle without a body; see lrg_motor_vehicle_attach().
 *
 * Returns: (transfer full) (nullable): a new #LrgMotorVehicle
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicle * lrg_motor_vehicle_new (const LrgMotorVehicleSpec  *spec,
                                         GError                    **error);

/**
 * lrg_motor_vehicle_get_spec:
 * @self: an #LrgMotorVehicle
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_get_spec (LrgMotorVehicle     *self,
                                 LrgMotorVehicleSpec *out);

/**
 * lrg_motor_vehicle_attach:
 * @self: an #LrgMotorVehicle
 * @world: the world it drives in
 * @body: its body there, with the mass of all of it; the wheels are not part of its shape
 * @error: (nullable): return location for a #GError
 *
 * Puts the body on wheels. From now on the vehicle steps with @world, before anything
 * else of a step, and in the order in which vehicles were attached. The damping that the
 * world gives to any body is taken from this one: it has air and tires of its own.
 *
 * Returns: %FALSE when there is no such body that moves
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_attach (LrgMotorVehicle   *self,
                                   LrgDynamicsWorld  *world,
                                   guint              body,
                                   GError           **error);

/**
 * lrg_motor_vehicle_detach:
 * @self: an #LrgMotorVehicle
 *
 * Takes the wheels off its body, which stays in the world.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_detach (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_get_body:
 * @self: an #LrgMotorVehicle
 * @world: (out) (optional) (transfer none) (nullable): where it is
 *
 * Returns: its body, %G_MAXUINT without one
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
guint lrg_motor_vehicle_get_body (LrgMotorVehicle   *self,
                                  LrgDynamicsWorld **world);

/**
 * lrg_motor_vehicle_settle:
 * @self: an #LrgMotorVehicle
 *
 * After its body was put somewhere else: wheels to their place at rest, tires without
 * tension and rolling as fast as the body goes. The engine turns on.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_settle (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_start:
 * @self: an #LrgMotorVehicle
 *
 * Lets the engine run at once, warm and idling, without a starter.
 *
 * Returns: %FALSE when it cannot: no fuel
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_start (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_set_controls:
 * @self: an #LrgMotorVehicle
 * @controls: what the driver does from now on
 *
 * Numbers beyond their ends count as the ends, and what is none as 0.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_controls (LrgMotorVehicle        *self,
                                     const LrgMotorControls *controls);

/**
 * lrg_motor_vehicle_get_controls:
 * @self: an #LrgMotorVehicle
 * @out: (out caller-allocates): what the driver does
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_get_controls (LrgMotorVehicle  *self,
                                     LrgMotorControls *out);

/**
 * lrg_motor_vehicle_set_locked:
 * @self: an #LrgMotorVehicle
 * @axle: an axle, or %LRG_MOTOR_VEHICLE_CENTRE
 * @locked: whether its differential is locked
 *
 * For one of %LRG_MOTOR_SPLIT_LOCKED, which is locked at first.
 *
 * Returns: %FALSE when there is none that can be locked
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_set_locked (LrgMotorVehicle *self,
                                       guint            axle,
                                       gboolean         locked);

/**
 * lrg_motor_vehicle_get_locked:
 * @self: an #LrgMotorVehicle
 * @axle: an axle, or %LRG_MOTOR_VEHICLE_CENTRE
 *
 * Returns: whether its differential is locked
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_get_locked (LrgMotorVehicle *self,
                                       guint            axle);

/**
 * lrg_motor_vehicle_set_low:
 * @self: an #LrgMotorVehicle
 * @low: whether the low range is in
 *
 * Returns: %FALSE when it has none
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_set_low (LrgMotorVehicle *self,
                                    gboolean         low);

/**
 * lrg_motor_vehicle_get_low:
 * @self: an #LrgMotorVehicle
 *
 * Returns: whether the low range is in
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_get_low (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_set_starter_strength:
 * @self: an #LrgMotorVehicle
 * @strength: 0 to 1; 1 at first
 *
 * What the starter does when it is asked to turn: 1 with a full battery, less with a weak
 * one, 0 with none. It is not in the state of the vehicle: who sets it says so for each step.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_starter_strength (LrgMotorVehicle *self,
                                             gdouble          strength);

/**
 * lrg_motor_vehicle_set_accessory_torque:
 * @self: an #LrgMotorVehicle
 * @accessory: which one
 * @torque: N m that it takes at the crank, 0 to 1000; 0 at first
 *
 * What a belt takes from the engine. It only holds the crank back and never turns it. It is
 * not in the state of the vehicle: who sets it says so for each step. A vehicle without a
 * combustion engine has no belts and takes no notice.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_accessory_torque (LrgMotorVehicle   *self,
                                             LrgMotorAccessory  accessory,
                                             gdouble            torque);

/**
 * lrg_motor_vehicle_get_accessory_torque:
 * @self: an #LrgMotorVehicle
 * @accessory: which one
 *
 * Returns: N m that it takes at the crank
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_get_accessory_torque (LrgMotorVehicle   *self,
                                                LrgMotorAccessory  accessory);

/**
 * lrg_motor_vehicle_set_battery_load:
 * @self: an #LrgMotorVehicle
 * @watts: W that something else than its motors takes from the drive battery, 0 or more; 0 at first
 *
 * For the heater and the air conditioning of an electric vehicle, which have no belt. It
 * counts when the vehicle uses energy at all, and a vehicle without a drive battery takes no
 * notice. It is not in the state of the vehicle: who sets it says so for each step.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_battery_load (LrgMotorVehicle *self,
                                         gdouble          watts);

/**
 * lrg_motor_vehicle_set_brake_share:
 * @self: an #LrgMotorVehicle
 * @axle: an axle
 * @side: 0 left, 1 right
 * @share: how much of what the pedal asks for its brake has, 0 to 1
 *
 * For what stands between pedal and wheel: a system that keeps wheels from locking, a
 * line that leaks, a drum full of mud.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_brake_share (LrgMotorVehicle *self,
                                        guint            axle,
                                        guint            side,
                                        gdouble          share);

/**
 * lrg_motor_vehicle_set_brake_lining:
 * @self: an #LrgMotorVehicle
 * @axle: an axle
 * @strength: how much of what it is asked for its brakes hold, 0 to 1; 1 at first
 *
 * For what is worn: pads that are gone hold less, whoever presses them. It multiplies with
 * lrg_motor_vehicle_set_brake_share(). It is not in the state of the vehicle: who sets it
 * says so for each step.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_brake_lining (LrgMotorVehicle *self,
                                         guint            axle,
                                         gdouble          strength);

/**
 * lrg_motor_vehicle_get_brake_work:
 * @self: an #LrgMotorVehicle
 * @axle: an axle
 *
 * What pads and discs of both sides have made warm, with the hand brake and without what
 * an electric motor took. No state has it: look after a step, not before one.
 *
 * Returns: J since lrg_motor_vehicle_forget_work()
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_get_brake_work (LrgMotorVehicle *self,
                                          guint            axle);

/**
 * lrg_motor_vehicle_set_clutch_strength:
 * @self: an #LrgMotorVehicle
 * @strength: how much of its capacity its clutch, or the lock-up of its converter, holds,
 *   0 to 1; 1 at first
 *
 * For a lining that is worn, burnt or oily: it slips when more is asked of it. It is not in
 * the state of the vehicle: who sets it says so for each step.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_clutch_strength (LrgMotorVehicle *self,
                                            gdouble          strength);

/**
 * lrg_motor_vehicle_get_clutch_work:
 * @self: an #LrgMotorVehicle
 *
 * What its clutch has made warm by slipping. It is counted as that of the brakes is.
 *
 * Returns: J since lrg_motor_vehicle_forget_work()
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_get_clutch_work (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_forget_work:
 * @self: an #LrgMotorVehicle
 *
 * Begins to count anew what clutch and brakes make warm. A motor-vehicle3d does so ahead of
 * each step of the physics.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_forget_work (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_set_uses_fuel:
 * @self: an #LrgMotorVehicle
 * @uses: whether the tank gets empty; it does not at first
 *
 * The switch `fuel`.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_uses_fuel (LrgMotorVehicle *self,
                                      gboolean         uses);

/**
 * lrg_motor_vehicle_get_uses_fuel:
 * @self: an #LrgMotorVehicle
 *
 * Returns: whether the tank gets empty
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_get_uses_fuel (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_set_fuel:
 * @self: an #LrgMotorVehicle
 * @litres: in the tank, up to what it holds
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_fuel (LrgMotorVehicle *self,
                                 gdouble          litres);

/**
 * lrg_motor_vehicle_set_charge:
 * @self: an #LrgMotorVehicle
 * @charge: of the battery that drives it, 0 to 1
 *
 * Full at first. As fuel, it only changes by driving when
 * lrg_motor_vehicle_set_uses_fuel() says so. Without such a battery nothing happens.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_charge (LrgMotorVehicle *self,
                                   gdouble          charge);

/**
 * lrg_motor_vehicle_set_ground_func:
 * @self: an #LrgMotorVehicle
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): says what its
 *   wheels stand on; %NULL: dry asphalt everywhere
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_ground_func (LrgMotorVehicle    *self,
                                        LrgMotorGroundFunc  func,
                                        gpointer            user_data,
                                        GDestroyNotify      destroy);

/**
 * lrg_motor_vehicle_set_feelers:
 * @self: an #LrgMotorVehicle
 * @along: at how many places along it each wheel feels the ground: 1, 3 or 5
 * @across: at how many over its width: 1 or 2
 * @layers: the layers of the world that are ground
 *
 * More of them climb kerbs and logs more smoothly, and each costs a ray for each wheel
 * and step. 5 and 1, and all layers, at first.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_feelers (LrgMotorVehicle *self,
                                    guint            along,
                                    guint            across,
                                    guint32          layers);

/**
 * lrg_motor_vehicle_set_wind:
 * @self: an #LrgMotorVehicle
 * @wind: (array fixed-size=3) (nullable): m/s of the air around it, %NULL: still
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_wind (LrgMotorVehicle *self,
                                 const gfloat    *wind);

/**
 * lrg_motor_vehicle_set_feels_others:
 * @self: an #LrgMotorVehicle
 * @feels: whether it counts what others do to its body; it does not at first
 *
 * For a vehicle that something hangs on, lies on, or that lies on something itself: a
 * trailer, a cargo, a rope, a rock under its floor.  The world works these out after the
 * vehicle, and without this its tires do not know of them until later: it would creep with
 * its brakes on.  With it a vehicle counts in its own steps what steadily pushed its body in
 * the last two steps of the world.  coupling3d and winch components switch it on.  It is in
 * the state of the vehicle, and one without it keeps every bit.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_set_feels_others (LrgMotorVehicle *self,
                                         gboolean         feels);

/**
 * lrg_motor_vehicle_get_feels_others:
 * @self: an #LrgMotorVehicle
 *
 * Returns: whether it counts what others do to its body
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_get_feels_others (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_get_housing_load:
 * @self: an #LrgMotorVehicle
 * @axle: which axle
 *
 * Returns: N with which the middle of that axle lies on the ground; 0 when it is free, or
 *   has no housing
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_get_housing_load (LrgMotorVehicle *self,
                                            guint            axle);

/**
 * lrg_motor_vehicle_bend_wheel:
 * @self: an #LrgMotorVehicle
 * @axle: from the front
 * @side: 0 left, 1 right
 * @place: (array fixed-size=3) (nullable): m by which its mount has moved ahead, up and to
 *   the right, up to 2 each; %NULL: it is where it belongs
 * @camber: rad by which its top leans further out, up to 0.8
 * @toe: rad by which it points further in, up to 0.8
 *
 * A mount that is bent: the vehicle pulls to a side and wears that tire.  Zeros mend it.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_bend_wheel (LrgMotorVehicle *self,
                                   guint            axle,
                                   guint            side,
                                   const gdouble   *place,
                                   gdouble          camber,
                                   gdouble          toe);

/**
 * lrg_motor_vehicle_get_bent:
 * @self: an #LrgMotorVehicle
 * @axle: from the front
 * @side: 0 left, 1 right
 * @place: (out caller-allocates) (array fixed-size=3) (optional): m
 * @camber: (out) (optional): rad
 * @toe: (out) (optional): rad
 *
 * Reads what lrg_motor_vehicle_bend_wheel() has set.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_get_bent (LrgMotorVehicle *self,
                                 guint            axle,
                                 guint            side,
                                 gdouble         *place,
                                 gdouble         *camber,
                                 gdouble         *toe);

/**
 * lrg_motor_vehicle_get_wheel:
 * @self: an #LrgMotorVehicle
 * @axle: an axle
 * @side: 0 left, 1 right
 * @out: (out caller-allocates): what it was doing
 *
 * Returns: %FALSE when there is no such wheel
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_get_wheel (LrgMotorVehicle *self,
                                      guint            axle,
                                      guint            side,
                                      LrgMotorWheel   *out);

/**
 * lrg_motor_vehicle_get_ground:
 * @self: an #LrgMotorVehicle
 * @axle: an axle
 * @side: 0 left, 1 right
 * @out: (out caller-allocates): what its wheel stood on
 *
 * What the function of lrg_motor_vehicle_set_ground_func() said in the last step about the
 * place under a wheel.
 *
 * Returns: %FALSE when there is no such wheel or it touched nothing: @out is dry asphalt then
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_get_ground (LrgMotorVehicle *self,
                                       guint            axle,
                                       guint            side,
                                       LrgMotorGround  *out);

/**
 * lrg_motor_vehicle_get_air_speed:
 * @self: an #LrgMotorVehicle
 *
 * Returns: m/s that the air goes past it with, by its own speed and the wind
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_get_air_speed (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_read:
 * @self: an #LrgMotorVehicle
 * @out: (out caller-allocates): what there is to know
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_read (LrgMotorVehicle *self,
                             LrgMotorReading *out);

/**
 * lrg_motor_vehicle_get_tire:
 * @self: an #LrgMotorVehicle
 * @axle: an axle
 * @side: 0 left, 1 right
 *
 * Returns: (transfer none) (nullable): its tire; twins are one and the same
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgTire * lrg_motor_vehicle_get_tire (LrgMotorVehicle *self,
                                      guint            axle,
                                      guint            side);

/**
 * lrg_motor_vehicle_get_suspension:
 * @self: an #LrgMotorVehicle
 * @axle: an axle
 *
 * Returns: (transfer none) (nullable): its suspension
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgSuspension * lrg_motor_vehicle_get_suspension (LrgMotorVehicle *self,
                                                  guint            axle);

/**
 * lrg_motor_vehicle_get_motor_rpm:
 * @self: an #LrgMotorVehicle
 *
 * How fast its electric motor turns: that of a hybrid as the shaft into the gearbox does.
 *
 * Returns: turns a minute, never less than nothing; 0 without such a motor
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_get_motor_rpm (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_get_engine:
 * @self: an #LrgMotorVehicle
 *
 * That of an electric one never runs: see lrg_motor_vehicle_read() for its motor.
 *
 * Returns: (transfer none): its engine
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgCombustion * lrg_motor_vehicle_get_engine (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_get_gearbox:
 * @self: an #LrgMotorVehicle
 *
 * Returns: (transfer none): its gearbox, where gears are chosen
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgGearbox * lrg_motor_vehicle_get_gearbox (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_get_aids:
 * @self: an #LrgMotorVehicle
 *
 * What helps its driver. All of it is off in a new vehicle: lrg_drive_aids_set_spec()
 * switches it on. It is stepped by the vehicle; do not step it.
 *
 * Returns: (transfer none): its aids
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgDriveAids * lrg_motor_vehicle_get_aids (LrgMotorVehicle *self);

/**
 * lrg_motor_vehicle_get_aided:
 * @self: an #LrgMotorVehicle
 * @aided: (out caller-allocates): where to put it
 *
 * What the aids did in the last step, for lamps and sounds.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_get_aided (LrgMotorVehicle    *self,
                                  LrgDriveAidsOutput *aided);

/**
 * lrg_motor_vehicle_get_train:
 * @self: an #LrgMotorVehicle
 *
 * Its shafts, for what else hangs on them: a winch, a pump, an alternator. Its own must
 * not be removed.
 *
 * Returns: (transfer none): the shafts, gears and clutches of it
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgDriveTrain * lrg_motor_vehicle_get_train (LrgMotorVehicle *self);

G_END_DECLS
