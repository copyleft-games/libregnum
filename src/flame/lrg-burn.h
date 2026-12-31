/* lrg-burn.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../substance/lrg-substance.h"

G_BEGIN_DECLS

typedef struct _LrgBurnSpec LrgBurnSpec;
typedef struct _LrgBurnState LrgBurnState;

/**
 * LrgBurnPhase:
 * @LRG_BURN_PHASE_COLD: it does not burn
 * @LRG_BURN_PHASE_BURNING: with flames
 * @LRG_BURN_PHASE_STARVED: too little air for flames: it glows and gives off gas
 * @LRG_BURN_PHASE_OUT: burnt out, or put out for good
 *
 * What a thing that can burn does.
 *
 * Since: 0.54
 */
typedef enum
{
	LRG_BURN_PHASE_COLD,
	LRG_BURN_PHASE_BURNING,
	LRG_BURN_PHASE_STARVED,
	LRG_BURN_PHASE_OUT
} LrgBurnPhase;

LRG_AVAILABLE_IN_ALL
GType lrg_burn_phase_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BURN_PHASE (lrg_burn_phase_get_type ())

/**
 * LrgBurnSpec:
 * @watts: heat that it gives when all of it burns in fresh air
 * @growth: s from its first flame to that; the fire grows with the square of time
 * @mass: kg that can burn, 0 for without end
 * @heat: J/kg
 * @response: W s^1/2 / m2: how much it takes to make its face hot enough to catch fire
 * @critical: W/m2: with less than that it never does
 *
 * A thing that can burn.
 *
 * Since: 0.54
 */
struct _LrgBurnSpec
{
	gdouble watts;
	gdouble growth;
	gdouble mass;
	gdouble heat;
	gdouble response;
	gdouble critical;
};

/**
 * LrgBurnState:
 * @phase: what it does
 * @dose: how far its face is to catching fire, 0 to 1
 * @grown: how much of it burns, 0 to 1
 * @burnt: kg
 * @starved: s that it has had too little air
 *
 * What a thing that can burn is like now.
 *
 * Since: 0.54
 */
struct _LrgBurnState
{
	LrgBurnPhase phase;
	gdouble      dose;
	gdouble      grown;
	gdouble      burnt;
	gdouble      starved;
};

/**
 * lrg_burn_spec_init:
 * @self: (out caller-allocates): a thing
 * @substance: (nullable): what it is made of; %NULL for wood
 * @watts: heat that it gives when all of it burns
 * @moisture: kg of water by kg, over what the material has as a rule
 *
 * How it catches fire follows from the `ignition-point`, `heat-effusivity` and `emissivity` of the
 * material, by the law for things that are thick (Quintiere, Fundamentals of Fire Phenomena,
 * chapter 7).  It grows in 150 s, which is what NFPA 204 calls fast, 300 is medium.
 *
 * Returns: whether the material burns
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_burn_spec_init (LrgBurnSpec  *self,
                             LrgSubstance *substance,
                             gdouble       watts,
                             gdouble       moisture);

/**
 * lrg_burn_spec_get_ignition_time:
 * @self: a thing
 * @flux: W/m2 that shine on it
 *
 * Returns: s until it catches fire beside a flame, %INFINITY when it never does
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_burn_spec_get_ignition_time (const LrgBurnSpec *self,
                                         gdouble            flux);

/**
 * lrg_burn_state_init:
 * @self: (out caller-allocates): a state
 * @lit: whether it burns from the start, with all of it
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_burn_state_init (LrgBurnState *self,
                          gboolean      lit);

/**
 * lrg_burn_light:
 * @self: a state
 *
 * Holds a flame to it.  What is burnt out does not take it.
 *
 * Returns: whether it burns now
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_burn_light (LrgBurnState *self);

/**
 * lrg_burn_want:
 * @self: a state
 * @spec: the thing
 * @flux: W/m2 that shine on it, besides that of its own flames
 *
 * Returns: W that its gas would give in fresh air
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_burn_want (const LrgBurnState *self,
                       const LrgBurnSpec  *spec,
                       gdouble             flux);

/**
 * lrg_burn_step:
 * @self: a state
 * @spec: the thing
 * @flux: W/m2 that shine on it, besides that of its own flames
 * @air: how much of its gas there is oxygen for, 0 to 1
 * @dt: s
 *
 * One step: it gets warm, catches fire, grows, burns down, starves without air and flares up again
 * when that comes back.
 *
 * Returns: whether its phase changed
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_burn_step (LrgBurnState      *self,
                        const LrgBurnSpec *spec,
                        gdouble            flux,
                        gdouble            air,
                        gdouble            dt);

/**
 * lrg_burn_get_flux:
 * @watts: heat that a fire gives
 * @distance: m to it
 *
 * What a fire shines on something: a third of its heat, evenly on all sides (the point source
 * of the SFPE Handbook).  Near by, where it is no point, 60 kW/m2, which is what is measured
 * within flames of that size.
 *
 * Returns: W/m2
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_burn_get_flux (gdouble watts,
                           gdouble distance);

/**
 * lrg_burn_get_layer_flux:
 * @kelvin: how hot the smoke under a ceiling is
 * @depth: m that it reaches down
 * @soot: kg of soot in each m3 of it
 *
 * What hot smoke shines down on a room.  At 20 kW/m2 all that can burn there does, one after the
 * other in a minute: the flashover.
 *
 * Returns: W/m2
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_burn_get_layer_flux (gdouble kelvin,
                                 gdouble depth,
                                 gdouble soot);

/**
 * lrg_burn_get_layer_share:
 * @depth: m of smoke
 * @soot: kg of soot in each m3 of it
 *
 * Returns: how much of the heat that shines on smoke gets through it, 0 to 1
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_burn_get_layer_share (gdouble depth,
                                  gdouble soot);

G_END_DECLS
