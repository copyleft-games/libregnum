/* lrg-flame-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a fire sounds like: the low roar of gas that burns in eddies, and wood that cracks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-flame.h"

G_BEGIN_DECLS

/**
 * lrg_flame_sound_make_roar:
 * @watts: heat that is set free
 * @width: m across the fire: the wider, the lower
 * @seed: another one, another sound
 * @out_length: (out): samples
 *
 * A piece of the roar, half a second long and softly in and out: another one a quarter of a
 * second later goes on from it without a seam.  Some 2e-10 of the heat becomes sound (a guess, so
 * that a camp fire has 55 to 60 dB at 1 m).
 *
 * Returns: (transfer full) (array length=out_length): pascal at 1 m, at #LRG_AIR_PULSE_RATE;
 *   freed with g_free()
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_flame_sound_make_roar (gdouble  watts,
                                    gdouble  width,
                                    guint64  seed,
                                    guint   *out_length);

/**
 * lrg_flame_sound_make_crack:
 * @strength: 0 to 1: from a tick to a bang that throws embers
 * @seed: another one, another sound
 * @out_length: (out): samples
 *
 * Steam and resin that burst a cell of the wood.
 *
 * Returns: (transfer full) (array length=out_length): pascal at 1 m; freed with g_free()
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_flame_sound_make_crack (gdouble  strength,
                                     guint64  seed,
                                     guint   *out_length);

/**
 * lrg_flame_sound_get_cracks:
 * @kind: what burns
 * @watts: heat that is set free
 *
 * Returns: how many cracks a second there are in the mean; 0 for gas and liquids
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flame_sound_get_cracks (LrgFlameKind kind,
                                    gdouble      watts);

G_END_DECLS
