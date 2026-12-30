/* lrg-tire-air.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireAir: the air in the tires of a vehicle, how it gets out and in again.
 *
 * docs/modules/automotive/tire-air.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_TIRE_AIR_AXLES:
 *
 * How many axles an #LrgTireAir can have.
 *
 * Since: 0.48
 */
#define LRG_TIRE_AIR_AXLES 8

/**
 * LrgTireAirError:
 * @LRG_TIRE_AIR_ERROR_VALUE: a number that cannot be
 * @LRG_TIRE_AIR_ERROR_STATE: a saved state that is damaged, or of other tires
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_TIRE_AIR_ERROR_VALUE,
	LRG_TIRE_AIR_ERROR_STATE
} LrgTireAirError;

/**
 * LRG_TIRE_AIR_ERROR:
 *
 * The domain of #LrgTireAirError.
 *
 * Since: 0.48
 */
#define LRG_TIRE_AIR_ERROR (lrg_tire_air_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_tire_air_error_quark (void);

/**
 * LrgTireAirState:
 * @LRG_TIRE_AIR_STATE_WELL: it has air
 * @LRG_TIRE_AIR_STATE_LOW: a quarter or more of its pressure is missing
 * @LRG_TIRE_AIR_STATE_FLAT: it has next to none, and driving on ruins it
 * @LRG_TIRE_AIR_STATE_OFF_RIM: its bead has come off the rim
 * @LRG_TIRE_AIR_STATE_TORN: it has burst or was driven to pieces, and only a new one helps
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_TIRE_AIR_STATE_WELL,
	LRG_TIRE_AIR_STATE_LOW,
	LRG_TIRE_AIR_STATE_FLAT,
	LRG_TIRE_AIR_STATE_OFF_RIM,
	LRG_TIRE_AIR_STATE_TORN
} LrgTireAirState;

#define LRG_TYPE_TIRE_AIR_STATE (lrg_tire_air_state_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_tire_air_state_get_type (void) G_GNUC_CONST;

typedef struct _LrgTireAirSpec   LrgTireAirSpec;
typedef struct _LrgTireAirOutput LrgTireAirOutput;

/**
 * LrgTireAirSpec:
 * @n_axles: how many axles there are
 * @pressure: (array fixed-size=8): kPa that the tires of each axle are filled to at 20 °C,
 *   as the plate in the door says
 * @volume: (array fixed-size=8): m3 of air in one tire
 * @surface: (array fixed-size=8): m2 that the wind cools
 * @mass: (array fixed-size=8): kg of one tire
 * @load: (array fixed-size=8): N that a tire is made for
 * @rolling: (array fixed-size=8): its rolling resistance by load, at @pressure
 * @burst: (array fixed-size=8): kPa at which a new and cool one bursts
 * @seat: (array fixed-size=8): N from the side that press the bead off its seat at 0.78 of
 *   @pressure
 * @run_flat: they have stiff sides to go some 80 km without air
 * @bead_lock: a ring holds the beads: they never come off
 * @seep: share of the pressure that goes through the rubber in 30 days
 * @compressor: m3/s of outside air that the compressor takes in when nothing holds it back,
 *   0: there is none
 * @compressor_most: kPa at which it gets nothing more in
 * @central: lines go to the wheels, so that it works while the vehicle drives
 * @valve: m2 of the opening that air is let out by
 *
 * The tires of a vehicle and what fills them. All pressures are above that of the air
 * outside.
 *
 * Since: 0.48
 */
struct _LrgTireAirSpec
{
	guint    n_axles;
	gdouble  pressure[LRG_TIRE_AIR_AXLES];
	gdouble  volume[LRG_TIRE_AIR_AXLES];
	gdouble  surface[LRG_TIRE_AIR_AXLES];
	gdouble  mass[LRG_TIRE_AIR_AXLES];
	gdouble  load[LRG_TIRE_AIR_AXLES];
	gdouble  rolling[LRG_TIRE_AIR_AXLES];
	gdouble  burst[LRG_TIRE_AIR_AXLES];
	gdouble  seat[LRG_TIRE_AIR_AXLES];
	gboolean run_flat;
	gboolean bead_lock;
	gdouble  seep;
	gdouble  compressor;
	gdouble  compressor_most;
	gboolean central;
	gdouble  valve;
};

/**
 * LrgTireAirOutput:
 * @pressure: (array fixed-size=16): kPa above the air outside, by axle and side
 * @temperature: (array fixed-size=16): °C of each tire and its air
 * @leaving: (array fixed-size=16): kg/s that blow out of each: what hisses
 * @state: (array fixed-size=16): how each of them is
 * @low: at least one has lost a quarter of its pressure
 * @pumping: the compressor runs
 * @bangs: how many have burst since the object was made
 *
 * Since: 0.48
 */
struct _LrgTireAirOutput
{
	gdouble         pressure[2 * LRG_TIRE_AIR_AXLES];
	gdouble         temperature[2 * LRG_TIRE_AIR_AXLES];
	gdouble         leaving[2 * LRG_TIRE_AIR_AXLES];
	LrgTireAirState state[2 * LRG_TIRE_AIR_AXLES];
	gboolean        low;
	gboolean        pumping;
	guint           bangs;
};

/**
 * lrg_tire_air_spec_init:
 * @spec: (out caller-allocates): filled in
 * @n_axles: 1 to %LRG_TIRE_AIR_AXLES
 *
 * Tires of 205/55R16 with 230 kPa on every axle, and a small compressor for 12 V.
 *
 * Returns: %FALSE for a number of axles that cannot be
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_spec_init (LrgTireAirSpec *spec,
                                 guint           n_axles);

/**
 * lrg_tire_air_spec_set_size:
 * @spec: an #LrgTireAirSpec
 * @axle: whose tires
 * @width: m across a tire
 * @sidewall: m from the rim to the tread
 * @rim_radius: m
 * @pressure: kPa that it is filled to
 * @load: N that it is made for
 *
 * Fills in all that is by axle, for tires of that size: air, surface, weight, and what they
 * hold out.
 *
 * Returns: %FALSE for numbers that cannot be; then nothing is changed
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_spec_set_size (LrgTireAirSpec *spec,
                                     guint           axle,
                                     gdouble         width,
                                     gdouble         sidewall,
                                     gdouble         rim_radius,
                                     gdouble         pressure,
                                     gdouble         load);

/**
 * lrg_tire_air_spec_check:
 * @spec: an #LrgTireAirSpec
 * @error: (nullable): return location for an error
 *
 * Returns: whether there can be such tires
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_spec_check (const LrgTireAirSpec  *spec,
                                  GError               **error);

#define LRG_TYPE_TIRE_AIR (lrg_tire_air_get_type ())

/**
 * LrgTireAir:
 *
 * The air in all tires of a vehicle. It has a mass, so its pressure goes up when the tire
 * gets warm from rolling, and down through every hole, by the law of a nozzle. A tire
 * bursts by too much pressure, by heat and by having been driven flat; one with little air
 * comes off its rim when a bend presses hard from the side. A compressor pumps them up.
 *
 * It implements #LrgSimStateful. In a vehicle it is the system `tire-air`.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTireAir, lrg_tire_air, LRG, TIRE_AIR, GObject)

/**
 * lrg_tire_air_new:
 * @spec: the tires
 * @error: (nullable): return location for an error
 *
 * Returns: (transfer full) (nullable): a new #LrgTireAir, all filled at 20 °C, or %NULL
 *   when @spec cannot be
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgTireAir * lrg_tire_air_new (const LrgTireAirSpec  *spec,
                               GError               **error);

/**
 * lrg_tire_air_get_spec:
 * @self: an #LrgTireAir
 * @out: (out caller-allocates): its tires
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_air_get_spec (LrgTireAir     *self,
                            LrgTireAirSpec *out);

/**
 * lrg_tire_air_set_wheel:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 * @load: N on it, 0 in the air
 * @side_force: N that the ground presses from the side, either sign
 * @speed: m/s that it rolls with, either sign
 *
 * What a wheel does, which warms its tire and pulls at its bead from the next step on. It
 * is so until it is said again, and it is in saves. Numbers that are none count as 0.
 *
 * Returns: %FALSE when there is no such wheel
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_set_wheel (LrgTireAir *self,
                                 guint       axle,
                                 guint       side,
                                 gdouble     load,
                                 gdouble     side_force,
                                 gdouble     speed);

/**
 * lrg_tire_air_step:
 * @self: an #LrgTireAir
 * @outside: °C
 * @air: Pa of the air outside, absolute: 101325 at the sea
 * @power: 0 to 1: how strong the compressor is by its current
 * @seconds: up to 1; for more there is lrg_tire_air_wait()
 * @out: (out caller-allocates) (optional): how they are after it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_air_step (LrgTireAir       *self,
                        gdouble           outside,
                        gdouble           air,
                        gdouble           power,
                        gdouble           seconds,
                        LrgTireAirOutput *out);

/**
 * lrg_tire_air_wait:
 * @self: an #LrgTireAir
 * @outside: °C
 * @air: Pa of the air outside, absolute
 * @seconds: up to 1e9, which is 30 years
 *
 * The vehicle stands for that time, a night or a winter, without the compressor.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_air_wait (LrgTireAir *self,
                        gdouble     outside,
                        gdouble     air,
                        gdouble     seconds);

/**
 * lrg_tire_air_read:
 * @self: an #LrgTireAir
 * @out: (out caller-allocates): how they are
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_air_read (LrgTireAir       *self,
                        LrgTireAirOutput *out);

/**
 * lrg_tire_air_fill:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 * @kpa: above the air outside, as a gauge would show it now
 *
 * It has that pressure at once, as if somebody had pumped it up or let air out. The rest
 * stays as it is: through a hole it gets out again, and too much makes it burst.
 *
 * Returns: %FALSE for a tire that holds no air: off its rim, torn, or none at all; or for a
 *   pressure below 0 or over 5000
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_fill (LrgTireAir *self,
                            guint       axle,
                            guint       side,
                            gdouble     kpa);

/**
 * lrg_tire_air_set_temperature:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 * @celsius: -100 to 400
 *
 * Its air stays in it, so its pressure changes.
 *
 * Returns: %FALSE when it cannot be
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_set_temperature (LrgTireAir *self,
                                       guint       axle,
                                       guint       side,
                                       gdouble     celsius);

/**
 * lrg_tire_air_set_target:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right, or -1 for both
 * @kpa: that it is to have, or a negative number for none
 *
 * From now on the compressor brings it there, or a valve lets air out until it is so far.
 * Without lines to the wheels (#LrgTireAirSpec.central) that goes on only while the vehicle
 * stands, and ends when it is reached; with them it is kept there.
 *
 * Returns: %FALSE when there is no such tire, or for more than 5000
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_set_target (LrgTireAir *self,
                                  guint       axle,
                                  gint        side,
                                  gdouble     kpa);

/**
 * lrg_tire_air_get_target:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 *
 * Returns: kPa, or -1 when nothing is wanted of it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_air_get_target (LrgTireAir *self,
                                 guint       axle,
                                 guint       side);

/**
 * lrg_tire_air_wants_compressor:
 * @self: an #LrgTireAir
 *
 * Returns: whether the compressor is switched on: some tire waits for air
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_wants_compressor (LrgTireAir *self);

/**
 * lrg_tire_air_set_valve:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 * @open: whether somebody holds its valve open
 *
 * Returns: %FALSE when there is no such tire
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_set_valve (LrgTireAir *self,
                                 guint       axle,
                                 guint       side,
                                 gboolean    open);

/**
 * lrg_tire_air_set_hole:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 * @area: mm2: 0.05 with the nail still in it, 1 to 5 after a nail or a screw, 100 after a
 *   bullet or a kerb; 0 is a plug or a patch
 *
 * Returns: %FALSE when there is no such tire, for less than 0 or more than 10000, and for a
 *   torn one, which no patch helps
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_set_hole (LrgTireAir *self,
                                guint       axle,
                                guint       side,
                                gdouble     area);

/**
 * lrg_tire_air_get_hole:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 *
 * Returns: mm2, 0 without one
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_air_get_hole (LrgTireAir *self,
                               guint       axle,
                               guint       side);

/**
 * lrg_tire_air_get_damage:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 *
 * What driving without air has done to it: an ordinary one is gone after some 3 km.
 *
 * Returns: 0 to 1
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tire_air_get_damage (LrgTireAir *self,
                                 guint       axle,
                                 guint       side);

/**
 * lrg_tire_air_burst:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 *
 * It bursts now, as by a mine or a blade.
 *
 * Returns: %FALSE when there is no such tire, or it is torn already
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_burst (LrgTireAir *self,
                             guint       axle,
                             guint       side);

/**
 * lrg_tire_air_reseat:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 *
 * Puts it back on its rim. It has no air then.
 *
 * Returns: %FALSE when it was not off, or is torn
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_reseat (LrgTireAir *self,
                              guint       axle,
                              guint       side);

/**
 * lrg_tire_air_replace:
 * @self: an #LrgTireAir
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 *
 * Another one, new and filled, as warm as it is outside.
 *
 * Returns: %FALSE when there is no such wheel
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_air_replace (LrgTireAir *self,
                               guint       axle,
                               guint       side);

/**
 * lrg_tire_air_repair:
 * @self: an #LrgTireAir
 *
 * All tires are new, and nothing is wanted of the compressor.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_air_repair (LrgTireAir *self);

G_END_DECLS
