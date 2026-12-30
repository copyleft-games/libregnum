/* lrg-hydraulics.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHydraulics: oil under pressure that does work.  Pumps, valves, cylinders and motors
 * between lines, solved together: a blade that is held by its oil, a boom that sinks
 * when its hose bursts, a brake pedal that goes soft with air.
 *
 * docs/modules/machine/hydraulics.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_HYDRAULICS_MOST:
 *
 * As many parts a circuit can have, all together.
 *
 * Since: 0.47
 */
#define LRG_HYDRAULICS_MOST 256

/**
 * LRG_HYDRAULICS_MOST_NODES:
 *
 * As many of them can be tanks, lines and accumulators.
 *
 * Since: 0.47
 */
#define LRG_HYDRAULICS_MOST_NODES 64

/**
 * LrgHydraulicsError:
 * @LRG_HYDRAULICS_ERROR_VALUE: a number of it cannot be
 * @LRG_HYDRAULICS_ERROR_END: it is to be joined with a tank, line or accumulator that is
 *   not there, or with the same one twice
 * @LRG_HYDRAULICS_ERROR_FULL: there are %LRG_HYDRAULICS_MOST parts, or
 *   %LRG_HYDRAULICS_MOST_NODES nodes
 * @LRG_HYDRAULICS_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgHydraulics.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_HYDRAULICS_ERROR_VALUE,
	LRG_HYDRAULICS_ERROR_END,
	LRG_HYDRAULICS_ERROR_FULL,
	LRG_HYDRAULICS_ERROR_STATE
} LrgHydraulicsError;

/**
 * LRG_HYDRAULICS_ERROR:
 *
 * The domain of #LrgHydraulicsError.
 *
 * Since: 0.47
 */
#define LRG_HYDRAULICS_ERROR (lrg_hydraulics_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_hydraulics_error_quark (void);

/**
 * LrgHydraulicOilKind:
 * @LRG_HYDRAULIC_OIL_ISO_46: mineral oil ISO VG 46, as in most excavators
 * @LRG_HYDRAULIC_OIL_ISO_32: a thinner one, for the cold
 * @LRG_HYDRAULIC_OIL_DOT_4: brake fluid
 *
 * What lrg_hydraulic_oil_init() knows.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_HYDRAULIC_OIL_ISO_46,
	LRG_HYDRAULIC_OIL_ISO_32,
	LRG_HYDRAULIC_OIL_DOT_4
} LrgHydraulicOilKind;

#define LRG_TYPE_HYDRAULIC_OIL_KIND (lrg_hydraulic_oil_kind_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_hydraulic_oil_kind_get_type (void) G_GNUC_CONST;

/**
 * LrgHydraulicValveKind:
 * @LRG_HYDRAULIC_VALVE_ORIFICE: a hole or a tap: lets oil through both ways
 * @LRG_HYDRAULIC_VALVE_CHECK: only from its first end to its second, from `opens` on
 * @LRG_HYDRAULIC_VALVE_RELIEF: the same with a strong spring: keeps the pressure of its
 *   first end near `opens`
 *
 * What a valve with two ends does.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_HYDRAULIC_VALVE_ORIFICE,
	LRG_HYDRAULIC_VALVE_CHECK,
	LRG_HYDRAULIC_VALVE_RELIEF
} LrgHydraulicValveKind;

#define LRG_TYPE_HYDRAULIC_VALVE_KIND (lrg_hydraulic_valve_kind_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_hydraulic_valve_kind_get_type (void) G_GNUC_CONST;

typedef struct _LrgHydraulicOil         LrgHydraulicOil;
typedef struct _LrgHydraulicTank        LrgHydraulicTank;
typedef struct _LrgHydraulicLine        LrgHydraulicLine;
typedef struct _LrgHydraulicAccumulator LrgHydraulicAccumulator;
typedef struct _LrgHydraulicValve       LrgHydraulicValve;
typedef struct _LrgHydraulicSpool       LrgHydraulicSpool;
typedef struct _LrgHydraulicMachine     LrgHydraulicMachine;
typedef struct _LrgHydraulicCylinder    LrgHydraulicCylinder;
typedef struct _LrgHydraulicMaster      LrgHydraulicMaster;
typedef struct _LrgHydraulicHeating     LrgHydraulicHeating;
typedef struct _LrgHydraulicReading     LrgHydraulicReading;
typedef struct _LrgHydraulicsLedger     LrgHydraulicsLedger;

/**
 * LrgHydraulicOil:
 * @density: kg/m3
 * @bulk_modulus: Pa: how hard it is to press together, without any air in it
 * @viscosity_40: m2/s at 40 degrees Celsius
 * @viscosity_100: m2/s at 100 degrees, less than that
 *
 * What flows. See lrg_hydraulic_oil_init().
 *
 * Since: 0.47
 */
struct _LrgHydraulicOil
{
	gdouble density;
	gdouble bulk_modulus;
	gdouble viscosity_40;
	gdouble viscosity_100;
};

/**
 * LrgHydraulicTank:
 * @area: m2 of the oil's surface in it: how fast its level falls
 * @oil: m3 in it at first
 *
 * Where the oil comes from and goes back to. It is open to the air, and as high as it
 * needs to be.
 *
 * Since: 0.47
 */
struct _LrgHydraulicTank
{
	gdouble area;
	gdouble oil;
};

/**
 * LrgHydraulicLine:
 * @volume: m3 in the pipe or the hose, without the cylinders at it
 * @give: m3 it gets wider for each Pa: of hoses, and of brakes that squeeze; 0: none
 * @pressure: Pa above that of the air at first; it is full
 *
 * A pipe with one pressure in all of it.
 *
 * Since: 0.47
 */
struct _LrgHydraulicLine
{
	gdouble volume;
	gdouble give;
	gdouble pressure;
};

/**
 * LrgHydraulicAccumulator:
 * @volume: m3 of oil around its bladder, as of a line
 * @gas: m3 of gas while no oil presses on it
 * @precharge: Pa above that of the air that the gas has then
 * @pressure: Pa above that of the air at first
 *
 * A line with a bladder of gas in it, that keeps oil under pressure.
 *
 * Since: 0.47
 */
struct _LrgHydraulicAccumulator
{
	gdouble volume;
	gdouble gas;
	gdouble precharge;
	gdouble pressure;
};

/**
 * LrgHydraulicValve:
 * @kind: what it is
 * @from: a tank, line or accumulator
 * @to: another
 * @area: m2 of its hole when it is open
 * @opens: Pa between its ends from which on it opens; of an orifice nothing
 * @band: Pa more than that until it is all open; 0: a tenth of @opens, and at
 *   least 50 kPa
 *
 * What joins two lines. It begins open: lrg_hydraulics_set_opening().
 *
 * Since: 0.47
 */
struct _LrgHydraulicValve
{
	LrgHydraulicValveKind kind;
	guint                 from;
	guint                 to;
	gdouble               area;
	gdouble               opens;
	gdouble               band;
};

/**
 * LrgHydraulicSpool:
 * @pump: the line that oil comes from
 * @tank: where it goes back to
 * @a: a line that it feeds with an opening above 0
 * @b: the one that it feeds below 0, or 0 for none
 * @area: m2 to @a or @b when it is all open
 * @back: m2 from the other one to the tank; 0: as @area
 * @lap: share of its way in the middle in which nothing opens, 0 to 0.9
 * @leak: m3/s for each Pa from @a and from @b to the tank, at 40 degrees, however it
 *   stands: a load that it holds sinks by it
 * @check: whether it has a load check, so that no oil goes back to the pump's line
 *   through it, and no load falls while the pump is too weak. Its spring takes up to
 *   50 kPa
 *
 * A lever: a proportional valve that is closed in its middle. It begins there:
 * lrg_hydraulics_set_opening().
 *
 * Since: 0.47
 */
struct _LrgHydraulicSpool
{
	guint    pump;
	guint    tank;
	guint    a;
	guint    b;
	gdouble  area;
	gdouble  back;
	gdouble  lap;
	gdouble  leak;
	gboolean check;
};

/**
 * LrgHydraulicMachine:
 * @motor: %FALSE: a pump, whose torque is what it takes; %TRUE: a motor, whose torque is
 *   what it gives
 * @from: where a pump draws; of a motor the side that turns it forward
 * @to: where it goes
 * @displacement: m3 for each rad
 * @efficiency: how much of its torque is not lost by friction, 0 counts as 1
 * @leak: m3/s for each Pa that slip through it, at 40 degrees
 * @cut_off: Pa between its ends at which a pump gives nothing any more; 0: never
 * @band: Pa below that from which on it gives less; 0: a twentieth of @cut_off
 * @most: N m from which on a pump gives less oil for each turn, so that its engine is
 *   not stalled; 0: any
 *
 * A pump or a motor. How fast it turns is said from outside:
 * lrg_hydraulics_set_speed().
 *
 * Since: 0.47
 */
struct _LrgHydraulicMachine
{
	gboolean motor;
	guint    from;
	guint    to;
	gdouble  displacement;
	gdouble  efficiency;
	gdouble  leak;
	gdouble  cut_off;
	gdouble  band;
	gdouble  most;
};

/**
 * LrgHydraulicCylinder:
 * @a: the line that makes it longer
 * @b: the one that makes it shorter, or 0: open to the air there
 * @bore: m across its piston
 * @rod: m across its rod, less than @bore
 * @stroke: m that it can move
 * @length: m that it is out at first, 0 to @stroke
 * @friction: N of its seals
 * @leak: m3/s for each Pa past its piston, at 40 degrees
 * @stop: N/m of its ends; 0: 2e8
 *
 * What pushes. How long it is and how fast it gets longer is said from outside:
 * lrg_hydraulics_set_cylinder().
 *
 * Since: 0.47
 */
struct _LrgHydraulicCylinder
{
	guint   a;
	guint   b;
	gdouble bore;
	gdouble rod;
	gdouble stroke;
	gdouble length;
	gdouble friction;
	gdouble leak;
	gdouble stop;
};

/**
 * LrgHydraulicMaster:
 * @line: what it presses into; no line has two
 * @tank: of its reservoir, that it takes oil from while it is at rest; 0: none
 * @bore: m across its piston
 * @stroke: m that it can go in
 * @spring: N/m that bring it back, more than nothing
 * @port: m2 of the hole to its reservoir; 0: 1 mm2
 *
 * A cylinder that a foot presses on: lrg_hydraulics_set_force(). How far it goes is
 * what the oil lets it.
 *
 * Since: 0.47
 */
struct _LrgHydraulicMaster
{
	guint   line;
	guint   tank;
	gdouble bore;
	gdouble stroke;
	gdouble spring;
	gdouble port;
};

/**
 * LrgHydraulicHeating:
 * @on: whether the oil gets warm by what is lost in it
 * @celsius: what it is now
 * @ambient: degrees Celsius around it
 * @metal: J/K of the tank, the pipes and the valves
 * @cooler: W for each degree that it is warmer than @ambient
 *
 * What makes the oil warm and cold. Warm oil is thin and slips by more easily.
 *
 * Since: 0.47
 */
struct _LrgHydraulicHeating
{
	gboolean on;
	gdouble  celsius;
	gdouble  ambient;
	gdouble  metal;
	gdouble  cooler;
};

/**
 * LrgHydraulicReading:
 * @pressure: Pa: of a tank, line, accumulator and master above that of the air; of a
 *   valve, pump and motor that of its first end above that of its second; of a spool
 *   that of `a` above `b`; of a cylinder that of its `a`
 * @flow: m3/s, as it is without pressure: of a valve and a machine from its first end to
 *   its second; of a spool into `a`; of a line and tank out of its leak
 * @oil: m3 in a tank, a line with its cylinders or an accumulator, as without pressure
 * @force: N that a cylinder pushes with, less than nothing when it pulls; N m of a
 *   pump or motor
 * @by_speed: how much @force changes for each m/s, or rad/s
 * @by_length: how much it changes for each m, of a cylinder
 * @length: m that a cylinder is out at the end of the step, or a master in
 * @watts: that a cylinder or motor does outside, or that a pump or master is given
 * @heat: W that become warmth in it
 * @leaked: kg that have run out of a leak of a tank, a line or an accumulator so far
 *
 * What a part was doing in the last step.
 *
 * Since: 0.47
 */
struct _LrgHydraulicReading
{
	gdouble pressure;
	gdouble flow;
	gdouble oil;
	gdouble force;
	gdouble by_speed;
	gdouble by_length;
	gdouble length;
	gdouble watts;
	gdouble heat;
	gdouble leaked;
};

/**
 * LrgHydraulicsLedger:
 * @given: J that the shafts of pumps and the foot on a master have put in
 * @used: J that cylinders and motors did outside; what a load pushed back is less of it
 * @stored: J more than at first in oil that is pressed together, in gas, springs and
 *   the height of the tank
 * @heat: J that became warmth
 * @spilled: J that went out with the oil of leaks
 * @added: m3 of oil that were filled in, as without pressure
 * @oil: m3 that are in it now
 * @leaked: m3 that ran out
 * @leaked_mass: the same in kg
 *
 * Where energy and oil went: @given is @used, @stored, @heat and @spilled together, and
 * @added is @oil and @leaked. lrg_hydraulics_check() says whether it is so.
 *
 * Since: 0.47
 */
struct _LrgHydraulicsLedger
{
	gdouble given;
	gdouble used;
	gdouble stored;
	gdouble heat;
	gdouble spilled;
	gdouble added;
	gdouble oil;
	gdouble leaked;
	gdouble leaked_mass;
};

/**
 * lrg_hydraulic_oil_init:
 * @oil: (out caller-allocates): to fill
 * @kind: which one
 *
 * Returns: %FALSE when there is no such kind
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulic_oil_init (LrgHydraulicOil     *oil,
                                 LrgHydraulicOilKind  kind);

/**
 * lrg_hydraulic_oil_get_viscosity:
 * @oil: an oil
 * @celsius: how warm it is, -60 to 400
 *
 * By the law of Walther (ASTM D341) from its two viscosities.
 *
 * Returns: m2/s, 0 when it cannot be such an oil
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hydraulic_oil_get_viscosity (const LrgHydraulicOil *oil,
                                         gdouble                celsius);

#define LRG_TYPE_HYDRAULICS (lrg_hydraulics_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHydraulics, lrg_hydraulics, LRG, HYDRAULICS, GObject)

/**
 * lrg_hydraulics_new:
 *
 * Returns: (transfer full): one with nothing in it, for %LRG_HYDRAULIC_OIL_ISO_46
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgHydraulics * lrg_hydraulics_new (void);

/**
 * lrg_hydraulics_set_oil:
 * @self: an #LrgHydraulics
 * @oil: what flows in it
 *
 * Returns: %FALSE when there can be no such oil, or there are parts already
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_oil (LrgHydraulics         *self,
                                 const LrgHydraulicOil *oil);

/**
 * lrg_hydraulics_get_oil:
 * @self: an #LrgHydraulics
 * @out: (out caller-allocates): what flows in it
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_hydraulics_get_oil (LrgHydraulics   *self,
                             LrgHydraulicOil *out);

/**
 * lrg_hydraulics_add_tank:
 * @self: an #LrgHydraulics
 * @tank: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_tank (LrgHydraulics           *self,
                               const LrgHydraulicTank  *tank,
                               GError                 **error);

/**
 * lrg_hydraulics_add_line:
 * @self: an #LrgHydraulics
 * @line: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_line (LrgHydraulics           *self,
                               const LrgHydraulicLine  *line,
                               GError                 **error);

/**
 * lrg_hydraulics_add_accumulator:
 * @self: an #LrgHydraulics
 * @accumulator: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_accumulator (LrgHydraulics                  *self,
                                      const LrgHydraulicAccumulator  *accumulator,
                                      GError                        **error);

/**
 * lrg_hydraulics_add_valve:
 * @self: an #LrgHydraulics
 * @valve: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_valve (LrgHydraulics            *self,
                                const LrgHydraulicValve  *valve,
                                GError                  **error);

/**
 * lrg_hydraulics_add_spool:
 * @self: an #LrgHydraulics
 * @spool: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_spool (LrgHydraulics            *self,
                                const LrgHydraulicSpool  *spool,
                                GError                  **error);

/**
 * lrg_hydraulics_add_machine:
 * @self: an #LrgHydraulics
 * @machine: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * It stands still until lrg_hydraulics_set_speed().
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_machine (LrgHydraulics              *self,
                                  const LrgHydraulicMachine  *machine,
                                  GError                    **error);

/**
 * lrg_hydraulics_add_cylinder:
 * @self: an #LrgHydraulics
 * @cylinder: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * It comes full of oil, at the pressures of its lines.
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_cylinder (LrgHydraulics               *self,
                                   const LrgHydraulicCylinder  *cylinder,
                                   GError                     **error);

/**
 * lrg_hydraulics_add_master:
 * @self: an #LrgHydraulics
 * @master: what to add
 * @error: (nullable): return location for an #LrgHydraulicsError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hydraulics_add_master (LrgHydraulics             *self,
                                 const LrgHydraulicMaster  *master,
                                 GError                   **error);

/**
 * lrg_hydraulics_set_opening:
 * @self: an #LrgHydraulics
 * @id: a spool, a valve, a pump or a motor
 * @opening: of a spool -1 (all to its `b`) .. 0 (closed) .. 1 (all to its `a`); of a
 *   valve and of the displacement of a machine 0 .. 1
 *
 * Moves a lever.
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_opening (LrgHydraulics *self,
                                     guint          id,
                                     gdouble        opening);

/**
 * lrg_hydraulics_set_speed:
 * @self: an #LrgHydraulics
 * @id: a pump or a motor
 * @speed: rad/s that it turns with in the next step
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_speed (LrgHydraulics *self,
                                   guint          id,
                                   gdouble        speed);

/**
 * lrg_hydraulics_set_cylinder:
 * @self: an #LrgHydraulics
 * @id: a cylinder
 * @length: m that it is out now
 * @speed: m/s that it gets longer with in the next step
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_cylinder (LrgHydraulics *self,
                                      guint          id,
                                      gdouble        length,
                                      gdouble        speed);

/**
 * lrg_hydraulics_set_force:
 * @self: an #LrgHydraulics
 * @id: a master
 * @force: N that press it in, 0 or more
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_force (LrgHydraulics *self,
                                   guint          id,
                                   gdouble        force);

/**
 * lrg_hydraulics_set_wear:
 * @self: an #LrgHydraulics
 * @id: a spool, a cylinder, a pump or a motor
 * @leak: m3/s for each Pa from now on, as its `leak`
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_wear (LrgHydraulics *self,
                                  guint          id,
                                  gdouble        leak);

/**
 * lrg_hydraulics_set_leak:
 * @self: an #LrgHydraulics
 * @id: a tank, a line or an accumulator
 * @area: m2 of a hole in it, 0 for none
 *
 * What runs out is in the ledger, and as `leaked` in lrg_hydraulics_read().
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_leak (LrgHydraulics *self,
                                  guint          id,
                                  gdouble        area);

/**
 * lrg_hydraulics_set_air:
 * @self: an #LrgHydraulics
 * @id: a line or an accumulator
 * @air: m3 of air in its oil, as it is without pressure; 0: it is bled
 *
 * Air is in the way of oil: a line that was full has more pressure after it.
 * lrg_hydraulics_add_oil() takes some out.
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_air (LrgHydraulics *self,
                                 guint          id,
                                 gdouble        air);

/**
 * lrg_hydraulics_add_oil:
 * @self: an #LrgHydraulics
 * @id: a tank, a line or an accumulator
 * @oil: m3 to fill in, as without pressure; less than nothing takes out, and not more
 *   than there is
 *
 * Returns: the m3 that went in, which is less than nothing when they went out; 0 when
 *   it is not there or cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hydraulics_add_oil (LrgHydraulics *self,
                                guint          id,
                                gdouble        oil);

/**
 * lrg_hydraulics_set_heating:
 * @self: an #LrgHydraulics
 * @heating: how it is from now on
 *
 * It is off at first: the oil has 40 degrees then, and keeps them.
 *
 * Returns: %FALSE when it cannot be so
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_set_heating (LrgHydraulics             *self,
                                     const LrgHydraulicHeating *heating);

/**
 * lrg_hydraulics_get_heating:
 * @self: an #LrgHydraulics
 * @out: (out caller-allocates): how it is, with how warm the oil is now
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_hydraulics_get_heating (LrgHydraulics       *self,
                                 LrgHydraulicHeating *out);

/**
 * lrg_hydraulics_try:
 * @self: an #LrgHydraulics
 * @seconds: how long
 *
 * What lrg_hydraulics_step() would do: lrg_hydraulics_read() tells of it afterwards, and
 * no oil has moved. Take `force`, `by_speed` and `by_length` of a cylinder from it to
 * find its new speed, say that with lrg_hydraulics_set_cylinder(), and then make the
 * step: so what hangs on stiff oil does not shake. A slope is good for a small change
 * only. Where a cylinder comes to its end, or a relief valve opens, say the new speed and
 * try again, once or twice, each time from the speed that it had before the step; or let
 * a joint have the ends and keep the cylinder off its own.
 *
 * Returns: %FALSE when @seconds is not above 0 and up to 10, or it did not find the
 *   pressures in the rounds it has
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_try (LrgHydraulics *self,
                             gdouble        seconds);

/**
 * lrg_hydraulics_step:
 * @self: an #LrgHydraulics
 * @seconds: how long
 *
 * Lets the oil move, while the cylinders and machines go on with their speeds. When the
 * pressures are not found it goes in halves, and lrg_hydraulics_read() tells of the last
 * of them.
 *
 * Returns: %FALSE when @seconds is not above 0 and up to 10, and nothing has changed; or
 *   when the pressures were not found in halves either, and they are close and not exact:
 *   no oil is lost by that, but lrg_hydraulics_check() may miss energy
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_step (LrgHydraulics *self,
                              gdouble        seconds);

/**
 * lrg_hydraulics_read:
 * @self: an #LrgHydraulics
 * @id: a part
 * @out: (out caller-allocates): what it was doing in the last step or try
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_read (LrgHydraulics       *self,
                              guint                id,
                              LrgHydraulicReading *out);

/**
 * lrg_hydraulics_get_ledger:
 * @self: an #LrgHydraulics
 * @out: (out caller-allocates): the sums
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_hydraulics_get_ledger (LrgHydraulics       *self,
                                LrgHydraulicsLedger *out);

/**
 * lrg_hydraulics_check:
 * @self: an #LrgHydraulics
 * @oil: (out) (optional): m3 that are missing, or less than nothing for too many
 * @energy: (out) (optional): J that are missing
 *
 * Counts all oil and energy that are in it now, and compares them with the ledger.
 *
 * Returns: whether no more is missing than rounding explains: a part in 1e9 of all that
 *   there ever was
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hydraulics_check (LrgHydraulics *self,
                               gdouble       *oil,
                               gdouble       *energy);

G_END_DECLS
