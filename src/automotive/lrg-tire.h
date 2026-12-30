/* lrg-tire.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTire: one tire, from what is printed on its side to the forces on its wheel.
 * It bears load by its air, bends before it slides, holds a car on a hill, and wears
 * and warms when it is asked to.
 *
 * docs/modules/automotive/tires.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgTireError:
 * @LRG_TIRE_ERROR_VALUE: a number of a spec cannot be
 * @LRG_TIRE_ERROR_SIZE: a size is not written as one of those on tires
 * @LRG_TIRE_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgTire.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_TIRE_ERROR_VALUE,
	LRG_TIRE_ERROR_SIZE,
	LRG_TIRE_ERROR_STATE
} LrgTireError;

/**
 * LRG_TIRE_ERROR:
 *
 * The domain of #LrgTireError.
 *
 * Since: 0.46
 */
#define LRG_TIRE_ERROR (lrg_tire_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_tire_error_quark (void);

typedef struct _LrgTireSpec   LrgTireSpec;
typedef struct _LrgTireInput  LrgTireInput;
typedef struct _LrgTireOutput LrgTireOutput;

/**
 * LrgTireSpec:
 * @width: m from side to side
 * @sidewall: m from the rim to the tread; the free radius is @rim_radius and this
 * @rim_radius: m
 * @tread_width: m of it that touch the road
 * @mass: kg, without the wheel
 * @inertia: kg m2 about its axle, without the wheel
 * @nominal_load: N that it is made to run at. Most of the other numbers are at this
 *   load and @nominal_pressure
 * @nominal_pressure: kPa above that of the air outside
 * @air_stiffness: N/m of vertical stiffness for each kPa in it
 * @carcass_stiffness: N/m of vertical stiffness that are left without air
 * @damping: N s/m, vertical
 * @tread_stiffness: Pa of its rubber in shear
 * @along_share: of the stiffness against slip along the wheel, as part of what the
 *   tread alone has across it
 * @yaw_stiffness: N m/rad of the belt about the vertical: what the aligning moment
 *   turns back
 * @friction: greatest force along the wheel by load, on dry asphalt
 * @friction_across: the same across the wheel, as part of @friction
 * @load_sensitivity: part of the friction that is lost when the load doubles from
 *   @nominal_load, about
 * @slide_friction: friction of a tire that slides altogether, as part of the greatest
 * @slide_slip: slip at which half the way from the greatest to that is done
 * @camber_gain: slip that a camber of one radian is as good as
 * @rolling_resistance: force against rolling, by load
 * @relaxation_along: m it rolls until 63 % of a force along the wheel is there
 * @relaxation_across: the same across the wheel
 * @tread_depth: m when new
 * @wear_rate: m3 of rubber lost for each joule of sliding
 * @cold: C below which its rubber grips less
 * @hot: C above which its rubber grips less
 *
 * What a tire is. lrg_tire_spec_init() and lrg_tire_spec_parse() fill all of it; change
 * what you know better. Only numbers, in SI units but for kPa and degrees Celsius.
 *
 * Since: 0.46
 */
struct _LrgTireSpec
{
	gdouble width;
	gdouble sidewall;
	gdouble rim_radius;
	gdouble tread_width;
	gdouble mass;
	gdouble inertia;
	gdouble nominal_load;
	gdouble nominal_pressure;
	gdouble air_stiffness;
	gdouble carcass_stiffness;
	gdouble damping;
	gdouble tread_stiffness;
	gdouble along_share;
	gdouble yaw_stiffness;
	gdouble friction;
	gdouble friction_across;
	gdouble load_sensitivity;
	gdouble slide_friction;
	gdouble slide_slip;
	gdouble camber_gain;
	gdouble rolling_resistance;
	gdouble relaxation_along;
	gdouble relaxation_across;
	gdouble tread_depth;
	gdouble wear_rate;
	gdouble cold;
	gdouble hot;
};

/**
 * LrgTireInput:
 * @load: N that the ground presses against the tire with; 0 or less: it is in the air
 * @vx: m/s of the hub over the ground, along the wheel, forward
 * @vy: m/s of the hub over the ground, across the wheel, to its +y side
 * @spin: rad/s of the wheel; more than nothing rolls it forward
 * @camber: rad that the top of the wheel leans to its +y side
 * @friction: of the ground, as part of dry asphalt: 1 is dry asphalt, 0.1 is ice
 * @slide_friction: instead of that of the spec; 0: that of the spec
 * @wetness: 0 dry .. 1 water stands on it: how much the depth of the tread matters.
 *   That wet ground is slippery for any tire belongs in @friction
 * @air_temperature: C, only read when the tire warms
 * @ground_temperature: C, only read when the tire warms
 * @ground_give: m that ground which gives has to be sheared by until it holds 63 % of what
 *   it can; 0: hard ground. Soil and not rubber is what slides then: @friction is all that
 *   it holds, as part of the load, and neither the rubber nor @slide_friction change it.
 *   Since 0.47
 * @ground_length: m of such ground that the wheel stands on; 0: as on hard ground. Since
 *   0.47
 * @water: m of water that stand on hard ground: a wheel that is fast enough floats on it
 *   and holds little. Not read where ground gives. Since 0.50
 *
 * What a wheel does in a step. Begin with lrg_tire_input_init().
 *
 * +x is forward along the wheel. +y may be its left or its right, as long as @vy,
 * @camber and the force that comes out are all taken so.
 *
 * Since: 0.46
 */
struct _LrgTireInput
{
	gdouble load;
	gdouble vx;
	gdouble vy;
	gdouble spin;
	gdouble camber;
	gdouble friction;
	gdouble slide_friction;
	gdouble wetness;
	gdouble air_temperature;
	gdouble ground_temperature;
	gdouble ground_give;
	gdouble ground_length;
	gdouble water;
};

/**
 * LrgTireOutput:
 * @fx: N on the hub, forward. More than nothing drives, less brakes
 * @fy: N on the hub, to the +y side
 * @mz: N m on the hub about the axis that turns +x into +y: the tire turns itself
 *   where it is going
 * @roll_torque: N m on the wheel by rolling resistance alone, against its spin
 * @spin_torque: N m on the wheel from the ground, all of it: that of @fx and
 *   @roll_torque. More than nothing spins it faster forward
 * @spin_slope: N m by rad/s, never less than 0: how much @spin_torque falls when the
 *   wheel turns faster
 * @dfx_dspin: N by rad/s, never less than 0: how much @fx grows when the wheel turns
 *   faster
 * @effective_radius: m: speed by spin of a wheel that rolls freely
 * @loaded_radius: m from the hub to the ground
 * @slip_ratio: what spin by radius is more than vx, by |vx|: -1 is a locked wheel that goes forward.
 *   Below 0.5 m/s it is by 0.5 m/s, as is the next
 * @slip_angle: rad between where the wheel points and where it goes, with the sign of
 *   vy; the force has the other one. To be shown, not to reckon with
 * @grip: part of all it can hold that is in use, 0 to 1; at 1 all of it slides
 * @slide_speed: m/s that the whole tread slides with; 0 while some of it holds. For
 *   smoke, marks and squeal
 * @heat: W that become warmth, in the tire and the road
 * @floats: 0 to 1, part of the load that water bears and not the road. Since 0.50
 *
 * What a tire does to its wheel in a step.
 *
 * For a driveline that is solved together with its wheels the torque from the ground
 * near the spin of the input is @spin_torque - @spin_slope (spin - input spin). When it
 * is solved so, the hub gets @fx + @dfx_dspin (spin - input spin): else the wheel is
 * held by more than the car is pushed with. A light wheel needs that: by itself it swings
 * on its tread faster than a step of 1/480 s can follow.
 *
 * Since: 0.46
 */
struct _LrgTireOutput
{
	gdouble fx;
	gdouble fy;
	gdouble mz;
	gdouble roll_torque;
	gdouble spin_torque;
	gdouble spin_slope;
	gdouble dfx_dspin;
	gdouble effective_radius;
	gdouble loaded_radius;
	gdouble slip_ratio;
	gdouble slip_angle;
	gdouble grip;
	gdouble slide_speed;
	gdouble heat;
	gdouble floats;
};

/**
 * lrg_tire_spec_init:
 * @spec: (out caller-allocates): to fill
 *
 * A road tire of a middling car, 205/55R16.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_spec_init (LrgTireSpec *spec);

/**
 * lrg_tire_spec_parse:
 * @size: what is printed on the side: "205/55R16", "LT265/70R17", "315/80R22.5",
 *   "35x12.5R17", "11R22.5". What comes after a blank, as "91V", is not read
 * @spec: (out caller-allocates): to fill
 * @error: (nullable): return location for an #LrgTireError
 *
 * A tire by its size. What the size does not say follows from it as it does for common
 * tires; docs/modules/automotive/tires.org has the rules. @spec is left as it was on
 * error.
 *
 * Returns: %FALSE when @size is none
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_spec_parse (const gchar  *size,
                              LrgTireSpec  *spec,
                              GError      **error);

/**
 * lrg_tire_spec_check:
 * @spec: a spec
 * @error: (nullable): return location for an #LrgTireError
 *
 * Whether there can be such a tire. The error names the field.
 *
 * Returns: %FALSE when not
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_spec_check (const LrgTireSpec  *spec,
                              GError            **error);

/**
 * lrg_tire_input_init:
 * @input: (out caller-allocates): to fill
 *
 * A wheel that stands in the air, above dry asphalt, at 20 C.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_input_init (LrgTireInput *input);

#define LRG_TYPE_TIRE (lrg_tire_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTire, lrg_tire, LRG, TIRE, GObject)

/**
 * lrg_tire_new:
 * @spec: (nullable): what it is; %NULL: that of lrg_tire_spec_init()
 * @error: (nullable): return location for an #LrgTireError
 *
 * A new tire at its nominal pressure, 20 C warm.
 *
 * Returns: (transfer full) (nullable): it, or %NULL on error
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgTire * lrg_tire_new (const LrgTireSpec  *spec,
                        GError            **error);

/**
 * lrg_tire_get_spec:
 * @self: an #LrgTire
 * @out: (out caller-allocates): what it was made with
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_get_spec (LrgTire     *self,
                        LrgTireSpec *out);

/**
 * lrg_tire_get_radius:
 * @self: an #LrgTire
 *
 * Returns: m, while nothing presses on it
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_get_radius (LrgTire *self);

/**
 * lrg_tire_set_pressure:
 * @self: an #LrgTire
 * @kpa: above that of the air outside; 0 is flat, 2000 the most
 *
 * Returns: %FALSE when it cannot be
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_set_pressure (LrgTire *self,
                                gdouble  kpa);

/**
 * lrg_tire_get_pressure:
 * @self: an #LrgTire
 *
 * Returns: kPa above that of the air outside
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_get_pressure (LrgTire *self);

/**
 * lrg_tire_set_tread_depth:
 * @self: an #LrgTire
 * @depth: m, 0 (bald) to that of its spec (new)
 *
 * Returns: %FALSE when it cannot be
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_set_tread_depth (LrgTire *self,
                                   gdouble  depth);

/**
 * lrg_tire_get_tread_depth:
 * @self: an #LrgTire
 *
 * Returns: m
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_get_tread_depth (LrgTire *self);

/**
 * lrg_tire_set_chains:
 * @self: an #LrgTire
 * @chains: whether snow chains lie on it
 *
 * On ice it holds about twice as much with them, on packed snow half as much again, on
 * dry asphalt a fifth less. The state of the tire has them.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_set_chains (LrgTire  *self,
                          gboolean  chains);

/**
 * lrg_tire_get_chains:
 * @self: an #LrgTire
 *
 * Returns: whether snow chains lie on it
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_get_chains (LrgTire *self);

/**
 * lrg_tire_set_temperature:
 * @self: an #LrgTire
 * @celsius: of its tread, -100 to 1000
 *
 * It matters while the tire warms, see lrg_tire_set_warms().
 *
 * Returns: %FALSE when it cannot be
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_set_temperature (LrgTire *self,
                                   gdouble  celsius);

/**
 * lrg_tire_get_temperature:
 * @self: an #LrgTire
 *
 * Returns: C of its tread
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_get_temperature (LrgTire *self);

/**
 * lrg_tire_set_wears:
 * @self: an #LrgTire
 * @wears: whether sliding takes tread away; %FALSE at first
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_set_wears (LrgTire  *self,
                         gboolean  wears);

/**
 * lrg_tire_get_wears:
 * @self: an #LrgTire
 *
 * Returns: whether sliding takes tread away
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_get_wears (LrgTire *self);

/**
 * lrg_tire_set_warms:
 * @self: an #LrgTire
 * @warms: whether it has a temperature that changes and that its grip goes by; %FALSE
 *   at first
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_set_warms (LrgTire  *self,
                         gboolean  warms);

/**
 * lrg_tire_get_warms:
 * @self: an #LrgTire
 *
 * Returns: whether it has a temperature that changes
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_get_warms (LrgTire *self);

/**
 * lrg_tire_get_load:
 * @self: an #LrgTire
 * @deflection: m that the hub is nearer to the ground than its free radius
 * @deflection_speed: m/s that this grows with
 *
 * What the ground presses back with: air, carcass, damping, and the rim once the tire
 * is squeezed flat. It never pulls.
 *
 * Returns: N, 0 or more
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_get_load (LrgTire *self,
                           gdouble  deflection,
                           gdouble  deflection_speed);

/**
 * lrg_tire_get_deflection:
 * @self: an #LrgTire
 * @load: N
 *
 * The other way round than lrg_tire_get_load(), at rest.
 *
 * Returns: m
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_get_deflection (LrgTire *self,
                                 gdouble  load);

/**
 * lrg_tire_get_stiffness:
 * @self: an #LrgTire
 *
 * Returns: N/m, vertical, at its pressure and before it comes down on its rim
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_get_stiffness (LrgTire *self);

/**
 * lrg_tire_get_footprint:
 * @self: an #LrgTire
 * @load: N
 * @length: (out) (optional): m along the wheel
 * @width: (out) (optional): m across it
 * @ground_pressure: (out) (optional): Pa on the ground, @load by the area
 *
 * What of it touches the ground, as a rectangle: about @load by the pressure in it and
 * what the carcass bears. Less pressure makes it longer.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_get_footprint (LrgTire *self,
                             gdouble  load,
                             gdouble *length,
                             gdouble *width,
                             gdouble *ground_pressure);

/**
 * lrg_tire_get_slip_stiffness:
 * @self: an #LrgTire
 * @load: N
 * @along: (out) (optional): N for a slip of 1 along the wheel
 * @across: (out) (optional): N/rad across it: the cornering stiffness
 *
 * How steep the forces begin.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_get_slip_stiffness (LrgTire *self,
                                  gdouble  load,
                                  gdouble *along,
                                  gdouble *across);

/**
 * lrg_tire_get_friction:
 * @self: an #LrgTire
 * @load: N
 * @wetness: 0 to 1, as in #LrgTireInput
 * @along: (out) (optional): greatest force along the wheel by load
 * @across: (out) (optional): the same across it
 *
 * The most it can hold on ground with a friction of 1, by its load, pressure, tread
 * and, while it warms, temperature.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_get_friction (LrgTire *self,
                            gdouble  load,
                            gdouble  wetness,
                            gdouble *along,
                            gdouble *across);

/**
 * lrg_tire_get_peak_slip:
 * @self: an #LrgTire
 * @load: N
 * @along: (out) (optional): slip along the wheel, by the speed it rolls with
 * @across: (out) (optional): tangent of the slip angle
 *
 * The slip at which it holds the most, dry. More of it and it slides. What a system
 * against locking or spinning aims at.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_get_peak_slip (LrgTire *self,
                             gdouble  load,
                             gdouble *along,
                             gdouble *across);

/**
 * lrg_tire_step:
 * @self: an #LrgTire
 * @in: what its wheel does
 * @dt: s, 0 to 1. With 0 nothing in it changes
 * @out: (out caller-allocates): what it does to its wheel, at the end of the step
 *
 * Lets it roll, bend and slide on. A number that is none counts as 0.
 *
 * Returns: %FALSE when there was such a number
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_step (LrgTire            *self,
                        const LrgTireInput *in,
                        gdouble             dt,
                        LrgTireOutput      *out);

/**
 * lrg_tire_reset:
 * @self: an #LrgTire
 *
 * Takes all bend out of it, as after its car was put somewhere else. Pressure, tread
 * and temperature stay.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_reset (LrgTire *self);

G_END_DECLS
