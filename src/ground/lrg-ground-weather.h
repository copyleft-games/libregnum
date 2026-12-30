/* lrg-ground-weather.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Weather on ground that gives: rain makes mud, water stands in ruts, snow falls and melts,
 * frost makes it hard.  Off, and at no cost, until lrg_ground_weather_step() is called.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "lrg-ground.h"
#include "../substance/lrg-climate.h"

G_BEGIN_DECLS

typedef struct _LrgGroundWeather LrgGroundWeather;

/**
 * LrgGroundWeather:
 * @temperature: of the air, in kelvin
 * @humidity: of the air, 0 to 1
 * @rain: m/s; 10 mm in an hour are 2.8e-6
 * @snowfall: m/s of the water in it; it lies ten times as high
 * @sun: all sunlight on the ground, W/m2
 * @wind: m/s, two metres up
 *
 * The weather at one moment.
 *
 * Since: 0.47
 */
struct _LrgGroundWeather
{
	gdouble temperature;
	gdouble humidity;
	gdouble rain;
	gdouble snowfall;
	gdouble sun;
	gdouble wind;
};

/**
 * lrg_ground_weather_init:
 * @weather: (out caller-allocates): what to fill
 *
 * A dull day: 10 °C, 75 % humidity, 2 m/s of wind, neither rain nor sun.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_weather_init (LrgGroundWeather *weather);

/**
 * lrg_ground_weather_init_from_surroundings:
 * @weather: (out caller-allocates): what to fill
 * @surroundings: what a climate says, from lrg_climate_sample()
 * @wind: m/s, which surroundings do not know
 *
 * Its rain falls as snow at 0 °C and below, as rain from 2 °C on, and as both between.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_weather_init_from_surroundings (LrgGroundWeather      *weather,
                                                const LrgSurroundings *surroundings,
                                                gdouble                wind);

/**
 * lrg_ground_weather_check:
 * @weather: a weather
 * @error: return location for an error
 *
 * Returns: whether there can be such weather
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_weather_check (const LrgGroundWeather  *weather,
                                   GError                 **error);

typedef struct _LrgGroundWetting LrgGroundWetting;

/**
 * LrgGroundWetting:
 * @natural: m3 of water in a m3 of it by nature: there its #LrgGroundSoil holds
 * @least: the same when sun and wind have taken all that they can
 * @keeps: the same when nothing more runs out of it (field capacity)
 * @pores: the same when it is full
 * @soaks: m/s of water that it takes in when it is wet
 * @sucks: m of water that its pores draw with (Green and Ampt): dry ground takes in more
 * @drains: m/s that run out below when it is full
 * @heaves: 0 to 1, how near to full of water ground is that has thawed above ground that is
 *   still frozen
 * @dry: how strong it is at @least; its densities are not used
 * @wet: how strong it is at @pores; its densities are not used
 *
 * What water does to a soil.
 *
 * Since: 0.47
 */
struct _LrgGroundWetting
{
	gdouble       natural;
	gdouble       least;
	gdouble       keeps;
	gdouble       pores;
	gdouble       soaks;
	gdouble       sucks;
	gdouble       drains;
	gdouble       heaves;
	LrgGroundSoil dry;
	LrgGroundSoil wet;
};

/**
 * lrg_ground_wetting_init:
 * @wetting: (out caller-allocates): what to fill
 * @kind: a soil; snow has none and gets that of sand
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_wetting_init (LrgGroundWetting  *wetting,
                              LrgGroundSoilKind  kind);

/**
 * lrg_ground_wetting_check:
 * @wetting: a wetting
 * @error: return location for an error
 *
 * Returns: whether there can be such a one
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_wetting_check (const LrgGroundWetting  *wetting,
                                   GError                 **error);

/**
 * lrg_ground_set_wetting:
 * @self: an #LrgGround
 * @soil: which
 * @wetting: (nullable): what water does to it; %NULL: nothing, it runs off
 * @error: return location for an error
 *
 * To be said before the weather begins, as soils are.
 *
 * Returns: %FALSE when there is no such soil, when it cannot be, or when there is weather
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_set_wetting (LrgGround               *self,
                                 guint                    soil,
                                 const LrgGroundWetting  *wetting,
                                 GError                 **error);

/**
 * lrg_ground_set_snow:
 * @self: an #LrgGround
 * @soil: which one falls as snow and melts; %G_MAXUINT: none, snow falls as rain
 * @error: return location for an error
 *
 * To be said before the weather begins.
 *
 * Returns: %FALSE when there is no such soil, or when there is weather
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_set_snow (LrgGround  *self,
                              guint       soil,
                              GError    **error);

/**
 * lrg_ground_weather_step:
 * @self: an #LrgGround
 * @weather: what it is like
 * @seconds: how long; 0: only what is still to do
 *
 * Lets weather work on the ground.  The first call switches it on.  A place gets its share
 * once in two seconds at most, and four tiles in one call, or what
 * lrg_ground_set_weather_budget() allows; what waits loses nothing.
 *
 * Returns: whether tiles still wait for theirs
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_weather_step (LrgGround              *self,
                                  const LrgGroundWeather *weather,
                                  gdouble                 seconds);

/**
 * lrg_ground_set_weather_budget:
 * @self: an #LrgGround
 * @columns: that are worked out in one call, about; 0, as it is from the start: four whole tiles
 *
 * Spreads the work of weather over many short calls, for who must not have a long one.  A
 * tile's turn then goes on over several calls, and water that stands on many places runs
 * slower.  Some hundreds are a tenth of a millisecond.  A setting: it is not saved.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_set_weather_budget (LrgGround *self,
                                    guint      columns);

/**
 * lrg_ground_get_weather_budget:
 * @self: an #LrgGround
 *
 * Returns: how many columns are worked out in one call, or 0
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_get_weather_budget (LrgGround *self);

/**
 * lrg_ground_has_weather:
 * @self: an #LrgGround
 *
 * Returns: whether there is weather
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_has_weather (LrgGround *self);

/**
 * lrg_ground_stop_weather:
 * @self: an #LrgGround
 *
 * Switches it off.  Water is gone, soils are as strong as by nature.  Snow that fell stays
 * on tiles that were touched, and is gone elsewhere.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_stop_weather (LrgGround *self);

typedef struct _LrgGroundDamp LrgGroundDamp;

/**
 * LrgGroundDamp:
 * @water: m of water that stand above the ground
 * @ice: m of ice on it
 * @wetness: 0 to 1: how full of water the ground is
 * @soaked: m of water in the ground, frozen or not
 * @snow: m of snow
 * @frost: m that frost has gone down into the ground
 * @thawed: m of that which have thawed again, from above
 * @frozen: 0 to 1: how hard its surface is frozen
 *
 * What weather has made of a place.
 *
 * Since: 0.47
 */
struct _LrgGroundDamp
{
	gdouble water;
	gdouble ice;
	gdouble wetness;
	gdouble soaked;
	gdouble snow;
	gdouble frost;
	gdouble thawed;
	gdouble frozen;
};

/**
 * lrg_ground_get_damp:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 * @out: (out caller-allocates): how it is at the nearest column
 *
 * Returns: whether there is weather; without it all of @out is 0
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_get_damp (LrgGround     *self,
                              gdouble        x,
                              gdouble        z,
                              LrgGroundDamp *out);

/**
 * lrg_ground_get_water:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 *
 * Returns: m of water that stand there above the ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_get_water (LrgGround *self,
                              gdouble    x,
                              gdouble    z);

typedef struct _LrgGroundWaterLedger LrgGroundWaterLedger;

/**
 * LrgGroundWaterLedger:
 * @natural: kg that were in tiles when they were made
 * @rained: kg that fell as rain
 * @melted: kg that were snow
 * @frozen: kg that became snow
 * @dried: kg that sun and wind took
 * @drained: kg that ran out below
 * @ran: kg that ran off over the edge of what was touched
 * @taken: kg that went with ground that was made as by nature
 * @present: kg that are there now
 *
 * The books of the water in all tiles that were touched: @natural + @rained + @melted is
 * @present + @frozen + @dried + @drained + @ran + @taken, to the microgram.
 *
 * Since: 0.47
 */
struct _LrgGroundWaterLedger
{
	gdouble natural;
	gdouble rained;
	gdouble melted;
	gdouble frozen;
	gdouble dried;
	gdouble drained;
	gdouble ran;
	gdouble taken;
	gdouble present;
};

/**
 * lrg_ground_get_water_ledger:
 * @self: an #LrgGround
 * @out: (out caller-allocates): the books
 *
 * Returns: whether there is weather
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_get_water_ledger (LrgGround            *self,
                                      LrgGroundWaterLedger *out);

/**
 * lrg_ground_water_balances:
 * @self: an #LrgGround
 *
 * Counts every column.
 *
 * Returns: whether the books of the water are right, to the microgram; also when there is
 *   no weather
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_water_balances (LrgGround *self);

/**
 * lrg_ground_get_weather_revision:
 * @self: an #LrgGround
 * @tile: which, as for lrg_ground_get_tile(); -1: ground that nothing touched
 *
 * Returns: another number whenever water, snow, wetness or frost there look another way; 0
 *   without weather or without such a tile
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_get_weather_revision (LrgGround *self,
                                       gint       tile);

/**
 * lrg_ground_get_weather_work:
 * @self: an #LrgGround
 *
 * Returns: how many columns weather has worked out since it began
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_ground_get_weather_work (LrgGround *self);

G_END_DECLS
