/* lrg-footwear-private.h - what a stride asks its footwear
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-footwear.h"

G_BEGIN_DECLS

/* lrg_footwear_get_hold() for who already knows how deep it is in */
G_GNUC_INTERNAL gdouble _lrg_footwear_get_hold_at (LrgFootwear         *self,
                                                   const LrgSoleState  *state,
                                                   const LrgGroundSoil *soil,
                                                   gdouble              load,
                                                   gdouble              slip,
                                                   gdouble              sunk);

G_END_DECLS
