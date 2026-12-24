/* lrg-auto-exposure.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAutoExposure - a camera that opens up in the dark and closes in the
 * light.  It measures the picture on the GPU (one fragment that takes a few
 * hundred samples; nothing is read back, so nothing waits for the card),
 * follows the measurement slowly, and brightens or darkens the picture by
 * a number of stops within bounds.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../lrg-post-effect.h"

G_BEGIN_DECLS

#define LRG_TYPE_AUTO_EXPOSURE (lrg_auto_exposure_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAutoExposure, lrg_auto_exposure, LRG, AUTO_EXPOSURE, LrgPostEffect)

/**
 * lrg_auto_exposure_new:
 *
 * Creates the effect: key 0.45, strength 0.5, one stop either way, 1.5
 * steps a second towards the light and 0.7 towards the dark.  Put it first
 * in the chain, before bloom and the tone curve.
 *
 * Returns: (transfer full): a new #LrgAutoExposure
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAutoExposure * lrg_auto_exposure_new (void);

/**
 * lrg_auto_exposure_stops_for:
 * @self: an #LrgAutoExposure
 * @brightness: the average brightness of a picture as displayed, 0 .. 1
 *
 * What the effect settles on for a picture of an even brightness: the
 * shader's arithmetic on the CPU.
 *
 * Returns: the exposure in stops
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_auto_exposure_stops_for (LrgAutoExposure *self,
                                    gfloat           brightness);

/**
 * lrg_auto_exposure_read:
 * @self: an #LrgAutoExposure
 *
 * Reads the exposure in use back from the card.  It waits for the card:
 * for tests and debugging, not for every frame.
 *
 * Returns: the exposure in stops, 0 before the first frame
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_auto_exposure_read (LrgAutoExposure *self);

/**
 * lrg_auto_exposure_reset:
 * @self: an #LrgAutoExposure
 *
 * Forgets the exposure: the next frame starts with its own instead of
 * easing to it (a new level, a teleport, a cut).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_auto_exposure_reset (LrgAutoExposure *self);

G_END_DECLS
