/* lrg-filling-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-filling.h"
#include "lrg-weight-settings.h"

G_BEGIN_DECLS

/* lrg_weight_link_new() by the rules of @settings (NULL: nature).  Fillings swing only
 * with @moves.  With a @total above 0 the body weighs that, whatever it is made of,
 * shared out as its materials are. */
G_GNUC_INTERNAL LrgWeightLink * _lrg_weight_link_new_by (LrgWeight         *weight,
                                                         LrgDynamicsWorld  *world,
                                                         guint              body,
                                                         LrgWeightSettings *settings,
                                                         gboolean           moves,
                                                         gdouble            total);

/* The world has other numbers for the body than it was told: says them again at the next
 * update. */
G_GNUC_INTERNAL void _lrg_weight_link_forget (LrgWeightLink *self);

G_END_DECLS
