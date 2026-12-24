/* lrg-air-wind.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirWind: one wind for a whole level.  It bends round buildings and over
 * hills, is calm behind them, comes in gusts with the spectrum of real wind,
 * and presses on facades.  Rooms are LrgAirGas; LrgAirFlow joins the two.
 *
 * docs/modules/air/wind.org has the equations, their sources and the checks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-air-grid.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_WIND (lrg_air_wind_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirWind, lrg_air_wind, LRG, AIR_WIND, GObject)

/**
 * lrg_air_wind_new:
 *
 * Calm air over flat land, until it gets a speed (#LrgAirWind:speed) and a
 * place (lrg_air_wind_set_snapshot()).
 *
 * Returns: (transfer full): a new #LrgAirWind
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirWind * lrg_air_wind_new (void);

/**
 * lrg_air_wind_set_velocity:
 * @self: an #LrgAirWind
 * @x: m/s along x, 10 m above the ground
 * @z: m/s along z
 *
 * Sets #LrgAirWind:speed and #LrgAirWind:heading together.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_set_velocity (LrgAirWind *self,
                                gfloat      x,
                                gfloat      z);

/**
 * lrg_air_wind_get_velocity:
 * @self: an #LrgAirWind
 * @out_x: (out) (optional): m/s along x, 10 m above the ground
 * @out_z: (out) (optional): m/s along z
 *
 * The mean wind over open land.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_get_velocity (LrgAirWind *self,
                                gfloat     *out_x,
                                gfloat     *out_z);

/**
 * lrg_air_wind_set_snapshot:
 * @self: an #LrgAirWind
 * @snapshot: (nullable): the place
 *
 * Gives it the buildings and hills to go round.  The flow is worked out on
 * another thread and takes the place of the one before when it is done.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_set_snapshot (LrgAirWind     *self,
                                LrgAirSnapshot *snapshot);

/**
 * lrg_air_wind_step:
 * @self: an #LrgAirWind
 * @dt: seconds
 *
 * Goes on in time: gusts move on, and flows that are ready are taken over.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_step (LrgAirWind *self,
                        gdouble     dt);

/**
 * lrg_air_wind_finish:
 * @self: an #LrgAirWind
 *
 * Waits until the flow for the place and the heading there are now is worked
 * out: for tests and for renders that have to come out the same every time.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_finish (LrgAirWind *self);

/**
 * lrg_air_wind_sample:
 * @self: an #LrgAirWind
 * @point: (array fixed-size=3): a point outside
 * @out: (out caller-allocates) (array fixed-size=3): m/s
 *
 * The wind at a point, with the gust that is there now.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_sample (LrgAirWind   *self,
                          const gfloat *point,
                          gfloat       *out);

/**
 * lrg_air_wind_sample_mean:
 * @self: an #LrgAirWind
 * @point: (array fixed-size=3): a point outside
 * @out: (out caller-allocates) (array fixed-size=3): m/s
 *
 * The wind at a point without its gusts.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_sample_mean (LrgAirWind   *self,
                               const gfloat *point,
                               gfloat       *out);

/**
 * lrg_air_wind_get_pressure:
 * @self: an #LrgAirWind
 * @point: (array fixed-size=3): a point on a facade or a roof
 * @normal: (array fixed-size=3): away from the building
 *
 * What the wind adds to the pressure there: more than outside where it blows
 * against the wall, less at the sides and behind.  By Swami and Chandra's
 * formula for the walls of low buildings; less for a house that stands in the
 * wake of another.
 *
 * Returns: pascal
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_wind_get_pressure (LrgAirWind   *self,
                                   const gfloat *point,
                                   const gfloat *normal);

/**
 * lrg_air_wind_get_pressure_coefficient:
 * @degrees: between the way the wind comes from and the normal of the wall,
 *   0 to 180
 * @ratio: the width of the wall against that of the walls beside it
 *
 * Swami and Chandra (1988), for the walls of low buildings.
 *
 * Returns: the pressure in units of half density times speed squared
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_wind_get_pressure_coefficient (gdouble degrees,
                                               gdouble ratio);

G_END_DECLS
