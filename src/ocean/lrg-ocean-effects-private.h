/* lrg-ocean-effects-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drops in the air and bubbles in the water, and the voices of an ocean's things
 * in the sound of a level.  Private.
 */

#pragma once

#include "lrg-ocean.h"
#include "lrg-ocean-sound.h"
#include "../air/lrg-air-sound.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct _OceanSpray OceanSpray;

G_GNUC_INTERNAL OceanSpray * _lrg_ocean_spray_new     (void);
G_GNUC_INTERNAL void         _lrg_ocean_spray_free    (OceanSpray   *self);
/* @n drops, or bubbles, from around @point; each flies on by @velocity, more or
 * less by @spread. */
G_GNUC_INTERNAL void         _lrg_ocean_spray_add     (OceanSpray   *self,
                                                       gboolean      bubbles,
                                                       const gfloat *point,
                                                       gfloat        radius,
                                                       const gfloat *velocity,
                                                       gfloat        spread,
                                                       guint         n);
/* Something @radius large hits the water with @speed: a crown of drops and white
 * water that flies up around it, and the air it takes down with it. */
G_GNUC_INTERNAL void         _lrg_ocean_spray_splash  (OceanSpray   *self,
                                                       const gfloat *point,
                                                       gfloat        radius,
                                                       gfloat        speed,
                                                       const gfloat *along);
G_GNUC_INTERNAL void         _lrg_ocean_spray_advance (OceanSpray   *self,
                                                       LrgOcean     *ocean,
                                                       const gfloat *wind,
                                                       gfloat        dt);
G_GNUC_INTERNAL guint        _lrg_ocean_spray_count   (OceanSpray   *self);
G_GNUC_INTERNAL void         _lrg_ocean_spray_draw    (OceanSpray   *self,
                                                       const gfloat *eye);

/* An LrgOceanSound that is heard at a place of a level. */
typedef struct
{
	LrgOceanSound *sound;
	LrgAirSound   *plays_in;
	guint          id;
} OceanVoice;

/* Heard from now on, or moved there; @gain in dB.  FALSE when nobody listens. */
G_GNUC_INTERNAL gboolean     _lrg_ocean_voice_play    (OceanVoice   *self,
                                                       LrgWorld3D   *world,
                                                       const gfloat *place,
                                                       gfloat        gain,
                                                       guint32       seed);
G_GNUC_INTERNAL void         _lrg_ocean_voice_stop    (OceanVoice   *self);

G_END_DECLS
