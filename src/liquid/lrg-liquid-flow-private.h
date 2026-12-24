/* lrg-liquid-flow-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Several boxes of particles can take what falls out of one flow.  Not
 * installed.
 */

#pragma once

#include "lrg-liquid-flow.h"

G_BEGIN_DECLS

/* Offers falls of at least @min_height to @func too, after those that came
 * before; one for each @user_data. */
G_GNUC_INTERNAL void _lrg_liquid_flow_add_taker    (LrgLiquidFlow      *self,
                                                    LrgLiquidSpillFunc  func,
                                                    gfloat              min_height,
                                                    gpointer            user_data);
G_GNUC_INTERNAL void _lrg_liquid_flow_remove_taker (LrgLiquidFlow      *self,
                                                    gpointer            user_data);

G_END_DECLS
