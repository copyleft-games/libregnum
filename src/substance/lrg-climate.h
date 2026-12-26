/* lrg-climate.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurroundings: what is around a thing at some moment, as far as it makes
 * things age.  LrgClimate: the surroundings of a place through the day and the
 * year, or as a game's own weather has them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_YEAR:
 *
 * Seconds of a year of 365.25 days.
 *
 * Since: 0.38
 */
#define LRG_YEAR (31557600.0)

typedef struct _LrgSurroundings LrgSurroundings;

/**
 * LrgSurroundings:
 * @temperature: in kelvin
 * @humidity: of the air, 0 to 1
 * @rain: that hits the thing, m/s
 * @acidity: pH of that rain, 5.6 when it is clean
 * @salt: chloride that settles on it, mg/(m2 day), as ISO 9225 measures it: 3
 *   inland, 300 at the shore, 1500 in the spray
 * @sulphur: sulphur dioxide that settles on it, in the same unit: 5 in the
 *   country, 80 in a town with heavy industry
 * @sun: all sunlight on it, W/m2
 * @oxygen: by that of fresh air or of water in touch with it, 0 to 1
 * @immersion: share of the time it is under water, 0 to 1
 * @salinity: of that water, kg/kg; 0.035 in the sea
 * @flow: speed of that water, m/s
 * @wetness: kg of water by kg of dry material in the thing; %NAN: as air and
 *   rain make it
 * @thaws: how often it freezes and thaws, 1/s
 *
 * What makes a thing age, at one moment.
 *
 * Since: 0.38
 */
struct _LrgSurroundings
{
	gdouble temperature;
	gdouble humidity;
	gdouble rain;
	gdouble acidity;
	gdouble salt;
	gdouble sulphur;
	gdouble sun;
	gdouble oxygen;
	gdouble immersion;
	gdouble salinity;
	gdouble flow;
	gdouble wetness;
	gdouble thaws;
};

LRG_AVAILABLE_IN_ALL
GType lrg_surroundings_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SURROUNDINGS (lrg_surroundings_get_type ())

/**
 * lrg_surroundings_init:
 * @self: (out caller-allocates): what to fill
 *
 * The reference surroundings, those that "corrosion-rate" is for: outdoors in
 * the country far from the sea, 10 °C, 75 % humidity, 5 mg/(m2 day) of sulphur
 * dioxide and 3 of chloride, without rain, sun and frost.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surroundings_init (LrgSurroundings *self);

/**
 * lrg_surroundings_copy:
 * @self: (nullable): an #LrgSurroundings
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_surroundings_free()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSurroundings * lrg_surroundings_copy (const LrgSurroundings *self);

/**
 * lrg_surroundings_free:
 * @self: (transfer full) (nullable): an #LrgSurroundings
 *
 * Frees a copy.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surroundings_free (LrgSurroundings *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSurroundings, lrg_surroundings_free)

/**
 * lrg_surroundings_get_wood_wetness:
 * @self: an #LrgSurroundings
 *
 * The water in wood, cloth or paper there: what it takes from the air (Simpson
 * and Hailwood-Horrobin, FPL Wood Handbook, equation 4-5), and up to the 0.30 at
 * which its cells are full where rain or water reaches it.
 *
 * Returns: @wetness when that is known, else kg/kg
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surroundings_get_wood_wetness (const LrgSurroundings *self);

/**
 * LrgClimateFunc:
 * @time: seconds since the first of January of the year 0 of the game
 * @surroundings: what the climate has for that moment, to be changed
 * @user_data: the data given to lrg_climate_set_func()
 *
 * A game's own weather.  It must say the same for the same time.
 *
 * Since: 0.38
 */
typedef void (*LrgClimateFunc) (gdouble          time,
                                LrgSurroundings *surroundings,
                                gpointer         user_data);

#define LRG_TYPE_CLIMATE (lrg_climate_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgClimate, lrg_climate, LRG, CLIMATE, GObject)

/**
 * lrg_climate_new:
 * @name: (nullable): "country", "town", "industry", "sea" (a shore, with spray),
 *   "splash" (where waves wet it), "under-sea", "under-water" (a lake), "sea-floor"
 *   (without oxygen), "indoors", "cellar", "desert", "jungle" or "arctic"; %NULL
 *   is "country"
 *
 * Returns: (transfer full) (nullable): a new #LrgClimate, %NULL for a name that
 *   is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgClimate * lrg_climate_new (const gchar *name);

/**
 * lrg_climate_list_names:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names
 *   lrg_climate_new() knows
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_climate_list_names (void);

/**
 * lrg_climate_set_temperature:
 * @self: an #LrgClimate
 * @mean: of the year, in kelvin
 * @season: how much warmer July is than that; below 0 in the south
 * @day: how much warmer the afternoon is than the mean of its day
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_climate_set_temperature (LrgClimate *self,
                                  gdouble     mean,
                                  gdouble     season,
                                  gdouble     day);

/**
 * lrg_climate_set_mean:
 * @self: an #LrgClimate
 * @mean: rain, salt, sun and all the others as they are in the mean of a year;
 *   its temperature is that of the year too, and its thaws are worked out when
 *   they are 0
 * @humid_night: how much more humid the night is than the day, 0 to 1
 *
 * Sets everything but the swing of the temperature.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_climate_set_mean (LrgClimate            *self,
                           const LrgSurroundings *mean,
                           gdouble                humid_night);

/**
 * lrg_climate_get_mean:
 * @self: an #LrgClimate
 * @out: (out caller-allocates): the mean of a year
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_climate_get_mean (LrgClimate      *self,
                           LrgSurroundings *out);

/**
 * lrg_climate_set_func:
 * @self: an #LrgClimate
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): the
 *   weather, or %NULL for none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Lets a game's weather have its say.  It is asked forty times for a month.  Of more than
 * two thousand years at once it is not asked for all: a year now and then stands for up to
 * a hundredth of the time that is left.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_climate_set_func (LrgClimate     *self,
                           LrgClimateFunc  func,
                           gpointer        user_data,
                           GDestroyNotify  destroy);

/**
 * lrg_climate_sample:
 * @self: an #LrgClimate
 * @time: seconds since the first of January of the year 0
 * @out: (out caller-allocates): what it is like there then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_climate_sample (LrgClimate      *self,
                         gdouble          time,
                         LrgSurroundings *out);

G_END_DECLS
