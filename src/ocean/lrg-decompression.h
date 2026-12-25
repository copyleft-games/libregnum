/* lrg-decompression.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDecompression: the nitrogen and helium that a diver's body has taken up, in
 * sixteen tissues as Buehlmann's ZHL-16C has them: how deep one still has to stay,
 * and how long one may stay down.  For a game: it is no dive computer.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_DECOMPRESSION_TISSUES:
 *
 * How many tissues are followed.
 *
 * Since: 0.36
 */
#define LRG_DECOMPRESSION_TISSUES (16)

#define LRG_TYPE_DECOMPRESSION (lrg_decompression_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDecompression, lrg_decompression, LRG, DECOMPRESSION, GObject)

/**
 * lrg_decompression_new:
 *
 * A body that has breathed air at sea level for days.
 *
 * Returns: (transfer full): a new #LrgDecompression
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgDecompression * lrg_decompression_new (void);

/**
 * lrg_decompression_set_safety:
 * @self: an #LrgDecompression
 * @share: of the pressure the tissues would stand, 0.1 to 1; 1 is Buehlmann's
 *   limit, divers take less
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_decompression_set_safety (LrgDecompression *self,
                                   gfloat            share);

/**
 * lrg_decompression_advance:
 * @self: an #LrgDecompression
 * @pressure: around the diver, Pa
 * @oxygen: share of oxygen in what is breathed, 0.21 in air
 * @helium: share of helium
 * @seconds: how long
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_decompression_advance (LrgDecompression *self,
                                gdouble           pressure,
                                gdouble           oxygen,
                                gdouble           helium,
                                gdouble           seconds);

/**
 * lrg_decompression_get_ceiling:
 * @self: an #LrgDecompression
 *
 * Returns: the least pressure around the diver that the tissues stand, Pa; less
 *   than that of the air when one may come up
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_decompression_get_ceiling (LrgDecompression *self);

/**
 * lrg_decompression_get_time_left:
 * @self: an #LrgDecompression
 * @pressure: where the diver stays, Pa
 * @oxygen: share of oxygen
 * @helium: share of helium
 * @surface: the pressure to come up to, Pa
 *
 * Returns: seconds until one could no longer come straight up; 0 when that is so
 *   already, %G_MAXDOUBLE when it never will be
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_decompression_get_time_left (LrgDecompression *self,
                                         gdouble           pressure,
                                         gdouble           oxygen,
                                         gdouble           helium,
                                         gdouble           surface);

/**
 * lrg_decompression_get_strain:
 * @self: an #LrgDecompression
 * @pressure: around the diver now, Pa
 *
 * Returns: how much of what the tissues stand they have to bear there: above 1
 *   there is a danger of the bends, the more the further above
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_decompression_get_strain (LrgDecompression *self,
                                     gdouble           pressure);

/**
 * lrg_decompression_get_tissue:
 * @self: an #LrgDecompression
 * @index: which, the quickest first
 * @out_nitrogen: (out) (optional): Pa
 * @out_helium: (out) (optional): Pa
 *
 * Returns: %FALSE when there is no such tissue
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_decompression_get_tissue (LrgDecompression *self,
                                       guint             index,
                                       gdouble          *out_nitrogen,
                                       gdouble          *out_helium);

/**
 * lrg_decompression_set_tissue:
 * @self: an #LrgDecompression
 * @index: which
 * @nitrogen: Pa
 * @helium: Pa
 *
 * For saved games.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_decompression_set_tissue (LrgDecompression *self,
                                   guint             index,
                                   gdouble           nitrogen,
                                   gdouble           helium);

G_END_DECLS
