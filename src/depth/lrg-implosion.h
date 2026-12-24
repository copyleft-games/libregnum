/* lrg-implosion.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgImplosion: a hollow deep under water whose hull has gone: how the water
 * falls in, and the wave that leaves when it meets itself.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgImplosion LrgImplosion;

/**
 * LrgImplosion:
 * @radius: m of the ball with the volume of the hollow
 * @pressure: of the water there, absolute, in pascal
 * @gas: of the air in the hollow, absolute, in pascal
 * @density: of the water, kg/m3
 * @sound_speed: in the water, m/s
 * @cushion: the least pressure in the hollow that counts, as a share of
 *   @pressure.  Pieces and jets break up a collapse that a perfect ball would
 *   carry on: 0.03, the default, gives the peak that was measured for glass
 *   balls (Turner 2007).  0 is the perfect ball
 * @collapse_time: set by lrg_implosion_synthesize(): s until it is smallest
 * @smallest: set: m, its radius then
 * @peak: set: pascal, the largest pressure of the wave 1 m away
 * @trough: set: pascal, the lowest before that, below 0
 * @energy: set: joules that were in the hollow, pressure times volume
 * @radiated: set: joules that leave as sound; too many, for measured
 *   implosions kept 21 to 45 % of @energy as sound
 *
 * A hollow that collapses.
 *
 * Since: 0.36
 */
struct _LrgImplosion
{
	gdouble radius;
	gdouble pressure;
	gdouble gas;
	gdouble density;
	gdouble sound_speed;
	gdouble cushion;
	gdouble collapse_time;
	gdouble smallest;
	gdouble peak;
	gdouble trough;
	gdouble energy;
	gdouble radiated;
};

LRG_AVAILABLE_IN_ALL
GType lrg_implosion_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_IMPLOSION (lrg_implosion_get_type ())

LRG_AVAILABLE_IN_ALL
LrgImplosion * lrg_implosion_copy (const LrgImplosion *self);

LRG_AVAILABLE_IN_ALL
void lrg_implosion_free (LrgImplosion *self);

/**
 * lrg_implosion_init:
 * @self: (out caller-allocates): the hollow to fill
 * @volume: m3
 * @pressure: of the water, absolute, in pascal
 * @gas: of the air in it, absolute, in pascal
 *
 * Sea water of 1025 kg/m3 and 1500 m/s, and the usual cushion.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_implosion_init (LrgImplosion *self,
                         gdouble       volume,
                         gdouble       pressure,
                         gdouble       gas);

/**
 * lrg_implosion_synthesize:
 * @self: (inout): an #LrgImplosion; its results are filled in
 * @rate: samples a second
 * @out_n_samples: (out): how many
 *
 * Keller and Miksis' equation (1980) for a ball of gas in water that can be
 * pressed together, through the collapse and the first swing back.  Each sample
 * is the mean of the pressure over its time, so that the push of the wave is
 * right although its peak is shorter than a sample; @peak has the peak.
 *
 * Returns: (transfer full) (array length=out_n_samples) (nullable): pascal 1 m
 *   away in the water; the pressure goes with one over the distance.  %NULL when
 *   nothing collapses
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_implosion_synthesize (LrgImplosion *self,
                                   guint         rate,
                                   guint        *out_n_samples);

G_END_DECLS
