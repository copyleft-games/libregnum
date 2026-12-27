/* lrg-outdoors.h - what it is like at a place, at this hour
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One question for temperature, wind, rain, sunlight and shelter.  It joins the clock, a
 * climate, a map of the weather and the walls of a level, which know nothing of each
 * other.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../substance/lrg-climate.h"
#include "../weather/lrg-weather-field.h"
#include "lrg-world-clock.h"

G_BEGIN_DECLS

typedef struct _LrgConditions LrgConditions;

/**
 * LrgConditions:
 * @temperature: of the air, in kelvin
 * @humidity: of the air, 0 to 1
 * @wind: the wind there, m/s along x, y and z
 * @rain: that falls on it, m/s of water; 2.8e-7 is a millimetre an hour
 * @sun: sunlight on level ground, W/m2; 1000 is a clear noon in summer
 * @clouds: share of the sky that they cover, 0 to 1
 * @cover: how much of the rain and the sun something above keeps off, 0 to 1
 * @indoors: how much it is shut in by walls and a roof, 0 to 1
 * @water: share of a body that is under water, 0 to 1; whoever knows of water sets it
 *
 * What it is like at one place at one moment.
 *
 * Since: 0.43
 */
struct _LrgConditions
{
	gdouble temperature;
	gdouble humidity;
	gdouble wind[3];
	gdouble rain;
	gdouble sun;
	gdouble clouds;
	gdouble cover;
	gdouble indoors;
	gdouble water;
};

LRG_AVAILABLE_IN_ALL
GType lrg_conditions_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CONDITIONS (lrg_conditions_get_type ())

/**
 * lrg_conditions_init:
 * @self: (out caller-allocates): what to fill
 *
 * A dry, windless place at 10 °C and 75 % humidity, in the dark.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_conditions_init (LrgConditions *self);

/**
 * lrg_conditions_copy:
 * @self: (nullable): an #LrgConditions
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_conditions_free()
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgConditions * lrg_conditions_copy (const LrgConditions *self);

/**
 * lrg_conditions_free:
 * @self: (transfer full) (nullable): an #LrgConditions
 *
 * Frees a copy.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_conditions_free (LrgConditions *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgConditions, lrg_conditions_free)

/**
 * LrgLookFunc:
 * @from: (array fixed-size=3): a place
 * @way: (array fixed-size=3): a direction, 1 long
 * @far: how far to look, m
 * @user_data: the data given to lrg_outdoors_set_look()
 *
 * Whether something solid is in the way.  It must say the same for the same place while
 * nothing there has changed.
 *
 * Returns: how far away it is, or @far or more when there is nothing
 *
 * Since: 0.43
 */
typedef gdouble (*LrgLookFunc) (const gdouble *from,
                                const gdouble *way,
                                gdouble        far,
                                gpointer       user_data);

#define LRG_TYPE_OUTDOORS (lrg_outdoors_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOutdoors, lrg_outdoors, LRG, OUTDOORS, GObject)

/**
 * lrg_outdoors_new:
 * @clock: the time
 *
 * The country, without wind and clouds and without anything that gives shelter.
 *
 * It works out the same on every machine, and has no state of its own: the clock and the
 * weather have it.
 *
 * Returns: (transfer full): a new #LrgOutdoors
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgOutdoors * lrg_outdoors_new (LrgWorldClock *clock);

/**
 * lrg_outdoors_get_clock:
 * @self: an #LrgOutdoors
 *
 * Returns: (transfer none): the time that it goes by
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgWorldClock * lrg_outdoors_get_clock (LrgOutdoors *self);

/**
 * lrg_outdoors_set_climate:
 * @self: an #LrgOutdoors
 * @climate: (nullable): how warm, humid and sunny it is over a year; %NULL for that of
 *   the country
 *
 * Its rain is not used: clouds bring it, see lrg_outdoors_set_weather().
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_set_climate (LrgOutdoors *self,
                               LrgClimate  *climate);

/**
 * lrg_outdoors_get_climate:
 * @self: an #LrgOutdoors
 *
 * Returns: (transfer none): the climate
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgClimate * lrg_outdoors_get_climate (LrgOutdoors *self);

/**
 * lrg_outdoors_set_weather:
 * @self: an #LrgOutdoors
 * @weather: (nullable): clouds and storms that move over the land, or %NULL for a clear sky
 * @x: where its first cell begins, along x
 * @z: the same along z; its rows go along z
 * @cell: size of a cell, m, more than 0
 *
 * Moisture of a cell covers the sky; a storm brings rain and gusts.  Whoever owns the
 * weather moves it on.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_set_weather (LrgOutdoors     *self,
                               LrgWeatherField *weather,
                               gdouble          x,
                               gdouble          z,
                               gdouble          cell);

/**
 * lrg_outdoors_get_weather:
 * @self: an #LrgOutdoors
 *
 * Returns: (transfer none) (nullable): the weather
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgWeatherField * lrg_outdoors_get_weather (LrgOutdoors *self);

/**
 * lrg_outdoors_set_wind:
 * @self: an #LrgOutdoors
 * @x: m/s along x, 10 m above open ground
 * @z: along z
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_set_wind (LrgOutdoors *self,
                            gdouble      x,
                            gdouble      z);

/**
 * lrg_outdoors_get_wind:
 * @self: an #LrgOutdoors
 * @out_x: (out) (optional): m/s along x
 * @out_z: (out) (optional): m/s along z
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_get_wind (LrgOutdoors *self,
                            gdouble     *out_x,
                            gdouble     *out_z);

/**
 * lrg_outdoors_set_heaviest_rain:
 * @self: an #LrgOutdoors
 * @rain: what the worst storm brings, m/s; 1.4e-5, 50 mm an hour, unless set
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_set_heaviest_rain (LrgOutdoors *self,
                                     gdouble      rain);

/**
 * lrg_outdoors_get_heaviest_rain:
 * @self: an #LrgOutdoors
 *
 * Returns: what the worst storm brings, m/s
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_outdoors_get_heaviest_rain (LrgOutdoors *self);

/**
 * lrg_outdoors_set_look:
 * @self: an #LrgOutdoors
 * @look: (nullable) (scope notified) (closure user_data) (destroy destroy): finds what
 *   is in the way, or %NULL for open land
 * @user_data: data for @look
 * @destroy: (nullable): frees @user_data
 *
 * Tells it of walls, roofs and hills.  lrg_outdoors_sample() asks up to twelve times.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_set_look (LrgOutdoors    *self,
                            LrgLookFunc     look,
                            gpointer        user_data,
                            GDestroyNotify  destroy);

/**
 * lrg_outdoors_sample_wind:
 * @self: an #LrgOutdoors
 * @point: (array fixed-size=3): where
 * @above: how high that is over the ground, m
 * @out: (out caller-allocates) (array fixed-size=3): the wind there, m/s
 *
 * The wind over open land, as if there were no walls: what lrg_outdoors_sample() has
 * without shelter, and much quicker.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_sample_wind (LrgOutdoors   *self,
                               const gdouble *point,
                               gdouble        above,
                               gdouble       *out);

/**
 * lrg_outdoors_sample:
 * @self: an #LrgOutdoors
 * @point: (array fixed-size=3): where
 * @above: how high that is over the ground, m
 * @out: (out caller-allocates): what it is like there now
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_outdoors_sample (LrgOutdoors   *self,
                          const gdouble *point,
                          gdouble        above,
                          LrgConditions *out);

G_END_DECLS
