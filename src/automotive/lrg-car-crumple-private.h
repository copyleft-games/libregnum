/* lrg-car-crumple-private.h - the frame that yields in a car
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-car-system-private.h"
#include "lrg-crumple.h"

G_BEGIN_DECLS

extern G_GNUC_INTERNAL const LrgCarSystemClass _lrg_car_crumple_row;

/* @object is what the row made; NULL and FALSE for another. */
G_GNUC_INTERNAL LrgCrumple * _lrg_car_crumple_get_frame   (GObject *object);
G_GNUC_INTERNAL gboolean     _lrg_car_crumple_is_crashing (GObject *object);

G_END_DECLS
