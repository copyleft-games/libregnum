/* lrg-glass-cracks-private.h - the cobweb in a windscreen
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/* Cracks in @pane, as thin strips on both of its sides: from @amount 0, none, to 1, all over
 * it.  With more @amount the older ones stay where they are.  Only to look at.  NULL when
 * there are none. */
G_GNUC_INTERNAL LrgMeshData * _lrg_glass_cracks_make (const LrgMeshData *pane,
                                                      gdouble            amount,
                                                      guint32            seed);

G_END_DECLS
