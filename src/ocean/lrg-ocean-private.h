/* lrg-ocean-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the drawing, the sound and the component need of an ocean.  Private.
 */

#pragma once

#include "lrg-ocean.h"

G_BEGIN_DECLS

#define LRG_OCEAN_FOAM_CELLS (128)
#define LRG_OCEAN_FOAM_CELL  (0.75f)

/* Foam of the water around the player, rows along x, where the water was at
 * rest; @out_corner is the world's place of the middle of the first cell. */
G_GNUC_INTERNAL const gfloat * _lrg_ocean_get_foam_map (LrgOcean *self,
                                                        gdouble  *out_corner,
                                                        guint    *out_serial);

/* How far the current has carried the waves. */
G_GNUC_INTERNAL void           _lrg_ocean_get_shift    (LrgOcean *self,
                                                        gdouble  *out);
G_GNUC_INTERNAL gboolean       _lrg_ocean_has_ground   (LrgOcean *self);

/* The surface and how much water there is at a place, as it is drawn. */
G_GNUC_INTERNAL gfloat         _lrg_ocean_get_surface  (LrgOcean *self,
                                                        gfloat    x,
                                                        gfloat    z,
                                                        gfloat   *out_depth);

/* Something hits the water: N s downwards. */
G_GNUC_INTERNAL void           _lrg_ocean_strike       (LrgOcean     *self,
                                                        const gfloat *point,
                                                        gfloat        radius,
                                                        gfloat        impulse);
/* Drops on the lens, 0 to 1. */
G_GNUC_INTERNAL void           _lrg_ocean_set_lens     (LrgOcean *self,
                                                        gfloat    lens);
G_GNUC_INTERNAL gchar *        _lrg_ocean_to_text      (LrgOcean *self);
G_GNUC_INTERNAL gboolean       _lrg_ocean_from_text    (LrgOcean    *self,
                                                        const gchar *text);

G_END_DECLS
