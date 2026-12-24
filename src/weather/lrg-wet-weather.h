/* lrg-wet-weather.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWetWeather: how wet a lit 3D world is and how hard it rains on it.
 * An #LrgEnvironment holds one (the `wet_weather:` block of a level) and
 * #LrgWorld3DRenderer draws it: rain that stops at roofs, splashes where it
 * lands, surfaces that darken and shine, puddles that fill and ripple, drops
 * on paint and glass.  Materials say how they take water
 * (#LrgMaterial:porosity, #LrgMaterial:puddles, #LrgMaterial:rain-drops).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_WET_WEATHER (lrg_wet_weather_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWetWeather, lrg_wet_weather, LRG, WET_WEATHER, GObject)

/**
 * lrg_wet_weather_new:
 *
 * Creates dry weather: no rain, nothing wet.
 *
 * Returns: (transfer full): a new #LrgWetWeather
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWetWeather * lrg_wet_weather_new (void);

/**
 * lrg_wet_weather_get_rain:
 * @self: an #LrgWetWeather
 *
 * Returns: #LrgWetWeather:rain
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_wet_weather_get_rain (LrgWetWeather *self);

/**
 * lrg_wet_weather_set_rain:
 * @self: an #LrgWetWeather
 * @rain: 0 (none) .. 1 (a cloudburst)
 *
 * Sets how hard it rains now.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_wet_weather_set_rain (LrgWetWeather *self,
                               gfloat         rain);

/**
 * lrg_wet_weather_get_wetness:
 * @self: an #LrgWetWeather
 *
 * Returns: #LrgWetWeather:wetness
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_wet_weather_get_wetness (LrgWetWeather *self);

/**
 * lrg_wet_weather_set_wetness:
 * @self: an #LrgWetWeather
 * @wetness: 0 (dry) .. 1 (soaked)
 *
 * Sets how wet what stands in the open is.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_wet_weather_set_wetness (LrgWetWeather *self,
                                  gfloat         wetness);

/**
 * lrg_wet_weather_get_puddles:
 * @self: an #LrgWetWeather
 *
 * Returns: #LrgWetWeather:puddles
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_wet_weather_get_puddles (LrgWetWeather *self);

/**
 * lrg_wet_weather_set_puddles:
 * @self: an #LrgWetWeather
 * @puddles: 0 (none) .. 1 (nearly everything flat is under water)
 *
 * Sets how full the puddles are.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_wet_weather_set_puddles (LrgWetWeather *self,
                                  gfloat         puddles);

/**
 * lrg_wet_weather_get_direction:
 * @self: an #LrgWetWeather
 * @out: (out caller-allocates) (array fixed-size=3): a unit vector
 *
 * The way the rain falls, from its speed and the wind.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_wet_weather_get_direction (LrgWetWeather *self,
                                    gfloat        *out);

/**
 * lrg_wet_weather_get_time:
 * @self: an #LrgWetWeather
 *
 * Returns: seconds advanced so far: drops, ripples and splashes follow it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_wet_weather_get_time (LrgWetWeather *self);

/**
 * lrg_wet_weather_advance:
 * @self: an #LrgWetWeather
 * @delta: seconds
 *
 * Lets time go on.  lrg_world3d_step() does it for the weather of the
 * world's environment.  With #LrgWetWeather:automatic surfaces get wet and
 * puddles fill while it rains, and dry after it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_wet_weather_advance (LrgWetWeather *self,
                              gfloat         delta);

G_END_DECLS
