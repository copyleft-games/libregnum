/* lrg-powered-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../world3d/lrg-entity3d.h"
#include "lrg-powered.h"

G_BEGIN_DECLS

/* Tells everything on @entity that wants to know what there is; with a @power of NULL,
 * and to who is not there any more, that it runs by itself.  @takers is who was told,
 * NULL at first, and @tree the state of the level for which that holds, 0 at first.  Whoever hears of it may take the caller away: hold on to it. */
G_GNUC_INTERNAL void _lrg_powered_give (LrgEntity3D    *entity,
                                        const LrgPower *power,
                                        GPtrArray     **takers,
                                        guint64        *tree);

G_END_DECLS
