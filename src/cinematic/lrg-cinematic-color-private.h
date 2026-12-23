/* lrg-cinematic-color-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * sRGB to linear light and back, for averaging samples (internal).
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Linear light of the 256 sRGB values, each exact enough that encoding it
 * gives the value back. */
G_GNUC_INTERNAL
const gfloat * lrg_cinematic_srgb_table (void);

/* Linear light of the 65536 half-float sRGB values, the curve continued
 * above 1.  Negative values and NaN are 0; infinity and everything beyond
 * is LRG_CINEMATIC_HALF_MAX, so that no broken pixel floods a blur. */
#define LRG_CINEMATIC_HALF_MAX (1000.0f)
G_GNUC_INTERNAL
const gfloat * lrg_cinematic_half_table (void);

/* The nearest sRGB value of a linear one (clamped to 0 .. 1; NaN is 0). */
G_GNUC_INTERNAL
guint8 lrg_cinematic_to_srgb (gfloat linear);

G_END_DECLS
