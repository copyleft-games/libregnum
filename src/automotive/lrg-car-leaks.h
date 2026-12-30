/* lrg-car-leaks.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarLeaks: what runs out of a vehicle just now, and where.
 *
 * docs/modules/automotive/brakes.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_CAR_LEAKS_MOST:
 *
 * How many leaks a list holds.
 *
 * Since: 0.48
 */
#define LRG_CAR_LEAKS_MOST 64

typedef struct _LrgCarLeak LrgCarLeak;

/**
 * LrgCarLeak:
 * @name: of the leak, with who reports it in front: `brakes/front-left`
 * @liquid: a preset of #LrgLiquid: `brake-fluid`, `coolant`, `engine-oil`, `diesel`,
 *   `petrol`, `water`
 * @place: (array fixed-size=3): m ahead, up and to the right in the frame of the vehicle
 * @rate: l/s
 *
 * One place where something runs out.
 *
 * Since: 0.48
 */
struct _LrgCarLeak
{
	const gchar *name;
	const gchar *liquid;
	gdouble      place[3];
	gdouble      rate;
};

#define LRG_TYPE_CAR_LEAKS (lrg_car_leaks_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarLeaks, lrg_car_leaks, LRG, CAR_LEAKS, GObject)

/**
 * lrg_car_leaks_new:
 *
 * Returns: (transfer full): a new #LrgCarLeaks with nothing in it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarLeaks * lrg_car_leaks_new (void);

/**
 * lrg_car_leaks_ensure:
 * @thing: the #LrgEntity3D of a vehicle, or any other object
 *
 * Returns: (transfer none): the list of @thing, a new one if it had none. A #LrgCarLeaksComponent
 *   does this for its vehicle
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarLeaks * lrg_car_leaks_ensure (GObject *thing);

/**
 * lrg_car_leaks_peek:
 * @thing: an object
 *
 * For those that report: when there is no list, nobody wants to know.
 *
 * Returns: (transfer none) (nullable): the list of @thing, or %NULL when it has none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarLeaks * lrg_car_leaks_peek (GObject *thing);

/**
 * lrg_car_leaks_set:
 * @self: an #LrgCarLeaks
 * @name: of the leak
 * @liquid: a preset of #LrgLiquid
 * @place: (array fixed-size=3): m ahead, up and to the right in the frame of the vehicle
 * @rate: l/s that run out from now on; 0: it is dry, and out of the list
 *
 * Returns: %FALSE when the numbers cannot be, or there are %LRG_CAR_LEAKS_MOST others
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_leaks_set (LrgCarLeaks   *self,
                            const gchar   *name,
                            const gchar   *liquid,
                            const gdouble *place,
                            gdouble        rate);

/**
 * lrg_car_leaks_forget:
 * @self: an #LrgCarLeaks
 * @prefix: what the names begin with, `brakes/`; an empty one is all
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_leaks_forget (LrgCarLeaks *self,
                           const gchar *prefix);

/**
 * lrg_car_leaks_get_count:
 * @self: an #LrgCarLeaks
 *
 * Returns: how many leaks there are now
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_car_leaks_get_count (LrgCarLeaks *self);

/**
 * lrg_car_leaks_get:
 * @self: an #LrgCarLeaks
 * @index: which, in the order that they came
 * @out: (out caller-allocates): what it is; its names are good until the list changes
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_leaks_get (LrgCarLeaks *self,
                            guint        index,
                            LrgCarLeak  *out);

G_END_DECLS
