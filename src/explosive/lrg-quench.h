/* lrg-quench.h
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

G_BEGIN_DECLS

/**
 * LrgQuenchAgent:
 * @LRG_QUENCH_AGENT_WATER_JET: water in one piece: it reaches far, cools what glows and splashes
 *   what is liquid
 * @LRG_QUENCH_AGENT_WATER_SPRAY: water in drops: most of it turns to steam
 * @LRG_QUENCH_AGENT_POWDER: ABC powder: stops the flames, and glazes what glows if there is
 *   enough of it
 * @LRG_QUENCH_AGENT_CO2: carbon dioxide: stops the flames and leaves nothing behind
 * @LRG_QUENCH_AGENT_FOAM: foam that spreads over liquids and keeps the air from them
 * @LRG_QUENCH_AGENT_SAND: sand, by the shovel
 * @LRG_QUENCH_AGENT_BLANKET: a blanket or a lid: lrg_quench_cover()
 *
 * What a fire is fought with.
 *
 * Since: 0.55
 */
typedef enum
{
	LRG_QUENCH_AGENT_WATER_JET,
	LRG_QUENCH_AGENT_WATER_SPRAY,
	LRG_QUENCH_AGENT_POWDER,
	LRG_QUENCH_AGENT_CO2,
	LRG_QUENCH_AGENT_FOAM,
	LRG_QUENCH_AGENT_SAND,
	LRG_QUENCH_AGENT_BLANKET
} LrgQuenchAgent;

/**
 * LRG_QUENCH_N_AGENTS:
 *
 * How many #LrgQuenchAgent there are.
 *
 * Since: 0.55
 */
#define LRG_QUENCH_N_AGENTS 7

LRG_AVAILABLE_IN_ALL
GType lrg_quench_agent_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_QUENCH_AGENT (lrg_quench_agent_get_type ())

/**
 * LrgQuenchFuel:
 * @LRG_QUENCH_FUEL_AUTO: by what burns; lrg_quench_fire_init() takes it for solids
 * @LRG_QUENCH_FUEL_SOLIDS: wood, cloth, rubber: it leaves embers (class A)
 * @LRG_QUENCH_FUEL_LIQUID: petrol, spirit: gives off gas that burns when it is cold, too (class B)
 * @LRG_QUENCH_FUEL_OIL: diesel, heating oil: burns only while it is hot (class B)
 * @LRG_QUENCH_FUEL_FAT: fat in a pan: so hot that it lights by itself (class F)
 * @LRG_QUENCH_FUEL_GAS: gas that streams out (class C)
 * @LRG_QUENCH_FUEL_METAL: magnesium and the like, which burn in water and in carbon dioxide, too
 *   (class D)
 *
 * What burns, as far as it matters to who fights it.
 *
 * Since: 0.55
 */
typedef enum
{
	LRG_QUENCH_FUEL_AUTO,
	LRG_QUENCH_FUEL_SOLIDS,
	LRG_QUENCH_FUEL_LIQUID,
	LRG_QUENCH_FUEL_OIL,
	LRG_QUENCH_FUEL_FAT,
	LRG_QUENCH_FUEL_GAS,
	LRG_QUENCH_FUEL_METAL
} LrgQuenchFuel;

LRG_AVAILABLE_IN_ALL
GType lrg_quench_fuel_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_QUENCH_FUEL (lrg_quench_fuel_get_type ())

/**
 * LrgQuenchEvent:
 * @LRG_QUENCH_EVENT_NONE: nothing new
 * @LRG_QUENCH_EVENT_DOWN: the last flame went out
 * @LRG_QUENCH_EVENT_AGAIN: it burns again
 * @LRG_QUENCH_EVENT_FLARES: what is thrown on it makes it worse
 *
 * What a step of lrg_quench_step() brought.
 *
 * Since: 0.55
 */
typedef enum
{
	LRG_QUENCH_EVENT_NONE,
	LRG_QUENCH_EVENT_DOWN,
	LRG_QUENCH_EVENT_AGAIN,
	LRG_QUENCH_EVENT_FLARES
} LrgQuenchEvent;

LRG_AVAILABLE_IN_ALL
GType lrg_quench_event_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_QUENCH_EVENT (lrg_quench_event_get_type ())

/**
 * LrgQuenchFire:
 * @fuel: what burns
 * @watts: W that it gives when nobody fights it
 * @area: m2 that burn: of solids all their faces, of liquids the top
 * @flux: W/m2 that other fires shine on it
 * @hottest: K, of what is solid beside it; 0 for nothing hot
 * @lights: K at which its gas lights by itself
 *
 * A fire that somebody fights.
 *
 * Since: 0.55
 */
typedef struct
{
	LrgQuenchFuel fuel;
	gdouble       watts;
	gdouble       area;
	gdouble       flux;
	gdouble       hottest;
	gdouble       lights;
} LrgQuenchFire;

/**
 * LrgQuenchState:
 * @gets: (array fixed-size=7): kg of each #LrgQuenchAgent that came since the last step
 * @cool: how far its fuel is cooled, 0 to 1: at 1 it gives no gas that burns
 * @gas: how thick powder and carbon dioxide are in the flames, 1 and more: none is left
 * @foam: share of it that is under foam, 0 to 1
 * @cover: share of it that is under sand, glaze or a blanket, 0 to 1
 * @hot: K, of fat over what it lights at by itself
 * @splash: how much more it burns by what is thrown about, as a share of its own heat
 * @back: how far flames are back, 0 to 1
 * @waits: s since the last flame
 * @down: whether there are no flames
 * @dead: whether none can come back by themselves: it stays so until lrg_quench_state_init()
 * @wild: whether it flares up
 * @event: what the last step brought
 *
 * How far somebody has come with a fire.  All that is needed to go on from it.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble        gets[LRG_QUENCH_N_AGENTS];
	gdouble        cool;
	gdouble        gas;
	gdouble        foam;
	gdouble        cover;
	gdouble        hot;
	gdouble        splash;
	gdouble        back;
	gdouble        waits;
	gboolean       down;
	gboolean       dead;
	gboolean       wild;
	LrgQuenchEvent event;
} LrgQuenchState;

/**
 * LrgQuenching:
 * @flames: heat that it gives, as a share of what it gives when nobody fights it: 0 for no
 *   flames, over 1 where it flares up
 * @taken: W that water takes from it
 * @steam: kg/s
 * @spilt: kg/s of burning liquid that are thrown out and come down beside it
 *
 * What a fire does in one step while it is fought.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble flames;
	gdouble taken;
	gdouble steam;
	gdouble spilt;
} LrgQuenching;

/**
 * lrg_quench_fire_init:
 * @self: (out caller-allocates): the fire
 * @fuel: what burns
 * @watts: W
 * @width: m
 *
 * One with nothing hot beside it.  The faces of solids are reckoned from their heat, 120 kW for
 * each m2, for a pile has many times more of them than one sees; those of all else from the width.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_quench_fire_init (LrgQuenchFire *self,
                           LrgQuenchFuel  fuel,
                           gdouble        watts,
                           gdouble        width);

/**
 * lrg_quench_get_critical:
 * @fire: the fire
 * @agent: with what
 *
 * With less than that it never goes out, however long it takes.  With twice as much it is
 * quick.
 *
 * Returns: kg/s that have to reach it, 0 for sand and blankets, where only the amount counts,
 *   and %INFINITY where this agent does not put it out
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_quench_get_critical (const LrgQuenchFire *fire,
                                 LrgQuenchAgent       agent);

/**
 * lrg_quench_state_init:
 * @self: (out caller-allocates): the state
 *
 * That of a fire which nobody has touched.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_quench_state_init (LrgQuenchState *self);

/**
 * lrg_quench_give:
 * @self: a state
 * @agent: what
 * @kg: how much of it reaches the fire until the next step
 *
 * Several may do so at once.  Of a blanket there is no weight: lrg_quench_cover().
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_quench_give (LrgQuenchState *self,
                      LrgQuenchAgent  agent,
                      gdouble         kg);

/**
 * lrg_quench_cover:
 * @self: a state
 * @share: how much of it is covered, 0 to 1
 *
 * Lays a blanket or a lid on it, or takes it away, and with it all that lay there.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_quench_cover (LrgQuenchState *self,
                       gdouble         share);

/**
 * lrg_quench_step:
 * @self: a state
 * @fire: the fire
 * @dt: s
 * @out: (out caller-allocates): what it does
 *
 * One step of the fight, with all that lrg_quench_give() brought.
 *
 * Returns: whether there are no flames; #LrgQuenchState.dead tells whether it stays so
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_quench_step (LrgQuenchState      *self,
                          const LrgQuenchFire *fire,
                          gdouble              dt,
                          LrgQuenching        *out);

G_END_DECLS
