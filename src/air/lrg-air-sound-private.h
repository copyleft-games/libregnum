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

/* Off, all sounds are gone at once, with what of them still rings, and no new
 * one is taken: their numbers are 0. */
G_GNUC_INTERNAL void     _lrg_air_sound_set_on (LrgAirSound *self,
                                                gboolean     on);

/* Samples that were rendered; it wraps. */
G_GNUC_INTERNAL guint    _lrg_air_sound_get_handed (LrgAirSound *self);

/* Milliseconds of the calling thread since the last call. */
G_GNUC_INTERNAL gdouble  _lrg_air_sound_component_take_cost (LrgAirSoundComponent *self);

/* The listener's head is @share under liquid whose surface is at world y
 * @surface, with @gains as for lrg_air_sound_set_immersion(); @share 0 when it
 * came out.  @owner says it, at least twice a second: another cannot take that
 * back. */
G_GNUC_INTERNAL void     _lrg_air_sound_component_immerse (LrgAirSoundComponent *self,
                                                           gconstpointer         owner,
                                                           gfloat                share,
                                                           gfloat                surface,
                                                           const gfloat         *gains);
G_GNUC_INTERNAL gboolean _lrg_air_sound_component_is_under (LrgAirSoundComponent *self);
/* Where the listener's head is; FALSE when there is none. */
G_GNUC_INTERNAL gboolean _lrg_air_sound_component_get_head (LrgAirSoundComponent *self,
                                                            gfloat               *out_position);

G_END_DECLS
