/* lrg-gearbox.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGearbox: what sits between an engine and what it drives.  It says how far a clutch
 * is closed, which ratio is in and what a torque converter does; an LrgDriveTrain does
 * the turning.
 *
 *   crank --(clutch link)-- input shaft --(gear link)-- output shaft
 *
 * docs/modules/automotive/gearbox.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../machine/lrg-drive-train.h"
#include "lrg-combustion.h"

G_BEGIN_DECLS

/**
 * LRG_GEARBOX_FORWARD:
 *
 * As many gears a gearbox can have forward.
 *
 * Since: 0.46
 */
#define LRG_GEARBOX_FORWARD 18

/**
 * LRG_GEARBOX_REVERSE:
 *
 * As many gears a gearbox can have backward.
 *
 * Since: 0.46
 */
#define LRG_GEARBOX_REVERSE 4

/**
 * LRG_GEARBOX_POINTS:
 *
 * As many points the curves of a torque converter can have.
 *
 * Since: 0.46
 */
#define LRG_GEARBOX_POINTS 12

/**
 * LrgGearboxError:
 * @LRG_GEARBOX_ERROR_VALUE: a number of it cannot be
 * @LRG_GEARBOX_ERROR_RATIOS: it has too few or too many gears, or one that is not lower
 *   than the gear before it
 * @LRG_GEARBOX_ERROR_CONVERTER: the curves of its converter cannot be
 * @LRG_GEARBOX_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgGearbox.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_GEARBOX_ERROR_VALUE,
	LRG_GEARBOX_ERROR_RATIOS,
	LRG_GEARBOX_ERROR_CONVERTER,
	LRG_GEARBOX_ERROR_STATE
} LrgGearboxError;

/**
 * LRG_GEARBOX_ERROR:
 *
 * The domain of #LrgGearboxError.
 *
 * Since: 0.46
 */
#define LRG_GEARBOX_ERROR (lrg_gearbox_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_gearbox_error_quark (void);

/**
 * LrgGearboxKind:
 * @LRG_GEARBOX_KIND_MANUAL: a lever and a clutch. With `automatic_clutch` nobody needs
 *   the pedal, and in %LRG_GEARBOX_MODE_DRIVE it shifts by itself, as those of trucks do
 * @LRG_GEARBOX_KIND_AUTOMATIC: a torque converter with a lock-up clutch, and gears that
 *   change under load
 * @LRG_GEARBOX_KIND_DUAL_CLUTCH: two clutches: changes gear without letting go
 * @LRG_GEARBOX_KIND_SEQUENTIAL: of a race car: one gear up or down, with the clutch closed
 * @LRG_GEARBOX_KIND_SINGLE: one gear that is always in, for electric motors
 *
 * How a gearbox is made.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_GEARBOX_KIND_MANUAL,
	LRG_GEARBOX_KIND_AUTOMATIC,
	LRG_GEARBOX_KIND_DUAL_CLUTCH,
	LRG_GEARBOX_KIND_SEQUENTIAL,
	LRG_GEARBOX_KIND_SINGLE
} LrgGearboxKind;

#define LRG_TYPE_GEARBOX_KIND (lrg_gearbox_kind_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_gearbox_kind_get_type (void) G_GNUC_CONST;

/**
 * LrgGearboxMode:
 * @LRG_GEARBOX_MODE_PARK: no gear, and what it drives is to be held
 * @LRG_GEARBOX_MODE_REVERSE: backward
 * @LRG_GEARBOX_MODE_NEUTRAL: no gear
 * @LRG_GEARBOX_MODE_DRIVE: forward; it picks the gears if it can
 * @LRG_GEARBOX_MODE_MANUAL: forward, in the gears that are asked for
 *
 * Where the lever stands.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_GEARBOX_MODE_PARK,
	LRG_GEARBOX_MODE_REVERSE,
	LRG_GEARBOX_MODE_NEUTRAL,
	LRG_GEARBOX_MODE_DRIVE,
	LRG_GEARBOX_MODE_MANUAL
} LrgGearboxMode;

#define LRG_TYPE_GEARBOX_MODE (lrg_gearbox_mode_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_gearbox_mode_get_type (void) G_GNUC_CONST;

typedef struct _LrgGearboxSpec   LrgGearboxSpec;
typedef struct _LrgGearboxInput  LrgGearboxInput;
typedef struct _LrgGearboxOutput LrgGearboxOutput;

/**
 * LrgGearboxSpec:
 * @kind: how it is made
 * @n_forward: gears forward, 1 to %LRG_GEARBOX_FORWARD
 * @n_reverse: gears backward, 0 to %LRG_GEARBOX_REVERSE. With
 *   %LRG_GEARBOX_KIND_SINGLE and none its motor turns the other way for that
 * @forward: turns of the input shaft for each of the output shaft, first gear first,
 *   each less than the one before
 * @reverse: the same backward, as numbers above 0
 * @efficiency: of each gear forward how much of what goes in comes out, 0.5 to 1
 * @efficiency_reverse: the same backward
 * @shift_time: s from asking for a gear until it is all in
 * @capacity: N m that its clutch, or the lock-up of its converter, holds
 * @automatic_clutch: whether it works the clutch itself, as it does at first; matters for
 *   %LRG_GEARBOX_KIND_MANUAL and %LRG_GEARBOX_KIND_SEQUENTIAL
 * @start_gear: the gear it stands in, from 1
 * @idle_rpm: of the engine
 * @limit_rpm: of the engine: shifting down does not bring it above
 * @launch_rpm: of the engine: as fast it is let turn to drive off with the pedal down
 * @up_rpm: of the engine: where it shifts up with a light foot, and with the pedal down
 * @down_rpm: of the engine: where it shifts down with a light foot, and with the pedal
 *   down
 * @converter_k: rad/s by the root of N m, of its torque converter while what it drives stands:
 *   its pump takes (speed / k)^2 N m
 * @n_points: how many of the next three are used, 2 to %LRG_GEARBOX_POINTS
 * @speed_ratio: turns of the turbine for each of the pump, from 0 rising to below 1
 * @slip_k: how much more than @converter_k its k is there; begins with 1, never falls
 * @torque_ratio: N m of the turbine for each of the pump; never rises
 * @lockup_gear: from this gear on it locks up, 0 for never
 * @lockup_rpm: of the turbine, from where it does
 *
 * What a gearbox is. Begin with lrg_gearbox_spec_init() and lrg_gearbox_spec_fit().
 *
 * Since: 0.46
 */
struct _LrgGearboxSpec
{
	LrgGearboxKind kind;
	guint          n_forward;
	guint          n_reverse;
	gdouble        forward[LRG_GEARBOX_FORWARD];
	gdouble        reverse[LRG_GEARBOX_REVERSE];
	gdouble        efficiency[LRG_GEARBOX_FORWARD];
	gdouble        efficiency_reverse;
	gdouble        shift_time;
	gdouble        capacity;
	gboolean       automatic_clutch;
	guint          start_gear;
	gdouble        idle_rpm;
	gdouble        limit_rpm;
	gdouble        launch_rpm;
	gdouble        up_rpm[2];
	gdouble        down_rpm[2];
	gdouble        converter_k;
	guint          n_points;
	gdouble        speed_ratio[LRG_GEARBOX_POINTS];
	gdouble        slip_k[LRG_GEARBOX_POINTS];
	gdouble        torque_ratio[LRG_GEARBOX_POINTS];
	guint          lockup_gear;
	gdouble        lockup_rpm;
};

/**
 * LrgGearboxInput:
 * @crank_speed: rad/s of the engine
 * @input_speed: rad/s of the input shaft, which is behind the clutch or the converter
 * @output_speed: rad/s of the output shaft, more than 0 forward
 * @throttle: how far the driver has the pedal down, 0 to 1
 * @brake: how far that of the brake, 0 to 1
 * @clutch: how far that of the clutch, 0 to 1: 1 lets go. Only a gearbox without an
 *   automatic clutch looks at it
 *
 * What a gearbox sees, after the last step of the train.
 *
 * Since: 0.46
 */
struct _LrgGearboxInput
{
	gdouble crank_speed;
	gdouble input_speed;
	gdouble output_speed;
	gdouble throttle;
	gdouble brake;
	gdouble clutch;
};

/**
 * LrgGearboxOutput:
 * @ratio: turns of the input shaft for each of the output shaft: less than 0 in reverse,
 *   0 with no gear in. The `ratio` of an #LrgDriveLink is one over it
 * @efficiency: how much of what goes into the gears comes out
 * @clutch: how far the clutch link between crank and input shaft is closed, 0 to 1; with
 *   a torque converter that is its lock-up
 * @gears: how far the gear link is closed, 0 to 1: 0 with no gear in, and less than 1
 *   while an automatic changes gear under load
 * @pump_torque: N m that the converter takes from the crank, less than 0 when it drives it
 * @pump_slope: N m that @pump_torque grows by for each rad/s more of the crank, never
 *   below 0
 * @turbine_torque: N m that the converter gives the input shaft
 * @turbine_slope: N m that @turbine_torque changes by for each rad/s more of the input
 *   shaft, never above 0
 * @crank_speed: rad/s of the crank that @pump_torque is for
 * @input_speed: rad/s of the input shaft that @turbine_torque is for
 * @converter_heat: W that become warmth in the converter
 * @throttle: how far the engine's throttle is to be open, 0 to 1: that of the driver, or
 *   more to bring the engine to the speed of the next gear, or less
 * @cut: how much of its torque the engine is to leave out at once, 0 to 1; for
 *   lrg_combustion_set_torque_cut()
 * @gear: the gear that is in: 1 and up forward, -1 and down backward, 0 none
 * @coming: the gear that is wanted; the same as @gear when nothing changes
 * @mode: where the lever stands
 * @shifting: whether it changes gear now
 * @locked: whether crank and input shaft turn as one
 * @grinds: whether a gear does not go in because nobody presses the clutch
 * @park: whether the output shaft is to be held
 * @backwards: whether the motor is to turn the other way: single speed in reverse
 *
 * What a gearbox does until the next step.
 *
 * Since: 0.46
 */
struct _LrgGearboxOutput
{
	gdouble        ratio;
	gdouble        efficiency;
	gdouble        clutch;
	gdouble        gears;
	gdouble        pump_torque;
	gdouble        pump_slope;
	gdouble        turbine_torque;
	gdouble        turbine_slope;
	gdouble        crank_speed;
	gdouble        input_speed;
	gdouble        converter_heat;
	gdouble        throttle;
	gdouble        cut;
	gint           gear;
	gint           coming;
	LrgGearboxMode mode;
	gboolean       shifting;
	gboolean       locked;
	gboolean       grinds;
	gboolean       park;
	gboolean       backwards;
};

/**
 * lrg_gearbox_spec_init:
 * @spec: (out caller-allocates): to fill
 * @kind: how it is made
 *
 * One of a common car. See lrg_gearbox_spec_fit() for the engine that it is to go with.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_spec_init (LrgGearboxSpec *spec,
                            LrgGearboxKind  kind);

/**
 * lrg_gearbox_spec_fit:
 * @spec: a gearbox
 * @engine: what drives it
 *
 * Sets all that has to do with the engine: its idle, its limit, where to shift and to
 * drive off, how much the clutch holds and how tight the converter is.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_spec_fit (LrgGearboxSpec          *spec,
                           const LrgCombustionSpec *engine);

/**
 * lrg_gearbox_spec_check:
 * @spec: a gearbox
 * @error: (nullable): return location for an #LrgGearboxError
 *
 * Returns: whether there can be such a gearbox
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gearbox_spec_check (const LrgGearboxSpec  *spec,
                                 GError               **error);

/**
 * lrg_gearbox_spec_get_ratio:
 * @spec: a gearbox
 * @gear: 1 and up forward, -1 and down backward
 *
 * Returns: turns of the input shaft for each of the output shaft, less than 0 in
 *   reverse, 0 for a gear that is not there
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_gearbox_spec_get_ratio (const LrgGearboxSpec *spec,
                                    gint                  gear);

/**
 * lrg_gearbox_spec_get_links:
 * @spec: a gearbox
 * @crank: the shaft of the engine
 * @input: the input shaft of the gearbox, about 0.02 kg m2 in a car
 * @output: the shaft that it drives
 * @clutch_link: (out caller-allocates): to be added between @crank and @input
 * @gear_link: (out caller-allocates): to be added between @input and @output
 *
 * The two links for lrg_drive_train_add_link(), both open. The gear link of an automatic
 * can slip, as its brakes and clutches do while it changes gear.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_spec_get_links (const LrgGearboxSpec *spec,
                                 guint                 crank,
                                 guint                 input,
                                 guint                 output,
                                 LrgDriveLink         *clutch_link,
                                 LrgDriveLink         *gear_link);

/**
 * lrg_gearbox_output_feed:
 * @output: what a gearbox does
 * @train: the train that has it
 * @crank: the shaft of the engine
 * @clutch_link: between @crank and @input
 * @input: the input shaft of the gearbox
 * @gear_link: between @input and the output shaft
 *
 * Sets how far both links are closed and the ratio of the second. With no gear in the
 * second is open and keeps its last ratio, since none can be 0. Of @crank it sets
 * `torque` and `drag`, for the converter; of @input these and `friction`, for what the
 * gears lose. What lrg_combustion_output_feed() sets of @crank it leaves.
 *
 * Returns: %FALSE when one of them is not there
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gearbox_output_feed (const LrgGearboxOutput *output,
                                  LrgDriveTrain          *train,
                                  guint                   crank,
                                  guint                   clutch_link,
                                  guint                   input,
                                  guint                   gear_link);

#define LRG_TYPE_GEARBOX (lrg_gearbox_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGearbox, lrg_gearbox, LRG, GEARBOX, GObject)

/**
 * lrg_gearbox_new:
 * @spec: what it is
 * @error: (nullable): return location for an #LrgGearboxError
 *
 * Its lever stands at %LRG_GEARBOX_MODE_NEUTRAL.
 *
 * Returns: (transfer full) (nullable): a gearbox, or %NULL on error
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgGearbox * lrg_gearbox_new (const LrgGearboxSpec  *spec,
                              GError               **error);

/**
 * lrg_gearbox_get_spec:
 * @self: an #LrgGearbox
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_get_spec (LrgGearbox     *self,
                           LrgGearboxSpec *out);

/**
 * lrg_gearbox_set_spec:
 * @self: an #LrgGearbox
 * @spec: what it is from now on
 * @error: (nullable): return location for an #LrgGearboxError
 *
 * For other ratios while it is there. A gear that is no more is taken out.
 *
 * Returns: %FALSE when there can be no such gearbox; it stays what it was then
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gearbox_set_spec (LrgGearbox            *self,
                               const LrgGearboxSpec  *spec,
                               GError               **error);

/**
 * lrg_gearbox_step:
 * @self: an #LrgGearbox
 * @input: what it sees
 * @seconds: how long until the next step
 * @out: (out caller-allocates) (optional): what it does meanwhile
 *
 * To be called before each step of the train, and before that of the engine, which
 * needs its `throttle` and `cut`. What is no number counts as 0.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_step (LrgGearbox            *self,
                       const LrgGearboxInput *input,
                       gdouble                seconds,
                       LrgGearboxOutput      *out);

/**
 * lrg_gearbox_read:
 * @self: an #LrgGearbox
 * @out: (out caller-allocates): what it did in the last step
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_read (LrgGearbox       *self,
                       LrgGearboxOutput *out);

/**
 * lrg_gearbox_set_mode:
 * @self: an #LrgGearbox
 * @mode: where the lever is to stand
 *
 * The gear for it goes in with the next steps; one that is against the way it rolls
 * waits until that is slow.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_set_mode (LrgGearbox     *self,
                           LrgGearboxMode  mode);

/**
 * lrg_gearbox_get_mode:
 * @self: an #LrgGearbox
 *
 * Returns: where the lever stands
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgGearboxMode lrg_gearbox_get_mode (LrgGearbox *self);

/**
 * lrg_gearbox_shift:
 * @self: an #LrgGearbox
 * @gears: 1 for one up, -1 for one down
 *
 * Counts from the gear that is coming, so asking twice shifts by two; in reverse from
 * one gear for that to the next. A gearbox that picks its gears itself keeps to this one
 * for some seconds. After lrg_gearbox_set_mode() it needs one step first.
 *
 * Returns: %FALSE when there is no such gear, or the engine would turn too fast in it
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gearbox_shift (LrgGearbox *self,
                            gint        gears);

/**
 * lrg_gearbox_select_gear:
 * @self: an #LrgGearbox
 * @gear: 1 and up forward, 0 for none, -1 and down backward
 *
 * Moves the lever as well when it has to.
 *
 * Returns: %FALSE when there is no such gear, the engine would turn too fast in it, or it
 *   is against the way it rolls
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gearbox_select_gear (LrgGearbox *self,
                                  gint        gear);

/**
 * lrg_gearbox_set_protected:
 * @self: an #LrgGearbox
 * @on: whether it refuses gears in which the engine would turn too fast; it does at
 *   first
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_gearbox_set_protected (LrgGearbox *self,
                                gboolean    on);

/**
 * lrg_gearbox_get_protected:
 * @self: an #LrgGearbox
 *
 * Returns: whether it refuses gears in which the engine would turn too fast
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gearbox_get_protected (LrgGearbox *self);

G_END_DECLS
