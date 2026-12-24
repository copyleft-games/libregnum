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

G_END_DECLS
