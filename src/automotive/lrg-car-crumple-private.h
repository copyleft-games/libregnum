/* lrg-car-crumple-private.h - the frame that yields in a car
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-car-system-private.h"
#include "lrg-crumple.h"
#include "lrg-motor-vehicle-component.h"

G_BEGIN_DECLS

extern G_GNUC_INTERNAL const LrgCarSystemClass _lrg_car_crumple_row;

/* @object is what the row made; NULL and FALSE for another. */
G_GNUC_INTERNAL LrgCrumple * _lrg_car_crumple_get_frame   (GObject *object);
G_GNUC_INTERNAL gboolean     _lrg_car_crumple_is_crashing (GObject *object);

/* whether there is anything at all that is */
G_GNUC_INTERNAL gboolean              _lrg_car_crumple_is_broken  (GObject     *object);
/* What this crash has just made worse, one after the other; NULL: no more. */
G_GNUC_INTERNAL const gchar *         _lrg_car_crumple_next_news  (GObject     *object,
                                                                   gdouble     *amount);
/* all that a crash can break */
G_GNUC_INTERNAL const gchar * const * _lrg_car_crumple_get_names  (GObject     *object);
/* 0 to 1.  Of "body/..." as it is now, of all else what the frame did to it */
G_GNUC_INTERNAL gdouble               _lrg_car_crumple_get_broken (GObject     *object,
                                                                   const gchar *name);
/* only of "body/..." */
G_GNUC_INTERNAL void                  _lrg_car_crumple_set_broken (GObject     *object,
                                                                   const gchar *name,
                                                                   gdouble      amount);
G_GNUC_INTERNAL void                  _lrg_car_crumple_repair     (GObject     *object);

/* (transfer none) (nullable): what the row made for this vehicle */
G_GNUC_INTERNAL GObject *             _lrg_motor_vehicle_component_get_frame (LrgMotorVehicleComponent *self);

G_END_DECLS
