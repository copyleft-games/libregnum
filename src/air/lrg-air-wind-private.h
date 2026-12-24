/* lrg-air-wind-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The wind at one moment, for any thread.
 */

#pragma once

#include "lrg-air-wind.h"

G_BEGIN_DECLS

typedef struct _AirWindState AirWindState;

G_GNUC_INTERNAL AirWindState * _lrg_air_wind_state_new    (LrgAirWind         *self);
G_GNUC_INTERNAL void           _lrg_air_wind_state_free   (AirWindState       *self);
G_GNUC_INTERNAL void           _lrg_air_wind_state_sample (const AirWindState *self,
                                                           const gfloat       *point,
                                                           gboolean            gusts,
                                                           gfloat             *out);

/* Pressure on a facade; @state is the newest of @self.  Not for other threads:
 * it remembers what it finds out about the wall. */
G_GNUC_INTERNAL gdouble        _lrg_air_wind_state_pressure (LrgAirWind         *self,
                                                             const AirWindState *state,
                                                             const gfloat       *point,
                                                             const gfloat       *normal);

G_END_DECLS
