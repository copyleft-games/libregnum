/* lrg-drive-route.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A way across open country: around what blocks it, and where the ground bears.
 *
 * docs/modules/automotive/ai.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ground/lrg-ground.h"
#include "lrg-drive-line.h"

G_BEGIN_DECLS

/**
 * LrgDriveRouteError:
 * @LRG_DRIVE_ROUTE_ERROR_BOUNDS: a place, a cell or a clearance that cannot be, or more
 *   country than can be searched
 * @LRG_DRIVE_ROUTE_ERROR_BLOCKED: one of the two ends is where nobody can stand
 * @LRG_DRIVE_ROUTE_ERROR_NO_WAY: there is none
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_DRIVE_ROUTE_ERROR_BOUNDS,
	LRG_DRIVE_ROUTE_ERROR_BLOCKED,
	LRG_DRIVE_ROUTE_ERROR_NO_WAY
} LrgDriveRouteError;

#define LRG_DRIVE_ROUTE_ERROR (lrg_drive_route_error_quark ())
LRG_AVAILABLE_IN_ALL
GQuark lrg_drive_route_error_quark (void);

/**
 * LrgDriveCostFunc:
 * @x: m
 * @z: m
 * @height: (out): m, how high it is there
 * @user_data: what was given with it
 *
 * Says how hard it is to drive somewhere.
 *
 * Returns: what a metre costs there, 1 on a good road and more elsewhere; less than 0 where
 *   nobody can drive
 *
 * Since: 0.50
 */
typedef gdouble (*LrgDriveCostFunc) (gdouble   x,
                                     gdouble   z,
                                     gdouble  *height,
                                     gpointer  user_data);

/**
 * lrg_drive_line_new_route:
 * @from: (array fixed-size=3): m, where it begins
 * @to: (array fixed-size=3): m, where it ends
 * @cell: m, how fine it looks: 0.25 to 50, about the width of the vehicle
 * @around: m that it looks beyond the box of the two ends
 * @clearance: m that it keeps from what blocks the way
 * @cost: (scope call) (closure user_data): how hard it is where
 * @user_data: for @cost
 * @error: (nullable): return location for a #GError
 *
 * The cheapest way from one place to another, found with A* over cells of @cell and then
 * pulled straight where that costs nothing. A metre uphill costs more by its slope, and a
 * slope of more than 0.6 is not driven: it keeps clear of its upper edge, as of a wall.
 *
 * Returns: (transfer full) (nullable): a new #LrgDriveLine, as wide as twice @clearance
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_drive_line_new_route (const gdouble     *from,
                                         const gdouble     *to,
                                         gdouble            cell,
                                         gdouble            around,
                                         gdouble            clearance,
                                         LrgDriveCostFunc   cost,
                                         gpointer           user_data,
                                         GError           **error);

/**
 * lrg_ground_get_drive_cost:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 * @pressure: Pa that the tires press with, about that of their air
 * @width: m, how wide a tire is
 *
 * What it costs to drive a metre there: how deep a tire sinks by Bekker, what it takes to
 * press that rut, and what is left of the grip of the soil beside it.  A rut that has borne
 * as much before costs nothing.
 *
 * Returns: 1 on firm ground, more on soft; less than 0 where a wheel would only dig
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_get_drive_cost (LrgGround *self,
                                   gdouble    x,
                                   gdouble    z,
                                   gdouble    pressure,
                                   gdouble    width);

G_END_DECLS
