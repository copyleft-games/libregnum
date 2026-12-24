/* lrg-noise-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal; not installed, not scanned.
 */

#pragma once

#include "lrg-noise.h"

G_BEGIN_DECLS

/* lrg_noise_fbm2() and lrg_noise_fbm3() as they were up to 0.33, with the
 * coordinates of each octave rounded to a float.  For the voxel generator
 * alone: a saved world holds only the chunks that were changed, and the rest
 * must come out of its seed block for block as before. */
G_GNUC_INTERNAL
gfloat _lrg_noise_fbm2_rounded (gfloat  x,
                                gfloat  y,
                                gint    octaves,
                                gfloat  lacunarity,
                                gfloat  gain,
                                gfloat  footprint,
                                guint32 seed);

G_GNUC_INTERNAL
gfloat _lrg_noise_fbm3_rounded (gfloat  x,
                                gfloat  y,
                                gfloat  z,
                                gint    octaves,
                                gfloat  lacunarity,
                                gfloat  gain,
                                gfloat  footprint,
                                guint32 seed);

G_END_DECLS
