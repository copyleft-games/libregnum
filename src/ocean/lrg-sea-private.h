/* lrg-sea-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the drawing needs of a sea.  Private.
 */

#pragma once

#include "lrg-sea.h"

G_BEGIN_DECLS

/* The waves with their phase at the world's (@x, @z), in numbers for a shader:
 * @a: direction, amplitude, wave number; @b: phase (radians), the pull towards
 * crests, 0, 0.  Returns how many; both hold LRG_SEA_MAX_WAVES x 4. */
G_GNUC_INTERNAL guint   _lrg_sea_upload      (LrgSea  *self,
                                              gdouble  x,
                                              gdouble  z,
                                              gfloat  *a,
                                              gfloat  *b);

/* What the middle of the drawn-together surface lies below the still level. */
G_GNUC_INTERNAL gfloat  _lrg_sea_get_lift    (LrgSea *self);

/* The fold (LrgSeaPoint) below which the surface breaks, so that the share of
 * whitecaps comes out. */
G_GNUC_INTERNAL gfloat  _lrg_sea_get_breaks  (LrgSea *self);

/* The most the waves can rise. */
G_GNUC_INTERNAL gfloat  _lrg_sea_get_highest (LrgSea *self);

/* Saving: everything that is not asked for by properties. */
G_GNUC_INTERNAL gchar * _lrg_sea_to_text     (LrgSea      *self);
G_GNUC_INTERNAL gboolean _lrg_sea_from_text  (LrgSea      *self,
                                              const gchar *text);

G_END_DECLS
