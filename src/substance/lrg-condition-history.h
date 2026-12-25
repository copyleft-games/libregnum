/* lrg-condition-history.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgConditionHistory: what the weather of a place, or the air of a room, has
 * been like: the last hours finely, long ago in few pieces.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-gas.h"
#include "lrg-condition-kinds.h"

G_BEGIN_DECLS

typedef struct _LrgConditionWeather LrgConditionWeather;

/**
 * LrgConditionWeather:
 * @temperature: K
 * @humidity: relative, 0 .. 1
 * @wind: along surfaces, m/s
 * @rain: kg/(m2 s); 1 mm/h is 1 / 3600
 * @extra: (array fixed-size=4): numbers of the game
 *
 * What the surroundings of a thing are like at a time.
 *
 * Since: 0.37
 */
struct _LrgConditionWeather
{
	gdouble temperature;
	gdouble humidity;
	gdouble wind;
	gdouble rain;
	gdouble extra[LRG_CONDITION_N_EXTRA];
};

/**
 * lrg_condition_weather_init:
 * @weather: (out caller-allocates): the weather to fill
 *
 * 20 degrees C, 50 % humidity, still air, no rain.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_weather_init (LrgConditionWeather *weather);

/**
 * lrg_condition_weather_init_air:
 * @weather: (out caller-allocates): the weather to fill
 * @air: the air of a room, as #LrgAirGas gives it
 * @wind: along surfaces, m/s
 *
 * The surroundings in a room: its temperature and humidity, no rain.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_weather_init_air (LrgConditionWeather *weather,
                                     const LrgAirSample  *air,
                                     gdouble              wind);

#define LRG_TYPE_CONDITION_HISTORY (lrg_condition_history_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgConditionHistory, lrg_condition_history, LRG, CONDITION_HISTORY, GObject)

/**
 * lrg_condition_history_new:
 * @start: the time it begins, s
 *
 * Mild dry air from @start on, until lrg_condition_history_set() says otherwise.
 * Times are seconds of the game's world.
 *
 * Returns: (transfer full): a new #LrgConditionHistory
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgConditionHistory * lrg_condition_history_new (gdouble start);

/**
 * lrg_condition_history_set:
 * @self: an #LrgConditionHistory
 * @time: s, not before the last one
 * @weather: what it is like from then on
 *
 * Call it when the weather changes, not each frame.  What makes no sense is brought
 * into range; a @time before the last one counts as the last one.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_history_set (LrgConditionHistory       *self,
                                gdouble                    time,
                                const LrgConditionWeather *weather);

/**
 * lrg_condition_history_get_weather:
 * @self: an #LrgConditionHistory
 * @weather: (out caller-allocates): what was set last
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_history_get_weather (LrgConditionHistory *self,
                                        LrgConditionWeather *weather);

/**
 * lrg_condition_history_sum:
 * @self: an #LrgConditionHistory
 * @from: s
 * @to: s
 * @spell: (out caller-allocates): all that was between them, in sums
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_history_sum (LrgConditionHistory *self,
                                gdouble              from,
                                gdouble              to,
                                LrgConditionSpell   *spell);

/**
 * lrg_condition_history_get_n_spells:
 * @self: an #LrgConditionHistory
 *
 * Returns: in how many pieces it is kept
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_condition_history_get_n_spells (LrgConditionHistory *self);

G_END_DECLS
