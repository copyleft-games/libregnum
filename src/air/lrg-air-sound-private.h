/* lrg-air-sound-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-sound.h"
#include "lrg-air-sound-component.h"

G_BEGIN_DECLS

/* The built-in ear: straight to a half of @full_scale pascal, then bent. */
G_GNUC_INTERNAL void _lrg_air_plain_ear (gfloat *samples,
                                         guint   n,
                                         gfloat  full_scale);

G_GNUC_INTERNAL gboolean _lrg_air_sound_is_offline (LrgAirSound *self);
G_GNUC_INTERNAL gboolean _lrg_air_sound_is_following (LrgAirSound *self);

/* Milliseconds of the calling thread since the last call. */
G_GNUC_INTERNAL gdouble  _lrg_air_sound_component_take_cost (LrgAirSoundComponent *self);

G_END_DECLS
