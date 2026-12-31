/* lrg-world-time.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWorldTime: the clock of a level as state for rollback.
 *
 * docs/guides/boots-net.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-world3d.h"

G_BEGIN_DECLS

#define LRG_TYPE_WORLD_TIME (lrg_world_time_get_type ())

/**
 * LrgWorldTime:
 *
 * The time of an #LrgWorld3D as an #LrgSimStateful: lrg_world3d_get_fixed_time() and what is left
 * of a step.  Register it with an #LrgSimulation before everything else of that level.  Without
 * it the clock of who has gone back runs ahead of the others', and what remembers a time (bullets
 * in the air, the smoke of #LrgSmokeVeil, #LrgOpenAir) comes out another way.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWorldTime, lrg_world_time, LRG, WORLD_TIME, GObject)

/**
 * lrg_world_time_new:
 * @world: the level
 *
 * Returns: (transfer full): a new #LrgWorldTime
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgWorldTime * lrg_world_time_new (LrgWorld3D *world);

/**
 * lrg_world_time_get_world:
 * @self: an #LrgWorldTime
 *
 * Returns: (transfer none): its level
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3D * lrg_world_time_get_world (LrgWorldTime *self);

G_END_DECLS
