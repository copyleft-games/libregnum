/* lrg-wind-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The wind that things have, for LrgAirFollowComponent, which gives it back.
 */

#pragma once

#include "lrg-billboard-batch.h"
#include "lrg-foliage.h"
#include "lrg-grass-field.h"
#include "../voxel/lrg-voxel-weather-fx.h"

G_BEGIN_DECLS

/* Direction (x, z), lean, gust, frequency. */
G_GNUC_INTERNAL void     _lrg_billboard_batch_get_wind   (LrgBillboardBatch *self,
                                                          gfloat            *out);
/* Strength and frequency. */
G_GNUC_INTERNAL void     _lrg_grass_field_get_wind       (LrgGrassField     *self,
                                                          gfloat            *out);
G_GNUC_INTERNAL void     _lrg_voxel_weather_fx_get_wind  (LrgVoxelWeatherFx *self,
                                                          gfloat            *out);
/* Whether anybody gave it a wind, and as if nobody ever had. */
G_GNUC_INTERNAL gboolean _lrg_foliage_has_wind           (LrgFoliage        *self);
G_GNUC_INTERNAL void     _lrg_foliage_unset_wind         (LrgFoliage        *self);

G_END_DECLS
