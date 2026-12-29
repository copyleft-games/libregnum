/* lrg-combustion-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCombustionSound: how an engine that burns something sounds, with its exhaust.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

/**
 * LRG_COMBUSTION_SOUND_CYLINDERS:
 *
 * The most cylinders of an #LrgCombustionSound.
 *
 * Since: 0.46
 */
#define LRG_COMBUSTION_SOUND_CYLINDERS 16

/**
 * LrgCombustionLayout:
 * @LRG_COMBUSTION_LAYOUT_INLINE: in a row, one exhaust
 * @LRG_COMBUSTION_LAYOUT_V: two banks that fire in turn, an exhaust each
 * @LRG_COMBUSTION_LAYOUT_V_CROSS: a V8 whose crankshaft is a cross: it fires evenly,
 *   but each bank does not, which is its burble. With another number of cylinders it
 *   is as @LRG_COMBUSTION_LAYOUT_V
 * @LRG_COMBUSTION_LAYOUT_FLAT: two banks that lie opposite. With four or eight
 *   cylinders two of a bank follow each other
 *
 * How the cylinders of an engine stand, and so which of them blow into the same pipe.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_COMBUSTION_LAYOUT_INLINE,
	LRG_COMBUSTION_LAYOUT_V,
	LRG_COMBUSTION_LAYOUT_V_CROSS,
	LRG_COMBUSTION_LAYOUT_FLAT
} LrgCombustionLayout;

#define LRG_TYPE_COMBUSTION_LAYOUT (lrg_combustion_layout_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_combustion_layout_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_COMBUSTION_SOUND (lrg_combustion_sound_get_type ())

/**
 * LrgCombustionSound:
 *
 * An engine and its exhaust, worked out from what makes the sound: each cylinder blows
 * a pulse of gas into a pipe when its valve opens, and the pipe throws part of it back.
 * To it come the breath of the intake, valves, the knock of a diesel, cracks in the
 * exhaust when the throttle is shut at speed, the whistle of a turbocharger and the
 * whirr of the starter.
 *
 * It is an #LrgAudioSource of pascal at 1 m.  All that is set may be set from any
 * thread and as often as it changes; rendering allocates nothing and waits for nobody.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCombustionSound, lrg_combustion_sound, LRG, COMBUSTION_SOUND, GObject)

/**
 * lrg_combustion_sound_new:
 * @rate: samples a second, those of the mixer that plays it
 * @seed: the same seed gives the same sound
 *
 * A petrol engine of four cylinders in a row and 2 l, with 3.5 m of exhaust and a
 * silencer. It stands.
 *
 * Returns: (transfer full): a new #LrgCombustionSound
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgCombustionSound * lrg_combustion_sound_new (guint   rate,
                                               guint32 seed);

/**
 * lrg_combustion_sound_set_engine:
 * @self: an #LrgCombustionSound
 * @cylinders: 1 to %LRG_COMBUSTION_SOUND_CYLINDERS
 * @displacement: m3 of all of them, 0.002 for 2 l
 * @layout: how they stand
 * @angle: degrees the second bank of a V fires after the first when two cylinders
 *   share a crank pin, its bank angle: 90 for a V6 that limps, 45 for a V2 that
 *   gallops. 0 for one that fires evenly, as most do. Of no use to the other layouts
 * @diesel: whether it burns diesel: it knocks, and has no throttle that cracks
 *
 * What engine it is. One that sounds at this moment fades out and the new one in,
 * within some hundredths of a second.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_sound_set_engine (LrgCombustionSound *self,
                                      guint               cylinders,
                                      gfloat              displacement,
                                      LrgCombustionLayout layout,
                                      gfloat              angle,
                                      gboolean            diesel);

/**
 * lrg_combustion_sound_set_firing:
 * @self: an #LrgCombustionSound
 * @intervals: (array length=n_intervals): degrees of the crankshaft from each firing to
 *   the next, the last one back to the first. Together they are 720 of a four-stroke;
 *   other sums are stretched to that
 * @banks: (array length=n_intervals) (nullable): 0 or 1 for each firing, the pipe it
 *   blows into; %NULL for one pipe
 * @n_intervals: as many as the engine has cylinders
 *
 * A firing order of its own, after lrg_combustion_sound_set_engine(), which forgets it.
 * A two-stroke of n cylinders is a four-stroke of 2 n.
 *
 * Returns: %FALSE, and nothing changes, if the number is not that of the cylinders or
 *   an interval is below 0 or no number
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_sound_set_firing (LrgCombustionSound *self,
                                          const gfloat       *intervals,
                                          const guint8       *banks,
                                          guint               n_intervals);

/**
 * lrg_combustion_sound_set_exhaust:
 * @self: an #LrgCombustionSound
 * @length: metres from the valves to the end of the pipe, 0.3 to 12
 * @silencer: 0 for an open pipe to 1 for 35 dB less, as that of a quiet car
 *
 * The exhaust. A longer pipe rings lower.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_sound_set_exhaust (LrgCombustionSound *self,
                                       gfloat              length,
                                       gfloat              silencer);

/**
 * lrg_combustion_sound_set_turbo:
 * @self: an #LrgCombustionSound
 * @boost: bar above the air outside, 0 without a turbocharger
 * @rpm: how fast its shaft turns, some 100000
 *
 * A turbocharger: it whistles, rushes, and takes 6 dB from the exhaust; its boost
 * makes the engine stronger.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_sound_set_turbo (LrgCombustionSound *self,
                                     gfloat              boost,
                                     gfloat              rpm);

/**
 * lrg_combustion_sound_set:
 * @self: an #LrgCombustionSound
 * @rpm: how fast the crankshaft turns
 * @load: 1 for all it can give, 0 for running free, -1 for being pushed with the
 *   throttle shut
 * @running: whether it fires. One that does not and is turned slower than 450 a minute
 *   is turned by its starter
 *
 * What it does from now on.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_sound_set (LrgCombustionSound *self,
                               gfloat              rpm,
                               gfloat              load,
                               gboolean            running);

/**
 * lrg_combustion_sound_get_firing_frequency:
 * @self: an #LrgCombustionSound
 *
 * Returns: Hz: firings a second at the speed that was set last, half the cylinders for
 *   each turn
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_combustion_sound_get_firing_frequency (LrgCombustionSound *self);

/**
 * lrg_combustion_sound_get_level:
 * @self: an #LrgCombustionSound
 *
 * How loud it is by rule with what was set last, exhaust and engine together: the
 * sound comes to within some dB of it, as its pipe rings more at one speed than at
 * another.
 *
 * Returns: dB at 1 m, without weighting, 0 for one that stands
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_combustion_sound_get_level (LrgCombustionSound *self);

G_END_DECLS
