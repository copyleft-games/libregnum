/* lrg-coat-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of the water in coats share.  Not installed.
 */

#pragma once

#include "lrg-coat-law.h"

G_BEGIN_DECLS

#define COAT_PART      "coats"
#define COAT_OIL_OPENS (9.0)

/* registers the part "coats" and its constants */
G_GNUC_INTERNAL
void    _lrg_coat_know            (void);
G_GNUC_INTERNAL
void    _lrg_coat_law_get_wetting (const LrgCoatTraits *traits,
                                   gdouble              grease,
                                   gdouble              soap,
                                   gdouble              oil,
                                   gdouble              oil_opens,
                                   LrgCoatWetting      *w);
G_GNUC_INTERNAL
gdouble _lrg_coat_law_soak_on     (const LrgCoatTraits *traits,
                                   gdouble              soaked,
                                   gdouble              seconds);

/* how much darker the skin at a spot is than a dry one, 0 .. 1 */
struct _LrgCoatWater;
G_GNUC_INTERNAL
gdouble _lrg_coat_water_get_skin_dark (struct _LrgCoatWater *self,
                                       guint                 cell);

/* what lrg_coat_water_set_bath() said */
G_GNUC_INTERNAL
void    _lrg_coat_water_get_bath  (struct _LrgCoatWater *self,
                                   gdouble              *level,
                                   gdouble              *speed);

G_END_DECLS
