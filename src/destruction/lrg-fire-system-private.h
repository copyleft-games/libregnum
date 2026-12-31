/* lrg-fire-system-private.h - flames over what burns without a cell of its own
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-fire-system.h"

G_BEGIN_DECLS

/* A puddle that burns: its middle on the ground and its radius, in m. */
typedef struct
{
	gfloat at[3];
	gfloat radius;
} LrgFirePool;

/* Flames and smoke over puddles, as lrg_fire_system_draw() has them over cells; within a pass
 * that draws what is seen through. */
G_GNUC_INTERNAL void _lrg_fire_system_draw_pools (LrgFireSystem     *self,
                                                  const LrgFirePool *pools,
                                                  guint              n,
                                                  const GrlVector3  *camera_position);

/* Each cell that burns, with the name of the material that its fuel is of. */
typedef void (*LrgFireBurningFunc) (const gdouble *position,
                                    const gchar   *material,
                                    gdouble        fuel_fraction,
                                    gpointer       user_data);
G_GNUC_INTERNAL void _lrg_fire_system_foreach_burning (LrgFireSystem      *self,
                                                       LrgFireBurningFunc  func,
                                                       gpointer            user_data);

G_END_DECLS
