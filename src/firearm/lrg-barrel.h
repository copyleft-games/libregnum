/* lrg-barrel.h - what firing does to a gun: heat, dirt and wear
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
#include "lrg-action.h"

G_BEGIN_DECLS

#define LRG_BARREL_LAYERS (6)

typedef struct _LrgBarrelSpec LrgBarrelSpec;

/**
 * LrgBarrelSpec:
 * @length: m
 * @bore: m, inside
 * @width: m, outside, in the mean
 * @twist: m of it that turn a bullet once, over 0 to the right
 * @spread: radians, half of the shots of a cold, clean barrel are within that of the middle
 * @free: how little of the heat bends it: 1 for one that hangs free, 0 for a thin one that
 *   is held by its stock
 *
 * A barrel of steel.
 *
 * Since: 0.52
 */
struct _LrgBarrelSpec
{
	gdouble length;
	gdouble bore;
	gdouble width;
	gdouble twist;
	gdouble spread;
	gdouble free;
};

typedef struct _LrgBarrelAir LrgBarrelAir;

/**
 * LrgBarrelAir:
 * @kelvin: K of the air, or the water
 * @wind: m/s that blow over it
 * @water: 0 to 1 of it that is under water, or streamed over
 *
 * What cools it.
 *
 * Since: 0.52
 */
struct _LrgBarrelAir
{
	gdouble kelvin;
	gdouble wind;
	gdouble water;
};

typedef struct _LrgBarrelHeat LrgBarrelHeat;

/**
 * LrgBarrelHeat:
 * @kelvin: (array fixed-size=6): K of each layer, from the bore outwards
 * @worn: 0 for a new bore, 1 for one that is shot out
 *
 * How hot it is.  A plain value: copy it, save it.
 *
 * Since: 0.52
 */
struct _LrgBarrelHeat
{
	gdouble kelvin[LRG_BARREL_LAYERS];
	gdouble worn;
};

/**
 * lrg_barrel_heat_init:
 * @self: (out caller-allocates): as warm as the air, and new
 * @kelvin: K
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_barrel_heat_init (LrgBarrelHeat *self,
                           gdouble        kelvin);

/**
 * lrg_barrel_heat_fire:
 * @self: how hot it is
 * @spec: the barrel
 * @shot: a shot through it
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_barrel_heat_fire (LrgBarrelHeat         *self,
                           const LrgBarrelSpec   *spec,
                           const LrgInteriorShot *shot);

/**
 * lrg_barrel_heat_step:
 * @self: how hot it is
 * @spec: the barrel
 * @air: what cools it
 * @seconds: how long
 *
 * Heat goes outwards through the steel, and away by air, by rays and by water.
 *
 * Returns: W that go into the air: what makes it shimmer
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_barrel_heat_step (LrgBarrelHeat       *self,
                              const LrgBarrelSpec *spec,
                              const LrgBarrelAir  *air,
                              gdouble              seconds);

/**
 * lrg_barrel_heat_get_spread:
 * @self: how hot it is
 * @spec: the barrel
 *
 * Returns: radians, as @spread: it opens as it gets hot and as it wears
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_barrel_heat_get_spread (const LrgBarrelHeat *self,
                                    const LrgBarrelSpec *spec);

/**
 * lrg_barrel_heat_get_bend:
 * @self: how hot it is
 * @spec: the barrel
 *
 * Returns: radians that it shoots higher than when it is cold
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_barrel_heat_get_bend (const LrgBarrelHeat *self,
                                  const LrgBarrelSpec *spec);

/**
 * lrg_barrel_heat_get_cook_off:
 * @self: how hot it is
 *
 * Returns: s until a cartridge that lies in the chamber goes off by itself; infinite below
 *   about 150 °C
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_barrel_heat_get_cook_off (const LrgBarrelHeat *self);

typedef struct _LrgFirearmDirt LrgFirearmDirt;

/**
 * LrgFirearmDirt:
 * @carbon: kg of soot in the action
 * @copper: kg of jackets in the bore
 * @sand: kg of sand and dust in the action
 * @mud: kg of mud in it
 * @water: kg of water in it
 * @oil: 0 for dry, 1 for freshly oiled
 *
 * How dirty a gun is.  All zero but @oil is a clean one.
 *
 * Since: 0.52
 */
struct _LrgFirearmDirt
{
	gdouble carbon;
	gdouble copper;
	gdouble sand;
	gdouble mud;
	gdouble water;
	gdouble oil;
};

/**
 * lrg_firearm_dirt_init:
 * @self: (out caller-allocates): clean and oiled
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_dirt_init (LrgFirearmDirt *self);

/**
 * lrg_firearm_dirt_fire:
 * @self: how dirty it is
 * @action: its parts
 * @cartridge: what was fired
 * @shot: how
 *
 * Soot, copper, and some oil that burns away.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_dirt_fire (LrgFirearmDirt         *self,
                            const LrgActionSpec    *action,
                            const LrgCartridgeSpec *cartridge,
                            const LrgInteriorShot  *shot);

/**
 * lrg_firearm_dirt_clean:
 * @self: how dirty it is
 * @share: 0 to 1 of it that is taken out: a wipe has some 0.3, taken apart 0.95
 * @oil: whether it is oiled again
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_dirt_clean (LrgFirearmDirt *self,
                             gdouble         share,
                             gboolean        oil);

/**
 * lrg_firearm_dirt_step:
 * @self: how dirty it is
 * @kelvin: K of the gun
 * @seconds: how long
 *
 * Water dries, mud with it.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_dirt_step (LrgFirearmDirt *self,
                            gdouble         kelvin,
                            gdouble         seconds);

/**
 * lrg_firearm_dirt_get_state:
 * @self: how dirty it is
 * @heat: (nullable): how hot its barrel is
 * @action: its parts
 * @cartridge: what it fires
 * @state: (inout): what the action feels; wear that stands in it stays
 *
 * What dirt and heat do to the moving parts.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_dirt_get_state (const LrgFirearmDirt   *self,
                                 const LrgBarrelHeat    *heat,
                                 const LrgActionSpec    *action,
                                 const LrgCartridgeSpec *cartridge,
                                 LrgActionState         *state);

G_END_DECLS
