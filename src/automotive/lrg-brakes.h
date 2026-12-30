/* lrg-brakes.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBrakes: what is between a foot and the brakes of the wheels: a booster, two circuits
 * of brake fluid or of air with their lines, and discs that get hot.
 *
 * docs/modules/automotive/brakes.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_BRAKES_AXLES:
 *
 * How many axles brakes can have.
 *
 * Since: 0.48
 */
#define LRG_BRAKES_AXLES 8

/**
 * LRG_BRAKES_LINES:
 *
 * How many lines they can have: 0 and 1 are the two circuits at the pedal, and
 * 2 + 2 * axle + side goes to a wheel.
 *
 * Since: 0.48
 */
#define LRG_BRAKES_LINES (2 + 2 * LRG_BRAKES_AXLES)

/**
 * LrgBrakesError:
 * @LRG_BRAKES_ERROR_VALUE: a number of them cannot be
 * @LRG_BRAKES_ERROR_STATE: a saved state is damaged, or of other brakes
 *
 * What can go wrong with #LrgBrakes.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_BRAKES_ERROR_VALUE,
	LRG_BRAKES_ERROR_STATE
} LrgBrakesError;

/**
 * LRG_BRAKES_ERROR:
 *
 * The domain of #LrgBrakesError.
 *
 * Since: 0.48
 */
#define LRG_BRAKES_ERROR (lrg_brakes_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_brakes_error_quark (void);

/**
 * LrgBrakesKind:
 * @LRG_BRAKES_KIND_FLUID: a foot presses brake fluid to the wheels: cars and vans
 * @LRG_BRAKES_KIND_AIR: a foot lets air out of tanks to the wheels: trucks and buses.
 *   Without air, springs hold the rear wheels
 *
 * What goes to the wheels.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_BRAKES_KIND_FLUID,
	LRG_BRAKES_KIND_AIR
} LrgBrakesKind;

#define LRG_TYPE_BRAKES_KIND (lrg_brakes_kind_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_brakes_kind_get_type (void) G_GNUC_CONST;

/**
 * LrgBrakesSplit:
 * @LRG_BRAKES_SPLIT_AXLES: one circuit has the front wheels, the other one the rest
 * @LRG_BRAKES_SPLIT_DIAGONAL: each has a front wheel and the rear wheel across from it
 *
 * Which wheels are lost together.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_BRAKES_SPLIT_AXLES,
	LRG_BRAKES_SPLIT_DIAGONAL
} LrgBrakesSplit;

#define LRG_TYPE_BRAKES_SPLIT (lrg_brakes_split_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_brakes_split_get_type (void) G_GNUC_CONST;

/**
 * LrgBrakesPads:
 * @LRG_BRAKES_PADS_ROAD: grip when cold and fade from some 300 °C on
 * @LRG_BRAKES_PADS_SPORT: hold out to some 500 °C
 * @LRG_BRAKES_PADS_RACE: weak when cold, at their best from 300 to 600 °C
 * @LRG_BRAKES_PADS_TRUCK: the linings of a drum: fade early
 *
 * What is pressed on the discs.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_BRAKES_PADS_ROAD,
	LRG_BRAKES_PADS_SPORT,
	LRG_BRAKES_PADS_RACE,
	LRG_BRAKES_PADS_TRUCK
} LrgBrakesPads;

#define LRG_TYPE_BRAKES_PADS (lrg_brakes_pads_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_brakes_pads_get_type (void) G_GNUC_CONST;

/**
 * LrgBrakesFluid:
 * @LRG_BRAKES_FLUID_DOT_3: boils at 205 °C, and with water in it at 140
 * @LRG_BRAKES_FLUID_DOT_4: at 230 and at 155
 * @LRG_BRAKES_FLUID_DOT_5_1: at 260 and at 180
 *
 * What is in the lines, by the least that FMVSS 116 asks of each.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_BRAKES_FLUID_DOT_3,
	LRG_BRAKES_FLUID_DOT_4,
	LRG_BRAKES_FLUID_DOT_5_1
} LrgBrakesFluid;

#define LRG_TYPE_BRAKES_FLUID (lrg_brakes_fluid_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_brakes_fluid_get_type (void) G_GNUC_CONST;

/**
 * LrgBrakesParts:
 * @LRG_BRAKES_PART_LINES: booster, circuits and lines, or tanks and air
 * @LRG_BRAKES_PART_HEAT: discs get hot, and pads fade
 *
 * What is worked out. Without the lines each wheel has at once what the pedal asks for;
 * without heat the pads always hold as well. Fluid boils only with both.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_BRAKES_PART_LINES = 1 << 0,
	LRG_BRAKES_PART_HEAT = 1 << 1
} LrgBrakesParts;

#define LRG_TYPE_BRAKES_PARTS (lrg_brakes_parts_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_brakes_parts_get_type (void) G_GNUC_CONST;

typedef struct _LrgBrakesSpec   LrgBrakesSpec;
typedef struct _LrgBrakesInput  LrgBrakesInput;
typedef struct _LrgBrakesOutput LrgBrakesOutput;

/**
 * LrgBrakesSpec:
 * @kind: fluid or air
 * @split: which wheels hang on one circuit
 * @pads: what is pressed on the discs
 * @fluid: what is in the lines
 * @n_axles: how many axles there are
 * @torque: (array fixed-size=8): N m that the brake of one side of each axle has with
 *   the pedal down
 * @along: (array fixed-size=8): m that each axle is ahead of the middle of the vehicle
 * @track: (array fixed-size=8): m from its left wheels to its right ones
 * @height: (array fixed-size=8): m that its hubs are above the origin of the vehicle
 * @disc_mass: (array fixed-size=8): kg of the disc or drum of one side
 * @disc_radius: (array fixed-size=8): m
 * @vented: (array fixed-size=8): whether air goes through between two faces
 * @force: N of a foot with the pedal all pressed
 * @ratio: how much stronger the pedal makes it
 * @pressure: Pa in the lines that gives @torque
 * @bore: m across the pistons of the master cylinder
 * @stroke: m that each of the two can go
 * @booster: N that the booster can add at the rod with the vacuum of an engine; 0: none
 * @reservoir: m3 of brake fluid that it holds
 * @water: % of water in the fluid at first
 * @tank: m3 of air of each circuit
 * @chamber: (array fixed-size=8): m3 of air that the brake of one side takes
 * @compressor: m3/s of free air that the compressor gives at 2000 revs a minute
 * @cut_in: Pa in the tanks from which down it works
 * @cut_out: Pa at which it stops
 *
 * What brakes are. Begin with lrg_brakes_spec_init(). The numbers from @tank on are for
 * %LRG_BRAKES_KIND_AIR only, and those from @force to @water for
 * %LRG_BRAKES_KIND_FLUID, but for @pressure.
 *
 * Since: 0.48
 */
struct _LrgBrakesSpec
{
	LrgBrakesKind  kind;
	LrgBrakesSplit split;
	LrgBrakesPads  pads;
	LrgBrakesFluid fluid;
	guint          n_axles;
	gdouble        torque[LRG_BRAKES_AXLES];
	gdouble        along[LRG_BRAKES_AXLES];
	gdouble        track[LRG_BRAKES_AXLES];
	gdouble        height[LRG_BRAKES_AXLES];
	gdouble        disc_mass[LRG_BRAKES_AXLES];
	gdouble        disc_radius[LRG_BRAKES_AXLES];
	gboolean       vented[LRG_BRAKES_AXLES];
	gdouble        force;
	gdouble        ratio;
	gdouble        pressure;
	gdouble        bore;
	gdouble        stroke;
	gdouble        booster;
	gdouble        reservoir;
	gdouble        water;
	gdouble        tank;
	gdouble        chamber[LRG_BRAKES_AXLES];
	gdouble        compressor;
	gdouble        cut_in;
	gdouble        cut_out;
};

/**
 * LrgBrakesInput:
 * @brake: the pedal, 0 to 1 of the force of a foot
 * @hand_brake: the lever, 0 to 1
 * @running: whether the engine turns, so that there is vacuum and the compressor works;
 *   an electric car has a pump for that
 * @rpm: revs a minute of it
 * @speed: m/s of the vehicle, for the wind at the discs
 * @outside: °C
 *
 * What brakes meet in a step. How the wheels turn is said with lrg_brakes_set_wheel().
 *
 * Since: 0.48
 */
struct _LrgBrakesInput
{
	gdouble  brake;
	gdouble  hand_brake;
	gboolean running;
	gdouble  rpm;
	gdouble  speed;
	gdouble  outside;
};

/**
 * LrgBrakesOutput:
 * @brake: 0 to 1: what the best wheel has of its torque
 * @share: (array fixed-size=16): how much of @brake each wheel has, by axle and side; with
 *   the pedal up what it had last
 * @hand_brake: 0 to 1: as the lever, or by the springs of air brakes
 * @travel: 0 to 1: how far down the pedal is
 * @pressure: (array fixed-size=2): Pa in the two circuits
 * @fluid: 0 to 1 of what the reservoir holds
 * @air: Pa in the tank that has less; 0 with fluid
 * @vacuum: 0 to 1 of what the booster can have
 * @heat: (array fixed-size=16): °C of each disc
 * @glow: (array fixed-size=16): 0 to 1: how much each glows
 * @hottest: °C of the hottest
 * @low: whether there is little fluid
 * @lost: whether a circuit has far less pressure than the other one
 * @low_air: whether a tank has less than 414 kPa
 *
 * What brakes did in a step.
 *
 * Since: 0.48
 */
struct _LrgBrakesOutput
{
	gdouble  brake;
	gdouble  share[2 * LRG_BRAKES_AXLES];
	gdouble  hand_brake;
	gdouble  travel;
	gdouble  pressure[2];
	gdouble  fluid;
	gdouble  air;
	gdouble  vacuum;
	gdouble  heat[2 * LRG_BRAKES_AXLES];
	gdouble  glow[2 * LRG_BRAKES_AXLES];
	gdouble  hottest;
	gboolean low;
	gboolean lost;
	gboolean low_air;
};

/**
 * lrg_brakes_spec_init:
 * @spec: (out caller-allocates): to fill
 * @kind: fluid or air
 * @n_axles: how many axles, 1 to %LRG_BRAKES_AXLES
 * @torque: (array length=n_axles): N m of one side of each axle with the pedal down
 *
 * What brakes of such torques usually are.
 *
 * Returns: %FALSE when there can be no such brakes
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_spec_init (LrgBrakesSpec *spec,
                               LrgBrakesKind  kind,
                               guint          n_axles,
                               const gdouble *torque);

/**
 * lrg_brakes_spec_check:
 * @spec: what they are to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such brakes
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_spec_check (const LrgBrakesSpec  *spec,
                                GError              **error);

/**
 * lrg_brakes_get_friction:
 * @pads: which
 * @celsius: °C of the disc
 *
 * Returns: how well they hold, 1 being at 100 °C; more than 1 counts as 1 at the wheels
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_friction (LrgBrakesPads pads,
                                 gdouble       celsius);

/**
 * lrg_brakes_get_boiling_point:
 * @fluid: which
 * @water: % of water in it, 0 to 10
 *
 * Returns: °C at which it boils without pressure
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_boiling_point (LrgBrakesFluid fluid,
                                      gdouble        water);

/**
 * lrg_brakes_get_glow:
 * @celsius: °C of a disc
 *
 * Iron begins to glow at 525 °C (Draper) and is bright orange at 900.
 *
 * Returns: 0 to 1
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_glow (gdouble celsius);

#define LRG_TYPE_BRAKES (lrg_brakes_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBrakes, lrg_brakes, LRG, BRAKES, GObject)

/**
 * lrg_brakes_new:
 * @spec: what they are
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): new #LrgBrakes, full, bled and cold, with both
 *   #LrgBrakesParts
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgBrakes * lrg_brakes_new (const LrgBrakesSpec  *spec,
                            GError              **error);

/**
 * lrg_brakes_get_spec:
 * @self: an #LrgBrakes
 * @out: (out caller-allocates): what they are
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_brakes_get_spec (LrgBrakes     *self,
                          LrgBrakesSpec *out);

/**
 * lrg_brakes_set_parts:
 * @self: an #LrgBrakes
 * @parts: what is worked out from now on
 *
 * What was off begins as new.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_brakes_set_parts (LrgBrakes      *self,
                           LrgBrakesParts  parts);

/**
 * lrg_brakes_get_parts:
 * @self: an #LrgBrakes
 *
 * Returns: what is worked out
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgBrakesParts lrg_brakes_get_parts (LrgBrakes *self);

/**
 * lrg_brakes_set_wheel:
 * @self: an #LrgBrakes
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 * @torque: N m that its brake holds with
 * @spin: rad/s that it turns with
 *
 * What a wheel does, which makes its disc hot from the next step on. It is so until it is
 * said again, and it is in saves.
 *
 * Returns: %FALSE when there is no such wheel; numbers that are none count as 0
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_set_wheel (LrgBrakes *self,
                               guint      axle,
                               guint      side,
                               gdouble    torque,
                               gdouble    spin);

/**
 * lrg_brakes_step:
 * @self: an #LrgBrakes
 * @in: what they meet
 * @seconds: how long
 * @out: (out caller-allocates): what they did
 *
 * Numbers that are none count as 0.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_brakes_step (LrgBrakes            *self,
                      const LrgBrakesInput *in,
                      gdouble               seconds,
                      LrgBrakesOutput      *out);

/**
 * lrg_brakes_read:
 * @self: an #LrgBrakes
 * @out: (out caller-allocates): what they did in the last step
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_brakes_read (LrgBrakes       *self,
                      LrgBrakesOutput *out);

/**
 * lrg_brakes_find_line:
 * @self: an #LrgBrakes
 * @name: `circuit-1` and `circuit-2`, that begin at the pedal, or a wheel: `front-left`,
 *   `front-right`, `rear-left`, `rear-right`. With more axles the last is `rear`, and
 *   those between are `axle-2-left` and so on
 *
 * Returns: its number, or -1 when there is none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gint lrg_brakes_find_line (LrgBrakes   *self,
                           const gchar *name);

/**
 * lrg_brakes_get_line_name:
 * @self: an #LrgBrakes
 * @line: a number of a line
 *
 * Returns: (transfer full) (nullable): its name, or %NULL when there is none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_brakes_get_line_name (LrgBrakes *self,
                                  guint      line);

/**
 * lrg_brakes_get_line_place:
 * @self: an #LrgBrakes
 * @line: a number of a line
 * @out: (out caller-allocates) (array fixed-size=3): m ahead, up and to the right in the
 *   frame of the vehicle, where it would leak
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_get_line_place (LrgBrakes *self,
                                    guint      line,
                                    gdouble   *out);

/**
 * lrg_brakes_set_leak:
 * @self: an #LrgBrakes
 * @line: a number of a line
 * @area: mm2 of a hole in it, 0 to 100; 0: none. A line that is cut through has some 5,
 *   one that only drips a hundredth or less
 *
 * A hole that is made smaller by this is mended; the air that came in stays:
 * lrg_brakes_bleed().
 *
 * Returns: %FALSE when there is no such line, or no such hole
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_set_leak (LrgBrakes *self,
                              guint      line,
                              gdouble    area);

/**
 * lrg_brakes_get_leak:
 * @self: an #LrgBrakes
 * @line: a number of a line
 *
 * Returns: mm2 of the hole in it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_leak (LrgBrakes *self,
                             guint      line);

/**
 * lrg_brakes_get_lost:
 * @self: an #LrgBrakes
 * @line: a number of a line
 *
 * Returns: l/s of brake fluid that ran out there in the last step; 0 for air
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_lost (LrgBrakes *self,
                             guint      line);

/**
 * lrg_brakes_set_air:
 * @self: an #LrgBrakes
 * @line: a number of a line
 * @air: cm3 of air in the fluid there, 0 to 1000
 *
 * Returns: %FALSE when there is no such line of fluid
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_set_air (LrgBrakes *self,
                             guint      line,
                             gdouble    air);

/**
 * lrg_brakes_get_air:
 * @self: an #LrgBrakes
 * @line: a number of a line
 *
 * Returns: cm3 of air and vapour in the fluid there
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_air (LrgBrakes *self,
                            guint      line);

/**
 * lrg_brakes_bleed:
 * @self: an #LrgBrakes
 * @line: a number of a line, or -1 for all
 *
 * Lets the air out and fills up the line with what is poured into the reservoir
 * meanwhile. A hole in it stays.
 *
 * Returns: %FALSE when there is no such line of fluid
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_bleed (LrgBrakes *self,
                           gint       line);

/**
 * lrg_brakes_refill:
 * @self: an #LrgBrakes
 * @litres: how much there is to pour in
 *
 * Fills up the reservoir. What is new has no water in it.
 *
 * Returns: litres that went in
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_refill (LrgBrakes *self,
                           gdouble    litres);

/**
 * lrg_brakes_change_fluid:
 * @self: an #LrgBrakes
 * @fluid: what goes in
 * @water: % of water in it, 0 to 10: 0 is new, 3.7 some two years old
 *
 * All of the fluid is another one then; as much as there was.
 *
 * Returns: %FALSE when there can be no such fluid
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_change_fluid (LrgBrakes      *self,
                                  LrgBrakesFluid  fluid,
                                  gdouble         water);

/**
 * lrg_brakes_get_water:
 * @self: an #LrgBrakes
 *
 * Returns: % of water in the fluid
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_water (LrgBrakes *self);

/**
 * lrg_brakes_replace_line:
 * @self: an #LrgBrakes
 * @line: a number of a line
 *
 * A new line, full and bled. Of a wheel, disc and pads are new and cold too.
 *
 * Returns: %FALSE when there is no such line
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_replace_line (LrgBrakes *self,
                                  guint      line);

/**
 * lrg_brakes_repair:
 * @self: an #LrgBrakes
 *
 * Everything as new, full and bled, with full tanks.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_brakes_repair (LrgBrakes *self);

/**
 * lrg_brakes_set_heat:
 * @self: an #LrgBrakes
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 * @celsius: °C of its disc, -60 to 1500
 *
 * Returns: %FALSE when there is no such wheel or heat
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_set_heat (LrgBrakes *self,
                              guint      axle,
                              guint      side,
                              gdouble    celsius);

/**
 * lrg_brakes_get_fluid_heat:
 * @self: an #LrgBrakes
 * @axle: a number of an axle
 * @side: 0 left, 1 right
 *
 * Returns: °C of the fluid in its caliper
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_brakes_get_fluid_heat (LrgBrakes *self,
                                   guint      axle,
                                   guint      side);

/**
 * lrg_brakes_set_tank:
 * @self: an #LrgBrakes
 * @circuit: 0 or 1
 * @pressure: Pa above the air outside, 0 to 2 MPa
 *
 * Fills or empties a tank of air brakes: a hose from another truck.
 *
 * Returns: %FALSE when they have no such tank
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_brakes_set_tank (LrgBrakes *self,
                              guint      circuit,
                              gdouble    pressure);

G_END_DECLS
